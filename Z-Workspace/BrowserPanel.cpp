#include "BrowserPanel.h"
#include "Widgets.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QTextBrowser>
#include <QTextDocument>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

BrowserPanel::BrowserPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(5, 5, 5, 5);
    auto* bar = new QHBoxLayout;
    auto* back = new NeonButton("←", this);
    auto* forward = new NeonButton("→", this);
    auto* reload = new NeonButton("↻", this);
    auto* home = new NeonButton("GOOGLE", this);
    m_address = new QLineEdit(this);
    m_address->setPlaceholderText("Enter a website or search Google…");
    auto* go = new NeonButton("GO", this);
    for (auto* button : {back, forward, reload, home, go}) button->setCursor(Qt::PointingHandCursor);
    bar->addWidget(back); bar->addWidget(forward); bar->addWidget(reload); bar->addWidget(home);
    bar->addWidget(m_address, 1); bar->addWidget(go);
    layout->addLayout(bar);
    m_view = new QTextBrowser(this);
    m_view->setOpenExternalLinks(false);
    m_view->setOpenLinks(false);
    m_view->setHtml("<div style='color:#c9f7ff; background:#020611; padding:24px; font-family:Bahnschrift,sans-serif'>"
                    "<h2 style='color:#00f0ff'>Z WORKSPACE // WEB LINK</h2>"
                    "<p>Enter a URL or search term. This built-in viewer stays inside Z Workspace.</p>"
                    "<p style='color:#f9f871'>Note: sites that require JavaScript, video DRM, or browser extensions need the optional Qt WebEngine component.</p></div>");
    layout->addWidget(m_view, 1);
    m_network = new QNetworkAccessManager(this);
    setStyleSheet("QLineEdit, QTextBrowser { background: rgba(2,6,17,235); color: #c9f7ff; border: 1px solid rgba(0,240,255,110); padding: 7px; }"
                  "QPushButton { color:#eaffff; background:rgba(0,240,255,45); border:1px solid rgba(0,240,255,150); padding:6px 10px; }"
                  "QPushButton:hover { background:rgba(0,240,255,105); }");
    connect(go, &QPushButton::clicked, this, &BrowserPanel::navigate);
    connect(m_address, &QLineEdit::returnPressed, this, &BrowserPanel::navigate);
    connect(back, &QPushButton::clicked, this, &BrowserPanel::goBack);
    connect(forward, &QPushButton::clicked, this, &BrowserPanel::goForward);
    connect(reload, &QPushButton::clicked, this, &BrowserPanel::reload);
    connect(home, &QPushButton::clicked, this, [this] { loadUrl(QUrl("https://www.google.com/")); });
    connect(m_view, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) { loadUrl(url); });
}

void BrowserPanel::navigate() {
    const QString typed = m_address->text().trimmed();
    if (typed.isEmpty()) return;
    QUrl url = QUrl::fromUserInput(typed);
    if (!typed.contains('.') && !typed.contains(QLatin1Char('/')) && !typed.contains(QLatin1Char(':'))) {
        QUrlQuery query;
        query.addQueryItem("q", typed);
        url = QUrl("https://www.google.com/search");
        url.setQuery(query);
    }
    loadUrl(url);
}

void BrowserPanel::loadUrl(const QUrl& url, bool addToHistory) {
    if (!url.isValid()) return;
    if (addToHistory) {
        while (m_history.size() > m_historyIndex + 1) m_history.removeLast();
        m_history.push_back(url);
        m_historyIndex = m_history.size() - 1;
    }
    m_address->setText(url.toString());
    m_view->setHtml("<div style='color:#00f0ff; font-family:Bahnschrift,sans-serif; padding:24px'>ESTABLISHING SECURE WEB LINK…</div>");
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Z Workspace/2.079 built-in reader");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    auto* reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        const QByteArray body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            m_view->setHtml("<div style='color:#ff6bac; font-family:Bahnschrift,sans-serif; padding:24px'><h2>WEB LINK FAILED</h2><p>" + reply->errorString().toHtmlEscaped() + "</p></div>");
        } else {
            m_view->document()->setBaseUrl(url);
            m_view->setHtml(QString::fromUtf8(body));
        }
        reply->deleteLater();
    });
}

void BrowserPanel::goBack() {
    if (m_historyIndex <= 0) return;
    loadUrl(m_history[--m_historyIndex], false);
}

void BrowserPanel::goForward() {
    if (m_historyIndex + 1 >= m_history.size()) return;
    loadUrl(m_history[++m_historyIndex], false);
}

void BrowserPanel::reload() {
    if (m_historyIndex >= 0) loadUrl(m_history[m_historyIndex], false);
}
