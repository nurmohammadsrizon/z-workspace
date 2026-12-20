#pragma once

#include <QWidget>
#include <QFont>

class QTreeView;
class QFileSystemModel;
class QTabWidget;
class QLabel;
class QLineEdit;
class QPushButton;

class WorkspaceEditor : public QWidget {
    Q_OBJECT
public:
    explicit WorkspaceEditor(QWidget* parent = nullptr);
    QString workspacePath() const { return m_workspace; }
    void openFile(const QString& path);
    void setEditorFont(const QFont& font);
    // Offers to save modified tabs. Returns false when the user cancels (keep the app open).
    bool confirmClose();

signals:
    void focusModeChanged(bool enabled);

private:
    void chooseFolder();
    void createFile();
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
