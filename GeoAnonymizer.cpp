// GeoAnonymizer.cpp: точка входа и сценарий запуска приложения GeoAnonymizer
#include "pch.h"
#include "framework.h"
#include "GeoAnonymizer.h"
#include "LoginDlg.h"
#include "GeoAnonymizerDlg.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

BEGIN_MESSAGE_MAP(CGeoAnonymizerApp, CWinApp)
    ON_COMMAND(ID_HELP, &CWinApp::OnHelp)
END_MESSAGE_MAP()

CGeoAnonymizerApp::CGeoAnonymizerApp()
{
    m_dwRestartManagerSupportFlags = AFX_RESTART_MANAGER_SUPPORT_RESTART;
}

CGeoAnonymizerApp theApp;

BOOL CGeoAnonymizerApp::InitInstance()
{
    INITCOMMONCONTROLSEX InitCtrls;
    InitCtrls.dwSize = sizeof(InitCtrls);
    InitCtrls.dwICC = ICC_WIN95_CLASSES;
    InitCommonControlsEx(&InitCtrls);

    CWinApp::InitInstance();
    AfxEnableControlContainer();

    CShellManager* pShellManager = new CShellManager;
    CMFCVisualManager::SetDefaultManager(RUNTIME_CLASS(CMFCVisualManagerWindows));

    SetRegistryKey(_T("GeoAnonymizer — Ред База Данных"));

    // ------------------------------------------------------------------------
    // Шаг 1: Первичное подключение к системному DSN «GeoAnonymizerDB»
    // ------------------------------------------------------------------------
    if (!m_db.Connect(L"GeoAnonymizerDB", L"SYSDBA", L"8013"))
    {
        CString msg;
        msg.Format(
            _T("Не удалось подключиться к Ред Базе Данных!\n\n%s\n\n")
            _T("Проверьте, запущена ли служба RedDatabase Server и настроен ли системный DSN «GeoAnonymizerDB» (x64)."),
            CString(m_db.GetLastError()).GetString());
        AfxMessageBox(msg, MB_ICONERROR | MB_OK);

        delete pShellManager;
        return FALSE;
    }

    // ------------------------------------------------------------------------
    // Шаг 2: Авторизация пользователя и переключение на роль СУБД
    // ------------------------------------------------------------------------
    CLoginDlg loginDlg;
    if (loginDlg.DoModal() != IDOK)
    {
        // Пользователь нажал «Отмена» — корректно закрываем соединение и выходим
        m_db.Disconnect();
        delete pShellManager;
        return FALSE;
    }

    // ------------------------------------------------------------------------
    // Шаг 3: Запуск главного окна приложения после успешного входа
    // ------------------------------------------------------------------------
    CGeoAnonymizerDlg dlg;
    m_pMainWnd = &dlg;
    dlg.DoModal();

    // Гарантированно освобождаем соединение ODBC перед завершением программы
    m_db.Disconnect();

    if (pShellManager != nullptr)
    {
        delete pShellManager;
    }

#if !defined(_AFXDLL) && !defined(_AFX_NO_MFC_CONTROLS_IN_DIALOGS)
    ControlBarCleanUp();
#endif

    return FALSE;
}