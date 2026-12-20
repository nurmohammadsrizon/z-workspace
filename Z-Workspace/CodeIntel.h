#pragma once

#include <QDateTime>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

// One completion entry. kind: method, field, class, function, variable, keyword, module, text
struct CodeSymbol {
    QString name;
    QString kind;
    QString detail;  // signature shown in the popup
    QString type;    // field type / return type, used to follow chains like a.b().c
    QString insertText; // Optional snippet body inserted when this completion is accepted.
};

// Lightweight, dependency-free code indexer for C/C++, Java, Python, JavaScript/TypeScript,
// HTML and CSS. It follows project imports and inspects installed package declarations where
// available, so member and markup completions work without a language server.
class CodeIntel {
public:
    enum class Lang { Unknown, C, Cpp, Java, Python, JavaScript, Html, Css, Generic };

    static Lang langForSuffix(const QString& suffix);
    static QStringList pythonInterpreters(const QString& projectDir);
    void setFile(const QString& path);
    Lang lang() const { return m_lang; }

    void reindex(const QString& text);
    bool isStale() const { return m_stale; }
    void markStale() { m_stale = true; }

    // expr: the text before the operator, e.g. "obj", "this", "a.getB()"; op: ".", "->" or "::"
    QVector<CodeSymbol> memberCompletions(const QString& expr, int cursorPos) const;
    QVector<CodeSymbol> generalCompletions() const;
    QVector<CodeSymbol> snippetCompletions() const;

private:
    struct ClassInfo {
        QString name;
        QStringList bases;
        QVector<CodeSymbol> members;
    };
    struct FileIndex {
        QHash<QString, ClassInfo> classes;
        QVector<CodeSymbol> globals;
        QStringList deps;                 // resolved local include/import paths
        QHash<QString, QString> modules;  // alias -> file path or "builtin:<name>"
        QHash<QString, QString> aliases;  // from-import alias -> declared symbol
    };
    struct Cached {
        QDateTime modified;
        qint64 size = -1;
        FileIndex index;
    };

    FileIndex parse(const QString& text, const QString& dir, Lang lang) const;
    void parseCLike(const QString& raw, const QString& clean, const QString& dir, Lang lang, FileIndex& out) const;
    void parsePython(const QString& raw, const QString& clean, const QString& dir, FileIndex& out) const;
    void parseJs(const QString& raw, const QString& clean, const QString& dir, FileIndex& out) const;
    void parseHtmlCss(const QString& raw, const QString& dir, Lang lang, FileIndex& out) const;
    const FileIndex* indexFile(const QString& path) const;

    const ClassInfo* findClass(const QString& type) const;
    QVector<CodeSymbol> classMembers(const ClassInfo* cls) const;
    const CodeSymbol* findMember(const ClassInfo* cls, const QString& name) const;
    QString resolveVariableType(const QString& name, int cursorPos) const;
    QString enclosingClass(int cursorPos) const;
    QVector<CodeSymbol> moduleSymbols(const QString& alias) const;

    QString m_path;
    QString m_dir;
    Lang m_lang = Lang::Unknown;
    bool m_stale = true;

    QString m_clean;  // current document with comments/strings blanked
    QHash<QString, ClassInfo> m_classes;
    QVector<CodeSymbol> m_globals;
    QHash<QString, QString> m_modules;
    QHash<QString, QString> m_aliases;
    QStringList m_words;
    mutable QHash<QString, Cached> m_cache;
};
