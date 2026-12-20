#include "CodeIntel.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QStandardPaths>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

#include <algorithm>
#include <functional>

namespace {
using Lang = CodeIntel::Lang;

bool isCLike(Lang l) { return l == Lang::C || l == Lang::Cpp || l == Lang::Java; }

QStringList projectPythonInterpreters(const QString& projectDir) {
    QStringList virtualEnvInterpreters;
    QDir ancestor(projectDir);
    for (int depth = 0; depth < 12; ++depth) {
#ifdef Q_OS_WIN
        const QStringList executablePaths{"Scripts/python.exe", "bin/python.exe"};
#else
        const QStringList executablePaths{"bin/python", "bin/python3"};
#endif
        for (const QString& envName : {QStringLiteral(".venv"), QStringLiteral("venv"), QStringLiteral("env")}) {
            for (const QString& rel : executablePaths) {
                const QString python = ancestor.absoluteFilePath(envName + "/" + rel);
                if (QFileInfo(python).isFile()) virtualEnvInterpreters << QFileInfo(python).absoluteFilePath();
            }
        }
        const QString parent = ancestor.absolutePath();
        if (!ancestor.cdUp() || ancestor.absolutePath() == parent) break;
    }

    QStringList result;
    const QString activeEnvironment = qEnvironmentVariable("VIRTUAL_ENV");
#ifdef Q_OS_WIN
    const QString activePython = QDir(activeEnvironment).absoluteFilePath("Scripts/python.exe");
#else
    const QString activePython = QDir(activeEnvironment).absoluteFilePath("bin/python");
#endif
    if (!activeEnvironment.isEmpty() && QFileInfo(activePython).isFile()) result << QFileInfo(activePython).absoluteFilePath();

    // Respect VS Code's selected interpreter when its settings are present.
    QDir settingsDir(projectDir);
    for (int depth = 0; depth < 12; ++depth) {
        const QString settingsPath = settingsDir.absoluteFilePath(".vscode/settings.json");
        QFile settingsFile(settingsPath);
        if (settingsFile.open(QIODevice::ReadOnly)) {
            const QJsonObject settings = QJsonDocument::fromJson(settingsFile.readAll()).object();
            QString selected = settings.value("python.defaultInterpreterPath").toString(
                settings.value("python.pythonPath").toString());
            selected.replace("${workspaceFolder}", settingsDir.absolutePath());
            if (QFileInfo(selected).isRelative()) selected = settingsDir.absoluteFilePath(selected);
            if (QFileInfo(selected).isFile()) result.prepend(QFileInfo(selected).absoluteFilePath());
            break;
        }
        const QString before = settingsDir.absolutePath();
        if (!settingsDir.cdUp() || settingsDir.absolutePath() == before) break;
    }

    // Prefer the project's own environment over whichever global Python happens
    // to appear first on PATH. This is where pip-installed project packages live.
    result << virtualEnvInterpreters;

    for (const QString& name : {QStringLiteral("python"), QStringLiteral("python3"), QStringLiteral("python.exe"), QStringLiteral("python3.exe")}) {
        const QString python = QStandardPaths::findExecutable(name);
        if (!python.isEmpty()) result << python;
    }
#ifdef Q_OS_WIN
    // Windows users commonly install Python through the launcher and do not add
    // python.exe itself to PATH. Ask the launcher for its registered runtimes.
    const QString launcher = QStandardPaths::findExecutable("py.exe");
    if (!launcher.isEmpty()) {
        QProcess process;
        process.start(launcher, {"-0p"});
        if (process.waitForFinished(1200) && process.exitCode() == 0) {
            static const QRegularExpression interpreterPath("([A-Za-z]:\\\\.*?pythonw?\\.exe)\\s*$",
                QRegularExpression::CaseInsensitiveOption);
            const QString output = QString::fromLocal8Bit(process.readAllStandardOutput());
            auto lines = output.split('\n', Qt::SkipEmptyParts);
            for (const QString& line : lines) {
                const auto match = interpreterPath.match(line.trimmed());
                if (match.hasMatch() && QFileInfo(match.captured(1)).isFile())
                    result << QFileInfo(match.captured(1)).absoluteFilePath();
            }
        }
    }
#endif
    result.removeDuplicates();
    return result;
}

QStringList pythonImportPaths(const QString& projectDir) {
    // Indexing runs on worker threads; serialise so Python is probed once per project.
    static QMutex mutex;
    QMutexLocker locker(&mutex);
    static QHash<QString, QStringList> cache;
    const QString key = QFileInfo(projectDir).absoluteFilePath();
    if (cache.contains(key)) return cache.value(key);

    QStringList result;
    const QString script = "import sys; print('\\n'.join(p for p in sys.path if p))";
    int examined = 0;
    for (const QString& python : projectPythonInterpreters(projectDir)) {
        if (examined >= 2) break;
        ++examined;
        QProcess process;
        process.start(python, {"-c", script});
        if (!process.waitForFinished(1200)) {
            process.kill();
            process.waitForFinished(100);
            continue;
        }
        if (process.exitCode() != 0) continue;
        for (QString path : QString::fromLocal8Bit(process.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts)) {
            path = path.trimmed(); // QProcess retains the Windows CR from Python's CRLF output.
            if (QFileInfo(path).isDir()) result << QFileInfo(path).absoluteFilePath();
        }
        // The selected project's interpreter is authoritative. Avoid starting
        // several Python runtimes on the editor thread once one succeeded.
        if (!result.isEmpty()) break;
    }
    result.removeDuplicates();
    // A missing interpreter can be installed or activated while Z Code is open;
    // don't cache that empty result for the lifetime of the editor.
    if (!result.isEmpty()) cache.insert(key, result);
    return result;
}

QStringList cIncludePaths(const QString& projectDir) {
    static QMutex mutex;
    QMutexLocker locker(&mutex);
    static QHash<QString, QStringList> cache;
    const QString cacheKey = QFileInfo(projectDir).absoluteFilePath();
    if (cache.contains(cacheKey)) return cache.value(cacheKey);

    QStringList paths;
    auto addPath = [&](const QString& raw, const QString& relativeTo = QString()) {
        if (raw.trimmed().isEmpty()) return;
        QString path = raw.trimmed();
        if (path.startsWith('"') && path.endsWith('"') && path.size() > 1) path = path.mid(1, path.size() - 2);
        path.replace("${workspaceFolder}", projectDir);
        path.replace("${workspaceRoot}", projectDir);
        path.replace("$(VcpkgRoot)", qEnvironmentVariable("VCPKG_ROOT"));
        path.replace("${env:VCPKG_ROOT}", qEnvironmentVariable("VCPKG_ROOT"));
        static const QRegularExpression envVariable("\\$\\{env:([A-Za-z_][A-Za-z0-9_]*)\\}");
        auto envMatch = envVariable.globalMatch(path);
        while (envMatch.hasNext()) {
            const auto match = envMatch.next();
            path.replace(match.captured(0), qEnvironmentVariable(match.captured(1).toUtf8().constData()));
        }
        if (path.endsWith("/**")) path.chop(3);
        else if (path.endsWith("/*")) path.chop(2);
        if (QDir::isRelativePath(path)) path = QDir(relativeTo.isEmpty() ? projectDir : relativeTo).absoluteFilePath(path);
        if (QFileInfo(path).isDir()) paths << QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    };

    const QStringList envVars{"INCLUDE", "CPATH", "CPLUS_INCLUDE_PATH", "C_INCLUDE_PATH"};
    for (const QString& name : envVars) {
        const QByteArray envName = name.toLatin1();
        for (const QString& path : qEnvironmentVariable(envName.constData()).split(QDir::listSeparator(), Qt::SkipEmptyParts)) addPath(path);
    }

    for (const QString& prefix : qEnvironmentVariable("CMAKE_PREFIX_PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
        addPath(prefix + "/include");
    }
    const QString vcpkgRoot = qEnvironmentVariable("VCPKG_ROOT");
    if (!vcpkgRoot.isEmpty()) {
        const QDir installed(vcpkgRoot + "/installed");
        for (const QString& triplet : installed.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) addPath(installed.absoluteFilePath(triplet + "/include"));
    }

    QDir ancestor(projectDir);
    for (int depth = 0; depth < 12; ++depth) {
        for (const QString& rel : {QStringLiteral("include"), QStringLiteral("Include"), QStringLiteral("src/include"),
                                   QStringLiteral("vcpkg_installed"), QStringLiteral("build/vcpkg_installed")}) {
            const QString base = ancestor.absoluteFilePath(rel);
            if (rel.endsWith("vcpkg_installed")) {
                const QDir installed(base);
                for (const QString& triplet : installed.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) addPath(installed.absoluteFilePath(triplet + "/include"));
            } else addPath(base);
        }

        const QString propertiesPath = ancestor.absoluteFilePath(".vscode/c_cpp_properties.json");
        QFile propertiesFile(propertiesPath);
        if (propertiesFile.open(QIODevice::ReadOnly)) {
            const QJsonArray configurations = QJsonDocument::fromJson(propertiesFile.readAll()).object().value("configurations").toArray();
            for (const QJsonValue& configuration : configurations)
                for (const QJsonValue& include : configuration.toObject().value("includePath").toArray())
                    addPath(include.toString(), ancestor.absolutePath());
        }

        const QString commandsPath = ancestor.absoluteFilePath("compile_commands.json");
        QFile commandsFile(commandsPath);
        if (commandsFile.open(QIODevice::ReadOnly)) {
            const QJsonArray commands = QJsonDocument::fromJson(commandsFile.readAll()).array();
            static const QRegularExpression includeFlag("(?:^|\\s)(?:-I|-isystem|-iquote)\\s*(?:\"([^\"]+)\"|'([^']+)'|([^\\s]+))|(?:^|\\s)/I(?:\"([^\"]+)\"|([^\\s]+))");
            for (int i = 0; i < commands.size() && i < 300; ++i) {
                const QJsonObject command = commands[i].toObject();
                const QString commandDir = command.value("directory").toString(ancestor.absolutePath());
                const QJsonArray arguments = command.value("arguments").toArray();
                QStringList words;
                for (const QJsonValue& argument : arguments) words << argument.toString();
                QString line = command.value("command").toString();
                if (!words.isEmpty()) line = words.join(' ');
                auto match = includeFlag.globalMatch(line);
                while (match.hasNext()) {
                    const auto found = match.next();
                    QString path;
                    for (int group = 1; group <= 5 && path.isEmpty(); ++group) path = found.captured(group);
                    addPath(path, commandDir);
                }
            }
        }

        for (const QString& buildName : {QStringLiteral("build"), QStringLiteral("build-debug"), QStringLiteral("build-release"),
                                         QStringLiteral("build-windows"), QStringLiteral("cmake-build-debug"), QStringLiteral("cmake-build-release")}) {
            QFile cacheFile(ancestor.absoluteFilePath(buildName + "/CMakeCache.txt"));
            if (!cacheFile.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
            while (!cacheFile.atEnd()) {
                const QString line = QString::fromUtf8(cacheFile.readLine()).trimmed();
                const int split = line.indexOf('=');
                if (split < 0) continue;
                const QString key = line.left(split);
                if (key.startsWith("CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES:") ||
                    key.startsWith("CMAKE_C_IMPLICIT_INCLUDE_DIRECTORIES:") || key.startsWith("CMAKE_PREFIX_PATH:") ||
                    key.startsWith("VCPKG_INSTALLED_DIR:")) {
                    const QString value = line.mid(split + 1);
                    for (const QString& path : value.split(';', Qt::SkipEmptyParts)) {
                        if (key.startsWith("CMAKE_PREFIX_PATH:")) addPath(path + "/include");
                        else if (key.startsWith("VCPKG_INSTALLED_DIR:")) {
                            const QDir installed(path);
                            for (const QString& triplet : installed.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                                addPath(installed.absoluteFilePath(triplet + "/include"));
                        } else addPath(path);
                    }
                }
            }
        }

        const QString before = ancestor.absolutePath();
        if (!ancestor.cdUp() || ancestor.absolutePath() == before) break;
    }

#ifdef Q_OS_WIN
    for (const QString& kitsBase : {QStringLiteral("C:/Program Files (x86)/Windows Kits/10/Include"),
                                    QStringLiteral("C:/Program Files/Windows Kits/10/Include")}) {
        const QDir kits(kitsBase);
        for (const QString& version : kits.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed)) {
            for (const QString& component : {QStringLiteral("ucrt"), QStringLiteral("shared"), QStringLiteral("um"),
                                            QStringLiteral("winrt"), QStringLiteral("cppwinrt")})
                addPath(kits.absoluteFilePath(version + "/" + component));
        }
    }
    for (const QString& vsBase : {QStringLiteral("C:/Program Files (x86)/Microsoft Visual Studio/2022"),
                                  QStringLiteral("C:/Program Files/Microsoft Visual Studio/2022")}) {
        const QDir editions(vsBase);
        for (const QString& edition : editions.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QDir versions(editions.absoluteFilePath(edition + "/VC/Tools/MSVC"));
            for (const QString& version : versions.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed))
                addPath(versions.absoluteFilePath(version + "/include"));
        }
    }
#else
    addPath("/usr/include");
    addPath("/usr/local/include");
#endif

    paths.removeDuplicates();
    cache.insert(cacheKey, paths);
    return paths;
}

// Replace comments and the inside of string literals with spaces (same length, newlines kept),
// so the regex parsers below never trip over code-like text in strings or comments.
QString stripCode(const QString& src, Lang lang) {
    QString out = src;
    const int n = src.size();
    const bool py = lang == Lang::Python;
    int i = 0;
    auto blank = [&](int from, int to) {
        for (int k = from; k < to && k < n; ++k)
            if (out[k] != '\n') out[k] = ' ';
    };
    while (i < n) {
        const QChar c = src[i];
        const QChar d = i + 1 < n ? src[i + 1] : QChar();
        if (!py && c == '/' && d == '/') {
            int e = src.indexOf('\n', i); if (e < 0) e = n;
            blank(i, e); i = e; continue;
        }
        if (!py && c == '/' && d == '*') {
            int e = src.indexOf("*/", i + 2); e = e < 0 ? n : e + 2;
            blank(i, e); i = e; continue;
        }
        if (py && c == '#') {
            int e = src.indexOf('\n', i); if (e < 0) e = n;
            blank(i, e); i = e; continue;
        }
        if (py && (src.mid(i, 3) == "\"\"\"" || src.mid(i, 3) == "'''")) {
            const QString q = src.mid(i, 3);
            int e = src.indexOf(q, i + 3); e = e < 0 ? n : e + 3;
            blank(i + 3, e - 3); i = e; continue;
        }
        if (c == '"' || c == '\'' || (c == '`' && lang == Lang::JavaScript)) {
            if (c == '\'' && (lang == Lang::Cpp || lang == Lang::C || lang == Lang::Java)) {
                // char literal: 'a' or '\n'
                int e = i + 1;
                while (e < n && src[e] != '\'' && src[e] != '\n') e += src[e] == '\\' ? 2 : 1;
                blank(i + 1, e); i = qMin(n, e + 1); continue;
            }
            int e = i + 1;
            while (e < n && src[e] != c && (src[e] != '\n' || c == '`')) e += src[e] == '\\' ? 2 : 1;
            blank(i + 1, e); i = qMin(n, e + 1); continue;
        }
        if (!py && c == '#' && (lang == Lang::C || lang == Lang::Cpp)) {  // preprocessor line
            int s = i; while (s > 0 && (src[s - 1] == ' ' || src[s - 1] == '\t')) --s;
            if (s == 0 || src[s - 1] == '\n') {
                int e = src.indexOf('\n', i); if (e < 0) e = n;
                blank(i, e); i = e; continue;
            }
        }
        ++i;
    }
    return out;
}

int matchBrace(const QString& text, int open) {
    int depth = 0;
    for (int i = open; i < text.size(); ++i) {
        if (text[i] == '{') ++depth;
        else if (text[i] == '}' && --depth == 0) return i;
    }
    return -1;
}

// Keep only depth-0 text; every {...} block becomes ';' so statements split cleanly.
QString flatten(const QString& body) {
    QString out;
    out.reserve(body.size());
    int depth = 0;
    for (QChar c : body) {
        if (c == '{') { if (depth == 0) out += ';'; ++depth; continue; }
        if (c == '}') { if (depth > 0) --depth; continue; }
        if (depth == 0) out += c;
        else if (c == '\n') out += '\n';
    }
    return out;
}

const QSet<QString>& notNames() {
    static const QSet<QString> s{"if", "for", "while", "switch", "return", "catch", "sizeof", "new", "delete", "else",
                                 "do", "case", "throw", "typeof", "function", "super", "this", "alignof", "decltype",
                                 "static_assert", "defined", "assert", "elif", "await", "yield", "with", "print"};
    return s;
}

QString cleanType(QString t) {
    static const QRegularExpression mods("\\b(public|private|protected|static|virtual|inline|explicit|final|abstract|"
                                         "synchronized|native|default|override|constexpr|extern|friend|const|volatile|"
                                         "mutable|transient|export|async|readonly|declare|noexcept|struct|enum|class)\\b");
    t.remove(mods);
    return t.simplified();
}

// "const std::unique_ptr<Foo>&" -> "Foo"; "std::vector<int>" -> "vector"; "a.b.C" -> "C"
QString baseType(QString t) {
    t = cleanType(t);
    t.remove('*').remove('&');
    t = t.trimmed();
    static const QRegularExpression smart("^(?:std::)?(?:unique_ptr|shared_ptr|weak_ptr|optional|Optional)\\s*<\\s*([^<>,]+)");
    const auto sm = smart.match(t);
    if (sm.hasMatch()) t = sm.captured(1).trimmed();
    const int lt = t.indexOf('<');
    if (lt >= 0) t = t.left(lt);
    const int br = t.indexOf('[');
    if (br >= 0) t = t.left(br);
    t = t.trimmed();
    const int scope = qMax(t.lastIndexOf("::") >= 0 ? t.lastIndexOf("::") + 2 : 0, t.lastIndexOf('.') + 1);
    return t.mid(scope).trimmed();
}

bool isIdent(const QString& s) {
    static const QRegularExpression re("^[A-Za-z_$#~][\\w$]*$");
    return re.match(s).hasMatch();
}

void addUnique(QVector<CodeSymbol>& list, const CodeSymbol& sym) {
    for (const auto& s : list) if (s.name == sym.name && s.kind == sym.kind) return;
    list.push_back(sym);
}

// ── Built-in library knowledge ("name(params)|ret" for methods, "name:type" for fields) ──
struct BuiltinSpec { const char* cls; const char* members; };

QVector<BuiltinSpec> builtinSpecs(Lang lang) {
    switch (lang) {
    case Lang::Cpp: return {
        {"string", "size()|size_t;length()|size_t;empty()|bool;substr(pos, len)|string;find(str, pos)|size_t;rfind(str)|size_t;"
                   "append(str)|string;push_back(ch)|void;pop_back()|void;c_str()|const char*;clear()|void;at(i)|char;"
                   "replace(pos, len, str)|string;insert(pos, str)|string;erase(pos, len)|string;compare(str)|int;"
                   "begin()|iterator;end()|iterator;front()|char;back()|char;starts_with(s)|bool;ends_with(s)|bool"},
        {"vector", "push_back(value)|void;emplace_back(args...)|void;pop_back()|void;size()|size_t;empty()|bool;clear()|void;"
                   "at(i)|T;front()|T;back()|T;begin()|iterator;end()|iterator;insert(pos, value)|iterator;erase(pos)|iterator;"
                   "reserve(n)|void;resize(n)|void;data()|T*;capacity()|size_t"},
        {"map", "insert(pair)|void;emplace(key, value)|void;find(key)|iterator;erase(key)|size_t;count(key)|size_t;contains(key)|bool;"
                "at(key)|T;size()|size_t;empty()|bool;clear()|void;begin()|iterator;end()|iterator"},
        {"unordered_map", "insert(pair)|void;emplace(key, value)|void;find(key)|iterator;erase(key)|size_t;count(key)|size_t;"
                          "contains(key)|bool;at(key)|T;size()|size_t;empty()|bool;clear()|void;begin()|iterator;end()|iterator"},
        {"set", "insert(value)|void;find(value)|iterator;erase(value)|size_t;count(value)|size_t;contains(value)|bool;size()|size_t;empty()|bool;clear()|void"},
        {"pair", "first:T;second:T"},
        {"ifstream", "open(path)|void;close()|void;is_open()|bool;good()|bool;eof()|bool;read(buf, n)|istream"},
        {"ofstream", "open(path)|void;close()|void;is_open()|bool;write(buf, n)|ostream;flush()|ostream"},
    };
    case Lang::Java: return {
        {"String", "length()|int;charAt(index)|char;substring(begin, end)|String;indexOf(str)|int;equals(obj)|boolean;"
                   "equalsIgnoreCase(str)|boolean;toUpperCase()|String;toLowerCase()|String;trim()|String;split(regex)|String[];"
                   "contains(s)|boolean;startsWith(prefix)|boolean;endsWith(suffix)|boolean;replace(a, b)|String;isEmpty()|boolean;toCharArray()|char[]"},
        {"System", "out:PrintStream;err:PrintStream;in:InputStream;currentTimeMillis()|long;nanoTime()|long;exit(status)|void;getenv(name)|String"},
        {"PrintStream", "println(x)|void;print(x)|void;printf(format, args...)|PrintStream;flush()|void"},
        {"Math", "abs(x)|double;max(a, b)|double;min(a, b)|double;sqrt(x)|double;pow(a, b)|double;random()|double;floor(x)|double;ceil(x)|double;round(x)|long;PI:double"},
        {"Scanner", "nextInt()|int;nextLine()|String;next()|String;nextDouble()|double;hasNext()|boolean;hasNextLine()|boolean;hasNextInt()|boolean;close()|void"},
        {"StringBuilder", "append(x)|StringBuilder;toString()|String;length()|int;reverse()|StringBuilder;insert(offset, x)|StringBuilder;deleteCharAt(i)|StringBuilder;setLength(n)|void"},
        {"ArrayList", "add(e)|boolean;get(index)|E;set(index, e)|E;remove(index)|E;size()|int;isEmpty()|boolean;contains(o)|boolean;clear()|void;indexOf(o)|int;forEach(action)|void;stream()|Stream"},
        {"List", "add(e)|boolean;get(index)|E;set(index, e)|E;remove(index)|E;size()|int;isEmpty()|boolean;contains(o)|boolean;clear()|void;indexOf(o)|int;forEach(action)|void;stream()|Stream"},
        {"HashMap", "put(key, value)|V;get(key)|V;getOrDefault(key, def)|V;containsKey(key)|boolean;remove(key)|V;size()|int;isEmpty()|boolean;keySet()|Set;values()|Collection;entrySet()|Set"},
        {"Map", "put(key, value)|V;get(key)|V;getOrDefault(key, def)|V;containsKey(key)|boolean;remove(key)|V;size()|int;isEmpty()|boolean;keySet()|Set;values()|Collection;entrySet()|Set"},
        {"HashSet", "add(e)|boolean;remove(o)|boolean;contains(o)|boolean;size()|int;isEmpty()|boolean;clear()|void"},
        {"Integer", "parseInt(s)|int;valueOf(x)|Integer;toString(i)|String;MAX_VALUE:int;MIN_VALUE:int"},
    };
    case Lang::Python: return {
        {"str", "upper()|str;lower()|str;strip()|str;split(sep)|list;join(iterable)|str;replace(old, new)|str;find(sub)|int;"
                "startswith(prefix)|bool;endswith(suffix)|bool;format(*args)|str;isdigit()|bool;isalpha()|bool;count(sub)|int;encode()|bytes;title()|str"},
        {"list", "append(x)|None;extend(iterable)|None;insert(i, x)|None;remove(x)|None;pop(i)|object;clear()|None;index(x)|int;count(x)|int;sort()|None;reverse()|None;copy()|list"},
        {"dict", "keys()|list;values()|list;items()|list;get(key, default)|object;pop(key)|object;update(other)|None;clear()|None;setdefault(key, default)|object;copy()|dict"},
        {"set", "add(x)|None;remove(x)|None;discard(x)|None;union(other)|set;intersection(other)|set;difference(other)|set;clear()|None"},
        {"module:math", "sqrt(x)|float;pow(x, y)|float;floor(x)|int;ceil(x)|int;sin(x)|float;cos(x)|float;tan(x)|float;log(x)|float;factorial(n)|int;gcd(a, b)|int;pi:float;e:float;inf:float"},
        {"module:os", "listdir(path)|list;getcwd()|str;chdir(path)|None;mkdir(path)|None;makedirs(path)|None;remove(path)|None;rename(src, dst)|None;system(cmd)|int;getenv(key)|str;path:module;environ:dict"},
        {"module:sys", "argv:list;exit(code)|None;path:list;platform:str;stdin:file;stdout:file;stderr:file;version:str"},
        {"module:random", "random()|float;randint(a, b)|int;choice(seq)|object;shuffle(list)|None;uniform(a, b)|float;sample(population, k)|list;seed(a)|None"},
        {"module:time", "time()|float;sleep(secs)|None;strftime(format)|str;perf_counter()|float;localtime()|struct_time"},
        {"module:json", "loads(s)|object;dumps(obj)|str;load(fp)|object;dump(obj, fp)|None"},
        {"module:re", "match(pattern, string)|Match;search(pattern, string)|Match;findall(pattern, string)|list;sub(pattern, repl, string)|str;compile(pattern)|Pattern;split(pattern, string)|list"},
    };
    case Lang::JavaScript: return {
        {"console", "log(...data)|void;error(...data)|void;warn(...data)|void;info(...data)|void;table(data)|void;clear()|void;time(label)|void;timeEnd(label)|void"},
        {"Math", "abs(x)|number;max(...values)|number;min(...values)|number;floor(x)|number;ceil(x)|number;round(x)|number;random()|number;sqrt(x)|number;pow(x, y)|number;PI:number"},
        {"JSON", "parse(text)|any;stringify(value)|string"},
        {"Object", "keys(obj)|Array;values(obj)|Array;entries(obj)|Array;assign(target, ...sources)|object;freeze(obj)|object"},
        {"Array", "push(...items)|number;pop()|any;shift()|any;unshift(...items)|number;map(fn)|Array;filter(fn)|Array;reduce(fn, init)|any;"
                  "forEach(fn)|void;find(fn)|any;findIndex(fn)|number;includes(x)|boolean;indexOf(x)|number;join(sep)|String;slice(start, end)|Array;"
                  "splice(start, count)|Array;sort(fn)|Array;reverse()|Array;some(fn)|boolean;every(fn)|boolean;concat(arr)|Array;length:number"},
        {"String", "length:number;toUpperCase()|String;toLowerCase()|String;trim()|String;split(sep)|Array;replace(a, b)|String;includes(s)|boolean;"
                   "startsWith(s)|boolean;endsWith(s)|boolean;indexOf(s)|number;slice(start, end)|String;substring(start, end)|String;padStart(n, s)|String;repeat(n)|String"},
        {"Promise", "then(onFulfilled)|Promise;catch(onRejected)|Promise;finally(fn)|Promise"},
        {"Map", "get(key)|any;set(key, value)|Map;has(key)|boolean;delete(key)|boolean;clear()|void;size:number;keys()|Iterator;values()|Iterator;forEach(fn)|void"},
        {"Set", "add(value)|Set;has(value)|boolean;delete(value)|boolean;clear()|void;size:number;forEach(fn)|void"},
        {"document", "getElementById(id)|Element;querySelector(sel)|Element;querySelectorAll(sel)|NodeList;createElement(tag)|Element;addEventListener(type, fn)|void;body:Element;title:String"},
        {"Element", "addEventListener(type, fn)|void;appendChild(node)|Element;remove()|void;setAttribute(name, value)|void;getAttribute(name)|String;"
                    "querySelector(sel)|Element;classList:DOMTokenList;innerHTML:String;textContent:String;style:object;value:String"},
        {"DOMTokenList", "add(token)|void;remove(token)|void;toggle(token)|boolean;contains(token)|boolean"},
    };
    default: return {};
    }
}

QStringList keywords(Lang lang) {
    switch (lang) {
    case Lang::Cpp: return QString("alignas auto bool break case catch char class const constexpr continue default delete do double else enum "
                                   "explicit extern false float for friend goto if inline int long namespace new nullptr operator override private "
                                   "protected public return short signed sizeof static static_cast dynamic_cast struct switch template this throw true "
                                   "try typedef typename union unsigned using virtual void volatile while std::cout std::cin std::endl std::string "
                                   "std::vector std::map std::make_unique std::make_shared std::move include printf").split(' ');
    case Lang::C: return QString("auto break case char const continue default do double else enum extern float for goto if inline int long "
                                 "register return short signed sizeof static struct switch typedef union unsigned void volatile while include "
                                 "printf scanf malloc calloc realloc free fopen fclose fprintf fgets strlen strcpy strcmp memcpy memset NULL").split(' ');
    case Lang::Java: return QString("abstract boolean break byte case catch char class continue default do double else enum extends final finally "
                                    "float for if implements import instanceof int interface long new null package private protected public return "
                                    "short static super switch synchronized this throw throws try void while true false var String System Math "
                                    "Scanner ArrayList HashMap StringBuilder Integer").split(' ');
    case Lang::Python: return QString("False None True and as assert async await break class continue def del elif else except finally for from "
                                      "global if import in is lambda nonlocal not or pass raise return try while with yield self print len range "
                                      "input int str float list dict set tuple open enumerate zip isinstance super sorted min max sum abs map "
                                      "filter __init__ __name__ __main__").split(' ');
    case Lang::JavaScript: return QString("async await break case catch class const continue debugger default delete do else export extends false "
                                          "finally for function if import in instanceof let new null return super switch this throw true try "
                                          "typeof undefined var void while yield console document window require module exports Promise JSON Math").split(' ');
    default: return {};
    }
}
} // namespace

QStringList CodeIntel::pythonInterpreters(const QString& projectDir) {
    return projectPythonInterpreters(projectDir);
}

// ───────────────────────── Setup ─────────────────────────

CodeIntel::Lang CodeIntel::langForSuffix(const QString& raw) {
    const QString s = raw.toLower();
    if (s == "c") return Lang::C;
    if (QStringList{"cpp", "cc", "cxx", "c++", "hpp", "hh", "hxx", "h", "ino"}.contains(s)) return Lang::Cpp;
    if (s == "java") return Lang::Java;
    if (s == "py" || s == "pyw" || s == "pyi") return Lang::Python;
    if (QStringList{"js", "mjs", "cjs", "jsx", "ts", "tsx"}.contains(s)) return Lang::JavaScript;
    if (QStringList{"html", "htm", "xhtml"}.contains(s)) return Lang::Html;
    if (QStringList{"css", "scss", "sass", "less"}.contains(s)) return Lang::Css;
    if (QStringList{"go", "rs", "php", "rb", "kt", "kts", "swift", "cs", "fs", "fsx", "scala", "sc",
                    "lua", "sh", "bash", "zsh", "sql", "r", "pl", "dart", "ex", "exs", "erl", "hs",
                    "clj", "cljs", "groovy", "vue", "svelte", "astro", "json", "jsonc", "yaml", "yml",
                    "toml", "md", "markdown"}.contains(s)) return Lang::Generic;
    return Lang::Unknown;
}

void CodeIntel::setFile(const QString& path) {
    const QFileInfo info(path);
    m_path = info.absoluteFilePath();
    m_dir = info.absolutePath();
    m_lang = langForSuffix(info.suffix());
    m_stale = true;
}

const CodeIntel::FileIndex* CodeIntel::indexFile(const QString& path) const {
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > 2 * 1024 * 1024) return nullptr;
    auto it = m_cache.find(info.absoluteFilePath());
    if (it != m_cache.end() && it->modified == info.lastModified() && it->size == info.size()) return &it->index;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return nullptr;
    Lang lang = langForSuffix(info.suffix());
    if (lang == Lang::C && m_lang == Lang::Cpp) lang = Lang::Cpp;
    Cached c{info.lastModified(), info.size(), parse(QString::fromUtf8(file.readAll()), info.absolutePath(), lang)};
    return &m_cache.insert(info.absoluteFilePath(), c).value().index;
}

void CodeIntel::reindex(const QString& text) {
    m_stale = false;
    m_classes.clear();
    m_globals.clear();
    m_modules.clear();
    m_aliases.clear();
    m_words.clear();
    m_clean = stripCode(text, m_lang);
    const FileIndex self = parse(text, m_dir, m_lang);

    // Built-in library types first, so project classes with the same name win.
    for (const auto& spec : builtinSpecs(m_lang)) {
        ClassInfo cls;
        cls.name = spec.cls;
        for (const QString& entry : QString(spec.members).split(';', Qt::SkipEmptyParts)) {
            const int bar = entry.indexOf('|');
            if (bar >= 0) {
                const QString sig = entry.left(bar);
                cls.members.push_back({sig.left(sig.indexOf('(')), "method", sig, entry.mid(bar + 1)});
            } else {
                const int colon = entry.indexOf(':');
                cls.members.push_back({entry.left(colon), "field", entry.left(colon) + " : " + entry.mid(colon + 1), entry.mid(colon + 1)});
            }
        }
        m_classes.insert(cls.name, cls);
    }

    // Walk includes / imports breadth-first (bounded so huge trees stay fast).
    QStringList queue = self.deps;
    QSet<QString> seen{m_path};
    // Keep copies here: indexFile() inserts into m_cache, and QHash rehashing can
    // invalidate pointers returned for earlier dependencies as more imports load.
    QVector<FileIndex> deps;
    while (!queue.isEmpty() && seen.size() < 60) {
        const QString p = QFileInfo(queue.takeFirst()).absoluteFilePath();
        if (seen.contains(p)) continue;
        seen.insert(p);
        if (const FileIndex* idx = indexFile(p)) {
            deps.push_back(*idx);
            queue += idx->deps;
        }
    }
    for (const FileIndex& idx : deps) {
        for (auto it = idx.classes.begin(); it != idx.classes.end(); ++it) {
            ClassInfo& target = m_classes[it.key()];
            if (target.name.isEmpty()) target = it.value();
            else for (const auto& m : it->members) addUnique(target.members, m);
        }
        for (const auto& g : idx.globals) addUnique(m_globals, g);
    }
    for (auto it = self.classes.begin(); it != self.classes.end(); ++it) {
        ClassInfo& target = m_classes[it.key()];
        if (target.name.isEmpty()) target = it.value();
        else {
            // Header declared it, this .cpp defines more: merge.
            if (target.bases.isEmpty()) target.bases = it->bases;
            for (const auto& m : it->members) addUnique(target.members, m);
        }
    }
    for (const auto& g : self.globals) addUnique(m_globals, g);
    m_modules = self.modules;
    m_aliases = self.aliases;

    // Every identifier in the document is also offered (like VS Code's word-based suggestions).
    static const QRegularExpression word("\\b[A-Za-z_][A-Za-z0-9_]*\\b");
    QSet<QString> words;
    auto it = word.globalMatch(m_clean);
    while (it.hasNext() && words.size() < 3000) words.insert(it.next().captured());
    m_words = words.values();
    m_words.sort(Qt::CaseInsensitive);
}

CodeIntel::FileIndex CodeIntel::parse(const QString& text, const QString& dir, Lang lang) const {
    FileIndex out;
    const QString clean = stripCode(text, lang);
    if (isCLike(lang)) parseCLike(text, clean, dir, lang, out);
    else if (lang == Lang::Python) parsePython(text, clean, dir, out);
    else if (lang == Lang::JavaScript) parseJs(text, clean, dir, out);
    else if (lang == Lang::Html || lang == Lang::Css) parseHtmlCss(text, dir, lang, out);
    return out;
}

// ───────────────────────── C / C++ / Java ─────────────────────────

void CodeIntel::parseCLike(const QString& raw, const QString& clean, const QString& dir, Lang lang, FileIndex& out) const {
    // Includes and imports.
    if (lang != Lang::Java) {
        static const QRegularExpression inc("^\\s*#\\s*include\\s*[\"<]([^\">]+)[\">]", QRegularExpression::MultilineOption);
        auto it = inc.globalMatch(raw);
        while (it.hasNext()) {
            const QString name = it.next().captured(1);
            QStringList searchDirs{dir, dir + "/include", dir + "/../include", dir + "/src", dir + "/.."};
            searchDirs << cIncludePaths(dir);
            for (const QString& base : searchDirs) {
                const QString p = QDir(base).absoluteFilePath(name);
                if (QFileInfo(p).isFile()) { out.deps << p; break; }
            }
        }
        // A .cpp usually has a matching header with the class declaration.
    } else {
        static const QRegularExpression pkg("^\\s*package\\s+([\\w.]+)\\s*;", QRegularExpression::MultilineOption);
        QString root = dir;
        const auto pm = pkg.match(raw);
        if (pm.hasMatch()) {
            QDir d(dir);
            for (int i = 0; i < pm.captured(1).count('.') + 1; ++i) d.cdUp();
            root = d.absolutePath();
        }
        static const QRegularExpression imp("^\\s*import\\s+(?:static\\s+)?([\\w.]+?)(\\.\\*)?\\s*;", QRegularExpression::MultilineOption);
        auto it = imp.globalMatch(raw);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString rel = QString(m.captured(1)).replace('.', '/');
            if (!m.captured(2).isEmpty()) {
                for (const QFileInfo& f : QDir(root + "/" + rel).entryInfoList({"*.java"}, QDir::Files)) out.deps << f.absoluteFilePath();
            } else if (QFileInfo(root + "/" + rel + ".java").isFile()) out.deps << root + "/" + rel + ".java";
        }
        // Same package: every sibling .java file is visible.
        const auto siblings = QDir(dir).entryInfoList({"*.java"}, QDir::Files);
        for (int i = 0; i < siblings.size() && i < 40; ++i) out.deps << siblings[i].absoluteFilePath();
    }

    static const QRegularExpression modifiers("\\b(public|private|protected|signals|slots|Q_OBJECT|Q_SIGNALS|Q_SLOTS|Q_GADGET)\\b\\s*:(?!:)|"
                                              "@\\w+(\\([^)]*\\))?|\\btemplate\\s*<[^<>]*(<[^<>]*>[^<>]*)*>");
    static const QRegularExpression classRe("\\b(enum\\s+class|enum\\s+struct|class|struct|interface|enum|union)\\s+([A-Za-z_]\\w*)([^;{}()=]*)\\{");
    static const QRegularExpression methodRe("^([\\w\\s:<>,\\*&\\[\\]\\.?]*?)\\b(~?[A-Za-z_]\\w*|operator\\s*\\S+)\\s*\\(([^()]*(?:\\([^()]*\\)[^()]*)*)\\)");

    int pos = 0;
    while (true) {
        const auto m = classRe.match(clean, pos);
        if (!m.hasMatch()) break;
        const QString kindWord = m.captured(1);
        const QString name = m.captured(2);
        const QString header = m.captured(3);
        // "template <class T> class Box {" — the first hit is the template parameter; skip it.
        static const QRegularExpression nested("\\b(class|struct)\\b");
        if (nested.match(header).hasMatch() || header.contains('>') && !header.contains('<')) { pos = m.capturedStart() + 5; continue; }
        const int open = m.capturedEnd() - 1;
        const int close = matchBrace(clean, open);
        if (close < 0) { pos = m.capturedEnd(); continue; }

        ClassInfo cls;
        cls.name = name;
        QString h = header;
        h.remove(QRegularExpression("<[^<>]*>"));
        h.replace(':', ' ').replace(',', ' ');
        static const QSet<QString> skip{"public", "private", "protected", "virtual", "extends", "implements", "final", "sealed", "permits", "abstract"};
        for (QString b : h.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts)) {
            b = baseType(b);
            if (!skip.contains(b) && isIdent(b) && b != name) cls.bases << b;
        }

        QString body = flatten(clean.mid(open + 1, close - open - 1));
        if (kindWord.startsWith("enum")) {
            // Enum constants (Java enums may continue with ';' + members).
            const QString constants = body.section(';', 0, 0);
            for (QString c : constants.split(',', Qt::SkipEmptyParts)) {
                c = c.section('=', 0, 0).section('(', 0, 0).trimmed();
                if (isIdent(c)) cls.members.push_back({c, "field", c + " : " + name, name});
            }
            body = body.section(';', 1);
        }
        body.replace(modifiers, " ");
        for (QString st : body.split(';', Qt::SkipEmptyParts)) {
            st = st.simplified();
            if (st.isEmpty() || st.startsWith("using ") || st.startsWith("typedef ") || st.startsWith("friend ")
                || st.startsWith("class ") || st.startsWith("struct ") || st.startsWith("return")) continue;
            const int eq = st.indexOf('=');
            const int paren = st.indexOf('(');
            if (paren >= 0 && (eq < 0 || paren < eq)) {
                const auto mm = methodRe.match(st);
                if (!mm.hasMatch()) continue;
                const QString mname = mm.captured(2).trimmed();
                const QString ret = cleanType(mm.captured(1));
                if (notNames().contains(mname) || mname == name || mname == "~" + name || mname.startsWith("operator")) continue;
                if (ret.isEmpty() && lang != Lang::JavaScript) continue;  // macro call, not a method
                addUnique(cls.members, {mname, "method", mname + "(" + mm.captured(3).simplified() + ")" + (ret.isEmpty() ? "" : "  → " + ret), ret});
            } else {
                QString decl = (eq >= 0 ? st.left(eq) : st).trimmed();
                decl.remove(QRegularExpression("\\[[^\\]]*\\]"));  // arrays
                decl.remove(QRegularExpression(":\\s*\\d+\\s*$"));  // bit fields
                const QStringList parts = decl.split(',');
                const QString first = cleanType(parts.value(0));
                const int sp = first.lastIndexOf(QRegularExpression("[\\s\\*&]"));
                if (sp <= 0) continue;
                const QString type = first.left(sp + 1).trimmed();
                QStringList names{first.mid(sp + 1).trimmed()};
                for (int k = 1; k < parts.size(); ++k) names << QString(parts[k]).remove('*').remove('&').trimmed();
                for (const QString& n : names)
                    if (isIdent(n) && !notNames().contains(n)) addUnique(cls.members, {n, "field", n + " : " + type, type});
            }
        }
        if (!out.classes.contains(name) || out.classes[name].members.isEmpty()) out.classes.insert(name, cls);

        // typedef struct { ... } Alias;
        static const QRegularExpression alias("^\\s*(\\w+)\\s*;");
        const auto am = alias.match(clean.mid(close + 1, 80));
        if (am.hasMatch() && clean.mid(qMax(0, m.capturedStart() - 12), 12).contains("typedef")) {
            ClassInfo a = cls; a.name = am.captured(1);
            out.classes.insert(a.name, a);
        }
        pos = m.capturedEnd();
    }
    // C: anonymous "typedef struct { ... } Name;"
    static const QRegularExpression anon("typedef\\s+struct\\s*\\{");
    auto an = anon.globalMatch(clean);
    while (an.hasNext()) {
        const auto m = an.next();
        const int close = matchBrace(clean, m.capturedEnd() - 1);
        if (close < 0) continue;
        static const QRegularExpression alias("^\\s*(\\w+)\\s*;");
        const auto am = alias.match(clean.mid(close + 1, 80));
        if (!am.hasMatch()) continue;
        ClassInfo cls; cls.name = am.captured(1);
        for (QString st : flatten(clean.mid(m.capturedEnd(), close - m.capturedEnd())).split(';', Qt::SkipEmptyParts)) {
            st = cleanType(st);
            const int sp = st.lastIndexOf(QRegularExpression("[\\s\\*&]"));
            if (sp > 0 && isIdent(st.mid(sp + 1).trimmed()))
                cls.members.push_back({st.mid(sp + 1).trimmed(), "field", st.mid(sp + 1).trimmed() + " : " + st.left(sp + 1).trimmed(), st.left(sp + 1).trimmed()});
        }
        out.classes.insert(cls.name, cls);
    }

    // C++ out-of-class definitions: "ReturnType Class::method(params)"
    if (lang == Lang::Cpp) {
        static const QRegularExpression def("([\\w:<>\\*&]+)\\s+[\\*&]*\\s*(\\w+)::(~?\\w+)\\s*\\(([^()]*)\\)");
        auto it = def.globalMatch(clean);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString cls = m.captured(2), name = m.captured(3), ret = cleanType(m.captured(1));
            if (name == cls || name.startsWith('~') || cls == "std") continue;
            ClassInfo& info = out.classes[cls];
            if (info.name.isEmpty()) info.name = cls;
            addUnique(info.members, {name, "method", name + "(" + m.captured(4).simplified() + ")  → " + ret, ret});
        }
    }

    // Top level: free functions and global variables (namespace / extern "C" blocks are transparent).
    QString top = clean;
    static const QRegularExpression ns("\\b(namespace\\s*[\\w:]*|extern\\s+\"\\s*\")\\s*\\{");
    auto nit = ns.globalMatch(top);
    QVector<QPair<int, int>> transparent;
    while (nit.hasNext()) {
        const auto m = nit.next();
        const int close = matchBrace(top, m.capturedEnd() - 1);
        if (close > 0) transparent.push_back({m.capturedEnd() - 1, close});
    }
    for (const auto& t : transparent) { top[t.first] = ' '; top[t.second] = ' '; }
    if (lang != Lang::Java) {
        for (QString st : flatten(top).split(';', Qt::SkipEmptyParts)) {
            st = st.simplified();
            static const QRegularExpression skipStart("^(class|struct|enum|union|interface|typedef|using|namespace|template|return|extern)\\b");
            if (st.isEmpty() || skipStart.match(st).hasMatch()) continue;
            const int eq = st.indexOf('='), paren = st.indexOf('(');
            if (paren >= 0 && (eq < 0 || paren < eq)) {
                const auto mm = methodRe.match(st);
                if (!mm.hasMatch()) continue;
                const QString fname = mm.captured(2).trimmed(), ret = cleanType(mm.captured(1));
                if (ret.isEmpty() || notNames().contains(fname) || fname.contains("::")) continue;
                addUnique(out.globals, {fname, "function", fname + "(" + mm.captured(3).simplified() + ")  → " + ret, ret});
            } else {
                const QString decl = cleanType(eq >= 0 ? st.left(eq) : st);
                const int sp = decl.lastIndexOf(QRegularExpression("[\\s\\*&]"));
                if (sp <= 0) continue;
                const QString n = decl.mid(sp + 1).trimmed();
                if (isIdent(n)) addUnique(out.globals, {n, "variable", n + " : " + decl.left(sp + 1).trimmed(), decl.left(sp + 1).trimmed()});
            }
        }
    }
}

// ───────────────────────── Python ─────────────────────────

void CodeIntel::parsePython(const QString& raw, const QString& clean, const QString& dir, FileIndex& out) const {
    auto resolveModule = [&](QString mod) -> QString {
        QString base = dir;
        int dots = 0;
        while (mod.startsWith('.')) { mod.remove(0, 1); ++dots; }
        const QString rel = mod.replace('.', '/');
        QStringList roots;
        if (dots > 0) {
            QDir d(base);
            for (int i = 1; i < dots; ++i) d.cdUp();
            roots << d.absolutePath();
        } else {
            roots << base;
            // Prefer the workspace's own virtual environment, since that is the
            // interpreter most likely used to run the project.
            QDir ancestor(base);
            for (int depth = 0; depth < 12; ++depth) {
                for (const QString& envName : {QStringLiteral(".venv"), QStringLiteral("venv")}) {
                    const QString env = ancestor.absoluteFilePath(envName);
                    roots << env + "/Lib/site-packages";
                    roots << env + "/lib/site-packages";
                    const QDir lib(env + "/lib");
                    for (const QString& version : lib.entryList({"python*"}, QDir::Dirs | QDir::NoDotAndDotDot))
                        roots << lib.absoluteFilePath(version + "/site-packages");
                }
                const QString parent = ancestor.absolutePath();
                if (!ancestor.cdUp() || ancestor.absolutePath() == parent) break;
            }
            roots << pythonImportPaths(dir);
            QDir project(base);
            for (int depth = 0; depth < 12; ++depth) {
                QFile settingsFile(project.absoluteFilePath(".vscode/settings.json"));
                if (settingsFile.open(QIODevice::ReadOnly)) {
                    const QJsonObject settings = QJsonDocument::fromJson(settingsFile.readAll()).object();
                    const QJsonArray extraPaths = settings.value("python.analysis.extraPaths").toArray();
                    for (const QJsonValue& entry : extraPaths) {
                        QString path = entry.toString();
                        path.replace("${workspaceFolder}", project.absolutePath());
                        if (QDir::isRelativePath(path)) path = project.absoluteFilePath(path);
                        roots << path;
                    }
                }
                QFile pyrightFile(project.absoluteFilePath("pyrightconfig.json"));
                if (pyrightFile.open(QIODevice::ReadOnly)) {
                    const QJsonArray extraPaths = QJsonDocument::fromJson(pyrightFile.readAll()).object().value("extraPaths").toArray();
                    for (const QJsonValue& entry : extraPaths) {
                        QString path = entry.toString();
                        if (QDir::isRelativePath(path)) path = project.absoluteFilePath(path);
                        roots << path;
                    }
                }
                const QString before = project.absolutePath();
                if (!project.cdUp() || project.absolutePath() == before) break;
            }
        }
        for (const QString& root : roots) {
            for (const QString& candidate : {rel + ".py", rel + ".pyi", rel + "/__init__.py", rel + "/__init__.pyi"}) {
                const QString path = QDir(root).absoluteFilePath(candidate);
                if (!rel.isEmpty() && QFileInfo(path).isFile()) return QFileInfo(path).absoluteFilePath();
            }
        }
        return {};
    };
    static const QSet<QString> builtinModules{"math", "os", "sys", "random", "time", "json", "re"};

    static const QRegularExpression importRe("^\\s*import\\s+(.+)$", QRegularExpression::MultilineOption);
    auto it = importRe.globalMatch(raw);
    while (it.hasNext()) {
        for (QString part : it.next().captured(1).split(',')) {
            part = part.simplified();
            const QString mod = part.section(' ', 0, 0);
            const QString alias = part.contains(" as ") ? part.section(" as ", 1).trimmed() : mod;
            const QString path = resolveModule(mod);
            if (!path.isEmpty()) { out.deps << path; out.modules.insert(alias, path); }
            else if (builtinModules.contains(mod)) out.modules.insert(alias, "builtin:" + mod);
        }
    }
    static const QRegularExpression fromRe("^\\s*from\\s+(\\.*[\\w.]*)\\s+import\\s+([^\\n#]+)", QRegularExpression::MultilineOption);
    it = fromRe.globalMatch(raw);
    while (it.hasNext()) {
        const auto match = it.next();
        const QString module = match.captured(1).trimmed();
        const QString path = resolveModule(module);
        if (!path.isEmpty()) out.deps << path;
        const QString builtinModule = module.mid(module.lastIndexOf('.') + 1);
        for (QString imported : match.captured(2).split(',')) {
            imported = imported.trimmed();
            if (imported.isEmpty() || imported == "*" || imported.startsWith('(')) continue;
            const QString symbol = imported.section(" as ", 0, 0).trimmed();
            const QString alias = imported.contains(" as ") ? imported.section(" as ", 1).trimmed() : symbol;
            const QString submodule = resolveModule(module + "." + symbol);
            if (!submodule.isEmpty()) {
                out.deps << submodule;
                out.modules.insert(alias, submodule);
            } else {
                out.aliases.insert(alias, symbol);
            }
            if (path.isEmpty() && builtinModules.contains(builtinModule)) {
                const QString clsName = "module:" + builtinModule;
                for (const BuiltinSpec& spec : builtinSpecs(Lang::Python)) {
                    if (QString::fromLatin1(spec.cls) != clsName) continue;
                    for (const QString& entry : QString::fromLatin1(spec.members).split(';', Qt::SkipEmptyParts)) {
                        const QString member = entry.section('(', 0, 0).section(':', 0, 0);
                        if (member != symbol) continue;
                        const bool function = entry.contains('(');
                        out.globals.push_back({alias, function ? "function" : "variable", alias + (function ? entry.mid(member.size()) : ""), entry.section('|', 1)});
                        break;
                    }
                }
            }
        }
    }

    static const QRegularExpression classRe("^(\\s*)class\\s+(\\w+)\\s*(?:\\(([^)]*)\\))?\\s*:");
    static const QRegularExpression defRe("^(\\s*)(?:async\\s+)?def\\s+(\\w+)\\s*\\(([^)]*)\\)?\\s*(?:->\\s*([\\w.\\[\\], ]+))?");
    static const QRegularExpression selfRe("self\\.(\\w+)\\s*(?::\\s*([\\w.\\[\\]]+))?\\s*=(?!=)\\s*([A-Za-z_][\\w.]*\\s*\\(|\\[|\\{|\")?");
    static const QRegularExpression assignRe("^(\\s*)([A-Za-z_]\\w*)\\s*(?::\\s*([\\w.\\[\\]]+))?\\s*(=(?!=)\\s*([A-Za-z_][\\w.]*\\s*\\(|\\[|\\{|\")?)?");

    auto literalType = [](const QString& v) -> QString {
        if (v.startsWith('[')) return "list";
        if (v.startsWith('{')) return "dict";
        if (v.startsWith('"')) return "str";
        if (v.endsWith('(')) return QString(v).remove('(').trimmed();
        return {};
    };
    auto params = [](QString p) {
        QStringList ps = p.split(',', Qt::SkipEmptyParts);
        if (!ps.isEmpty() && (ps.first().trimmed() == "self" || ps.first().trimmed() == "cls")) ps.removeFirst();
        for (auto& x : ps) x = x.trimmed();
        return ps.join(", ");
    };

    struct Open { int indent; QString name; int bodyIndent; };
    QVector<Open> stack;
    const QStringList lines = clean.split('\n');
    for (const QString& line : lines) {
        if (line.trimmed().isEmpty()) continue;
        int indent = 0;
        while (indent < line.size() && (line[indent] == ' ' || line[indent] == '\t')) indent += line[indent] == '\t' ? 4 : 1;
        while (!stack.isEmpty() && indent <= stack.last().indent) stack.removeLast();
        if (!stack.isEmpty() && stack.last().bodyIndent < 0) stack.last().bodyIndent = indent;

        const auto cm = classRe.match(line);
        if (cm.hasMatch()) {
            ClassInfo cls;
            cls.name = cm.captured(2);
            for (QString b : cm.captured(3).split(',', Qt::SkipEmptyParts)) {
                b = b.trimmed().section('.', -1);
                if (isIdent(b) && b != "object" && !b.contains('=')) cls.bases << b;
            }
            out.classes.insert(cls.name, cls);
            stack.push_back({indent, cls.name, -1});
            continue;
        }
        const bool inClassBody = !stack.isEmpty() && indent == stack.last().bodyIndent;
        const bool inClass = !stack.isEmpty();
        const auto dm = defRe.match(line);
        if (dm.hasMatch()) {
            const QString name = dm.captured(2), ret = dm.captured(4).trimmed();
            const QString sig = name + "(" + params(dm.captured(3)) + ")" + (ret.isEmpty() ? "" : "  → " + ret);
            if (inClassBody && name != "__init__") addUnique(out.classes[stack.last().name].members, {name, "method", sig, ret});
            else if (indent == 0) addUnique(out.globals, {name, "function", sig, ret});
            if (inClass) continue;
        }
        if (inClass) {
            auto sm = selfRe.globalMatch(line);
            while (sm.hasNext()) {
                const auto f = sm.next();
                const QString type = !f.captured(2).isEmpty() ? f.captured(2) : literalType(f.captured(3));
                addUnique(out.classes[stack.first().name].members, {f.captured(1), "field", f.captured(1) + (type.isEmpty() ? "" : " : " + type), type});
            }
            if (inClassBody) {
                const auto am = assignRe.match(line);
                if (am.hasMatch() && (!am.captured(3).isEmpty() || !am.captured(4).isEmpty()) && !line.trimmed().startsWith("return")) {
                    const QString type = !am.captured(3).isEmpty() ? am.captured(3) : literalType(am.captured(5));
                    addUnique(out.classes[stack.last().name].members, {am.captured(2), "field", am.captured(2) + (type.isEmpty() ? "" : " : " + type), type});
                }
            }
        } else if (indent == 0) {
            const auto am = assignRe.match(line);
            if (am.hasMatch() && !am.captured(4).isEmpty()) {
                const QString type = !am.captured(3).isEmpty() ? am.captured(3) : literalType(am.captured(5));
                addUnique(out.globals, {am.captured(2), "variable", am.captured(2) + (type.isEmpty() ? "" : " : " + type), type});
            }
        }
    }
}

// ───────────────────────── JavaScript / TypeScript ─────────────────────────

void CodeIntel::parseJs(const QString& raw, const QString& clean, const QString& dir, FileIndex& out) const {
    auto fileForBase = [](const QString& base) -> QString {
        const QStringList candidates{base, base + ".d.ts", base + ".ts", base + ".tsx", base + ".js", base + ".mjs",
                                     base + ".cjs", base + ".jsx", base + "/index.d.ts", base + "/index.ts",
                                     base + "/index.js", base + "/index.mjs", base + "/index.cjs"};
        for (const QString& candidate : candidates)
            if (QFileInfo(candidate).isFile()) return QFileInfo(candidate).absoluteFilePath();
        return {};
    };
    auto resolve = [&](const QString& spec) -> QString {
        if (spec.startsWith('.')) return fileForBase(QDir(dir).absoluteFilePath(spec));

        // Resolve npm packages from the nearest node_modules directory upwards.
        QString normalized = spec;
        while (normalized.startsWith("/")) normalized.remove(0, 1);
        const QStringList parts = normalized.split('/', Qt::SkipEmptyParts);
        if (parts.isEmpty()) return {};
        int packageParts = 1;
        if (parts.first().startsWith('@')) packageParts = 2;
        if (parts.size() < packageParts) return {};
        QString packageName = parts.mid(0, packageParts).join('/');
        QString subpath = parts.mid(packageParts).join('/');

        QDir ancestor(dir);
        for (int depth = 0; depth < 20; ++depth) {
            const QString packageRoot = ancestor.absoluteFilePath("node_modules/" + packageName);
            if (QFileInfo(packageRoot).isDir()) {
                QString target;
                QFile packageFile(packageRoot + "/package.json");
                QJsonObject metadata;
                if (packageFile.open(QIODevice::ReadOnly))
                    metadata = QJsonDocument::fromJson(packageFile.readAll()).object();

                auto exportTarget = [](const QJsonValue& root, const QString& key) {
                    std::function<QString(const QJsonValue&, int)> choose = [&](const QJsonValue& value, int depth) -> QString {
                        if (depth > 8) return {};
                        if (value.isString()) return value.toString();
                        if (value.isArray()) {
                            for (const QJsonValue& child : value.toArray()) {
                                const QString result = choose(child, depth + 1);
                                if (!result.isEmpty()) return result;
                            }
                        }
                        if (value.isObject()) {
                            const QJsonObject object = value.toObject();
                            for (const QString& condition : {QStringLiteral("types"), QStringLiteral("import"), QStringLiteral("require"),
                                                             QStringLiteral("node"), QStringLiteral("browser"), QStringLiteral("default")}) {
                                if (object.contains(condition)) {
                                    const QString result = choose(object.value(condition), depth + 1);
                                    if (!result.isEmpty()) return result;
                                }
                            }
                        }
                        return {};
                    };
                    if (root.isObject()) {
                        const QJsonObject exports = root.toObject();
                        bool hasSubpathMap = false;
                        for (auto it = exports.constBegin(); it != exports.constEnd(); ++it) {
                            if (it.key().startsWith('.')) { hasSubpathMap = true; break; }
                        }
                        if (hasSubpathMap) return choose(exports.value(key), 0);
                    }
                    return key == "." ? choose(root, 0) : QString();
                };

                if (!subpath.isEmpty()) {
                    const QString key = "./" + subpath;
                    target = exportTarget(metadata.value("exports"), key);
                    if (target.isEmpty()) target = key;
                } else {
                    target = exportTarget(metadata.value("exports"), ".");
                    if (target.isEmpty()) {
                        for (const QString& field : {QStringLiteral("types"), QStringLiteral("typings"), QStringLiteral("module"), QStringLiteral("main")}) {
                            if (!metadata.value(field).isString()) continue;
                            target = metadata.value(field).toString();
                            break;
                        }
                    }
                    if (target.isEmpty()) target = "./index.d.ts";
                }
                if (target.startsWith("./")) target.remove(0, 2);
                const QString resolved = fileForBase(QDir(packageRoot).absoluteFilePath(target));
                if (!resolved.isEmpty() && (resolved.endsWith(".d.ts") || resolved.endsWith(".ts") || resolved.endsWith(".tsx"))) return resolved;
                if (!subpath.isEmpty()) {
                    const QString direct = fileForBase(QDir(packageRoot).absoluteFilePath(subpath));
                    if (!direct.isEmpty() && (direct.endsWith(".d.ts") || direct.endsWith(".ts") || direct.endsWith(".tsx"))) return direct;
                }

                if (subpath.isEmpty()) {
                    for (const QString& field : {QStringLiteral("types"), QStringLiteral("typings")}) {
                        const QString typeTarget = metadata.value(field).toString();
                        if (typeTarget.isEmpty()) continue;
                        const QString declarations = fileForBase(QDir(packageRoot).absoluteFilePath(typeTarget));
                        if (!declarations.isEmpty()) return declarations;
                    }
                }

                QString typesName = packageName;
                if (typesName.startsWith('@')) { typesName.remove(0, 1); typesName.replace('/', "__"); }
                else typesName = typesName.section('/', 0, 0);
                const QString typesRoot = ancestor.absoluteFilePath("node_modules/@types/" + typesName);
                if (QFileInfo(typesRoot).isDir()) {
                    QString typeTarget;
                    QFile typesPackageFile(typesRoot + "/package.json");
                    if (typesPackageFile.open(QIODevice::ReadOnly)) {
                        const QJsonObject typesMetadata = QJsonDocument::fromJson(typesPackageFile.readAll()).object();
                        typeTarget = typesMetadata.value("types").toString(typesMetadata.value("typings").toString());
                    }
                    if (typeTarget.isEmpty()) typeTarget = subpath.isEmpty() ? "index.d.ts" : subpath;
                    QString declarations = fileForBase(QDir(typesRoot).absoluteFilePath(typeTarget));
                    if (declarations.isEmpty() && !subpath.isEmpty())
                        declarations = fileForBase(QDir(typesRoot).absoluteFilePath(subpath));
                    if (!declarations.isEmpty()) return declarations;
                }
                if (!resolved.isEmpty()) return resolved;
                if (!subpath.isEmpty()) return fileForBase(QDir(packageRoot).absoluteFilePath(subpath));
            }
            const QString before = ancestor.absolutePath();
            if (!ancestor.cdUp() || ancestor.absolutePath() == before) break;
        }
        return {};
    };
    static const QRegularExpression importRe("import\\s+(?:(\\w+)\\s*,?\\s*)?(?:\\{[^}]*\\}|\\*\\s+as\\s+(\\w+))?\\s*from\\s*['\"]([^'\"]+)['\"]");
    auto it = importRe.globalMatch(raw);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString path = resolve(m.captured(3));
        if (path.isEmpty()) continue;
        out.deps << path;
        if (!m.captured(2).isEmpty()) out.modules.insert(m.captured(2), path);
        if (!m.captured(1).isEmpty()) out.modules.insert(m.captured(1), path);  // default export: module-like
    }
    static const QRegularExpression namedImportRe("import\\s*\\{([^}]*)\\}\\s*from\\s*['\"]([^'\"]+)['\"]");
    it = namedImportRe.globalMatch(raw);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString path = resolve(m.captured(2));
        if (path.isEmpty()) continue;
        out.deps << path;
        for (QString binding : m.captured(1).split(',')) {
            binding = binding.trimmed();
            if (binding.isEmpty() || binding.startsWith("type ")) continue;
            const QString symbol = binding.section(" as ", 0, 0).trimmed();
            const QString alias = binding.contains(" as ") ? binding.section(" as ", 1).trimmed() : symbol;
            if (!symbol.isEmpty() && !alias.isEmpty()) out.aliases.insert(alias, symbol);
        }
    }
    static const QRegularExpression reExportRe("export\\s*\\{([^}]*)\\}\\s*from\\s*['\"]([^'\"]+)['\"]");
    it = reExportRe.globalMatch(raw);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString path = resolve(m.captured(2));
        if (path.isEmpty()) continue;
        out.deps << path;
        for (QString binding : m.captured(1).split(',')) {
            binding = binding.trimmed();
            const QString symbol = binding.section(" as ", 0, 0).trimmed();
            const QString alias = binding.contains(" as ") ? binding.section(" as ", 1).trimmed() : symbol;
            if (!symbol.isEmpty() && !alias.isEmpty()) out.aliases.insert(alias, symbol);
        }
    }
    static const QRegularExpression exportAllRe("export\\s+\\*\\s+from\\s*['\"]([^'\"]+)['\"]");
    it = exportAllRe.globalMatch(raw);
    while (it.hasNext()) {
        const QString path = resolve(it.next().captured(1));
        if (!path.isEmpty()) out.deps << path;
    }
    static const QRegularExpression exportAliasRe("export\\s*\\{([^}]+)\\}(?!\\s*from)");
    it = exportAliasRe.globalMatch(raw);
    while (it.hasNext()) {
        for (QString binding : it.next().captured(1).split(',')) {
            binding = binding.trimmed();
            const QString symbol = binding.section(" as ", 0, 0).trimmed();
            const QString alias = binding.contains(" as ") ? binding.section(" as ", 1).trimmed() : symbol;
            if (!symbol.isEmpty() && !alias.isEmpty()) out.aliases.insert(alias, symbol);
        }
    }
    static const QRegularExpression requireRe("(?:const|let|var)\\s+(\\w+|\\{[^}]*\\})\\s*=\\s*require\\(\\s*['\"]([^'\"]+)['\"]\\s*\\)");
    it = requireRe.globalMatch(raw);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString path = resolve(m.captured(2));
        if (path.isEmpty()) continue;
        out.deps << path;
        if (!m.captured(1).startsWith('{')) out.modules.insert(m.captured(1), path);
        else {
            for (QString binding : m.captured(1).mid(1, m.captured(1).size() - 2).split(',')) {
                binding = binding.trimmed();
                if (binding.isEmpty()) continue;
                const QString symbol = binding.section(':', 0, 0).trimmed();
                const QString alias = binding.contains(':') ? binding.section(':', 1).trimmed() : symbol;
                if (!symbol.isEmpty() && !alias.isEmpty()) out.aliases.insert(alias, symbol);
            }
        }
    }

    static const QRegularExpression classRe("\\bclass\\s+([A-Za-z_$][\\w$]*)(?:\\s*<[^>{]*>)?\\s*(?:extends\\s+([\\w$.]+))?[^{]*\\{");
    static const QRegularExpression methodRe("^(?:(?:static|async|get|set|public|private|protected|readonly|override)\\s+|\\*\\s*)*(#?[A-Za-z_$][\\w$]*)\\s*(?:<[^>]*>)?\\s*\\(([^()]*)\\)\\s*(?::\\s*([\\w$.<>\\[\\]]+))?");
    static const QRegularExpression fieldRe("^(?:(?:static|public|private|protected|readonly|declare)\\s+)*(#?[A-Za-z_$][\\w$]*)\\s*[?!]?\\s*(?::\\s*([\\w$.<>\\[\\]]+))?\\s*(?:=\\s*(new\\s+([\\w$]+))?|$)");
    static const QRegularExpression thisRe("this\\.(#?[A-Za-z_$][\\w$]*)\\s*=(?!=)\\s*(?:new\\s+([\\w$]+)|(\\[)|(['\"`]))?");

    auto m = classRe.globalMatch(clean);
    while (m.hasNext()) {
        const auto cm = m.next();
        const int open = cm.capturedEnd() - 1;
        const int close = matchBrace(clean, open);
        if (close < 0) continue;
        ClassInfo cls;
        cls.name = cm.captured(1);
        if (!cm.captured(2).isEmpty()) cls.bases << cm.captured(2).section('.', -1);
        const QString body = clean.mid(open + 1, close - open - 1);
        for (QString st : flatten(body).split(QRegularExpression("[;\\n]"), Qt::SkipEmptyParts)) {
            st = st.simplified();
            if (st.isEmpty()) continue;
            const auto mm = methodRe.match(st);
            if (mm.hasMatch()) {
                const QString name = mm.captured(1);
                if (name == "constructor" || notNames().contains(name)) continue;
                addUnique(cls.members, {name, "method", name + "(" + mm.captured(2).simplified() + ")" + (mm.captured(3).isEmpty() ? "" : "  → " + mm.captured(3)), mm.captured(3)});
                continue;
            }
            const auto fm = fieldRe.match(st);
            if (fm.hasMatch() && !notNames().contains(fm.captured(1))) {
                const QString type = !fm.captured(2).isEmpty() ? fm.captured(2) : fm.captured(4);
                addUnique(cls.members, {fm.captured(1), "field", fm.captured(1) + (type.isEmpty() ? "" : " : " + type), type});
            }
        }
        auto tf = thisRe.globalMatch(body);
        while (tf.hasNext()) {
            const auto f = tf.next();
            const QString type = !f.captured(2).isEmpty() ? f.captured(2) : !f.captured(3).isEmpty() ? "Array" : !f.captured(4).isEmpty() ? "String" : QString();
            addUnique(cls.members, {f.captured(1), "field", f.captured(1) + (type.isEmpty() ? "" : " : " + type), type});
        }
        out.classes.insert(cls.name, cls);
    }

    // Object literals: const api = { get() {}, url: "..." }  →  api. lists get, url
    static const QRegularExpression objRe("(?:(?:const|let|var)\\s+([A-Za-z_$][\\w$]*)\\s*=\\s*\\{|(?:module\\.)?exports\\s*=\\s*\\{|export\\s+default\\s*\\{)");
    auto om = objRe.globalMatch(clean);
    while (om.hasNext()) {
        const auto o = om.next();
        const int close = matchBrace(clean, o.capturedEnd() - 1);
        if (close < 0) continue;
        ClassInfo cls;
        cls.name = "{" + (o.captured(1).isEmpty() ? QString("exports") : o.captured(1)) + "}";
        static const QRegularExpression entry("(?:^|[,\\n])\\s*(?:async\\s+)?([A-Za-z_$][\\w$]*)\\s*(\\(|:\\s*(?:async\\s*)?(?:function\\b|\\([^)]*\\)\\s*=>|\\w+\\s*=>)|:|,|\\n)");
        auto e = entry.globalMatch(flatten(clean.mid(o.capturedEnd(), close - o.capturedEnd())));
        while (e.hasNext()) {
            const auto x = e.next();
            const bool fn = x.captured(2).startsWith('(') || x.captured(2).contains("function") || x.captured(2).contains("=>");
            addUnique(cls.members, {x.captured(1), fn ? "method" : "field", x.captured(1) + (fn ? "()" : ""), {}});
        }
        out.classes.insert(cls.name, cls);
        if (o.captured(1).isEmpty()) for (const auto& mbr : cls.members) addUnique(out.globals, {mbr.name, mbr.kind == "method" ? "function" : "variable", mbr.detail, {}});
    }

    // Top level functions and variables.
    static const QRegularExpression fnRe("(?:export\\s+)?(?:default\\s+)?(?:declare\\s+)?(?:async\\s+)?function\\s*\\*?\\s*([A-Za-z_$][\\w$]*)\\s*\\(([^()]*)\\)");
    static const QRegularExpression arrowRe("(?:export\\s+)?(?:declare\\s+)?(?:const|let|var)\\s+([A-Za-z_$][\\w$]*)\\s*(?::[^=]+)?=\\s*(?:async\\s*)?(?:function\\s*\\(([^()]*)\\)|\\(([^()]*)\\)\\s*(?::\\s*[\\w<>\\[\\]]+)?\\s*=>|([A-Za-z_$][\\w$]*)\\s*=>)");
    static const QRegularExpression varRe("(?:export\\s+)?(?:declare\\s+)?(?:const|let|var)\\s+([A-Za-z_$][\\w$]*)\\s*(?::\\s*([\\w$.<>\\[\\]]+))?\\s*(?:=\\s*(?:new\\s+([\\w$.]+)|(\\[)|(['\"`])|(\\{)))?");
    const QString top = flatten(clean);
    auto f = fnRe.globalMatch(top);
    while (f.hasNext()) { const auto x = f.next(); addUnique(out.globals, {x.captured(1), "function", x.captured(1) + "(" + x.captured(2).simplified() + ")", {}}); }
    auto a = arrowRe.globalMatch(top);
    QSet<QString> fnNames;
    while (a.hasNext()) {
        const auto x = a.next();
        const QString p = !x.captured(2).isEmpty() ? x.captured(2) : !x.captured(3).isEmpty() ? x.captured(3) : x.captured(4);
        fnNames.insert(x.captured(1));
        addUnique(out.globals, {x.captured(1), "function", x.captured(1) + "(" + p.simplified() + ")", {}});
    }
    auto v = varRe.globalMatch(clean);  // locals inside functions too: useful for words + types
    while (v.hasNext()) {
        const auto x = v.next();
        if (fnNames.contains(x.captured(1))) continue;
        QString type = !x.captured(2).isEmpty() ? x.captured(2) : x.captured(3).section('.', -1);
        if (!x.captured(4).isEmpty()) type = "Array";
        if (!x.captured(5).isEmpty()) type = "String";
        if (!x.captured(6).isEmpty()) type = "{" + x.captured(1) + "}";
        addUnique(out.globals, {x.captured(1), "variable", x.captured(1) + (type.isEmpty() || type.startsWith('{') ? "" : " : " + type), type});
    }

    // CommonJS export assignments are the public API used by many npm packages.
    static const QRegularExpression commonJsRe("(?:module\\.exports|exports)\\.([A-Za-z_$][\\w$]*)\\s*=\\s*(?:async\\s*)?(?:function\\s*\\(([^()]*)\\)|(?:\\([^)]*\\)|[\\w$]+)\\s*=>|new\\s+([\\w$.]+)|([^;\\n]+))");
    auto ce = commonJsRe.globalMatch(top);
    while (ce.hasNext()) {
        const auto x = ce.next();
        const QString matched = top.mid(x.capturedStart(), x.capturedLength());
        const bool function = matched.contains("function") || matched.contains("=>");
        const QString type = x.captured(3);
        addUnique(out.globals, {x.captured(1), function ? "function" : "variable",
                                x.captured(1) + (function ? "(" + x.captured(2).simplified() + ")" : ""), type});
    }
}

// ───────────────────────── HTML / CSS ─────────────────────────

void CodeIntel::parseHtmlCss(const QString& raw, const QString& dir, Lang lang, FileIndex& out) const {
    auto addNamed = [&](const QString& name, const QString& kind) {
        if (name.isEmpty()) return;
        for (const CodeSymbol& existing : out.globals)
            if (existing.name == name && existing.kind == kind) return;
        out.globals.push_back({name, kind, kind + " " + name, {}});
    };

    if (lang == Lang::Html) {
        QString htmlSource = raw;
        htmlSource.remove(QRegularExpression("<!--[\\s\\S]*?-->") );
        static const QStringList tags{
            "a", "abbr", "address", "area", "article", "aside", "audio", "b", "base", "blockquote", "body", "br", "button",
            "canvas", "caption", "cite", "code", "col", "colgroup", "data", "datalist", "dd", "del", "details", "dfn", "dialog",
            "div", "dl", "dt", "em", "embed", "fieldset", "figcaption", "figure", "footer", "form", "h1", "h2", "h3", "h4", "h5",
            "h6", "head", "header", "hr", "html", "i", "iframe", "img", "input", "ins", "kbd", "label", "legend", "li", "link",
            "main", "map", "mark", "meta", "meter", "nav", "noscript", "object", "ol", "optgroup", "option", "output", "p", "param",
            "picture", "pre", "progress", "q", "rp", "rt", "ruby", "s", "samp", "script", "search", "section", "select", "slot",
            "small", "source", "span", "strong", "style", "sub", "summary", "sup", "table", "tbody", "td", "template", "textarea",
            "tfoot", "th", "thead", "time", "title", "tr", "track", "u", "ul", "var", "video", "wbr"
        };
        static const QStringList attributes{
            "accept", "action", "alt", "aria-label", "autofocus", "checked", "class", "cols", "colspan", "controls",
            "disabled", "download", "for", "height", "hidden", "href", "id", "max", "maxlength", "method", "min", "multiple",
            "name", "placeholder", "readonly", "rel", "required", "role", "rows", "rowspan", "selected", "src", "srcset", "style",
            "tabindex", "target", "title", "type", "value", "width"
        };
        for (const QString& tag : tags) addNamed(tag, "tag");
        for (const QString& attr : attributes) addNamed(attr, "attribute");

        static const QRegularExpression tagRe("<\\s*([A-Za-z][\\w:-]*)");
        auto tagIt = tagRe.globalMatch(htmlSource);
        while (tagIt.hasNext()) addNamed(tagIt.next().captured(1).toLower(), "tag");
        static const QRegularExpression attrRe("\\b([A-Za-z_:][A-Za-z0-9_.:-]*)\\s*=");
        auto attrIt = attrRe.globalMatch(htmlSource);
        while (attrIt.hasNext()) addNamed(attrIt.next().captured(1), "attribute");

        static const QRegularExpression classRe("\\bclass\\s*=\\s*['\"]([^'\"]*)['\"]", QRegularExpression::CaseInsensitiveOption);
        auto classIt = classRe.globalMatch(htmlSource);
        while (classIt.hasNext())
            for (const QString& name : classIt.next().captured(1).split(QRegularExpression("\\s+"), Qt::SkipEmptyParts)) addNamed(name, "class");
        static const QRegularExpression idRe("\\bid\\s*=\\s*['\"]([^'\"]+)['\"]", QRegularExpression::CaseInsensitiveOption);
        auto idIt = idRe.globalMatch(htmlSource);
        while (idIt.hasNext()) addNamed(idIt.next().captured(1).trimmed(), "id");

        static const QRegularExpression cssRef("<(?:link)\\b[^>]*\\bhref\\s*=\\s*['\"]([^'\"]+\\.css(?:\\?[^'\"]*)?)['\"]", QRegularExpression::CaseInsensitiveOption);
        auto cssIt = cssRef.globalMatch(htmlSource);
        while (cssIt.hasNext()) {
            QString ref = cssIt.next().captured(1).section('?', 0, 0);
            if (ref.startsWith("http:") || ref.startsWith("https:") || ref.startsWith("//") || ref.startsWith("data:")) continue;
            const QString path = QFileInfo(QDir(dir).absoluteFilePath(ref)).absoluteFilePath();
            if (QFileInfo(path).isFile()) out.deps << path;
        }
        return;
    }

    const QString clean = stripCode(raw, lang);
    static const QStringList properties{
        "align-items", "animation", "background", "background-color", "border", "border-radius", "box-shadow", "color", "display",
        "filter", "flex", "flex-direction", "flex-wrap", "font-family", "font-size", "font-weight", "gap", "grid-template-columns",
        "height", "justify-content", "left", "line-height", "margin", "max-width", "min-height", "opacity", "overflow", "padding",
        "position", "right", "text-align", "text-decoration", "transform", "transition", "width", "z-index"
    };
    for (const QString& property : properties) addNamed(property, "property");
    for (const QString& value : {QStringLiteral("absolute"), QStringLiteral("auto"), QStringLiteral("block"), QStringLiteral("border-box"),
                                 QStringLiteral("center"), QStringLiteral("column"), QStringLiteral("flex"), QStringLiteral("grid"),
                                 QStringLiteral("hidden"), QStringLiteral("inherit"), QStringLiteral("inline-block"), QStringLiteral("none"),
                                 QStringLiteral("relative"), QStringLiteral("row"), QStringLiteral("space-between"), QStringLiteral("transparent"),
                                 QStringLiteral("unset"), QStringLiteral("visible")}) addNamed(value, "value");
    static const QRegularExpression selectorRe("(?:^|[\\s,>+~])([.#][A-Za-z_][\\w-]*)", QRegularExpression::MultilineOption);
    auto selectorIt = selectorRe.globalMatch(clean);
    while (selectorIt.hasNext()) {
        const QString selector = selectorIt.next().captured(1);
        addNamed(selector.mid(1), selector.startsWith('.') ? "class" : "id");
    }
    static const QRegularExpression propertyRe("(?:^|[;{])\\s*([A-Za-z-][\\w-]*)\\s*:", QRegularExpression::MultilineOption);
    auto propertyIt = propertyRe.globalMatch(clean);
    while (propertyIt.hasNext()) addNamed(propertyIt.next().captured(1), "property");
    static const QRegularExpression importRe("@import\\s+(?:url\\()?\\s*['\"]?([^'\")\\s;]+)", QRegularExpression::CaseInsensitiveOption);
    auto importIt = importRe.globalMatch(raw);
    while (importIt.hasNext()) {
        const QString ref = importIt.next().captured(1);
        if (ref.startsWith("http:") || ref.startsWith("https:") || ref.startsWith("//") || ref.startsWith("data:")) continue;
        const QString path = QFileInfo(QDir(dir).absoluteFilePath(ref)).absoluteFilePath();
        if (QFileInfo(path).isFile()) out.deps << path;
    }
    // Pair a stylesheet with nearby markup so CSS selector completion can use
    // the class and id names that the page actually declares.
    QDir nearby(dir);
    for (int depth = 0; depth < 3; ++depth) {
        const auto pages = nearby.entryInfoList({"*.html", "*.htm", "*.xhtml"}, QDir::Files, QDir::Name);
        for (int i = 0; i < pages.size() && i < 30; ++i) out.deps << pages[i].absoluteFilePath();
        const QString before = nearby.absolutePath();
        if (!nearby.cdUp() || nearby.absolutePath() == before) break;
    }
}

// ───────────────────────── Queries ─────────────────────────

const CodeIntel::ClassInfo* CodeIntel::findClass(const QString& type) const {
    if (type.isEmpty()) return nullptr;
    auto it = m_classes.constFind(type);
    if (it != m_classes.constEnd()) return &it.value();
    const QString b = baseType(type);
    it = m_classes.constFind(b);
    if (it != m_classes.constEnd()) return &it.value();
    if (m_lang == Lang::JavaScript && b.endsWith("[]")) return findClass("Array");
    return nullptr;
}

QVector<CodeSymbol> CodeIntel::classMembers(const ClassInfo* cls) const {
    QVector<CodeSymbol> out;
    QSet<QString> visited;
    QVector<const ClassInfo*> todo{cls};
    while (!todo.isEmpty()) {
        const ClassInfo* c = todo.takeFirst();
        if (!c || visited.contains(c->name)) continue;
        visited.insert(c->name);
        for (const auto& m : c->members) {
            bool dup = false;
            for (const auto& o : out) if (o.name == m.name) { dup = true; break; }
            if (!dup) out.push_back(m);
        }
        for (const QString& b : c->bases) todo.push_back(findClass(b));
    }
    std::stable_sort(out.begin(), out.end(), [](const CodeSymbol& a, const CodeSymbol& b) {
        if (a.kind != b.kind) return a.kind == "method";  // methods first, like VS Code
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return out;
}

const CodeSymbol* CodeIntel::findMember(const ClassInfo* cls, const QString& name) const {
    QSet<QString> visited;
    QVector<const ClassInfo*> todo{cls};
    while (!todo.isEmpty()) {
        const ClassInfo* c = todo.takeFirst();
        if (!c || visited.contains(c->name)) continue;
        visited.insert(c->name);
        for (const auto& m : c->members) if (m.name == name) return &m;
        for (const QString& b : c->bases) todo.push_back(findClass(b));
    }
    return nullptr;
}

QVector<CodeSymbol> CodeIntel::moduleSymbols(const QString& alias) const {
    const QString target = m_modules.value(alias);
    if (target.startsWith("builtin:")) {
        if (const ClassInfo* c = findClass("module:" + target.mid(8))) return classMembers(c);
        return {};
    }
    QVector<CodeSymbol> out;
    QStringList queue{target};
    QSet<QString> seen;
    QVector<FileIndex> indexes;
    while (!queue.isEmpty() && seen.size() < 120) {
        const QString path = QFileInfo(queue.takeFirst()).absoluteFilePath();
        if (seen.contains(path)) continue;
        seen.insert(path);
        if (const FileIndex* idx = indexFile(path)) {
            indexes.push_back(*idx);
            queue += idx->deps;
        }
    }
    for (const FileIndex& idx : indexes) {
        for (const auto& c : idx.classes) if (!c.name.startsWith('{')) addUnique(out, {c.name, "class", "class " + c.name, c.name});
        for (const auto& g : idx.globals) addUnique(out, g);
        if (idx.classes.contains("{exports}")) for (const auto& m : idx.classes["{exports}"].members) addUnique(out, m);
    }
    QVector<CodeSymbol> aliasSymbols;
    for (const FileIndex& idx : indexes) {
        for (auto it = idx.aliases.begin(); it != idx.aliases.end(); ++it) {
            for (const CodeSymbol& symbol : out) {
                if (symbol.name != it.value()) continue;
                CodeSymbol exported = symbol;
                exported.name = it.key();
                if (exported.detail.startsWith(symbol.name)) exported.detail.replace(0, symbol.name.size(), exported.name);
                aliasSymbols.push_back(exported);
                break;
            }
        }
    }
    for (const CodeSymbol& symbol : aliasSymbols) addUnique(out, symbol);
    return out;
}

QString CodeIntel::enclosingClass(int pos) const {
    const QString before = m_clean.left(pos);
    if (m_lang == Lang::Python) {
        QStringList lines = before.split('\n');
        auto indentOf = [](const QString& l) { int i = 0; while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) ++i; return i; };
        int limit = lines.isEmpty() ? 0 : indentOf(lines.last());
        if (limit == 0 && lines.size() > 1) limit = 1 << 20;  // cursor at column 0 of a continued block
        static const QRegularExpression cls("^(\\s*)class\\s+(\\w+)");
        for (int i = lines.size() - 2; i >= 0; --i) {
            if (lines[i].trimmed().isEmpty()) continue;
            const int ind = indentOf(lines[i]);
            if (ind >= limit) continue;
            const auto m = cls.match(lines[i]);
            if (m.hasMatch()) return m.captured(2);
            limit = ind;
            if (limit == 0) break;
        }
        return {};
    }
    QString best;
    int bestStart = -1;
    static const QRegularExpression classRe("\\b(?:class|struct|interface)\\s+([A-Za-z_$][\\w$]*)[^;{}()=]*\\{");
    auto it = classRe.globalMatch(m_clean);
    while (it.hasNext()) {
        const auto m = it.next();
        if (m.capturedStart() > pos) break;
        const int close = matchBrace(m_clean, m.capturedEnd() - 1);
        if ((close < 0 || close > pos) && m.capturedStart() > bestStart) { best = m.captured(1); bestStart = m.capturedStart(); }
    }
    if (m_lang == Lang::Cpp) {  // inside "Ret Class::method(...) { | }"
        static const QRegularExpression def("\\b(\\w+)::~?\\w+\\s*\\([^()]*\\)[^{;]*\\{");
        auto d = def.globalMatch(m_clean);
        while (d.hasNext()) {
            const auto m = d.next();
            if (m.capturedStart() > pos) break;
            const int close = matchBrace(m_clean, m.capturedEnd() - 1);
            if ((close < 0 || close > pos) && m.capturedStart() > bestStart) { best = m.captured(1); bestStart = m.capturedStart(); }
        }
    }
    return best;
}

QString CodeIntel::resolveVariableType(const QString& name, int pos) const {
    if (name == "this" || name == "self") return enclosingClass(pos);
    if (m_aliases.contains(name)) {
        const QString importedName = m_aliases.value(name);
        for (const CodeSymbol& symbol : m_globals)
            if (symbol.name == importedName && !symbol.type.isEmpty()) return symbol.type;
        return importedName;
    }
    const QString before = m_clean.left(pos);
    const QString n = QRegularExpression::escape(name);
    QString found;
    int foundAt = -1;
    auto consider = [&](const QRegularExpression& re, int group, const std::function<QString(const QRegularExpressionMatch&)>& map = nullptr) {
        auto it = re.globalMatch(before);
        while (it.hasNext()) {
            const auto m = it.next();
            QString t = map ? map(m) : m.captured(group);
            if (t.isEmpty() || m.capturedStart() < foundAt) continue;
            found = t; foundAt = m.capturedStart();
        }
    };
    static const QSet<QString> notTypes{"return", "new", "delete", "else", "case", "goto", "throw", "typedef", "using", "auto", "var",
                                        "let", "const", "in", "of", "and", "or", "not", "is", "if", "await", "yield", "static", "final"};

    if (isCLike(m_lang)) {
        consider(QRegularExpression("\\b([A-Za-z_][\\w:.]*(?:\\s*<[^;(){}]*>)?)\\s*[\\*&]*\\s*\\b" + n + "\\b\\s*(?=[;=,)\\[({:])"), 1,
                 [&](const QRegularExpressionMatch& m) { const QString t = m.captured(1).trimmed(); return notTypes.contains(t) ? QString() : t; });
        consider(QRegularExpression("\\b(?:auto|var)\\s*[\\*&]*\\s*\\b" + n + "\\s*=\\s*(?:new\\s+|std::make_(?:unique|shared)\\s*<\\s*)?([A-Za-z_][\\w:.]*)"), 1);
    } else if (m_lang == Lang::Python) {
        consider(QRegularExpression("\\b" + n + "\\s*:\\s*([A-Za-z_][\\w.]*)"), 1);
        consider(QRegularExpression("(?:^|[^.\\w])" + n + "\\s*=(?!=)\\s*([A-Za-z_][\\w.]*\\s*\\(|\\[|\\{|\")", QRegularExpression::MultilineOption), 1,
                 [](const QRegularExpressionMatch& m) {
                     const QString v = m.captured(1);
                     if (v == "[") return QString("list");
                     if (v == "{") return QString("dict");
                     if (v == "\"") return QString("str");
                     return QString(v).remove('(').trimmed();
                 });
    } else if (m_lang == Lang::JavaScript) {
        consider(QRegularExpression("\\b" + n + "\\s*:\\s*([A-Za-z_$][\\w$.]*)"), 1);
        consider(QRegularExpression("(?:^|[^.\\w$])" + n + "\\s*=(?!=)\\s*(?:new\\s+([\\w$.]+)|(\\[)|(['\"`])|(\\{)|(document\\.(?:getElementById|querySelector)))"), 1,
                 [&](const QRegularExpressionMatch& m) {
                     if (!m.captured(1).isEmpty()) return m.captured(1).section('.', -1);
                     if (!m.captured(2).isEmpty()) return QString("Array");
                     if (!m.captured(3).isEmpty()) return QString("String");
                     if (!m.captured(4).isEmpty()) return QString("{" + name + "}");
                     return QString("Element");
                 });
    }
    if (!found.isEmpty()) {
        // "x = make_thing()" → use the function's declared return type when it is known.
        const QString callee = found.section('.', -1);  // helpers.make_engine → make_engine
        if (!findClass(found))
            for (const auto& g : m_globals) if (g.name == callee && g.kind == "function" && !g.type.isEmpty()) return g.type;
        return found;
    }
    for (const auto& g : m_globals) if (g.name == name && !g.type.isEmpty()) return g.type;
    // A field of the enclosing class used without this-> / self.
    if (const ClassInfo* cls = findClass(enclosingClass(pos)))
        if (const CodeSymbol* m = findMember(cls, name)) return m->type;
    return {};
}

QVector<CodeSymbol> CodeIntel::memberCompletions(const QString& expr, int pos) const {
    // Split "a.b().c" / "a->b" / "A::B" into tokens, dropping call arguments.
    QStringList tokens;
    QString cur;
    int depth = 0;
    for (int i = 0; i < expr.size(); ++i) {
        const QChar c = expr[i];
        if (c == '(' || c == '[' || c == '<') { ++depth; continue; }
        if (c == ')' || c == ']' || c == '>') {
            if (c == '>' && i > 0 && expr[i - 1] == '-' && depth == 0) continue;
            depth = qMax(0, depth - 1);
            continue;
        }
        if (depth > 0) continue;
        if (c == '.' || c == ':' || c == '-') { if (!cur.isEmpty()) tokens << cur; cur.clear(); continue; }
        cur += c;
    }
    if (!cur.isEmpty()) tokens << cur;
    if (tokens.isEmpty()) return {};

    const QString first = tokens.first().trimmed();
    QVector<CodeSymbol> moduleList;
    const ClassInfo* cls = nullptr;
    if (m_lang == Lang::Cpp && first == "std") {
        // Surface the standard namespace after `std::`, then resolve the chosen type
        // through the normal class index for follow-up member completions.
        for (const QString& type : {"string", "vector", "map", "unordered_map", "set", "pair", "ifstream", "ofstream"})
            moduleList.push_back({type, "class", "std::" + type, type});
        for (const QString& name : {"cout", "cin", "cerr", "clog", "endl", "move", "forward", "make_unique", "make_shared", "sort", "find", "max", "min", "swap"})
            addUnique(moduleList, {name, "function", "std::" + name, {}});
        if (tokens.size() == 1) return moduleList;
        cls = findClass(tokens.value(1));
        tokens.removeFirst();
    } else if (m_modules.contains(first)) {
        moduleList = moduleSymbols(first);
        if (tokens.size() == 1) return moduleList;
        // module.Class.member…
        cls = findClass(tokens.value(1));
        tokens.removeFirst();
    } else {
        cls = findClass(resolveVariableType(first, pos));
        if (!cls) cls = findClass(first);  // static access: Math.  System.  ClassName::
        if (!cls && m_lang == Lang::JavaScript) cls = findClass("{" + first + "}");
    }
    for (int i = 1; i < tokens.size() && cls; ++i) {
        const CodeSymbol* m = findMember(cls, tokens[i].trimmed());
        if (!m) { cls = nullptr; break; }
        const ClassInfo* next = findClass(m->type);
        if (!next && m_lang == Lang::JavaScript && m->type.startsWith('{')) next = findClass(m->type);
        cls = next;
    }
    return cls ? classMembers(cls) : QVector<CodeSymbol>{};
}

QVector<CodeSymbol> CodeIntel::generalCompletions() const {
    QVector<CodeSymbol> out;
    QSet<QString> seen;
    auto add = [&](const CodeSymbol& s) {
        if (s.name.isEmpty() || seen.contains(s.name)) return;
        seen.insert(s.name);
        out.push_back(s);
    };
    for (const auto& g : m_globals) add(g);
    for (const auto& c : m_classes)
        if (!c.name.startsWith('{') && !c.name.startsWith("module:")) add({c.name, "class", "class " + c.name, c.name});
    for (auto it = m_modules.begin(); it != m_modules.end(); ++it) add({it.key(), "module", "module " + it.key(), {}});
    for (auto it = m_aliases.begin(); it != m_aliases.end(); ++it) {
        if (const ClassInfo* cls = findClass(it.value())) add({it.key(), "class", "imported class " + it.value(), cls->name});
        else for (const auto& symbol : m_globals) {
            if (symbol.name == it.value()) {
                CodeSymbol alias = symbol;
                alias.name = it.key();
                alias.detail = alias.name + symbol.detail.mid(symbol.name.size());
                add(alias);
                break;
            }
        }
    }
    for (const QString& k : keywords(m_lang)) add({k, "keyword", "keyword", {}});
    for (const QString& w : m_words) add({w, "text", "", {}});
    return out;
}

QVector<CodeSymbol> CodeIntel::snippetCompletions() const {
    QVector<CodeSymbol> out;
    auto add = [&](QString trigger, QString label, QString text) {
        CodeSymbol snippet{std::move(trigger), "snippet", std::move(label), {}};
        snippet.insertText = std::move(text);
        out.push_back(std::move(snippet));
    };
    if (m_lang == Lang::Html) {
        add("html5", "HTML5 page scaffold", "<!doctype html>\n<html lang=\"en\">\n<head>\n  <meta charset=\"UTF-8\">\n  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n  <title>$1</title>\n</head>\n<body>\n  $0\n</body>\n</html>");
        add("div", "div with class", "<div class=\"$1\">$0</div>");
        add("linkcss", "stylesheet link", "<link rel=\"stylesheet\" href=\"$1.css\">");
        add("scriptmod", "JavaScript module", "<script type=\"module\" src=\"$1.js\"></script>");
        add("img", "image with alt text", "<img src=\"$1\" alt=\"$2\">");
        add("form", "accessible form", "<form action=\"$1\" method=\"post\">\n  <label for=\"$2\">$3</label>\n  <input id=\"$2\" name=\"$2\" type=\"text\">\n  <button type=\"submit\">Submit</button>\n</form>");
    } else if (m_lang == Lang::Css) {
        add("flex", "flex layout", "display: flex;\nalign-items: center;\njustify-content: center;");
        add("grid", "responsive grid", "display: grid;\ngrid-template-columns: repeat(auto-fit, minmax(220px, 1fr));\ngap: 1$0rem;");
        add("center", "center content", "display: flex;\njustify-content: center;\nalign-items: center;");
        add("transition", "smooth transition", "transition: $1 all 0.2s ease;");
        add("media", "responsive media query", "@media (max-width: $1px) {\n  $0\n}");
        add("reset", "box sizing reset", "*, *::before, *::after {\n  box-sizing: border-box;\n}\n\nbody {\n  margin: 0;\n}");
    }
    return out;
}
