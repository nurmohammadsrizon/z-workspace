#include "WorkspaceEditor.h"

#include "CodeEditor.h"
#include "Theme.h"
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
    m_focusButton = new NeonButton("MAXIMIZE EDITOR", this);
    m_focusButton->setToolTip("Expand the editor and hide project navigation");
    m_workspaceLabel = new QLabel("NO WORKSPACE OPEN", this);
    m_workspaceLabel->setStyleSheet("color:#78eaff; letter-spacing:1px;");
    newFile->setToolTip("Focus the new file name field below (Ctrl+N)");
    header->addWidget(openFolder);
    header->addWidget(newFile);
    header->addWidget(m_workspaceLabel, 1);
    header->addWidget(save);
    header->addWidget(saveAllButton);
    header->addWidget(m_focusButton);
    layout->addLayout(header);

    auto* createRow = new QHBoxLayout;
    m_newFileName = new QLineEdit(this);
    m_newFileName->setPlaceholderText("New file in selected folder (for example main.cpp or app.py)");
    m_newFileName->setClearButtonEnabled(true);
    m_newFileName->setStyleSheet("QLineEdit { background:#050b18; color:#d8fbff; border:1px solid rgba(0,240,255,130); padding:7px 9px; }"
                                 "QLineEdit:focus { border:1px solid #00f0ff; }");
    auto* createFileButton = new NeonButton("CREATE FILE", this);
    m_fileStatus = new QLabel("New files go in the selected folder, or the open workspace root.", this);
    m_fileStatus->setStyleSheet("color:#9defff;");
    createRow->addWidget(m_newFileName, 2);
    createRow->addWidget(createFileButton);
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
    auto* definitionHint = new QLabel("F12 DEFINITION   •   F2 RENAME   •   ALT+SHIFT+F FORMAT   •   CTRL+SPACE SUGGEST   •   CTRL+F FIND   •   CTRL+G GO TO LINE", this);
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

void WorkspaceEditor::createFile() {
    const QString name = m_newFileName->text().trimmed();
    if (name.isEmpty()) {
        m_fileStatus->setText("Enter a file name first.");
        m_newFileName->setFocus();
        return;
    }
    if (QFileInfo(name).fileName() != name || name == "." || name == ".." || QDir::isAbsolutePath(name)) {
        m_fileStatus->setText("Enter a file name only, without a folder path.");
        m_newFileName->setFocus();
        return;
    }

    QString directory = m_workspace;
    const QModelIndex selected = m_tree->currentIndex();
    if (selected.isValid()) {
        const QFileInfo selectedInfo = m_model->fileInfo(selected);
        directory = selectedInfo.isDir() ? selectedInfo.absoluteFilePath() : selectedInfo.absolutePath();
    }
    const QString path = QDir(directory).absoluteFilePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        if (file.exists()) m_fileStatus->setText("That file already exists.");
        else m_fileStatus->setText(QString("Could not create file: ") + file.errorString());
        m_newFileName->setFocus();
        return;
    }
    if (!file.flush()) {
        const QString error = file.errorString();
        file.close();
        QFile::remove(path);
        m_fileStatus->setText("Could not finish creating file: " + error);
        return;
    }
    file.close();

    m_newFileName->clear();
    m_fileStatus->setText("Created " + path);
    const QModelIndex created = m_model->index(path);
    if (created.isValid()) {
        m_tree->expand(created.parent());
        m_tree->setCurrentIndex(created);
        m_tree->scrollTo(created);
    }
    openFile(path);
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
        m_findInput->setStyleSheet("QLineEdit { background:#050b18; color:#ff8fb0; border:1px solid #ff2a6d; padding:7px 9px; }");
        return;
    }
    m_findInput->setStyleSheet("QLineEdit { background:#050b18; color:#d8fbff; border:1px solid rgba(0,240,255,130); padding:7px 9px; }"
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
