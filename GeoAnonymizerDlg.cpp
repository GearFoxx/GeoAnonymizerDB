// ============================================================================
// GeoAnonymizerDlg.cpp — логика поиска/замены координат по правилам из Ред БД
// ============================================================================
#include "pch.h"
#include "framework.h"
#include "GeoAnonymizer.h"
#include "GeoAnonymizerDlg.h"
#include "DbBrowserDlg.h"
#include "LoginDlg.h"
#include "afxdialogex.h"

#include <fstream>
#include <sstream>
#include <regex>
#include <algorithm>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

CGeoAnonymizerDlg::CGeoAnonymizerDlg(CWnd* pParent /*=nullptr*/)
    : CDialogEx(IDD_GEOANONYMIZER_DIALOG, pParent)
{
    m_hIcon = AfxGetApp()->LoadIcon(IDR_MAINFRAME);
}

void CGeoAnonymizerDlg::DoDataExchange(CDataExchange* pDX)
{
    CDialogEx::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_EDIT_SOURCE, m_editSource);
    DDX_Control(pDX, IDC_LIST_COORDS, m_listCoords);
}

BEGIN_MESSAGE_MAP(CGeoAnonymizerDlg, CDialogEx)
    ON_BN_CLICKED(IDC_BTN_OPEN, &CGeoAnonymizerDlg::OnBnClickedBtnOpen)
    ON_BN_CLICKED(IDC_BTN_SHOW_COORDS, &CGeoAnonymizerDlg::OnBnClickedBtnShowCoords)
    ON_BN_CLICKED(IDC_BTN_ANONYMIZE, &CGeoAnonymizerDlg::OnBnClickedBtnAnonymize)
    ON_BN_CLICKED(IDC_BTN_OPEN_DB, &CGeoAnonymizerDlg::OnBnClickedBtnOpenDb)
    ON_BN_CLICKED(IDC_BTN_SWITCH_USER, &CGeoAnonymizerDlg::OnBnClickedBtnSwitchUser)
END_MESSAGE_MAP()

BOOL CGeoAnonymizerDlg::OnInitDialog()
{
    CDialogEx::OnInitDialog();

    // Устанавливаем иконку приложения в заголовке окна и на панели задач
    SetIcon(m_hIcon, TRUE);
    SetIcon(m_hIcon, FALSE);

    // Загружаем актуальный справочник регулярных выражений из Ред Базы Данных
    ReloadPatternsFromDb();

    return TRUE;
}

// ============================================================================
// Загрузка активных правил поиска из таблицы COORD_PATTERNS
// ============================================================================
void CGeoAnonymizerDlg::ReloadPatternsFromDb()
{
    if (!theApp.m_db.GetPatterns(m_activePatterns, true))
    {
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONWARNING | MB_OK);
    }

    // Отображаем в верхней строке окна текущего пользователя, роль и число активных правил
    const DbUser& user = theApp.m_db.GetCurrentUser();
    CStringW statusText;
    statusText.Format(
        L"Пользователь: %s (%s) | Роль: %s | Активных шаблонов из Ред БД: %zu",
        user.fullName.GetString(),
        user.login.GetString(),
        user.userRole.GetString(),
        m_activePatterns.size()
    );
    SetDlgItemText(IDC_STATIC_USER_INFO, CString(statusText));
}

// ============================================================================
// Поиск и замена координат по всем активным шаблонам из Ред Базы Данных
// ============================================================================
bool CGeoAnonymizerDlg::AnalyzeAndAnonymize(const std::wstring& text,
    std::vector<MatchedCoord>& outMatches,
    std::wstring& outAnonymized) const
{
    outMatches.clear();
    std::vector<MatchedCoord> candidates;

    // 1. Проходим по всем активным шаблонам, загруженным из таблицы COORD_PATTERNS
    for (const auto& pat : m_activePatterns)
    {
        if (pat.regexExpr.IsEmpty())
            continue;

        try
        {
            // Компилируем регулярное выражение в UTF-16 (корректно работает с ° и кириллицей)
            std::wregex re(pat.regexExpr.GetString(),
                std::regex_constants::ECMAScript | std::regex_constants::icase);

            std::wsregex_iterator it(text.begin(), text.end(), re);
            std::wsregex_iterator end;

            for (; it != end; ++it)
            {
                if (it->length() <= 0)
                    continue;

                MatchedCoord mc;
                mc.pos = static_cast<size_t>(it->position());
                mc.len = static_cast<size_t>(it->length());
                mc.patternId = pat.patternId;
                mc.patternName = pat.patternName;
                mc.rawCoord = it->str().c_str();
                mc.maskStr = pat.maskStr;
                candidates.push_back(mc);
            }
        }
        catch (const std::regex_error&)
        {
            // Защита от некорректного regex в БД: пропускаем сломанный шаблон без падения программы
            continue;
        }
    }

    // 2. Сортируем совпадения по позиции слева направо; при равной позиции — более длинные первыми.
    //    Это гарантирует, что «geo:59.9343,30.3351» или «[55.5742, 42.0524]» захватятся целиком.
    std::sort(candidates.begin(), candidates.end(),
        [](const MatchedCoord& a, const MatchedCoord& b)
        {
            if (a.pos != b.pos)
                return a.pos < b.pos;
            return a.len > b.len;
        });

    // 3. Отбрасываем перекрывающиеся совпадения и собираем обезличенный текст за один проход
    outAnonymized.clear();
    outAnonymized.reserve(text.size());

    size_t cursor = 0;
    for (const auto& cand : candidates)
    {
        // Если координата пересекается с уже заменённым участком — пропускаем
        if (cand.pos < cursor)
            continue;

        // Копируем обычный текст до координаты
        outAnonymized.append(text, cursor, cand.pos - cursor);
        // Подставляем маску из поля MASK_STR таблицы COORD_PATTERNS
        outAnonymized.append(cand.maskStr.GetString());

        cursor = cand.pos + cand.len;
        outMatches.push_back(cand);
    }

    // Добавляем остаток текста после последней координаты
    outAnonymized.append(text, cursor, text.size() - cursor);

    return !outMatches.empty();
}

// ============================================================================
// Вспомогательные функции работы с файлами (UTF-8 и Windows-1251)
// ============================================================================
bool CGeoAnonymizerDlg::ReadFileToWString(const CString& path, std::wstring& outText) const
{
    std::ifstream file(path.GetString(), std::ios::binary | std::ios::in);
    if (!file.is_open())
        return false;

    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string rawBytes = buffer.str();
    file.close();

    if (rawBytes.empty())
    {
        outText.clear();
        return true;
    }

    // Удаляем маркер UTF-8 BOM (EF BB BF), если файл сохранён с ним
    if (rawBytes.size() >= 3 &&
        static_cast<unsigned char>(rawBytes[0]) == 0xEF &&
        static_cast<unsigned char>(rawBytes[1]) == 0xBB &&
        static_cast<unsigned char>(rawBytes[2]) == 0xBF)
    {
        rawBytes.erase(0, 3);
    }

    // Сначала пытаемся декодировать файл как строгий UTF-8
    int wideLen = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS,
        rawBytes.data(), static_cast<int>(rawBytes.size()),
        nullptr, 0);

    UINT codePage = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;

    // Если файл сохранён в старой кодировке Windows-1251 — переключаемся на неё
    if (wideLen == 0)
    {
        codePage = 1251;
        flags = 0;
        wideLen = MultiByteToWideChar(
            codePage, flags,
            rawBytes.data(), static_cast<int>(rawBytes.size()),
            nullptr, 0);
    }

    if (wideLen <= 0)
        return false;

    outText.resize(static_cast<size_t>(wideLen));
    MultiByteToWideChar(
        codePage, flags,
        rawBytes.data(), static_cast<int>(rawBytes.size()),
        &outText[0], wideLen);

    return true;
}

bool CGeoAnonymizerDlg::WriteWStringToUtf8File(const CString& path, const std::wstring& text) const
{
    std::ofstream out(path.GetString(), std::ios::binary | std::ios::out);
    if (!out.is_open())
        return false;

    if (!text.empty())
    {
        // Конвертируем UTF-16 обратно в UTF-8 для универсального сохранения файла
        int utf8Len = WideCharToMultiByte(
            CP_UTF8, 0,
            text.data(), static_cast<int>(text.size()),
            nullptr, 0, nullptr, nullptr);

        if (utf8Len > 0)
        {
            std::string utf8Bytes(static_cast<size_t>(utf8Len), '\0');
            WideCharToMultiByte(
                CP_UTF8, 0,
                text.data(), static_cast<int>(text.size()),
                &utf8Bytes[0], utf8Len, nullptr, nullptr);

            out.write(utf8Bytes.data(), static_cast<std::streamsize>(utf8Bytes.size()));
        }
    }

    out.close();
    return true;
}

CStringW CGeoAnonymizerDlg::GetFilenameFromPath(const CString& path) const
{
    CStringW wpath(path);
    if (wpath.IsEmpty())
        return L"";

    int pos = wpath.ReverseFind(L'\\');
    if (pos == -1)
        pos = wpath.ReverseFind(L'/');

    return (pos != -1) ? wpath.Mid(pos + 1) : wpath;
}

// ============================================================================
// Обработчики кнопок главного окна
// ============================================================================

void CGeoAnonymizerDlg::OnBnClickedBtnOpen()
{
    CFileDialog dlg(TRUE, _T("txt"), nullptr,
        OFN_HIDEREADONLY | OFN_FILEMUSTEXIST,
        _T("Текстовые файлы (*.txt;*.log;*.md;*.csv;*.json)|*.txt;*.log;*.md;*.csv;*.json|Все файлы (*.*)|*.*||"),
        this);

    if (dlg.DoModal() == IDOK)
    {
        m_strSourcePath = dlg.GetPathName();
        m_editSource.SetWindowText(m_strSourcePath);

        // Обновляем шаблоны из БД перед проверкой имени файла
        ReloadPatternsFromDb();

        CStringW filename = GetFilenameFromPath(m_strSourcePath);
        std::vector<MatchedCoord> nameMatches;
        std::wstring dummyAnon;
        if (AnalyzeAndAnonymize(filename.GetString(), nameMatches, dummyAnon))
        {
            AfxMessageBox(_T("В имени файла обнаружены координаты!\nОни также будут скрыты при сохранении."), MB_ICONINFORMATION);
        }
    }
}

void CGeoAnonymizerDlg::OnBnClickedBtnShowCoords()
{
    if (m_strSourcePath.IsEmpty())
    {
        AfxMessageBox(_T("Сначала откройте файл!"), MB_ICONWARNING);
        return;
    }

    // Берём свежий список активных шаблонов из Ред Базы Данных
    ReloadPatternsFromDb();

    std::wstring content;
    if (!ReadFileToWString(m_strSourcePath, content))
    {
        AfxMessageBox(_T("Не удалось прочитать выбранный файл!"), MB_ICONERROR);
        return;
    }

    m_listCoords.ResetContent();
    m_foundCoords.clear();

    // 1. Ищем координаты в имени файла
    CStringW filename = GetFilenameFromPath(m_strSourcePath);
    std::vector<MatchedCoord> nameMatches;
    std::wstring dummyAnon;
    AnalyzeAndAnonymize(filename.GetString(), nameMatches, dummyAnon);

    // 2. Ищем координаты в тексте самого файла (не затирая найденные в имени)
    std::vector<MatchedCoord> contentMatches;
    AnalyzeAndAnonymize(content, contentMatches, dummyAnon);

    // Выводим в список координаты из имени файла без названия шаблона в квадратных скобках
    for (const auto& m : nameMatches)
    {
        // m.rawCoord — это сама найденная строка координаты (без m.patternName)
        m_listCoords.AddString(CString(m.rawCoord));
    }

    // Выводим в список координаты из текста файла в чистом виде
    for (const auto& m : contentMatches)
    {
        // Сохраняем полную структуру (вместе с patternId) в вектор для записи в БД
        m_foundCoords.push_back(m);
        // В видимый список на экране добавляем только саму координату
        m_listCoords.AddString(CString(m.rawCoord));
    }

    if (nameMatches.empty() && contentMatches.empty())
    {
        AfxMessageBox(_T("Координаты по активным шаблонам из БД не найдены."), MB_ICONINFORMATION);
        return;
    }

    CString msg;
    msg.Format(_T("Найдено координат: %zu (в имени файла: %zu, в тексте: %zu)."),
        nameMatches.size() + contentMatches.size(), nameMatches.size(), contentMatches.size());
    AfxMessageBox(msg, MB_ICONINFORMATION);
}

void CGeoAnonymizerDlg::OnBnClickedBtnAnonymize()
{
    if (m_strSourcePath.IsEmpty())
    {
        AfxMessageBox(_T("Сначала откройте файл!"), MB_ICONWARNING);
        return;
    }

    // Обновляем шаблоны из БД на случай, если их отредактировали
    ReloadPatternsFromDb();

    // Читаем исходный файл
    std::wstring content;
    if (!ReadFileToWString(m_strSourcePath, content))
    {
        AfxMessageBox(_T("Ошибка чтения исходного файла!"), MB_ICONERROR);
        return;
    }

    // Формируем безопасное имя выходного файла (обезличиваем координаты даже в имени файла)
    CStringW origName = GetFilenameFromPath(m_strSourcePath);
    int dotPos = origName.ReverseFind(L'.');
    CStringW baseName = (dotPos != -1) ? origName.Left(dotPos) : origName;

    std::vector<MatchedCoord> nameMatches;
    std::wstring anonBaseName;
    AnalyzeAndAnonymize(baseName.GetString(), nameMatches, anonBaseName);
    // Убираем символ '*' из имени файла, так как Windows запрещает '*' в именах файлов
    std::replace(anonBaseName.begin(), anonBaseName.end(), L'*', L'_');

    CString defaultName = _T("anonymized_");
    defaultName += CString(anonBaseName.c_str());

    // Диалог выбора пути сохранения
    CFileDialog saveDlg(FALSE, _T("txt"), defaultName,
        OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT,
        _T("Текстовые файлы (*.txt)|*.txt|Все файлы (*.*)|*.*||"),
        this);

    if (saveDlg.DoModal() != IDOK)
        return;

    m_strResultPath = saveDlg.GetPathName();

    // Выполняем поиск и замену координат в содержимом файла по шаблонам из Ред БД
    std::vector<MatchedCoord> matches;
    std::wstring anonymizedText;
    AnalyzeAndAnonymize(content, matches, anonymizedText);

    // Записываем обезличенный файл на диск
    if (!WriteWStringToUtf8File(m_strResultPath, anonymizedText))
    {
        AfxMessageBox(_T("Ошибка записи итогового файла на диск!"), MB_ICONERROR);
        return;
    }

    SetDlgItemText(IDC_EDIT_RESULT, m_strResultPath);

    // ------------------------------------------------------------------------
    // Регистрация результата обработки в Ред Базе Данных (DOCUMENTS + FOUND_COORDINATES)
    // ------------------------------------------------------------------------
    DbDocument doc;
    doc.userId = theApp.m_db.GetCurrentUser().userId;
    doc.docName = origName;
    doc.sourcePath = CStringW(m_strSourcePath);
    doc.resultPath = CStringW(m_strResultPath);
    doc.sourceText = content.c_str();
    doc.anonymizedText = anonymizedText.c_str();

    int newDocId = 0;
    if (!theApp.m_db.AddDocument(doc, newDocId))
    {
        CString errMsg;
        errMsg.Format(
            _T("Файл сохранён на диск, но не удалось записать документ в Ред БД:\n\n%s"),
            CString(theApp.m_db.GetLastError()).GetString());
        AfxMessageBox(errMsg, MB_ICONERROR);
        return;
    }

    // Сохраняем каждую найденную координату в подчинённую таблицу FOUND_COORDINATES.
    // Триггер TRG_COORDS_RECALC в Ред БД автоматически пересчитает DOCUMENTS.COORDS_COUNT.
    int savedCoords = 0;
    for (const auto& m : matches)
    {
        DbFoundCoord fc;
        fc.docId = newDocId;
        fc.patternId = m.patternId;
        fc.rawCoord = m.rawCoord;
        fc.maskApplied = m.maskStr;
        fc.posInText = static_cast<int>(m.pos);

        if (theApp.m_db.AddFoundCoordinate(fc))
            ++savedCoords;
    }

    CString msg;
    msg.Format(
        _T("Файл успешно обезличен и сохранён!\n\nПуть: %s\n\n")
        _T("Зарегистрировано в Ред БД:\n")
        _T("• ID документа (DOC_ID): %d\n")
        _T("• Скрыто и записано координат: %d"),
        m_strResultPath.GetString(), newDocId, savedCoords);
    AfxMessageBox(msg, MB_ICONINFORMATION);
}

void CGeoAnonymizerDlg::OnBnClickedBtnOpenDb()
{
    // Открываем модальное окно управления 5 таблицами Ред БД и отчётами
    CDbBrowserDlg dbDlg(this);
    dbDlg.DoModal();

    // После закрытия окна БД обновляем шаблоны и статус на случай,
    // если пользователь добавил, изменил или отключил правила в COORD_PATTERNS
    ReloadPatternsFromDb();
}

void CGeoAnonymizerDlg::OnBnClickedBtnSwitchUser()
{
    // Открываем окно авторизации для входа под другой учётной записью.
    // При успешном входе AuthenticateUser автоматически переключит роль сеанса Ред БД.
    CLoginDlg loginDlg(this);
    if (loginDlg.DoModal() == IDOK)
    {
        // Обновляем верхнюю строку статуса (ФИО, логин, роль) и активные шаблоны
        ReloadPatternsFromDb();

        const DbUser& u = theApp.m_db.GetCurrentUser();
        CString msg;
        msg.Format(_T("Выполнен вход под пользователем:\n%s (%s)\nРоль: %s"),
            CString(u.fullName).GetString(),
            CString(u.login).GetString(),
            CString(u.userRole).GetString());
        AfxMessageBox(msg, MB_ICONINFORMATION);
    }
}