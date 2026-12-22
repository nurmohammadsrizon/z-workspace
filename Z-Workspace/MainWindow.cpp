#include "MainWindow.h"

#include "BrowserPanel.h"
#include "ApiTesterPanel.h"
#include "Fx.h"
#include "Monitors.h"
#include "Polish.h"
#include "OperationsPanel.h"
#include "TerminalWidget.h"
#include "Theme.h"
#include "Widgets.h"
#include "WorkspaceEditor.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QKeySequence>
#include <QPushButton>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFontInfo>
#include <QMessageBox>
#include <QTimer>
#include <QFormLayout>
#include <QGridLayout>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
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

    m_backdrop = new DashboardBackdrop(m_root);
    stack->addWidget(m_backdrop);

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
    const QStringList toolNames{"⌘  CODE EDITOR", "▸  TERMINAL", "◉  SYSTEM", "▤  TOOLBOX", "◎  WEB LINK", "⇄  API TESTER", "⚙  SETTINGS"};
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
    m_workspaceEditor = new WorkspaceEditor(editorPanel);
    editorPanel->body()->addWidget(m_workspaceEditor);
    setAcceptDrops(true);
    // Run button: programs run in a brand-new terminal tab, web pages open in Web Link.
    connect(m_workspaceEditor, &WorkspaceEditor::terminalRunRequested, this, [this](const QString &command, const QString &title) {
        showTool(1);
        TerminalWidget *terminal = createTerminalTab(true);
        if (!terminal) return;
        const int tab = m_terminalTabs->indexOf(terminal);
        if (tab >= 0) {
            m_terminalTabs->setTabText(tab, title);
            m_terminalTabs->setTabToolTip(tab, title);
        }
        terminal->runCommand(command);
        terminal->focusInput();
    });
    connect(m_workspaceEditor, &WorkspaceEditor::browserOpenRequested, this, [this](const QUrl &url) {
        showTool(4);
        if (m_browser) m_browser->openUrl(url);
    });
    connect(m_workspaceEditor, &WorkspaceEditor::focusModeChanged, this, [this](bool focused) {
        m_navigation->setVisible(!focused);
        m_titleBar->setVisible(!focused);
        m_status->setVisible(!focused);
        updateAnimationLoad();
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
    connect(operationsPanel, &OperationsPanel::openFileRequested, this, [this](const QString& path) {
        showTool(0);
        m_workspaceEditor->openFile(path);
    });
    m_pages->addWidget(toolsPanel);

    // Web Link is not a child of the stack: a hidden web view can interrupt playback, so
    // it is laid over an empty page and only moved off screen while another tool is used.
    auto* browserPanel = new HudPanel("WEB LINK", content);
    m_browser = new BrowserPanel(browserPanel);
    browserPanel->body()->addWidget(m_browser);
    m_browserPanel = browserPanel;
    m_browserSlot = new QWidget(content);
    m_browserSlot->installEventFilter(this);
    m_pages->addWidget(m_browserSlot);

    auto* apiPanel = new HudPanel("API TESTER  //  REST WORKBENCH", content);
    apiPanel->body()->setContentsMargins(8, 34, 8, 8);
    apiPanel->body()->setSpacing(0);
    apiPanel->body()->addWidget(new ApiTesterPanel(apiPanel));
    m_pages->addWidget(apiPanel);

    auto* settingsPanel = new HudPanel("SYSTEM CONFIGURATION  //  PERSONALIZE YOUR WORKSPACE", content);
    settingsPanel->body()->setContentsMargins(12, 38, 12, 12);
    settingsPanel->body()->setSpacing(0);
    auto* settingsScroll = new QScrollArea(settingsPanel);
    settingsScroll->setWidgetResizable(true);
    settingsScroll->setFrameShape(QFrame::NoFrame);
    settingsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    settingsScroll->setStyleSheet("QScrollArea { background:transparent; border:0; } QScrollArea > QWidget > QWidget { background:transparent; }");
    auto* settingsContent = new QWidget(settingsScroll);
    settingsContent->setStyleSheet(
        "QLabel { color:#d9f5ff; background:transparent; }"
        "QLabel#settingsHint { color:#a8cbd7; font-size:11px; padding:2px 2px 10px 2px; }"
        "QComboBox, QSpinBox { color:#e8fbff; background:#081426; border:1px solid #286073; border-radius:4px; padding:8px 10px; min-height:22px; selection-background-color:#087b8a; font-size:12px; }"
        "QComboBox:hover, QSpinBox:hover { border:1px solid #00f0ff; background:#0b1c30; }"
        "QComboBox:focus, QSpinBox:focus { border:2px solid #00f0ff; }"
        "QComboBox QAbstractItemView { color:#e8fbff; background:#081426; selection-color:#ffffff; selection-background-color:#087b8a; border:1px solid #00f0ff; outline:0; }"
        "QComboBox::drop-down { background:#0d2034; border-left:1px solid #286073; width:25px; }"
        "QPushButton#accentButton { color:#e8fbff; background:#0b1b2e; border:1px solid #00f0ff; border-radius:4px; padding:9px 12px; text-align:left; font-size:12px; }"
        "QPushButton#accentButton:hover { background:#103047; }"
        "QPushButton#accentButton:focus { border:2px solid #ffffff; }"
        "QCheckBox { color:#e2f7ff; background:rgba(9,22,39,235); border:1px solid rgba(0,240,255,80); border-radius:4px; spacing:10px; padding:10px 12px; min-height:24px; font-size:12px; }"
        "QCheckBox:hover { color:#ffffff; background:rgba(0,160,185,55); border:1px solid rgba(0,240,255,200); }"
        "QCheckBox:focus { border:2px solid #00f0ff; }"
        "QCheckBox::indicator { width:17px; height:17px; border:1px solid #6a9aaa; border-radius:3px; background:#07101e; }"
        "QCheckBox::indicator:checked { background:#00bccc; border:1px solid #a4ffff; image:url(:/ui/check.png); }"
        "QCheckBox::indicator:hover { border:1px solid #00f0ff; }"
        "QSpinBox { padding-right:30px; }"
        "QSpinBox::up-button, QSpinBox::down-button { subcontrol-origin:border; width:26px; background:#0d2034; border-left:1px solid #286073; }"
        "QSpinBox::up-button { subcontrol-position:top right; border-top-right-radius:4px; border-bottom:1px solid #286073; }"
        "QSpinBox::down-button { subcontrol-position:bottom right; border-bottom-right-radius:4px; }"
        "QSpinBox::up-button:hover, QSpinBox::down-button:hover { background:#14405a; }"
        "QSpinBox::up-button:pressed, QSpinBox::down-button:pressed { background:#087b8a; }"
        "QComboBox::drop-down:hover { background:#14405a; }"
        "QLabel#settingsNote { color:#8fb7c4; font-size:11px; padding:0 2px; }"
        "QLabel#settingsStatus { color:#a8ff60; font-size:12px; font-weight:600; padding:0 2px; }"
        "QScrollBar:vertical { background:#07101e; width:10px; margin:2px; border:0; }"
        "QScrollBar::handle:vertical { background:#245367; min-height:28px; border-radius:4px; }"
        "QScrollBar::handle:vertical:hover { background:#00aebe; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; }"
    );
    auto* settingsRoot = new QVBoxLayout(settingsContent);
    settingsRoot->setContentsMargins(2, 2, 8, 8);
    settingsRoot->setSpacing(12);
    auto* settingsColumns = new QHBoxLayout;
    settingsColumns->setSpacing(12);
    settingsRoot->addLayout(settingsColumns, 1);

    auto* appearancePanel = new HudPanel("APPEARANCE  //  EDITOR", settingsContent);
    appearancePanel->setMinimumWidth(320);
    auto* appearanceLayout = new QVBoxLayout;
    appearanceLayout->setContentsMargins(2, 0, 2, 2);
    appearanceLayout->setSpacing(12);
    auto* appearanceHint = new QLabel("Tune the editor typography and interface accent.", appearancePanel);
    appearanceHint->setObjectName("settingsHint");
    appearanceHint->setWordWrap(true);
    appearanceLayout->addWidget(appearanceHint);
    auto* settingsForm = new QFormLayout;
    settingsForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    settingsForm->setFormAlignment(Qt::AlignTop);
    settingsForm->setHorizontalSpacing(16);
    settingsForm->setVerticalSpacing(16);
    auto* fontFamily = new QFontComboBox(appearancePanel);
    auto* fontSize = new QSpinBox(appearancePanel);
    fontSize->setRange(7, 36);
    fontSize->setSuffix(" pt");
    QSettings userSettings;
    // Prefer Cascadia Code, but fall back to the system monospace font when it is not
    // installed so code never ends up in a proportional UI font by default.
    auto defaultEditorFont = [] {
        QFont preferred(QStringLiteral("Cascadia Code"));
        if (QFontInfo(preferred).exactMatch()) return preferred;
        const QStringList families = QFontDatabase::families();
        const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        if (families.contains(fixed.family())) return fixed;
        for (const QString& family : families)
            if (QFontDatabase::isFixedPitch(family)) return QFont(family);
        return fixed;
    };
    const QFont defaultFont = defaultEditorFont();
    fontFamily->setCurrentFont(QFont(userSettings.value("editor/fontFamily", defaultFont.family()).toString()));
    fontSize->setValue(userSettings.value("editor/fontSize", 10).toInt());
    auto applyEditorFont = [this, fontFamily, fontSize] {
        QFont font = fontFamily->currentFont();
        font.setStyleHint(QFont::Monospace, QFont::PreferAntialias);
        font.setPointSize(fontSize->value());
        m_workspaceEditor->setEditorFont(font);
        QSettings().setValue("editor/fontFamily", font.family());
        QSettings().setValue("editor/fontSize", font.pointSize());
    };
    connect(fontFamily, &QFontComboBox::currentFontChanged, this, [applyEditorFont](const QFont&) { applyEditorFont(); });
    connect(fontSize, QOverload<int>::of(&QSpinBox::valueChanged), this, [applyEditorFont](int) { applyEditorFont(); });
    auto* themeBox = new QComboBox(appearancePanel);
    themeBox->addItem("Cyber Cyan", "cyan");
    themeBox->addItem("Neon Magenta", "magenta");
    themeBox->addItem("Matrix Green", "green");
    themeBox->addItem("Sunset Amber", "amber");
    themeBox->addItem("Royal Violet", "violet");
    themeBox->setCurrentIndex(qMax(0, themeBox->findData(userSettings.value("appearance/theme", "cyan").toString())));
    Theme::I().set(themeBox->currentData().toString());
    settingsForm->addRow("Color theme", themeBox);
    settingsForm->addRow("Editor font", fontFamily);
    settingsForm->addRow("Font size", fontSize);
    applyEditorFont();

    auto* colorButton = new QPushButton("Choose accent color…", appearancePanel);
    colorButton->setObjectName("accentButton");
    settingsForm->addRow("Application accent", colorButton);
    if (userSettings.contains("appearance/accent")) {
        QColor storedAccent(userSettings.value("appearance/accent").toString());
        if (storedAccent.isValid()) {
            storedAccent.setAlpha(255);
            Theme::I().setPrimary(storedAccent);
        }
    }
    auto updateAccentButton = [colorButton] {
        const QColor accent = Theme::I().primary;
        colorButton->setText("Choose accent  ·  " + accent.name().toUpper());
        colorButton->setToolTip("Current application accent: " + accent.name().toUpper());
        colorButton->setStyleSheet(QString(
            "QPushButton#accentButton { color:#e8fbff; background:#0b1b2e; border:1px solid %1; border-radius:4px; padding:9px 12px; text-align:left; font-size:12px; }"
            "QPushButton#accentButton:hover { background:#103047; }"
            "QPushButton#accentButton:focus { border:2px solid #ffffff; }").arg(accent.name()));
    };
    updateAccentButton();
    connect(themeBox, QOverload<int>::of(&QComboBox::activated), this, [themeBox, updateAccentButton] {
        const QString name = themeBox->currentData().toString();
        Theme::I().set(name);
        updateAccentButton();
        QSettings stored;
        stored.setValue("appearance/theme", name);
        stored.remove("appearance/accent");  // the theme brings its own accent
    });
    connect(colorButton, &QPushButton::clicked, this, [this, updateAccentButton] {
        const QColor color = QColorDialog::getColor(Theme::I().primary, this, "Choose application accent");
        if (!color.isValid()) return;
        Theme::I().setPrimary(color);
        updateAccentButton();
        QSettings().setValue("appearance/accent", color.name());
    });

    appearanceLayout->addLayout(settingsForm);
    auto* resetAppearanceButton = new NeonButton("RESET APPEARANCE", appearancePanel);
    resetAppearanceButton->setIcon(QIcon(QStringLiteral(":/ui/icon-reset.png")));
    resetAppearanceButton->setToolTip("Restore the default editor font, font size and accent colour");
    resetAppearanceButton->setMinimumHeight(34);
    appearanceLayout->addWidget(resetAppearanceButton, 0, Qt::AlignLeft);
    appearanceLayout->addStretch();
    appearancePanel->body()->addLayout(appearanceLayout);
    settingsColumns->addWidget(appearancePanel, 2);

    auto* visibilityPanel = new HudPanel("WORKSPACE  //  VISIBILITY", settingsContent);
    auto* visibilityLayout = new QVBoxLayout;
    visibilityLayout->setContentsMargins(2, 0, 2, 2);
    visibilityLayout->setSpacing(10);
    auto* visibilityHint = new QLabel("Choose which panels and interface elements stay on screen.", visibilityPanel);
    visibilityHint->setObjectName("settingsHint");
    visibilityHint->setWordWrap(true);
    visibilityLayout->addWidget(visibilityHint);
    auto* visibilityGrid = new QGridLayout;
    visibilityGrid->setContentsMargins(0, 0, 0, 0);
    visibilityGrid->setHorizontalSpacing(10);
    visibilityGrid->setVerticalSpacing(9);
    visibilityLayout->addLayout(visibilityGrid);
    visibilityLayout->addStretch();
    visibilityPanel->body()->addLayout(visibilityLayout);
    settingsColumns->addWidget(visibilityPanel, 3);

    int visibilityRow = 0;
    QVector<QCheckBox*> visibilityToggles;
    auto addVisibility = [&](const QString& label, bool initial, auto setter) {
        auto* toggle = new QCheckBox(label, visibilityPanel);
        toggle->setProperty("defaultChecked", initial);
        visibilityToggles.push_back(toggle);
        toggle->setCursor(Qt::PointingHandCursor);
        toggle->setMinimumHeight(46);
        if (label == "Navigation bar")
            toggle->setToolTip("Show or hide the navigation bar. Use Ctrl+, to reopen Settings when it is hidden.");
        else if (label.startsWith("Show "))
            toggle->setToolTip("Show or hide the " + label.mid(5) + " entry in the navigation bar.");
        else
            toggle->setToolTip("Show or hide the " + label.toLower() + " in the workspace.");
        toggle->setChecked(userSettings.value("visibility/" + label, initial).toBool());
        setter(toggle->isChecked());
        connect(toggle, &QCheckBox::toggled, this, [setter, label](bool checked) { setter(checked); QSettings().setValue("visibility/" + label, checked); });
        visibilityGrid->addWidget(toggle, visibilityRow / 2, visibilityRow % 2);
        ++visibilityRow;
    };
    addVisibility("Navigation bar", true, [this](bool on) { m_navigation->setVisible(on); });
    addVisibility("Status bar", true, [this](bool on) { if (m_status) m_status->setVisible(on); });
    addVisibility("Animated background", true, [this](bool on) { m_backdrop->setVisible(on); });
    addVisibility("Signal radar", true, [this](bool on) { if (m_radar && m_radar->parentWidget()) m_radar->parentWidget()->setVisible(on); });
    const QStringList toolVisibility{"Code editor", "Terminal", "System monitor", "Toolbox", "Web link", "API tester"};
    for (int i = 0; i < toolVisibility.size(); ++i) {
        const int index = i;
        addVisibility("Show " + toolVisibility[i], true, [this, index](bool on) { m_toolButtons[index]->setVisible(on); });
    }
    auto* resetVisibilityButton = new NeonButton("SHOW ALL PANELS", visibilityPanel);
    resetVisibilityButton->setIcon(QIcon(QStringLiteral(":/ui/icon-reset.png")));
    resetVisibilityButton->setToolTip("Restore the default panel and navigation visibility");
    resetVisibilityButton->setMinimumHeight(34);
    visibilityLayout->addWidget(resetVisibilityButton, 0, Qt::AlignLeft);

    // ── Reset / maintenance ──
    auto* maintenancePanel = new HudPanel("MAINTENANCE  //  RESET", settingsContent);
    auto* maintenanceLayout = new QVBoxLayout;
    maintenanceLayout->setContentsMargins(2, 0, 2, 2);
    maintenanceLayout->setSpacing(10);
    auto* maintenanceNote = new QLabel(
        "Reset restores the editor font, accent colour and panel visibility. "
        "Your projects, files, open tabs and API request history are never touched.", maintenancePanel);
    maintenanceNote->setObjectName("settingsNote");
    maintenanceNote->setWordWrap(true);
    maintenanceLayout->addWidget(maintenanceNote);
    auto* maintenanceButtons = new QHBoxLayout;
    maintenanceButtons->setSpacing(10);
    auto* backButton = new NeonButton("BACK TO EDITOR", maintenancePanel);
    backButton->setIcon(QIcon(QStringLiteral(":/ui/icon-back.png")));
    backButton->setToolTip("Return to the code editor (Ctrl+1)");
    backButton->setMinimumHeight(36);
    auto* resetAllButton = new NeonButton("RESET ALL SETTINGS", maintenancePanel, true);
    resetAllButton->setIcon(QIcon(QStringLiteral(":/ui/icon-reset.png")));
    resetAllButton->setToolTip("Restore every setting to its default value (asks for confirmation)");
    resetAllButton->setMinimumHeight(36);
    auto* resetStatus = new QLabel(maintenancePanel);
    resetStatus->setObjectName("settingsStatus");
    maintenanceButtons->addWidget(backButton);
    maintenanceButtons->addWidget(resetAllButton);
    maintenanceButtons->addWidget(resetStatus, 1);
    maintenanceLayout->addLayout(maintenanceButtons);
    maintenancePanel->body()->addLayout(maintenanceLayout);
    settingsRoot->addWidget(maintenancePanel);

    // Reset helpers. Updating the controls applies the defaults live; the stored keys
    // are then removed so a fresh install and a reset install behave identically.
    auto resetAppearance = [fontFamily, fontSize, themeBox, updateAccentButton, defaultFont] {
        themeBox->setCurrentIndex(0);
        fontFamily->setCurrentFont(defaultFont);
        fontSize->setValue(10);
        Theme::I().set(QStringLiteral("cyan"));
        updateAccentButton();
        QSettings stored;
        stored.remove(QStringLiteral("editor"));
        stored.remove(QStringLiteral("appearance"));
        stored.sync();
    };
    auto resetVisibility = [visibilityToggles] {
        for (QCheckBox* toggle : visibilityToggles) toggle->setChecked(toggle->property("defaultChecked").toBool());
        QSettings stored;
        stored.remove(QStringLiteral("visibility"));
        stored.sync();
    };
    auto announce = [resetStatus](const QString& message) {
        resetStatus->setText(message);
        QTimer::singleShot(5000, resetStatus, [resetStatus, message] {
            if (resetStatus->text() == message) resetStatus->clear();
        });
    };
    connect(resetAppearanceButton, &QPushButton::clicked, this, [resetAppearance, announce] {
        resetAppearance();
        announce("Appearance restored to defaults.");
    });
    connect(resetVisibilityButton, &QPushButton::clicked, this, [resetVisibility, announce] {
        resetVisibility();
        announce("All panels are visible again.");
    });
    connect(backButton, &QPushButton::clicked, this, [this] { showTool(0); });
    connect(resetAllButton, &QPushButton::clicked, this, [this, resetAppearance, resetVisibility, announce] {
        QMessageBox confirm(this);
        confirm.setIcon(QMessageBox::Warning);
        confirm.setWindowTitle("Reset all settings");
        confirm.setText("Reset all settings to their defaults?");
        confirm.setInformativeText("The editor font, font size, accent colour and panel visibility will be restored. "
                                   "Your projects, files and API history are not affected.");
        auto* resetNow = confirm.addButton("Reset all settings", QMessageBox::DestructiveRole);
        auto* keep = confirm.addButton("Keep my settings", QMessageBox::RejectRole);
        confirm.setDefaultButton(keep);
        confirm.setEscapeButton(keep);
        confirm.exec();
        if (confirm.clickedButton() != resetNow) return;
        resetAppearance();
        resetVisibility();
        announce("All settings were reset to their defaults.");
    });
    settingsScroll->setWidget(settingsContent);
    settingsPanel->body()->addWidget(settingsScroll);
    m_pages->addWidget(settingsPanel);

    body->addWidget(m_pages, 1);
    outer->addLayout(body, 1);
    m_status = new StatusStrip(content);
    m_status->setCwd(QDir::homePath());
    m_status->setVisible(userSettings.value("visibility/Status bar", true).toBool());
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
    auto *settingsShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Comma")), this);
    settingsShortcut->setContext(Qt::ApplicationShortcut);
    connect(settingsShortcut, &QShortcut::activated, this, [this] { showTool(6); });

    connect(qApp, &QApplication::focusChanged, this, [this] { updateAnimationLoad(); });
    setStyleSheet("QMainWindow { background:#050817; }");
    Polish::install(this);
    showTool(0);
}

void MainWindow::placeBrowser()
{
    if (!m_browserPanel || !m_pages || !m_browserSlot) return;
    const bool current = m_pages->currentWidget() == m_browserSlot;
    const QRect area = m_pages->geometry();
    if (area.width() < 200) return;  // not laid out yet
    m_browserPanel->setGeometry(current ? area : area.translated(-20000, 0));
    m_browserPanel->setEnabled(current);  // keeps keyboard focus out while off screen
    if (current) m_browserPanel->raise();
}

void MainWindow::showTool(int index)
{
    if (!m_pages || index < 0 || index >= m_pages->count()) return;
    m_pages->setCurrentIndex(index);
    for (int i = 0; i < m_toolButtons.size(); ++i) m_toolButtons[i]->setChecked(i == index);
    m_activePage = m_pages->currentWidget();
    placeBrowser();
    if (index == 1 && m_terminal) m_terminal->focusInput();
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
        showFullScreen();
    } else {
        showNormal();
        if (m_wasMaximized) showMaximized();
        else if (m_lastWindowGeometry.isValid()) setGeometry(m_lastWindowGeometry);
    }
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange || event->type() == QEvent::ActivationChange) {
        updateAnimationLoad();
    }
}

void MainWindow::updateAnimationLoad()
{
    QWidget *focus = QApplication::focusWidget();
    const bool typing = focus && m_activePage && m_activePage->isAncestorOf(focus);
    const bool systemPageActive = m_pages && m_pages->currentIndex() == 2 && !isMinimized();
    if (m_monitor) {
        m_monitor->setFrameInterval(typing ? 400 : 250);
        m_monitor->setActive(systemPageActive);
    }
    if (m_radar) {
        m_radar->setFrameInterval(typing ? 200 : 120);
        m_radar->setActive(systemPageActive);
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // Follow the page area as the window or the navigation bar changes size.
    if (watched == m_browserSlot && (event->type() == QEvent::Resize || event->type() == QEvent::Move || event->type() == QEvent::Show))
        QTimer::singleShot(0, this, [this] { placeBrowser(); });
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // Never lose edits silently: offer to save, discard or stay.
    if (m_workspaceEditor && !m_workspaceEditor->confirmClose()) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    if (!m_workspaceEditor || !event->mimeData()->hasUrls()) return;
    showTool(0);
    m_workspaceEditor->openDroppedUrls(event->mimeData()->urls());
    event->acceptProposedAction();
}
