#include "MainWindow.h"

#include "BrowserPanel.h"
#include "ApiTesterPanel.h"
#include "Fx.h"
#include "Monitors.h"
#include "OperationsPanel.h"
#include "TerminalWidget.h"
#include "Theme.h"
#include "Widgets.h"
#include "WorkspaceEditor.h"

#include <QApplication>
#include <QDir>
#include <QEvent>
#include <QGraphicsBlurEffect>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QKeySequence>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QShortcut>
#include <QStackedLayout>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
#ifdef ZCODE_DEVELOPMENT_BUILD
    setWindowTitle("Z Code [Development]");
#else
    setWindowTitle("Z Code");
#endif
    setWindowIcon(QIcon(QStringLiteral(":/icons/zcode.png")));
    setMinimumSize(1120, 700);
    resize(1440, 900);
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);

    m_root = new QWidget(this);
    auto *stack = new QStackedLayout(m_root);
    stack->setStackingMode(QStackedLayout::StackAll);
    stack->setContentsMargins(0, 0, 0, 0);

    m_matrix = new MatrixRain(m_root);
    m_matrix->setIntensity(30);
    stack->addWidget(m_matrix);

    auto *content = new QWidget(m_root);
    content->setAttribute(Qt::WA_TranslucentBackground);
    auto *outer = new QVBoxLayout(content);
    outer->setContentsMargins(10, 10, 10, 8);
    outer->setSpacing(8);
    m_titleBar = new TitleBar(content);
    outer->addWidget(m_titleBar);

    auto *body = new QHBoxLayout;
    body->setSpacing(8);
    m_navigation = new QWidget(content);
    m_navigation->setFixedWidth(164);
    auto *nav = new QVBoxLayout(m_navigation);
    nav->setContentsMargins(0, 0, 0, 0);
    nav->setSpacing(7);
    auto* navPanel = new HudPanel("TOOLS", m_navigation);
    navPanel->setMinimumWidth(164);
    navPanel->setMaximumWidth(164);
    auto* navItems = new QVBoxLayout;
    navItems->setContentsMargins(0, 0, 0, 0);
    navItems->setSpacing(7);
    const QStringList toolNames{"⌘  CODE EDITOR", "▸  TERMINAL", "◉  SYSTEM", "▤  TOOLBOX", "◎  WEB LINK", "⇄  API TESTER"};
    for (int i = 0; i < toolNames.size(); ++i) {
        auto* button = new NeonButton(toolNames[i], navPanel);
        button->setCheckable(true);
        button->setMinimumHeight(42);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        navItems->addWidget(button);
        m_toolButtons.push_back(button);
        connect(button, &QPushButton::clicked, this, [this, i] { showTool(i); });
    }
    navPanel->body()->addLayout(navItems);
    navPanel->body()->addStretch();
    auto* help = new QLabel("CTRL+SHIFT+O\nOPEN PROJECT\n\nCTRL+S\nSAVE FILE", navPanel);
    help->setStyleSheet("color:rgba(0,240,255,145); font-size:9px; line-height:150%;");
    navPanel->body()->addWidget(help);
    auto* copyright = new QLabel(QString::fromUtf8("© 2026 Nur Mohammad Srizon"), navPanel);
    copyright->setAlignment(Qt::AlignCenter);
    copyright->setWordWrap(true);
    copyright->setStyleSheet("color:rgba(130,184,200,175); font-size:8px; padding-top:8px;");
    navPanel->body()->addWidget(copyright);
    nav->addWidget(navPanel, 1);
    body->addWidget(m_navigation);

    m_pages = new QStackedWidget(content);
    m_pages->setObjectName("toolPages");
    auto* editorPanel = new HudPanel("PROJECT WORKSPACE  //  EDITOR", content);
    editorPanel->body()->setContentsMargins(8, 34, 8, 8);
    editorPanel->body()->setSpacing(0);
    auto* workspaceEditor = new WorkspaceEditor(editorPanel);
    editorPanel->body()->addWidget(workspaceEditor);
    connect(workspaceEditor, &WorkspaceEditor::focusModeChanged, this, [this](bool focused) {
        m_navigation->setVisible(!focused);
        m_titleBar->setVisible(!focused);
        m_status->setVisible(!focused);
        updateAnimationLoad();
        updateQuietArea();
    });
    m_pages->addWidget(editorPanel);

    auto* terminalPanel = new HudPanel("TERMINALS  //  CTRL+TAB TO SWITCH  //  F10: FULLSCREEN", content);
    m_terminalTabs = new QTabWidget(terminalPanel);
    m_terminalTabs->setDocumentMode(true);
    m_terminalTabs->setTabsClosable(true);
    m_terminalTabs->setMovable(true);
    m_terminalTabs->setUsesScrollButtons(true);
    m_terminalTabs->setStyleSheet(
        "QTabWidget::pane { border:1px solid rgba(0,240,255,95); background:#030816; }"
        "QTabBar::tab { background:#091426; color:#82b8c8; padding:7px 15px; border:1px solid #112a3e; }"
        "QTabBar::tab:selected { background:#102237; color:#c9f7ff; border-bottom:2px solid #00f0ff; }"
    );
    terminalPanel->body()->addWidget(m_terminalTabs);
    createTerminalTab(false);

    auto *newTerminalButton = new QPushButton("+", m_terminalTabs);
    newTerminalButton->setToolTip("Open a new terminal (Ctrl+Shift+T)");
    newTerminalButton->setFixedSize(30, 27);
    newTerminalButton->setStyleSheet("QPushButton { color:#00f0ff; background:rgba(0,240,255,24); border:1px solid rgba(0,240,255,100); font-size:16px; font-weight:bold; } QPushButton:hover { background:rgba(0,240,255,75); }");
    m_terminalTabs->setCornerWidget(newTerminalButton, Qt::TopRightCorner);
    connect(newTerminalButton, &QPushButton::clicked, this, [this] { createTerminalTab(); });
    connect(m_terminalTabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTerminalTab);
    connect(m_terminalTabs, &QTabWidget::currentChanged, this, [this](int index) {
        m_terminal = index >= 0 ? qobject_cast<TerminalWidget*>(m_terminalTabs->widget(index)) : nullptr;
        if (m_terminal) {
            if (m_status) m_status->setCwd(m_terminal->workingDirectory());
            m_terminal->focusInput();
        }
        animateTerminalSwitch();
    });
    auto *nextTerminalShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Tab")), m_terminalTabs);
    nextTerminalShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(nextTerminalShortcut, &QShortcut::activated, this, [this] { cycleTerminalTabs(1); });
    auto *previousTerminalShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Tab")), m_terminalTabs);
    previousTerminalShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(previousTerminalShortcut, &QShortcut::activated, this, [this] { cycleTerminalTabs(-1); });
    auto *newTerminalShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+T")), m_terminalTabs);
    newTerminalShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(newTerminalShortcut, &QShortcut::activated, this, [this] { createTerminalTab(); });
    auto *closeTerminalShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+W")), m_terminalTabs);
    closeTerminalShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(closeTerminalShortcut, &QShortcut::activated, this, [this] { closeTerminalTab(m_terminalTabs->currentIndex()); });
    m_pages->addWidget(terminalPanel);

    auto* systemPanel = new HudPanel("SYSTEM MONITOR  //  LIVE TELEMETRY", content);
    auto* systemSplit = new QHBoxLayout;
    auto* monitorPanel = new HudPanel("CPU  //  MEMORY  //  GPU  //  NETWORK", systemPanel);
    m_monitor = new SysMonitor(monitorPanel);
    monitorPanel->body()->addWidget(m_monitor);
    systemSplit->addWidget(monitorPanel, 3);
    auto* radarPanel = new HudPanel("SIGNAL RADAR", systemPanel);
    m_radar = new RadarWidget(radarPanel);
    radarPanel->body()->addWidget(m_radar);
    radarPanel->setMinimumWidth(260);
    systemSplit->addWidget(radarPanel, 2);
    systemPanel->body()->addLayout(systemSplit);
    m_pages->addWidget(systemPanel);

    auto* toolsPanel = new HudPanel("SYSTEM TOOLBOX  //  NETWORK  //  PROCESSES  //  FILES", content);
    auto* operationsPanel = new OperationsPanel(toolsPanel);
    toolsPanel->body()->addWidget(operationsPanel);
    connect(operationsPanel, &OperationsPanel::openFileRequested, this, [this, workspaceEditor](const QString& path) {
        showTool(0);
        workspaceEditor->openFile(path);
    });
    m_pages->addWidget(toolsPanel);

    auto* browserPanel = new HudPanel("WEB LINK", content);
    browserPanel->body()->addWidget(new BrowserPanel(browserPanel));
    m_pages->addWidget(browserPanel);

    auto* apiPanel = new HudPanel("API TESTER  //  REST WORKBENCH", content);
    apiPanel->body()->setContentsMargins(8, 34, 8, 8);
    apiPanel->body()->setSpacing(0);
    apiPanel->body()->addWidget(new ApiTesterPanel(apiPanel));
    m_pages->addWidget(apiPanel);

    body->addWidget(m_pages, 1);
    outer->addLayout(body, 1);
    m_status = new StatusStrip(content);
    m_status->setCwd(QDir::homePath());
    outer->addWidget(m_status);

    stack->addWidget(content);
    stack->setCurrentWidget(content);
    setCentralWidget(m_root);
    m_activePage = m_pages->currentWidget();
    m_toolButtons[0]->setChecked(true);

    connect(m_titleBar, &TitleBar::minimizeClicked, this, &QWidget::showMinimized);
    connect(m_titleBar, &TitleBar::maximizeClicked, this, &MainWindow::toggleMaximize);
    connect(m_titleBar, &TitleBar::closeClicked, this, &QWidget::close);
    connect(m_pages, &QStackedWidget::currentChanged, this, [this](int) {
        m_activePage = m_pages->currentWidget();
        updateQuietArea();
        updateAnimationLoad();
    });
    auto *terminalFocus = new QShortcut(QKeySequence(Qt::Key_F10), this);
    terminalFocus->setContext(Qt::ApplicationShortcut);
    connect(terminalFocus, &QShortcut::activated, this, &MainWindow::toggleTerminalFocus);
    auto *toolShortcuts = new QShortcut(QKeySequence(QStringLiteral("Ctrl+1")), this);
    toolShortcuts->setContext(Qt::ApplicationShortcut);
    connect(toolShortcuts, &QShortcut::activated, this, [this] { showTool(0); });
    auto *terminalShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+2")), this);
    terminalShortcut->setContext(Qt::ApplicationShortcut);
    connect(terminalShortcut, &QShortcut::activated, this, [this] { showTool(1); });
    auto *systemShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+3")), this);
    systemShortcut->setContext(Qt::ApplicationShortcut);
    connect(systemShortcut, &QShortcut::activated, this, [this] { showTool(2); });

    connect(&Theme::I(), &Theme::changed, this, [this] {
        m_titleBar->glitch(220);
        m_matrix->burst();
    });
    connect(qApp, &QApplication::focusChanged, this, [this] { updateAnimationLoad(); });
    setStyleSheet("QMainWindow { background:#050817; }");
    showTool(0);
}

void MainWindow::showTool(int index)
{
    if (!m_pages || index < 0 || index >= m_pages->count()) return;
    m_pages->setCurrentIndex(index);
    for (int i = 0; i < m_toolButtons.size(); ++i) m_toolButtons[i]->setChecked(i == index);
    m_activePage = m_pages->currentWidget();
    if (index == 1 && m_terminal) m_terminal->focusInput();
    updateQuietArea();
}

TerminalWidget* MainWindow::createTerminalTab(bool activate)
{
    if (!m_terminalTabs) return nullptr;
    auto *terminal = new TerminalWidget(m_terminalTabs);
    const int number = ++m_terminalSequence;
#ifdef Q_OS_WIN
    const QString tabName = QString("PowerShell %1").arg(number);
#else
    const QString tabName = QString("Bash %1").arg(number);
#endif
    const int index = m_terminalTabs->addTab(terminal, tabName);
    m_terminalTabs->setTabToolTip(index, tabName + "  •  Ctrl+Tab to switch");
    connect(terminal, &TerminalWidget::outputProduced, this, [this] {
        if (m_radar) m_radar->ping();
    });
    connect(terminal, &TerminalWidget::cwdChanged, this, [this, terminal](const QString& cwd) {
        if (m_terminal == terminal && m_status) m_status->setCwd(cwd);
    });
    if (activate) m_terminalTabs->setCurrentIndex(index);
    else if (!m_terminal) m_terminal = terminal;
    return terminal;
}

void MainWindow::closeTerminalTab(int index)
{
    if (!m_terminalTabs || index < 0 || index >= m_terminalTabs->count()) return;
    QWidget *terminal = m_terminalTabs->widget(index);
    m_terminalTabs->removeTab(index);
    terminal->deleteLater();
    if (m_terminalTabs->count() == 0) createTerminalTab();
}

void MainWindow::cycleTerminalTabs(int direction)
{
    if (!m_terminalTabs || m_terminalTabs->count() < 2) return;
    const int count = m_terminalTabs->count();
    const int next = (m_terminalTabs->currentIndex() + direction + count) % count;
    m_terminalTabs->setCurrentIndex(next);
}

void MainWindow::animateTerminalSwitch()
{
    if (m_terminalBlurAnimation) {
        m_terminalBlurAnimation->stop();
        if (m_blurTerminal && m_blurTerminal->graphicsEffect())
            m_blurTerminal->setGraphicsEffect(nullptr);
        m_terminalBlurAnimation->deleteLater();
        m_terminalBlurAnimation = nullptr;
        m_blurTerminal = nullptr;
    }
    if (!m_terminal) return;

    auto *blur = new QGraphicsBlurEffect;
    blur->setBlurRadius(0);
    m_terminal->setGraphicsEffect(blur);
    m_blurTerminal = m_terminal;
    auto *animation = new QPropertyAnimation(blur, "blurRadius", this);
    animation->setDuration(190);
    animation->setStartValue(0.0);
    animation->setKeyValueAt(0.42, 9.0);
    animation->setEndValue(0.0);
    m_terminalBlurAnimation = animation;
    connect(animation, &QPropertyAnimation::finished, this, [this, animation, blur] {
        if (m_blurTerminal && m_blurTerminal->graphicsEffect() == blur)
            m_blurTerminal->setGraphicsEffect(nullptr);
        m_blurTerminal = nullptr;
        if (m_terminalBlurAnimation == animation) m_terminalBlurAnimation = nullptr;
        animation->deleteLater();
    });
    animation->start();
}

void MainWindow::toggleMaximize()
{
    if (isMaximized()) showNormal();
    else showMaximized();
}

void MainWindow::toggleTerminalFocus()
{
    if (m_pages->currentIndex() != 1) showTool(1);
    m_terminalFocused = !m_terminalFocused;
    if (m_terminalFocused) {
        m_lastWindowGeometry = geometry();
        m_wasMaximized = isMaximized();
        m_matrix->setIntensity(50);
        showFullScreen();
    } else {
        showNormal();
        if (m_wasMaximized) showMaximized();
        else if (m_lastWindowGeometry.isValid()) setGeometry(m_lastWindowGeometry);
        m_matrix->setIntensity(30);
    }
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        updateAnimationLoad();
    }
}

void MainWindow::updateQuietArea()
{
    if (!m_activePage || !m_matrix) return;
    m_matrix->setQuietRect(QRect(m_activePage->mapTo(m_root, QPoint(0, 0)), m_activePage->size()));
}

void MainWindow::updateAnimationLoad()
{
    QWidget *focus = QApplication::focusWidget();
    const bool typing = focus && m_activePage && m_activePage->isAncestorOf(focus);
    m_matrix->setFrameInterval(typing ? 100 : 66);
    const bool systemPageActive = m_pages && m_pages->currentIndex() == 2 && !isMinimized();
    if (m_monitor) {
        m_monitor->setFrameInterval(typing ? 100 : 66);
        m_monitor->setActive(systemPageActive);
    }
    if (m_radar) {
        m_radar->setFrameInterval(typing ? 100 : 66);
        m_radar->setActive(systemPageActive);
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    Q_UNUSED(watched);
    Q_UNUSED(event);
    return QMainWindow::eventFilter(watched, event);
}
