#include "FileReaderDialog.h"

#include "Theme.h"
#include "CodeEditor.h"
#include "Widgets.h"

#include <QCloseEvent>
#include <QSaveFile>
#include <QTime>

#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QShortcut>
#include <QTextCharFormat>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace {
class NeonHighlighter final : public QSyntaxHighlighter {
public:
    NeonHighlighter(QTextDocument* document, const QString& suffix) : QSyntaxHighlighter(document) {
        const bool markup = QStringList({"html", "htm", "xml", "json", "css", "md"}).contains(suffix.toLower());
        add("\\b(class|struct|public|private|protected|return|if|else|for|while|switch|case|break|continue|new|delete|const|static|void|int|float|double|bool|auto|using|namespace|import|from|def|lambda|async|await|function|let|var|const|true|false|null|None)\\b", QColor("#00f0ff"), true);
        add("\\b[0-9]+(?:\\.[0-9]+)?\\b", QColor("#f9f871"));
        add("\"(?:\\\\.|[^\"])*\"|'(?:\\\\.|[^'])*'", QColor("#a8ff60"));
        add("\\b[A-Za-z_][A-Za-z0-9_]*(?=\\s*\\()", QColor("#ffb86b"));
        add("^\\s*#\\s*(include|define|ifn?def|endif|pragma|if|else|elif)\\b[^\\n]*", QColor("#ff6bac"));
        m_comment.setForeground(QColor("#6b8797"));
        m_comment.setFontItalic(true);
        m_blockComments = !QStringList({"py", "sh", "bash", "zsh", "yml", "yaml", "toml", "txt"}).contains(suffix.toLower());
        if (markup) {
            add("</?[-a-zA-Z0-9_:.]+", QColor("#ff6bac"), true);
            add("\\b[-a-zA-Z_:][-a-zA-Z0-9_:.]*(?=\\s*=)", QColor("#b388ff"));
        }
        // Comments last so they win over keywords, calls and strings inside them.
        if (m_blockComments) add("//[^\\n]*", QColor("#6b8797"), false, true);
        else add("(^|\\s)#[^\\n]*", QColor("#6b8797"), false, true);
    }

protected:
    void highlightBlock(const QString& text) override {
        for (const Rule& rule : m_rules) {
            auto match = rule.expression.globalMatch(text);
            while (match.hasNext()) {
                const auto found = match.next();
                setFormat(found.capturedStart(), found.capturedLength(), rule.format);
            }
        }
        // Multi-line /* ... */ comments.
        setCurrentBlockState(0);
        if (!m_blockComments) return;
        int start = previousBlockState() == 1 ? 0 : text.indexOf("/*");
        while (start >= 0) {
            const int end = text.indexOf("*/", start + (previousBlockState() == 1 && start == 0 ? 0 : 2));
            int length;
            if (end < 0) { setCurrentBlockState(1); length = text.length() - start; }
            else length = end - start + 2;
            setFormat(start, length, m_comment);
            start = text.indexOf("/*", start + length);
        }
    }

private:
    struct Rule { QRegularExpression expression; QTextCharFormat format; };
    QVector<Rule> m_rules;
    QTextCharFormat m_comment;
    bool m_blockComments = true;
    void add(const QString& pattern, const QColor& color, bool bold = false, bool italic = false) {
        QTextCharFormat format;
        format.setForeground(color);
        format.setFontWeight(bold ? QFont::Bold : QFont::Normal);
        format.setFontItalic(italic);
        m_rules.push_back({QRegularExpression(pattern), format});
    }
};
}

bool FileReaderDialog::canReadAsText(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    if (file.size() > 4 * 1024 * 1024) return false;
    const QByteArray sample = file.read(8192);
    return !sample.contains('\0');
}

FileReaderDialog::FileReaderDialog(const QString& path, QWidget* parent) : QDialog(parent), m_path(path) {
    setWindowTitle("Z Workspace Editor // " + QFileInfo(path).fileName());
    setMinimumSize(720, 500);
    resize(1080, 740);
    setModal(true);
    setStyleSheet("QDialog { background:#040a18; }"
                  "QLabel { color:#c9f7ff; }"
                  "QPushButton { color:#eaffff; background: rgba(0,240,255,45); border:1px solid rgba(0,240,255,150); padding:6px 12px; }"
                  "QPushButton:hover { background: rgba(0,240,255,100); }");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 16);
    layout->setSpacing(8);
    auto* header = new QHBoxLayout;
    m_title = new QLabel(this);
    m_title->setStyleSheet("color:#00f0ff; font-weight:bold; letter-spacing:2px;");
    m_status = new QLabel(this);
    m_status->setStyleSheet("color:#39ff14;");
    auto* saveButton = new NeonButton("SAVE", this);
    auto* saveAsButton = new NeonButton("SAVE AS", this);
    auto* close = new NeonButton("CLOSE", this);
    m_zoom = new QLabel("ZOOM 100%", this);
    m_zoom->setStyleSheet("color: rgba(0,240,255,170);");
    header->addWidget(m_title, 1); header->addWidget(m_zoom); header->addSpacing(12); header->addWidget(m_status); header->addSpacing(10);
    header->addWidget(saveButton); header->addWidget(saveAsButton); header->addWidget(close);
    layout->addLayout(header);

    m_editor = new CodeEditor(this);
    QFont mono("Cascadia Code"); mono.setStyleHint(QFont::Monospace, QFont::PreferAntialias); mono.setPointSize(10);
    m_editor->setFont(mono);
    // Opaque background: the editor never has to repaint the animated window behind it.
    m_editor->setStyleSheet("QPlainTextEdit { background:#020714; color:#d8fbff; border:1px solid rgba(0,240,255,160);"
                            " selection-background-color:rgba(255,42,109,150); }");
    m_editor->configureForSuffix(QFileInfo(path).suffix());
    layout->addWidget(m_editor, 1);

    auto* hint = new QLabel("AUTO-SAVE  //  CTRL+WHEEL zoom  //  CTRL+SPACE suggest  //  TAB indent  //  CTRL+/ comment  //  CTRL+D duplicate  //  ALT+↑↓ move", this);
    hint->setStyleSheet("color: rgba(0,240,255,140); font-size:9pt;");
    layout->addWidget(hint);

    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) m_editor->setPlainText(QString::fromUtf8(file.readAll()));
    m_editor->document()->setModified(false);
    new NeonHighlighter(m_editor->document(), QFileInfo(path).suffix());
    m_editor->setFilePath(path);  // enables class/member suggestions for this file and its includes/imports
    connect(m_editor, &CodeEditor::zoomChanged, this, [this](int percent) {
        m_zoom->setText(QString("ZOOM %1%").arg(percent));
    });
    refreshHeader();
    setStatus("● SAVED", "#39ff14");

    // Auto-save: shortly after typing stops, when the editor loses focus, and on close.
    m_autosave = new QTimer(this);
    m_autosave->setSingleShot(true);
    m_autosave->setInterval(900);
    connect(m_autosave, &QTimer::timeout, this, [this] { autoSave(); });
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_editor->document()->isModified()) return;
        setStatus("● EDITING…", "#f9f871");
        m_autosave->start();
    });
    connect(m_editor, &CodeEditor::focusLost, this, [this] { autoSave(); });

    auto* saveShortcut = new QShortcut(QKeySequence::Save, this);
    connect(saveButton, &QPushButton::clicked, this, [this] { save(); });
    connect(saveAsButton, &QPushButton::clicked, this, [this] { saveAs(); });
    connect(saveShortcut, &QShortcut::activated, this, [this] { save(); });
    connect(close, &QPushButton::clicked, this, [this] { this->close(); });
    m_animation = new QTimer(this);
    connect(m_animation, &QTimer::timeout, this, [this] {
        const int oldY = scanY();
        m_phase = std::fmod(m_phase + 0.012, 1.0);
        // Repaint only the thin scan band and the frame, not the whole dialog.
        update(QRect(0, oldY - 22, width(), 44));
        update(QRect(0, scanY() - 22, width(), 44));
    });
    m_animation->start(50);
    m_editor->setFocus();
}

int FileReaderDialog::scanY() const { return 54 + int(m_phase * qMax(1, height() - 70)); }

void FileReaderDialog::refreshHeader() {
    const QFileInfo info(m_path);
    m_title->setText("CODE EDITOR  //  " + info.fileName().toUpper());
    setWindowTitle("Z Workspace Editor // " + info.fileName());
}

void FileReaderDialog::setStatus(const QString& text, const QString& color) {
    m_status->setText(text);
    m_status->setStyleSheet("color:" + color + "; font-weight:bold;");
}

bool FileReaderDialog::writeFile(bool quiet) {
    QSaveFile file(m_path);
    // Some user-selected volumes do not support atomic replacement. Allow Qt to
    // fall back to writing the destination directly when that is the only option.
    file.setDirectWriteFallback(true);
    if (!file.open(QIODevice::WriteOnly)) {
        setStatus("✖ SAVE FAILED", "#ff2a6d");
        if (!quiet) QMessageBox::warning(this, "Save failed", "Could not open:\n" + m_path + "\n\n" + file.errorString());
        return false;
    }
    const QByteArray contents = m_editor->toPlainText().toUtf8();
    if (file.write(contents) != contents.size()) {
        const QString error = file.errorString();
        file.cancelWriting();
        setStatus("✖ SAVE FAILED", "#ff2a6d");
        if (!quiet) QMessageBox::warning(this, "Save failed", "Could not write:\n" + m_path + "\n\n" + error);
        return false;
    }
    if (!file.commit()) {
        const QString error = file.errorString();
        setStatus("✖ SAVE FAILED", "#ff2a6d");
        if (!quiet) QMessageBox::warning(this, "Save failed", "Could not finish saving:\n" + m_path + "\n\n" + error);
        return false;
    }
    m_editor->document()->setModified(false);
    setStatus("● AUTO-SAVED " + QTime::currentTime().toString("HH:mm:ss"), "#39ff14");
    return true;
}

void FileReaderDialog::autoSave() {
    m_autosave->stop();
    if (m_editor->document()->isModified()) writeFile(true);
}

bool FileReaderDialog::save() {
    m_autosave->stop();
    if (!writeFile(false)) return false;
    setStatus("● SAVED " + QTime::currentTime().toString("HH:mm:ss"), "#39ff14");
    return true;
}

bool FileReaderDialog::saveAs() {
    const QString selected = QFileDialog::getSaveFileName(this, "Save code file as", m_path);
    if (selected.isEmpty()) return false;
    const QString oldPath = m_path;
    m_path = selected;
    refreshHeader();
    m_editor->setFilePath(m_path);
    if (save()) return true;
    m_path = oldPath;
    refreshHeader();
    m_editor->setFilePath(m_path);
    return false;
}

void FileReaderDialog::closeEvent(QCloseEvent* event) {
    m_autosave->stop();
    if (!m_editor->document()->isModified() || writeFile(true)) { event->accept(); return; }
    const auto choice = QMessageBox::warning(this, "Auto-save failed", "The file could not be saved. Close anyway and lose changes?",
                                             QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
    if (choice == QMessageBox::Discard) event->accept();
    else event->ignore();
}

void FileReaderDialog::reject() { close(); }  // Esc goes through closeEvent so it auto-saves too

void FileReaderDialog::paintEvent(QPaintEvent* event) {
    QDialog::paintEvent(event);
    QPainter painter(this);
    const Theme& theme = Theme::I();
    const int y = scanY();
    QLinearGradient glow(0, y - 20, 0, y + 20);
    glow.setColorAt(0, withAlpha(theme.primary, 0));
    glow.setColorAt(0.5, withAlpha(theme.primary, 24));
    glow.setColorAt(1, withAlpha(theme.primary, 0));
    painter.fillRect(0, y - 20, width(), 40, glow);
    painter.setPen(QPen(withAlpha(theme.primary, 180), 1));
    painter.drawRect(rect().adjusted(1, 1, -2, -2));
}
