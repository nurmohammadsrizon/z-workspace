#pragma once

#include "CodeIntel.h"

#include <QFutureWatcher>
#include <QPlainTextEdit>
#include <QUrl>

class QCompleter;
class QStandardItemModel;
class QTimer;
class QModelIndex;
class QProcess;
class QJsonObject;
class CodeEditorHighlighter;

class QPaintEvent;
class QResizeEvent;
class QKeyEvent;

// Neon code editor: line numbers, current-line glow, smart TAB / indentation,
// auto-closing brackets and quotes, bracket matching, comment toggle and line tools.
class CodeEditor : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit CodeEditor(QWidget* parent = nullptr);

    void setIndentUnit(const QString& unit) { m_indent = unit; }
    QString indentUnit() const { return m_indent; }
    void setCommentToken(const QString& token) { m_comment = token; }

    // Picks indentation width and comment token from the file suffix.
    void configureForSuffix(const QString& suffix);
    // Enables code suggestions (members after "." / "->" / "::", functions, classes, keywords).
    void setFilePath(const QString& path);
    // Very large files skip syntax highlighting so they open and scroll instantly.
    void setHighlightingEnabled(bool enabled);

    void zoomBy(int steps);
    void resetZoom();

    int gutterWidth() const;
    void paintGutter(QPaintEvent* event);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

signals:
    void focusLost();
    void zoomChanged(int percent);
    void openLocationRequested(const QString& path, int line, int character);
    void urlsDropped(const QList<QUrl>& urls);  // files or folders dragged in from the OS

private:
    void editKey(QKeyEvent* event);
    void triggerCompletion(bool manual);
    void insertCompletion(const QModelIndex& index);
    void hideCompletion();
    QString expressionBefore(const QString& line, int opColumn) const;
    bool inCommentOrString(const QString& lineBefore) const;
    void layoutGutter();
    void updateGutterWidth();
    void updateGutter(const QRect& rect, int dy);
    void refreshExtraSelections();
    void startLanguageServer();
    void sendLspMessage(const QJsonObject& message);
    void readLanguageServerOutput();
    void requestLanguageServerCompletion();
    void showCompletionItems(const QVector<CodeSymbol>& items, const QString& prefix, bool manual, bool memberContext);
    void requestDefinition();
    void requestFormatting();
    void requestRename();
    void startReindex();
    void finishReindex();
    void flushLspChange();

    bool handleTab(bool backwards);
    bool handleReturn();
    bool handleBackspace();
    bool handleOpening(QChar open, QChar close);
    bool handleClosing(QChar close);
    bool handleQuote(QChar quote);
    bool handleHtmlTagClose();
    void toggleComment();
    void duplicateLine();
    void moveLines(int direction);

    QString leadingWhitespace(const QString& text) const;
    QChar charAt(int position) const;

    QWidget* m_gutter = nullptr;
    QString m_indent = QStringLiteral("    ");
    QString m_comment = QStringLiteral("//");
    CodeIntel m_intel;
    CodeEditorHighlighter* m_highlighter = nullptr;
    QCompleter* m_completer = nullptr;
    QStandardItemModel* m_model = nullptr;
    QTimer* m_reindex = nullptr;
    QFutureWatcher<CodeIntel>* m_indexWatcher = nullptr;
    QTimer* m_lspChangeTimer = nullptr;
    quint64 m_textRevision = 0;
    quint64 m_indexedRevision = 0;
    bool m_indexRunning = false;
    bool m_completionAfterIndex = false;
    bool m_manualAfterIndex = false;
    bool m_lspChangePending = false;
    static constexpr int kReindexDelayMs = 450;
    static constexpr int kLspChangeDelayMs = 150;
    QProcess* m_languageServer = nullptr;
    QByteArray m_lspBuffer;
    QString m_filePath;
    int m_lspNextId = 2;
    int m_lspCompletionId = 0;
    int m_lspDefinitionId = 0;
    int m_lspFormattingId = 0;
    int m_lspRenameId = 0;
    int m_lspVersion = 1;
    bool m_lspReady = false;
    bool m_lspPendingCompletion = false;
    bool m_lspPendingDefinition = false;
    bool m_lspPendingFormatting = false;
    bool m_lspPendingRename = false;
    QString m_lspPrefix;
    bool m_lspManual = false;
    bool m_lspMemberContext = false;
    struct Diagnostic { int start = 0; int end = 0; int severity = 1; QString message; };
    QVector<Diagnostic> m_diagnostics;
    qreal m_baseFontSize = 0;
};
