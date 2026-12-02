// ============================================================================
// DbBrowserDlg.h — единое окно просмотра, поиска, редактирования всех 5 таблиц
// Ред Базы Данных, подчинённой формы Master-Detail и сводного отчёта
// ============================================================================
#pragma once
#include "afxdialogex.h"
#include "resource.h"
#include "DatabaseManager.h"
#include <vector>

class CDbBrowserDlg : public CDialogEx
{
    DECLARE_DYNAMIC(CDbBrowserDlg)

public:
    explicit CDbBrowserDlg(CWnd* pParent = nullptr);
    virtual ~CDbBrowserDlg() = default;

#ifdef AFX_DESIGN_TIME
    enum { IDD = IDD_DB_BROWSER_DIALOG };
#endif

protected:
    virtual void DoDataExchange(CDataExchange* pDX) override;
    // Настраиваем вкладки, стили таблиц, геометрию Master-Detail и загружаем данные
    virtual BOOL OnInitDialog() override;
    // Нажатие Enter в поле поиска запускает поиск, а не закрывает окно
    virtual void OnOK() override;

    DECLARE_MESSAGE_MAP()

private:
    // Индексы вкладок элемента CTabCtrl
    enum TabIndex
    {
        TAB_DOCUMENTS = 0,  // Главная (DOCUMENTS) + подчинённая (FOUND_COORDINATES)
        TAB_PATTERNS = 1,  // Справочник регулярных выражений (COORD_PATTERNS)
        TAB_USERS = 2,  // Пользователи и роли безопасности (USERS)
        TAB_AUDIT = 3,  // Журнал аудита, заполняемый триггерами (AUDIT_LOG)
        TAB_STATS = 4   // Сводный отчёт из хранимой процедуры SP_GET_OPERATOR_STATS
    };

    // Элементы управления интерфейса
    CTabCtrl  m_tabTables;      // Панель вкладок переключения между таблицами
    CListCtrl m_listMaster;     // Верхняя (основная) таблица
    CListCtrl m_listDetail;     // Нижняя (подчинённая) таблица FOUND_COORDINATES
    CEdit     m_editSearch;     // Строка поиска / фильтрации записей

    // Сохранённые прямоугольники для автоматического растягивания верхней таблицы,
    // когда на вкладках 1..4 нижняя подчинённая таблица скрыта
    CRect m_rcMasterSmall;      // Размер таблицы DOCUMENTS (вместе с подчинённой)
    CRect m_rcMasterLarge;      // Увеличенный размер на весь экран для остальных вкладок

    // Локальные буферы данных, соответствующие текущим строкам на экране
    std::vector<DbDocument>     m_docs;
    std::vector<DbFoundCoord>   m_coords;
    std::vector<DbPattern>      m_patterns;
    std::vector<DbUser>         m_users;
    std::vector<DbAuditEntry>   m_audit;
    std::vector<DbOperatorStat> m_stats;

    int  m_currentTab = TAB_DOCUMENTS; // Номер активной вкладки
    int  m_selectedDocId = -1;            // ID выбранного документа для Master-Detail
    bool m_bUpdatingList = false;         // Флаг защиты от лишних срабатываний LVN_ITEMCHANGED

    // --- Вспомогательные методы настройки и загрузки данных ---
    void UpdateTabLayoutAndButtons();        // Скрывает/показывает кнопки и подчинённую форму
    void ReloadCurrentTab(int keepDocId = -1); // Перечитывает активную таблицу из Ред БД
    void LoadDocumentsTab(const CStringW& filter, int keepDocId);
    void LoadDetailCoordinates(int docId);   // Подгружает координаты выбранного документа
    void LoadPatternsTab(const CStringW& filter);
    void LoadUsersTab(const CStringW& filter);
    void LoadAuditTab(const CStringW& filter);
    void LoadStatsTab();

    // Очищает все столбцы и строки списка перед переключением таблицы
    void ResetListColumns(CListCtrl& list);
    // Возвращает индекс выделенной строки в списке (или -1, если ничего не выбрано)
    int  GetSelectedRow(const CListCtrl& list) const;
    // Обновляет строку состояния в правом верхнем углу окна
    void SetStatusText(const CStringW& text);
    // Экспорт отчёта SP_GET_OPERATOR_STATS в CSV-файл с поддержкой кириллицы в Excel
    void ExportStatsToCsv();

    // --- Обработчики событий элементов управления ---
    afx_msg void OnTcnSelchangeTabTables(NMHDR* pNMHDR, LRESULT* pResult);
    afx_msg void OnLvnItemchangedListMaster(NMHDR* pNMHDR, LRESULT* pResult);
    afx_msg void OnBnClickedBtnSearch();
    afx_msg void OnBnClickedBtnRefresh();
    afx_msg void OnBnClickedBtnAddMaster();
    afx_msg void OnBnClickedBtnEditMaster();
    afx_msg void OnBnClickedBtnDelMaster();
    afx_msg void OnBnClickedBtnExtraMaster();
    afx_msg void OnBnClickedBtnAddDetail();
    afx_msg void OnBnClickedBtnEditDetail();
    afx_msg void OnBnClickedBtnDelDetail();
};