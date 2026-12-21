#pragma once

#include <QFont>
#include <QList>
#include <QUrl>
#include <QWidget>

class QTreeView;
class QFileSystemModel;
class QTabWidget;
class QLabel;
class QLineEdit;
class QPushButton;
class QDragEnterEvent;
class QDropEvent;

class WorkspaceEditor : public QWidget {
    Q_OBJECT
public:
    explicit WorkspaceEditor(QWidget* parent = nullptr);
    QString workspacePath() const { return m_workspace; }
    void openFile(const QString& path);
    void setEditorFont(const QFont& font);
    // Offers to save modified tabs. Returns false when the user cancels (keep the app open).
    bool confirmClose();
    // Handles folders and files dragged in from the OS: the first folder becomes the
    // workspace and files open in tabs.
    void openDroppedUrls(const QList<QUrl>& urls);

signals:
    void focusModeChanged(bool enabled);
    // The Run button: a shell command for a fresh terminal tab, or a page for Web Link.
    void terminalRunRequested(const QString& command, const QString& title);
    void browserOpenRequested(const QUrl& url);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void chooseFolder();
    void createFile();
    void createFolder();
    bool createEntry(bool folder, const QString& name, const QString& directory);
    QString targetDirectory() const;
    void showTreeMenu(const QPoint& position);
    void deletePath(const QString& path);
    void closeTabsUnder(const QString& path);
    void copyPath(const QString& path, bool relative);
    void revealPath(const QString& path);
    void runCurrentFile();
    void runPath(const QString& path);
    void setWorkspace(const QString& path);
    bool saveCurrent();
    void showFindBar();
    void hideFindBar();
    void findText(bool forward, bool fromSelectionStart = false);
    void goToLine();
    void saveAll();
    void toggleFocusMode();

    QString m_workspace;
    QFileSystemModel* m_model = nullptr;
    QTreeView* m_tree = nullptr;
    QTabWidget* m_tabs = nullptr;
    QLabel* m_workspaceLabel = nullptr;
    QLineEdit* m_newFileName = nullptr;
    QLabel* m_fileStatus = nullptr;
    QPushButton* m_focusButton = nullptr;
    QWidget* m_findBar = nullptr;
    QLineEdit* m_findInput = nullptr;
    QPushButton* m_findCase = nullptr;
    QLabel* m_findStatus = nullptr;
    bool m_focusMode = false;
    QFont m_editorFont;
};
