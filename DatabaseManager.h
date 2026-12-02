// ============================================================================
// DatabaseManager.h — модуль взаимодействия приложения GeoAnonymizer
// с Ред Базой Данных 3.0 через интерфейс ODBC API (x64)
// ============================================================================
#pragma once

#include <afxwin.h>     // Базовые типы MFC (CStringW и др.); подключается ДО sql.h
#include <sql.h>        // Основные типы и функции ODBC API
#include <sqlext.h>     // Расширенные функции ODBC (SQLDriverConnectW и др.)
#include <vector>       // Контейнер std::vector для списков записей

// ----------------------------------------------------------------------------
// Структуры данных, отображающие строки таблиц Ред Базы Данных
// ----------------------------------------------------------------------------

// Запись таблицы USERS (пользователи и роли системы)
struct DbUser
{
    int      userId = 0;         // Первичный ключ USER_ID
    CStringW login;              // Уникальный логин входа
    CStringW passwordHash;       // Пароль / хэш пароля
    CStringW fullName;           // ФИО сотрудника
    CStringW department;         // Подразделение
    CStringW userRole;           // Роль: ADMIN, OPERATOR или AUDITOR
    bool     isActive = true;    // Признак активности (1 — активен, 0 — заблокирован)
    CStringW createdAt;          // Дата и время создания учётной записи
};

// Запись таблицы COORD_PATTERNS (справочник правил/регулярных выражений)
struct DbPattern
{
    int      patternId = 0;      // Первичный ключ PATTERN_ID
    CStringW patternName;        // Понятное название формата координат
    CStringW regexExpr;          // Регулярное выражение для поиска
    CStringW maskStr = L"***";   // Строка замены (по умолчанию ***)
    CStringW description;        // Описание и пример формата
    bool     isActive = true;    // Участвует ли шаблон в поиске (1 — да, 0 — нет)
};

// Запись главной таблицы DOCUMENTS (реестр обработанных документов — Master)
struct DbDocument
{
    int      docId = 0;          // Первичный ключ DOC_ID
    int      userId = 0;         // Внешний ключ USER_ID (кто обработал)
    CStringW userLogin;          // Логин оператора (получается через JOIN с USERS)
    CStringW docName;            // Имя документа
    CStringW sourcePath;         // Путь к исходному файлу на диске
    CStringW resultPath;         // Путь к сохранённому обезличенному файлу
    CStringW sourceText;         // Исходный текст (BLOB SUB_TYPE TEXT)
    CStringW anonymizedText;     // Обезличенный текст (BLOB SUB_TYPE TEXT)
    int      coordsCount = 0;    // Кол-во координат (пересчитывается триггером БД)
    CStringW processedAt;        // Дата и время обработки
};

// Запись подчинённой таблицы FOUND_COORDINATES (найденные координаты — Detail)
struct DbFoundCoord
{
    int      coordId = 0;        // Первичный ключ COORD_ID
    int      docId = 0;          // Внешний ключ DOC_ID (ссылка на документ)
    int      patternId = 0;      // Внешний ключ PATTERN_ID (0 означает NULL)
    CStringW patternName;        // Название сработавшего шаблона (через LEFT JOIN)
    CStringW rawCoord;           // Найденная исходная координата
    CStringW maskApplied;        // Применённая маска (например, ***)
    int      posInText = 0;      // Позиция (индекс символа) в тексте
    CStringW foundAt;            // Время фиксации находки
};

// Запись таблицы AUDIT_LOG (журнал аудита безопасности, только чтение)
struct DbAuditEntry
{
    int      logId = 0;          // Первичный ключ LOG_ID
    CStringW eventTime;          // Дата и время события
    CStringW dbUser;             // Учётная запись СУБД (CURRENT_USER)
    CStringW tableName;          // Имя изменённой таблицы
    CStringW operation;          // Тип операции: INSERT, UPDATE или DELETE
    int      recordId = 0;       // ID затронутой записи
    CStringW details;            // Подробное описание события
};

// Строка сводного отчёта из хранимой процедуры SP_GET_OPERATOR_STATS
struct DbOperatorStat
{
    int      userId = 0;         // ID оператора
    CStringW login;              // Логин
    CStringW fullName;           // ФИО
    int      docsCount = 0;      // Количество обработанных документов
    int      totalCoords = 0;    // Общее число скрытых координат
};

// ----------------------------------------------------------------------------
// Класс управления подключением и CRUD-операциями с Ред Базой Данных
// ----------------------------------------------------------------------------
class CDatabaseManager
{
public:
    CDatabaseManager();
    ~CDatabaseManager();

    // Запрещаем копирование объекта, чтобы не дублировать дескрипторы ODBC
    CDatabaseManager(const CDatabaseManager&) = delete;
    CDatabaseManager& operator=(const CDatabaseManager&) = delete;

    // --- Управление соединением и авторизацией ---
    bool Connect(const CStringW& dsn = L"GeoAnonymizerDB",
        const CStringW& dbUser = L"SYSDBA",
        const CStringW& dbPassword = L"8013",
        const CStringW& dbRole = L"");
    void Disconnect();
    bool IsConnected() const { return m_bConnected; }

    // Возвращает текст последней ошибки ODBC/СУБД для вывода пользователю
    CStringW GetLastError() const { return m_strLastError; }

    // Проверка логина и пароля по таблице USERS + переподключение с ролью СУБД
    bool AuthenticateUser(const CStringW& login, const CStringW& password, DbUser& outUser);
    const DbUser& GetCurrentUser() const { return m_currentUser; }
    bool IsCurrentUserAdmin() const { return m_currentUser.userRole.CompareNoCase(L"ADMIN") == 0; }

    // --- CRUD для таблицы USERS ---
    bool GetUsers(std::vector<DbUser>& outList, const CStringW& searchFilter = L"");
    bool AddUser(const DbUser& user);
    bool UpdateUser(const DbUser& user);
    bool DeleteUser(int userId);

    // --- CRUD для таблицы COORD_PATTERNS ---
    bool GetPatterns(std::vector<DbPattern>& outList, bool onlyActive = false, const CStringW& searchFilter = L"");
    bool AddPattern(const DbPattern& pattern);
    bool UpdatePattern(const DbPattern& pattern);
    bool DeletePattern(int patternId);

    // --- CRUD для главной таблицы DOCUMENTS (Master) ---
    bool GetDocuments(std::vector<DbDocument>& outList, const CStringW& searchFilter = L"");
    // Использует хранимую процедуру SP_ADD_DOCUMENT и возвращает новый DOC_ID
    bool AddDocument(const DbDocument& doc, int& outDocId);
    bool UpdateDocument(const DbDocument& doc);
    bool DeleteDocument(int docId);

    // --- CRUD для подчинённой таблицы FOUND_COORDINATES (Detail) ---
    bool GetFoundCoordinatesByDoc(int docId, std::vector<DbFoundCoord>& outList);
    bool AddFoundCoordinate(const DbFoundCoord& coord);
    bool UpdateFoundCoordinate(const DbFoundCoord& coord);
    bool DeleteFoundCoordinate(int coordId);

    // --- Просмотр журнала аудита AUDIT_LOG (заполняется триггерами СУБД) ---
    bool GetAuditLog(std::vector<DbAuditEntry>& outList, const CStringW& tableFilter = L"");

    // --- Вызов аналитической хранимой процедуры SP_GET_OPERATOR_STATS ---
    bool GetOperatorStats(std::vector<DbOperatorStat>& outStats);

private:
    SQLHENV  m_hEnv = SQL_NULL_HENV;   // Дескриптор окружения ODBC
    SQLHDBC  m_hDbc = SQL_NULL_HDBC;   // Дескриптор подключения к БД
    bool     m_bConnected = false;     // Текущий статус подключения
    CStringW m_strDsn;                 // Имя используемого источника DSN
    CStringW m_strLastError;           // Сообщение о последней ошибке
    DbUser   m_currentUser;            // Данные вошедшего пользователя приложения

    // Извлекает подробный текст ошибки от драйвера ODBC / Ред Базы Данных
    void CaptureOdbcError(SQLSMALLINT handleType, SQLHANDLE handle, const wchar_t* context);

    // Безопасное чтение строкового столбца (поддерживает и VARCHAR, и длинные BLOB TEXT)
    CStringW ReadColumnString(SQLHSTMT hStmt, SQLUSMALLINT colIndex);

    // Безопасное чтение целочисленного столбца (возвращает defaultVal при NULL)
    int ReadColumnInt(SQLHSTMT hStmt, SQLUSMALLINT colIndex, int defaultVal = 0);

    // Переключение сеанса на учётную запись СУБД в соответствии с ролью пользователя
    bool SwitchToRoleSession(const CStringW& appRole);
};