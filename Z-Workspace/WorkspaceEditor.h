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

signals:
    void focusModeChanged(bool enabled);

private:
    void chooseFolder();
    void createFile();
    void setWorkspace(const QString& path);
    void saveCurrent();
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
    bool m_focusMode = false;
    QFont m_editorFont;
};
