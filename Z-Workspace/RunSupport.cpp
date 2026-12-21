#include "RunSupport.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>

namespace {
#ifdef Q_OS_WIN
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif

// First executable from the list that exists on PATH (the bare name is returned so
// the shell resolves it the same way).
QString firstOnPath(const QStringList& names) {
    for (const QString& name : names)
        if (!QStandardPaths::findExecutable(name).isEmpty()) return name;
    return {};
}

// Quote a program path for invocation. PowerShell needs the call operator for quoted paths.
QString invoke(const QString& program) {
    return kWindows ? QStringLiteral("& ") + shellQuote(program) : shellQuote(program);
}

// Joins steps so each one only runs if the previous succeeded, for bash and PowerShell.
QString chain(const QStringList& steps, int index = 0) {
    if (kWindows) {
        if (index >= steps.size() - 1) return steps.value(index);
        return steps[index] + QStringLiteral("; if ($?) { ") + chain(steps, index + 1) + QStringLiteral(" }");
    }
    return steps.join(QStringLiteral(" && "));
}

QString finish(const QString& body) {
    if (kWindows)
        return body + QStringLiteral("; Write-Host \"\"; Write-Host \"[Process finished with exit code $([int]$LASTEXITCODE)]\"");
    // The status is saved first: the plain `echo` would otherwise reset $? to 0.
    return body + QStringLiteral("; __zcode_status=$?; echo; echo \"[Process finished with exit code $__zcode_status]\"");
}

QString changeDirectory(const QString& dir) {
    return kWindows ? QStringLiteral("Set-Location -LiteralPath ") + shellQuote(dir) : QStringLiteral("cd ") + shellQuote(dir);
}

RunPlan unsupported(const QString& message) {
    RunPlan plan;
    plan.kind = RunPlan::Unsupported;
    plan.message = message;
    return plan;
}

RunPlan terminal(const QString& title, const QString& workDir, const QStringList& steps) {
    RunPlan plan;
    plan.kind = RunPlan::Terminal;
    plan.title = title;
    QStringList all{changeDirectory(workDir)};
    all += steps;
    plan.command = finish(chain(all));
    return plan;
}

// Finds a Cargo.toml in the file's folder or up to three parents.
QString cargoRoot(const QString& dir) {
    QDir d(dir);
    for (int i = 0; i < 4; ++i) {
        if (d.exists(QStringLiteral("Cargo.toml"))) return d.absolutePath();
        if (!d.cdUp()) break;
    }
    return {};
}
}  // namespace

QString shellQuote(const QString& text) {
    QString t = text;
    if (kWindows) t.replace('\'', QStringLiteral("''"));
    else t.replace('\'', QStringLiteral("'\\''"));
    return QLatin1Char('\'') + t + QLatin1Char('\'');
}

RunPlan makeRunPlan(const QString& filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) return unsupported("The file does not exist on disk.");

    const QString suffix = info.suffix().toLower();
    const QString file = info.absoluteFilePath();
    const QString dir = info.absolutePath();
    const QString title = QStringLiteral("\u25B6 ") + info.fileName();

    if (suffix == "html" || suffix == "htm" || suffix == "xhtml" || suffix == "svg") {
        RunPlan plan;
        plan.kind = RunPlan::Browser;
        plan.title = title;
        plan.url = QUrl::fromLocalFile(file);
        return plan;
    }

    // Build outputs go to the temp folder so projects are not littered with binaries.
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(file.toUtf8(), QCryptographicHash::Sha1).toHex().left(10));
    const QString buildDir = QDir::temp().filePath(QStringLiteral("zcode-run/") + hash);
    const QString exe = buildDir + QLatin1Char('/') + info.completeBaseName() + (kWindows ? QStringLiteral(".exe") : QString());
    const auto makeBuildDir = [&] { QDir().mkpath(buildDir); };

    if (suffix == "c") {
        const QString cc = firstOnPath({"gcc", "clang", "cc"});
        if (cc.isEmpty()) return unsupported("No C compiler was found. Install GCC (MinGW-w64) or Clang and make sure it is on your PATH.");
        makeBuildDir();
        return terminal(title, dir, {cc + " " + shellQuote(file) + " -o " + shellQuote(exe) + (kWindows ? QString() : QStringLiteral(" -lm")), invoke(exe)});
    }
    if (suffix == "cpp" || suffix == "cc" || suffix == "cxx" || suffix == "c++") {
        const QString cxx = firstOnPath({"g++", "clang++", "c++"});
        if (cxx.isEmpty()) return unsupported("No C++ compiler was found. Install GCC (MinGW-w64) or Clang and make sure it is on your PATH.");
        makeBuildDir();
        return terminal(title, dir, {cxx + " -std=c++17 " + shellQuote(file) + " -o " + shellQuote(exe), invoke(exe)});
    }
    if (suffix == "rs") {
        const QString root = cargoRoot(dir);
        if (!root.isEmpty()) {
            if (firstOnPath({"cargo"}).isEmpty()) return unsupported("Cargo was not found. Install Rust from rustup.rs.");
            return terminal(title, root, {QStringLiteral("cargo run")});
        }
        if (firstOnPath({"rustc"}).isEmpty()) return unsupported("Rust was not found. Install it from rustup.rs.");
        makeBuildDir();
        return terminal(title, dir, {"rustc " + shellQuote(file) + " -o " + shellQuote(exe), invoke(exe)});
    }
    if (suffix == "go") {
        if (firstOnPath({"go"}).isEmpty()) return unsupported("Go was not found on your PATH.");
        return terminal(title, dir, {"go run " + shellQuote(file)});
    }
    if (suffix == "java") {
        if (firstOnPath({"java"}).isEmpty()) return unsupported("Java (JDK 11 or newer) was not found on your PATH.");
        return terminal(title, dir, {"java " + shellQuote(file)});
    }
    if (suffix == "kt") {
        if (firstOnPath({"kotlinc"}).isEmpty() || firstOnPath({"java"}).isEmpty()) return unsupported("Kotlin (kotlinc) and Java were not found on your PATH.");
        makeBuildDir();
        const QString jar = buildDir + QLatin1Char('/') + info.completeBaseName() + QStringLiteral(".jar");
        return terminal(title, dir, {"kotlinc " + shellQuote(file) + " -include-runtime -d " + shellQuote(jar), "java -jar " + shellQuote(jar)});
    }
    if (suffix == "py" || suffix == "pyw") {
        const QString python = kWindows ? firstOnPath({"py", "python", "python3"}) : firstOnPath({"python3", "python"});
        if (python.isEmpty()) return unsupported("Python was not found on your PATH.");
        const QString launcher = (kWindows && python == "py") ? QStringLiteral("py -3") : python;
        return terminal(title, dir, {launcher + " " + shellQuote(file)});
    }
    if (suffix == "js" || suffix == "mjs" || suffix == "cjs") {
        if (firstOnPath({"node", "nodejs"}).isEmpty()) return unsupported("Node.js was not found on your PATH.");
        return terminal(title, dir, {firstOnPath({"node", "nodejs"}) + " " + shellQuote(file)});
    }
    if (suffix == "ts" || suffix == "tsx" || suffix == "mts") {
        if (!firstOnPath({"tsx"}).isEmpty()) return terminal(title, dir, {"tsx " + shellQuote(file)});
        if (!firstOnPath({"deno"}).isEmpty()) return terminal(title, dir, {"deno run " + shellQuote(file)});
        if (!firstOnPath({"npx"}).isEmpty()) return terminal(title, dir, {"npx --yes tsx " + shellQuote(file)});
        return unsupported("Running TypeScript needs Node.js (npx), tsx or Deno on your PATH.");
    }
    if (suffix == "sh" || suffix == "bash") {
        if (firstOnPath({"bash"}).isEmpty()) return unsupported("bash was not found on your PATH.");
        return terminal(title, dir, {"bash " + shellQuote(file)});
    }
    if (suffix == "zsh") {
        if (firstOnPath({"zsh"}).isEmpty()) return unsupported("zsh was not found on your PATH.");
        return terminal(title, dir, {"zsh " + shellQuote(file)});
    }
    if (suffix == "ps1") {
        const QString ps = firstOnPath({"pwsh", "powershell"});
        if (ps.isEmpty()) return unsupported("PowerShell was not found on your PATH.");
        return terminal(title, dir, {ps + " -NoProfile -ExecutionPolicy Bypass -File " + shellQuote(file)});
    }
    if ((suffix == "bat" || suffix == "cmd") && kWindows) return terminal(title, dir, {invoke(file)});

    struct Interpreter { const char* suffix; QStringList programs; const char* label; const char* arguments; };
    static const Interpreter interpreters[] = {
        {"rb", {"ruby"}, "Ruby", ""},        {"php", {"php"}, "PHP", ""},         {"pl", {"perl"}, "Perl", ""},
        {"lua", {"lua", "lua5.4", "luajit"}, "Lua", ""}, {"r", {"Rscript"}, "R (Rscript)", ""},
        {"swift", {"swift"}, "Swift", ""},   {"dart", {"dart"}, "Dart", "run "},   {"jl", {"julia"}, "Julia", ""},
        {"hs", {"runghc"}, "Haskell (runghc)", ""}, {"zig", {"zig"}, "Zig", "run "}, {"exs", {"elixir"}, "Elixir", ""},
        {"ex", {"elixir"}, "Elixir", ""},    {"groovy", {"groovy"}, "Groovy", ""}, {"scala", {"scala"}, "Scala", ""},
        {"cs", {"dotnet-script", "csi"}, "C# scripting (dotnet-script)", ""},
    };
    for (const Interpreter& entry : interpreters) {
        if (suffix != QLatin1String(entry.suffix)) continue;
        const QString program = firstOnPath(entry.programs);
        if (program.isEmpty()) return unsupported(QString("%1 was not found on your PATH.").arg(QLatin1String(entry.label)));
        return terminal(title, dir, {program + " " + QLatin1String(entry.arguments) + shellQuote(file)});
    }

    return unsupported(suffix.isEmpty() ? QStringLiteral("This file has no extension, so Z Code does not know how to run it.")
                                        : QString("Z Code does not know how to run .%1 files yet.").arg(suffix));
}
