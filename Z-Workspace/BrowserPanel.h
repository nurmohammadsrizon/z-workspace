#pragma once

#include <QWidget>
#include <QUrl>
#include <QVector>

class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QTextBrowser;

// Lightweight embedded web viewer. It intentionally stays inside Z Workspace and never launches an external browser.
class BrowserPanel : public QWidget {
    Q_OBJECT
public:
    explicit BrowserPanel(QWidget* parent = nullptr);

private:
    void navigate();
    void loadUrl(const QUrl& url, bool addToHistory = true);
    void goBack();
    void goForward();
    void reload();

    QLineEdit* m_address = nullptr;
    QTextBrowser* m_view = nullptr;
    QNetworkAccessManager* m_network = nullptr;
    QVector<QUrl> m_history;
    int m_historyIndex = -1;
};
