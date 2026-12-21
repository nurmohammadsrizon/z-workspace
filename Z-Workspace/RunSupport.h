#pragma once

#include <QString>
#include <QUrl>

// Describes how to run a source file. Built from the file's extension and the tools
// found on PATH, so the editor's Run button works for compiled and interpreted languages.
struct RunPlan {
    enum Kind { Terminal, Browser, Unsupported };

    Kind kind = Unsupported;
    QString command;  // one command line for the platform shell (bash or PowerShell)
    QString title;    // terminal tab title
    QUrl url;         // Browser plans: the page to show in Web Link
    QString message;  // Unsupported plans: why the file cannot be run
};

// Never throws and never starts anything; it only inspects the file and PATH.
RunPlan makeRunPlan(const QString& filePath);

// Shell quoting used inside generated commands (exposed for tests).
QString shellQuote(const QString& text);
