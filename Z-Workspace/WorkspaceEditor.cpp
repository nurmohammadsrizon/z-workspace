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
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTabWidget>
#include <QTextDocument>
#include <QTreeView>
#include <QVBoxLayout>

namespace {
enum { PathRole = Qt::UserRole + 30 };

class WorkspaceHighlighter final : public QSyntaxHighlighter {
public:
    explicit WorkspaceHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) {
        const QVector<QPair<QString, QColor>> rules{
            {"\\b(class|struct|enum|public|private|protected|return|if|else|for|while|new|delete|const|static|void|int|float|double|bool|auto|using|namespace|import|from|def|function|let|var|async|await|true|false|null|None)\\b", QColor("#61dafb")},
            {"\\b[0-9]+(?:\\.[0-9]+)?\\b", QColor("#f9f871")},
            {"\"(?:\\\\.|[^\"])*\"|'(?:\\\\.|[^'])*'", QColor("#a8ff60")},
            {"\\b[A-Za-z_][A-Za-z0-9_]*(?=\\s*\\()", QColor("#ffb86b")},
            {"//[^\\n]*|#[^\\n]*", QColor("#6b8797")}
        };
        for (const auto& rule : rules) {
            QTextCharFormat format;
            format.setForeground(rule.second);
            m_rules.push_back({QRegularExpression(rule.first), format});
        }
    }
protected:
    void highlightBlock(const QString& text) override {
        for (const auto& rule : m_rules) {
            auto it = rule.first.globalMatch(text);
            while (it.hasNext()) { const auto m = it.next(); setFormat(m.capturedStart(), m.capturedLength(), rule.second); }
        }
    }
private:
    QVector<QPair<QRegularExpression, QTextCharFormat>> m_rules;
};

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
    auto* openShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")), this);
    connect(openShortcut, &QShortcut::activated, this, &WorkspaceEditor::chooseFolder);
    auto* definitionHint = new QLabel("F12 DEFINITION   •   F2 RENAME   •   ALT+SHIFT+F FORMAT   •   CTRL+SPACE SUGGEST", this);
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
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) return;
    const QByteArray bytes = file.readAll();
    if (bytes.contains('\0')) return;

    auto* editor = new CodeEditor(this);
    QFont mono("Cascadia Code"); mono.setStyleHint(QFont::Monospace, QFont::PreferAntialias); mono.setPointSize(10);
    editor->setFont(mono);
    editor->setStyleSheet("QPlainTextEdit { background:#020714; color:#d8fbff; border:0; selection-background-color:rgba(255,42,109,150); }");
    editor->configureForSuffix(QFileInfo(path).suffix());
    editor->setPlainText(QString::fromUtf8(bytes));
    editor->setFilePath(path);
    editor->document()->setModified(false);
    new WorkspaceHighlighter(editor->document());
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

void WorkspaceEditor::saveCurrent() {
    QWidget* page = m_tabs->currentWidget();
    auto* editor = editorFor(page);
    if (!editor) return;
    const QString path = editor->property("filePath").toString();
    if (path.isEmpty()) {
        QMessageBox::warning(this, "Save failed", "This editor tab has no file path. Use NEW FILE to create a file first.");
        return;
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(true);
    if (!file.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, "Save failed", "Could not open:\n" + path + "\n\n" + file.errorString());
        return;
    }
    const QByteArray contents = editor->toPlainText().toUtf8();
    if (file.write(contents) != contents.size()) {
        const QString error = file.errorString();
        file.cancelWriting();
        QMessageBox::warning(this, "Save failed", "Could not write:\n" + path + "\n\n" + error);
        return;
    }
    if (!file.commit()) {
        QMessageBox::warning(this, "Save failed", "Could not finish saving:\n" + path + "\n\n" + file.errorString());
        return;
    }
    editor->document()->setModified(false);
    m_fileStatus->setText("Saved " + QFileInfo(path).fileName() + " in " + QFileInfo(path).absolutePath());
}

void WorkspaceEditor::saveAll() {
    const int current = m_tabs->currentIndex();
    for (int i = 0; i < m_tabs->count(); ++i) { m_tabs->setCurrentIndex(i); saveCurrent(); }
    m_tabs->setCurrentIndex(current);
}
