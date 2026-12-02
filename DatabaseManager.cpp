// ============================================================================
// DatabaseManager.cpp — реализация работы с Ред Базой Данных 3.0 через ODBC
// ============================================================================
#include "pch.h"
#include "DatabaseManager.h"

// Автоматически подключаем системную библиотеку Windows ODBC при линковке
#pragma comment(lib, "odbc32.lib")

namespace
{
    // Вспомогательная RAII-обёртка для автоматического освобождения SQLHSTMT.
    // Гарантирует, что дескриптор запроса будет закрыт даже при раннем return.
    struct CStmtGuard
    {
        SQLHSTMT hStmt = SQL_NULL_HSTMT;

        explicit CStmtGuard(SQLHDBC hDbc)
        {
            // Выделяем новый дескриптор оператора на активном соединении
            if (SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt) != SQL_SUCCESS)
                hStmt = SQL_NULL_HSTMT;
        }

        ~CStmtGuard()
        {
            if (hStmt != SQL_NULL_HSTMT)
            {
                // Закрываем открытый курсор и освобождаем ресурсы драйвера
                SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
            }
        }

        // Позволяет удобно проверять валидность дескриптора через if (!stmt)
        explicit operator bool() const { return hStmt != SQL_NULL_HSTMT; }
    };

    // Проверяет, завершился ли вызов ODBC успешно (SQL_SUCCESS или SQL_SUCCESS_WITH_INFO)
    inline bool IsOdbcOk(SQLRETURN rc)
    {
        return rc == SQL_SUCCESS || rc == SQL_SUCCESS_WITH_INFO;
    }

    // Удобная привязка строкового параметра (VARCHAR или BLOB SUB_TYPE TEXT).
    // ВАЖНО: исходный CStringW и переменная ind должны существовать до вызова SQLExecute!
    SQLRETURN BindWStringParam(SQLHSTMT hStmt,
        SQLUSMALLINT paramIdx,
        const CStringW& value,
        SQLLEN& ind,
        bool isBlob = false)
    {
        // SQL_NTS сообщает драйверу, что строка заканчивается нулевым символом
        ind = SQL_NTS;

        // Для пустой строки передаём ColumnSize = 1, так как Firebird ODBC
        // отклоняет нулевой размер колонки ошибкой HY104
        SQLULEN colSize = (value.GetLength() > 0) ? static_cast<SQLULEN>(value.GetLength()) : 1;
        SQLLEN  bufLen = static_cast<SQLLEN>((value.GetLength() + 1) * sizeof(SQLWCHAR));

        // Выбираем тип столбца СУБД: длинный текст (BLOB) или обычный VARCHAR
        SQLSMALLINT sqlType = isBlob ? SQL_WLONGVARCHAR : SQL_WVARCHAR;

        return SQLBindParameter(
            hStmt,
            paramIdx,
            SQL_PARAM_INPUT,
            SQL_C_WCHAR,                                    // Исходные данные в UTF-16
            sqlType,                                        // Целевой тип в БД
            colSize,
            0,
            const_cast<wchar_t*>(value.GetString()),        // Указатель на буфер строки
            bufLen,
            &ind
        );
    }

    // Привязка целочисленного параметра INTEGER (если isNull == true, передаётся SQL NULL)
    SQLRETURN BindIntParam(SQLHSTMT hStmt,
        SQLUSMALLINT paramIdx,
        int& value,
        SQLLEN& ind,
        bool isNull = false)
    {
        ind = isNull ? SQL_NULL_DATA : 0;

        return SQLBindParameter(
            hStmt,
            paramIdx,
            SQL_PARAM_INPUT,
            SQL_C_SLONG,
            SQL_INTEGER,
            0,
            0,
            &value,
            sizeof(int),
            &ind
        );
    }
}

// ============================================================================
// Конструктор и деструктор
// ============================================================================

CDatabaseManager::CDatabaseManager() = default;

CDatabaseManager::~CDatabaseManager()
{
    Disconnect();
}

// ============================================================================
// Диагностика ошибок и чтение столбцов
// ============================================================================

void CDatabaseManager::CaptureOdbcError(SQLSMALLINT handleType, SQLHANDLE handle, const wchar_t* context)
{
    SQLWCHAR    sqlState[6] = { 0 };
    SQLWCHAR    msgText[1024] = { 0 };
    SQLINTEGER  nativeError = 0;
    SQLSMALLINT textLen = 0;

    if (handle != SQL_NULL_HANDLE &&
        SQLGetDiagRecW(handleType, handle, 1, sqlState, &nativeError, msgText, _countof(msgText), &textLen) == SQL_SUCCESS)
    {
        CStringW rawMsg(msgText);
        CStringW upperMsg = rawMsg;
        upperMsg.MakeUpper();

        // Переводим типовые ошибки целостности и прав Ред БД в понятный пользователю вид
        if (nativeError == -803 || upperMsg.Find(L"UNIQUE") != -1 || upperMsg.Find(L"PRIMARY") != -1)
        {
            m_strLastError.Format(
                L"Ошибка [%s]: запись с таким уникальным значением (логином или названием) уже существует в базе данных.",
                context);
            return;
        }

        if (nativeError == -530 || upperMsg.Find(L"FOREIGN KEY") != -1)
        {
            m_strLastError.Format(
                L"Ошибка [%s]: операция нарушает ссылочную целостность (на запись ссылаются другие таблицы или указан несуществующий ID).",
                context);
            return;
        }

        if (nativeError == -297 || upperMsg.Find(L"CHECK") != -1)
        {
            m_strLastError.Format(
                L"Ошибка [%s]: введённые данные не соответствуют правилам проверки (ограничению CHECK) в базе данных.",
                context);
            return;
        }

        if (nativeError == -551 || upperMsg.Find(L"NO PERMISSION") != -1)
        {
            m_strLastError.Format(
                L"Ошибка [%s]: недостаточно прав доступа в Ред Базе Данных для выполнения этой операции.",
                context);
            return;
        }

        // Для всех остальных редких ошибок выводим полную техническую диагностику
        m_strLastError.Format(L"Ошибка [%s]: (SQLSTATE %s, код %ld) %s",
            context, sqlState, nativeError, msgText);
    }
    else
    {
        m_strLastError.Format(L"Ошибка [%s]: неизвестная ошибка драйвера ODBC.", context);
    }
}

CStringW CDatabaseManager::ReadColumnString(SQLHSTMT hStmt, SQLUSMALLINT colIndex)
{
    CStringW result;
    SQLWCHAR buffer[2048] = { 0 };  // Буфер для поэтапного чтения (подходит и для BLOB)
    SQLLEN   indicator = 0;

    while (true)
    {
        SQLRETURN rc = SQLGetData(
            hStmt,
            colIndex,
            SQL_C_WCHAR,
            buffer,
            sizeof(buffer),
            &indicator
        );

        // Если значение в БД равно NULL или данных больше нет — выходим
        if (rc == SQL_NO_DATA || indicator == SQL_NULL_DATA)
            break;

        if (rc == SQL_SUCCESS)
        {
            result += buffer;
            break; // Весь столбец считан полностью
        }
        else if (rc == SQL_SUCCESS_WITH_INFO)
        {
            // Драйвер вернул очередную порцию длинного текста (BLOB) — продолжаем цикл
            result += buffer;
        }
        else
        {
            break;
        }
    }

    // Убираем возможные хвостовые пробелы (если драйвер вернул CHAR с дополнением)
    result.TrimRight();
    return result;
}

int CDatabaseManager::ReadColumnInt(SQLHSTMT hStmt, SQLUSMALLINT colIndex, int defaultVal)
{
    SQLINTEGER val = defaultVal;
    SQLLEN     indicator = 0;

    SQLRETURN rc = SQLGetData(hStmt, colIndex, SQL_C_SLONG, &val, sizeof(val), &indicator);
    if (!IsOdbcOk(rc) || indicator == SQL_NULL_DATA)
        return defaultVal;

    return static_cast<int>(val);
}

// ============================================================================
// Управление соединением с Ред Базой Данных
// ============================================================================

bool CDatabaseManager::Connect(const CStringW& dsn,
    const CStringW& dbUser,
    const CStringW& dbPassword,
    const CStringW& dbRole)
{
    // Если уже было активное подключение — корректно закрываем его перед новым
    Disconnect();

    m_strLastError.Empty();
    m_strDsn = dsn;

    // 1. Выделяем дескриптор окружения ODBC
    if (!IsOdbcOk(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &m_hEnv)))
    {
        m_strLastError = L"Не удалось инициализировать окружение ODBC (SQLAllocHandle ENV).";
        return false;
    }

    // 2. Указываем версию интерфейса ODBC 3.x (обязательно перед созданием подключения)
    if (!IsOdbcOk(SQLSetEnvAttr(m_hEnv, SQL_ATTR_ODBC_VERSION, reinterpret_cast<SQLPOINTER>(SQL_OV_ODBC3), 0)))
    {
        CaptureOdbcError(SQL_HANDLE_ENV, m_hEnv, L"SQLSetEnvAttr");
        Disconnect();
        return false;
    }

    // 3. Выделяем дескриптор соединения
    if (!IsOdbcOk(SQLAllocHandle(SQL_HANDLE_DBC, m_hEnv, &m_hDbc)))
    {
        CaptureOdbcError(SQL_HANDLE_ENV, m_hEnv, L"SQLAllocHandle DBC");
        Disconnect();
        return false;
    }

    // 4. Формируем строку подключения к системному DSN с указанием логина, пароля и роли
    CStringW connStr;
    connStr.Format(L"DSN=%s;UID=%s;PWD=%s;", dsn.GetString(), dbUser.GetString(), dbPassword.GetString());
    if (!dbRole.IsEmpty())
    {
        connStr.AppendFormat(L"ROLE=%s;", dbRole.GetString());
    }

    // 5. Устанавливаем соединение без показа системного диалога ODBC (SQL_DRIVER_NOPROMPT)
    SQLWCHAR    outConnStr[1024] = { 0 };
    SQLSMALLINT outConnLen = 0;
    SQLRETURN   rc = SQLDriverConnectW(
        m_hDbc,
        nullptr,
        const_cast<SQLWCHAR*>(connStr.GetString()),
        SQL_NTS,
        outConnStr,
        _countof(outConnStr),
        &outConnLen,
        SQL_DRIVER_NOPROMPT
    );

    if (!IsOdbcOk(rc))
    {
        CaptureOdbcError(SQL_HANDLE_DBC, m_hDbc, L"Подключение к Ред БД");
        Disconnect();
        return false;
    }

    m_bConnected = true;
    return true;
}

void CDatabaseManager::Disconnect()
{
    if (m_hDbc != SQL_NULL_HDBC)
    {
        if (m_bConnected)
            SQLDisconnect(m_hDbc);
        SQLFreeHandle(SQL_HANDLE_DBC, m_hDbc);
        m_hDbc = SQL_NULL_HDBC;
    }

    if (m_hEnv != SQL_NULL_HENV)
    {
        SQLFreeHandle(SQL_HANDLE_ENV, m_hEnv);
        m_hEnv = SQL_NULL_HENV;
    }

    m_bConnected = false;
}

bool CDatabaseManager::SwitchToRoleSession(const CStringW& appRole)
{
    // Сопоставляем роль пользователя приложения с серверной учёткой и ролью Ред БД
    CStringW dbUser = L"rdb_oper";
    CStringW dbPass = L"Oper_2026!";
    CStringW dbRole = L"ROLE_OPERATOR";

    if (appRole.CompareNoCase(L"ADMIN") == 0)
    {
        dbUser = L"rdb_admin";
        dbPass = L"Admin_2026!";
        dbRole = L"ROLE_ADMIN";
    }

    return Connect(m_strDsn.IsEmpty() ? L"GeoAnonymizerDB" : m_strDsn, dbUser, dbPass, dbRole);
}

bool CDatabaseManager::AuthenticateUser(const CStringW& login, const CStringW& password, DbUser& outUser)
{
    if (!m_bConnected)
    {
        m_strLastError = L"Нет активного подключения к базе данных.";
        return false;
    }

    CStmtGuard stmt(m_hDbc);
    if (!stmt)
    {
        CaptureOdbcError(SQL_HANDLE_DBC, m_hDbc, L"Выделение оператора авторизации");
        return false;
    }

    // Параметризованный запрос защищает форму входа от SQL-инъекций (например, ' OR 1=1 --)
    const wchar_t* sql =
        L"SELECT USER_ID, LOGIN, PASSWORD_HASH, FULL_NAME, DEPARTMENT, USER_ROLE, IS_ACTIVE, "
        L"SUBSTRING(CAST(CREATED_AT AS VARCHAR(24)) FROM 1 FOR 19) "
        L"FROM USERS WHERE LOGIN = ? AND PASSWORD_HASH = ?";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"SQLPrepare авторизации");
        return false;
    }

    SQLLEN indLogin = 0, indPass = 0;
    BindWStringParam(stmt.hStmt, 1, login, indLogin);
    BindWStringParam(stmt.hStmt, 2, password, indPass);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Проверка учётных данных");
        return false;
    }

    // Если запрос не вернул строку — логин или пароль неверны
    if (!IsOdbcOk(SQLFetch(stmt.hStmt)))
    {
        m_strLastError = L"Неверный логин или пароль.";
        return false;
    }

    DbUser found;
    found.userId = ReadColumnInt(stmt.hStmt, 1);
    found.login = ReadColumnString(stmt.hStmt, 2);
    found.passwordHash = ReadColumnString(stmt.hStmt, 3);
    found.fullName = ReadColumnString(stmt.hStmt, 4);
    found.department = ReadColumnString(stmt.hStmt, 5);
    found.userRole = ReadColumnString(stmt.hStmt, 6);
    found.isActive = (ReadColumnInt(stmt.hStmt, 7) != 0);
    found.createdAt = ReadColumnString(stmt.hStmt, 8);

    // Проверяем, не заблокирована ли учётная запись
    if (!found.isActive)
    {
        m_strLastError = L"Учётная запись заблокирована администратором.";
        return false;
    }

    // Сохраняем данные пользователя и переключаем сеанс на соответствующую роль Ред БД
    m_currentUser = found;
    outUser = found;

    // Закрываем курсор перед переподключением
    SQLFreeHandle(SQL_HANDLE_STMT, stmt.hStmt);
    stmt.hStmt = SQL_NULL_HSTMT;

    return SwitchToRoleSession(found.userRole);
}

// ============================================================================
// CRUD для таблицы USERS
// ============================================================================

bool CDatabaseManager::GetUsers(std::vector<DbUser>& outList, const CStringW& searchFilter)
{
    outList.clear();
    if (!m_bConnected) return false;

    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const bool hasFilter = !searchFilter.IsEmpty();
    // CONTAINING в Ред БД выполняет регистронезависимый поиск подстроки (включая кириллицу)
    const wchar_t* sql = hasFilter
        ? L"SELECT USER_ID, LOGIN, PASSWORD_HASH, FULL_NAME, DEPARTMENT, USER_ROLE, IS_ACTIVE, "
        L"SUBSTRING(CAST(CREATED_AT AS VARCHAR(24)) FROM 1 FOR 19) "
        L"FROM USERS WHERE LOGIN CONTAINING ? OR FULL_NAME CONTAINING ? OR DEPARTMENT CONTAINING ? "
        L"ORDER BY USER_ID"
        : L"SELECT USER_ID, LOGIN, PASSWORD_HASH, FULL_NAME, DEPARTMENT, USER_ROLE, IS_ACTIVE, "
        L"SUBSTRING(CAST(CREATED_AT AS VARCHAR(24)) FROM 1 FOR 19) "
        L"FROM USERS ORDER BY USER_ID";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetUsers Prepare");
        return false;
    }

    SQLLEN ind1 = 0, ind2 = 0, ind3 = 0;
    if (hasFilter)
    {
        BindWStringParam(stmt.hStmt, 1, searchFilter, ind1);
        BindWStringParam(stmt.hStmt, 2, searchFilter, ind2);
        BindWStringParam(stmt.hStmt, 3, searchFilter, ind3);
    }

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetUsers Execute");
        return false;
    }

    while (IsOdbcOk(SQLFetch(stmt.hStmt)))
    {
        DbUser u;
        u.userId = ReadColumnInt(stmt.hStmt, 1);
        u.login = ReadColumnString(stmt.hStmt, 2);
        u.passwordHash = ReadColumnString(stmt.hStmt, 3);
        u.fullName = ReadColumnString(stmt.hStmt, 4);
        u.department = ReadColumnString(stmt.hStmt, 5);
        u.userRole = ReadColumnString(stmt.hStmt, 6);
        u.isActive = (ReadColumnInt(stmt.hStmt, 7) != 0);
        u.createdAt = ReadColumnString(stmt.hStmt, 8);
        outList.push_back(u);
    }

    return true;
}

bool CDatabaseManager::AddUser(const DbUser& user)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const wchar_t* sql =
        L"INSERT INTO USERS (LOGIN, PASSWORD_HASH, FULL_NAME, DEPARTMENT, USER_ROLE, IS_ACTIVE) "
        L"VALUES (?, ?, ?, ?, ?, ?)";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"AddUser Prepare");
        return false;
    }

    int activeInt = user.isActive ? 1 : 0;
    SQLLEN i1 = 0, i2 = 0, i3 = 0, i4 = 0, i5 = 0, i6 = 0;
    BindWStringParam(stmt.hStmt, 1, user.login, i1);
    BindWStringParam(stmt.hStmt, 2, user.passwordHash, i2);
    BindWStringParam(stmt.hStmt, 3, user.fullName, i3);
    BindWStringParam(stmt.hStmt, 4, user.department, i4);
    BindWStringParam(stmt.hStmt, 5, user.userRole, i5);
    BindIntParam(stmt.hStmt, 6, activeInt, i6);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Добавление пользователя");
        return false;
    }

    return true;
}

bool CDatabaseManager::UpdateUser(const DbUser& user)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const wchar_t* sql =
        L"UPDATE USERS SET LOGIN = ?, PASSWORD_HASH = ?, FULL_NAME = ?, "
        L"DEPARTMENT = ?, USER_ROLE = ?, IS_ACTIVE = ? WHERE USER_ID = ?";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"UpdateUser Prepare");
        return false;
    }

    int activeInt = user.isActive ? 1 : 0;
    int id = user.userId;
    SQLLEN i1 = 0, i2 = 0, i3 = 0, i4 = 0, i5 = 0, i6 = 0, i7 = 0;
    BindWStringParam(stmt.hStmt, 1, user.login, i1);
    BindWStringParam(stmt.hStmt, 2, user.passwordHash, i2);
    BindWStringParam(stmt.hStmt, 3, user.fullName, i3);
    BindWStringParam(stmt.hStmt, 4, user.department, i4);
    BindWStringParam(stmt.hStmt, 5, user.userRole, i5);
    BindIntParam(stmt.hStmt, 6, activeInt, i6);
    BindIntParam(stmt.hStmt, 7, id, i7);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Обновление пользователя");
        return false;
    }

    return true;
}

bool CDatabaseManager::DeleteUser(int userId)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const wchar_t* sql = L"DELETE FROM USERS WHERE USER_ID = ?";
    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"DeleteUser Prepare");
        return false;
    }

    int id = userId;
    SQLLEN ind = 0;
    BindIntParam(stmt.hStmt, 1, id, ind);

    // Если у пользователя уже есть документы, СУБД вернёт ошибку внешнего ключа FK_DOCS_USER
    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Удаление пользователя");
        return false;
    }

    return true;
}

// ============================================================================
// CRUD для таблицы COORD_PATTERNS (справочник правил поиска координат)
// ============================================================================

bool CDatabaseManager::GetPatterns(std::vector<DbPattern>& outList, bool onlyActive, const CStringW& searchFilter)
{
    outList.clear();
    if (!m_bConnected) return false;

    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    CStringW sql = L"SELECT PATTERN_ID, PATTERN_NAME, REGEX_EXPR, MASK_STR, DESCRIPTION, IS_ACTIVE FROM COORD_PATTERNS WHERE 1=1 ";
    if (onlyActive)
        sql += L"AND IS_ACTIVE = 1 ";
    if (!searchFilter.IsEmpty())
        sql += L"AND (PATTERN_NAME CONTAINING ? OR DESCRIPTION CONTAINING ?) ";
    sql += L"ORDER BY PATTERN_ID";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql.GetString()), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetPatterns Prepare");
        return false;
    }

    SQLLEN i1 = 0, i2 = 0;
    if (!searchFilter.IsEmpty())
    {
        BindWStringParam(stmt.hStmt, 1, searchFilter, i1);
        BindWStringParam(stmt.hStmt, 2, searchFilter, i2);
    }

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetPatterns Execute");
        return false;
    }

    while (IsOdbcOk(SQLFetch(stmt.hStmt)))
    {
        DbPattern p;
        p.patternId = ReadColumnInt(stmt.hStmt, 1);
        p.patternName = ReadColumnString(stmt.hStmt, 2);
        p.regexExpr = ReadColumnString(stmt.hStmt, 3);
        p.maskStr = ReadColumnString(stmt.hStmt, 4);
        p.description = ReadColumnString(stmt.hStmt, 5);
        p.isActive = (ReadColumnInt(stmt.hStmt, 6) != 0);
        outList.push_back(p);
    }

    return true;
}

bool CDatabaseManager::AddPattern(const DbPattern& pattern)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const wchar_t* sql =
        L"INSERT INTO COORD_PATTERNS (PATTERN_NAME, REGEX_EXPR, MASK_STR, DESCRIPTION, IS_ACTIVE) "
        L"VALUES (?, ?, ?, ?, ?)";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"AddPattern Prepare");
        return false;
    }

    int activeInt = pattern.isActive ? 1 : 0;
    SQLLEN i1 = 0, i2 = 0, i3 = 0, i4 = 0, i5 = 0;
    BindWStringParam(stmt.hStmt, 1, pattern.patternName, i1);
    BindWStringParam(stmt.hStmt, 2, pattern.regexExpr, i2);
    BindWStringParam(stmt.hStmt, 3, pattern.maskStr, i3);
    BindWStringParam(stmt.hStmt, 4, pattern.description, i4);
    BindIntParam(stmt.hStmt, 5, activeInt, i5);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Добавление шаблона");
        return false;
    }

    return true;
}

bool CDatabaseManager::UpdatePattern(const DbPattern& pattern)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const wchar_t* sql =
        L"UPDATE COORD_PATTERNS SET PATTERN_NAME = ?, REGEX_EXPR = ?, MASK_STR = ?, "
        L"DESCRIPTION = ?, IS_ACTIVE = ? WHERE PATTERN_ID = ?";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"UpdatePattern Prepare");
        return false;
    }

    int activeInt = pattern.isActive ? 1 : 0;
    int id = pattern.patternId;
    SQLLEN i1 = 0, i2 = 0, i3 = 0, i4 = 0, i5 = 0, i6 = 0;
    BindWStringParam(stmt.hStmt, 1, pattern.patternName, i1);
    BindWStringParam(stmt.hStmt, 2, pattern.regexExpr, i2);
    BindWStringParam(stmt.hStmt, 3, pattern.maskStr, i3);
    BindWStringParam(stmt.hStmt, 4, pattern.description, i4);
    BindIntParam(stmt.hStmt, 5, activeInt, i5);
    BindIntParam(stmt.hStmt, 6, id, i6);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Обновление шаблона");
        return false;
    }

    return true;
}

bool CDatabaseManager::DeletePattern(int patternId)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const wchar_t* sql = L"DELETE FROM COORD_PATTERNS WHERE PATTERN_ID = ?";
    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"DeletePattern Prepare");
        return false;
    }

    int id = patternId;
    SQLLEN ind = 0;
    BindIntParam(stmt.hStmt, 1, id, ind);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Удаление шаблона");
        return false;
    }

    return true;
}

// ============================================================================
// CRUD для главной таблицы DOCUMENTS (Master)
// ============================================================================

bool CDatabaseManager::GetDocuments(std::vector<DbDocument>& outList, const CStringW& searchFilter)
{
    outList.clear();
    if (!m_bConnected) return false;

    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const bool hasFilter = !searchFilter.IsEmpty();
    // Объединяем DOCUMENTS с USERS (JOIN), чтобы сразу отображать логин оператора
    const wchar_t* sql = hasFilter
        ? L"SELECT d.DOC_ID, d.USER_ID, u.LOGIN, d.DOC_NAME, d.SOURCE_PATH, d.RESULT_PATH, "
        L"d.SOURCE_TEXT, d.ANONYMIZED_TEXT, d.COORDS_COUNT, "
        L"SUBSTRING(CAST(d.PROCESSED_AT AS VARCHAR(24)) FROM 1 FOR 19) "
        L"FROM DOCUMENTS d JOIN USERS u ON u.USER_ID = d.USER_ID "
        L"WHERE d.DOC_NAME CONTAINING ? OR u.LOGIN CONTAINING ? "
        L"ORDER BY d.DOC_ID DESC"
        : L"SELECT d.DOC_ID, d.USER_ID, u.LOGIN, d.DOC_NAME, d.SOURCE_PATH, d.RESULT_PATH, "
        L"d.SOURCE_TEXT, d.ANONYMIZED_TEXT, d.COORDS_COUNT, "
        L"SUBSTRING(CAST(d.PROCESSED_AT AS VARCHAR(24)) FROM 1 FOR 19) "
        L"FROM DOCUMENTS d JOIN USERS u ON u.USER_ID = d.USER_ID "
        L"ORDER BY d.DOC_ID DESC";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetDocuments Prepare");
        return false;
    }

    SQLLEN i1 = 0, i2 = 0;
    if (hasFilter)
    {
        BindWStringParam(stmt.hStmt, 1, searchFilter, i1);
        BindWStringParam(stmt.hStmt, 2, searchFilter, i2);
    }

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetDocuments Execute");
        return false;
    }

    while (IsOdbcOk(SQLFetch(stmt.hStmt)))
    {
        DbDocument d;
        d.docId = ReadColumnInt(stmt.hStmt, 1);
        d.userId = ReadColumnInt(stmt.hStmt, 2);
        d.userLogin = ReadColumnString(stmt.hStmt, 3);
        d.docName = ReadColumnString(stmt.hStmt, 4);
        d.sourcePath = ReadColumnString(stmt.hStmt, 5);
        d.resultPath = ReadColumnString(stmt.hStmt, 6);
        d.sourceText = ReadColumnString(stmt.hStmt, 7);
        d.anonymizedText = ReadColumnString(stmt.hStmt, 8);
        d.coordsCount = ReadColumnInt(stmt.hStmt, 9);
        d.processedAt = ReadColumnString(stmt.hStmt, 10);
        outList.push_back(d);
    }

    return true;
}

bool CDatabaseManager::AddDocument(const DbDocument& doc, int& outDocId)
{
    outDocId = 0;
    if (!m_bConnected) return false;

    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    // Вызываем хранимую процедуру SP_ADD_DOCUMENT, которая вставляет запись
    // и возвращает сгенерированный первичный ключ OUT_DOC_ID
    const wchar_t* sql = L"SELECT OUT_DOC_ID FROM SP_ADD_DOCUMENT(?, ?, ?, ?, ?, ?)";
    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"AddDocument Prepare");
        return false;
    }

    int userId = doc.userId;
    SQLLEN i1 = 0, i2 = 0, i3 = 0, i4 = 0, i5 = 0, i6 = 0;
    BindIntParam(stmt.hStmt, 1, userId, i1);
    BindWStringParam(stmt.hStmt, 2, doc.docName, i2);
    BindWStringParam(stmt.hStmt, 3, doc.sourcePath, i3);
    BindWStringParam(stmt.hStmt, 4, doc.resultPath, i4);
    BindWStringParam(stmt.hStmt, 5, doc.sourceText, i5, true);      // BLOB TEXT
    BindWStringParam(stmt.hStmt, 6, doc.anonymizedText, i6, true);  // BLOB TEXT

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Сохранение документа (SP_ADD_DOCUMENT)");
        return false;
    }

    if (IsOdbcOk(SQLFetch(stmt.hStmt)))
    {
        outDocId = ReadColumnInt(stmt.hStmt, 1);
    }

    // Закрываем курсор, чтобы драйвер зафиксировал транзакцию SELECT-процедуры
    SQLCloseCursor(stmt.hStmt);
    return outDocId > 0;
}

bool CDatabaseManager::UpdateDocument(const DbDocument& doc)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const wchar_t* sql =
        L"UPDATE DOCUMENTS SET DOC_NAME = ?, SOURCE_PATH = ?, RESULT_PATH = ?, "
        L"SOURCE_TEXT = ?, ANONYMIZED_TEXT = ? WHERE DOC_ID = ?";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"UpdateDocument Prepare");
        return false;
    }

    int id = doc.docId;
    SQLLEN i1 = 0, i2 = 0, i3 = 0, i4 = 0, i5 = 0, i6 = 0;
    BindWStringParam(stmt.hStmt, 1, doc.docName, i1);
    BindWStringParam(stmt.hStmt, 2, doc.sourcePath, i2);
    BindWStringParam(stmt.hStmt, 3, doc.resultPath, i3);
    BindWStringParam(stmt.hStmt, 4, doc.sourceText, i4, true);
    BindWStringParam(stmt.hStmt, 5, doc.anonymizedText, i5, true);
    BindIntParam(stmt.hStmt, 6, id, i6);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Обновление документа");
        return false;
    }

    return true;
}

bool CDatabaseManager::DeleteDocument(int docId)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    // Благодаря ON DELETE CASCADE связанные записи в FOUND_COORDINATES удалятся автоматически
    const wchar_t* sql = L"DELETE FROM DOCUMENTS WHERE DOC_ID = ?";
    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"DeleteDocument Prepare");
        return false;
    }

    int id = docId;
    SQLLEN ind = 0;
    BindIntParam(stmt.hStmt, 1, id, ind);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Удаление документа");
        return false;
    }

    return true;
}

// ============================================================================
// CRUD для подчинённой таблицы FOUND_COORDINATES (Detail)
// ============================================================================

bool CDatabaseManager::GetFoundCoordinatesByDoc(int docId, std::vector<DbFoundCoord>& outList)
{
    outList.clear();
    if (!m_bConnected) return false;

    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    // LEFT JOIN нужен, потому что PATTERN_ID может быть NULL (если правило было удалено)
    const wchar_t* sql =
        L"SELECT fc.COORD_ID, fc.DOC_ID, fc.PATTERN_ID, COALESCE(cp.PATTERN_NAME, 'Ручной ввод / удалён'), "
        L"fc.RAW_COORD, fc.MASK_APPLIED, fc.POS_IN_TEXT, "
        L"SUBSTRING(CAST(fc.FOUND_AT AS VARCHAR(24)) FROM 1 FOR 19) "
        L"FROM FOUND_COORDINATES fc "
        L"LEFT JOIN COORD_PATTERNS cp ON cp.PATTERN_ID = fc.PATTERN_ID "
        L"WHERE fc.DOC_ID = ? ORDER BY fc.POS_IN_TEXT, fc.COORD_ID";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetFoundCoordinatesByDoc Prepare");
        return false;
    }

    int id = docId;
    SQLLEN ind = 0;
    BindIntParam(stmt.hStmt, 1, id, ind);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetFoundCoordinatesByDoc Execute");
        return false;
    }

    while (IsOdbcOk(SQLFetch(stmt.hStmt)))
    {
        DbFoundCoord fc;
        fc.coordId = ReadColumnInt(stmt.hStmt, 1);
        fc.docId = ReadColumnInt(stmt.hStmt, 2);
        fc.patternId = ReadColumnInt(stmt.hStmt, 3, 0);
        fc.patternName = ReadColumnString(stmt.hStmt, 4);
        fc.rawCoord = ReadColumnString(stmt.hStmt, 5);
        fc.maskApplied = ReadColumnString(stmt.hStmt, 6);
        fc.posInText = ReadColumnInt(stmt.hStmt, 7);
        fc.foundAt = ReadColumnString(stmt.hStmt, 8);
        outList.push_back(fc);
    }

    return true;
}

bool CDatabaseManager::AddFoundCoordinate(const DbFoundCoord& coord)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    // После вставки триггер TRG_COORDS_RECALC сам увеличит COORDS_COUNT в DOCUMENTS
    const wchar_t* sql =
        L"INSERT INTO FOUND_COORDINATES (DOC_ID, PATTERN_ID, RAW_COORD, MASK_APPLIED, POS_IN_TEXT) "
        L"VALUES (?, ?, ?, ?, ?)";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"AddFoundCoordinate Prepare");
        return false;
    }

    int docId = coord.docId;
    int patternId = coord.patternId;
    int pos = coord.posInText;
    SQLLEN i1 = 0, i2 = 0, i3 = 0, i4 = 0, i5 = 0;

    BindIntParam(stmt.hStmt, 1, docId, i1);
    BindIntParam(stmt.hStmt, 2, patternId, i2, patternId <= 0); // 0 -> SQL NULL
    BindWStringParam(stmt.hStmt, 3, coord.rawCoord, i3);
    BindWStringParam(stmt.hStmt, 4, coord.maskApplied, i4);
    BindIntParam(stmt.hStmt, 5, pos, i5);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Добавление найденной координаты");
        return false;
    }

    return true;
}

bool CDatabaseManager::UpdateFoundCoordinate(const DbFoundCoord& coord)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const wchar_t* sql =
        L"UPDATE FOUND_COORDINATES SET RAW_COORD = ?, MASK_APPLIED = ?, POS_IN_TEXT = ? "
        L"WHERE COORD_ID = ?";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"UpdateFoundCoordinate Prepare");
        return false;
    }

    int pos = coord.posInText;
    int id = coord.coordId;
    SQLLEN i1 = 0, i2 = 0, i3 = 0, i4 = 0;
    BindWStringParam(stmt.hStmt, 1, coord.rawCoord, i1);
    BindWStringParam(stmt.hStmt, 2, coord.maskApplied, i2);
    BindIntParam(stmt.hStmt, 3, pos, i3);
    BindIntParam(stmt.hStmt, 4, id, i4);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Обновление координаты");
        return false;
    }

    return true;
}

bool CDatabaseManager::DeleteFoundCoordinate(int coordId)
{
    if (!m_bConnected) return false;
    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    // После удаления триггер TRG_COORDS_RECALC сам уменьшит COORDS_COUNT в DOCUMENTS
    const wchar_t* sql = L"DELETE FROM FOUND_COORDINATES WHERE COORD_ID = ?";
    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"DeleteFoundCoordinate Prepare");
        return false;
    }

    int id = coordId;
    SQLLEN ind = 0;
    BindIntParam(stmt.hStmt, 1, id, ind);

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Удаление координаты");
        return false;
    }

    return true;
}

// ============================================================================
// Чтение журнала аудита AUDIT_LOG и сводного отчёта SP_GET_OPERATOR_STATS
// ============================================================================

bool CDatabaseManager::GetAuditLog(std::vector<DbAuditEntry>& outList, const CStringW& tableFilter)
{
    outList.clear();
    if (!m_bConnected) return false;

    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    const bool hasFilter = !tableFilter.IsEmpty();
    // Выбираем 200 последних записей журнала безопасности от новых к старым
    const wchar_t* sql = hasFilter
        ? L"SELECT FIRST 200 LOG_ID, SUBSTRING(CAST(EVENT_TIME AS VARCHAR(24)) FROM 1 FOR 19), "
        L"DB_USER, TABLE_NAME, OPERATION, RECORD_ID, DETAILS "
        L"FROM AUDIT_LOG WHERE TABLE_NAME CONTAINING ? OR DETAILS CONTAINING ? "
        L"ORDER BY LOG_ID DESC"
        : L"SELECT FIRST 200 LOG_ID, SUBSTRING(CAST(EVENT_TIME AS VARCHAR(24)) FROM 1 FOR 19), "
        L"DB_USER, TABLE_NAME, OPERATION, RECORD_ID, DETAILS "
        L"FROM AUDIT_LOG ORDER BY LOG_ID DESC";

    if (!IsOdbcOk(SQLPrepareW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetAuditLog Prepare");
        return false;
    }

    SQLLEN i1 = 0, i2 = 0;
    if (hasFilter)
    {
        BindWStringParam(stmt.hStmt, 1, tableFilter, i1);
        BindWStringParam(stmt.hStmt, 2, tableFilter, i2);
    }

    if (!IsOdbcOk(SQLExecute(stmt.hStmt)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"GetAuditLog Execute");
        return false;
    }

    while (IsOdbcOk(SQLFetch(stmt.hStmt)))
    {
        DbAuditEntry e;
        e.logId = ReadColumnInt(stmt.hStmt, 1);
        e.eventTime = ReadColumnString(stmt.hStmt, 2);
        e.dbUser = ReadColumnString(stmt.hStmt, 3);
        e.tableName = ReadColumnString(stmt.hStmt, 4);
        e.operation = ReadColumnString(stmt.hStmt, 5);
        e.recordId = ReadColumnInt(stmt.hStmt, 6);
        e.details = ReadColumnString(stmt.hStmt, 7);
        outList.push_back(e);
    }

    return true;
}

bool CDatabaseManager::GetOperatorStats(std::vector<DbOperatorStat>& outStats)
{
    outStats.clear();
    if (!m_bConnected) return false;

    CStmtGuard stmt(m_hDbc);
    if (!stmt) return false;

    // Вызываем хранимую процедуру формирования аналитического отчёта
    const wchar_t* sql =
        L"SELECT OUT_USER_ID, OUT_LOGIN, OUT_FULL_NAME, OUT_DOCS_COUNT, OUT_TOTAL_COORDS "
        L"FROM SP_GET_OPERATOR_STATS";

    if (!IsOdbcOk(SQLExecDirectW(stmt.hStmt, const_cast<SQLWCHAR*>(sql), SQL_NTS)))
    {
        CaptureOdbcError(SQL_HANDLE_STMT, stmt.hStmt, L"Отчёт SP_GET_OPERATOR_STATS");
        return false;
    }

    while (IsOdbcOk(SQLFetch(stmt.hStmt)))
    {
        DbOperatorStat s;
        s.userId = ReadColumnInt(stmt.hStmt, 1);
        s.login = ReadColumnString(stmt.hStmt, 2);
        s.fullName = ReadColumnString(stmt.hStmt, 3);
        s.docsCount = ReadColumnInt(stmt.hStmt, 4);
        s.totalCoords = ReadColumnInt(stmt.hStmt, 5);
        outStats.push_back(s);
    }

    return true;
}