// ============================================================================
// LoginDlg.h — диалоговое окно аутентификации пользователя по таблице USERS
// ============================================================================
#pragma once
#include "afxdialogex.h"
#include "resource.h"

class CLoginDlg : public CDialogEx
{
    DECLARE_DYNAMIC(CLoginDlg)

public:
    explicit CLoginDlg(CWnd* pParent = nullptr);
    virtual ~CLoginDlg() = default;

#ifdef AFX_DESIGN_TIME
    enum { IDD = IDD_LOGIN_DIALOG };
#endif

protected:
    // Связывает поля ввода диалога с переменными класса
    virtual void DoDataExchange(CDataExchange* pDX) override;

    // Перехватываем нажатие кнопки «Войти» для проверки логина и пароля в Ред БД
    virtual void OnOK() override;

    DECLARE_MESSAGE_MAP()

private:
    CString m_strLogin;      // Введённый пользователем логин
    CString m_strPassword;   // Введённый пользователем пароль
};