#include "CodeEditor.h"

#include "Theme.h"

#include <QAbstractItemView>
#include <QCompleter>
#include <QDir>
#include <QFileInfo>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QInputDialog>
#include <QLineEdit>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFutureWatcher>
#include <QMimeData>
#include <QProcess>
#include <QtConcurrent>
#include <QStandardPaths>
#include <QSet>
#include <QSaveFile>
#include <QUrl>
#include <QPainter>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QWheelEvent>
#include <QTextBlock>
#include <QTextCursor>
#include <QRegularExpression>
#include <QSet>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#include <algorithm>

class CodeEditorHighlighter final : public QSyntaxHighlighter {
public:
    explicit CodeEditorHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) { setLanguage(QString()); }

    // Compiles every pattern once per language. Compiling per text block made opening
    // a large file take seconds, so rules are built here and only matched afterwards.
    void setLanguage(const QString& suffix) {
        m_suffix = suffix.toLower();
        m_html = QStringList{"html", "htm", "xhtml", "xml"}.contains(m_suffix);
        m_css = QStringList{"css", "scss", "sass", "less"}.contains(m_suffix);
        m_json = m_suffix == "json";
        m_hashComments = m_suffix == "py" || m_suffix == "pyw" || m_suffix == "pyi";
        m_blockComments = m_css || !QStringList{"py", "pyw", "pyi", "sh", "bash", "zsh", "yml", "yaml", "toml"}.contains(m_suffix);
        buildRules();
        rehighlight();
    }

protected:
    void highlightBlock(const QString& text) override {
        // Minified bundles can have megabyte-long lines; regex passes over them freeze the UI.
        if (text.size() > kMaxHighlightedLine) { setCurrentBlockState(0); return; }
        for (const Rule& rule : m_rules) applyRule(rule, text);

        if (m_json) {
            setCurrentBlockState(0);
            return;
        }
        if (m_html) {
            setCurrentBlockState(0);
            int start = previousBlockState() == 2 ? 0 : text.indexOf("<!--");
            while (start >= 0) {
                const int end = text.indexOf("-->", start + (previousBlockState() == 2 && start == 0 ? 0 : 4));
                const int length = end < 0 ? text.size() - start : end - start + 3;
                setFormat(start, length, m_commentFormat);
                if (end < 0) { setCurrentBlockState(2); break; }
                start = text.indexOf("<!--", start + length);
            }
            return;
        }

        setCurrentBlockState(0);
        if (m_blockComments) {
            const int start = previousBlockState() == 1 ? 0 : text.indexOf("/*");
            if (start >= 0) {
                const int end = text.indexOf("*/", start + (previousBlockState() == 1 ? 0 : 2));
                const int length = end < 0 ? text.size() - start : end - start + 2;
                setFormat(start, length, m_commentFormat);
                if (end < 0) setCurrentBlockState(1);
            }
        }
    }

private:
    struct Rule {
        QRegularExpression expression;
        QTextCharFormat format;
    };
    static constexpr int kMaxHighlightedLine = 3000;

    static QTextCharFormat makeFormat(const QColor& color, bool bold = false, bool italic = false) {
        QTextCharFormat format;
        format.setForeground(color);
        if (bold) format.setFontWeight(QFont::DemiBold);
        if (italic) format.setFontItalic(true);
        return format;
    }

    void add(const QString& pattern, const QColor& color, bool bold = false, bool italic = false) {
        Rule rule{QRegularExpression(pattern), makeFormat(color, bold, italic)};
        rule.expression.optimize();
        m_rules.push_back(rule);
    }

    void applyRule(const Rule& rule, const QString& text) {
        auto it = rule.expression.globalMatch(text);
        while (it.hasNext()) {
            const auto match = it.next();
            setFormat(match.capturedStart(), match.capturedLength(), rule.format);
        }
    }

public:
    void refreshTheme() {
        buildRules();
        rehighlight();
    }

private:
    void buildRules() {
        m_rules.clear();
        // Syntax colours are derived from the theme so the editor changes with the application.
        const Theme& th = Theme::I();
        auto soft = [](const QColor& c) { return QColor::fromHsv(qMax(0, c.hsvHue()), qMin(c.hsvSaturation(), 165), 255); };
        const QColor pink = soft(th.secondary), cyan = soft(th.primary), yellow = soft(th.accent);
        const QColor purple = QColor::fromHsv((qMax(0, th.primary.hsvHue()) + 80) % 360, 125, 255);
        const QColor mint = QColor::fromHsv((qMax(0, th.accent.hsvHue()) + 45) % 360, 145, 245);
        const QColor orange("#ffb86b");
        const QColor muted = tint(QColor("#6b8797"));
        m_commentFormat = makeFormat(muted, false, true);

        if (m_json) {
            add("\\b[0-9]+(?:\\.[0-9]+)?(?:[eE][+-]?[0-9]+)?\\b", yellow);
            add("\\b(?:true|false|null)\\b", pink, true);
            add("[{}\\[\\],:]", muted);
        } else if (m_html) {
            add("<\\/?[A-Za-z][\\w:.-]*", pink, true);
            add("\\b[A-Za-z_:][-A-Za-z0-9_:.]*(?=\\s*=)", purple);
            add("&(?:[A-Za-z][A-Za-z0-9]+|#[0-9]+|#x[0-9A-Fa-f]+);", yellow);
            add("\\b(?:doctype|DOCTYPE)\\b", cyan, true);
        } else if (m_css) {
            add("@[A-Za-z-]+", pink, true);
            add("[.#][A-Za-z_][\\w-]*", cyan);
            add("(?<![-\\w])[-A-Za-z_][\\w-]*(?=\\s*:)", purple, true);
            add("#[0-9A-Fa-f]{3,8}\\b|\\b(?:rgb|rgba|hsl|hsla)\\b", yellow);
            add("!important\\b", pink, true);
            add("--[\\w-]+", cyan);
        } else {
            add("\\b(class|struct|enum|public|private|protected|return|if|else|for|while|new|delete|const|static|void|int|float|double|bool|auto|using|namespace|import|from|def|function|let|var|async|await|true|false|null|None|this|self|export|default|extends|interface|type|as|switch|case|break|continue|try|catch|throw)\\b", cyan, true);
            add("\\b[0-9]+(?:\\.[0-9]+)?(?:px|em|rem|vh|vw|%)?\\b", yellow);
            add("\\b[A-Za-z_$][A-Za-z0-9_$]*(?=\\s*\\()", orange);
            if (m_suffix == "js" || m_suffix == "mjs" || m_suffix == "cjs" || m_suffix == "ts" || m_suffix == "tsx" || m_suffix == "jsx")
                add("\\b(?:export|require|module|exports|async|await)\\b", pink, true);
        }

        // Strings and comments are applied after identifiers so they keep their own color.
        add("\"(?:\\\\.|[^\"])*\"|'(?:\\\\.|[^'])*'|`(?:\\\\.|[^`])*`", mint);
        if (m_json) {
            add("\"(?:\\\\.|[^\"])*\"(?=\\s*:)", cyan, true);
            return;
        }
        if (m_html) {
            add("<!--.*?(?:-->|$)", muted, false, true);
            return;
        }
        if (m_hashComments) add("#[^\\n]*", muted, false, true);
        else if (m_css) add("//[^\\n]*|/\\*.*?\\*/", muted, false, true);
        else add("//[^\\n]*", muted, false, true);
    }

    QString m_suffix;
    bool m_html = false;
    bool m_css = false;
    bool m_json = false;
    bool m_hashComments = false;
    bool m_blockComments = true;
    QVector<Rule> m_rules;
    QTextCharFormat m_commentFormat;
};

namespace {
class LineGutter final : public QWidget {
public:
    explicit LineGutter(CodeEditor* editor) : QWidget(editor), m_editor(editor) {}
    QSize sizeHint() const override { return {m_editor->gutterWidth(), 0}; }

protected:
    void paintEvent(QPaintEvent* event) override { m_editor->paintGutter(event); }

private:
    CodeEditor* m_editor;
};

QChar closerFor(QChar open) {
    switch (open.unicode()) {
    case '(': return ')';
    case '[': return ']';
    case '{': return '}';
    default: return QChar();
    }
}

enum { KindRole = Qt::UserRole + 2, DetailRole = Qt::UserRole + 3, InsertTextRole = Qt::UserRole + 4 };

// Popup row: colored kind badge, name, and the signature on the right (VS Code style).
class CompletionDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& index) const override {
        const QString kind = index.data(KindRole).toString();
        const QString name = index.data(Qt::DisplayRole).toString();
        const QString detail = index.data(DetailRole).toString();
        p->save();
        const bool selected = opt.state & QStyle::State_Selected;
        p->fillRect(opt.rect, selected ? withAlpha(Theme::I().primary, 70) : tint(QColor(4, 10, 24)));
        QColor badgeColor("#6b8797");
        QString badge = "ab";
        if (kind == "method" || kind == "function") { badgeColor = QColor("#ff2bd6"); badge = "ƒ"; }
        else if (kind == "field" || kind == "variable") { badgeColor = QColor("#00f0ff"); badge = "◆"; }
        else if (kind == "class") { badgeColor = QColor("#f9f871"); badge = "C"; }
        else if (kind == "module") { badgeColor = QColor("#39ff14"); badge = "M"; }
        else if (kind == "keyword") { badgeColor = QColor("#b388ff"); badge = "K"; }
        else if (kind == "tag") { badgeColor = QColor("#ff6bac"); badge = "<>"; }
        else if (kind == "attribute") { badgeColor = QColor("#b388ff"); badge = "a"; }
        else if (kind == "class" || kind == "id") { badgeColor = QColor("#61dafb"); badge = kind == "id" ? "#" : "."; }
        else if (kind == "property" || kind == "value") { badgeColor = QColor("#f9f871"); badge = "css"; }
        else if (kind == "snippet") { badgeColor = QColor("#39ff14"); badge = "{}"; }
        const QRect r = opt.rect.adjusted(6, 0, -8, 0);
        QFont f = opt.font;
        p->setFont(f);
        p->setPen(badgeColor);
        p->drawText(QRect(r.left(), r.top(), 22, r.height()), Qt::AlignCenter, badge);
        p->setPen(selected ? QColor(Qt::white) : tint(QColor("#d8fbff")));
        const QFontMetrics fm(f);
        const int nameWidth = fm.horizontalAdvance(name);
        p->drawText(QRect(r.left() + 26, r.top(), r.width() - 26, r.height()), Qt::AlignVCenter | Qt::AlignLeft, name);
        if (!detail.isEmpty() && detail != name) {
            QFont small = f; small.setPointSizeF(qMax(6.0, f.pointSizeF() - 1)); small.setItalic(true);
            p->setFont(small);
            p->setPen(selected ? QColor("#f9f871") : QColor("#6b8797"));
            const QRect dr(r.left() + 40 + nameWidth, r.top(), r.width() - 40 - nameWidth, r.height());
            p->drawText(dr, Qt::AlignVCenter | Qt::AlignRight, QFontMetrics(small).elidedText(detail, Qt::ElideRight, dr.width()));
        }
        p->restore();
    }
    QSize sizeHint(const QStyleOptionViewItem& opt, const QModelIndex& index) const override {
        QSize s = QStyledItemDelegate::sizeHint(opt, index);
        s.setHeight(QFontMetrics(opt.font).height() + 8);
        return s;
    }
};

bool isCloser(QChar c) { return c == ')' || c == ']' || c == '}'; }
bool isOpener(QChar c) { return c == '(' || c == '[' || c == '{'; }
} // namespace

CodeEditor::CodeEditor(QWidget* parent) : QPlainTextEdit(parent) {
    m_highlighter = new CodeEditorHighlighter(document());
    m_gutter = new LineGutter(this);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabChangesFocus(false);
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutterWidth(); });
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditor::updateGutter);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditor::refreshExtraSelections);
    connect(&Theme::I(), &Theme::changed, this, [this] {
        m_highlighter->refreshTheme();
        m_gutter->update();
        refreshExtraSelections();
    });
    updateGutterWidth();
    refreshExtraSelections();

    // ── Suggestions ──
    m_model = new QStandardItemModel(this);
    m_completer = new QCompleter(m_model, this);
    m_completer->setWidget(this);
    m_completer->setCompletionMode(QCompleter::PopupCompletion);
    m_completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_completer->setModelSorting(QCompleter::UnsortedModel);
    m_completer->setFilterMode(Qt::MatchStartsWith);
    m_completer->setMaxVisibleItems(12);
    m_completer->popup()->setItemDelegate(new CompletionDelegate(m_completer->popup()));
    m_completer->popup()->setStyleSheet(
        "QListView { background:#040a18; color:#d8fbff; border:1px solid rgba(0,240,255,170); outline:0; }"
        "QScrollBar:vertical { background: rgba(0,0,0,55); width: 7px; }"
        "QScrollBar::handle:vertical { background: rgba(0,240,255,130); min-height: 20px; }");
    connect(m_completer, QOverload<const QModelIndex&>::of(&QCompleter::activated), this, &CodeEditor::insertCompletion);

    // Debounce dependency indexing so large projects are not reparsed on every key.
    // Indexing (imports, includes, package declarations) can take a long time on big
    // projects, so it runs on a worker thread and the UI thread only swaps the result in.
    m_reindex = new QTimer(this);
    m_reindex->setSingleShot(true);
    m_indexWatcher = new QFutureWatcher<CodeIntel>(this);
    connect(m_indexWatcher, &QFutureWatcher<CodeIntel>::finished, this, &CodeEditor::finishReindex);
    connect(m_reindex, &QTimer::timeout, this, [this] {
        m_completionAfterIndex = true;
        startReindex();
    });
    // Large documents are not re-serialised for the language server on every key.
    m_lspChangeTimer = new QTimer(this);
    m_lspChangeTimer->setSingleShot(true);
    connect(m_lspChangeTimer, &QTimer::timeout, this, &CodeEditor::flushLspChange);
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        m_intel.markStale();
        ++m_textRevision;
        m_reindex->start(kReindexDelayMs);
        if (m_lspReady && m_languageServer && m_languageServer->state() == QProcess::Running) {
            m_lspChangePending = true;
            m_lspChangeTimer->start(kLspChangeDelayMs);
        }
    });
}

void CodeEditor::flushLspChange() {
    if (!m_lspChangePending) return;
    m_lspChangePending = false;
    if (!m_lspReady || !m_languageServer || m_languageServer->state() != QProcess::Running) return;
    ++m_lspVersion;
    const QJsonObject document{{"uri", QUrl::fromLocalFile(m_filePath).toString()}, {"version", m_lspVersion}};
    const QJsonObject params{{"textDocument", document}, {"contentChanges", QJsonArray{QJsonObject{{"text", toPlainText()}}}}};
    sendLspMessage({{"jsonrpc", "2.0"}, {"method", "textDocument/didChange"}, {"params", params}});
}

void CodeEditor::startReindex() {
    if (m_indexRunning) return;  // finishReindex() reschedules if the text moved on meanwhile
    m_indexRunning = true;
    m_indexedRevision = m_textRevision;
    CodeIntel snapshot = m_intel;
    const QString text = toPlainText();
    m_indexWatcher->setFuture(QtConcurrent::run([snapshot, text]() mutable {
        snapshot.reindex(text);
        return snapshot;
    }));
}

void CodeEditor::finishReindex() {
    m_indexRunning = false;
    m_intel = m_indexWatcher->result();
    if (m_indexedRevision != m_textRevision) {
        // The text changed while indexing; the debounce timer will index again.
        m_intel.markStale();
        if (!m_reindex->isActive()) m_reindex->start(kReindexDelayMs);
        return;
    }
    const bool retrigger = m_completionAfterIndex;
    const bool manual = m_manualAfterIndex;
    m_completionAfterIndex = false;
    m_manualAfterIndex = false;
    if (retrigger && hasFocus()) triggerCompletion(manual);
}

void CodeEditor::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
    else QPlainTextEdit::dragEnterEvent(event);
}

void CodeEditor::dragMoveEvent(QDragMoveEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
    else QPlainTextEdit::dragMoveEvent(event);
}

void CodeEditor::dropEvent(QDropEvent* event) {
    // Dropped files and folders open in the workspace instead of pasting their paths as text.
    if (event->mimeData()->hasUrls()) {
        emit urlsDropped(event->mimeData()->urls());
        event->acceptProposedAction();
        return;
    }
    QPlainTextEdit::dropEvent(event);
}

void CodeEditor::setHighlightingEnabled(bool enabled) {
    if (m_highlighter) m_highlighter->setDocument(enabled ? document() : nullptr);
}

void CodeEditor::setFilePath(const QString& path) {
    if (m_filePath != QFileInfo(path).absoluteFilePath()) {
        if (m_languageServer) {
            m_languageServer->kill();
            m_languageServer->deleteLater();
            m_languageServer = nullptr;
        }
        m_lspReady = false;
        m_lspBuffer.clear();
        m_lspVersion = 1;
        m_filePath = QFileInfo(path).absoluteFilePath();
    }
    m_intel.setFile(path);
    // Index in the background right away so suggestions are ready without blocking the open.
    m_reindex->stop();
    m_completionAfterIndex = false;
    m_manualAfterIndex = false;
    startReindex();
}

// ───────────── Zoom (Ctrl + mouse wheel, Ctrl +/-, Ctrl+0) ─────────────

void CodeEditor::zoomBy(int steps) {
    QFont f = font();
    if (m_baseFontSize <= 0) m_baseFontSize = f.pointSizeF() > 0 ? f.pointSizeF() : 10;
    const qreal size = qBound<qreal>(6.0, f.pointSizeF() + steps, 48.0);
    if (qFuzzyCompare(size, f.pointSizeF())) return;
    f.setPointSizeF(size);
    setFont(f);
    setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
    updateGutterWidth();
    layoutGutter();
    m_gutter->update();
    emit zoomChanged(qRound(size * 100.0 / m_baseFontSize));
}

void CodeEditor::resetZoom() {
    if (m_baseFontSize <= 0) return;
    zoomBy(qRound(m_baseFontSize - font().pointSizeF()));
}

void CodeEditor::wheelEvent(QWheelEvent* event) {
    if (event->modifiers() & Qt::ControlModifier) {
        const int dy = event->angleDelta().y();
        if (dy > 0) zoomBy(1);
        else if (dy < 0) zoomBy(-1);
        event->accept();
        return;
    }
    QPlainTextEdit::wheelEvent(event);
}

void CodeEditor::configureForSuffix(const QString& rawSuffix) {
    const QString suffix = rawSuffix.toLower();
    const QStringList twoSpace{"html", "htm", "xml", "json", "yml", "yaml", "js", "ts", "jsx", "tsx", "css", "scss", "rb", "lua"};
    const QStringList hashComment{"py", "sh", "bash", "zsh", "rb", "yml", "yaml", "toml", "conf", "cmake", "txt", "pl", "r"};
    m_indent = twoSpace.contains(suffix) ? QStringLiteral("  ") : QStringLiteral("    ");
    if (suffix == "go" || suffix == "mk" || suffix == "makefile") m_indent = QStringLiteral("\t");
    if (hashComment.contains(suffix)) m_comment = QStringLiteral("#");
    else if (suffix == "lua" || suffix == "sql") m_comment = QStringLiteral("--");
    else m_comment = QStringLiteral("//");
    if (m_highlighter) m_highlighter->setLanguage(suffix);
    setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
}

// ───────────── Gutter ─────────────

int CodeEditor::gutterWidth() const {
    int digits = 1;
    for (int max = qMax(1, blockCount()); max >= 10; max /= 10) ++digits;
    return 18 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * qMax(3, digits);
}

void CodeEditor::updateGutterWidth() { setViewportMargins(gutterWidth(), 0, 0, 0); }

void CodeEditor::updateGutter(const QRect& rect, int dy) {
    if (dy) m_gutter->scroll(0, dy);
    else m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
    if (rect.contains(viewport()->rect())) updateGutterWidth();
}

void CodeEditor::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    layoutGutter();
}

void CodeEditor::layoutGutter() {
    const QRect cr = contentsRect();
    m_gutter->setGeometry(QRect(cr.left(), cr.top(), gutterWidth(), cr.height()));
}

void CodeEditor::paintGutter(QPaintEvent* event) {
    const Theme& th = Theme::I();
    QPainter p(m_gutter);
    p.fillRect(event->rect(), tint(QColor(3, 8, 22, 245)));
    p.setPen(withAlpha(th.primary, 90));
    p.drawLine(m_gutter->width() - 1, event->rect().top(), m_gutter->width() - 1, event->rect().bottom());

    QTextBlock block = firstVisibleBlock();
    int number = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    const int current = textCursor().blockNumber();
    p.setFont(font());
    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            const bool active = number == current;
            p.setPen(active ? th.accent : withAlpha(th.primary, 110));
            p.drawText(0, top, m_gutter->width() - 9, fontMetrics().height(), Qt::AlignRight, QString::number(number + 1));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
        ++number;
    }
}

// ───────────── Highlights: current line + bracket match ─────────────

QChar CodeEditor::charAt(int position) const {
    if (position < 0 || position >= document()->characterCount()) return QChar();
    return document()->characterAt(position);
}

void CodeEditor::refreshExtraSelections() {
    const Theme& th = Theme::I();
    QList<QTextEdit::ExtraSelection> selections;

    QTextEdit::ExtraSelection line;
    line.format.setBackground(withAlpha(th.primary, 22));
    line.format.setProperty(QTextFormat::FullWidthSelection, true);
    line.cursor = textCursor();
    line.cursor.clearSelection();
    selections << line;

    // Find a bracket next to the cursor and its partner.
    const int pos = textCursor().position();
    int at = -1;
    if (isOpener(charAt(pos)) || isCloser(charAt(pos))) at = pos;
    else if (isOpener(charAt(pos - 1)) || isCloser(charAt(pos - 1))) at = pos - 1;
    if (at >= 0) {
        const QChar c = charAt(at);
        const bool forward = isOpener(c);
        const QChar partner = forward ? closerFor(c) : (c == ')' ? QChar('(') : c == ']' ? QChar('[') : QChar('{'));
        int depth = 0, match = -1;
        const int limit = document()->characterCount();
        for (int i = at, steps = 0; i >= 0 && i < limit && steps < 200000; i += forward ? 1 : -1, ++steps) {
            const QChar x = charAt(i);
            if (x == c) ++depth;
            else if (x == partner && --depth == 0) { match = i; break; }
        }
        auto mark = [&](int position, bool ok) {
            QTextEdit::ExtraSelection s;
            s.format.setBackground(ok ? withAlpha(th.primary, 70) : withAlpha(th.secondary, 120));
            s.format.setForeground(ok ? QColor(Qt::white) : th.secondary);
            s.cursor = QTextCursor(document());
            s.cursor.setPosition(position);
            s.cursor.setPosition(position + 1, QTextCursor::KeepAnchor);
            selections << s;
        };
        mark(at, match >= 0);
        if (match >= 0) mark(match, true);
    }
    for (const Diagnostic& diagnostic : m_diagnostics) {
        QTextEdit::ExtraSelection marker;
        marker.format.setUnderlineColor(diagnostic.severity == 2 ? QColor("#ffb000") : QColor("#ff3864"));
        marker.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
        marker.format.setToolTip(diagnostic.message);
        marker.cursor = QTextCursor(document());
        marker.cursor.setPosition(qBound(0, diagnostic.start, document()->characterCount() - 1));
        marker.cursor.setPosition(qBound(marker.cursor.position(), diagnostic.end, document()->characterCount() - 1), QTextCursor::KeepAnchor);
        selections << marker;
    }
    setExtraSelections(selections);
}

// ───────────── Smart editing ─────────────

QString CodeEditor::leadingWhitespace(const QString& text) const {
    int i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
    return text.left(i);
}

bool CodeEditor::handleTab(bool backwards) {
    QTextCursor cursor = textCursor();
    const bool multiLine = cursor.hasSelection() &&
        document()->findBlock(cursor.selectionStart()) != document()->findBlock(cursor.selectionEnd());

    if (!multiLine && !backwards) {
        if (m_indent == "\t") { cursor.insertText("\t"); return true; }
        const int column = cursor.positionInBlock();
        const int unit = m_indent.size();
        cursor.insertText(QString(unit - (column % unit), ' '));  // jump to the next tab stop
        return true;
    }

    // Indent / dedent every selected line.
    const int start = cursor.selectionStart();
    int end = cursor.selectionEnd();
    QTextBlock first = document()->findBlock(start);
    QTextBlock last = document()->findBlock(end);
    if (multiLine && end == last.position() && last != first) last = last.previous();  // selection ends at col 0

    cursor.beginEditBlock();
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        QTextCursor c(b);
        if (!backwards) {
            if (!b.text().trimmed().isEmpty()) c.insertText(m_indent);
        } else {
            const QString ws = leadingWhitespace(b.text());
            int remove = 0;
            if (ws.startsWith('\t')) remove = 1;
            else remove = qMin(ws.size(), m_indent == "\t" ? 4 : m_indent.size());
            if (remove > 0) {
                c.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, remove);
                c.removeSelectedText();
            }
        }
        if (b == last) break;
    }
    cursor.endEditBlock();

    if (multiLine) {  // keep the whole lines selected so TAB can be pressed repeatedly
        QTextCursor sel(document());
        sel.setPosition(first.position());
        sel.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
        setTextCursor(sel);
    }
    return true;
}

bool CodeEditor::handleReturn() {
    QTextCursor cursor = textCursor();
    const QString line = cursor.block().text();
    const int col = cursor.positionInBlock();
    const QString before = line.left(col);
    const QString after = line.mid(col);
    const QString indent = leadingWhitespace(line);
    const QString trimmedBefore = before.trimmed();
    const QChar lastBefore = trimmedBefore.isEmpty() ? QChar() : trimmedBefore.back();
    const QChar firstAfter = after.trimmed().isEmpty() ? QChar() : after.trimmed().front();

    const bool opensBlock = isOpener(lastBefore) || (lastBefore == ':' && m_comment == "#");
    cursor.beginEditBlock();
    if (cursor.hasSelection()) cursor.removeSelectedText();
    if (opensBlock && isOpener(lastBefore) && firstAfter == closerFor(lastBefore)) {
        // {|}  →  {\n    |\n}
        cursor.insertText("\n" + indent + m_indent);
        const int caret = cursor.position();
        cursor.insertText("\n" + indent);
        cursor.setPosition(caret);
    } else if (opensBlock) {
        cursor.insertText("\n" + indent + m_indent);
    } else {
        cursor.insertText("\n" + indent);
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
    ensureCursorVisible();
    return true;
}

bool CodeEditor::handleBackspace() {
    QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) return false;
    const int pos = cursor.position();
    const QChar prev = charAt(pos - 1);
    const QChar next = charAt(pos);

    // Delete an empty pair: (|) "|" '|'
    if ((isOpener(prev) && next == closerFor(prev)) || ((prev == '"' || prev == '\'' || prev == '`') && next == prev)) {
        cursor.beginEditBlock();
        cursor.deletePreviousChar();
        cursor.deleteChar();
        cursor.endEditBlock();
        return true;
    }

    // In leading whitespace: remove a whole indent level.
    const QString before = cursor.block().text().left(cursor.positionInBlock());
    if (!before.isEmpty() && before.trimmed().isEmpty() && m_indent != "\t" && !before.contains('\t')) {
        const int unit = m_indent.size();
        int remove = before.size() % unit;
        if (remove == 0) remove = unit;
        cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, remove);
        cursor.removeSelectedText();
        return true;
    }
    return false;
}

bool CodeEditor::handleOpening(QChar open, QChar close) {
    QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) {  // wrap the selection
        const QString selected = cursor.selectedText();
        cursor.insertText(QString(open) + selected + close);
        return true;
    }
    const QChar next = charAt(cursor.position());
    const bool freeSpace = next.isNull() || next.isSpace() || isCloser(next) || next == ',' || next == ';' || next == QChar::ParagraphSeparator;
    if (!freeSpace) return false;
    cursor.insertText(QString(open) + close);
    cursor.movePosition(QTextCursor::Left);
    setTextCursor(cursor);
    return true;
}

bool CodeEditor::handleClosing(QChar close) {
    QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) return false;
    if (charAt(cursor.position()) == close) {  // type over the auto-inserted closer
        cursor.movePosition(QTextCursor::Right);
        setTextCursor(cursor);
        return true;
    }
    // Typing } on a blank line pulls it back one indent level.
    const QString before = cursor.block().text().left(cursor.positionInBlock());
    if (close == '}' && !before.isEmpty() && before.trimmed().isEmpty() && before.size() >= m_indent.size()) {
        cursor.beginEditBlock();
        cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, m_indent.size());
        cursor.removeSelectedText();
        cursor.insertText(QString(close));
        cursor.endEditBlock();
        setTextCursor(cursor);
        return true;
    }
    return false;
}

bool CodeEditor::handleQuote(QChar quote) {
    QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) {
        cursor.insertText(QString(quote) + cursor.selectedText() + quote);
        return true;
    }
    const int pos = cursor.position();
    const QChar prev = charAt(pos - 1);
    const QChar next = charAt(pos);
    if (next == quote) {  // step over the closing quote
        cursor.movePosition(QTextCursor::Right);
        setTextCursor(cursor);
        return true;
    }
    if (prev.isLetterOrNumber() || prev == '\\') return false;  // don't, it's, escaped quotes
    if (!(next.isNull() || next.isSpace() || isCloser(next) || next == ',' || next == ';' || next == QChar::ParagraphSeparator)) return false;
    cursor.insertText(QString(quote) + quote);
    cursor.movePosition(QTextCursor::Left);
    setTextCursor(cursor);
    return true;
}

bool CodeEditor::handleHtmlTagClose() {
    QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) return false;
    const QString before = cursor.block().text().left(cursor.positionInBlock());
    static const QRegularExpression openingTag("<([A-Za-z][A-Za-z0-9:_-]*)(?:\\s[^<>]*)?$");
    const auto match = openingTag.match(before);
    if (!match.hasMatch() || before.trimmed().endsWith('/')) return false;

    const QString tag = match.captured(1).toLower();
    static const QSet<QString> voidTags{"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta",
                                        "param", "source", "track", "wbr"};
    if (voidTags.contains(tag)) {
        cursor.insertText(">");
        return true;
    }

    const QString closing = "</" + match.captured(1) + ">";
    cursor.insertText(">" + closing);
    cursor.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, closing.size());
    setTextCursor(cursor);
    return true;
}

void CodeEditor::toggleComment() {
    QTextCursor cursor = textCursor();
    QTextBlock first = document()->findBlock(cursor.selectionStart());
    QTextBlock last = document()->findBlock(cursor.selectionEnd());
    if (cursor.hasSelection() && last != first && cursor.selectionEnd() == last.position()) last = last.previous();

    bool allCommented = true;
    int minIndent = INT_MAX;
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        const QString t = b.text();
        if (!t.trimmed().isEmpty()) {
            allCommented = allCommented && t.trimmed().startsWith(m_comment);
            minIndent = qMin(minIndent, leadingWhitespace(t).size());
        }
        if (b == last) break;
    }
    if (minIndent == INT_MAX) minIndent = 0;

    cursor.beginEditBlock();
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        const QString t = b.text();
        if (!t.trimmed().isEmpty()) {
            QTextCursor c(b);
            if (allCommented) {
                const int at = t.indexOf(m_comment);
                c.setPosition(b.position() + at);
                int len = m_comment.size();
                if (t.mid(at + len, 1) == " ") ++len;
                c.setPosition(b.position() + at + len, QTextCursor::KeepAnchor);
                c.removeSelectedText();
            } else {
                c.setPosition(b.position() + minIndent);
                c.insertText(m_comment + ' ');
            }
        }
        if (b == last) break;
    }
    cursor.endEditBlock();
}

void CodeEditor::duplicateLine() {
    QTextCursor cursor = textCursor();
    const QString text = cursor.block().text();
    const int col = cursor.positionInBlock();
    cursor.movePosition(QTextCursor::EndOfBlock);
    cursor.insertText("\n" + text);
    cursor.movePosition(QTextCursor::StartOfBlock);
    cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, col);
    setTextCursor(cursor);
}

void CodeEditor::moveLines(int direction) {
    QTextCursor cursor = textCursor();
    QTextBlock block = cursor.block();
    QTextBlock other = direction < 0 ? block.previous() : block.next();
    if (!other.isValid()) return;
    const QString a = block.text(), b = other.text();
    const int col = cursor.positionInBlock();
    cursor.beginEditBlock();
    QTextCursor ca(block);
    ca.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    ca.insertText(b);
    QTextCursor cb(other);
    cb.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    cb.insertText(a);
    cursor.endEditBlock();
    QTextCursor caret(other);
    caret.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, qMin(col, a.size()));
    setTextCursor(caret);
}

void CodeEditor::keyPressEvent(QKeyEvent* event) {
    const bool ctrl = event->modifiers() & Qt::ControlModifier;
    // While the suggestion list is open, these keys belong to it (Enter/Tab accept, Esc closes).
    if (m_completer->popup()->isVisible()) {
        switch (event->key()) {
        case Qt::Key_Enter: case Qt::Key_Return: case Qt::Key_Tab: {
            QModelIndex current = m_completer->popup()->currentIndex();
            if (!current.isValid() && m_completer->completionCount() > 0)
                current = m_completer->completionModel()->index(0, 0);
            if (current.isValid()) insertCompletion(current);
            event->accept();
            return;
        }
        case Qt::Key_Escape:
            hideCompletion();
            event->accept();
            return;
        case Qt::Key_Backtab:
            if (m_completer->completionCount() > 0) {
                const int row = qMax(0, m_completer->popup()->currentIndex().row() - 1);
                m_completer->popup()->setCurrentIndex(m_completer->completionModel()->index(row, 0));
            }
            event->accept();
            return;
        default: break;
        }
    }
    if (event->key() == Qt::Key_F12 && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
        requestDefinition();
        return;
    }
    if (event->key() == Qt::Key_F && (event->modifiers() & Qt::ShiftModifier) && (event->modifiers() & Qt::AltModifier)) {
        requestFormatting();
        return;
    }
    if (event->key() == Qt::Key_F2 && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
        requestRename();
        return;
    }
    if (ctrl && event->key() == Qt::Key_Space) { triggerCompletion(true); return; }
    if (ctrl && (event->key() == Qt::Key_Plus || event->key() == Qt::Key_Equal)) { zoomBy(1); return; }
    if (ctrl && event->key() == Qt::Key_Minus) { zoomBy(-1); return; }
    if (ctrl && event->key() == Qt::Key_0) { resetZoom(); return; }

    editKey(event);

    const QString text = event->text();
    const bool html = m_intel.lang() == CodeIntel::Lang::Html;
    const bool typed = !text.isEmpty() && (text.front().isLetterOrNumber() || text == "_" || text == "$" || text == "." || text == "#" || text == "<" || text == ">" || text == ":" ||
        (html && (text == "/" || text == " ")));
    if (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) { hideCompletion(); return; }
    if (typed || (event->key() == Qt::Key_Backspace && m_completer->popup()->isVisible())) triggerCompletion(false);
    else if (!text.isEmpty() || event->key() == Qt::Key_Left || event->key() == Qt::Key_Right || event->key() == Qt::Key_Home || event->key() == Qt::Key_End) hideCompletion();
}

void CodeEditor::editKey(QKeyEvent* event) {
    const auto mods = event->modifiers();
    const bool ctrl = mods & Qt::ControlModifier;
    const bool alt = mods & Qt::AltModifier;

    if (event->key() == Qt::Key_Backtab || (event->key() == Qt::Key_Tab && (mods & Qt::ShiftModifier))) { handleTab(true); return; }
    if (event->key() == Qt::Key_Tab && !ctrl) { handleTab(false); return; }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && !ctrl && !alt) { handleReturn(); return; }
    if (event->key() == Qt::Key_Backspace && !ctrl && handleBackspace()) return;
    if (ctrl && event->key() == Qt::Key_Slash) { toggleComment(); return; }
    if (ctrl && event->key() == Qt::Key_D) { duplicateLine(); return; }
    if (alt && event->key() == Qt::Key_Up) { moveLines(-1); return; }
    if (alt && event->key() == Qt::Key_Down) { moveLines(1); return; }

    const QString text = event->text();
    if (text.size() == 1 && !ctrl && !alt) {
        const QChar c = text.front();
        if (c == '>' && m_intel.lang() == CodeIntel::Lang::Html && handleHtmlTagClose()) return;
        if (isOpener(c) && handleOpening(c, closerFor(c))) return;
        if (isCloser(c) && handleClosing(c)) return;
        if ((c == '"' || c == '\'' || c == '`') && handleQuote(c)) return;
    }
    QPlainTextEdit::keyPressEvent(event);
}

void CodeEditor::focusOutEvent(QFocusEvent* event) {
    QPlainTextEdit::focusOutEvent(event);
    emit focusLost();
}

// ───────────── Suggestions ─────────────

void CodeEditor::hideCompletion() {
    if (m_completer->popup()->isVisible()) m_completer->popup()->hide();
}

bool CodeEditor::inCommentOrString(const QString& line) const {
    QChar quote;
    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line[i];
        if (!quote.isNull()) {
            if (c == '\\') { ++i; continue; }
            if (c == quote) quote = QChar();
            continue;
        }
        if (c == '"' || c == '\'' || c == '`') { quote = c; continue; }
        if (m_comment == "#" && c == '#') return true;
        if (m_comment != "#" && c == '/' && i + 1 < line.size() && line[i + 1] == '/') return true;
        if (m_comment == "--" && c == '-' && i + 1 < line.size() && line[i + 1] == '-') return true;
    }
    return !quote.isNull();
}

// Text of the object expression in front of ".", "->" or "::", e.g. "player.getWeapon()" in "player.getWeapon().|"
QString CodeEditor::expressionBefore(const QString& line, int opColumn) const {
    int i = opColumn - 1;
    auto ident = [](QChar c) { return c.isLetterOrNumber() || c == '_' || c == '$'; };
    while (i >= 0) {
        const QChar c = line[i];
        if (ident(c) || c == '.') { --i; continue; }
        if (c == ')' || c == ']') {
            int depth = 0;
            for (; i >= 0; --i) {
                if (line[i] == ')' || line[i] == ']') ++depth;
                else if ((line[i] == '(' || line[i] == '[') && --depth == 0) break;
            }
            --i;
            continue;
        }
        if (c == '>' && i > 0 && line[i - 1] == '-') { i -= 2; continue; }
        if (c == ':' && i > 0 && line[i - 1] == ':') { i -= 2; continue; }
        break;
    }
    return line.mid(i + 1, opColumn - i - 1).trimmed();
}

void CodeEditor::startLanguageServer() {
    if (m_languageServer) return;
    const QFileInfo file(m_filePath);
    QString projectRoot = file.absolutePath();
    QDir scan(projectRoot);
    for (int depth = 0; depth < 16; ++depth) {
        const QStringList markers{".git", "pyproject.toml", "setup.py", "requirements.txt", "package.json", "tsconfig.json",
                                  "Cargo.toml", "go.mod", "CMakeLists.txt"};
        bool found = false;
        for (const QString& marker : markers) {
            if (QFileInfo(scan.absoluteFilePath(marker)).exists()) { found = true; break; }
        }
        if (found) { projectRoot = scan.absolutePath(); break; }
        const QString before = scan.absolutePath();
        if (!scan.cdUp() || scan.absolutePath() == before) break;
    }
    QString executable;
    QStringList arguments;
    const QString suffix = file.suffix().toLower();
    if (QStringList{"c", "h", "cc", "cpp", "cxx", "hpp", "hh", "hxx"}.contains(suffix)) {
        executable = QStandardPaths::findExecutable("clangd");
        arguments = {"--header-insertion=never", "--limit-results=500"};
    } else if (QStringList{"py", "pyw", "pyi"}.contains(suffix)) {
        executable = QStandardPaths::findExecutable("pyright-langserver");
        if (!executable.isEmpty()) arguments = {"--stdio"};
        else {
            executable = QStandardPaths::findExecutable("pylsp");
            if (executable.isEmpty()) executable = QStandardPaths::findExecutable("jedi-language-server");
            if (executable.isEmpty()) {
                const QStringList interpreters = CodeIntel::pythonInterpreters(projectRoot);
                if (!interpreters.isEmpty()) { executable = interpreters.first(); arguments = {"-m", "pylsp"}; }
            }
        }
    } else if (QStringList{"js", "jsx", "mjs", "cjs", "ts", "tsx"}.contains(suffix)) {
        executable = QStandardPaths::findExecutable("typescript-language-server");
        if (!executable.isEmpty()) arguments = {"--stdio"};
    } else if (suffix == "rs") executable = QStandardPaths::findExecutable("rust-analyzer");
    else if (suffix == "go") executable = QStandardPaths::findExecutable("gopls");
    else if (QStringList{"html", "htm", "xhtml"}.contains(suffix)) {
        executable = QStandardPaths::findExecutable("vscode-html-language-server");
        if (!executable.isEmpty()) arguments = {"--stdio"};
    } else if (QStringList{"css", "scss", "less"}.contains(suffix)) {
        executable = QStandardPaths::findExecutable("vscode-css-language-server");
        if (!executable.isEmpty()) arguments = {"--stdio"};
    } else if (QStringList{"json", "jsonc"}.contains(suffix)) {
        executable = QStandardPaths::findExecutable("vscode-json-language-server");
        if (!executable.isEmpty()) arguments = {"--stdio"};
    }
    if (executable.isEmpty()) return;

    m_languageServer = new QProcess(this);
    m_languageServer->setWorkingDirectory(projectRoot);
    m_languageServer->setProcessChannelMode(QProcess::SeparateChannels);
    connect(m_languageServer, &QProcess::readyReadStandardOutput, this, &CodeEditor::readLanguageServerOutput);
    connect(m_languageServer, &QProcess::readyReadStandardError, m_languageServer, [this] {
        if (m_languageServer) m_languageServer->readAllStandardError();
    });
    connect(m_languageServer, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        m_lspReady = false;
        m_lspCompletionId = 0;
    });
    connect(m_languageServer, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        // Keep the internal index active if clangd/pyright exits unexpectedly.
        m_lspReady = false;
        m_lspCompletionId = 0;
        m_lspPendingCompletion = false;
    });
    m_languageServer->start(executable, arguments);
    if (!m_languageServer->waitForStarted(1000)) return;

    const QString root = QUrl::fromLocalFile(projectRoot).toString();
    const QJsonObject completionItem{{"snippetSupport", false}, {"documentationFormat", QJsonArray{"plaintext"}}};
    const QJsonObject completion{{"completionItem", completionItem}};
    const QJsonObject textDocumentCapabilities{{"completion", completion}};
    const QJsonObject capabilities{{"textDocument", textDocumentCapabilities}};
    const QJsonObject params{
        {"processId", QCoreApplication::applicationPid()},
        {"rootUri", root},
        {"capabilities", capabilities},
        {"workspaceFolders", QJsonArray{QJsonObject{{"uri", root}, {"name", QFileInfo(projectRoot).fileName()}}}}
    };
    sendLspMessage({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}, {"params", params}});
}

void CodeEditor::sendLspMessage(const QJsonObject& message) {
    if (!m_languageServer || m_languageServer->state() != QProcess::Running) return;
    // Requests must see the latest text, so send any debounced edit first.
    if (m_lspChangePending && message.contains("id") && message.contains("method")) {
        m_lspChangeTimer->stop();
        flushLspChange();
    }
    const QByteArray payload = QJsonDocument(message).toJson(QJsonDocument::Compact);
    m_languageServer->write("Content-Length: " + QByteArray::number(payload.size()) + "\r\n\r\n" + payload);
}

void CodeEditor::requestLanguageServerCompletion() {
    if (!m_lspReady || !m_languageServer || m_languageServer->state() != QProcess::Running) {
        m_lspPendingCompletion = true;
        return;
    }
    if (m_lspCompletionId) {
        sendLspMessage({{"jsonrpc", "2.0"}, {"method", "$/cancelRequest"},
                        {"params", QJsonObject{{"id", m_lspCompletionId}}}});
    }
    const QTextCursor cursor = textCursor();
    const int requestId = m_lspNextId++;
    m_lspCompletionId = requestId;
    const QJsonObject document{{"uri", QUrl::fromLocalFile(m_filePath).toString()}};
    const QJsonObject position{{"line", cursor.blockNumber()}, {"character", cursor.positionInBlock()}};
    sendLspMessage({{"jsonrpc", "2.0"}, {"id", requestId}, {"method", "textDocument/completion"},
                    {"params", QJsonObject{{"textDocument", document}, {"position", position}}}});
    m_lspPendingCompletion = false;
}

void CodeEditor::readLanguageServerOutput() {
    if (!m_languageServer) return;
    m_lspBuffer += m_languageServer->readAllStandardOutput();
    while (true) {
        const int headerEnd = m_lspBuffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) return;
        const QByteArray header = m_lspBuffer.left(headerEnd);
        const QRegularExpression lengthRe("Content-Length:\\s*(\\d+)", QRegularExpression::CaseInsensitiveOption);
        const auto lengthMatch = lengthRe.match(QString::fromLatin1(header));
        if (!lengthMatch.hasMatch()) { m_lspBuffer.remove(0, headerEnd + 4); continue; }
        const int length = lengthMatch.captured(1).toInt();
        if (m_lspBuffer.size() < headerEnd + 4 + length) return;
        const QByteArray payload = m_lspBuffer.mid(headerEnd + 4, length);
        m_lspBuffer.remove(0, headerEnd + 4 + length);
        const QJsonObject message = QJsonDocument::fromJson(payload).object();
        const QJsonValue id = message.value("id");
        const QJsonValue method = message.value("method");

        if (method.toString() == "textDocument/publishDiagnostics") {
            m_diagnostics.clear();
            const QJsonArray diagnostics = message.value("params").toObject().value("diagnostics").toArray();
            for (const QJsonValue& value : diagnostics) {
                const QJsonObject item = value.toObject();
                const QJsonObject range = item.value("range").toObject();
                const QJsonObject start = range.value("start").toObject();
                const QJsonObject end = range.value("end").toObject();
                const QTextBlock startBlock = document()->findBlockByNumber(start.value("line").toInt());
                const QTextBlock endBlock = document()->findBlockByNumber(end.value("line").toInt());
                if (!startBlock.isValid() || !endBlock.isValid()) continue;
                m_diagnostics.push_back({startBlock.position() + start.value("character").toInt(),
                    endBlock.position() + end.value("character").toInt(), item.value("severity").toInt(1), item.value("message").toString()});
            }
            refreshExtraSelections();
            continue;
        }
        if (!method.isUndefined() && !id.isUndefined()) {
            // clangd may ask for optional workspace configuration; Z Code has none.
            sendLspMessage({{"jsonrpc", "2.0"}, {"id", id}, {"result", QJsonValue(QJsonValue::Null)}});
            continue;
        }
        if (id.toInt(-1) == 1 && message.contains("result")) {
            sendLspMessage({{"jsonrpc", "2.0"}, {"method", "initialized"}, {"params", QJsonObject{}}});
            const QString suffix = QFileInfo(m_filePath).suffix().toLower();
            QString languageId = suffix;
            if (QStringList{"cc", "cxx", "hpp", "hh", "hxx"}.contains(suffix)) languageId = "cpp";
            else if (QStringList{"pyw", "pyi"}.contains(suffix)) languageId = "python";
            else if (suffix == "jsx") languageId = "javascriptreact";
            else if (suffix == "tsx") languageId = "typescriptreact";
            const QJsonObject item{{"uri", QUrl::fromLocalFile(m_filePath).toString()}, {"languageId", languageId},
                                   {"version", m_lspVersion}, {"text", toPlainText()}};
            m_lspChangePending = false;
            sendLspMessage({{"jsonrpc", "2.0"}, {"method", "textDocument/didOpen"}, {"params", QJsonObject{{"textDocument", item}}}});
            m_lspReady = true;
            if (m_lspPendingCompletion) requestLanguageServerCompletion();
            if (m_lspPendingDefinition) { m_lspPendingDefinition = false; requestDefinition(); }
            if (m_lspPendingFormatting) { m_lspPendingFormatting = false; requestFormatting(); }
            if (m_lspPendingRename) { m_lspPendingRename = false; requestRename(); }
            continue;
        }
        if (id.toInt(-1) == m_lspDefinitionId && m_lspDefinitionId != 0 && message.contains("result")) {
            m_lspDefinitionId = 0;
            QJsonValue result = message.value("result");
            if (result.isArray()) result = result.toArray().at(0);
            const QJsonObject location = result.toObject();
            if (!location.isEmpty()) {
                const QString uri = location.value("uri").toString(location.value("targetUri").toString());
                const QJsonObject selectedRange = location.value("range").toObject().isEmpty()
                    ? location.value("targetSelectionRange").toObject() : location.value("range").toObject();
                const QString path = QUrl(uri).toLocalFile();
                const QJsonObject start = selectedRange.value("start").toObject();
                emit openLocationRequested(path, start.value("line").toInt(), start.value("character").toInt());
            }
            continue;
        }
        if (id.toInt(-1) == m_lspFormattingId && m_lspFormattingId != 0 && message.contains("result")) {
            m_lspFormattingId = 0;
            struct TextEdit { int start; int end; QString text; };
            QVector<TextEdit> edits;
            for (const QJsonValue& value : message.value("result").toArray()) {
                const QJsonObject item = value.toObject();
                const QJsonObject range = item.value("range").toObject();
                const QJsonObject start = range.value("start").toObject();
                const QJsonObject end = range.value("end").toObject();
                const QTextBlock a = document()->findBlockByNumber(start.value("line").toInt());
                const QTextBlock b = document()->findBlockByNumber(end.value("line").toInt());
                if (a.isValid() && b.isValid()) edits.push_back({a.position() + start.value("character").toInt(),
                    b.position() + end.value("character").toInt(), item.value("newText").toString()});
            }
            std::sort(edits.begin(), edits.end(), [](const TextEdit& a, const TextEdit& b) { return a.start > b.start; });
            QTextCursor cursor(document());
            cursor.beginEditBlock();
            for (const TextEdit& edit : edits) {
                cursor.setPosition(edit.start);
                cursor.setPosition(edit.end, QTextCursor::KeepAnchor);
                cursor.insertText(edit.text);
            }
            cursor.endEditBlock();
            continue;
        }
        if (id.toInt(-1) == m_lspRenameId && m_lspRenameId != 0 && message.contains("result")) {
            m_lspRenameId = 0;
            const QJsonObject workspaceEdit = message.value("result").toObject();
            const QJsonObject changes = workspaceEdit.value("changes").toObject();
            for (auto it = changes.begin(); it != changes.end(); ++it) {
                const QString path = QUrl(it.key()).toLocalFile();
                if (path.isEmpty()) continue;
                QString text;
                const bool current = QFileInfo(path).absoluteFilePath() == QFileInfo(m_filePath).absoluteFilePath();
                if (current) text = toPlainText();
                else {
                    QFile file(path);
                    if (!file.open(QIODevice::ReadOnly)) continue;
                    text = QString::fromUtf8(file.readAll());
                }
                struct RenameEdit { int start; int end; QString text; };
                QVector<RenameEdit> edits;
                for (const QJsonValue& value : it.value().toArray()) {
                    const QJsonObject item = value.toObject();
                    const QJsonObject range = item.value("range").toObject();
                    const QJsonObject a = range.value("start").toObject();
                    const QJsonObject b = range.value("end").toObject();
                    auto offset = [&text](int line, int character) {
                        int pos = 0;
                        for (int row = 0; row < line && pos < text.size(); ++row) {
                            const int next = text.indexOf('\n', pos);
                            pos = next < 0 ? text.size() : next + 1;
                        }
                        return int(qMin(text.size(), pos + character));
                    };
                    edits.push_back({offset(a.value("line").toInt(), a.value("character").toInt()),
                                     offset(b.value("line").toInt(), b.value("character").toInt()), item.value("newText").toString()});
                }
                std::sort(edits.begin(), edits.end(), [](const RenameEdit& a, const RenameEdit& b) { return a.start > b.start; });
                for (const RenameEdit& edit : edits) text.replace(edit.start, edit.end - edit.start, edit.text);
                if (current) {
                    QTextCursor cursor(document());
                    cursor.beginEditBlock();
                    for (const RenameEdit& edit : edits) {
                        cursor.setPosition(edit.start);
                        cursor.setPosition(edit.end, QTextCursor::KeepAnchor);
                        cursor.insertText(edit.text);
                    }
                    cursor.endEditBlock();
                } else {
                    QSaveFile file(path);
                    if (file.open(QIODevice::WriteOnly)) { file.write(text.toUtf8()); file.commit(); }
                }
            }
            continue;
        }
        if (id.toInt(-1) != m_lspCompletionId || !message.contains("result")) continue;
        m_lspCompletionId = 0;
        QJsonValue result = message.value("result");
        QJsonArray rows = result.isArray() ? result.toArray() : result.toObject().value("items").toArray();
        QVector<CodeSymbol> items;
        auto kindName = [](int kind) {
            switch (kind) {
            case 2: return QStringLiteral("method");
            case 3: case 4: return QStringLiteral("function");
            case 5: case 10: return QStringLiteral("field");
            case 6: return QStringLiteral("variable");
            case 7: case 8: case 23: return QStringLiteral("class");
            case 9: case 13: return QStringLiteral("module");
            case 14: return QStringLiteral("keyword");
            default: return QStringLiteral("text");
            }
        };
        for (const QJsonValue& row : rows) {
            const QJsonObject item = row.toObject();
            QString label = item.value("label").toString();
            if (label.isEmpty()) continue;
            const QString detail = item.value("detail").toString();
            const QString insertion = item.value("insertText").toString();
            items.push_back({label, kindName(item.value("kind").toInt()), detail, {}, insertion});
        }

        // Merge the built-in index with language-server results. A server can
        // return an empty or partial list for an incomplete/broken environment.
        const QTextCursor cursor = textCursor();
        const QString line = cursor.block().text();
        int start = cursor.positionInBlock();
        while (start > 0 && (line[start - 1].isLetterOrNumber() || line[start - 1] == '_' || line[start - 1] == '$')) --start;
        if (line.mid(start, cursor.positionInBlock() - start) != m_lspPrefix) continue;

        QVector<CodeSymbol> fallback;
        if (m_lspMemberContext) {
            QString op;
            if (start >= 1 && line[start - 1] == '.') op = ".";
            else if (start >= 2 && line.mid(start - 2, 2) == "->") op = "->";
            else if (start >= 2 && line.mid(start - 2, 2) == "::") op = "::";
            const int opColumn = start - op.size();
            const QString expr = expressionBefore(line, opColumn);
            if (!op.isEmpty() && !expr.isEmpty())
                fallback = m_intel.memberCompletions(expr, cursor.block().position() + opColumn);
        } else {
            fallback = m_intel.generalCompletions();
        }
        QSet<QString> seen;
        for (const CodeSymbol& item : items) seen.insert(item.name.toCaseFolded());
        for (const CodeSymbol& item : fallback) {
            const QString key = item.name.toCaseFolded();
            if (item.name.isEmpty() || seen.contains(key)) continue;
            items.push_back(item);
            seen.insert(key);
        }
        showCompletionItems(items, m_lspPrefix, m_lspManual, m_lspMemberContext);
    }
}

void CodeEditor::showCompletionItems(const QVector<CodeSymbol>& sourceItems, const QString& prefix, bool manual, bool memberContext) {
    QVector<CodeSymbol> items = sourceItems;
    const QString line = textCursor().block().text();
    const int start = textCursor().positionInBlock() - prefix.size();
    static const QRegularExpression typeDeclaration("\\b(class|struct|interface|enum)\\s+[A-Za-z_]*$");
    const bool namingType = typeDeclaration.match(line.left(qMax(0, start))).hasMatch();
    if (namingType) {
        static const QSet<QString> libraryTypes{"string", "vector", "map", "unordered_map", "set", "pair", "ifstream", "ofstream",
            "String", "System", "PrintStream", "Math", "Scanner", "StringBuilder", "ArrayList", "List", "HashMap", "Map", "HashSet", "Integer"};
        items.erase(std::remove_if(items.begin(), items.end(), [](const CodeSymbol& symbol) {
            return symbol.kind != "class" || libraryTypes.contains(symbol.name);
        }), items.end());
    }
    m_model->clear();
    int count = 0;
    for (const CodeSymbol& symbol : items) {
        if (symbol.name.isEmpty() || (symbol.kind == "text" && symbol.name == prefix)) continue;
        auto* item = new QStandardItem(symbol.name);
        item->setData(symbol.kind, KindRole);
        item->setData(symbol.detail, DetailRole);
        item->setData(symbol.insertText, InsertTextRole);
        m_model->appendRow(item);
        if (++count > 2000) break;
    }
    if (count == 0) { hideCompletion(); return; }
    m_completer->setCompletionPrefix(prefix);
    const int matches = m_completer->completionCount();
    if (matches == 0 || (!manual && !memberContext && matches == 1 && m_completer->currentCompletion() == prefix)) {
        hideCompletion();
        return;
    }
    QAbstractItemView* popup = m_completer->popup();
    popup->setFont(font());
    popup->setCurrentIndex(m_completer->completionModel()->index(0, 0));
    QRect rect = cursorRect();
    rect.translate(viewportMargins().left(), 4);
    rect.setWidth(qBound(360, popup->sizeHintForColumn(0) + 260, 640));
    m_completer->complete(rect);
}

void CodeEditor::triggerCompletion(bool manual) {
    const QTextCursor cursor = textCursor();
    const QString line = cursor.block().text();
    const int col = cursor.positionInBlock();
    int start = col;
    while (start > 0 && (line[start - 1].isLetterOrNumber() || line[start - 1] == '_' || line[start - 1] == '$')) --start;
    const QString prefix = line.mid(start, col - start);

    const CodeIntel::Lang lang = m_intel.lang();
    const bool html = lang == CodeIntel::Lang::Html;
    const bool css = lang == CodeIntel::Lang::Css;
    const bool markup = html || css;

    QString op;
    if (start >= 1 && line[start - 1] == '.') op = ".";
    else if (start >= 1 && line[start - 1] == '#') op = "#";
    else if (start >= 2 && line.mid(start - 2, 2) == "->") op = "->";
    else if (start >= 2 && line.mid(start - 2, 2) == "::") op = "::";
    const QString before = line.left(col);
    const bool htmlClassValue = html && QRegularExpression("\\bclass\\s*=\\s*['\"][^'\"]*$", QRegularExpression::CaseInsensitiveOption).match(before).hasMatch();
    const bool htmlIdValue = html && QRegularExpression("\\bid\\s*=\\s*['\"][^'\"]*$", QRegularExpression::CaseInsensitiveOption).match(before).hasMatch();
    const bool markupComment = (html && before.lastIndexOf("<!--") > before.lastIndexOf("-->")) ||
                               (css && before.lastIndexOf("/*") > before.lastIndexOf("*/"));
    if (markupComment || (inCommentOrString(line.left(start)) && !htmlClassValue && !htmlIdValue)) { hideCompletion(); return; }
    if (!prefix.isEmpty() && prefix.front().isDigit()) { hideCompletion(); return; }
    // Do not query an old project/package index while the debounced reindex is
    // still running. The timer will reopen suggestions as soon as the fresh
    // index is ready.
    if (!manual && m_intel.isStale()) { hideCompletion(); return; }
    // Manual completion refreshes package and dependency indexes immediately;
    // automatic typing uses the debounced reindex timer above.
    if (manual && m_intel.isStale()) {
        // Never index on the UI thread; open the popup as soon as the background index lands.
        m_reindex->stop();
        m_completionAfterIndex = true;
        m_manualAfterIndex = true;
        if (m_indexRunning) m_reindex->start(0);
        else startReindex();
        return;
    }

    if (markup) {
        const QString suffix = QFileInfo(m_filePath).suffix().toLower();
        const bool markupLsp = QStringList{"html", "htm", "xhtml", "css", "scss", "less"}.contains(suffix);
        if (markupLsp) {
            m_lspPrefix = prefix;
            m_lspManual = manual;
            m_lspMemberContext = false;
            if (!m_languageServer) startLanguageServer();
            requestLanguageServerCompletion();
        }
        QVector<CodeSymbol> items;
        QString context;
        if (html) {
            const int openTag = before.lastIndexOf('<');
            const int closeTag = before.lastIndexOf('>');
            const bool insideTag = openTag > closeTag;
            if (htmlClassValue) context = "class";
            else if (htmlIdValue) context = "id";
            else if (insideTag && QRegularExpression("<\\s*[A-Za-z][\\w:-]*\\s+[^>]*$").match(before).hasMatch()) context = "attribute";
            else if (insideTag && QRegularExpression("<\\s*/?\\s*[A-Za-z_][\\w:-]*$").match(before).hasMatch()) context = "tag";
        } else {
            const int lastOpen = before.lastIndexOf('{');
            const int lastClose = before.lastIndexOf('}');
            const int lastColon = before.lastIndexOf(':');
            const int lastSemi = before.lastIndexOf(';');
            const bool inRule = lastOpen > lastClose;
            if (op == ".") context = "class";
            else if (op == "#") context = "id";
            else if (inRule && lastColon > lastSemi && lastColon > lastOpen) context = "value";
            else if (inRule) context = "property";
        }

        if (context == "class" || context == "id") {
            items = m_intel.generalCompletions();
            const QString expected = context;
            items.erase(std::remove_if(items.begin(), items.end(), [&](const CodeSymbol& s) { return s.kind != expected; }), items.end());
        } else if (context == "tag" || context == "attribute" || context == "property" || context == "value") {
            items = m_intel.generalCompletions();
            const QString expected = context;
            items.erase(std::remove_if(items.begin(), items.end(), [&](const CodeSymbol& s) { return s.kind != expected; }), items.end());
        } else {
            items = m_intel.snippetCompletions();
        }
        const bool matchingContext = !context.isEmpty();
        if (!manual && !matchingContext && prefix.size() < 2) { hideCompletion(); return; }
        showCompletionItems(items, prefix, manual, matchingContext || op == "." || op == "#");
        return;
    }

    const QString suffix = QFileInfo(m_filePath).suffix().toLower();
    const bool hasLspProvider = QStringList{"c", "h", "cc", "cpp", "cxx", "hpp", "hh", "hxx", "py", "pyw", "pyi",
        "js", "jsx", "mjs", "cjs", "ts", "tsx", "rs", "go", "html", "htm", "xhtml", "css", "scss", "less", "json", "jsonc"}.contains(suffix);
    if (hasLspProvider) {
        m_lspPrefix = prefix;
        m_lspManual = manual;
        m_lspMemberContext = start >= 1 && line[start - 1] == '.';
        if (start >= 2 && (line.mid(start - 2, 2) == "->" || line.mid(start - 2, 2) == "::")) m_lspMemberContext = true;
        if (!m_languageServer) startLanguageServer();
        requestLanguageServerCompletion();
    } else if (lang == CodeIntel::Lang::Unknown) {
        QVector<CodeSymbol> items = m_intel.generalCompletions();
        showCompletionItems(items, prefix, manual, !op.isEmpty());
        return;
    }

    QVector<CodeSymbol> items;
    if (!op.isEmpty()) {
        const int opColumn = start - op.size();
        const QString expr = expressionBefore(line, opColumn);
        if (expr.isEmpty() || expr.front().isDigit()) { hideCompletion(); return; }
        items = m_intel.memberCompletions(expr, cursor.block().position() + opColumn);
    } else {
        if (!manual && prefix.size() < 2) { hideCompletion(); return; }
        items = m_intel.generalCompletions();
    }

    showCompletionItems(items, prefix, manual, !op.isEmpty());
}

void CodeEditor::requestDefinition() {
    if (!m_lspReady) {
        m_lspPendingDefinition = true;
        if (!m_languageServer) startLanguageServer();
        return;
    }
    const QTextCursor cursor = textCursor();
    const int id = m_lspNextId++;
    m_lspDefinitionId = id;
    const QJsonObject document{{"uri", QUrl::fromLocalFile(m_filePath).toString()}};
    const QJsonObject position{{"line", cursor.blockNumber()}, {"character", cursor.positionInBlock()}};
    sendLspMessage({{"jsonrpc", "2.0"}, {"id", id}, {"method", "textDocument/definition"},
        {"params", QJsonObject{{"textDocument", document}, {"position", position}}}});
}

void CodeEditor::requestFormatting() {
    if (!m_lspReady) {
        m_lspPendingFormatting = true;
        if (!m_languageServer) startLanguageServer();
        return;
    }
    const int id = m_lspNextId++;
    m_lspFormattingId = id;
    const QJsonObject document{{"uri", QUrl::fromLocalFile(m_filePath).toString()}};
    const QJsonObject options{{"tabSize", 4}, {"insertSpaces", true}};
    sendLspMessage({{"jsonrpc", "2.0"}, {"id", id}, {"method", "textDocument/formatting"},
        {"params", QJsonObject{{"textDocument", document}, {"options", options}}}});
}

void CodeEditor::requestRename() {
    if (!m_lspReady) {
        m_lspPendingRename = true;
        if (!m_languageServer) startLanguageServer();
        return;
    }
    QTextCursor cursor = textCursor();
    if (!cursor.hasSelection()) cursor.select(QTextCursor::WordUnderCursor);
    if (cursor.selectedText().isEmpty()) return;
    bool accepted = false;
    const QString replacement = QInputDialog::getText(this, "Rename symbol", "New name:", QLineEdit::Normal,
        cursor.selectedText(), &accepted).trimmed();
    if (!accepted || replacement.isEmpty()) return;
    const int id = m_lspNextId++;
    m_lspRenameId = id;
    const QJsonObject document{{"uri", QUrl::fromLocalFile(m_filePath).toString()}};
    const QJsonObject position{{"line", textCursor().blockNumber()}, {"character", textCursor().positionInBlock()}};
    sendLspMessage({{"jsonrpc", "2.0"}, {"id", id}, {"method", "textDocument/rename"},
        {"params", QJsonObject{{"textDocument", document}, {"position", position}, {"newName", replacement}}}});
}

void CodeEditor::insertCompletion(const QModelIndex& index) {
    const QString name = index.data(Qt::DisplayRole).toString();
    const QString kind = index.data(KindRole).toString();
    const QString detail = index.data(DetailRole).toString();
    const QString insertText = index.data(InsertTextRole).toString();
    QTextCursor tc = textCursor();
    tc.beginEditBlock();
    tc.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, m_completer->completionPrefix().size());
    if (!insertText.isEmpty()) {
        QString expanded = insertText;
        int cursorOffset = expanded.indexOf("$1");
        if (cursorOffset < 0) cursorOffset = expanded.indexOf("$0");
        if (cursorOffset < 0) cursorOffset = expanded.size();
        expanded.remove(QRegularExpression("\\$[0-9]"));
        // Account for placeholder markers removed before the selected caret.
        const QString beforeCaret = insertText.left(cursorOffset).remove(QRegularExpression("\\$[0-9]"));
        tc.insertText(expanded);
        tc.setPosition(tc.position() - expanded.size() + beforeCaret.size());
        tc.endEditBlock();
        setTextCursor(tc);
        hideCompletion();
        return;
    }
    tc.insertText(name);
    if ((kind == "method" || kind == "function") && charAt(tc.position()) != '(') {
        const bool hasParams = !detail.contains(name + "()");
        tc.insertText("()");
        if (hasParams) tc.movePosition(QTextCursor::Left);  // cursor lands inside (…) ready for arguments
    }
    tc.endEditBlock();
    setTextCursor(tc);
    hideCompletion();
}
