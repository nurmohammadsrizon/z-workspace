#include "BrowserPanel.h"
#include "Widgets.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#ifdef ZCODE_WEBENGINE
#include <QWebEngineDownloadRequest>
#include <QWebEngineHistory>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>
#else
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTextBrowser>
#include <QTextDocument>
#endif

namespace {
const char* kStartPage =
    "<html><body style='margin:0;background:#020611;color:#c9f7ff;font-family:Segoe UI,Arial,sans-serif;'>"
    "<div style='padding:40px'><h1 style='color:#00f0ff;letter-spacing:2px'>Z CODE // WEB LINK</h1>"
    "<p>Type a web address or search term above. HTML files run from the editor open here too.</p>"
    "<p style='color:#8fb7c4'>Shortcuts: Ctrl+L address bar &nbsp;&bull;&nbsp; F5 reload &nbsp;&bull;&nbsp; Alt+Left / Alt+Right back and forward</p>"
    "</div></body></html>";

QUrl urlFromInput(const QString& typed) {
    QUrl url = QUrl::fromUserInput(typed);
    // A single word with no dot, slash or scheme is a search query rather than a host name.
    const bool looksLikeAddress = typed.contains('.') || typed.contains(QLatin1Char('/')) || typed.contains(QLatin1Char(':')) ||
                                  typed.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0;
    if (!looksLikeAddress) {
        QUrlQuery query;
        query.addQueryItem("q", typed);
        url = QUrl("https://www.google.com/search");
        url.setQuery(query);
    }
    return url;
}
}  // namespace

bool BrowserPanel::hasWebEngine() {
#ifdef ZCODE_WEBENGINE
    return true;
#else
    return false;
#endif
}

BrowserPanel::BrowserPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(5, 5, 5, 5);
    layout->setSpacing(6);

    auto* bar = new QHBoxLayout;
    m_backButton = new NeonButton("", this);
    m_backButton->setIcon(QIcon(QStringLiteral(":/ui/arrow-left.png")));
    m_backButton->setToolTip("Back (Alt+Left)");
    m_forwardButton = new NeonButton("", this);
    m_forwardButton->setIcon(QIcon(QStringLiteral(":/ui/arrow-right.png")));
    m_forwardButton->setToolTip("Forward (Alt+Right)");
    m_reloadButton = new NeonButton("", this);
    m_reloadButton->setIcon(QIcon(QStringLiteral(":/ui/icon-reset.png")));
    m_reloadButton->setToolTip("Reload (F5)");
    auto* home = new NeonButton("GOOGLE", this);
    m_address = new QLineEdit(this);
    m_address->setPlaceholderText("Enter a website, a local file address or search Google…");
    m_address->setClearButtonEnabled(true);
    auto* go = new NeonButton("GO", this);
    for (QPushButton* button : QList<QPushButton*>{m_backButton, m_forwardButton, m_reloadButton, home, go}) button->setCursor(Qt::PointingHandCursor);
    bar->addWidget(m_backButton);
    bar->addWidget(m_forwardButton);
    bar->addWidget(m_reloadButton);
    bar->addWidget(home);
    bar->addWidget(m_address, 1);
    bar->addWidget(go);
#ifdef ZCODE_WEBENGINE
    auto* devTools = new NeonButton("DEVTOOLS", this);
    devTools->setCheckable(true);
    devTools->setToolTip("Inspect the page: elements, console and network (F12)");
    devTools->setCursor(Qt::PointingHandCursor);
    bar->addWidget(devTools);
#endif
    layout->addLayout(bar);

    m_progress = new QProgressBar(this);
    m_progress->setTextVisible(false);
    m_progress->setFixedHeight(3);
    m_progress->setRange(0, 100);
    m_progress->setStyleSheet("QProgressBar { background:transparent; border:0; } QProgressBar::chunk { background:#00f0ff; }");
    m_progress->hide();
    layout->addWidget(m_progress);

    setStyleSheet("QLineEdit { background: rgba(2,6,17,235); color: #c9f7ff; border: 1px solid rgba(0,240,255,110); padding: 7px; }"
                  "QLineEdit:focus { border: 1px solid #00f0ff; }"
                  "QTextBrowser { background: rgba(2,6,17,235); color: #c9f7ff; border: 1px solid rgba(0,240,255,110); padding: 7px; }");

#ifdef ZCODE_WEBENGINE
    // A named profile keeps cookies, logins and cache between sessions.
    m_profile = new QWebEngineProfile(QStringLiteral("zcode"), this);
    m_split = new QSplitter(Qt::Vertical, this);
    m_view = new QWebEngineView(m_split);
    auto* page = new QWebEnginePage(m_profile, m_view);
    m_view->setPage(page);
    QWebEngineSettings* settings = page->settings();
    settings->setAttribute(QWebEngineSettings::JavascriptEnabled, true);
    settings->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, true);
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
    settings->setAttribute(QWebEngineSettings::PluginsEnabled, true);
    settings->setAttribute(QWebEngineSettings::ScrollAnimatorEnabled, true);
    settings->setAttribute(QWebEngineSettings::ErrorPageEnabled, true);
    m_split->addWidget(m_view);
    m_split->setStretchFactor(0, 1);
    layout->addWidget(m_split, 1);
#else
    m_view = new QTextBrowser(this);
    m_view->setOpenExternalLinks(false);
    m_view->setOpenLinks(false);
    layout->addWidget(m_view, 1);
    m_network = new QNetworkAccessManager(this);
#endif

    m_status = new QLabel(this);
    m_status->setStyleSheet("color:#8fb7c4; font-size:11px;");
    m_status->setMinimumHeight(16);
    layout->addWidget(m_status);

    connect(go, &QPushButton::clicked, this, &BrowserPanel::navigate);
    connect(m_address, &QLineEdit::returnPressed, this, &BrowserPanel::navigate);
    connect(m_backButton, &QPushButton::clicked, this, &BrowserPanel::goBack);
    connect(m_forwardButton, &QPushButton::clicked, this, &BrowserPanel::goForward);
    connect(m_reloadButton, &QPushButton::clicked, this, &BrowserPanel::reloadOrStop);
    connect(home, &QPushButton::clicked, this, [this] { openUrl(QUrl("https://www.google.com/")); });

    auto* focusAddress = new QShortcut(QKeySequence(QStringLiteral("Ctrl+L")), this);
    focusAddress->setContext(Qt::WidgetWithChildrenShortcut);
    connect(focusAddress, &QShortcut::activated, this, [this] { m_address->setFocus(); m_address->selectAll(); });
    auto* refresh = new QShortcut(QKeySequence(Qt::Key_F5), this);
    refresh->setContext(Qt::WidgetWithChildrenShortcut);
    connect(refresh, &QShortcut::activated, this, [this] {
#ifdef ZCODE_WEBENGINE
        m_view->reload();
#else
        reloadOrStop();
#endif
    });
    auto* backShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Left), this);
    backShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(backShortcut, &QShortcut::activated, this, &BrowserPanel::goBack);
    auto* forwardShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Right), this);
    forwardShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(forwardShortcut, &QShortcut::activated, this, &BrowserPanel::goForward);

#ifdef ZCODE_WEBENGINE
    connect(devTools, &QPushButton::toggled, this, [this](bool) { toggleDevTools(); });
    auto* devToolsShortcut = new QShortcut(QKeySequence(Qt::Key_F12), this);
    devToolsShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(devToolsShortcut, &QShortcut::activated, this, [devTools] { devTools->toggle(); });

    connect(m_view, &QWebEngineView::urlChanged, this, [this](const QUrl& url) {
        if (!m_address->hasFocus() && url.toString() != QLatin1String("about:blank")) m_address->setText(url.toString());
        m_backButton->setEnabled(m_view->history()->canGoBack());
        m_forwardButton->setEnabled(m_view->history()->canGoForward());
    });
    connect(m_view, &QWebEngineView::titleChanged, this, [this](const QString& title) { setStatus(title); });
    connect(m_view, &QWebEngineView::loadStarted, this, [this] {
        m_loading = true;
        m_progress->setValue(0);
        m_progress->show();
        m_reloadButton->setToolTip("Stop loading");
    });
    connect(m_view, &QWebEngineView::loadProgress, this, [this](int percent) { m_progress->setValue(percent); });
    connect(m_view, &QWebEngineView::loadFinished, this, [this](bool ok) {
        m_loading = false;
        m_progress->hide();
        m_reloadButton->setToolTip("Reload (F5)");
        if (!ok) setStatus("The page could not be loaded completely.");
        m_backButton->setEnabled(m_view->history()->canGoBack());
        m_forwardButton->setEnabled(m_view->history()->canGoForward());
    });
    connect(page, &QWebEnginePage::linkHovered, this, [this](const QUrl& url) { if (!url.isEmpty()) setStatus(url.toString()); });
    // Links that ask for a new window or tab (target=_blank, window.open) load in this view.
    connect(page, &QWebEnginePage::newWindowRequested, this, [this](QWebEngineNewWindowRequest& request) { openUrl(request.requestedUrl()); });
    connect(m_profile, &QWebEngineProfile::downloadRequested, this, [this](QWebEngineDownloadRequest* download) {
        const QString folder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        download->setDownloadDirectory(folder);
        connect(download, &QWebEngineDownloadRequest::isFinishedChanged, this, [this, download] {
            if (download->isFinished())
                setStatus(download->state() == QWebEngineDownloadRequest::DownloadCompleted
                              ? "Downloaded " + download->downloadFileName() + " to " + download->downloadDirectory()
                              : "Download failed: " + download->downloadFileName());
        });
        download->accept();
        setStatus("Downloading " + download->downloadFileName() + "…");
    });
#else
    connect(m_view, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) { openUrl(url); });
    setStatus("Basic viewer: this build has no web engine, so JavaScript is not available.");
#endif
    m_backButton->setEnabled(false);
    m_forwardButton->setEnabled(false);
    showStartPage();
}

BrowserPanel::~BrowserPanel() {
#ifdef ZCODE_WEBENGINE
    // The page must be destroyed before the profile it belongs to.
    delete m_devTools;
    m_devTools = nullptr;
    delete m_view;
    m_view = nullptr;
#endif
}

void BrowserPanel::setStatus(const QString& text) { m_status->setText(text); }

void BrowserPanel::showStartPage() {
#ifdef ZCODE_WEBENGINE
    m_view->setHtml(QString::fromLatin1(kStartPage), QUrl(QStringLiteral("about:blank")));
#else
    m_view->setHtml(QString::fromLatin1(kStartPage));
#endif
}

void BrowserPanel::navigate() {
    const QString typed = m_address->text().trimmed();
    if (typed.isEmpty()) return;
    openUrl(urlFromInput(typed));
}

#ifdef ZCODE_WEBENGINE

void BrowserPanel::openUrl(const QUrl& url) {
    if (!url.isValid() || url.isEmpty()) return;
    m_address->setText(url.toString());
    if (m_view->url() == url) m_view->reload();  // an unchanged address would otherwise not refresh
    else m_view->load(url);
}

void BrowserPanel::goBack() { m_view->back(); }
void BrowserPanel::goForward() { m_view->forward(); }

void BrowserPanel::reloadOrStop() {
    if (m_loading) m_view->stop();
    else m_view->reload();
}

void BrowserPanel::toggleDevTools() {
    if (m_devTools) {
        m_view->page()->setDevToolsPage(nullptr);
        delete m_devTools;
        m_devTools = nullptr;
        return;
    }
    m_devTools = new QWebEngineView(m_split);
    m_view->page()->setDevToolsPage(m_devTools->page());
    m_split->addWidget(m_devTools);
    m_split->setSizes({600, 300});
}

#else

void BrowserPanel::openUrl(const QUrl& url) { loadUrl(url, true); }

void BrowserPanel::loadUrl(const QUrl& url, bool addToHistory) {
    if (!url.isValid() || url.isEmpty()) return;
    if (addToHistory) {
        while (m_history.size() > m_historyIndex + 1) m_history.removeLast();
        m_history.push_back(url);
        m_historyIndex = m_history.size() - 1;
    }
    m_backButton->setEnabled(m_historyIndex > 0);
    m_forwardButton->setEnabled(m_historyIndex + 1 < m_history.size());
    m_address->setText(url.toString());
    if (url.isLocalFile()) {
        QFile file(url.toLocalFile());
        if (!file.open(QIODevice::ReadOnly)) {
            setStatus("Could not open " + url.toLocalFile() + ": " + file.errorString());
            return;
        }
        m_view->document()->setBaseUrl(url);
        m_view->setHtml(QString::fromUtf8(file.readAll()));
        return;
    }
    m_view->setHtml("<div style='color:#00f0ff; font-family:Bahnschrift,sans-serif; padding:24px'>ESTABLISHING SECURE WEB LINK…</div>");
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Z Code/2.079 built-in reader");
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

void BrowserPanel::reloadOrStop() {
    if (m_historyIndex >= 0) loadUrl(m_history[m_historyIndex], false);
}

#endif
