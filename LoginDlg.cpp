// ============================================================================
// LoginDlg.cpp — реализация проверки учётных данных и ролевого подключения
// ============================================================================
#include "pch.h"
#include "GeoAnonymizer.h"
#include "LoginDlg.h"

IMPLEMENT_DYNAMIC(CLoginDlg, CDialogEx)

CLoginDlg::CLoginDlg(CWnd* pParent /*=nullptr*/)
    : CDialogEx(IDD_LOGIN_DIALOG, pParent)
{
}

void CLoginDlg::DoDataExchange(CDataExchange* pDX)
{
    CDialogEx::DoDataExchange(pDX);
    // Переносим текст между полями ввода и переменными m_strLogin / m_strPassword
    DDX_Text(pDX, IDC_EDIT_LOGIN, m_strLogin);
    DDX_Text(pDX, IDC_EDIT_PASSWORD, m_strPassword);
}

BEGIN_MESSAGE_MAP(CLoginDlg, CDialogEx)
END_MESSAGE_MAP()

void CLoginDlg::OnOK()
{
    // Считываем значения из текстовых полей диалога в переменные класса
    UpdateData(TRUE);

    // Убираем случайные пробелы по краям логина
    m_strLogin.Trim();

    // Проверка на пустой ввод (требование защиты от некорректных действий пользователя)
    if (m_strLogin.IsEmpty() || m_strPassword.IsEmpty())
    {
        AfxMessageBox(_T("Введите логин и пароль!"), MB_ICONWARNING | MB_OK);
        return;
    }

    // Проверяем учётные данные в таблице USERS и переключаем сеанс на роль СУБД
    DbUser loggedUser;
    if (!theApp.m_db.AuthenticateUser(CStringW(m_strLogin), CStringW(m_strPassword), loggedUser))
    {
        // Выводим точную причину отказа (неверный пароль, блокировка или ошибка БД)
        AfxMessageBox(CString(theApp.m_db.GetLastError()), MB_ICONERROR | MB_OK);
        return;
    }

    // Авторизация успешна — закрываем окно входа с кодом IDOK
    CDialogEx::OnOK();
}