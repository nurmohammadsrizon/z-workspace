#include "TerminalWidget.h"
#include "Theme.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QKeyEvent>
#include <QKeySequence>
#include <QPlainTextEdit>
#include <QProcess>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSet>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#ifndef Q_OS_WIN
#include <QSocketNotifier>
#else
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <cerrno>
#ifndef Q_OS_WIN
#include <csignal>
#include <fcntl.h>
#include <pty.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {
// Neon versions of the 16 classic terminal colors.
const QColor kAnsi[16] = {
    QColor("#1b2235"), QColor("#ff2a6d"), QColor("#39ff14"), QColor("#f9f871"),
    QColor("#3d8bff"), QColor("#ff2bd6"), QColor("#00f0ff"), QColor("#c9f7ff"),
    QColor("#5c6b86"), QColor("#ff5c8a"), QColor("#7dff6a"), QColor("#fffaa0"),
    QColor("#6fb0ff"), QColor("#ff7be8"), QColor("#7ff8ff"), QColor("#ffffff"),
};

QColor xterm256(int n) {
    if (n < 16) return kAnsi[qBound(0, n, 15)];
    if (n < 232) {
        n -= 16;
        auto level = [](int v) { return v == 0 ? 0 : 55 + v * 40; };
        return QColor(level(n / 36), level((n / 6) % 6), level(n % 6));
    }
    const int g = 8 + (n - 232) * 10;
    return QColor(g, g, g);
}

// Bytes at the end of `data` that start a UTF-8 character that has not fully arrived yet.
int incompleteUtf8Tail(const QByteArray &data) {
    for (int i = 1; i <= 3 && i <= data.size(); ++i) {
        const uchar b = uchar(data[data.size() - i]);
        if ((b & 0xC0) == 0x80) continue;          // continuation byte, keep looking back
        if ((b & 0x80) == 0) return 0;             // plain ASCII: complete
        const int need = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : 2;
        return i < need ? i : 0;
    }
    return 0;
}

const QSet<QString> &shellBuiltins() {
    static const QSet<QString> set{
        "cd", "echo", "export", "alias", "unalias", "source", ".", "exit", "history", "pwd", "type", "set", "unset",
        "read", "eval", "exec", "jobs", "fg", "bg", "kill", "test", "[", "[[", "true", "false", "printf", "let",
        "local", "declare", "wait", "umask", "ulimit", "shopt", "trap", "return", "break", "continue", "if", "then",
        "else", "elif", "fi", "for", "do", "done", "while", "until", "case", "esac", "function", "time", "clear",
        "Get-ChildItem", "Set-Location", "Get-Location", "Write-Output", "Get-Command", "Clear-Host", "Get-Process", "Get-Content",
        "Select-String", "Where-Object", "ForEach-Object", "Start-Process", "Stop-Process", "Get-Help", "Get-Service",
        "cls", "zcode", "zcode-help", "hash", "command", "builtin", "disown", "pushd", "popd", "dirs", "!", "{", "}"};
    return set;
}

// Shell setup, sent once. The prompt is drawn by Z Code; bash only reports "status;cwd"
// through a private OSC escape after every command, which the parser below strips out.
const char *kShellInit =
    "if [ -r ~/.bashrc ]; then . ~/.bashrc >/dev/null 2>&1; fi; "
    "export PS1='' PS2='' TERM=xterm-256color CLICOLOR=1 CLICOLOR_FORCE=1 PAGER=cat GIT_PAGER=cat MANPAGER=cat "
    "SYSTEMD_PAGER=cat "
    "GCC_COLORS='error=01;31:warning=01;33:note=01;36:caret=01;32:locus=01:quote=01'; "
    "eval \"$(dircolors -b 2>/dev/null)\"; "
    "alias ls='ls --color=always' ll='ls -alh --color=always' la='ls -A --color=always' "
    "grep='grep --color=always' egrep='egrep --color=always' fgrep='fgrep --color=always' "
    "diff='diff --color=always' ip='ip -color=always'; "
    // Echo is off at the prompt (Z Code draws the typed command itself) and switched back on
    // right before a command runs, so programs asking "Yes/No", passwords etc. behave normally.
    "PS0='$(stty echo 2>/dev/null)'; "
    "PROMPT_COMMAND='__ns=$?; stty -echo 2>/dev/null; printf \"\\033]7777;%s;%s\\007\" \"$__ns\" \"$PWD\"; printf \"\\033]7778;%s\\007\" \"$PATH\"'\n";
} // namespace

TerminalWidget::TerminalWidget(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(0);

    m_output = new QPlainTextEdit(this);
    m_output->setReadOnly(true);
    // Keyboard-selectable read-only text still shows a blinking caret.
    m_output->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_output->setCursorWidth(8);
    m_output->setMaximumBlockCount(5000);
    m_output->setUndoRedoEnabled(false);  // the undo stack grew with every printed line: a big source of lag
    m_output->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_output->setStyleSheet(
        // Opaque background: typing no longer repaints the animated backdrop under the terminal.
        "QPlainTextEdit { background: #030816; color: #c9f7ff;"
        " border: 1px solid rgba(0,240,255,125); padding: 10px;"
        " selection-background-color: rgba(255,42,109,140); selection-color: white; }"
        "QScrollBar:vertical { background: rgba(0,0,0,55); width: 7px; }"
        "QScrollBar::handle:vertical { background: rgba(0,240,255,130); min-height: 20px; }");
    QFont mono("Cascadia Code");
    mono.setStyleHint(QFont::Monospace, QFont::PreferAntialias);
    mono.setPointSize(10);
    m_output->setFont(mono);
    layout->addWidget(m_output, 1);
    m_output->installEventFilter(this);
    m_output->setFocusPolicy(Qt::StrongFocus);

    m_ansi = baseFormat();

    // Output is painted in batches (≈60 fps) instead of once per tiny read.
    m_flushTimer = new QTimer(this);
    m_flushTimer->setSingleShot(true);
    m_flushTimer->setInterval(16);
    connect(m_flushTimer, &QTimer::timeout, this, &TerminalWidget::flushOutput);

    const Theme &th = Theme::I();
    appendText("Z CODE TERMINAL", colorFormat(th.primary, true));
#ifdef Q_OS_WIN
    appendText("  //  LOCAL POWERSHELL SESSION  //  F10: FOCUS MODE\n", colorFormat(withAlpha(th.primary, 170)));
#else
    appendText("  //  LOCAL BASH SESSION  //  F10: FOCUS MODE\n", colorFormat(withAlpha(th.primary, 170)));
#endif
    appendText("Type ", baseFormat());
    appendText("zcode help", colorFormat(th.accent, true));
#ifdef Q_OS_WIN
    appendText(" for shortcuts. PowerShell commands use your Windows PATH.\n", baseFormat());
#else
    appendText(" for shortcuts. Colors on: ls, grep, git, diff, gcc.\n", baseFormat());
#endif
    appendText("Ctrl+Tab switches terminals  •  Ctrl+Shift+T opens one  •  Ctrl+Shift+W closes one\n",
               colorFormat(withAlpha(th.secondary, 175)));
}

TerminalWidget::~TerminalWidget()
{
#ifdef Q_OS_WIN
    if (m_shellProcess && m_shellProcess->state() != QProcess::NotRunning) {
        m_shellProcess->terminate();
        if (!m_shellProcess->waitForFinished(500)) {
            m_shellProcess->kill();
            m_shellProcess->waitForFinished(1000);
        }
    }
    closeUvicornWorkerHandle();
#else
    if (m_notifier) m_notifier->setEnabled(false);
    if (m_pid > 0) {
        ::kill(m_pid, SIGHUP);
        for (int i = 0; i < 20 && ::waitpid(m_pid, nullptr, WNOHANG) == 0; ++i) ::usleep(10000);
        if (::waitpid(m_pid, nullptr, WNOHANG) == 0) { ::kill(m_pid, SIGKILL); ::waitpid(m_pid, nullptr, 0); }
    }
    if (m_master >= 0) ::close(m_master);
#endif
}

QString TerminalWidget::workingDirectory() const
{
    return m_cwd.isEmpty() ? QDir::homePath() : m_cwd;
}

void TerminalWidget::focusInput()
{
    if (!m_started) startShell();
    if (m_output) m_output->setFocus(Qt::OtherFocusReason);
}

// ───────────── Formats ─────────────

QTextCharFormat TerminalWidget::baseFormat() const
{
    QTextCharFormat f;
    f.setForeground(QColor("#c9f7ff"));
    return f;
}

QTextCharFormat TerminalWidget::colorFormat(const QColor &color, bool bold) const
{
    QTextCharFormat f;
    f.setForeground(color);
    if (bold) f.setFontWeight(QFont::Bold);
    return f;
}

// ───────────── Shell process ─────────────

void TerminalWidget::startShell()
{
    if (m_started) return;
    m_started = true;
    m_waitingForPrompt = true;

#ifdef Q_OS_WIN
    QString powershell = QStandardPaths::findExecutable("pwsh.exe");
    if (powershell.isEmpty()) powershell = QStandardPaths::findExecutable("powershell.exe");
    if (powershell.isEmpty()) {
        appendText("ERROR: PowerShell was not found. Install PowerShell and restart Z Code.\n", colorFormat(kAnsi[1], true));
        return;
    }
    m_shellProcess = new QProcess(this);
    // Start in the signed-in Windows user's profile folder, independent of the
    // working directory inherited by the application shortcut.
    m_shellProcess->setWorkingDirectory(QDir::homePath());
    m_shellProcess->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        // Keep a real, hidden console attached to this shell. Windows server
        // reloaders (including Uvicorn) use console control events to restart
        // child workers; CREATE_NO_WINDOW prevents those events from working.
        args->flags &= ~DWORD(CREATE_NO_WINDOW);
        args->flags |= CREATE_NEW_CONSOLE;
        args->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
        args->startupInfo->wShowWindow = SW_HIDE;
    });
    m_shellProcess->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_shellProcess, &QProcess::readyReadStandardOutput, this, &TerminalWidget::readOutput);
    connect(m_shellProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus) {
                m_pid = -1;
                m_waitingForPrompt = false;
#ifdef Q_OS_WIN
                ++m_uvicornWorkerGeneration;
                closeUvicornWorkerHandle();
                m_uvicornOutputLine.clear();
#endif
                flushOutput();
                processFinished(code);
            });
    m_shellProcess->start(powershell, {"-NoLogo", "-NoExit"});
    if (!m_shellProcess->waitForStarted(3000)) {
        appendText("ERROR: Could not start PowerShell.\n", colorFormat(kAnsi[1], true));
        return;
    }
    m_pid = 1;
    const QByteArray promptSetup =
        "[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false); $OutputEncoding = [Console]::OutputEncoding; "
        "function global:ll { Get-ChildItem -Force }; function global:la { Get-ChildItem -Force }; "
        "function global:prompt { $code = if ($?) { 0 } else { 1 }; "
        "$cwd = (Get-Location).Path; "
        "[Console]::Write([char]27 + ']7777;' + $code + ';' + $cwd + [char]7); "
        "[Console]::Write([char]27 + ']7778;' + $env:PATH + [char]7); return '' }\n";
    writeToShell(promptSetup);
    m_output->setFocus();
    return;
#else
    // Everything the child needs is prepared before fork().
    const QByteArray home = QDir::homePath().toLocal8Bit();
    struct winsize ws {};
    ws.ws_col = 100;
    ws.ws_row = 30;
    const pid_t pid = ::forkpty(&m_master, nullptr, nullptr, &ws);
    if (pid < 0) {
        appendText("ERROR: Could not open a pseudo-terminal.\n", colorFormat(kAnsi[1], true));
        return;
    }
    if (pid == 0) {  // child: become bash on the new TTY
        ::setenv("PS1", "", 1);
        ::setenv("TERM", "xterm-256color", 1);
        if (::chdir(home.constData()) != 0) {}
        ::execl("/bin/bash", "bash", "--noprofile", "--norc", "--noediting", "-i", static_cast<char *>(nullptr));
        ::_exit(127);
    }
    m_pid = pid;
    ::fcntl(m_master, F_SETFL, ::fcntl(m_master, F_GETFL) | O_NONBLOCK);

    // No echo while the setup line is read; the prompt hook keeps it that way afterwards.
    struct termios tio {};
    if (::tcgetattr(m_master, &tio) == 0) {
        tio.c_lflag &= ~tcflag_t(ECHO);
        ::tcsetattr(m_master, TCSANOW, &tio);
    }

    m_notifier = new QSocketNotifier(m_master, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &TerminalWidget::readOutput);
    writeToShell(kShellInit);
    updateWindowSize();
    m_output->setFocus();
#endif
}

void TerminalWidget::writeToShell(const QByteArray &data)
{
#ifdef Q_OS_WIN
    if (m_shellProcess && m_shellProcess->state() == QProcess::Running) m_shellProcess->write(data);
#else
    if (m_master < 0) return;
    const char *p = data.constData();
    qsizetype left = data.size();
    int spins = 0;
    while (left > 0 && spins < 200) {
        const ssize_t n = ::write(m_master, p, size_t(left));
        if (n > 0) { p += n; left -= n; continue; }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) { ::usleep(1000); ++spins; continue; }
        break;
    }
#endif
}

void TerminalWidget::updateWindowSize()
{
#ifdef Q_OS_WIN
    return; // PowerShell runs through redirected pipes rather than a POSIX TTY.
#else
    if (m_master < 0) return;
    const QFontMetrics fm(m_output->font());
    struct winsize ws {};
    ws.ws_col = ushort(qMax(20, (m_output->viewport()->width() - 8) / qMax(1, fm.horizontalAdvance('M'))));
    ws.ws_row = ushort(qMax(5, m_output->viewport()->height() / qMax(1, fm.lineSpacing())));
    ::ioctl(m_master, TIOCSWINSZ, &ws);
#endif
}

bool TerminalWidget::shellRunning() const
{
#ifdef Q_OS_WIN
    return m_shellProcess && m_shellProcess->state() != QProcess::NotRunning;
#else
    return m_pid > 0;
#endif
}

void TerminalWidget::submitCommand()
{
    const QString command = m_currentInput;
    const QString trimmed = command.trimmed();
    m_currentInput.clear();
    m_renderedInputLength = 0;  // the typed command stays on screen, already colored
    m_historyIndex = -1;
    appendPlain("\n");

    if (m_waitingForPrompt) {  // the shell is still busy: hand the line to it
        writeToShell(command.toUtf8() + "\r");
        return;
    }
    if (trimmed.isEmpty()) { appendPrompt(); return; }

    if (m_history.isEmpty() || m_history.last() != command) m_history.push_back(command);
    while (m_history.size() > 500) m_history.removeFirst();

    if (trimmed == "clear" || trimmed == "cls") {
        clearTerminal();
        emit outputProduced();
        return;
    }
    if (trimmed == "zcode help" || trimmed == "zcode-help") {
        const Theme &th = Theme::I();
        appendText("Z CODE COMMAND GUIDE\n", colorFormat(th.primary, true));
        QStringList rows{
            "clear / Ctrl+L|Clear the terminal display",
            "Up / Down|Browse command history",
            "Ctrl+C|Copy selection, or stop the running command",
            "Ctrl+V|Paste a single line",
            "Ctrl+Tab|Switch to the next terminal",
            "Ctrl+Shift+Tab|Switch to the previous terminal",
            "Ctrl+Shift+T|Open a new terminal",
            "Ctrl+Shift+W|Close the current terminal",
            "F10|Toggle full-screen dashboard",
            "Yes/No prompts|Just type the answer and press Enter",
            "Ctrl+D|Send end-of-input to the running program",
        };
#ifdef Q_OS_WIN
        rows << "Get-ChildItem|List files in the current directory"
             << "Set-Location <path>|Change the current directory"
             << "Get-Help <command>|Show PowerShell command help"
             << "ll / la|List all files in the current directory";
#else
        rows << "sudo <command>|Works normally; the password stays hidden"
             << "ll / la|Colored long / all file listings";
#endif
        for (const QString &row : rows) {
            const auto parts = row.split('|');
            appendText("  " + parts[0].leftJustified(18), colorFormat(th.accent, true));
            appendText(parts[1] + "\n", baseFormat());
        }
        appendPrompt();
        return;
    }
    if (!shellRunning()) {
        appendText("Shell is not running. Restart the application to open a new session.\n", colorFormat(kAnsi[1], true));
        return;
    }
    m_waitingForPrompt = true;
    m_promptShown = false;
    m_fullscreenNotice = false;
#ifdef Q_OS_WIN
    writeToShell(command.toUtf8() + "\r\n");
#else
    writeToShell(command.toUtf8() + "\n");
#endif
    emit outputProduced();
}

void TerminalWidget::readOutput()
{
#ifdef Q_OS_WIN
    if (!m_shellProcess) return;
    const QByteArray chunk = m_shellProcess->readAllStandardOutput();
    inspectUvicornReloadOutput(chunk);
    m_pending += chunk;
    if (!m_flushTimer->isActive()) m_flushTimer->start();
#else
    char buffer[16384];
    for (;;) {
        const ssize_t n = ::read(m_master, buffer, sizeof buffer);
        if (n > 0) { m_pending.append(buffer, int(n)); continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) break;
        // EOF / EIO: bash has exited.
        m_notifier->setEnabled(false);
        int status = 0;
        int code = 0;
        if (m_pid > 0 && ::waitpid(m_pid, &status, 0) > 0) code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        m_pid = -1;
        flushOutput();
        processFinished(code);
        return;
    }
    if (!m_flushTimer->isActive()) m_flushTimer->start();
#endif
}

#ifdef Q_OS_WIN
void TerminalWidget::closeUvicornWorkerHandle()
{
    if (!m_uvicornWorkerHandle) return;
    CloseHandle(reinterpret_cast<HANDLE>(m_uvicornWorkerHandle));
    m_uvicornWorkerHandle = 0;
}

void TerminalWidget::inspectUvicornReloadOutput(const QByteArray &bytes)
{
    if (bytes.isEmpty()) return;
    m_uvicornOutputLine += bytes;

    static const QRegularExpression ansi(QStringLiteral("\x1b\\[[0-?]*[ -/]*[@-~]"));
    static const QRegularExpression workerLine(
        QStringLiteral("Started server process\\s+\\[(\\d+)\\]"),
        QRegularExpression::CaseInsensitiveOption);

    int newline = -1;
    while ((newline = m_uvicornOutputLine.indexOf('\n')) >= 0) {
        const QString line = QString::fromUtf8(m_uvicornOutputLine.left(newline)).remove(ansi);
        m_uvicornOutputLine.remove(0, newline + 1);

        const QRegularExpressionMatch workerMatch = workerLine.match(line);
        if (workerMatch.hasMatch()) {
            ++m_uvicornWorkerGeneration;
            closeUvicornWorkerHandle();
            bool ok = false;
            const DWORD pid = DWORD(workerMatch.captured(1).toULongLong(&ok));
            if (ok && pid != GetCurrentProcessId()) {
                const HANDLE worker = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
                m_uvicornWorkerHandle = reinterpret_cast<quintptr>(worker);
            }
            continue;
        }

        if (!line.contains(QStringLiteral("Reloading..."), Qt::CaseInsensitive) ||
            !m_uvicornWorkerHandle) {
            continue;
        }

        // Uvicorn's Windows reloader signals its worker through console events.
        // This shell is pipe-backed, so Windows may leave that worker running.
        // Give the normal signal a moment to work, then terminate only the
        // worker PID Uvicorn logged so its reloader's join() can continue.
        const quint64 generation = m_uvicornWorkerGeneration;
        const quintptr workerHandle = m_uvicornWorkerHandle;
        QTimer::singleShot(1500, this, [this, generation, workerHandle] {
            if (generation != m_uvicornWorkerGeneration ||
                workerHandle != m_uvicornWorkerHandle) {
                return;
            }
            const HANDLE worker = reinterpret_cast<HANDLE>(workerHandle);
            if (WaitForSingleObject(worker, 0) == WAIT_TIMEOUT)
                TerminateProcess(worker, ERROR_PROCESS_ABORTED);
        });
    }

    if (m_uvicornOutputLine.size() > 64 * 1024)
        m_uvicornOutputLine = m_uvicornOutputLine.right(8192);
}
#endif

void TerminalWidget::flushOutput()
{
    if (m_pending.isEmpty()) return;
    const int keep = incompleteUtf8Tail(m_pending);
    const QByteArray chunk = m_pending.left(m_pending.size() - keep);
    m_pending = m_pending.right(keep);

    QString text = QString::fromUtf8(chunk);
    static const QRegularExpression noise(
        "bash: (cannot set terminal process group[^\\n]*|no job control in this shell)\\n?|^bash-[0-9.]+[#$] ");
    text.remove(noise);

    QScrollBar *bar = m_output->verticalScrollBar();
    const bool atBottom = bar->value() >= bar->maximum() - 4;

    removeRenderedInput();
    QVector<Segment> segments;
    parseAnsi(text, segments);
    appendFormatted(segments);
    renderInput();

    scrollToBottom(atBottom);
    emit outputProduced();
}

void TerminalWidget::processFinished(int exitCode)
{
    appendText(QString("\n[ shell ended: code %1 — restart Z Code for a new session ]\n").arg(exitCode),
               colorFormat(kAnsi[1], true));
}

// ───────────── ANSI parsing ─────────────

void TerminalWidget::parseAnsi(const QString &input, QVector<Segment> &out)
{
    const QString text = m_escapeCarry + input;
    m_escapeCarry.clear();
    QString plain;
    int i = 0;
    const int n = text.size();
    while (i < n) {
        const QChar ch = text[i];
        if (ch == QChar(0x1b)) {
            if (i + 1 >= n) { m_escapeCarry = text.mid(i); break; }
            const QChar kind = text[i + 1];
            if (kind == '[') {  // CSI: ESC [ params final
                int j = i + 2;
                while (j < n && !(text[j].unicode() >= 0x40 && text[j].unicode() <= 0x7E)) ++j;
                if (j >= n) { m_escapeCarry = text.mid(i); break; }
                if (text[j] == 'm') {
                    emitText(plain, out); plain.clear();
                    applySgr(text.mid(i + 2, j - i - 2));
                } else if (text[j] == 'h' && !m_fullscreenNotice &&
                           (text.mid(i + 2, j - i - 2) == "?1049" || text.mid(i + 2, j - i - 2) == "?47")) {
                    m_fullscreenNotice = true;  // vim/top/htop want a full-screen terminal
                    emitText(plain, out); plain.clear();
                    out.push_back({"\n[ full-screen programs (vim, top, nano…) aren't supported in this panel — "
                                   "press q or Ctrl+C to leave; try nano/vim in a desktop terminal ]\n",
                                   colorFormat(kAnsi[3], true)});
                }
                i = j + 1;  // cursor movement / erase codes are dropped
                continue;
            }
            if (kind == ']') {  // OSC: ESC ] payload (BEL | ESC \)
                int j = i + 2, end = -1, skip = 0;
                for (; j < n; ++j) {
                    if (text[j] == QChar(0x07)) { end = j; skip = 1; break; }
                    if (text[j] == QChar(0x1b) && j + 1 < n && text[j + 1] == '\\') { end = j; skip = 2; break; }
                }
                if (end < 0) { m_escapeCarry = text.mid(i); break; }
                emitText(plain, out); plain.clear();
                appendFormatted(out); out.clear();  // keep ordering: output before the prompt
                handleOsc(text.mid(i + 2, end - i - 2));
                i = end + skip;
                continue;
            }
            i += (kind == '(' || kind == ')') ? 3 : 2;
            continue;
        }
        if (ch == '\r') {
            if (i + 1 < n && text[i + 1] == '\n') { ++i; continue; }   // CR LF → newline
            if (i + 1 >= n) { m_escapeCarry = text.mid(i); break; }     // wait: LF may arrive next
            // Lone carriage return (progress bars): restart the current line.
            emitText(plain, out); plain.clear();
            appendFormatted(out); out.clear();
            QTextCursor c(m_output->document());
            c.movePosition(QTextCursor::End);
            c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
            c.removeSelectedText();
            ++i;
            continue;
        }
        if (ch == '\b') {  // backspace echoed by the TTY ("\b \b")
            if (!plain.isEmpty()) plain.chop(1);
            else {
                emitText(plain, out);
                appendFormatted(out); out.clear();
                QTextCursor c(m_output->document());
                c.movePosition(QTextCursor::End);
                if (c.positionInBlock() > 0) c.deletePreviousChar();
            }
            ++i;
            continue;
        }
        if (ch.unicode() < 0x20 && ch != '\n' && ch != '\t') { ++i; continue; }
        plain += ch;
        ++i;
    }
    if (m_escapeCarry.size() > 512) { plain += m_escapeCarry; m_escapeCarry.clear(); }
    emitText(plain, out);
}

void TerminalWidget::applySgr(const QString &params)
{
    const QStringList parts = params.isEmpty() ? QStringList{"0"} : params.split(';');
    for (int k = 0; k < parts.size(); ++k) {
        const int code = parts[k].isEmpty() ? 0 : parts[k].toInt();
        if (code == 0) { m_ansi = baseFormat(); m_ansiActive = false; continue; }
        m_ansiActive = true;
        if (code == 1) m_ansi.setFontWeight(QFont::Bold);
        else if (code == 3) m_ansi.setFontItalic(true);
        else if (code == 4) m_ansi.setFontUnderline(true);
        else if (code == 22) m_ansi.setFontWeight(QFont::Normal);
        else if (code == 23) m_ansi.setFontItalic(false);
        else if (code == 24) m_ansi.setFontUnderline(false);
        else if (code >= 30 && code <= 37) m_ansi.setForeground(kAnsi[code - 30 + (m_ansi.fontWeight() == QFont::Bold ? 8 : 0)]);
        else if (code >= 90 && code <= 97) m_ansi.setForeground(kAnsi[code - 90 + 8]);
        else if (code == 39) m_ansi.setForeground(baseFormat().foreground());
        else if (code >= 40 && code <= 47) m_ansi.setBackground(withAlpha(kAnsi[code - 40], 150));
        else if (code >= 100 && code <= 107) m_ansi.setBackground(withAlpha(kAnsi[code - 100 + 8], 150));
        else if (code == 49) m_ansi.clearBackground();
        else if ((code == 38 || code == 48) && k + 1 < parts.size()) {
            QColor color;
            if (parts[k + 1] == "5" && k + 2 < parts.size()) { color = xterm256(parts[k + 2].toInt()); k += 2; }
            else if (parts[k + 1] == "2" && k + 4 < parts.size()) {
                color = QColor(parts[k + 2].toInt(), parts[k + 3].toInt(), parts[k + 4].toInt());
                k += 4;
            }
            if (color.isValid()) {
                if (code == 38) m_ansi.setForeground(color);
                else m_ansi.setBackground(withAlpha(color, 160));
            }
        }
    }
}

// Uncolored output gets highlighted when it looks like an error or warning.
void TerminalWidget::emitText(const QString &text, QVector<Segment> &out)
{
    if (text.isEmpty()) return;
    if (m_ansiActive) { out.push_back({text, m_ansi}); return; }

    static const QRegularExpression error(
        "(command not found|no such file or directory|permission denied|\\berror\\b|fatal:|"
        "syntax error|cannot |not permitted|segmentation fault|traceback)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression warning("\\b(warning|deprecated)\\b", QRegularExpression::CaseInsensitiveOption);

    const QTextCharFormat normal = baseFormat();
    const QTextCharFormat bad = colorFormat(kAnsi[1], true);
    const QTextCharFormat warn = colorFormat(kAnsi[3]);
    int start = 0;
    while (start < text.size()) {
        int end = text.indexOf('\n', start);
        end = end < 0 ? text.size() : end + 1;
        const QString line = text.mid(start, end - start);
        const QTextCharFormat &fmt = error.match(line).hasMatch() ? bad : warning.match(line).hasMatch() ? warn : normal;
        if (!out.isEmpty() && out.last().format == fmt) out.last().text += line;
        else out.push_back({line, fmt});
        start = end;
    }
}

void TerminalWidget::handleOsc(const QString &payload)
{
    if (payload.startsWith("7778;")) {
        const QString path = payload.mid(5);
        if (path != m_shellPath) {
            m_shellPath = path;
            m_commandCache.clear();
        }
        return;
    }
    if (!payload.startsWith("7777;")) return;  // other OSC titles etc. are ignored
    const QString body = payload.mid(5);
    const int sep = body.indexOf(';');
    m_lastStatus = body.left(sep).toInt();
    const QString cwd = sep >= 0 ? body.mid(sep + 1) : QString();
    if (!cwd.isEmpty() && cwd != m_cwd) {
        m_cwd = cwd;
        m_commandCache.clear();  // relative ./scripts depend on the folder
        emit cwdChanged(m_cwd);
    }
    m_waitingForPrompt = false;
    appendPrompt();
    drainQueuedCommands();
}

void TerminalWidget::runCommand(const QString &command)
{
    if (command.trimmed().isEmpty()) return;
    m_queuedCommands.push_back(command);
    // Ready means a prompt is on screen and nothing is running. Otherwise the next prompt starts it.
    if (m_promptShown && !m_waitingForPrompt) drainQueuedCommands();
}

void TerminalWidget::drainQueuedCommands()
{
    if (m_queuedCommands.isEmpty()) return;
    const QString next = m_queuedCommands.takeFirst();
    // Deferred so the prompt that triggered this has finished painting.
    QTimer::singleShot(0, this, [this, next] {
        if (m_waitingForPrompt || !shellRunning()) { m_queuedCommands.push_front(next); return; }
        dispatchCommand(next);
    });
}

void TerminalWidget::dispatchCommand(const QString &command)
{
    m_currentInput = command;
    renderInput();
    submitCommand();
}

// ───────────── Document output ─────────────

void TerminalWidget::appendFormatted(const QVector<Segment> &segments)
{
    if (segments.isEmpty()) return;
    QTextCursor cursor(m_output->document());
    cursor.movePosition(QTextCursor::End);
    cursor.beginEditBlock();
    for (const Segment &s : segments) cursor.insertText(s.text, s.format);
    cursor.endEditBlock();
}

void TerminalWidget::appendText(const QString &text, const QTextCharFormat &format)
{
    appendFormatted({{text, format}});
    scrollToBottom(true);
}

void TerminalWidget::appendPlain(const QString &text) { appendText(text, baseFormat()); }

void TerminalWidget::appendPrompt()
{
    const Theme &th = Theme::I();
    QVector<Segment> p;
    if (!m_output->document()->lastBlock().text().isEmpty()) p.push_back({"\n", baseFormat()});

    QString shown = m_cwd.isEmpty() ? QDir::homePath() : m_cwd;
    const QString home = QDir::homePath();
#ifndef Q_OS_WIN
    if (shown.startsWith(home)) shown.replace(0, home.size(), "~");
#endif
    const QTextCharFormat frame = colorFormat(withAlpha(th.primary, 150));
    p.push_back({"╭─[", frame});
    QString user = qEnvironmentVariable("USER");
    if (user.isEmpty()) user = qEnvironmentVariable("USERNAME", "user");
    p.push_back({user, colorFormat(th.secondary, true)});
    p.push_back({"@", frame});
    p.push_back({"zcode", colorFormat(th.primary, true)});
    p.push_back({"]─[", frame});
    p.push_back({shown, colorFormat(th.accent, true)});
    p.push_back({"]", frame});
    if (m_lastStatus != 0) p.push_back({QString(" ✖ %1").arg(m_lastStatus), colorFormat(kAnsi[1], true)});
    else p.push_back({" ✔", colorFormat(kAnsi[2], true)});
    p.push_back({"\n╰─", frame});
    p.push_back({"▶ ", colorFormat(th.primary, true)});
    appendFormatted(p);
    m_promptShown = true;
    scrollToBottom(true);
}

// ───────────── Live command highlighting ─────────────

bool TerminalWidget::commandExists(const QString &name)
{
    if (name.isEmpty()) return false;
    if (shellBuiltins().contains(name)) return true;
    auto it = m_commandCache.constFind(name);
    if (it != m_commandCache.constEnd()) return *it;
    bool found;
    if (name.contains('/') || name.contains('\\')) {
        QString path = name;
        if (path.startsWith("~/") || path.startsWith("~\\")) path.replace(0, 1, QDir::homePath());
        const QFileInfo info(QDir(m_cwd.isEmpty() ? QDir::homePath() : m_cwd), path);
        found = info.isFile() && info.isExecutable();
    } else {
        const QStringList searchPath = m_shellPath.isEmpty()
            ? QStringList()
            : m_shellPath.split(QDir::listSeparator(), Qt::SkipEmptyParts);
        found = !QStandardPaths::findExecutable(name, searchPath).isEmpty() || name == "ll" || name == "la";
    }
    m_commandCache.insert(name, found);
    return found;
}

QVector<TerminalWidget::Segment> TerminalWidget::highlightCommand(const QString &line)
{
    const Theme &th = Theme::I();
    const QTextCharFormat good = colorFormat(kAnsi[2], true);
    const QTextCharFormat unknown = colorFormat(kAnsi[1], true);
    const QTextCharFormat flag = colorFormat(kAnsi[3]);
    const QTextCharFormat str = colorFormat(QColor("#a8ff60"));
    const QTextCharFormat op = colorFormat(kAnsi[5], true);
    const QTextCharFormat var = colorFormat(QColor("#b388ff"), true);
    const QTextCharFormat path = colorFormat(kAnsi[14]);
    const QTextCharFormat number = colorFormat(QColor("#ffb86b"));
    const QTextCharFormat plain = colorFormat(QColor("#eaffff"));
    Q_UNUSED(th);

    QVector<Segment> out;
    bool expectCommand = true;
    int i = 0;
    const int n = line.size();
    while (i < n) {
        const QChar c = line[i];
        if (c.isSpace()) {
            int j = i;
            while (j < n && line[j].isSpace()) ++j;
            out.push_back({line.mid(i, j - i), plain});
            i = j;
            continue;
        }
        if (c == '"' || c == '\'') {
            int j = i + 1;
            while (j < n && line[j] != c) j += (line[j] == '\\' && c == '"') ? 2 : 1;
            j = qMin(n, j + 1);
            out.push_back({line.mid(i, j - i), str});
            expectCommand = false;
            i = j;
            continue;
        }
        if (QString("|&;<>").contains(c)) {
            int j = i;
            while (j < n && QString("|&;<>").contains(line[j])) ++j;
            const QString o = line.mid(i, j - i);
            out.push_back({o, op});
            if (!o.contains('>') && !o.contains('<')) expectCommand = true;
            i = j;
            continue;
        }
        int j = i;
        while (j < n && !line[j].isSpace() && !QString("|&;<>\"'").contains(line[j])) ++j;
        const QString word = line.mid(i, j - i);
        if (expectCommand) {
            if (word.contains('=') && !word.startsWith('=')) out.push_back({word, var});  // VAR=value prefix
            else {
                out.push_back({word, commandExists(word) ? good : unknown});
                static const QSet<QString> wrappers{"sudo", "time", "env", "xargs", "nohup", "watch", "exec", "command"};
                expectCommand = wrappers.contains(word);
            }
        } else if (word.startsWith('-')) out.push_back({word, flag});
        else if (word.startsWith('$')) out.push_back({word, var});
        else if (word.contains('/') || word.startsWith('~') || word.startsWith('.')) out.push_back({word, path});
        else {
            bool isNumber = false;
            word.toDouble(&isNumber);
            out.push_back({word, isNumber ? number : plain});
        }
        i = j;
    }
    return out;
}

void TerminalWidget::removeRenderedInput()
{
    if (m_renderedInputLength <= 0) return;
    QTextCursor cursor(m_output->document());
    cursor.movePosition(QTextCursor::End);
    cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, m_renderedInputLength);
    cursor.removeSelectedText();
    m_renderedInputLength = 0;
}

void TerminalWidget::renderInput()
{
    removeRenderedInput();
    if (m_currentInput.isEmpty()) return;
    appendFormatted(highlightCommand(m_currentInput));
    m_renderedInputLength = m_currentInput.size();
}

void TerminalWidget::scrollToBottom(bool force)
{
    if (!m_output->textCursor().hasSelection()) m_output->moveCursor(QTextCursor::End);
    if (force) m_output->verticalScrollBar()->setValue(m_output->verticalScrollBar()->maximum());
}

void TerminalWidget::replaceInput(const QString &text)
{
    m_currentInput = text;
    m_lastTabInput.clear();
    m_tabPressCount = 0;
    renderInput();
    scrollToBottom(true);
}

void TerminalWidget::completeInput()
{
    const QString source = m_currentInput;
    const QChar escapeChar =
#ifdef Q_OS_WIN
        QLatin1Char('`');
#else
        QLatin1Char('\\');
#endif
    int tokenStart = 0;
    QChar quote;
    bool escaped = false;
    for (int i = 0; i < source.size(); ++i) {
        const QChar ch = source[i];
        if (escaped) { escaped = false; continue; }
        if (!quote.isNull()) {
            if (ch == quote) quote = QChar();
            else if (quote == QLatin1Char('"') && ch == escapeChar) escaped = true;
            continue;
        }
        if (ch == escapeChar) { escaped = true; continue; }
        if (ch == QLatin1Char('\'') || ch == QLatin1Char('"')) { quote = ch; continue; }
        if (ch.isSpace() || ch == QLatin1Char(';') || ch == QLatin1Char('&') ||
            ch == QLatin1Char('|') || ch == QLatin1Char('<') || ch == QLatin1Char('>'))
            tokenStart = i + 1;
    }
    const QString lead = source.left(tokenStart);
    const QString rawToken = source.mid(tokenStart);
    QString token;
    quote = QChar();
    escaped = false;
    for (int i = 0; i < rawToken.size(); ++i) {
        const QChar ch = rawToken[i];
        if (escaped) { token += ch; escaped = false; continue; }
        if (!quote.isNull()) {
            if (ch == quote) quote = QChar();
            else if (quote == QLatin1Char('"') && ch == escapeChar) escaped = true;
            else token += ch;
            continue;
        }
        if (ch == escapeChar) { escaped = true; continue; }
        if (ch == QLatin1Char('\'') || ch == QLatin1Char('"')) { quote = ch; continue; }
        token += ch;
    }
    const bool commandPosition = lead.trimmed().isEmpty() ||
        QRegularExpression("(?:^|[;&|])\\s*$").match(lead).hasMatch();

    int slash = qMax(token.lastIndexOf('/'), token.lastIndexOf('\\'));
    QString pathPrefix = slash >= 0 ? token.left(slash + 1) : QString();
    QString namePrefix = slash >= 0 ? token.mid(slash + 1) : token;
    if (token == "~") {
        pathPrefix = "~/";
        namePrefix.clear();
    }

    const QString cwd = m_cwd.isEmpty() ? QDir::homePath() : m_cwd;
    QDir searchDir(cwd);
    if (!pathPrefix.isEmpty()) {
        if (pathPrefix.startsWith("~")) {
            QString homeRelative = pathPrefix.mid(1);
            if (homeRelative.startsWith('/') || homeRelative.startsWith('\\')) homeRelative.remove(0, 1);
            searchDir = QDir(QDir::home().filePath(homeRelative));
        } else if (QDir::isAbsolutePath(pathPrefix)) {
            searchDir = QDir(pathPrefix);
        } else {
            searchDir = QDir(cwd).filePath(pathPrefix);
        }
    }

    const Qt::CaseSensitivity sensitivity =
#ifdef Q_OS_WIN
        Qt::CaseInsensitive;
#else
        Qt::CaseSensitive;
#endif

    struct Candidate { QString name; bool directory = false; };
    QVector<Candidate> candidates;
    QSet<QString> seen;
    auto addCandidate = [&](const QString& name, bool isDirectory) {
        const QString key = sensitivity == Qt::CaseInsensitive ? name.toLower() : name;
        if (name.startsWith(namePrefix, sensitivity) && !seen.contains(key)) {
            seen.insert(key);
            candidates.push_back({name, isDirectory});
        }
    };

    const bool commandPath = commandPosition && !pathPrefix.isEmpty();
    if (commandPosition && pathPrefix.isEmpty()) {
        for (const QString& builtin : shellBuiltins()) addCandidate(builtin, false);
        const QString pathValue = m_shellPath.isEmpty() ? qEnvironmentVariable("PATH") : m_shellPath;
        for (const QString& path : pathValue.split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
            QDir::Filters commandFiles = QDir::Files | QDir::NoDotAndDotDot;
#ifndef Q_OS_WIN
            commandFiles |= QDir::Executable;
#endif
            const QFileInfoList entries = QDir(path).entryInfoList(commandFiles, QDir::Name);
            for (const QFileInfo& entry : entries) {
#ifdef Q_OS_WIN
                const QString ext = entry.suffix().toLower();
                if (ext != "exe" && ext != "com" && ext != "bat" && ext != "cmd" && ext != "ps1") continue;
#endif
                addCandidate(entry.fileName(), false);
            }
        }
    } else {
        const QFileInfoList entries = searchDir.entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::DirsFirst | QDir::Name);
        for (const QFileInfo& entry : entries) {
            if (commandPath && !entry.isDir()) {
#ifdef Q_OS_WIN
                const QString ext = entry.suffix().toLower();
                if (!entry.isExecutable() && ext != "exe" && ext != "com" && ext != "bat" && ext != "cmd" && ext != "ps1") continue;
#else
                if (!entry.isExecutable()) continue;
#endif
            }
            addCandidate(entry.fileName(), entry.isDir());
        }
    }

    if (candidates.isEmpty()) {
        m_lastTabInput = source;
        m_tabPressCount = 0;
        return;
    }
    std::sort(candidates.begin(), candidates.end(), [sensitivity](const Candidate& a, const Candidate& b) {
        return QString::compare(a.name, b.name, sensitivity) < 0;
    });

    if (m_lastTabInput == source) ++m_tabPressCount;
    else { m_lastTabInput = source; m_tabPressCount = 1; }

    int commonLength = candidates.first().name.size();
    for (const Candidate& candidate : candidates) {
        int i = 0;
        const int limit = qMin(commonLength, candidate.name.size());
        while (i < limit && candidate.name[i].toCaseFolded() == candidates.first().name[i].toCaseFolded()) ++i;
        commonLength = i;
    }

    const bool unique = candidates.size() == 1;
    if (unique || commonLength > namePrefix.size()) {
        const Candidate& chosen = candidates.first();
        const QString suffix = chosen.name.mid(namePrefix.size());
        QString escapedSuffix;
        for (QChar c : suffix) {
            const bool special = c.isSpace() || QString("\\'\"$`!&()[]{};<>|*?").contains(c);
            if (!quote.isNull()) {
                if (quote == QLatin1Char('\'')) {
#ifdef Q_OS_WIN
                    if (c == QLatin1Char('\'')) escapedSuffix += "''";
                    else escapedSuffix += c;
#else
                    if (c == QLatin1Char('\'')) escapedSuffix += "'\\''";
                    else escapedSuffix += c;
#endif
                } else {
#ifdef Q_OS_WIN
                    if (c == QLatin1Char('"') || c == QLatin1Char('$') || c == QLatin1Char('`')) escapedSuffix += '`';
#else
                    if (c == QLatin1Char('"') || c == QLatin1Char('$') || c == QLatin1Char('`') || c == QLatin1Char('\\')) escapedSuffix += '\\';
#endif
                    escapedSuffix += c;
                }
                continue;
            }
#ifdef Q_OS_WIN
            if (special) escapedSuffix += '`';
#else
            if (special) escapedSuffix += '\\';
#endif
            escapedSuffix += c;
        }
        m_currentInput = source.left(tokenStart) + rawToken + (token == "~" ? QStringLiteral("/") : QString()) + escapedSuffix;
        if (unique) {
            if (chosen.directory) {
                m_currentInput += QDir::separator();
                if (!quote.isNull()) m_currentInput.insert(m_currentInput.size() - 1, quote);
            } else {
                if (!quote.isNull()) m_currentInput += quote;
                m_currentInput += ' ';
            }
        }
        renderInput();
        scrollToBottom(true);
        m_lastTabInput = m_currentInput;
        m_tabPressCount = 1;
        return;
    }

    if (m_tabPressCount >= 2) {
        QStringList names;
        names.reserve(candidates.size());
        for (const Candidate& candidate : candidates) names.push_back(pathPrefix + candidate.name + (candidate.directory ? QString(QDir::separator()) : QString()));
        removeRenderedInput();
        appendPlain("\n" + names.join("   ") + "\n");
        appendPrompt();
        renderInput();
        scrollToBottom(true);
    }
}

void TerminalWidget::recallHistory(int direction)
{
    if (m_history.isEmpty()) return;
    if (direction < 0) {
        if (m_historyIndex < 0) m_historyIndex = m_history.size() - 1;
        else m_historyIndex = qMax(0, m_historyIndex - 1);
        replaceInput(m_history[m_historyIndex]);
    } else if (m_historyIndex >= 0) {
        ++m_historyIndex;
        if (m_historyIndex >= m_history.size()) {
            m_historyIndex = -1;
            replaceInput({});
        } else {
            replaceInput(m_history[m_historyIndex]);
        }
    }
}

void TerminalWidget::clearTerminal()
{
    m_output->clear();
    m_currentInput.clear();
    m_renderedInputLength = 0;
    appendPrompt();
}

bool TerminalWidget::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_output && event->type() == QEvent::Resize) updateWindowSize();
    if (watched != m_output || event->type() != QEvent::KeyPress)
        return QWidget::eventFilter(watched, event);

    auto *key = static_cast<QKeyEvent *>(event);
    const bool ctrl = key->modifiers() & Qt::ControlModifier;
    // Leave terminal cycling shortcuts to the terminal tab controller.
    if (key->key() == Qt::Key_Tab && ctrl) return false;
    if (key->matches(QKeySequence::Copy) && m_output->textCursor().hasSelection()) return false;
    if (key->key() == Qt::Key_F10) return false;
    if (m_waitingForPrompt && shellRunning()) return sendRawKey(key);  // a program is running and may be asking something
    if (ctrl && key->key() == Qt::Key_C) {
        {
            m_currentInput.clear();
            m_renderedInputLength = 0;
            appendText("^C", colorFormat(kAnsi[1], true));
            appendPrompt();
        }
        return true;
    }
    if (key->matches(QKeySequence::SelectAll)) return false;
    if (key->key() == Qt::Key_L && ctrl) {
        clearTerminal();
        return true;
    }
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
        submitCommand();
        return true;
    }
    if (key->key() == Qt::Key_Backspace) {
        if (!m_currentInput.isEmpty()) {
            m_currentInput.chop(1);
            m_lastTabInput.clear();
            m_tabPressCount = 0;
            renderInput();
            scrollToBottom(true);
        }
        return true;
    }
    if (key->key() == Qt::Key_Up) { recallHistory(-1); return true; }
    if (key->key() == Qt::Key_Down) { recallHistory(1); return true; }
    if (key->key() == Qt::Key_Tab) { completeInput(); return true; }
    if (key->matches(QKeySequence::Paste)) {
        const QString pasted = QApplication::clipboard()->text();
        if (!pasted.isEmpty() && !pasted.contains('\n') && !pasted.contains('\r')) {
            m_currentInput += pasted;
            m_lastTabInput.clear();
            m_tabPressCount = 0;
            renderInput();
            scrollToBottom(true);
        }
        return true;
    }
    if (!key->text().isEmpty() && key->text().at(0).isPrint() &&
        !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        m_currentInput += key->text();
        m_lastTabInput.clear();
        m_tabPressCount = 0;
        renderInput();
        scrollToBottom(true);
        return true;
    }
    if (key->key() == Qt::Key_PageUp || key->key() == Qt::Key_PageDown) return false;  // let it scroll
    return true;
}

// Raw mode: while a command runs, keystrokes go to it through the TTY, exactly like a real terminal.
// The TTY echoes what you type (and hides passwords), Enter answers prompts, Ctrl+C sends SIGINT.
bool TerminalWidget::sendRawKey(QKeyEvent *key)
{
    const bool ctrl = key->modifiers() & Qt::ControlModifier;
    QByteArray seq;
    switch (key->key()) {
    case Qt::Key_Return: case Qt::Key_Enter: seq = "\r"; break;
    case Qt::Key_Backspace: seq = "\x7f"; break;
    case Qt::Key_Tab: seq = "\t"; break;
    case Qt::Key_Escape: seq = "\x1b"; break;
    case Qt::Key_Up: seq = "\x1b[A"; break;
    case Qt::Key_Down: seq = "\x1b[B"; break;
    case Qt::Key_Right: seq = "\x1b[C"; break;
    case Qt::Key_Left: seq = "\x1b[D"; break;
    case Qt::Key_Home: seq = "\x1b[H"; break;
    case Qt::Key_End: seq = "\x1b[F"; break;
    case Qt::Key_Delete: seq = "\x1b[3~"; break;
    case Qt::Key_PageUp: case Qt::Key_PageDown: return false;  // scroll the view
    default: break;
    }
    if (seq.isEmpty() && key->matches(QKeySequence::Paste)) {
        QString pasted = QApplication::clipboard()->text();
        pasted.replace("\r\n", "\r").replace('\n', '\r');
        seq = pasted.toUtf8();
    }
    if (seq.isEmpty() && ctrl && key->key() >= Qt::Key_A && key->key() <= Qt::Key_Z)
        seq = QByteArray(1, char(key->key() - Qt::Key_A + 1));  // Ctrl+C → 0x03, Ctrl+D → 0x04, Ctrl+Z → 0x1a
    if (seq.isEmpty() && !key->text().isEmpty() && !(key->modifiers() & (Qt::AltModifier | Qt::MetaModifier)))
        seq = key->text().toUtf8();
    if (seq.isEmpty()) return true;
    writeToShell(seq);
    scrollToBottom(true);
    return true;
}
