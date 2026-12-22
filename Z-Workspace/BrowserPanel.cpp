#include "BrowserPanel.h"
#include "Widgets.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#ifdef ZCODE_WEBENGINE
#include <QWebEngineDownloadRequest>
#include <QWebEngineHistory>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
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
    "<p style='color:#8fb7c4'>Shortcuts: Ctrl+T new tab &nbsp;&bull;&nbsp; Ctrl+W close tab &nbsp;&bull;&nbsp; Ctrl+L address bar &nbsp;&bull;&nbsp; F5 reload &nbsp;&bull;&nbsp; Alt+Left / Alt+Right back and forward</p>"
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

#ifdef ZCODE_WEBENGINE
// Qt tells a page it is hidden as soon as its widget is hidden, and sites such as
// YouTube Music react by pausing. Keep every tab marked visible so it keeps running.
class KeepAliveView : public QWebEngineView {
public:
    using QWebEngineView::QWebEngineView;

protected:
    bool event(QEvent* e) override {
        const bool handled = QWebEngineView::event(e);
        if (e->type() == QEvent::Hide && page()) page()->setVisible(true);
        return handled;
    }
};

bool isBlank(const QWebEngineView* view) {
    return view->url().isEmpty() || view->url() == QUrl(QStringLiteral("about:blank"));
}
#endif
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

    setStyleSheet("QLineEdit { background: rgba(2,6,17,235); color: #c9f7ff; border: 1px solid rgba(0,240,255,110); padding: 7px; border-radius: 6px; }"
                  "QLineEdit:focus { border: 1px solid #00f0ff; }"
                  "QTextBrowser { background: rgba(2,6,17,235); color: #c9f7ff; border: 1px solid rgba(0,240,255,110); padding: 7px; }");

#ifdef ZCODE_WEBENGINE
    // A named profile keeps cookies, logins and cache between sessions.
    m_profile = new QWebEngineProfile(QStringLiteral("zcode"), this);
    // Some sites reject embedded browsers, so identify as the Chromium we are.
    QString agent = m_profile->httpUserAgent();
    agent.remove(QRegularExpression(QStringLiteral("QtWebEngine/\\S+ ")));
    m_profile->setHttpUserAgent(agent);
    // Hiding a tab briefly tells the page it is hidden. Runs before any site code so
    // pages never see that and therefore never pause themselves.
    QWebEngineScript stayVisible;
    stayVisible.setName(QStringLiteral("zcode-stay-visible"));
    stayVisible.setInjectionPoint(QWebEngineScript::DocumentCreation);
    stayVisible.setWorldId(QWebEngineScript::MainWorld);
    stayVisible.setRunsOnSubFrames(true);
    stayVisible.setSourceCode(QStringLiteral(
        "Object.defineProperty(Document.prototype,'hidden',{get:()=>false,configurable:true});"
        "Object.defineProperty(Document.prototype,'visibilityState',{get:()=>'visible',configurable:true});"
        "for(const t of ['visibilitychange','webkitvisibilitychange'])"
        "window.addEventListener(t,e=>e.stopImmediatePropagation(),true);"));
    m_profile->scripts()->insert(stayVisible);
    // If YouTube's player reports an error, reload at the same position (at most
    // three times in five minutes, so a video that really is unavailable cannot loop).
    QWebEngineScript recover;
    recover.setName(QStringLiteral("zcode-youtube-recover"));
    recover.setInjectionPoint(QWebEngineScript::DocumentReady);
    recover.setWorldId(QWebEngineScript::MainWorld);
    recover.setSourceCode(QStringLiteral(R"JS(
(() => {
  if (!/(^|\.)youtube\.com$/.test(location.hostname)) return;
  let hooked = null, position = 0;
  const retry = () => {
    const now = Date.now();
    const tries = JSON.parse(sessionStorage.getItem('zcodeRetry') || '[]').filter(t => now - t < 300000);
    if (tries.length >= 3) return;
    sessionStorage.setItem('zcodeRetry', JSON.stringify(tries.concat(now)));
    const url = new URL(location.href);
    if (position > 5) url.searchParams.set('t', Math.floor(position));
    setTimeout(() => location.replace(url.href), 1500);
  };
  setInterval(() => {
    const player = document.getElementById('movie_player');
    if (!player || !player.addEventListener) return;
    const video = player.querySelector('video');
    if (video && video.currentTime > 0) position = video.currentTime;
    if (player !== hooked) { hooked = player; player.addEventListener('onError', retry); }
  }, 2000);
})();
)JS"));
    m_profile->scripts()->insert(recover);
    m_split = new QSplitter(Qt::Vertical, this);
    m_tabs = new QTabWidget(m_split);
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setElideMode(Qt::ElideRight);
    m_tabs->setStyleSheet(
        "QTabWidget::pane { border:1px solid rgba(0,240,255,95); background:#030816; }"
        "QTabBar::tab { background:#091426; color:#82b8c8; padding:6px 10px; border:1px solid #112a3e; width:170px; }"
        "QTabBar::tab:selected { background:#102237; color:#c9f7ff; border-bottom:2px solid #00f0ff; }");
    auto* newTab = new NeonButton("+ TAB", this);
    newTab->setToolTip("New tab (Ctrl+T)");
    newTab->setCursor(Qt::PointingHandCursor);
    bar->insertWidget(bar->indexOf(m_address), newTab);
    connect(newTab, &QPushButton::clicked, this, [this] { createTab(true); m_address->setFocus(); });
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &BrowserPanel::closeTab);
    connect(m_tabs, &QTabWidget::currentChanged, this, &BrowserPanel::selectTab);
    m_split->addWidget(m_tabs);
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

    auto addShortcut = [this](const char* keys, auto slot) {
        auto* shortcut = new QShortcut(QKeySequence(QLatin1String(keys)), this);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut, &QShortcut::activated, this, slot);
    };
    addShortcut("Ctrl+T", [this] { createTab(true); m_address->setFocus(); });
    addShortcut("Ctrl+W", [this] { closeTab(m_tabs->currentIndex()); });
    addShortcut("Ctrl+Tab", [this] { m_tabs->setCurrentIndex((m_tabs->currentIndex() + 1) % m_tabs->count()); });
    addShortcut("Ctrl+Shift+Tab", [this] { m_tabs->setCurrentIndex((m_tabs->currentIndex() + m_tabs->count() - 1) % m_tabs->count()); });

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
#ifdef ZCODE_WEBENGINE
    createTab(true);
#else
    showStartPage();
#endif
}

BrowserPanel::~BrowserPanel() {
#ifdef ZCODE_WEBENGINE
    // The page must be destroyed before the profile it belongs to.
    delete m_devTools;
    m_devTools = nullptr;
    if (m_tabs) {
        m_tabs->disconnect(this);
        while (m_tabs->count() > 0) delete m_tabs->widget(0);
    }
    m_view = nullptr;
#endif
}

void BrowserPanel::setStatus(const QString& text) { m_status->setText(text); }

#ifndef ZCODE_WEBENGINE
void BrowserPanel::showStartPage() { m_view->setHtml(QString::fromLatin1(kStartPage)); }
#endif

void BrowserPanel::navigate() {
    const QString typed = m_address->text().trimmed();
    if (typed.isEmpty()) return;
#ifdef ZCODE_WEBENGINE
    // Typed addresses always load in the current tab.
    const QUrl url = urlFromInput(typed);
    if (!url.isValid()) return;
    m_view->setFocus();
    if (m_view->url() == url) m_view->reload();
    else m_view->load(url);
#else
    openUrl(urlFromInput(typed));
#endif
}

#ifdef ZCODE_WEBENGINE

QWebEngineView* BrowserPanel::createTab(bool activate) {
    auto* view = new KeepAliveView(m_tabs);
    auto* page = new QWebEnginePage(m_profile, view);
    view->setPage(page);
    QWebEngineSettings* settings = page->settings();
    settings->setAttribute(QWebEngineSettings::JavascriptEnabled, true);
    settings->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, true);
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
    settings->setAttribute(QWebEngineSettings::PluginsEnabled, true);
    settings->setAttribute(QWebEngineSettings::ScrollAnimatorEnabled, true);
    settings->setAttribute(QWebEngineSettings::ErrorPageEnabled, true);
    settings->setAttribute(QWebEngineSettings::PlaybackRequiresUserGesture, false);

    auto updateTitle = [this, view] {
        const int index = m_tabs->indexOf(view);
        if (index < 0) return;
        const QString title = isBlank(view) || view->title().isEmpty() ? QStringLiteral("New tab") : view->title();
        QString label = view->page()->recentlyAudible() ? QString::fromUtf8("♪ ") + title : title;
        label.replace(QLatin1Char('&'), QStringLiteral("&&"));
        m_tabs->setTabText(index, label);
        m_tabs->setTabToolTip(index, title);
    };
    connect(view, &QWebEngineView::urlChanged, this, [this, view, updateTitle] {
        updateTitle();
        if (view == m_view) updateControls();
    });
    connect(view, &QWebEngineView::titleChanged, this, [this, view, updateTitle](const QString& title) {
        updateTitle();
        if (view == m_view) setStatus(isBlank(view) ? QString() : title);
    });
    connect(page, &QWebEnginePage::recentlyAudibleChanged, this, updateTitle);
    connect(view, &QWebEngineView::loadStarted, this, [this, view] {
        view->setProperty("loading", true);
        view->setProperty("progress", 0);
        if (view == m_view) updateControls();
    });
    connect(view, &QWebEngineView::loadProgress, this, [this, view](int percent) {
        view->setProperty("progress", percent);
        if (view == m_view) m_progress->setValue(percent);
    });
    connect(view, &QWebEngineView::loadFinished, this, [this, view](bool ok) {
        view->setProperty("loading", false);
        if (view != m_view) return;
        updateControls();
        if (!ok) setStatus("The page could not be loaded completely.");
    });
    connect(page, &QWebEnginePage::linkHovered, this, [this](const QUrl& url) { if (!url.isEmpty()) setStatus(url.toString()); });
    // target=_blank and window.open get their own tab; openIn keeps sign-in pop-ups working.
    connect(page, &QWebEnginePage::newWindowRequested, this, [this](QWebEngineNewWindowRequest& request) {
        request.openIn(createTab(request.destination() != QWebEngineNewWindowRequest::InNewBackgroundTab)->page());
    });
    connect(page, &QWebEnginePage::windowCloseRequested, this, [this, view] { closeTab(m_tabs->indexOf(view)); });

    m_tabs->addTab(view, "New tab");
    view->setHtml(QString::fromLatin1(kStartPage), QUrl(QStringLiteral("about:blank")));
    if (activate) m_tabs->setCurrentWidget(view);
    return view;
}

void BrowserPanel::closeTab(int index) {
    if (index < 0 || index >= m_tabs->count()) return;
    // Open the replacement first so there is always a current tab.
    if (m_tabs->count() == 1) createTab(false);
    QWidget* view = m_tabs->widget(index);
    m_tabs->removeTab(index);
    view->deleteLater();
}

void BrowserPanel::selectTab(int index) {
    auto* view = qobject_cast<QWebEngineView*>(m_tabs->widget(index));
    if (!view || view == m_view) return;
    // DevTools follows the current tab.
    if (m_devTools && m_view) m_view->page()->setDevToolsPage(nullptr);
    m_view = view;
    if (m_devTools) m_view->page()->setDevToolsPage(m_devTools->page());
    setStatus(isBlank(m_view) ? QString() : m_view->title());
    updateControls();
}

void BrowserPanel::updateControls() {
    m_address->setText(isBlank(m_view) ? QString() : m_view->url().toString());
    const bool loading = m_view->property("loading").toBool();
    m_progress->setValue(m_view->property("progress").toInt());
    m_progress->setVisible(loading);
    m_reloadButton->setToolTip(loading ? "Stop loading" : "Reload (F5)");
    m_backButton->setEnabled(m_view->history()->canGoBack());
    m_forwardButton->setEnabled(m_view->history()->canGoForward());
}

void BrowserPanel::openUrl(const QUrl& url) {
    if (!url.isValid() || url.isEmpty()) return;
    // A file run from the editor must not replace a page that is open (for example music).
    if (url.isLocalFile() && !isBlank(m_view) && m_view->url() != url) {
        QWebEngineView* target = nullptr;
        for (int i = 0; i < m_tabs->count() && !target; ++i) {
            auto* view = qobject_cast<QWebEngineView*>(m_tabs->widget(i));
            if (view->url() == url || isBlank(view)) target = view;
        }
        if (target) m_tabs->setCurrentWidget(target);
        else createTab(true);
    }
    m_address->setText(url.toString());
    if (m_view->url() == url) m_view->reload();  // an unchanged address would otherwise not refresh
    else m_view->load(url);
}

void BrowserPanel::goBack() { m_view->back(); }
void BrowserPanel::goForward() { m_view->forward(); }

void BrowserPanel::reloadOrStop() {
    if (m_view->property("loading").toBool()) m_view->stop();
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
