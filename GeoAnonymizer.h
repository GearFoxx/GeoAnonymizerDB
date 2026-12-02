// GeoAnonymizer.h: главный файл заголовка для приложения GeoAnonymizer
#pragma once

#ifndef __AFXWIN_H__
#error "включить pch.h до включения этого файла в PCH"
#endif

#include "resource.h"         // Идентификаторы ресурсов (диалогов и кнопок)
#include "DatabaseManager.h"  // Модуль работы с Ред Базой Данных через ODBC

class CGeoAnonymizerApp : public CWinApp
{
public:
    CGeoAnonymizerApp();

    // Единый менеджер подключения к Ред БД для всех окон приложения
    CDatabaseManager m_db;

public:
    virtual BOOL InitInstance() override;

    DECLARE_MESSAGE_MAP()
};

extern CGeoAnonymizerApp theApp;