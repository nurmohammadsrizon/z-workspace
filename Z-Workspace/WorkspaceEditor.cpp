#include "WorkspaceEditor.h"

#include "CodeEditor.h"
#include "Theme.h"
#include "RunSupport.h"
#include "Widgets.h"

#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QDir>
#include <QFont>
#include <QIcon>
#include <QInputDialog>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMenu>
#include <QMimeData>
#include <QTabBar>
#include <QCheckBox>
#include <QTextCursor>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QShortcut>
#include <QSplitter>
#include <QStandardItemModel>
#include <QSettings>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextDocument>
#include <QTreeView>
#include <QVBoxLayout>

namespace {
enum { PathRole = Qt::UserRole + 30 };
constexpr qint64 kMaxOpenBytes = 4 * 1024 * 1024;       // refuse to load anything larger
constexpr qint64 kLargeFileBytes = 1536 * 1024;         // above this, highlighting is skipped
constexpr int kMaxFindCount = 9999;

CodeEditor* editorFor(QWidget* tab) { return tab ? tab->findChild<CodeEditor*>() : nullptr; }

#ifdef Q_OS_WIN
const QString kInvalidNameChars = QStringLiteral("\\/:*?\"<>|");
#else
const QString kInvalidNameChars = QStringLiteral("/");
#endif

// Returns an empty string when the name is fine, otherwise the reason it is not.
QString nameProblem(const QString& name) {
    if (name.isEmpty()) return "Enter a name first.";
    if (name == "." || name == ".." || QDir::isAbsolutePath(name)) return "Enter a name only, without a folder path.";
    for (const QChar c : name)
        if (kInvalidNameChars.contains(c) || c.unicode() < 32) return QString("The name cannot contain the character %1").arg(c.unicode() < 32 ? QString("(control)") : QString(c));
#ifdef Q_OS_WIN
    if (name.endsWith('.') || name.endsWith(' ')) return "Names cannot end with a dot or a space.";
#endif
    return {};
}

QString menuStyle() {
    return "QMenu { background:#071221; color:#d8fbff; border:1px solid #00f0ff; padding:4px; }"
           "QMenu::item { padding:6px 26px 6px 14px; }"
           "QMenu::item:selected { background:rgba(0,240,255,70); }"
           "QMenu::item:disabled { color:#4b6b78; }"
           "QMenu::separator { height:1px; background:#14405a; margin:4px 8px; }";
}
}

WorkspaceEditor::WorkspaceEditor(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 10, 12, 12);
    layout->setSpacing(10);

    auto* header = new QHBoxLayout;
    auto* openFolder = new NeonButton("OPEN FOLDER", this);
    auto* newFile = new NeonButton("NEW FILE", this);
    auto* save = new NeonButton("SAVE  CTRL+S", this);
    auto* saveAllButton = new NeonButton("SAVE ALL", this);
    auto* newFolder = new NeonButton("NEW FOLDER", this);
    newFolder->setToolTip("Focus the name field below to create a folder (Ctrl+Shift+N)");
    auto* runButton = new NeonButton("RUN  F5", this);
    runButton->setIcon(QIcon(QStringLiteral(":/ui/icon-run.png")));
    runButton->setToolTip("Save and run the current file: programs open in a new terminal, HTML opens in Web Link (F5)");
    m_focusButton = new NeonButton("MAXIMIZE EDITOR", this);
    m_focusButton->setToolTip("Expand the editor and hide project navigation");
    m_workspaceLabel = new QLabel("NO WORKSPACE OPEN", this);
    m_workspaceLabel->setStyleSheet("color:#78eaff; letter-spacing:1px;");
    newFile->setToolTip("Focus the new file name field below (Ctrl+N)");
    header->addWidget(openFolder);
    header->addWidget(newFile);
    header->addWidget(newFolder);
    header->addWidget(m_workspaceLabel, 1);
    header->addWidget(save);
    header->addWidget(saveAllButton);
    header->addWidget(runButton);
    header->addWidget(m_focusButton);
    layout->addLayout(header);

    auto* createRow = new QHBoxLayout;
    m_newFileName = new QLineEdit(this);
    m_newFileName->setPlaceholderText("New file or folder name, created in the selected folder (for example main.cpp or src)");
    m_newFileName->setClearButtonEnabled(true);
    m_newFileName->setStyleSheet("QLineEdit { background:#050b18; color:#d8fbff; border:1px solid rgba(0,240,255,130); padding:7px 9px; border-radius:6px; }"
                                 "QLineEdit:focus { border:1px solid #00f0ff; }");
    auto* createFileButton = new NeonButton("CREATE FILE", this);
    auto* createFolderButton = new NeonButton("CREATE FOLDER", this);
    m_fileStatus = new QLabel("New items go in the selected folder, or the workspace root. Right-click the tree for more, or drop a folder here.", this);
    m_fileStatus->setStyleSheet("color:#9defff;");
    createRow->addWidget(m_newFileName, 2);
    createRow->addWidget(createFileButton);
    createRow->addWidget(createFolderButton);
    createRow->addWidget(m_fileStatus, 3);
    layout->addLayout(createRow);

    // Find bar (Ctrl+F). Hidden until requested.
    m_findBar = new QWidget(this);
    auto* findRow = new QHBoxLayout(m_findBar);
    findRow->setContentsMargins(0, 0, 0, 0);
    findRow->setSpacing(8);
    m_findInput = new QLineEdit(m_findBar);
    m_findInput->setPlaceholderText("Find in this file  (Enter: next   Shift+Enter: previous   Esc: close)");
    m_findInput->setClearButtonEnabled(true);
    m_findInput->setStyleSheet(m_newFileName->styleSheet());
    auto* findPrev = new NeonButton("PREVIOUS", m_findBar);
    findPrev->setIcon(QIcon(QStringLiteral(":/ui/arrow-up.png")));
    findPrev->setToolTip("Previous match (Shift+F3)");
    auto* findNext = new NeonButton("NEXT", m_findBar);
    findNext->setIcon(QIcon(QStringLiteral(":/ui/arrow-down.png")));
    findNext->setToolTip("Next match (F3)");
    auto* findCase = new NeonButton("MATCH CASE", m_findBar);
    findCase->setCheckable(true);
    findCase->setToolTip("Match upper and lower case exactly");
    m_findCase = findCase;
    m_findStatus = new QLabel(m_findBar);
    m_findStatus->setStyleSheet("color:#9defff;");
    auto* findClose = new NeonButton("CLOSE", m_findBar);
    findClose->setToolTip("Close find (Esc)");
    findRow->addWidget(m_findInput, 3);
    findRow->addWidget(findPrev);
    findRow->addWidget(findNext);
    findRow->addWidget(findCase);
    findRow->addWidget(m_findStatus, 1);
    findRow->addWidget(findClose);
    m_findBar->hide();
    layout->addWidget(m_findBar);

    auto* split = new QSplitter(Qt::Horizontal, this);
    m_model = new QFileSystemModel(this);
    m_model->setRootPath(QDir::rootPath());
    m_model->setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden);
    m_tree = new QTreeView(split);
    m_tree->setModel(m_model);
    m_tree->setHeaderHidden(true);
    for (int c = 1; c < 4; ++c) m_tree->hideColumn(c);
    m_tree->setMinimumWidth(190);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    setAcceptDrops(true);
    m_tabs = new QTabWidget(split);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    split->addWidget(m_tree);
    split->addWidget(m_tabs);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({245, 900});
    layout->addWidget(split, 1);

    connect(openFolder, &QPushButton::clicked, this, &WorkspaceEditor::chooseFolder);
    connect(newFile, &QPushButton::clicked, this, [this] {
        m_newFileName->setFocus();
        m_newFileName->selectAll();
    });
    connect(findNext, &QPushButton::clicked, this, [this] { findText(true); });
    connect(findPrev, &QPushButton::clicked, this, [this] { findText(false); });
    connect(findClose, &QPushButton::clicked, this, &WorkspaceEditor::hideFindBar);
    connect(findCase, &QPushButton::toggled, this, [this] { findText(true, true); });
    connect(m_findInput, &QLineEdit::textChanged, this, [this] { findText(true, true); });
    connect(m_findInput, &QLineEdit::returnPressed, this, [this] {
        findText(!(QApplication::keyboardModifiers() & Qt::ShiftModifier));
    });
    connect(createFolderButton, &QPushButton::clicked, this, &WorkspaceEditor::createFolder);
    connect(newFolder, &QPushButton::clicked, this, [this] {
        m_newFileName->setFocus();
        m_newFileName->selectAll();
        m_fileStatus->setText("Type a folder name, then press CREATE FOLDER.");
    });
    connect(runButton, &QPushButton::clicked, this, &WorkspaceEditor::runCurrentFile);
    connect(m_tree, &QWidget::customContextMenuRequested, this, &WorkspaceEditor::showTreeMenu);
    connect(createFileButton, &QPushButton::clicked, this, &WorkspaceEditor::createFile);
    connect(m_newFileName, &QLineEdit::returnPressed, this, &WorkspaceEditor::createFile);
    connect(save, &QPushButton::clicked, this, &WorkspaceEditor::saveCurrent);
    connect(saveAllButton, &QPushButton::clicked, this, &WorkspaceEditor::saveAll);
    connect(m_focusButton, &QPushButton::clicked, this, &WorkspaceEditor::toggleFocusMode);
    connect(m_tree, &QTreeView::doubleClicked, this, [this](const QModelIndex& index) {
        const QFileInfo info = m_model->fileInfo(index);
        if (info.isDir()) m_tree->setExpanded(index, !m_tree->isExpanded(index));
        else openFile(info.absoluteFilePath());
    });
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, [this](int index) {
        QWidget* tab = m_tabs->widget(index);
        if (auto* editor = editorFor(tab); editor && editor->document()->isModified()) {
            m_tabs->setCurrentIndex(index);
            saveCurrent();
            if (editor->document()->isModified()) return;
        }
        m_tabs->removeTab(index);
        tab->deleteLater();
    });
    auto* runShortcut = new QShortcut(QKeySequence(Qt::Key_F5), this);
    connect(runShortcut, &QShortcut::activated, this, &WorkspaceEditor::runCurrentFile);
    auto* deleteShortcut = new QShortcut(QKeySequence(Qt::Key_Delete), m_tree);
    deleteShortcut->setContext(Qt::WidgetShortcut);
    connect(deleteShortcut, &QShortcut::activated, this, [this] {
        const QModelIndex index = m_tree->currentIndex();
        if (index.isValid()) deletePath(m_model->fileInfo(index).absoluteFilePath());
    });
    auto* copyPathShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+C")), m_tree);
    copyPathShortcut->setContext(Qt::WidgetShortcut);
    connect(copyPathShortcut, &QShortcut::activated, this, [this] {
        const QModelIndex index = m_tree->currentIndex();
        if (index.isValid()) copyPath(m_model->fileInfo(index).absoluteFilePath(), false);
    });
    auto* newFolderShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+N")), this);
    connect(newFolderShortcut, &QShortcut::activated, this, [this] {
        m_newFileName->setFocus();
        m_newFileName->selectAll();
    });
    // Tab bar menu: copy the path of an open file or run it.
    m_tabs->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tabs->tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
        const int index = m_tabs->tabBar()->tabAt(position);
        if (index < 0) return;
        const QString path = m_tabs->widget(index)->property("filePath").toString();
        QMenu menu(this);
        menu.setStyleSheet(menuStyle());
        QAction* run = menu.addAction("Run");
        menu.addSeparator();
        QAction* copy = menu.addAction("Copy Path");
        QAction* copyRelative = menu.addAction("Copy Relative Path");
        QAction* reveal = menu.addAction("Show in File Manager");
        menu.addSeparator();
        QAction* close = menu.addAction("Close Tab");
        QAction* chosen = menu.exec(m_tabs->tabBar()->mapToGlobal(position));
        if (!chosen) return;
        if (chosen == run) { m_tabs->setCurrentIndex(index); runCurrentFile(); }
        else if (chosen == copy) copyPath(path, false);
        else if (chosen == copyRelative) copyPath(path, true);
        else if (chosen == reveal) revealPath(path);
        else if (chosen == close) emit m_tabs->tabCloseRequested(index);
    });
    auto* saveShortcut = new QShortcut(QKeySequence::Save, this);
    connect(saveShortcut, &QShortcut::activated, this, &WorkspaceEditor::saveCurrent);
    auto* findShortcut = new QShortcut(QKeySequence::Find, this);
    connect(findShortcut, &QShortcut::activated, this, &WorkspaceEditor::showFindBar);
    auto* findNextShortcut = new QShortcut(QKeySequence(Qt::Key_F3), this);
    connect(findNextShortcut, &QShortcut::activated, this, [this] { findText(true); });
    auto* findPrevShortcut = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3), this);
    connect(findPrevShortcut, &QShortcut::activated, this, [this] { findText(false); });
    auto* findEscape = new QShortcut(QKeySequence(Qt::Key_Escape), m_findBar);
    findEscape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(findEscape, &QShortcut::activated, this, &WorkspaceEditor::hideFindBar);
    auto* gotoShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+G")), this);
    connect(gotoShortcut, &QShortcut::activated, this, &WorkspaceEditor::goToLine);
    auto* openShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")), this);
    connect(openShortcut, &QShortcut::activated, this, &WorkspaceEditor::chooseFolder);
    auto* definitionHint = new QLabel("F12 DEFINITION   •   F2 RENAME   •   ALT+SHIFT+F FORMAT   •   CTRL+SPACE SUGGEST   •   CTRL+F FIND   •   CTRL+G GO TO LINE   •   F5 RUN   •   DEL DELETE (TREE)", this);
    definitionHint->setStyleSheet("color:rgba(0,240,255,125); font-size:8pt;");
    layout->addWidget(definitionHint);
    auto* newShortcut = new QShortcut(QKeySequence::New, this);
    connect(newShortcut, &QShortcut::activated, this, [this] {
        m_newFileName->setFocus();
        m_newFileName->selectAll();
    });

    setStyleSheet("QTreeView,QTabWidget::pane { background:#050b18; color:#d8fbff; border:1px solid rgba(0,240,255,100); }"
                  "QTreeView::item:selected { background:rgba(0,240,255,65); }"
                  "QTabBar::tab { background:#091426; color:#7aa9bc; padding:8px 14px; border:1px solid #112a3e; }"
                  "QTabBar::tab:selected { background:#102237; color:#61dafb; border-bottom:2px solid #00f0ff; }");
    QSettings settings;
    const QString lastWorkspace = settings.value("WorkspaceEditor/workspace").toString();
    setWorkspace(!lastWorkspace.isEmpty() && QFileInfo(lastWorkspace).isDir() ? lastWorkspace : QDir::homePath());
}

void WorkspaceEditor::toggleFocusMode() {
    m_focusMode = !m_focusMode;
    m_tree->setVisible(!m_focusMode);
    m_focusButton->setText(m_focusMode ? "EXIT MAXIMIZED" : "MAXIMIZE EDITOR");
    emit focusModeChanged(m_focusMode);
    if (m_tabs->currentWidget()) m_tabs->currentWidget()->setFocus();
}

void WorkspaceEditor::chooseFolder() {
    const QString path = QFileDialog::getExistingDirectory(this, "Open project folder", m_workspace);
    if (!path.isEmpty()) setWorkspace(path);
}

QString WorkspaceEditor::targetDirectory() const {
    const QModelIndex selected = m_tree->currentIndex();
    if (selected.isValid()) {
        const QFileInfo info = m_model->fileInfo(selected);
        return info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    }
    return m_workspace;
}

void WorkspaceEditor::createFile() { createEntry(false, m_newFileName->text().trimmed(), targetDirectory()); }

void WorkspaceEditor::createFolder() { createEntry(true, m_newFileName->text().trimmed(), targetDirectory()); }

bool WorkspaceEditor::createEntry(bool folder, const QString& name, const QString& directory) {
    const QString problem = nameProblem(name);
    if (!problem.isEmpty()) {
        m_fileStatus->setText(problem);
        m_newFileName->setFocus();
        return false;
    }
    if (directory.isEmpty() || !QFileInfo(directory).isDir()) {
        m_fileStatus->setText("Open a folder first (OPEN FOLDER, or drop one onto the editor).");
        return false;
    }

    const QString path = QDir(directory).absoluteFilePath(name);
    if (QFileInfo::exists(path)) {
        m_fileStatus->setText(QString("A %1 named %2 already exists here.").arg(folder ? "folder" : "file", name));
        m_newFileName->setFocus();
        return false;
    }
    if (folder) {
        if (!QDir(directory).mkdir(name)) {
            m_fileStatus->setText("Could not create the folder. Check that you have permission to write in " + directory);
            return false;
        }
    } else {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            m_fileStatus->setText(QString("Could not create file: ") + file.errorString());
            m_newFileName->setFocus();
            return false;
        }
        if (!file.flush()) {
            const QString error = file.errorString();
            file.close();
            QFile::remove(path);
            m_fileStatus->setText("Could not finish creating file: " + error);
            return false;
        }
        file.close();
    }

    if (m_newFileName->text().trimmed() == name) m_newFileName->clear();
    m_fileStatus->setText(QString("Created %1 %2").arg(folder ? "folder" : "file", path));
    const QModelIndex created = m_model->index(path);
    if (created.isValid()) {
        m_tree->expand(created.parent());
        m_tree->scrollTo(created);
        // A new file is selected; a new folder is not, so the next item is not created inside it by surprise.
        if (!folder) m_tree->setCurrentIndex(created);
    } else {
        m_tree->expand(m_model->index(directory));
    }
    if (!folder) openFile(path);
    return true;
}

void WorkspaceEditor::showTreeMenu(const QPoint& position) {
    const QModelIndex index = m_tree->indexAt(position);
    if (index.isValid()) m_tree->setCurrentIndex(index);
    else m_tree->setCurrentIndex(QModelIndex());
    const QFileInfo info = index.isValid() ? m_model->fileInfo(index) : QFileInfo(m_workspace);
    const QString path = info.absoluteFilePath();
    const QString directory = index.isValid() ? (info.isDir() ? path : info.absolutePath()) : m_workspace;

    QMenu menu(this);
    menu.setStyleSheet(menuStyle());
    QAction *open = nullptr, *run = nullptr, *toggle = nullptr;
    if (index.isValid() && info.isFile()) {
        open = menu.addAction("Open");
        run = menu.addAction("Run  (F5)");
        menu.addSeparator();
    } else if (index.isValid() && info.isDir()) {
        toggle = menu.addAction(m_tree->isExpanded(index) ? "Collapse" : "Expand");
        menu.addSeparator();
    }
    QAction* newFile = menu.addAction("New File...");
    QAction* newFolder = menu.addAction("New Folder...");
    menu.addSeparator();
    QAction* copy = menu.addAction("Copy Path");
    QAction* copyRelative = menu.addAction("Copy Relative Path");
    QAction* reveal = menu.addAction("Show in File Manager");
    QAction* remove = nullptr;
    if (index.isValid()) {
        menu.addSeparator();
        remove = menu.addAction(info.isDir() ? "Delete Folder...  (Del)" : "Delete File...  (Del)");
    }
    QAction* chosen = menu.exec(m_tree->viewport()->mapToGlobal(position));
    if (!chosen) return;

    if (chosen == open) openFile(path);
    else if (chosen == run) runPath(path);
    else if (chosen == toggle) m_tree->setExpanded(index, !m_tree->isExpanded(index));
    else if (chosen == newFile || chosen == newFolder) {
        const bool folder = chosen == newFolder;
        bool ok = false;
        const QString name = QInputDialog::getText(this, folder ? "New folder" : "New file",
                                                   QString("%1 name (created in %2):").arg(folder ? "Folder" : "File", QDir::toNativeSeparators(directory)),
                                                   QLineEdit::Normal, QString(), &ok).trimmed();
        if (ok) createEntry(folder, name, directory);
    }
    else if (chosen == copy) copyPath(path, false);
    else if (chosen == copyRelative) copyPath(path, true);
    else if (chosen == reveal) revealPath(index.isValid() && info.isFile() ? info.absolutePath() : path);
    else if (chosen == remove) deletePath(path);
}

void WorkspaceEditor::copyPath(const QString& path, bool relative) {
    if (path.isEmpty()) return;
    QString text = path;
    if (relative) text = QDir(m_workspace).relativeFilePath(path);
    text = QDir::toNativeSeparators(text);
    QApplication::clipboard()->setText(text);
    m_fileStatus->setText((relative ? "Copied relative path: " : "Copied path: ") + text);
}

void WorkspaceEditor::revealPath(const QString& path) {
    if (path.isEmpty()) return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath()));
}

void WorkspaceEditor::closeTabsUnder(const QString& path) {
    const QString root = QDir::cleanPath(QDir::fromNativeSeparators(path));
    for (int i = m_tabs->count() - 1; i >= 0; --i) {
        QWidget* tab = m_tabs->widget(i);
        const QString tabPath = QDir::cleanPath(QDir::fromNativeSeparators(tab->property("filePath").toString()));
        if (tabPath != root && !tabPath.startsWith(root + '/')) continue;
        // The file is gone, so close without saving; saving would recreate it.
        if (auto* editor = editorFor(tab)) editor->document()->setModified(false);
        m_tabs->removeTab(i);
        tab->deleteLater();
    }
}

void WorkspaceEditor::deletePath(const QString& rawPath) {
    const QFileInfo info(rawPath);
    const QString path = info.absoluteFilePath();
    if (!info.exists() && !info.isSymLink()) {
        m_fileStatus->setText("That item no longer exists.");
        return;
    }
    // Guard rails: never offer to delete the workspace itself, a parent of it, or the home / root folder.
    const QString canonical = QDir::cleanPath(info.isSymLink() ? path : info.canonicalFilePath());
    const QString workspace = QDir::cleanPath(QFileInfo(m_workspace).canonicalFilePath());
    const QString home = QDir::cleanPath(QFileInfo(QDir::homePath()).canonicalFilePath());
    const bool protectedPath = canonical == workspace || canonical == home || canonical == QDir::cleanPath(QDir::rootPath()) ||
                               workspace.startsWith(canonical + '/');
    if (protectedPath) {
        QMessageBox::information(this, "Cannot delete", "The open workspace, its parent folders and your home folder are protected. "
                                                        "Open a different folder first if you really want to remove this one.");
        return;
    }

    int unsaved = 0;
    const QString root = QDir::cleanPath(QDir::fromNativeSeparators(path));
    for (int i = 0; i < m_tabs->count(); ++i) {
        const QString tabPath = QDir::cleanPath(QDir::fromNativeSeparators(m_tabs->widget(i)->property("filePath").toString()));
        auto* editor = editorFor(m_tabs->widget(i));
        if ((tabPath == root || tabPath.startsWith(root + '/')) && editor && editor->document()->isModified()) ++unsaved;
    }

    const bool folder = info.isDir() && !info.isSymLink();
    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(folder ? "Delete folder" : "Delete file");
    box.setText(QString("Delete %1 \"%2\"?").arg(folder ? "the folder" : "the file", info.fileName()));
    QString detail = folder ? "The folder and everything inside it will be moved to the Trash (Recycle Bin)."
                            : "The file will be moved to the Trash (Recycle Bin).";
    if (unsaved > 0) detail += QString("\n\n%1 open tab(s) with unsaved changes will be closed without saving.").arg(unsaved);
    box.setInformativeText(detail);
    auto* confirm = box.addButton("Move to Trash", QMessageBox::DestructiveRole);
    auto* cancel = box.addButton("Cancel", QMessageBox::RejectRole);
    box.setDefaultButton(cancel);
    box.setEscapeButton(cancel);
    box.exec();
    if (box.clickedButton() != confirm) return;

    bool removed = QFile::moveToTrash(path);
    if (!removed) {
        // No trash on this system or it is on another drive: only delete for good with a second, explicit confirmation.
        QMessageBox permanent(this);
        permanent.setIcon(QMessageBox::Critical);
        permanent.setWindowTitle("Delete permanently");
        permanent.setText(QString("\"%1\" could not be moved to the Trash.").arg(info.fileName()));
        permanent.setInformativeText("Delete it permanently instead? This cannot be undone.");
        auto* now = permanent.addButton("Delete permanently", QMessageBox::DestructiveRole);
        auto* keep = permanent.addButton("Keep it", QMessageBox::RejectRole);
        permanent.setDefaultButton(keep);
        permanent.setEscapeButton(keep);
        permanent.exec();
        if (permanent.clickedButton() != now) return;
        removed = folder ? QDir(path).removeRecursively() : QFile::remove(path);
    }
    if (!removed) {
        m_fileStatus->setText("Could not delete " + info.fileName() + ". It may be in use or you may lack permission.");
        return;
    }
    closeTabsUnder(path);
    m_tree->setCurrentIndex(QModelIndex());
    m_fileStatus->setText("Deleted " + info.fileName());
}

void WorkspaceEditor::runCurrentFile() {
    auto* editor = editorFor(m_tabs->currentWidget());
    if (!editor) {
        m_fileStatus->setText("Open a file first, then press Run (F5).");
        return;
    }
    // Run exactly what is on screen.
    if (editor->document()->isModified() && !saveCurrent()) return;
    runPath(editor->property("filePath").toString());
}

void WorkspaceEditor::runPath(const QString& path) {
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto* editor = editorFor(m_tabs->widget(i));
        if (editor && m_tabs->widget(i)->property("filePath").toString() == path && editor->document()->isModified()) {
            m_tabs->setCurrentIndex(i);
            if (!saveCurrent()) return;
        }
    }
    const RunPlan plan = makeRunPlan(path);
    switch (plan.kind) {
    case RunPlan::Terminal:
        m_fileStatus->setText("Running " + QFileInfo(path).fileName() + " in a new terminal");
        emit terminalRunRequested(plan.command, plan.title);
        break;
    case RunPlan::Browser:
        m_fileStatus->setText("Opening " + QFileInfo(path).fileName() + " in Web Link");
        emit browserOpenRequested(plan.url);
        break;
    case RunPlan::Unsupported:
        m_fileStatus->setText("Cannot run " + QFileInfo(path).fileName() + ": " + plan.message);
        QMessageBox::information(this, "Cannot run this file", plan.message);
        break;
    }
}

void WorkspaceEditor::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void WorkspaceEditor::dropEvent(QDropEvent* event) {
    if (!event->mimeData()->hasUrls()) return;
    openDroppedUrls(event->mimeData()->urls());
    event->acceptProposedAction();
}

void WorkspaceEditor::openDroppedUrls(const QList<QUrl>& urls) {
    QStringList folders, files;
    for (const QUrl& url : urls) {
        if (!url.isLocalFile()) continue;
        const QFileInfo info(url.toLocalFile());
        if (info.isDir()) folders << info.absoluteFilePath();
        else if (info.isFile()) files << info.absoluteFilePath();
    }
    if (folders.isEmpty() && files.isEmpty()) {
        m_fileStatus->setText("Drop a folder or files from your computer to open them.");
        return;
    }
    if (!folders.isEmpty()) {
        setWorkspace(folders.first());
        m_fileStatus->setText("Opened folder " + folders.first() + (folders.size() > 1 ? "  (only the first folder was opened)" : QString()));
    }
    constexpr int kMaxDroppedFiles = 20;  // a mistaken drop of a huge selection should not flood the tabs
    for (int i = 0; i < files.size() && i < kMaxDroppedFiles; ++i) openFile(files[i]);
    if (files.size() > kMaxDroppedFiles) m_fileStatus->setText(QString("Opened the first %1 of %2 dropped files.").arg(kMaxDroppedFiles).arg(files.size()));
}

void WorkspaceEditor::setWorkspace(const QString& path) {
    const QFileInfo info(path);
    if (!info.exists() || !info.isDir()) return;
    m_workspace = info.absoluteFilePath();
    m_workspaceLabel->setText(m_workspace);
    m_tree->setRootIndex(m_model->index(m_workspace));
    m_tree->clearSelection();
    m_tree->setCurrentIndex(QModelIndex());
    QSettings settings;
    settings.setValue("WorkspaceEditor/workspace", m_workspace);
}

void WorkspaceEditor::openFile(const QString& rawPath) {
    const QString path = QFileInfo(rawPath).absoluteFilePath();
    const QString relativePath = QDir(m_workspace).relativeFilePath(path);
    if (relativePath == ".." || relativePath.startsWith("../") || relativePath.startsWith("..\\") || QDir::isAbsolutePath(relativePath))
        setWorkspace(QFileInfo(path).absolutePath());
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (m_tabs->widget(i)->property("filePath").toString() == path) {
            m_tabs->setCurrentIndex(i);
            return;
        }
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        m_fileStatus->setText("Could not open " + QFileInfo(path).fileName() + ": " + file.errorString());
        return;
    }
    if (file.size() > kMaxOpenBytes) {
        m_fileStatus->setText(QFileInfo(path).fileName() + " is larger than 4 MB and was not opened.");
        return;
    }
    const QByteArray bytes = file.readAll();
    if (bytes.contains('\0')) {
        m_fileStatus->setText(QFileInfo(path).fileName() + " looks like a binary file and was not opened.");
        return;
    }

    auto* editor = new CodeEditor(this);
    if (m_editorFont.family().isEmpty()) { m_editorFont = QFont("Cascadia Code"); m_editorFont.setStyleHint(QFont::Monospace, QFont::PreferAntialias); m_editorFont.setPointSize(10); }
    editor->setFont(m_editorFont);
    editor->setStyleSheet("QPlainTextEdit { background:#020714; color:#d8fbff; border:0; selection-background-color:rgba(255,42,109,150); }");
    editor->configureForSuffix(QFileInfo(path).suffix());
    const bool largeFile = bytes.size() > kLargeFileBytes;
    if (largeFile) {
        editor->setHighlightingEnabled(false);
        m_fileStatus->setText("Large file: syntax highlighting is off to keep " + QFileInfo(path).fileName() + " fast.");
    }
    editor->setPlainText(QString::fromUtf8(bytes));
    editor->setFilePath(path);
    editor->document()->setModified(false);
    editor->setProperty("filePath", path);
    auto* page = new QWidget(this);
    // Tab lookups (already open, delete, run, copy path) read the path from the page itself.
    page->setProperty("filePath", path);
    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->addWidget(editor);
    const int index = m_tabs->addTab(page, QFileInfo(path).fileName());
    m_tabs->setTabToolTip(index, path);
    m_tabs->setCurrentIndex(index);
    connect(editor->document(), &QTextDocument::modificationChanged, this, [this, editor, page, path](bool changed) {
        const int i = m_tabs->indexOf(page);
        if (i >= 0) m_tabs->setTabText(i, QFileInfo(path).fileName() + (changed ? " •" : ""));
        editor->setWindowModified(changed);
    });
    connect(editor, &CodeEditor::urlsDropped, this, &WorkspaceEditor::openDroppedUrls);
    connect(editor, &CodeEditor::openLocationRequested, this, [this](const QString& targetPath, int line, int character) {
        openFile(targetPath);
        for (int i = 0; i < m_tabs->count(); ++i) {
            QWidget* page = m_tabs->widget(i);
            auto* target = editorFor(page);
            if (!target || target->property("filePath").toString() != QFileInfo(targetPath).absoluteFilePath()) continue;
            const QTextBlock block = target->document()->findBlockByNumber(line);
            if (!block.isValid()) break;
            QTextCursor cursor(block);
            cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, qMin(character, block.text().size()));
            target->setTextCursor(cursor);
            target->setFocus();
            m_tabs->setCurrentWidget(page);
            break;
        }
    });
    editor->setFocus();
}

void WorkspaceEditor::setEditorFont(const QFont& font) {
    m_editorFont = font;
    for (auto* editor : findChildren<CodeEditor*>()) editor->setFont(m_editorFont);
}

bool WorkspaceEditor::saveCurrent() {
    QWidget* page = m_tabs->currentWidget();
    auto* editor = editorFor(page);
    if (!editor) return true;
    const QString path = editor->property("filePath").toString();
    if (path.isEmpty()) {
        QMessageBox::warning(this, "Save failed", "This editor tab has no file path. Use NEW FILE to create a file first.");
        return false;
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(true);
    if (!file.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, "Save failed", "Could not open:\n" + path + "\n\n" + file.errorString());
        return false;
    }
    const QByteArray contents = editor->toPlainText().toUtf8();
    if (file.write(contents) != contents.size()) {
        const QString error = file.errorString();
        file.cancelWriting();
        QMessageBox::warning(this, "Save failed", "Could not write:\n" + path + "\n\n" + error);
        return false;
    }
    if (!file.commit()) {
        QMessageBox::warning(this, "Save failed", "Could not finish saving:\n" + path + "\n\n" + file.errorString());
        return false;
    }
    editor->document()->setModified(false);
    m_fileStatus->setText("Saved " + QFileInfo(path).fileName() + " in " + QFileInfo(path).absolutePath());
    return true;
}

void WorkspaceEditor::saveAll() {
    const int current = m_tabs->currentIndex();
    for (int i = 0; i < m_tabs->count(); ++i) { m_tabs->setCurrentIndex(i); saveCurrent(); }
    m_tabs->setCurrentIndex(current);
}

bool WorkspaceEditor::confirmClose() {
    QStringList modified;
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto* editor = editorFor(m_tabs->widget(i));
        if (editor && editor->document()->isModified()) modified << QFileInfo(editor->property("filePath").toString()).fileName();
    }
    if (modified.isEmpty()) return true;

    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle("Unsaved changes");
    box.setText(modified.size() == 1 ? "Save changes to " + modified.first() + " before closing?"
                                     : QString("Save changes to %1 files before closing?").arg(modified.size()));
    box.setInformativeText(modified.size() > 1 ? modified.join("\n") : QString());
    auto* save = box.addButton("Save all and close", QMessageBox::AcceptRole);
    auto* discard = box.addButton("Discard changes", QMessageBox::DestructiveRole);
    auto* cancel = box.addButton("Cancel", QMessageBox::RejectRole);
    box.setDefaultButton(save);
    box.setEscapeButton(cancel);
    box.exec();
    if (box.clickedButton() == discard) return true;
    if (box.clickedButton() != save) return false;

    const int current = m_tabs->currentIndex();
    bool allSaved = true;
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto* editor = editorFor(m_tabs->widget(i));
        if (!editor || !editor->document()->isModified()) continue;
        m_tabs->setCurrentIndex(i);
        if (!saveCurrent()) { allSaved = false; break; }
    }
    if (!allSaved) return false;
    m_tabs->setCurrentIndex(current);
    return true;
}

void WorkspaceEditor::showFindBar() {
    auto* editor = editorFor(m_tabs->currentWidget());
    if (!editor) return;
    const QString selected = editor->textCursor().selectedText();
    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) m_findInput->setText(selected);
    m_findBar->show();
    m_findInput->setFocus();
    m_findInput->selectAll();
}

void WorkspaceEditor::hideFindBar() {
    m_findBar->hide();
    m_findStatus->clear();
    if (auto* editor = editorFor(m_tabs->currentWidget())) editor->setFocus();
}

void WorkspaceEditor::findText(bool forward, bool fromSelectionStart) {
    auto* editor = editorFor(m_tabs->currentWidget());
    const QString needle = m_findInput->text();
    if (!editor || needle.isEmpty()) {
        m_findStatus->clear();
        return;
    }
    QTextDocument::FindFlags flags;
    if (m_findCase->isChecked()) flags |= QTextDocument::FindCaseSensitively;

    // Typing in the box re-searches from the start of the current match so the match
    // under the cursor stays selected while the query grows.
    QTextCursor origin = editor->textCursor();
    QTextCursor from = origin;
    if (fromSelectionStart) from.setPosition(origin.selectionStart());
    QTextDocument* doc = editor->document();
    QTextCursor hit = doc->find(needle, from, forward ? flags : (flags | QTextDocument::FindBackward));
    bool wrapped = false;
    if (hit.isNull()) {
        QTextCursor edge(doc);
        edge.movePosition(forward ? QTextCursor::Start : QTextCursor::End);
        hit = doc->find(needle, edge, forward ? flags : (flags | QTextDocument::FindBackward));
        wrapped = !hit.isNull();
    }
    if (hit.isNull()) {
        m_findStatus->setText("No results");
        m_findInput->setStyleSheet("QLineEdit { background:#050b18; color:#ff8fb0; border:1px solid #ff2a6d; padding:7px 9px; border-radius:6px; }");
        return;
    }
    m_findInput->setStyleSheet("QLineEdit { background:#050b18; color:#d8fbff; border:1px solid rgba(0,240,255,130); padding:7px 9px; border-radius:6px; }"
                               "QLineEdit:focus { border:1px solid #00f0ff; }");
    editor->setTextCursor(hit);
    editor->centerCursor();

    int total = 0;
    int index = 0;
    QTextCursor scan(doc);
    while (total < kMaxFindCount) {
        scan = doc->find(needle, scan, flags);
        if (scan.isNull()) break;
        ++total;
        if (scan.selectionStart() == hit.selectionStart()) index = total;
        if (scan.selectionEnd() == scan.selectionStart()) break;
    }
    QString status = QString("%1 of %2%3").arg(index).arg(total).arg(total >= kMaxFindCount ? "+" : "");
    if (wrapped) status += "  (wrapped)";
    m_findStatus->setText(status);
}

void WorkspaceEditor::goToLine() {
    auto* editor = editorFor(m_tabs->currentWidget());
    if (!editor) return;
    bool ok = false;
    const int maxLine = qMax(1, editor->blockCount());
    const int line = QInputDialog::getInt(this, "Go to line", QString("Line number (1 - %1):").arg(maxLine),
                                          editor->textCursor().blockNumber() + 1, 1, maxLine, 1, &ok);
    if (!ok) return;
    const QTextBlock block = editor->document()->findBlockByNumber(line - 1);
    if (!block.isValid()) return;
    editor->setTextCursor(QTextCursor(block));
    editor->centerCursor();
    editor->setFocus();
}
