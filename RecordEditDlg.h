// ============================================================================
// RecordEditDlg.h — универсальная форма ввода и редактирования записей БД
// Автоматически настраивает подписи, видимость полей и проверку ввода
// под таблицы DOCUMENTS, FOUND_COORDINATES, COORD_PATTERNS и USERS
// ============================================================================
#pragma once
#include "afxdialogex.h"
#include "resource.h"
#include <vector>

// Описание одного поля формы (настройка перед показом диалога)
struct EditFieldConfig
{
    std::vector<CStringW> comboOptions; // Если не пусто — поле рисуется как выпадающий список
    bool     visible = false;   // Отображать ли поле в окне
    CStringW label;               // Подпись над полем ввода
    CStringW value;               // Начальное (и итоговое после ОК) значение
    bool     required = false;   // Запретить ли сохранение пустого поля
    bool     isInteger = false;   // Проверять ли, что введено целое число >= 0
};

class CRecordEditDlg : public CDialogEx
{
    DECLARE_DYNAMIC(CRecordEditDlg)

public:
    explicit CRecordEditDlg(CWnd* pParent = nullptr);
    virtual ~CRecordEditDlg() = default;

#ifdef AFX_DESIGN_TIME
    enum { IDD = IDD_RECORD_EDIT_DIALOG };
#endif

    // Параметры настройки формы, которые задаются перед вызовом DoModal()
    CStringW        m_title;                              // Заголовок окна
    CStringW        m_hint;                               // Подсказка в верхней части
    EditFieldConfig m_fields[5];                          // Конфигурация до 5 текстовых полей
    bool            m_showActiveCheck = false;           // Показывать ли флажок активности
    CStringW        m_activeCheckLabel = L"Запись активна";
    bool            m_isActive = true;            // Состояние флажка (IS_ACTIVE)

    // Удобный помощник для быстрой настройки одного поля в одну строку
    void ConfigureField(int index,
        const CStringW& label,
        const CStringW& initialValue,
        bool required = true,
        bool isInteger = false);

    // Настройка 5-го поля (index = 4) в виде выпадающего списка без ручного ввода
    void ConfigureComboField(int index,
        const CStringW& label,
        const std::vector<CStringW>& options,
        const CStringW& selectedValue);

protected:
    virtual void DoDataExchange(CDataExchange* pDX) override;
    // При открытии окна применяем заголовки и скрываем неиспользуемые поля
    virtual BOOL OnInitDialog() override;
    // При нажатии «Сохранить» проверяем обязательные поля и числовой формат
    virtual void OnOK() override;

    DECLARE_MESSAGE_MAP()
};