#pragma once

#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QPoint;
class QFileSystemModel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QTableWidget;
class QTimer;
class QTreeView;

// Desktop tools that use the host operating system's native services.
class OperationsPanel : public QWidget {
    Q_OBJECT
public:
    explicit OperationsPanel(QWidget* parent = nullptr);

signals:
    void openFileRequested(const QString& path);

private:
    void buildNetworkPage();
    void buildProcessPage();
    void buildFilesPage();
    void scanWifi();
    void connectWifi();
    void refreshProcesses();
    void openPath();
    void createFile();
    void createFolder();
    void setDirectory(const QString& path);
    QString targetDirectory() const;
    void showFileMenu(const QPoint& pos);
    void renameSelected();
    void deleteSelected();
    void loadApplications();
    void launchApplication();

    QTableWidget* m_wifiTable = nullptr;
    QPlainTextEdit* m_networkStatus = nullptr;
    QProcess* m_wifiScan = nullptr;
    QProcess* m_wifiConnect = nullptr;

    QTableWidget* m_processTable = nullptr;
    QProcess* m_processQuery = nullptr;
    QTimer* m_processTimer = nullptr;

    QLineEdit* m_location = nullptr;
    QTreeView* m_files = nullptr;
    QFileSystemModel* m_fileModel = nullptr;
    QComboBox* m_apps = nullptr;
    QLineEdit* m_newName = nullptr;
    QComboBox* m_template = nullptr;
    QLabel* m_fileStatus = nullptr;
    QString m_currentDir;
    QString m_wifiProfilePath;
    QString m_pendingWifiSsid;
    bool m_wifiImportPending = false;
};
