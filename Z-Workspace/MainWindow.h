#pragma once

#include <QMainWindow>
#include <QRect>
#include <QVector>

class TitleBar;
class StatusStrip;
class TerminalWidget;
class RadarWidget;
class SysMonitor;
class DashboardBackdrop;
class QLabel;
class QCloseEvent;
class QDragEnterEvent;
class QDropEvent;
class BrowserPanel;
class HudPanel;
class QStackedWidget;
class NeonButton;
class QPropertyAnimation;
class QTabWidget;
class WorkspaceEditor;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    // Folders or files dropped anywhere on the window open in the code editor.
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void toggleMaximize();
    void toggleTerminalFocus();
    void updateAnimationLoad();
    void showTool(int index);
    TerminalWidget* createTerminalTab(bool activate = true);
    void closeTerminalTab(int index);
    void cycleTerminalTabs(int direction);
    void animateTerminalSwitch();

    QWidget *m_root = nullptr;
    TitleBar *m_titleBar = nullptr;
    StatusStrip *m_status = nullptr;
    TerminalWidget *m_terminal = nullptr;
    RadarWidget *m_radar = nullptr;
    SysMonitor *m_monitor = nullptr;
    DashboardBackdrop *m_backdrop = nullptr;
    QLabel *m_clockLabel = nullptr;
    QWidget *m_navigation = nullptr;
    QStackedWidget *m_pages = nullptr;
    QWidget *m_activePage = nullptr;
    QTabWidget *m_terminalTabs = nullptr;
    QPropertyAnimation *m_terminalBlurAnimation = nullptr;
    TerminalWidget *m_blurTerminal = nullptr;
    QVector<NeonButton *> m_toolButtons;
    int m_terminalSequence = 0;
    bool m_terminalFocused = false;
    bool m_wasMaximized = false;
    WorkspaceEditor *m_workspaceEditor = nullptr;
    BrowserPanel *m_browser = nullptr;
    QRect m_lastWindowGeometry;
};
