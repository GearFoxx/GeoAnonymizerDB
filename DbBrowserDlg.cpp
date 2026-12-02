// ============================================================================
// DbBrowserDlg.cpp — реализация управления 5 таблицами, Master-Detail и отчёта
// ============================================================================
#include "pch.h"
#include "GeoAnonymizer.h"
#include "DbBrowserDlg.h"
#include "RecordEditDlg.h"

#include <cstdlib>   // Функция _wtoi для преобразования строки в int
#include <fstream>   // Сохранение CSV-отчёта на диск
#include <regex>     // Проверка синтаксиса регулярных выражений перед записью в БД

IMPLEMENT_DYNAMIC(CDbBrowserDlg, CDialogEx)

namespace
{
    // Преобразует UTF-16 строку в UTF-8 для записи в CSV-файл
    std::string WideToUtf8(const CStringW& text)
    {
        if (text.IsEmpty())
            return "";

        int len = WideCharToMultiByte(CP_UTF8, 0, text.GetString(), text.GetLength(),
            nullptr, 0, nullptr, nullptr);
        if (len <= 0)
            return "";

        std::string out(static_cast<size_t>(len), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.GetString(), text.GetLength(),
            &out[0], len, nullptr, nullptr);
        return out;
    }

    // Экранирует поле CSV (оборачивает в кавычки, если внутри есть «;» или кавычки)
    CStringW EscapeCsvCell(const CStringW& cell)
    {
        CStringW copy = cell;
        copy.Replace(L"\"", L"\"\"");
        copy.Replace(L"\r", L" ");
        copy.Replace(L"\n", L" ");
        return L"\"" + copy + L"\"";
    }
}

CDbBrowserDlg::CDbBrowserDlg(CWnd* pParent /*=nullptr*/)
    : CDialogEx(IDD_DB_BROWSER_DIALOG, pParent)
{
}

void CDbBrowserDlg::DoDataExchange(CDataExchange* pDX)
{
    CDialogEx::DoDataExchange(pDX);
    // Привязываем элементы интерфейса к переменным класса
    DDX_Control(pDX, IDC_TAB_TABLES, m_tabTables);
    DDX_Control(pDX, IDC_LIST_MASTER, m_listMaster);
    DDX_Control(pDX, IDC_LIST_DETAIL, m_listDetail);
    DDX_Control(pDX, IDC_EDIT_SEARCH, m_editSearch);
}

BEGIN_MESSAGE_MAP(CDbBrowserDlg, CDialogEx)
    ON_NOTIFY(TCN_SELCHANGE, IDC_TAB_TABLES, &CDbBrowserDlg::OnTcnSelchangeTabTables)
    ON_NOTIFY(LVN_ITEMCHANGED, IDC_LIST_MASTER, &CDbBrowserDlg::OnLvnItemchangedListMaster)
    ON_BN_CLICKED(IDC_BTN_SEARCH, &CDbBrowserDlg::OnBnClickedBtnSearch)
    ON_BN_CLICKED(IDC_BTN_REFRESH, &CDbBrowserDlg::OnBnClickedBtnRefresh)
    ON_BN_CLICKED(IDC_BTN_ADD_MASTER, &CDbBrowserDlg::OnBnClickedBtnAddMaster)
    ON_BN_CLICKED(IDC_BTN_EDIT_MASTER, &CDbBrowserDlg::OnBnClickedBtnEditMaster)
    ON_BN_CLICKED(IDC_BTN_DEL_MASTER, &CDbBrowserDlg::OnBnClickedBtnDelMaster)
    ON_BN_CLICKED(IDC_BTN_EXTRA_MASTER, &CDbBrowserDlg::OnBnClickedBtnExtraMaster)
    ON_BN_CLICKED(IDC_BTN_ADD_DETAIL, &CDbBrowserDlg::OnBnClickedBtnAddDetail)
    ON_BN_CLICKED(IDC_BTN_EDIT_DETAIL, &CDbBrowserDlg::OnBnClickedBtnEditDetail)
    ON_BN_CLICKED(IDC_BTN_DEL_DETAIL, &CDbBrowserDlg::OnBnClickedBtnDelDetail)
END_MESSAGE_MAP()

BOOL CDbBrowserDlg::OnInitDialog()
{
    CDialogEx::OnInitDialog();

    // Включаем выделение всей строки целиком и тонкую сетку ячеек в обеих таблицах
    const DWORD listStyle = LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES;
    m_listMaster.SetExtendedStyle(m_listMaster.GetExtendedStyle() | listStyle);
    m_listDetail.SetExtendedStyle(m_listDetail.GetExtendedStyle() | listStyle);

    // Запоминаем исходные размеры таблиц, чтобы на вкладках без Detail
    // верхняя таблица красиво растягивалась вниз на освободившееся место
    m_listMaster.GetWindowRect(&m_rcMasterSmall);
    ScreenToClient(&m_rcMasterSmall);

    CRect rcDetail;
    m_listDetail.GetWindowRect(&rcDetail);
    ScreenToClient(&rcDetail);

    m_rcMasterLarge = m_rcMasterSmall;
    m_rcMasterLarge.bottom = rcDetail.bottom;

    // Создаём 5 вкладок: 4 основные/служебные таблицы + сводный отчёт
    m_tabTables.InsertItem(TAB_DOCUMENTS, _T("Документы и координаты (Master-Detail)"));
    m_tabTables.InsertItem(TAB_PATTERNS, _T("Шаблоны (COORD_PATTERNS)"));
    m_tabTables.InsertItem(TAB_USERS, _T("Пользователи (USERS)"));
    m_tabTables.InsertItem(TAB_AUDIT, _T("Журнал аудита (AUDIT_LOG)"));
    m_tabTables.InsertItem(TAB_STATS, _T("Отчёт по операторам"));

    // Задаём столбцы для нижней подчинённой таблицы FOUND_COORDINATES один раз
    m_listDetail.InsertColumn(0, _T("ID"), LVCFMT_LEFT, 45);
    m_listDetail.InsertColumn(1, _T("Найденная координата"), LVCFMT_LEFT, 220);
    m_listDetail.InsertColumn(2, _T("Маска"), LVCFMT_LEFT, 120);
    m_listDetail.InsertColumn(3, _T("Шаблон (правило)"), LVCFMT_LEFT, 190);
    m_listDetail.InsertColumn(4, _T("Позиция"), LVCFMT_LEFT, 65);
    m_listDetail.InsertColumn(5, _T("Время фиксации"), LVCFMT_LEFT, 145);

    // Открываем первую вкладку DOCUMENTS и загружаем данные из Ред БД
    m_currentTab = TAB_DOCUMENTS;
    m_tabTables.SetCurSel(TAB_DOCUMENTS);
    UpdateTabLayoutAndButtons();
    ReloadCurrentTab();

    return TRUE;
}

void CDbBrowserDlg::OnOK()
{
    // При нажатии Enter внутри диалога запускаем поиск вместо закрытия окна
    OnBnClickedBtnSearch();
}

// ============================================================================
// Вспомогательные методы интерфейса
// ============================================================================

void CDbBrowserDlg::ResetListColumns(CListCtrl& list)
{
    list.DeleteAllItems();
    // Удаляем все столбцы с нулевого индекса, пока таблица не станет пустой
    while (list.DeleteColumn(0)) {}
}

int CDbBrowserDlg::GetSelectedRow(const CListCtrl& list) const
{
    return list.GetNextItem(-1, LVNI_SELECTED);
}

void CDbBrowserDlg::SetStatusText(const CStringW& text)
{
    SetDlgItemText(IDC_STATIC_DB_STATUS, CString(text));
}

void CDbBrowserDlg::UpdateTabLayoutAndButtons()
{
    // Определяем роль текущего пользователя для корректного включения кнопок
    const CStringW role = theApp.m_db.GetCurrentUser().userRole;
    const bool isAdmin = (role.CompareNoCase(L"ADMIN") == 0);
    const bool isAuditor = (role.CompareNoCase(L"AUDITOR") == 0);
    const bool showDetail = (m_currentTab == TAB_DOCUMENTS);

    // 1. Управляем видимостью нижней подчинённой формы (только на вкладке Документы)
    const int detailCmd = showDetail ? SW_SHOW : SW_HIDE;
    GetDlgItem(IDC_STATIC_DETAIL_TITLE)->ShowWindow(detailCmd);
    m_listDetail.ShowWindow(detailCmd);
    GetDlgItem(IDC_BTN_ADD_DETAIL)->ShowWindow(detailCmd);
    GetDlgItem(IDC_BTN_EDIT_DETAIL)->ShowWindow(detailCmd);
    GetDlgItem(IDC_BTN_DEL_DETAIL)->ShowWindow(detailCmd);

    // Меняем высоту верхней таблицы: компактная для Master-Detail или полная для остальных
    m_listMaster.MoveWindow(showDetail ? m_rcMasterSmall : m_rcMasterLarge);

    // 2. Разрешаем или блокируем CRUD-кнопки в соответствии с вкладкой и ролью
    bool canEditMaster = false;
    bool showExtraBtn = false;
    CStringW extraCaption;

    switch (m_currentTab)
    {
    case TAB_DOCUMENTS:
        canEditMaster = !isAuditor; // Админ и Оператор могут редактировать документы
        showExtraBtn = true;
        extraCaption = L"Просмотр текста";
        break;
    case TAB_PATTERNS:
    case TAB_USERS:
        canEditMaster = isAdmin;    // Только Администратор меняет правила и пользователей
        break;
    case TAB_AUDIT:
        canEditMaster = false;      // Журнал аудита заполняется ТОЛЬКО триггерами СУБД
        break;
    case TAB_STATS:
        canEditMaster = false;      // Отчёт формируется хранимой процедурой (только чтение)
        showExtraBtn = true;
        extraCaption = L"Экспорт отчёта (.csv)";
        break;
    }

    GetDlgItem(IDC_BTN_ADD_MASTER)->EnableWindow(canEditMaster);
    GetDlgItem(IDC_BTN_EDIT_MASTER)->EnableWindow(canEditMaster);
    GetDlgItem(IDC_BTN_DEL_MASTER)->EnableWindow(canEditMaster);

    // Для подчинённой таблицы FOUND_COORDINATES права совпадают с DOCUMENTS
    GetDlgItem(IDC_BTN_ADD_DETAIL)->EnableWindow(showDetail && !isAuditor);
    GetDlgItem(IDC_BTN_EDIT_DETAIL)->EnableWindow(showDetail && !isAuditor);
    GetDlgItem(IDC_BTN_DEL_DETAIL)->EnableWindow(showDetail && !isAuditor);

    // Настраиваем дополнительную кнопку (Просмотр текста / Экспорт отчёта)
    CWnd* pExtra = GetDlgItem(IDC_BTN_EXTRA_MASTER);
    if (pExtra)
    {
        pExtra->ShowWindow(showExtraBtn ? SW_SHOW : SW_HIDE);
        if (showExtraBtn)
            pExtra->SetWindowText(CString(extraCaption));
    }

    // Поле поиска доступно на всех таблицах, кроме сводного отчёта
    const bool canSearch = (m_currentTab != TAB_STATS);
    m_editSearch.EnableWindow(canSearch);
    GetDlgItem(IDC_BTN_SEARCH)->EnableWindow(canSearch);
}

// ============================================================================
// Загрузка данных во вкладки из Ред Базы Данных
// ============================================================================

void CDbBrowserDlg::ReloadCurrentTab(int keepDocId)
{
    CString rawFilter;
    m_editSearch.GetWindowText(rawFilter);
    CStringW filter(rawFilter);
    filter.Trim();

    switch (m_currentTab)
    {
    case TAB_DOCUMENTS: LoadDocumentsTab(filter, keepDocId); break;
    case TAB_PATTERNS:  LoadPatternsTab(filter);             break;
    case TAB_USERS:     LoadUsersTab(filter);                break;
    case TAB_AUDIT:     LoadAuditTab(filter);                break;
    case TAB_STATS:     LoadStatsTab();                      break;
    }
}

void CDbBrowserDlg::LoadDocumentsTab(const CStringW& filter, int keepDocId)
{
    m_bUpdatingList = true;
    ResetListColumns(m_listMaster);
    m_listDetail.DeleteAllItems();
    m_coords.clear();
    m_selectedDocId = -1;

    // Создаём столбцы главной таблицы DOCUMENTS
    m_listMaster.InsertColumn(0, _T("ID"), LVCFMT_LEFT, 45);
    m_listMaster.InsertColumn(1, _T("Имя документа"), LVCFMT_LEFT, 180);
    m_listMaster.InsertColumn(2, _T("Оператор"), LVCFMT_LEFT, 95);
    m_listMaster.InsertColumn(3, _T("Координат"), LVCFMT_LEFT, 75);
    m_listMaster.InsertColumn(4, _T("Дата обработки"), LVCFMT_LEFT, 135);
    m_listMaster.InsertColumn(5, _T("Исходный файл"), LVCFMT_LEFT, 210);
    m_listMaster.InsertColumn(6, _T("Обезличенный файл"), LVCFMT_LEFT, 210);

    if (!theApp.m_db.GetDocuments(m_docs, filter))
    {
        m_bUpdatingList = false;
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
        return;
    }

    int rowToSelect = 0; // По умолчанию выделяем первую строку, чтобы сразу показать Detail
    for (size_t i = 0; i < m_docs.size(); ++i)
    {
        const auto& d = m_docs[i];
        CStringW sId, sCnt;
        sId.Format(L"%d", d.docId);
        sCnt.Format(L"%d", d.coordsCount);

        int row = m_listMaster.InsertItem(static_cast<int>(i), CString(sId));
        m_listMaster.SetItemText(row, 1, CString(d.docName));
        m_listMaster.SetItemText(row, 2, CString(d.userLogin));
        m_listMaster.SetItemText(row, 3, CString(sCnt));
        m_listMaster.SetItemText(row, 4, CString(d.processedAt));
        m_listMaster.SetItemText(row, 5, CString(d.sourcePath));
        m_listMaster.SetItemText(row, 6, CString(d.resultPath));

        if (keepDocId > 0 && d.docId == keepDocId)
            rowToSelect = row;
    }

    CStringW status;
    status.Format(L"Документов: %zu | Роль: %s", m_docs.size(),
        theApp.m_db.GetCurrentUser().userRole.GetString());
    SetStatusText(status);

    m_bUpdatingList = false;

    // Выделяем документ и автоматически заполняем нижнюю подчинённую таблицу
    if (!m_docs.empty())
    {
        m_listMaster.SetItemState(rowToSelect, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        m_listMaster.EnsureVisible(rowToSelect, FALSE);
        LoadDetailCoordinates(m_docs[static_cast<size_t>(rowToSelect)].docId);
    }
    else
    {
        SetDlgItemText(IDC_STATIC_DETAIL_TITLE,
            _T("Подчинённая таблица (FOUND_COORDINATES): выберите документ выше"));
    }
}

void CDbBrowserDlg::LoadDetailCoordinates(int docId)
{
    m_selectedDocId = docId;
    m_listDetail.DeleteAllItems();
    m_coords.clear();

    if (docId <= 0)
        return;

    if (!theApp.m_db.GetFoundCoordinatesByDoc(docId, m_coords))
    {
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
        return;
    }

    for (size_t i = 0; i < m_coords.size(); ++i)
    {
        const auto& c = m_coords[i];
        CStringW sId, sPos;
        sId.Format(L"%d", c.coordId);
        sPos.Format(L"%d", c.posInText);

        int row = m_listDetail.InsertItem(static_cast<int>(i), CString(sId));
        m_listDetail.SetItemText(row, 1, CString(c.rawCoord));
        m_listDetail.SetItemText(row, 2, CString(c.maskApplied));
        m_listDetail.SetItemText(row, 3, CString(c.patternName));
        m_listDetail.SetItemText(row, 4, CString(sPos));
        m_listDetail.SetItemText(row, 5, CString(c.foundAt));
    }

    // Отображаем в заголовке подчинённой формы ID документа и число его координат
    CStringW title;
    title.Format(L"Подчинённая таблица (FOUND_COORDINATES) — документ ID %d | Найдено записей: %zu",
        docId, m_coords.size());
    SetDlgItemText(IDC_STATIC_DETAIL_TITLE, CString(title));
}

void CDbBrowserDlg::LoadPatternsTab(const CStringW& filter)
{
    m_bUpdatingList = true;
    ResetListColumns(m_listMaster);

    m_listMaster.InsertColumn(0, _T("ID"), LVCFMT_LEFT, 45);
    m_listMaster.InsertColumn(1, _T("Название шаблона"), LVCFMT_LEFT, 175);
    m_listMaster.InsertColumn(2, _T("Маска"), LVCFMT_LEFT, 110);
    m_listMaster.InsertColumn(3, _T("Активен"), LVCFMT_LEFT, 65);
    m_listMaster.InsertColumn(4, _T("Регулярное выражение"), LVCFMT_LEFT, 270);
    m_listMaster.InsertColumn(5, _T("Описание"), LVCFMT_LEFT, 230);

    // onlyActive = false — показываем и включённые, и выключенные шаблоны
    if (!theApp.m_db.GetPatterns(m_patterns, false, filter))
    {
        m_bUpdatingList = false;
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
        return;
    }

    for (size_t i = 0; i < m_patterns.size(); ++i)
    {
        const auto& p = m_patterns[i];
        CStringW sId;
        sId.Format(L"%d", p.patternId);

        int row = m_listMaster.InsertItem(static_cast<int>(i), CString(sId));
        m_listMaster.SetItemText(row, 1, CString(p.patternName));
        m_listMaster.SetItemText(row, 2, CString(p.maskStr));
        m_listMaster.SetItemText(row, 3, p.isActive ? _T("Да") : _T("Нет"));
        m_listMaster.SetItemText(row, 4, CString(p.regexExpr));
        m_listMaster.SetItemText(row, 5, CString(p.description));
    }

    CStringW status;
    status.Format(L"Шаблонов: %zu | %s", m_patterns.size(),
        theApp.m_db.IsCurrentUserAdmin() ? L"Полный доступ" : L"Только чтение");
    SetStatusText(status);
    m_bUpdatingList = false;
}

void CDbBrowserDlg::LoadUsersTab(const CStringW& filter)
{
    m_bUpdatingList = true;
    ResetListColumns(m_listMaster);

    m_listMaster.InsertColumn(0, _T("ID"), LVCFMT_LEFT, 45);
    m_listMaster.InsertColumn(1, _T("Логин"), LVCFMT_LEFT, 100);
    m_listMaster.InsertColumn(2, _T("ФИО"), LVCFMT_LEFT, 210);
    m_listMaster.InsertColumn(3, _T("Подразделение"), LVCFMT_LEFT, 160);
    m_listMaster.InsertColumn(4, _T("Роль"), LVCFMT_LEFT, 85);
    m_listMaster.InsertColumn(5, _T("Активен"), LVCFMT_LEFT, 65);
    m_listMaster.InsertColumn(6, _T("Создан"), LVCFMT_LEFT, 135);

    if (!theApp.m_db.GetUsers(m_users, filter))
    {
        m_bUpdatingList = false;
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
        return;
    }

    for (size_t i = 0; i < m_users.size(); ++i)
    {
        const auto& u = m_users[i];
        CStringW sId;
        sId.Format(L"%d", u.userId);

        int row = m_listMaster.InsertItem(static_cast<int>(i), CString(sId));
        m_listMaster.SetItemText(row, 1, CString(u.login));
        m_listMaster.SetItemText(row, 2, CString(u.fullName));
        m_listMaster.SetItemText(row, 3, CString(u.department));
        m_listMaster.SetItemText(row, 4, CString(u.userRole));
        m_listMaster.SetItemText(row, 5, u.isActive ? _T("Да") : _T("Нет"));
        m_listMaster.SetItemText(row, 6, CString(u.createdAt));
    }

    CStringW status;
    status.Format(L"Пользователей: %zu | %s", m_users.size(),
        theApp.m_db.IsCurrentUserAdmin() ? L"Полный доступ" : L"Только чтение");
    SetStatusText(status);
    m_bUpdatingList = false;
}

void CDbBrowserDlg::LoadAuditTab(const CStringW& filter)
{
    m_bUpdatingList = true;
    ResetListColumns(m_listMaster);

    m_listMaster.InsertColumn(0, _T("ID"), LVCFMT_LEFT, 50);
    m_listMaster.InsertColumn(1, _T("Время"), LVCFMT_LEFT, 135);
    m_listMaster.InsertColumn(2, _T("СУБД-логин"), LVCFMT_LEFT, 95);
    m_listMaster.InsertColumn(3, _T("Таблица"), LVCFMT_LEFT, 125);
    m_listMaster.InsertColumn(4, _T("Операция"), LVCFMT_LEFT, 75);
    m_listMaster.InsertColumn(5, _T("ID записи"), LVCFMT_LEFT, 70);
    m_listMaster.InsertColumn(6, _T("Подробности"), LVCFMT_LEFT, 280);

    if (!theApp.m_db.GetAuditLog(m_audit, filter))
    {
        m_bUpdatingList = false;
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
        return;
    }

    for (size_t i = 0; i < m_audit.size(); ++i)
    {
        const auto& a = m_audit[i];
        CStringW sId, sRecId;
        sId.Format(L"%d", a.logId);
        sRecId.Format(L"%d", a.recordId);

        int row = m_listMaster.InsertItem(static_cast<int>(i), CString(sId));
        m_listMaster.SetItemText(row, 1, CString(a.eventTime));
        m_listMaster.SetItemText(row, 2, CString(a.dbUser));
        m_listMaster.SetItemText(row, 3, CString(a.tableName));
        m_listMaster.SetItemText(row, 4, CString(a.operation));
        m_listMaster.SetItemText(row, 5, CString(sRecId));
        m_listMaster.SetItemText(row, 6, CString(a.details));
    }

    CStringW status;
    status.Format(L"Событий аудита: %zu (запись только триггерами)", m_audit.size());
    SetStatusText(status);
    m_bUpdatingList = false;
}

void CDbBrowserDlg::LoadStatsTab()
{
    m_bUpdatingList = true;
    ResetListColumns(m_listMaster);

    m_listMaster.InsertColumn(0, _T("ID"), LVCFMT_LEFT, 50);
    m_listMaster.InsertColumn(1, _T("Логин оператора"), LVCFMT_LEFT, 120);
    m_listMaster.InsertColumn(2, _T("ФИО сотрудника"), LVCFMT_LEFT, 240);
    m_listMaster.InsertColumn(3, _T("Обработано документов"), LVCFMT_LEFT, 150);
    m_listMaster.InsertColumn(4, _T("Всего скрыто координат"), LVCFMT_LEFT, 155);

    // Получаем сводную статистику через хранимую процедуру SP_GET_OPERATOR_STATS
    if (!theApp.m_db.GetOperatorStats(m_stats))
    {
        m_bUpdatingList = false;
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
        return;
    }

    int sumDocs = 0, sumCoords = 0;
    for (size_t i = 0; i < m_stats.size(); ++i)
    {
        const auto& s = m_stats[i];
        sumDocs += s.docsCount;
        sumCoords += s.totalCoords;

        CStringW sId, sDocs, sCoords;
        sId.Format(L"%d", s.userId);
        sDocs.Format(L"%d", s.docsCount);
        sCoords.Format(L"%d", s.totalCoords);

        int row = m_listMaster.InsertItem(static_cast<int>(i), CString(sId));
        m_listMaster.SetItemText(row, 1, CString(s.login));
        m_listMaster.SetItemText(row, 2, CString(s.fullName));
        m_listMaster.SetItemText(row, 3, CString(sDocs));
        m_listMaster.SetItemText(row, 4, CString(sCoords));
    }

    CStringW status;
    status.Format(L"Итого: %d док., %d коорд.", sumDocs, sumCoords);
    SetStatusText(status);
    m_bUpdatingList = false;
}

// ============================================================================
// События переключения вкладок, выбора строки (Master-Detail) и поиска
// ============================================================================

void CDbBrowserDlg::OnTcnSelchangeTabTables(NMHDR* /*pNMHDR*/, LRESULT* pResult)
{
    m_currentTab = m_tabTables.GetCurSel();
    // Сбрасываем поисковый запрос при переходе на другую таблицу
    m_editSearch.SetWindowText(_T(""));
    UpdateTabLayoutAndButtons();
    ReloadCurrentTab();
    *pResult = 0;
}

void CDbBrowserDlg::OnLvnItemchangedListMaster(NMHDR* pNMHDR, LRESULT* pResult)
{
    *pResult = 0;

    // Реагируем только на вкладке DOCUMENTS и только когда строка реально стала выделенной
    if (m_bUpdatingList || m_currentTab != TAB_DOCUMENTS)
        return;

    auto* pNMLV = reinterpret_cast<LPNMLISTVIEW>(pNMHDR);
    if ((pNMLV->uChanged & LVIF_STATE) && (pNMLV->uNewState & LVIS_SELECTED))
    {
        int row = pNMLV->iItem;
        if (row >= 0 && static_cast<size_t>(row) < m_docs.size())
        {
            // Обновляем подчинённую таблицу FOUND_COORDINATES для выбранного документа
            LoadDetailCoordinates(m_docs[static_cast<size_t>(row)].docId);
        }
    }
}

void CDbBrowserDlg::OnBnClickedBtnSearch()
{
    ReloadCurrentTab(m_selectedDocId);
}

void CDbBrowserDlg::OnBnClickedBtnRefresh()
{
    m_editSearch.SetWindowText(_T(""));
    ReloadCurrentTab(m_selectedDocId);
}

// ============================================================================
// CRUD-операции для основной таблицы (Add / Edit / Delete / Extra)
// ============================================================================

void CDbBrowserDlg::OnBnClickedBtnAddMaster()
{
    if (m_currentTab == TAB_DOCUMENTS)
    {
        CRecordEditDlg dlg(this);
        dlg.m_title = L"Добавление документа (DOCUMENTS)";
        dlg.m_hint = L"Запись будет сохранена через хранимую процедуру SP_ADD_DOCUMENT:";
        dlg.ConfigureField(0, L"Название документа (DOC_NAME):", L"", true);
        dlg.ConfigureField(1, L"Путь к исходному файлу:", L"", false);
        dlg.ConfigureField(2, L"Путь к обезличенному файлу:", L"", false);
        dlg.ConfigureField(3, L"Исходный текст (SOURCE_TEXT):", L"", false);
        dlg.ConfigureField(4, L"Обезличенный текст (ANONYMIZED_TEXT):", L"", false);

        if (dlg.DoModal() != IDOK)
            return;

        DbDocument doc;
        doc.userId = theApp.m_db.GetCurrentUser().userId;
        doc.docName = dlg.m_fields[0].value;
        doc.sourcePath = dlg.m_fields[1].value;
        doc.resultPath = dlg.m_fields[2].value;
        doc.sourceText = dlg.m_fields[3].value;
        doc.anonymizedText = dlg.m_fields[4].value;

        int newId = 0;
        if (!theApp.m_db.AddDocument(doc, newId))
        {
            AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
            return;
        }

        ReloadCurrentTab(newId);
    }
    else if (m_currentTab == TAB_PATTERNS)
    {
        CRecordEditDlg dlg(this);
        dlg.m_title = L"Добавление шаблона (COORD_PATTERNS)";
        dlg.m_hint = L"Регулярное выражение проверяется перед сохранением в Ред БД:";
        dlg.ConfigureField(0, L"Название шаблона (уникальное):", L"", true);
        dlg.ConfigureField(1, L"Регулярное выражение (ECMAScript):", L"", true);
        dlg.ConfigureField(2, L"Маска замены (например, ***):", L"***", true);
        dlg.ConfigureField(3, L"Описание формата:", L"", false);
        dlg.m_showActiveCheck = true;
        dlg.m_activeCheckLabel = L"Шаблон активен (используется при поиске)";
        dlg.m_isActive = true;

        if (dlg.DoModal() != IDOK)
            return;

        // Проверяем корректность регулярного выражения до отправки в СУБД
        try
        {
            std::wregex testRe(dlg.m_fields[1].value.GetString());
        }
        catch (const std::regex_error&)
        {
            AfxMessageBox(_T("Ошибка в синтаксисе регулярного выражения! Проверьте скобки и спецсимволы."), MB_ICONERROR);
            return;
        }

        DbPattern pat;
        pat.patternName = dlg.m_fields[0].value;
        pat.regexExpr = dlg.m_fields[1].value;
        pat.maskStr = dlg.m_fields[2].value;
        pat.description = dlg.m_fields[3].value;
        pat.isActive = dlg.m_isActive;

        if (!theApp.m_db.AddPattern(pat))
        {
            AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
            return;
        }

        ReloadCurrentTab();
    }
    else if (m_currentTab == TAB_USERS)
    {
        CRecordEditDlg dlg(this);
        dlg.m_title = L"Добавление пользователя (USERS)";
        dlg.m_hint = L"Допустимые роли (CHECK): ADMIN, OPERATOR, AUDITOR";
        dlg.ConfigureField(0, L"Логин (уникальный):", L"", true);
        dlg.ConfigureField(1, L"Пароль:", L"", true);
        dlg.ConfigureField(2, L"ФИО сотрудника:", L"", true);
        dlg.ConfigureField(3, L"Подразделение:", L"", true);
        dlg.ConfigureComboField(4, L"Роль (привилегия):", { L"OPERATOR", L"ADMIN", L"AUDITOR" }, L"OPERATOR");
        dlg.m_showActiveCheck = true;
        dlg.m_activeCheckLabel = L"Учётная запись активна";
        dlg.m_isActive = true;

        if (dlg.DoModal() != IDOK)
            return;

        CStringW role = dlg.m_fields[4].value;
        role.Trim();
        role.MakeUpper();
        if (role != L"ADMIN" && role != L"OPERATOR" && role != L"AUDITOR")
        {
            AfxMessageBox(_T("Роль должна быть одной из трёх: ADMIN, OPERATOR или AUDITOR!"), MB_ICONWARNING);
            return;
        }

        DbUser u;
        u.login = dlg.m_fields[0].value;
        u.passwordHash = dlg.m_fields[1].value;
        u.fullName = dlg.m_fields[2].value;
        u.department = dlg.m_fields[3].value;
        u.userRole = role;
        u.isActive = dlg.m_isActive;

        if (!theApp.m_db.AddUser(u))
        {
            AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
            return;
        }

        ReloadCurrentTab();
    }
}

void CDbBrowserDlg::OnBnClickedBtnEditMaster()
{
    int row = GetSelectedRow(m_listMaster);
    if (row < 0)
    {
        AfxMessageBox(_T("Выберите запись в таблице для редактирования!"), MB_ICONWARNING);
        return;
    }

    if (m_currentTab == TAB_DOCUMENTS && static_cast<size_t>(row) < m_docs.size())
    {
        DbDocument doc = m_docs[static_cast<size_t>(row)];
        CRecordEditDlg dlg(this);
        dlg.m_title.Format(L"Редактирование документа ID %d", doc.docId);
        dlg.m_hint = L"Изменения будут зафиксированы в таблице DOCUMENTS и журнале аудита:";
        dlg.ConfigureField(0, L"Название документа (DOC_NAME):", doc.docName, true);
        dlg.ConfigureField(1, L"Путь к исходному файлу:", doc.sourcePath, false);
        dlg.ConfigureField(2, L"Путь к обезличенному файлу:", doc.resultPath, false);
        dlg.ConfigureField(3, L"Исходный текст (SOURCE_TEXT):", doc.sourceText, false);
        dlg.ConfigureField(4, L"Обезличенный текст (ANONYMIZED_TEXT):", doc.anonymizedText, false);

        if (dlg.DoModal() != IDOK)
            return;

        doc.docName = dlg.m_fields[0].value;
        doc.sourcePath = dlg.m_fields[1].value;
        doc.resultPath = dlg.m_fields[2].value;
        doc.sourceText = dlg.m_fields[3].value;
        doc.anonymizedText = dlg.m_fields[4].value;

        if (!theApp.m_db.UpdateDocument(doc))
        {
            AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
            return;
        }

        ReloadCurrentTab(doc.docId);
    }
    else if (m_currentTab == TAB_PATTERNS && static_cast<size_t>(row) < m_patterns.size())
    {
        DbPattern pat = m_patterns[static_cast<size_t>(row)];
        CRecordEditDlg dlg(this);
        dlg.m_title.Format(L"Редактирование шаблона ID %d", pat.patternId);
        dlg.m_hint = L"Отредактируйте правило поиска координат:";
        dlg.ConfigureField(0, L"Название шаблона:", pat.patternName, true);
        dlg.ConfigureField(1, L"Регулярное выражение (ECMAScript):", pat.regexExpr, true);
        dlg.ConfigureField(2, L"Маска замены:", pat.maskStr, true);
        dlg.ConfigureField(3, L"Описание формата:", pat.description, false);
        dlg.m_showActiveCheck = true;
        dlg.m_activeCheckLabel = L"Шаблон активен (используется при поиске)";
        dlg.m_isActive = pat.isActive;

        if (dlg.DoModal() != IDOK)
            return;

        try
        {
            std::wregex testRe(dlg.m_fields[1].value.GetString());
        }
        catch (const std::regex_error&)
        {
            AfxMessageBox(_T("Ошибка в синтаксисе регулярного выражения!"), MB_ICONERROR);
            return;
        }

        pat.patternName = dlg.m_fields[0].value;
        pat.regexExpr = dlg.m_fields[1].value;
        pat.maskStr = dlg.m_fields[2].value;
        pat.description = dlg.m_fields[3].value;
        pat.isActive = dlg.m_isActive;

        if (!theApp.m_db.UpdatePattern(pat))
        {
            AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
            return;
        }

        ReloadCurrentTab();
    }
    else if (m_currentTab == TAB_USERS && static_cast<size_t>(row) < m_users.size())
    {
        DbUser u = m_users[static_cast<size_t>(row)];
        CRecordEditDlg dlg(this);
        dlg.m_title.Format(L"Редактирование пользователя ID %d", u.userId);
        dlg.m_hint = L"Допустимые роли: ADMIN, OPERATOR, AUDITOR";
        dlg.ConfigureField(0, L"Логин:", u.login, true);
        dlg.ConfigureField(1, L"Пароль:", u.passwordHash, true);
        dlg.ConfigureField(2, L"ФИО сотрудника:", u.fullName, true);
        dlg.ConfigureField(3, L"Подразделение:", u.department, true);
        dlg.ConfigureComboField(4, L"Роль (привилегия):", { L"OPERATOR", L"ADMIN", L"AUDITOR" }, u.userRole);
        dlg.m_showActiveCheck = true;
        dlg.m_activeCheckLabel = L"Учётная запись активна";
        dlg.m_isActive = u.isActive;

        if (dlg.DoModal() != IDOK)
            return;

        CStringW role = dlg.m_fields[4].value;
        role.Trim();
        role.MakeUpper();
        if (role != L"ADMIN" && role != L"OPERATOR" && role != L"AUDITOR")
        {
            AfxMessageBox(_T("Роль должна быть одной из трёх: ADMIN, OPERATOR или AUDITOR!"), MB_ICONWARNING);
            return;
        }

        u.login = dlg.m_fields[0].value;
        u.passwordHash = dlg.m_fields[1].value;
        u.fullName = dlg.m_fields[2].value;
        u.department = dlg.m_fields[3].value;
        u.userRole = role;
        u.isActive = dlg.m_isActive;

        if (!theApp.m_db.UpdateUser(u))
        {
            AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
            return;
        }

        ReloadCurrentTab();
    }
}

void CDbBrowserDlg::OnBnClickedBtnDelMaster()
{
    int row = GetSelectedRow(m_listMaster);
    if (row < 0)
    {
        AfxMessageBox(_T("Выберите запись для удаления!"), MB_ICONWARNING);
        return;
    }

    if (m_currentTab == TAB_DOCUMENTS && static_cast<size_t>(row) < m_docs.size())
    {
        const auto& doc = m_docs[static_cast<size_t>(row)];
        CString msg;
        msg.Format(
            _T("Удалить документ «%s» (ID %d)?\n\n")
            _T("Внимание: все связанные координаты в таблице FOUND_COORDINATES будут удалены каскадно (ON DELETE CASCADE)."),
            CString(doc.docName).GetString(), doc.docId);

        if (AfxMessageBox(msg, MB_YESNO | MB_ICONQUESTION) != IDYES)
            return;

        if (!theApp.m_db.DeleteDocument(doc.docId))
        {
            AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
            return;
        }

        ReloadCurrentTab();
    }
    else if (m_currentTab == TAB_PATTERNS && static_cast<size_t>(row) < m_patterns.size())
    {
        const auto& pat = m_patterns[static_cast<size_t>(row)];
        CString msg;
        msg.Format(_T("Удалить шаблон «%s» (ID %d)?"), CString(pat.patternName).GetString(), pat.patternId);

        if (AfxMessageBox(msg, MB_YESNO | MB_ICONQUESTION) != IDYES)
            return;

        if (!theApp.m_db.DeletePattern(pat.patternId))
        {
            AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
            return;
        }

        ReloadCurrentTab();
    }
    else if (m_currentTab == TAB_USERS && static_cast<size_t>(row) < m_users.size())
    {
        const auto& u = m_users[static_cast<size_t>(row)];
        // Запрещаем администратору удалить собственную текущую учётную запись
        if (u.userId == theApp.m_db.GetCurrentUser().userId)
        {
            AfxMessageBox(_T("Нельзя удалить текущего авторизованного пользователя!"), MB_ICONWARNING);
            return;
        }

        CString msg;
        msg.Format(_T("Удалить пользователя «%s» (%s)?"),
            CString(u.fullName).GetString(), CString(u.login).GetString());

        if (AfxMessageBox(msg, MB_YESNO | MB_ICONQUESTION) != IDYES)
            return;

        if (!theApp.m_db.DeleteUser(u.userId))
        {
            AfxMessageBox(
                CString(theApp.m_db.GetLastError()) +
                _T("\n\nПодсказка: пользователя, за которым закреплены документы, удалить нельзя (ссылочная целостность FK_DOCS_USER). Вы можете заблокировать его через «Изменить»."),
                MB_ICONERROR);
            return;
        }

        ReloadCurrentTab();
    }
}

void CDbBrowserDlg::OnBnClickedBtnExtraMaster()
{
    if (m_currentTab == TAB_DOCUMENTS)
    {
        int row = GetSelectedRow(m_listMaster);
        if (row < 0 || static_cast<size_t>(row) >= m_docs.size())
        {
            AfxMessageBox(_T("Выберите документ для просмотра исходного и обезличенного текста!"), MB_ICONWARNING);
            return;
        }

        const auto& d = m_docs[static_cast<size_t>(row)];
        // Ограничиваем длину предпросмотра, чтобы окно сообщения поместилось на экране
        CStringW src = (d.sourceText.GetLength() > 500) ? d.sourceText.Left(500) + L"..." : d.sourceText;
        CStringW anon = (d.anonymizedText.GetLength() > 500) ? d.anonymizedText.Left(500) + L"..." : d.anonymizedText;

        CStringW preview;
        preview.Format(
            L"Документ: %s (ID %d)\nОператор: %s | Координат скрыто: %d\n\n"
            L"--- ИСХОДНЫЙ ТЕКСТ ---\n%s\n\n"
            L"--- ОБЕЗЛИЧЕННЫЙ ТЕКСТ ---\n%s",
            d.docName.GetString(), d.docId, d.userLogin.GetString(), d.coordsCount,
            src.IsEmpty() ? L"(пусто)" : src.GetString(),
            anon.IsEmpty() ? L"(пусто)" : anon.GetString());

        AfxMessageBox(CString(preview), MB_ICONINFORMATION | MB_OK);
    }
    else if (m_currentTab == TAB_STATS)
    {
        ExportStatsToCsv();
    }
}

void CDbBrowserDlg::ExportStatsToCsv()
{
    if (m_stats.empty())
    {
        AfxMessageBox(_T("Нет данных для экспорта отчёта."), MB_ICONWARNING);
        return;
    }

    CFileDialog saveDlg(FALSE, _T("csv"), _T("operator_stats_report.csv"),
        OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT,
        _T("Таблица CSV для Excel (*.csv)|*.csv|Все файлы (*.*)|*.*||"),
        this);

    if (saveDlg.DoModal() != IDOK)
        return;

    std::ofstream out(saveDlg.GetPathName().GetString(), std::ios::binary | std::ios::out);
    if (!out.is_open())
    {
        AfxMessageBox(_T("Не удалось создать файл отчёта!"), MB_ICONERROR);
        return;
    }

    // Записываем маркер UTF-8 BOM, чтобы Microsoft Excel автоматически распознал кириллицу
    const unsigned char utf8Bom[3] = { 0xEF, 0xBB, 0xBF };
    out.write(reinterpret_cast<const char*>(utf8Bom), 3);

    // Заголовок таблицы с разделителем «;» (стандарт русской локали Excel)
    out << WideToUtf8(L"ID;Логин;ФИО сотрудника;Обработано документов;Всего скрыто координат\r\n");

    for (const auto& s : m_stats)
    {
        CStringW line;
        line.Format(L"%d;%s;%s;%d;%d\r\n",
            s.userId,
            EscapeCsvCell(s.login).GetString(),
            EscapeCsvCell(s.fullName).GetString(),
            s.docsCount,
            s.totalCoords);
        out << WideToUtf8(line);
    }

    out.close();

    CString msg;
    msg.Format(_T("Отчёт успешно экспортирован!\n\n%s"), saveDlg.GetPathName().GetString());
    AfxMessageBox(msg, MB_ICONINFORMATION);
}

// ============================================================================
// CRUD-операции для подчинённой таблицы FOUND_COORDINATES (Detail)
// ============================================================================

void CDbBrowserDlg::OnBnClickedBtnAddDetail()
{
    if (m_selectedDocId <= 0)
    {
        AfxMessageBox(_T("Сначала выберите документ в верхней таблице!"), MB_ICONWARNING);
        return;
    }

    CRecordEditDlg dlg(this);
    dlg.m_title.Format(L"Добавить координату в документ ID %d", m_selectedDocId);
    dlg.m_hint = L"После добавления триггер TRG_COORDS_RECALC автоматически обновит счётчик:";
    dlg.ConfigureField(0, L"Найденная координата (RAW_COORD):", L"", true);
    dlg.ConfigureField(1, L"Применённая маска (MASK_APPLIED):", L"***", true);
    dlg.ConfigureField(2, L"Позиция в тексте (POS_IN_TEXT, число):", L"0", true, true);
    dlg.ConfigureField(3, L"ID шаблона (PATTERN_ID, 0 — без шаблона):", L"0", false, true);

    if (dlg.DoModal() != IDOK)
        return;

    DbFoundCoord fc;
    fc.docId = m_selectedDocId;
    fc.rawCoord = dlg.m_fields[0].value;
    fc.maskApplied = dlg.m_fields[1].value;
    fc.posInText = _wtoi(dlg.m_fields[2].value.GetString());
    fc.patternId = dlg.m_fields[3].value.IsEmpty() ? 0 : _wtoi(dlg.m_fields[3].value.GetString());

    if (!theApp.m_db.AddFoundCoordinate(fc))
    {
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
        return;
    }

    // Перечитываем всю вкладку, сохраняя выделение на текущем документе,
    // чтобы сразу увидеть обновлённое триггером поле COORDS_COUNT
    ReloadCurrentTab(m_selectedDocId);
}

void CDbBrowserDlg::OnBnClickedBtnEditDetail()
{
    int row = GetSelectedRow(m_listDetail);
    if (row < 0 || static_cast<size_t>(row) >= m_coords.size())
    {
        AfxMessageBox(_T("Выберите координату в нижней таблице для редактирования!"), MB_ICONWARNING);
        return;
    }

    DbFoundCoord fc = m_coords[static_cast<size_t>(row)];
    CStringW posStr;
    posStr.Format(L"%d", fc.posInText);

    CRecordEditDlg dlg(this);
    dlg.m_title.Format(L"Редактирование координаты ID %d", fc.coordId);
    dlg.m_hint = L"Измените данные найденной координаты:";
    dlg.ConfigureField(0, L"Найденная координата (RAW_COORD):", fc.rawCoord, true);
    dlg.ConfigureField(1, L"Применённая маска (MASK_APPLIED):", fc.maskApplied, true);
    dlg.ConfigureField(2, L"Позиция в тексте (POS_IN_TEXT, число):", posStr, true, true);

    if (dlg.DoModal() != IDOK)
        return;

    fc.rawCoord = dlg.m_fields[0].value;
    fc.maskApplied = dlg.m_fields[1].value;
    fc.posInText = _wtoi(dlg.m_fields[2].value.GetString());

    if (!theApp.m_db.UpdateFoundCoordinate(fc))
    {
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
        return;
    }

    LoadDetailCoordinates(m_selectedDocId);
}

void CDbBrowserDlg::OnBnClickedBtnDelDetail()
{
    int row = GetSelectedRow(m_listDetail);
    if (row < 0 || static_cast<size_t>(row) >= m_coords.size())
    {
        AfxMessageBox(_T("Выберите координату в нижней таблице для удаления!"), MB_ICONWARNING);
        return;
    }

    const auto& fc = m_coords[static_cast<size_t>(row)];
    CString msg;
    msg.Format(_T("Удалить запись о координате «%s» (ID %d)?"),
        CString(fc.rawCoord).GetString(), fc.coordId);

    if (AfxMessageBox(msg, MB_YESNO | MB_ICONQUESTION) != IDYES)
        return;

    if (!theApp.m_db.DeleteFoundCoordinate(fc.coordId))
    {
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR);
        return;
    }

    // Перезагружаем вкладку с сохранением текущего документа — счётчик COORDS_COUNT уменьшится сам
    ReloadCurrentTab(m_selectedDocId);
}