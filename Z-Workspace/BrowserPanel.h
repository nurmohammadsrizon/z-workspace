#pragma once

#include <QUrl>
#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSplitter;
class QTabWidget;
#ifdef ZCODE_WEBENGINE
class QWebEnginePage;
class QWebEngineProfile;
class QWebEngineView;
#else
class QNetworkAccessManager;
class QTextBrowser;
#endif

// Embedded browser. With Qt WebEngine (Chromium) it renders full websites: HTML, CSS,
// JavaScript, media, history, downloads and DevTools. Without that module it falls back
// to a basic HTML viewer. It never launches an external browser.
class BrowserPanel : public QWidget {
    Q_OBJECT
public:
    explicit BrowserPanel(QWidget* parent = nullptr);
    ~BrowserPanel() override;

    // Loads a web address or a local file (file:// URL). Reloads when it is already shown.
    void openUrl(const QUrl& url);
    static bool hasWebEngine();

private:
    void navigate();
    void goBack();
    void goForward();
    void reloadOrStop();
    void setStatus(const QString& text);

    QLineEdit* m_address = nullptr;
    QLabel* m_status = nullptr;
    QProgressBar* m_progress = nullptr;
    QPushButton* m_reloadButton = nullptr;
    QPushButton* m_backButton = nullptr;
    QPushButton* m_forwardButton = nullptr;

#ifdef ZCODE_WEBENGINE
    void toggleDevTools();
    QWebEngineView* createTab(bool activate);
    void closeTab(int index);
    void selectTab(int index);
    void updateControls();
    QWebEngineProfile* m_profile = nullptr;
    QTabWidget* m_tabs = nullptr;
    QWebEngineView* m_view = nullptr;  // the view of the current tab
    QWebEngineView* m_devTools = nullptr;
    QSplitter* m_split = nullptr;
#else
    void showStartPage();
    void loadUrl(const QUrl& url, bool addToHistory = true);
    QTextBrowser* m_view = nullptr;
    QNetworkAccessManager* m_network = nullptr;
    QVector<QUrl> m_history;
    int m_historyIndex = -1;
#endif
};
