// ============================================================================
// GeoAnonymizerDlg.h — главное окно обезличивания текстовых файлов с БД
// ============================================================================
#pragma once
#include <vector>
#include <string>
#include "DatabaseManager.h"

// Вспомогательная структура для одной найденной координаты в тексте
struct MatchedCoord
{
    size_t   pos = 0;         // Начальная позиция совпадения в тексте
    size_t   len = 0;         // Длина найденной подстроки
    int      patternId = 0;   // ID сработавшего шаблона из COORD_PATTERNS
    CStringW patternName;     // Название формата для наглядного показа в списке
    CStringW rawCoord;        // Исходный текст найденной координаты
    CStringW maskStr;         // Маска замены (например, *** или [UTM_MASKED])
};

class CGeoAnonymizerDlg : public CDialogEx
{
public:
    CGeoAnonymizerDlg(CWnd* pParent = nullptr);

#ifdef AFX_DESIGN_TIME
    enum { IDD = IDD_GEOANONYMIZER_DIALOG };
#endif

protected:
    virtual void DoDataExchange(CDataExchange* pDX) override;
    // Инициализация окна: установка иконки, вывод пользователя и загрузка правил из БД
    virtual BOOL OnInitDialog() override;

protected:
    HICON m_hIcon;

    DECLARE_MESSAGE_MAP()

public:
    CString  m_strSourcePath;   // Полный путь к открытому исходному файлу
    CString  m_strResultPath;   // Полный путь к сохранённому файлу

    CEdit    m_editSource;      // Поле отображения пути к исходному файлу
    CListBox m_listCoords;      // Список найденных координат

    // Обработчики кнопок интерфейса
    afx_msg void OnBnClickedBtnOpen();
    afx_msg void OnBnClickedBtnShowCoords();
    afx_msg void OnBnClickedBtnAnonymize();
    afx_msg void OnBnClickedBtnOpenDb();
    afx_msg void OnBnClickedBtnSwitchUser();

private:
    std::vector<DbPattern>    m_activePatterns; // Активные шаблоны из COORD_PATTERNS
    std::vector<MatchedCoord> m_foundCoords;    // Найденные координаты последнего анализа

    // Загружает актуальные активные шаблоны из БД и обновляет строку статуса
    void ReloadPatternsFromDb();

    // Выполняет поиск и замену координат в строке по всем активным шаблонам из БД
    bool AnalyzeAndAnonymize(const std::wstring& text,
        std::vector<MatchedCoord>& outMatches,
        std::wstring& outAnonymized) const;

    // Безопасное чтение текстового файла (поддержка UTF-8 и Windows-1251)
    bool ReadFileToWString(const CString& path, std::wstring& outText) const;

    // Сохранение обезличенного текста в файл в кодировке UTF-8
    bool WriteWStringToUtf8File(const CString& path, const std::wstring& text) const;

    // Извлекает только имя файла из полного пути
    CStringW GetFilenameFromPath(const CString& path) const;
};