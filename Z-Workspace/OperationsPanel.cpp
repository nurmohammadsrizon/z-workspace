#include "OperationsPanel.h"
#include "FileReaderDialog.h"
#include "Widgets.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <iterator>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSettings>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QTreeView>
#include <QTemporaryFile>
#include <QUrl>
#include <QVBoxLayout>

namespace {
QPushButton* button(const QString& text, QWidget* parent) {
    return new NeonButton(text, parent);
}

QString cleanExec(QString exec) {
    for (const QString& token : {"%f", "%F", "%u", "%U", "%d", "%D", "%n", "%N", "%i", "%c", "%k", "%v", "%m"})
        exec.replace(token, "");
    return exec.simplified();
}

QString xmlEscape(QString value) {
    value.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("\"", "&quot;").replace("'", "&apos;");
    return value;
}
}

OperationsPanel::OperationsPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    auto* tabs = new QTabWidget(this);
    tabs->setDocumentMode(true);
    layout->addWidget(tabs);

    auto* network = new QWidget(tabs);
    auto* processes = new QWidget(tabs);
    auto* files = new QWidget(tabs);
    tabs->addTab(network, "NETWORK");
    tabs->addTab(processes, "PROCESSES");
    tabs->addTab(files, "FILES + APPS");
    network->setObjectName("networkPage");
    processes->setObjectName("processPage");
    files->setObjectName("filesPage");
    buildNetworkPage();
    buildProcessPage();
    buildFilesPage();
    setStyleSheet("QTabWidget { background:#020611; }"
                  "QTabWidget::pane { border:1px solid #165064; background:#020611; }"
                  "QTabBar { background:#071321; }"
                  "QTabBar::tab { color:#9defff; background:#081426; border:1px solid #17334a; padding:7px 13px; margin-right:3px; }"
                  "QTabBar::tab:selected { color:#031018; background:#00d8e8; border-color:#00f0ff; font-weight:bold; }"
                  "QTabBar::tab:hover:!selected { color:#eaffff; background:#13283e; }"
                  "QTableWidget, QTreeView, QPlainTextEdit, QLineEdit, QComboBox { background: rgba(2,6,17,235); color: #c9f7ff; border: 1px solid rgba(0,240,255,100); }"
                  "QHeaderView { background:#071321; }"
                  "QHeaderView::section { background:#102237; color:#00e5ff; padding:5px 7px; border:0; border-right:1px solid #173b50; border-bottom:1px solid #00aebc; }"
                  "QPushButton { color: #eaffff; background: rgba(0,240,255,45); border: 1px solid rgba(0,240,255,150); padding: 6px 10px; }"
                  "QPushButton:hover { background: rgba(0,240,255,100); }");
}

void OperationsPanel::buildNetworkPage() {
    auto* page = findChild<QWidget*>("networkPage");
    auto* layout = new QVBoxLayout(page);
#ifdef Q_OS_WIN
    auto* note = new QLabel("Wi-Fi uses the Windows WLAN service. Passwords are used to create a temporary connection profile.", page);
#else
    auto* note = new QLabel("Wi-Fi uses NetworkManager. Passwords are supplied only to the current connection attempt and are not saved by Z Workspace.", page);
#endif
    note->setWordWrap(true);
    layout->addWidget(note);
    m_wifiTable = new QTableWidget(0, 3, page);
    m_wifiTable->setHorizontalHeaderLabels({"NETWORK", "SIGNAL", "SECURITY"});
    m_wifiTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_wifiTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_wifiTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(m_wifiTable, 1);
    auto* controls = new QHBoxLayout;
    auto* scan = button("SCAN WI-FI", page);
    auto* connectButton = button("CONNECT SELECTED", page);
    controls->addWidget(scan);
    controls->addWidget(connectButton);
    controls->addStretch();
    layout->addLayout(controls);
    m_networkStatus = new QPlainTextEdit(page);
    m_networkStatus->setReadOnly(true);
    m_networkStatus->setMaximumBlockCount(12);
    m_networkStatus->setFixedHeight(78);
    layout->addWidget(m_networkStatus);
    connect(scan, &QPushButton::clicked, this, &OperationsPanel::scanWifi);
    connect(connectButton, &QPushButton::clicked, this, &OperationsPanel::connectWifi);
    m_wifiScan = new QProcess(this);
    connect(m_wifiScan, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [this](int code, QProcess::ExitStatus) {
        const QString result = QString::fromUtf8(m_wifiScan->readAllStandardOutput());
        const QString error = QString::fromUtf8(m_wifiScan->readAllStandardError());
        m_wifiTable->setRowCount(0);
#ifdef Q_OS_WIN
        QString ssid, signal = "—", security = "WLAN";
        auto addNetwork = [this, &ssid, &signal, &security] {
            if (ssid.trimmed().isEmpty()) return;
            const int row = m_wifiTable->rowCount();
            m_wifiTable->insertRow(row);
            m_wifiTable->setItem(row, 0, new QTableWidgetItem(ssid.trimmed()));
            m_wifiTable->setItem(row, 1, new QTableWidgetItem(signal));
            m_wifiTable->setItem(row, 2, new QTableWidgetItem(security));
        };
        static const QRegularExpression ssidLine("^\\s*SSID\\s+\\d+\\s*:\\s*(.*)$", QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression signalLine("(\\d{1,3})%");
        for (const QString& line : result.split('\n')) {
            const auto match = ssidLine.match(line);
            if (match.hasMatch()) {
                addNetwork();
                ssid = match.captured(1);
                signal = "—";
                security = "WLAN";
            } else if (line.contains("%")) {
                const auto level = signalLine.match(line);
                if (level.hasMatch()) signal = level.captured(1) + "%";
            } else if (line.contains("Authentication", Qt::CaseInsensitive) || line.contains("Encryption", Qt::CaseInsensitive)) {
                security = line.section(':', 1).trimmed();
            }
        }
        addNetwork();
        m_networkStatus->setPlainText(code == 0 ? QString("Scan complete: %1 networks found.").arg(m_wifiTable->rowCount()) : error);
#else
        QString ssid, signal, security;
        for (const QString& line : result.split('\n')) {
            const int colon = line.indexOf(':');
            if (colon < 0) continue;
            const QString key = line.left(colon).trimmed();
            const QString value = line.mid(colon + 1).trimmed();
            if (key == "SSID") ssid = value;
            else if (key == "SIGNAL") signal = value;
            else if (key == "SECURITY") security = value;
            if (!ssid.isEmpty() && !signal.isEmpty()) {
                const int row = m_wifiTable->rowCount();
                m_wifiTable->insertRow(row);
                m_wifiTable->setItem(row, 0, new QTableWidgetItem(ssid));
                m_wifiTable->setItem(row, 1, new QTableWidgetItem(signal + "%"));
                m_wifiTable->setItem(row, 2, new QTableWidgetItem(security.isEmpty() ? "OPEN" : security));
                ssid.clear(); signal.clear(); security.clear();
            }
        }
        m_networkStatus->setPlainText(code == 0 ? QString("Scan complete: %1 networks found.").arg(m_wifiTable->rowCount()) : error);
#endif
    });
    m_wifiConnect = new QProcess(this);
    connect(m_wifiConnect, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [this](int code, QProcess::ExitStatus) {
        const QString output = QString::fromUtf8(m_wifiConnect->readAllStandardOutput() + m_wifiConnect->readAllStandardError()).trimmed();
#ifdef Q_OS_WIN
        if (m_wifiImportPending) {
            m_wifiImportPending = false;
            if (code == 0) {
                m_networkStatus->setPlainText("Connecting to " + m_pendingWifiSsid + "…");
                m_wifiConnect->start("netsh", {"wlan", "connect", "name=" + m_pendingWifiSsid, "ssid=" + m_pendingWifiSsid});
            } else {
                m_networkStatus->setPlainText("Could not prepare the Wi-Fi profile.\n" + output);
                QFile::remove(m_wifiProfilePath);
                m_wifiProfilePath.clear();
            }
            return;
        }
        if (!m_wifiProfilePath.isEmpty()) { QFile::remove(m_wifiProfilePath); m_wifiProfilePath.clear(); }
#endif
        m_networkStatus->setPlainText(code == 0 ? "Connected successfully.\n" + output : "Connection failed.\n" + output);
    });
    scanWifi();
}

void OperationsPanel::scanWifi() {
    if (m_wifiScan->state() != QProcess::NotRunning) return;
    m_networkStatus->setPlainText("Scanning Wi-Fi networks…");
#ifdef Q_OS_WIN
    m_wifiScan->start("netsh", {"wlan", "show", "networks", "mode=bssid"});
#else
    m_wifiScan->start("nmcli", {"-m", "multiline", "-f", "SSID,SIGNAL,SECURITY", "device", "wifi", "list", "--rescan", "yes"});
#endif
}

void OperationsPanel::connectWifi() {
    const int row = m_wifiTable->currentRow();
    if (row < 0 || !m_wifiTable->item(row, 0)) { m_networkStatus->setPlainText("Select a Wi-Fi network first."); return; }
    const QString ssid = m_wifiTable->item(row, 0)->text();
    bool accepted = false;
    const QString password = QInputDialog::getText(this, "Connect to " + ssid, "Wi-Fi password (leave blank for open networks):", QLineEdit::Password, {}, &accepted);
    if (!accepted || m_wifiConnect->state() != QProcess::NotRunning) return;
    m_networkStatus->setPlainText("Connecting to " + ssid + "…");
#ifdef Q_OS_WIN
    m_pendingWifiSsid = ssid;
    if (password.isEmpty()) {
        m_wifiConnect->start("netsh", {"wlan", "connect", "name=" + ssid, "ssid=" + ssid});
        return;
    }
    QTemporaryFile profile(QDir::temp().filePath("Z Workspace-wifi-XXXXXX.xml"));
    profile.setAutoRemove(false);
    if (!profile.open()) { m_networkStatus->setPlainText("Could not create temporary Wi-Fi profile."); return; }
    const QByteArray xml = QString(
        "<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\">"
        "<name>%1</name><SSIDConfig><SSID><name>%1</name></SSID></SSIDConfig><connectionType>ESS</connectionType>"
        "<connectionMode>manual</connectionMode><MSM><security><authEncryption><authentication>WPA2PSK</authentication>"
        "<encryption>AES</encryption><useOneX>false</useOneX></authEncryption><sharedKey><keyType>passPhrase</keyType>"
        "<protected>false</protected><keyMaterial>%2</keyMaterial></sharedKey></security></MSM></WLANProfile>")
        .arg(xmlEscape(ssid), xmlEscape(password)).toUtf8();
    profile.write(xml);
    profile.flush();
    m_wifiProfilePath = profile.fileName();
    profile.close();
    m_wifiImportPending = true;
    m_wifiConnect->start("netsh", {"wlan", "add", "profile", "filename=" + m_wifiProfilePath, "user=current"});
#else
    QStringList args{"device", "wifi", "connect", ssid};
    if (!password.isEmpty()) args << "password" << password;
    m_wifiConnect->start("nmcli", args);
#endif
}

void OperationsPanel::buildProcessPage() {
    auto* page = findChild<QWidget*>("processPage");
    auto* layout = new QVBoxLayout(page);
    auto* note = new QLabel("Live process list, refreshed every 0.5 seconds. Your selection and scroll position are kept while it updates.", page);
    note->setWordWrap(true);
    layout->addWidget(note);
    m_processTable = new QTableWidget(0, 5, page);
#ifdef Q_OS_WIN
    m_processTable->setHorizontalHeaderLabels({"PID", "USER", "CPU(s)", "RAM(MB)", "PROCESS"});
#else
    m_processTable->setHorizontalHeaderLabels({"PID", "USER", "CPU", "RAM", "PROCESS"});
#endif
    m_processTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_processTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_processTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    layout->addWidget(m_processTable, 1);
    auto* refresh = button("REFRESH NOW", page);
    layout->addWidget(refresh);
    m_processQuery = new QProcess(this);
    m_processTable->setSortingEnabled(false);
    m_processTable->verticalHeader()->setVisible(false);
    m_processTable->verticalHeader()->setDefaultSectionSize(22);
    connect(m_processQuery, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [this](int, QProcess::ExitStatus) {
        const QStringList rows = QString::fromUtf8(m_processQuery->readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
        // Update cells in place instead of rebuilding the table: no flicker, selection and scroll survive.
        QString selectedPid;
        if (const auto* item = m_processTable->item(m_processTable->currentRow(), 0)) selectedPid = item->text();
        const int scroll = m_processTable->verticalScrollBar()->value();
        m_processTable->setUpdatesEnabled(false);
        int row = 0;
        int selectRow = -1;
        for (const QString& line : rows) {
#ifdef Q_OS_WIN
            const QStringList fields = line.split('|');
#else
            const QStringList fields = line.simplified().split(' ');
#endif
            if (fields.size() < 5) continue;
            if (row >= m_processTable->rowCount()) m_processTable->insertRow(row);
#ifdef Q_OS_WIN
            const QString values[5] = {fields[0], fields[1], fields[2], fields[3], fields.mid(4).join(' ')};
#else
            const QString values[5] = {fields[0], fields[1], fields[2] + "%", fields[3] + "%", fields.mid(4).join(' ')};
#endif
            for (int col = 0; col < 5; ++col) {
                QTableWidgetItem* item = m_processTable->item(row, col);
                if (!item) { item = new QTableWidgetItem; m_processTable->setItem(row, col, item); }
                if (item->text() != values[col]) item->setText(values[col]);
            }
            const double cpu = fields[2].toDouble();
#ifdef Q_OS_WIN
            m_processTable->item(row, 2)->setForeground(cpu >= 60 ? QColor("#ff2a6d") : cpu >= 10 ? QColor("#f9f871") : QColor("#c9f7ff"));
#else
            m_processTable->item(row, 2)->setForeground(cpu >= 50 ? QColor("#ff2a6d") : cpu >= 10 ? QColor("#f9f871") : QColor("#c9f7ff"));
#endif
            if (fields[0] == selectedPid) selectRow = row;
            ++row;
        }
        m_processTable->setRowCount(row);
        if (selectRow >= 0) {
            QSignalBlocker block(m_processTable);
            m_processTable->setCurrentCell(selectRow, m_processTable->currentColumn() < 0 ? 0 : m_processTable->currentColumn());
        }
        m_processTable->verticalScrollBar()->setValue(scroll);
        m_processTable->setUpdatesEnabled(true);
    });
    m_processTimer = new QTimer(this);
    m_processTimer->setInterval(500);
    connect(m_processTimer, &QTimer::timeout, this, &OperationsPanel::refreshProcesses);
    connect(refresh, &QPushButton::clicked, this, &OperationsPanel::refreshProcesses);
    m_processTimer->start();
    refreshProcesses();
}

void OperationsPanel::refreshProcesses() {
    if (!m_processTable->isVisible()) return;  // no work while the tab is hidden
    if (m_processQuery->state() == QProcess::NotRunning) {
#ifdef Q_OS_WIN
        const QString command = "Get-Process | Sort-Object -Descending CPU | Select-Object -First 80 | ForEach-Object { '{0}|Windows|{1}|{2}|{3}' -f $_.Id, [math]::Round($_.CPU,1), [math]::Round($_.WorkingSet64 / 1MB,1), $_.ProcessName }";
        m_processQuery->start("powershell.exe", {"-NoProfile", "-Command", command});
#else
        m_processQuery->start("ps", {"-eo", "pid=,user=,%cpu=,%mem=,comm=", "--sort=-%cpu"});
#endif
    }
}

namespace {
struct FileTemplate { const char* label; const char* ext; const char* body; bool executable; };

const FileTemplate kTemplates[] = {
    {"Empty file", "", "", false},
#ifdef Q_OS_WIN
    {"PowerShell script (.ps1)", "ps1", "Write-Output \"Hello from Z Workspace\"\n", false},
#else
    {"Bash script (.sh)", "sh", "#!/usr/bin/env bash\nset -euo pipefail\n\necho \"Hello from Z Workspace\"\n", true},
#endif
    {"Python script (.py)", "py", "#!/usr/bin/env python3\n\n\ndef main():\n    print(\"Hello from Z Workspace\")\n\n\nif __name__ == \"__main__\":\n    main()\n", true},
    {"C++ source (.cpp)", "cpp", "#include <iostream>\n\nint main() {\n    std::cout << \"Hello from Z Workspace\" << std::endl;\n    return 0;\n}\n", false},
    {"C source (.c)", "c", "#include <stdio.h>\n\nint main(void) {\n    printf(\"Hello from Z Workspace\\n\");\n    return 0;\n}\n", false},
    {"JavaScript (.js)", "js", "#!/usr/bin/env node\n\nconsole.log(\"Hello from Z Workspace\");\n", true},
    {"HTML page (.html)", "html", "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n  <meta charset=\"UTF-8\">\n  <title>Z Workspace</title>\n</head>\n<body>\n  <h1>Hello from Z Workspace</h1>\n</body>\n</html>\n", false},
    {"Markdown (.md)", "md", "# Title\n\n", false},
    {"Text file (.txt)", "txt", "", false},
};

bool validName(const QString& name) {
    if (name.isEmpty() || name == "." || name == ".." || name.contains('/') || name.contains(QChar('\0'))) return false;
#ifdef Q_OS_WIN
    if (name.contains('\\') || name.contains(':')) return false;
#endif
    return true;
}
} // namespace

void OperationsPanel::buildFilesPage() {
    auto* page = findChild<QWidget*>("filesPage");
    auto* layout = new QVBoxLayout(page);

    auto* pathRow = new QHBoxLayout;
    auto* up = button("▲ UP", page);
    m_location = new QLineEdit(QDir::homePath(), page);
    auto* go = button("GO", page);
    pathRow->addWidget(up);
    pathRow->addWidget(m_location, 1);
    pathRow->addWidget(go);
    layout->addLayout(pathRow);

    m_fileModel = new QFileSystemModel(this);
    m_fileModel->setRootPath(QDir::rootPath());  // watch the whole tree so new entries show up anywhere
    m_fileModel->setReadOnly(false);
    m_files = new QTreeView(page);
    m_files->setModel(m_fileModel);
    m_files->setSortingEnabled(true);
    m_files->sortByColumn(0, Qt::AscendingOrder);
    m_files->setContextMenuPolicy(Qt::CustomContextMenu);
    m_files->setEditTriggers(QAbstractItemView::EditKeyPressed);  // F2 renames in place
    m_files->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    layout->addWidget(m_files, 1);

    // Inline creation bar: no pop-up dialogs, so nothing can open behind the full-screen window.
    auto* createRow = new QHBoxLayout;
    m_newName = new QLineEdit(page);
    m_newName->setPlaceholderText("new name  (e.g. hello.py, build.sh, notes)  — Enter to create");
    m_template = new QComboBox(page);
    for (const auto& t : kTemplates) m_template->addItem(t.label);
    auto* newFile = button("+ FILE", page);
    auto* newFolder = button("+ FOLDER", page);
    createRow->addWidget(m_newName, 1);
    createRow->addWidget(m_template);
    createRow->addWidget(newFile);
    createRow->addWidget(newFolder);
    layout->addLayout(createRow);

    auto* fileControls = new QHBoxLayout;
    auto* open = button("OPEN / EDIT", page);
    auto* rename = button("RENAME", page);
    auto* remove = button("DELETE", page);
    m_fileStatus = new QLabel(page);
    m_fileStatus->setStyleSheet("color:#9defff;");
    fileControls->addWidget(open); fileControls->addWidget(rename); fileControls->addWidget(remove);
    fileControls->addWidget(m_fileStatus, 1);
    layout->addLayout(fileControls);

    auto* appRow = new QHBoxLayout;
    appRow->addWidget(new QLabel("Installed app:", page));
    m_apps = new QComboBox(page);
    appRow->addWidget(m_apps, 1);
    auto* launch = button("LAUNCH", page);
    appRow->addWidget(launch);
    layout->addLayout(appRow);

    connect(go, &QPushButton::clicked, this, [this] { setDirectory(m_location->text()); });
    connect(up, &QPushButton::clicked, this, [this] {
        QDir d(m_currentDir);
        if (d.cdUp()) setDirectory(d.absolutePath());
    });
    connect(m_location, &QLineEdit::returnPressed, go, &QPushButton::click);
    connect(open, &QPushButton::clicked, this, &OperationsPanel::openPath);
    connect(m_files, &QTreeView::doubleClicked, this, &OperationsPanel::openPath);
    connect(m_files, &QTreeView::customContextMenuRequested, this, &OperationsPanel::showFileMenu);
    connect(newFile, &QPushButton::clicked, this, &OperationsPanel::createFile);
    connect(newFolder, &QPushButton::clicked, this, &OperationsPanel::createFolder);
    connect(m_newName, &QLineEdit::returnPressed, this, &OperationsPanel::createFile);
    connect(rename, &QPushButton::clicked, this, &OperationsPanel::renameSelected);
    connect(remove, &QPushButton::clicked, this, &OperationsPanel::deleteSelected);
    connect(launch, &QPushButton::clicked, this, &OperationsPanel::launchApplication);
    // Choosing a template fills in a sensible extension.
    connect(m_template, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int i) {
        const QString ext = kTemplates[i].ext;
        QString name = m_newName->text().trimmed();
        if (ext.isEmpty()) return;
        if (name.isEmpty()) name = "untitled";
        const int dot = name.lastIndexOf('.');
        if (dot > 0) name = name.left(dot);
        m_newName->setText(name + "." + ext);
        m_newName->setFocus();
        m_newName->setSelection(0, name.size());
    });

    setDirectory(QDir::homePath());
    loadApplications();
}

void OperationsPanel::setDirectory(const QString& rawPath) {
    QString path = rawPath.trimmed();
    if (path == "~" || path.startsWith("~/") || path.startsWith("~\\")) path.replace(0, 1, QDir::homePath());
    const QFileInfo info(path);
    if (!info.exists() || !info.isDir()) {
        m_fileStatus->setText("✖ folder not found: " + rawPath);
        return;
    }
    m_currentDir = info.absoluteFilePath();
    m_location->setText(m_currentDir);
    m_files->setRootIndex(m_fileModel->index(m_currentDir));
    m_files->clearSelection();
    m_fileStatus->setText("in " + m_currentDir);
}

// New items go into the selected folder, or next to the selected file, or into the open folder.
QString OperationsPanel::targetDirectory() const {
    const QModelIndex index = m_files->currentIndex();
    if (index.isValid() && m_files->selectionModel()->isSelected(index)) {
        const QFileInfo info = m_fileModel->fileInfo(index);
        return info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    }
    return m_currentDir;
}

void OperationsPanel::openPath() {
    const QModelIndex index = m_files->currentIndex();
    if (!index.isValid()) return;
    const QFileInfo info = m_fileModel->fileInfo(index);
    if (info.isDir()) setDirectory(info.absoluteFilePath());
    else if (FileReaderDialog::canReadAsText(info.absoluteFilePath())) emit openFileRequested(info.absoluteFilePath());
    else QDesktopServices::openUrl(QUrl::fromLocalFile(info.absoluteFilePath()));
}

void OperationsPanel::createFile() {
    const FileTemplate& tpl = kTemplates[qBound(0, m_template->currentIndex(), int(std::size(kTemplates)) - 1)];
    QString name = m_newName->text().trimmed();
    if (name.isEmpty()) name = QString("untitled") + (QString(tpl.ext).isEmpty() ? "" : QString(".") + tpl.ext);
    if (!validName(name)) {
        m_fileStatus->setText("✖ use a plain name without '/'");
        return;
    }
    if (!QString(tpl.ext).isEmpty() && QFileInfo(name).suffix().isEmpty()) name += QString(".") + tpl.ext;

    const QDir directory(targetDirectory());
    const QString path = directory.absoluteFilePath(name);
    if (QFileInfo::exists(path)) {
        m_fileStatus->setText("✖ already exists: " + name);
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        m_fileStatus->setText("✖ " + file.errorString());
        return;
    }
    const QByteArray contents(tpl.body);
    if (file.write(contents) != contents.size() || !file.flush()) {
        const QString error = file.errorString();
        file.close();
        QFile::remove(path);
        m_fileStatus->setText("✖ could not write " + path + ": " + error);
        QMessageBox::warning(this, "File creation failed", "Could not write:\n" + path + "\n\n" + error);
        return;
    }
    file.close();

    // Scripts with a shebang become executable right away (./build.sh works).
    const bool hasShebang = QByteArray(tpl.body).startsWith("#!");
    if (tpl.executable || hasShebang || QFileInfo(name).suffix() == "sh") {
        file.setPermissions(file.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
    }

    m_newName->clear();
    m_fileStatus->setText("✔ created " + path);
    const QModelIndex created = m_fileModel->index(path);
    if (created.isValid()) { m_files->expand(created.parent()); m_files->setCurrentIndex(created); }
    emit openFileRequested(path);
}

void OperationsPanel::createFolder() {
    QString name = m_newName->text().trimmed();
    if (name.isEmpty()) name = "new-folder";
    if (!validName(name)) {
        m_fileStatus->setText("✖ use a plain name without '/'");
        return;
    }
    QDir directory(targetDirectory());
    if (directory.exists(name)) { m_fileStatus->setText("✖ already exists: " + name); return; }
    if (!directory.mkdir(name)) {
        m_fileStatus->setText("✖ cannot create folder here (permission?)");
        return;
    }
    m_newName->clear();
    const QString path = directory.absoluteFilePath(name);
    m_fileStatus->setText("✔ created folder " + path);
    const QModelIndex created = m_fileModel->index(path);
    if (created.isValid()) m_files->setCurrentIndex(created);
}

void OperationsPanel::showFileMenu(const QPoint& pos) {
    const QModelIndex index = m_files->indexAt(pos);
    if (index.isValid()) m_files->setCurrentIndex(index);
    else m_files->clearSelection();
    QMenu menu(this);
    menu.setStyleSheet("QMenu { background:#040a18; color:#c9f7ff; border:1px solid rgba(0,240,255,150); }"
                       "QMenu::item:selected { background: rgba(0,240,255,80); }");
    if (index.isValid()) {
        menu.addAction("Open / Edit", this, &OperationsPanel::openPath);
        menu.addAction("Rename", this, &OperationsPanel::renameSelected);
        menu.addAction("Delete", this, &OperationsPanel::deleteSelected);
        menu.addSeparator();
    }
    menu.addAction("New file here", this, [this] { m_newName->setFocus(); m_fileStatus->setText("type a name, pick a template, press Enter"); });
    menu.addAction("New folder here", this, &OperationsPanel::createFolder);
    menu.addAction("Refresh", this, [this] { setDirectory(m_currentDir); });
    menu.exec(m_files->viewport()->mapToGlobal(pos));
}

void OperationsPanel::renameSelected() {
    const QModelIndex index = m_files->currentIndex();
    if (!index.isValid()) { m_fileStatus->setText("select something to rename"); return; }
    m_files->edit(index.siblingAtColumn(0));  // inline rename in the tree
}

void OperationsPanel::deleteSelected() {
    const QModelIndex index = m_files->currentIndex();
    if (!index.isValid()) { m_fileStatus->setText("select something to delete"); return; }
    const QFileInfo info = m_fileModel->fileInfo(index);
    const auto answer = QMessageBox::question(this, "Delete",
        QString("Delete %1 \"%2\"?%3").arg(info.isDir() ? "folder" : "file", info.fileName(),
                                           info.isDir() ? "\nEverything inside it will be deleted." : ""));
    if (answer != QMessageBox::Yes) return;
    const bool ok = info.isDir() ? QDir(info.absoluteFilePath()).removeRecursively() : QFile::remove(info.absoluteFilePath());
    m_fileStatus->setText(ok ? "✔ deleted " + info.fileName() : "✖ could not delete " + info.fileName());
}

void OperationsPanel::loadApplications() {
#ifdef Q_OS_WIN
    m_apps->clear();
    QProcess query;
    query.start("powershell.exe", {"-NoProfile", "-Command", "Get-StartApps | ForEach-Object { $_.Name + '|' + $_.AppID }"});
    if (query.waitForFinished(5000) && query.exitCode() == 0) {
        for (const QString& line : QString::fromUtf8(query.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts)) {
            const int split = line.indexOf('|');
            if (split > 0) m_apps->addItem(line.left(split).trimmed(), line.mid(split + 1).trimmed());
        }
    }
    return;
#else
    QStringList dirs{QDir::homePath() + "/.local/share/applications", "/usr/share/applications"};
    for (const QString& dir : dirs) for (const QFileInfo& file : QDir(dir).entryInfoList({"*.desktop"}, QDir::Files)) {
        QSettings desktop(file.absoluteFilePath(), QSettings::IniFormat);
        desktop.beginGroup("Desktop Entry");
        const QString name = desktop.value("Name").toString();
        const QString exec = cleanExec(desktop.value("Exec").toString());
        const bool hidden = desktop.value("NoDisplay").toBool() || desktop.value("Hidden").toBool();
        desktop.endGroup();
        if (!name.isEmpty() && !exec.isEmpty() && !hidden) m_apps->addItem(name, exec);
    }
    m_apps->model()->sort(0);
#endif
}

void OperationsPanel::launchApplication() {
#ifdef Q_OS_WIN
    const QString appId = m_apps->currentData().toString();
    if (!appId.isEmpty()) QProcess::startDetached("explorer.exe", {"shell:AppsFolder\\" + appId});
#else
    const QStringList command = QProcess::splitCommand(m_apps->currentData().toString());
    if (!command.isEmpty()) QProcess::startDetached(command.first(), command.mid(1));
#endif
}
