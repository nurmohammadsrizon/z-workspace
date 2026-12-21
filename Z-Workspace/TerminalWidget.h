#pragma once

#include <QByteArray>
#include <QHash>
#include <QStringList>
#include <QTextCharFormat>
#include <QVector>
#include <QWidget>

class QPlainTextEdit;
class QEvent;
class QTimer;
class QSocketNotifier;
class QProcess;

class TerminalWidget : public QWidget
{
    Q_OBJECT
public:
    explicit TerminalWidget(QWidget *parent = nullptr);
    ~TerminalWidget() override;
    QString workingDirectory() const;
    void focusInput();
    // Types and runs a command as if the user had entered it. If the shell is still
    // starting or busy, the command waits and runs as soon as the next prompt appears.
    void runCommand(const QString &command);

signals:
    void outputProduced();
    void cwdChanged(const QString &cwd);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void startShell();
    void submitCommand();
    void readOutput();
    void flushOutput();
    void processFinished(int exitCode);

private:
    struct Segment { QString text; QTextCharFormat format; };

    // Output rendering
    void appendFormatted(const QVector<Segment> &segments);
    void appendText(const QString &text, const QTextCharFormat &format);
    void appendPlain(const QString &text);
    void parseAnsi(const QString &text, QVector<Segment> &out);
    void applySgr(const QString &params);
    void emitText(const QString &text, QVector<Segment> &out);
    void handleOsc(const QString &payload);

    // Prompt + input
    void appendPrompt();
    void renderInput();
    void removeRenderedInput();
    QVector<Segment> highlightCommand(const QString &line);
    bool commandExists(const QString &name);
    void replaceInput(const QString &text);
    void recallHistory(int direction);
    void completeInput();
    void clearTerminal();
    void scrollToBottom(bool force);
    void writeToShell(const QByteArray &data);
    void updateWindowSize();
    bool shellRunning() const;
    bool sendRawKey(class QKeyEvent *key);  // while a program runs, keys go straight to it
#ifdef Q_OS_WIN
    void inspectUvicornReloadOutput(const QByteArray &bytes);
    void closeUvicornWorkerHandle();
#endif

    QTextCharFormat baseFormat() const;
    QTextCharFormat colorFormat(const QColor &color, bool bold = false) const;

#ifdef Q_OS_WIN
    QProcess* m_shellProcess = nullptr;
    int m_pid = -1;
    QByteArray m_uvicornOutputLine;
    quintptr m_uvicornWorkerHandle = 0;
    quint64 m_uvicornWorkerGeneration = 0;
#else
    int m_master = -1;        // Linux pseudo-terminal master
    int m_pid = -1;
    QSocketNotifier *m_notifier = nullptr;
#endif
    bool m_fullscreenNotice = false;
    QPlainTextEdit *m_output = nullptr;
    QTimer *m_flushTimer = nullptr;
    QByteArray m_pending;     // raw bytes waiting to be painted
    QString m_escapeCarry;    // incomplete escape sequence from the last chunk
    QTextCharFormat m_ansi;   // current SGR state
    bool m_ansiActive = false;

    QString m_cwd;
    QString m_shellPath;
    int m_lastStatus = 0;
    QString m_currentInput;
    QString m_lastTabInput;
    int m_tabPressCount = 0;
    int m_renderedInputLength = 0;
    bool m_promptShown = false;
    QVector<QString> m_history;
    int m_historyIndex = -1;
    QHash<QString, bool> m_commandCache;
    bool m_started = false;
    bool m_waitingForPrompt = false;
    QStringList m_queuedCommands;
    void dispatchCommand(const QString &command);
    void drainQueuedCommands();
};
