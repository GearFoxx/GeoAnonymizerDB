// ============================================================================
// RecordEditDlg.cpp — реализация формы ввода/редактирования с валидацией
// ============================================================================
#include "pch.h"
#include "RecordEditDlg.h"
#include <cwctype>  // Функция iswdigit для проверки целочисленного ввода

IMPLEMENT_DYNAMIC(CRecordEditDlg, CDialogEx)

namespace
{
    // Массивы ID подписей и полей ввода для удобной работы в цикле (0..4)
    const int kLabelIds[5] = {
        IDC_LBL_FIELD1, IDC_LBL_FIELD2, IDC_LBL_FIELD3, IDC_LBL_FIELD4, IDC_LBL_FIELD5
    };
    const int kEditIds[5] = {
        IDC_EDIT_FIELD1, IDC_EDIT_FIELD2, IDC_EDIT_FIELD3, IDC_EDIT_FIELD4, IDC_EDIT_FIELD5
    };
}

CRecordEditDlg::CRecordEditDlg(CWnd* pParent /*=nullptr*/)
    : CDialogEx(IDD_RECORD_EDIT_DIALOG, pParent)
{
}

void CRecordEditDlg::ConfigureField(int index,
    const CStringW& label,
    const CStringW& initialValue,
    bool required,
    bool isInteger)
{
    // Защита от выхода за пределы массива из 5 полей
    if (index < 0 || index >= 5)
        return;

    m_fields[index].visible = true;
    m_fields[index].label = label;
    m_fields[index].value = initialValue;
    m_fields[index].required = required;
    m_fields[index].isInteger = isInteger;
}

void CRecordEditDlg::ConfigureComboField(int index,
    const CStringW& label,
    const std::vector<CStringW>& options,
    const CStringW& selectedValue)
{
    if (index < 0 || index >= 5)
        return;

    m_fields[index].visible = true;
    m_fields[index].label = label;
    m_fields[index].value = selectedValue;
    m_fields[index].required = true;
    m_fields[index].isInteger = false;
    m_fields[index].comboOptions = options;
}

void CRecordEditDlg::DoDataExchange(CDataExchange* pDX)
{
    CDialogEx::DoDataExchange(pDX);
}

BEGIN_MESSAGE_MAP(CRecordEditDlg, CDialogEx)
END_MESSAGE_MAP()

BOOL CRecordEditDlg::OnInitDialog()
{
    CDialogEx::OnInitDialog();

    // Устанавливаем заголовок окна и верхнюю подсказку
    if (!m_title.IsEmpty())
        SetWindowText(CString(m_title));
    if (!m_hint.IsEmpty())
        SetDlgItemText(IDC_STATIC_EDIT_HINT, CString(m_hint));

    // Настраиваем каждое из 5 полей: показываем нужные и скрываем лишние
    for (int i = 0; i < 5; ++i)
    {
        CWnd* pLbl = GetDlgItem(kLabelIds[i]);
        CWnd* pEdit = GetDlgItem(kEditIds[i]);

        if (m_fields[i].visible)
        {
            if (pLbl)
            {
                pLbl->SetWindowText(CString(m_fields[i].label));
                pLbl->ShowWindow(SW_SHOW);
            }
            if (pEdit)
            {
                pEdit->SetWindowText(CString(m_fields[i].value));
                pEdit->ShowWindow(SW_SHOW);
            }
        }
        else
        {
            // Скрываем неиспользуемую пару «подпись + поле ввода»
            if (pLbl)  pLbl->ShowWindow(SW_HIDE);
            if (pEdit) pEdit->ShowWindow(SW_HIDE);
        }
    }

    // Если для 5-го поля (индекс 4) задан список вариантов — показываем ComboBox вместо Edit
    auto* pCombo = static_cast<CComboBox*>(GetDlgItem(IDC_COMBO_FIELD5));
    CWnd* pEdit5 = GetDlgItem(IDC_EDIT_FIELD5);
    if (pCombo && pEdit5)
    {
        if (m_fields[4].visible && !m_fields[4].comboOptions.empty())
        {
            pEdit5->ShowWindow(SW_HIDE);
            pCombo->ShowWindow(SW_SHOW);
            pCombo->ResetContent();

            int selIdx = 0;
            for (size_t k = 0; k < m_fields[4].comboOptions.size(); ++k)
            {
                pCombo->AddString(CString(m_fields[4].comboOptions[k]));
                if (m_fields[4].comboOptions[k].CompareNoCase(m_fields[4].value) == 0)
                    selIdx = static_cast<int>(k);
            }
            pCombo->SetCurSel(selIdx);
        }
        else
        {
            pCombo->ShowWindow(SW_HIDE);
        }
    }

    // Настраиваем флажок активности (используется в USERS и COORD_PATTERNS)
    CWnd* pChk = GetDlgItem(IDC_CHK_ACTIVE);
    if (pChk)
    {
        if (m_showActiveCheck)
        {
            pChk->SetWindowText(CString(m_activeCheckLabel));
            pChk->ShowWindow(SW_SHOW);
            CheckDlgButton(IDC_CHK_ACTIVE, m_isActive ? BST_CHECKED : BST_UNCHECKED);
        }
        else
        {
            pChk->ShowWindow(SW_HIDE);
        }
    }

    return TRUE;
}

void CRecordEditDlg::OnOK()
{
    // Считываем и проверяем все видимые поля до закрытия окна
    for (int i = 0; i < 5; ++i)
    {
        if (!m_fields[i].visible)
            continue;

        // Если 5-е поле работает в режиме выпадающего списка — читаем выбранный пункт
        if (i == 4 && !m_fields[4].comboOptions.empty())
        {
            auto* pCombo = static_cast<CComboBox*>(GetDlgItem(IDC_COMBO_FIELD5));
            int sel = pCombo ? pCombo->GetCurSel() : CB_ERR;
            if (sel != CB_ERR)
            {
                CString chosen;
                pCombo->GetLBText(sel, chosen);
                m_fields[4].value = CStringW(chosen);
            }
            continue;
        }

        CString rawText;
        GetDlgItemText(kEditIds[i], rawText);
        CStringW val(rawText);

        // Проверяем заполненность обязательного поля по копии без крайних пробелов
        CStringW trimmed = val;
        trimmed.Trim();

        if (m_fields[i].required && trimmed.IsEmpty())
        {
            CString msg;
            msg.Format(_T("Поле «%s» обязательно для заполнения!"), CString(m_fields[i].label).GetString());
            AfxMessageBox(msg, MB_ICONWARNING | MB_OK);
            // Переводим курсор сразу в незаполненное поле
            if (CWnd* pEdit = GetDlgItem(kEditIds[i]))
                pEdit->SetFocus();
            return;
        }

        // Если поле числовое (например, POS_IN_TEXT или PATTERN_ID) — проверяем, что там только цифры
        if (m_fields[i].isInteger && !trimmed.IsEmpty())
        {
            bool allDigits = true;
            for (int k = 0; k < trimmed.GetLength(); ++k)
            {
                if (!iswdigit(trimmed[k]))
                {
                    allDigits = false;
                    break;
                }
            }

            if (!allDigits)
            {
                CString msg;
                msg.Format(_T("В поле «%s» нужно ввести целое неотрицательное число (0, 1, 2...)."),
                    CString(m_fields[i].label).GetString());
                AfxMessageBox(msg, MB_ICONWARNING | MB_OK);
                if (CWnd* pEdit = GetDlgItem(kEditIds[i]))
                    pEdit->SetFocus();
                return;
            }
            val = trimmed;
        }

        // Сохраняем прошедшее проверку значение обратно в структуру поля
        m_fields[i].value = val;
    }

    // Считываем состояние флажка активности
    if (m_showActiveCheck)
    {
        m_isActive = (IsDlgButtonChecked(IDC_CHK_ACTIVE) == BST_CHECKED);
    }

    // Все проверки пройдены — закрываем форму с кодом IDOK
    CDialogEx::OnOK();
}