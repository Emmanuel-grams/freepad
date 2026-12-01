#include "debugger.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSettings>
#include <QTcpServer>
#include <QTimer>

#include "../i18n.h"
#include "lsp.h"
#include "tools.h"

namespace {
QByteArray fileText(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString firstTool(std::initializer_list<const char*> names) {
    for (auto n : names)
        if (const QString p = tools::find(n); !p.isEmpty()) return p;
    return {};
}

QJsonArray splitArgs(const QString& s) {
    QJsonArray out;
    for (auto& a : QProcess::splitCommand(s)) out.append(a);
    return out;
}

QJsonObject envOf(const QMap<QString, QString>& m) {
    QJsonObject o;
    for (auto it = m.begin(); it != m.end(); ++it) o[it.key()] = it.value();
    return o;
}

int freePort() {
    QTcpServer s;
    s.listen(QHostAddress::LocalHost, 0);
    return s.serverPort();
}

QString pythonFor(const QString& file, const QString& folder) {
    for (const QString& base : {folder, QFileInfo(file).absolutePath(), lsp::rootFor(file)})
        for (const char* v : {".venv", "venv", "env"})
            if (const QString p = base + "/" + v + "/Scripts/python.exe"; !base.isEmpty() && QFileInfo::exists(p)) return QDir::toNativeSeparators(p);
    return firstTool({"py", "python", "python3"});
}

// something that understands compiled programs
bool native(DebugPlan* p, const QString& exe, const RunSetup& s) {
    const QString lldb = firstTool({"lldb-dap", "lldb-vscode"});
    const QString gdb = tools::find("gdb");
    if (!lldb.isEmpty()) {
        p->adapter = "lldb-dap";
        p->program = lldb;
        p->launch = {{"program", exe}, {"cwd", p->dir}, {"args", splitArgs(s.args)}, {"runInTerminal", false}};
        QJsonArray env;
        for (auto it = s.env.begin(); it != s.env.end(); ++it) env.append(it.key() + "=" + it.value());
        if (!env.isEmpty()) p->launch["env"] = env;
        return true;
    }
    if (const QString code = tools::find("codelldb"); !code.isEmpty()) {
        p->adapter = "codelldb";
        p->program = code;
        p->args = QStringList{"--port", "{port}"};
        p->tcp = true;
        p->launch = {{"program", exe}, {"cwd", p->dir}, {"args", splitArgs(s.args)}, {"env", envOf(s.env)}};
        return true;
    }
    if (!gdb.isEmpty()) {
        p->adapter = "gdb";
        p->program = gdb;
        p->args = QStringList{"-q", "-i", "dap"};
        p->check = QStringList{gdb, "-q", "-batch", "-ex", "python import gdb.dap"};  // from version 14, with Python
        p->tool = "gdb 14";
        p->launch = {{"program", exe}, {"cwd", p->dir}, {"args", splitArgs(s.args)}, {"env", envOf(s.env)}};
        return true;
    }
    p->error = tx("Debugging this needs lldb-dap (part of LLVM) or gdb 14 or newer.");
    p->tool = "lldb-dap";
    p->hint = "winget install LLVM.LLVM";
    return false;
}
}  // namespace

// ---------------------------------------------------------------- what to start
bool Debugger::canDebug(const QString& lang) {
    static const QSet<QString> l = {"Python", "C", "C++", "ISO C++", "ANSI C89", "Rust", "Go", "C#", "FSharp", "Zig", "JavaScript", "TypeScript", "JavaScript React (JSX)", "TypeScript React (TSX)", "Dart", "D", "Fortran (Free Format)", "Odin", "Nim"};
    return l.contains(lang);
}

DebugPlan Debugger::planFor(const QString& lang, const QString& file, const RunSetup& setup, const QString& folder) {
    DebugPlan p;
    tools::forget();
    p.dir = !setup.dir.isEmpty() && QFileInfo(setup.dir).isDir() ? setup.dir : QFileInfo(file).absolutePath();
    const QString nat = QDir::toNativeSeparators(file), tmp = QDir::toNativeSeparators(QDir::tempPath() + "/Freepad");
    QDir().mkpath(tmp);
    const QString exe = tmp + "\\" + QFileInfo(file).completeBaseName() + "-debug.exe";
    if (lang == "Python") {
        const QString py = pythonFor(file, folder);
        if (py.isEmpty()) {
            p.error = tx("Python isn't installed.");
            p.tool = "python";
            p.hint = tools::installHint("python");
            return p;
        }
        p.adapter = "debugpy";
        p.program = py;
        p.args = QStringList{"-m", "debugpy.adapter"};
        p.check = QStringList{py, "-c", "import debugpy"};
        p.tool = "debugpy";
        p.hint = (py.contains(' ') ? "& \"" + py + "\"" : QFileInfo(py).completeBaseName() == "py" ? QString("py") : py) + " -m pip install debugpy";
        p.launch = {{"type", "python"}, {"name", "Freepad"}, {"program", nat}, {"cwd", QDir::toNativeSeparators(p.dir)}, {"args", splitArgs(setup.args)}, {"env", envOf(setup.env)}, {"console", "integratedTerminal"}, {"justMyCode", true}};
        return p;
    }
    if (lang == "C" || lang == "ANSI C89" || lang == "C++" || lang == "ISO C++") {
        const bool c = lang == "C" || lang == "ANSI C89";
        const QString cc = c ? firstTool({"gcc", "clang"}) : firstTool({"g++", "clang++"});
        if (cc.isEmpty()) {
            p.error = tx("A compiler is needed: gcc or clang.");
            p.tool = c ? "gcc" : "g++";
            p.hint = tools::installHint(p.tool);
            return p;
        }
        p.compile = QStringList{cc, "-g", "-O0"};
        if (!c) p.compile << "-std=c++20";
        p.compile << nat << "-o" << exe;
        native(&p, exe, setup);
        return p;
    }
    if (lang == "Rust") {
        const QString root = lsp::rootFor(file);
        if (QFileInfo::exists(root + "/Cargo.toml") && !tools::find("cargo").isEmpty()) {
            static const QRegularExpression name("^\\s*name\\s*=\\s*\"([^\"]+)\"", QRegularExpression::MultilineOption);
            const QString n = name.match(QString::fromUtf8(fileText(root + "/Cargo.toml"))).captured(1);
            p.compile = QStringList{tools::find("cargo"), "build", "--manifest-path", QDir::toNativeSeparators(root + "/Cargo.toml")};
            native(&p, QDir::toNativeSeparators(root + "/target/debug/" + n + ".exe"), setup);
        } else if (const QString rc = tools::find("rustc"); !rc.isEmpty()) {
            p.compile = QStringList{rc, "-g", nat, "-o", exe};
            native(&p, exe, setup);
        } else {
            p.error = tx("Rust isn't installed.");
            p.tool = "rustc";
            p.hint = tools::installHint("rustc");
        }
        return p;
    }
    if (lang == "Zig" || lang == "D" || lang == "Odin" || lang == "Nim" || lang.startsWith("Fortran")) {
        const QString tool = lang == "Zig" ? "zig" : lang == "D" ? "dmd" : lang == "Odin" ? "odin" : lang == "Nim" ? "nim" : "gfortran";
        const QString path = tools::find(tool);
        if (path.isEmpty()) {
            p.error = tx("%1 isn't installed.").arg(tool);
            p.tool = tool;
            p.hint = tools::installHint(tool);
            return p;
        }
        p.compile = lang == "Zig"    ? QStringList{path, "build-exe", nat, "-femit-bin=" + exe}
                    : lang == "D"    ? QStringList{path, "-g", nat, "-of=" + exe}
                    : lang == "Odin" ? QStringList{path, "build", nat, "-file", "-debug", "-out:" + exe}
                    : lang == "Nim"  ? QStringList{path, "compile", "--debugger:native", "-o:" + exe, nat}
                                     : QStringList{path, "-g", nat, "-o", exe};
        native(&p, exe, setup);
        return p;
    }
    if (lang == "Go") {
        const QString dlv = tools::find("dlv");
        p.tool = "dlv";
        p.hint = "go install github.com/go-delve/delve/cmd/dlv@latest";
        if (dlv.isEmpty()) {
            p.error = tx("Debugging Go needs Delve (dlv).");
            return p;
        }
        p.adapter = "delve";
        p.program = dlv;
        p.args = QStringList{"dap", "--listen=127.0.0.1:{port}"};
        p.tcp = true;
        const bool module = QFileInfo::exists(lsp::rootFor(file) + "/go.mod");
        p.launch = {{"mode", "debug"}, {"program", module ? QDir::toNativeSeparators(QFileInfo(file).absolutePath()) : nat}, {"cwd", p.dir}, {"args", splitArgs(setup.args)}, {"env", envOf(setup.env)}};
        return p;
    }
    if (lang == "C#" || lang == "FSharp") {
        const QString db = tools::find("netcoredbg");
        p.tool = "netcoredbg";
        if (db.isEmpty()) {
            p.error = tx("Debugging .NET needs netcoredbg.");
            p.hint = "winget install Samsung.Netcoredbg";
            return p;
        }
        // the project the file belongs to
        QDir d(QFileInfo(file).absolutePath());
        QString proj;
        for (int i = 0; i < 6 && proj.isEmpty(); ++i) {
            const QStringList l = d.entryList({"*.csproj", "*.fsproj"}, QDir::Files);
            if (!l.isEmpty()) proj = d.filePath(l.first());
            else if (!d.cdUp()) break;
        }
        if (proj.isEmpty()) {
            p.error = tx("Debugging .NET needs a project (a .csproj file) around this file.");
            p.tool.clear();
            return p;
        }
        const QString out = QFileInfo(proj).absolutePath() + "/bin/FreepadDebug";
        p.compile = QStringList{tools::find("dotnet"), "build", QDir::toNativeSeparators(proj), "-c", "Debug", "-o", QDir::toNativeSeparators(out), "--nologo"};
        p.adapter = "netcoredbg";
        p.program = db;
        p.args = QStringList{"--interpreter=vscode"};
        p.launch = {{"type", "coreclr"}, {"program", QDir::toNativeSeparators(out + "/" + QFileInfo(proj).completeBaseName() + ".dll")}, {"cwd", QFileInfo(proj).absolutePath()}, {"args", splitArgs(setup.args)}, {"env", envOf(setup.env)}, {"console", "internalConsole"}};
        return p;
    }
    if (lang.startsWith("JavaScript") || lang.startsWith("TypeScript")) {
        const QString js = tools::find("js-debug-adapter");
        p.tool = "js-debug-adapter";
        if (js.isEmpty() || tools::find("node").isEmpty()) {
            p.error = tx("Debugging JavaScript needs Node.js and js-debug-adapter.");
            p.hint = tools::find("node").isEmpty() ? tools::installHint("node") : QString();
            return p;
        }
        p.adapter = "js-debug";
        p.program = js;
        p.args = QStringList{"{port}", "127.0.0.1"};
        p.tcp = true;
        p.launch = {{"type", "pwa-node"}, {"name", "Freepad"}, {"program", nat}, {"cwd", p.dir}, {"args", splitArgs(setup.args)}, {"env", envOf(setup.env)}};
        return p;
    }
    if (lang == "Dart") {
        const QString dart = tools::find("dart");
        p.tool = "dart";
        if (dart.isEmpty()) {
            p.error = tx("Dart isn't installed.");
            p.hint = tools::installHint("dart");
            return p;
        }
        p.adapter = "dart";
        p.program = dart;
        p.args = QStringList{"debug_adapter"};
        p.launch = {{"program", nat}, {"cwd", p.dir}, {"args", splitArgs(setup.args)}, {"env", envOf(setup.env)}};
        return p;
    }
    p.error = tx("There is no debugger for this language here.");
    return p;
}

QVector<QPair<QString, DebugPlan>> Debugger::configurations(const QString& folder, const QString& file, const QString& lang) {
    QVector<QPair<QString, DebugPlan>> out;
    for (const char* name : {"/.freepad/debug.json", "/.vscode/launch.json"}) {
        for (const auto& v : QJsonDocument::fromJson(tasks::plainJson(fileText(folder + name))).object()["configurations"].toArray()) {
            QJsonObject c = v.toObject();
            const QString type = c["type"].toString();
            std::function<QJsonValue(const QJsonValue&)> expand = [&](const QJsonValue& x) -> QJsonValue {
                if (x.isString()) {
                    QString s = x.toString();
                    s.replace("${workspaceFolder}", QDir::toNativeSeparators(folder)).replace("${workspaceRoot}", QDir::toNativeSeparators(folder)).replace("${file}", QDir::toNativeSeparators(file)).replace("${fileDirname}", QDir::toNativeSeparators(QFileInfo(file).absolutePath()))
                        .replace("${fileBasenameNoExtension}", QFileInfo(file).completeBaseName()).replace("${fileBasename}", QFileInfo(file).fileName()).replace("${relativeFile}", QDir(folder).relativeFilePath(file));
                    return s;
                }
                if (x.isArray()) {
                    QJsonArray a;
                    for (const auto& y : x.toArray()) a.append(expand(y));
                    return a;
                }
                if (x.isObject()) {
                    QJsonObject o = x.toObject();
                    for (auto it = o.begin(); it != o.end(); ++it) *it = expand(it.value());
                    return o;
                }
                return x;
            };
            c = expand(c).toObject();
            // the adapter it belongs to, with this configuration
            const QString l = type == "python" || type == "debugpy" ? "Python" : type == "go" ? "Go" : type == "coreclr" ? "C#" : type.contains("node") ? "JavaScript" : type == "dart" ? "Dart" : "";
            DebugPlan p;
            if (!l.isEmpty() && l != "C#") {
                p = planFor(l, c["program"].toString(file), {}, folder);
                if (p.error.isEmpty()) {
                    if (l == "Python" && c["console"].isUndefined()) c["console"] = "integratedTerminal";
                    if (l == "JavaScript") c["type"] = "pwa-node";
                    if (c["cwd"].isUndefined()) c["cwd"] = QDir::toNativeSeparators(folder);
                    p.launch = c;
                }
            } else if (type == "lldb" || type == "lldb-dap" || type == "cppdbg" || type == "gdb" || type == "cppvsdbg") {
                p.dir = folder;
                RunSetup s;
                native(&p, c["program"].toString(), s);
                for (const char* k : {"args", "cwd", "env", "stopOnEntry", "program"})
                    if (c.contains(QLatin1String(k))) p.launch[QLatin1String(k)] = c[QLatin1String(k)];
            } else if (l == "C#") {
                const QString db = tools::find("netcoredbg");
                if (db.isEmpty()) p.error = tx("Debugging .NET needs netcoredbg.");
                p.adapter = "netcoredbg";
                p.program = db;
                p.args = QStringList{"--interpreter=vscode"};
                p.launch = c;
            } else if (!c["adapter"].toObject().isEmpty()) {  // ours: any other adapter, by its command
                const QJsonObject a = c["adapter"].toObject();
                p.adapter = type.isEmpty() ? a["command"].toString() : type;
                p.program = tools::find(a["command"].toString()).isEmpty() ? a["command"].toString() : tools::find(a["command"].toString());
                for (const auto& x : a["args"].toArray()) p.args << x.toString();
                p.tcp = a["tcp"].toBool();
                c.remove("adapter");
                p.launch = c;
            } else {
                continue;
            }
            if (p.dir.isEmpty()) p.dir = folder;
            out.append({c["name"].toString(type), p});
        }
    }
    Q_UNUSED(lang);
    return out;
}

// ---------------------------------------------------------------- breakpoints
QString Debugger::key(const QString& path) { return QDir::cleanPath(QDir::fromNativeSeparators(path)).toLower(); }

QMap<int, int> Debugger::marksOf(const QString& path) const {
    QMap<int, int> m;
    for (auto& b : breaks_.value(key(path))) m[b.line] = !b.on ? 3 : active() && !b.verified ? 1 : !b.condition.isEmpty() || !b.log.isEmpty() ? 2 : 0;
    return m;
}

void Debugger::toggle(const QString& path, int line) {
    auto& l = breaks_[key(path)];
    shown_[key(path)] = path;
    for (int i = 0; i < l.size(); ++i)
        if (l[i].line == line) return remove(path, line);
    Breakpoint b;
    b.line = line;
    l << b;
    std::sort(l.begin(), l.end(), [](auto& x, auto& y) { return x.line < y.line; });
    save();
    sendBreakpoints(path);
    emit breakpointsChanged(path);
}

void Debugger::change(const QString& path, const Breakpoint& b) {
    auto& l = breaks_[key(path)];
    shown_[key(path)] = path;
    bool have = false;
    for (auto& x : l)
        if (x.line == b.line) {
            x = b;
            have = true;
        }
    if (!have) l << b;
    std::sort(l.begin(), l.end(), [](auto& x, auto& y) { return x.line < y.line; });
    save();
    sendBreakpoints(path);
    emit breakpointsChanged(path);
}

void Debugger::remove(const QString& path, int line) {
    auto& l = breaks_[key(path)];
    l.removeIf([line](const Breakpoint& b) { return b.line == line; });
    const bool none = l.isEmpty();
    save();
    sendBreakpoints(path);
    if (none) breaks_.remove(key(path));
    emit breakpointsChanged(path);
}

void Debugger::removeAll() {
    const auto keys = breaks_.keys();
    breaks_.clear();
    for (auto& k : keys) sendBreakpoints(shown_.value(k, k));
    save();
    emit breakpointsChanged({});
}

void Debugger::shift(const QString& path, int line, int by) {
    if (!breaks_.contains(key(path)) || !by) return;
    auto& l = breaks_[key(path)];
    QVector<Breakpoint> out;
    QSet<int> seen;
    for (Breakpoint b : std::as_const(l)) {
        if (b.line > line) b.line = qMax(line, b.line + by);
        if (seen.contains(b.line)) continue;
        seen << b.line;
        out << b;
    }
    l = out;
    save();
    emit breakpointsChanged(path);
}

void Debugger::load(QSettings* qs) {
    qs_ = qs;
    for (const auto& v : QJsonDocument::fromJson(qs->value("debug/breakpoints").toString().toUtf8()).array()) {
        const QJsonObject o = v.toObject();
        const QString path = o["path"].toString();
        if (!QFileInfo::exists(path)) continue;
        shown_[key(path)] = path;
        Breakpoint b;
        b.line = o["line"].toInt();
        b.condition = o["if"].toString();
        b.log = o["log"].toString();
        b.on = o["on"].toBool(true);
        breaks_[key(path)] << b;
    }
    const QStringList e = qs->value("debug/exceptions", QStringList{"uncaught"}).toStringList();
    exceptions_ = QSet<QString>(e.begin(), e.end());
}

void Debugger::save() {
    if (!qs_) return;
    QJsonArray a;
    for (auto it = breaks_.begin(); it != breaks_.end(); ++it)
        for (auto& b : it.value()) {
            QJsonObject o{{"path", shown_.value(it.key(), it.key())}, {"line", b.line}};
            if (!b.condition.isEmpty()) o["if"] = b.condition;
            if (!b.log.isEmpty()) o["log"] = b.log;
            if (!b.on) o["on"] = false;
            a.append(o);
        }
    qs_->setValue("debug/breakpoints", QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact)));
    qs_->setValue("debug/exceptions", QStringList(exceptions_.begin(), exceptions_.end()));
}

void Debugger::sendBreakpoints(const QString& path) {
    if (!dap_ || !configured_) return;
    QJsonArray list;
    QVector<int> lines;
    for (auto& b : breaks_.value(key(path))) {
        if (!b.on) continue;
        QJsonObject o{{"line", b.line + 1}};
        if (!b.condition.isEmpty() && dap_->can("supportsConditionalBreakpoints")) o["condition"] = b.condition;
        if (!b.log.isEmpty() && dap_->can("supportsLogPoints")) o["logMessage"] = b.log;
        list.append(o);
        lines << b.line;
    }
    if (onceLine_ >= 0 && key(once_) == key(path) && !lines.contains(onceLine_)) list.append(QJsonObject{{"line", onceLine_ + 1}});
    const QString k = key(path);
    dap_->request("setBreakpoints", {{"source", QJsonObject{{"path", QDir::toNativeSeparators(shown_.value(k, path))}, {"name", QFileInfo(path).fileName()}}}, {"breakpoints", list}, {"sourceModified", false}},
                  [this, k, lines, path](bool ok, const QJsonObject& body, const QString&) {
                      if (!ok || !breaks_.contains(k)) return;
                      const QJsonArray a = body["breakpoints"].toArray();
                      for (int i = 0; i < a.size() && i < lines.size(); ++i)
                          for (auto& b : breaks_[k])
                              if (b.line == lines[i]) b.verified = a[i].toObject()["verified"].toBool(true);
                      emit breakpointsChanged(path);
                  });
}

void Debugger::sendExceptions() {
    if (!dap_ || !configured_ || exceptionKinds_.isEmpty()) return;
    QJsonArray f;
    for (const auto& v : std::as_const(exceptionKinds_)) {
        const QString id = v.toObject()["filter"].toString();
        if (exceptions_.contains(id)) f.append(id);
    }
    dap_->request("setExceptionBreakpoints", {{"filters", f}});
}

void Debugger::setException(const QString& id, bool on) {
    if (on) exceptions_ << id;
    else exceptions_.remove(id);
    save();
    sendExceptions();
}

// ---------------------------------------------------------------- a session
Debugger::Debugger(QObject* parent) : QObject(parent) {}

Debugger::~Debugger() {
    if (compiler_) compiler_->kill();
    if (dap_) dap_->disconnect(this);
    delete dap_;
}

void Debugger::setState(State s) {
    if (s == state_) return;
    state_ = s;
    emit stateChanged();
    if (s == Idle || s == Starting) emit breakpointsChanged({});
}

void Debugger::start(const DebugPlan& p) {
    if (active()) return;
    if (!p.error.isEmpty()) {
        if (p.tool.isEmpty()) emit said(p.error, true);
        else emit toolMissing(p.error, p.tool, p.hint);
        return;
    }
    plan_ = p;
    quitting_ = false;
    setState(Starting);
    auto compile = [this] {
        if (plan_.compile.isEmpty()) return launch();
        emit output("> " + plan_.compile.join(' ') + "\n", "info");
        auto* c = new QProcess(this);
        compiler_ = c;
        c->setWorkingDirectory(plan_.dir);
        c->setProcessChannelMode(QProcess::MergedChannels);
        connect(c, &QProcess::readyReadStandardOutput, this, [this, c] { emit output(QString::fromUtf8(c->readAllStandardOutput()), "stderr"); });
        auto done = [this, c](bool ok) {
            c->deleteLater();
            if (compiler_ != c) return;
            compiler_ = nullptr;
            if (ok) return launch();
            emit said(tx("It doesn't compile. The debug console says why."), true);
            setState(Idle);
        };
        connect(c, &QProcess::finished, this, [done](int code) { done(code == 0); });
        connect(c, &QProcess::errorOccurred, this, [done](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) done(false);
        });
        c->start(plan_.compile.first(), plan_.compile.mid(1));
    };
    if (plan_.check.isEmpty()) return compile();
    auto* c = new QProcess(this);
    compiler_ = c;
    connect(c, &QProcess::finished, this, [this, c, compile](int code) {
        const bool wrong = code != 0 || c->readAllStandardError().contains("rror");
        c->deleteLater();
        if (compiler_ != c) return;
        compiler_ = nullptr;
        if (!wrong) return compile();
        setState(Idle);
        emit toolMissing(tx("Debugging needs %1.").arg(plan_.tool), plan_.tool, plan_.hint);
    });
    connect(c, &QProcess::errorOccurred, this, [this, c](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || compiler_ != c) return;
        compiler_ = nullptr;
        c->deleteLater();
        setState(Idle);
        emit toolMissing(tx("Debugging needs %1.").arg(plan_.tool), plan_.tool, plan_.hint);
    });
    c->start(plan_.check.first(), plan_.check.mid(1));
}

void Debugger::launch() {
    configured_ = false;
    frames_.clear();
    threads_.clear();
    frame_ = thread_ = 0;
    dap_ = new DapClient(this);
    DapClient* d = dap_;
    connect(d, &DapClient::ended, this, [this](const QString& why) { over(why); });
    connect(d, &DapClient::errorText, this, [this](const QString& s) {
        if (!plan_.tcp) emit output(s, "adapter");
    });
    connect(d, &DapClient::asked, this, [this, d](const QString& command, const QJsonObject& r) {
        if (command == "runInTerminal") {
            const QJsonObject a = r["arguments"].toObject();
            QStringList q;
            for (const auto& v : a["args"].toArray()) {
                QString s = v.toString();
                // for cmd: quoted where it has to be
                static const QRegularExpression odd("[\\s&|<>^()%!,;=]");
                if (s.isEmpty() || odd.match(s).hasMatch()) s = "\"" + s.replace("\"", "\\\"") + "\"";
                q << s;
            }
            QMap<QString, QString> env;
            const QJsonObject e = a["env"].toObject();
            for (auto it = e.begin(); it != e.end(); ++it)
                if (it.value().isString()) env[it.key()] = it.value().toString();
            emit terminalWanted(q.join(' '), a["cwd"].toString(plan_.dir), env, tx("Debug"), QFileInfo(QDir::fromNativeSeparators(plan_.launch["program"].toString())).fileName() + " " + plan_.launch["args"].toVariant().toStringList().join(' '));
            d->respond(r, true);
        } else if (command == "startDebugging") {
            d->respond(r, false);
        } else {
            d->respond(r, false);
        }
    });
    connect(d, &DapClient::event, this, [this, d](const QString& name, const QJsonObject& b) {
        if (name == "initialized") {
            configured_ = true;
            for (auto it = breaks_.begin(); it != breaks_.end(); ++it) sendBreakpoints(shown_.value(it.key(), it.key()));
            if (onceLine_ >= 0 && !breaks_.contains(key(once_))) sendBreakpoints(once_);
            sendExceptions();
            auto go = [this, d] {
                d->request("configurationDone", {}, [this](bool, const QJsonObject&, const QString&) {
                    if (state_ == Starting) setState(Running);
                });
            };
            if (d->can("supportsConfigurationDoneRequest")) go();
            else if (state_ == Starting) setState(Running);
        } else if (name == "stopped") {
            stoppedAt(b);
        } else if (name == "continued") {
            if (state_ == Stopped) {
                frames_.clear();
                setState(Running);
                emit framesChanged();
            }
        } else if (name == "output") {
            const QString c = b["category"].toString("console");
            if (c != "telemetry") emit output(b["output"].toString(), c);
        } else if (name == "capabilities") {
            d->setCaps(b["capabilities"].toObject());
        } else if (name == "breakpoint") {
            const QJsonObject x = b["breakpoint"].toObject();
            const QString k = key(x["source"].toObject()["path"].toString());
            if (breaks_.contains(k))
                for (auto& y : breaks_[k])
                    if (y.line == x["line"].toInt() - 1) y.verified = x["verified"].toBool(true);
            emit breakpointsChanged(x["source"].toObject()["path"].toString());
        } else if (name == "exited") {
            const int code = b["exitCode"].toInt();
            emit output(code ? tx("Ended with code %1.").arg(code) + "\n" : tx("Finished.") + "\n", "info");
        } else if (name == "terminated") {
            // it has nothing left to do; some adapters wait to be told to leave
            d->request("disconnect", {{"terminateDebuggee", false}});
            QTimer::singleShot(400, d, [this, d] {
                if (dap_ == d) over({});
            });
        } else if (name == "thread" && state_ == Stopped) {
            loadFrames();
        }
    });
    connect(d, &DapClient::ready, this, [this, d] {
        d->request("initialize",
                   {{"clientID", "freepad"}, {"clientName", "Freepad"}, {"adapterID", plan_.adapter}, {"locale", "en"}, {"linesStartAt1", true}, {"columnsStartAt1", true}, {"pathFormat", "path"},
                    {"supportsVariableType", true}, {"supportsRunInTerminalRequest", true}, {"supportsProgressReporting", false}, {"supportsInvalidatedEvent", false}},
                   [this, d](bool ok, const QJsonObject& body, const QString& err) {
                       if (!ok) return over(err);
                       d->setCaps(body);
                       exceptionKinds_ = body["exceptionBreakpointFilters"].toArray();
                       if (!exceptionKinds_.isEmpty()) emit breakpointsChanged({});
                       const QString how = plan_.launch["request"].toString("launch");
                       d->request(how, plan_.launch, [this](bool good, const QJsonObject&, const QString& e) {
                           if (good) return;
                           emit said(e.isEmpty() ? tx("The program couldn't be started.") : e, true);
                           over({});
                       });
                   });
    });
    QStringList args = plan_.args;
    int port = 0;
    if (plan_.tcp) {
        port = freePort();
        for (auto& a : args) a.replace("{port}", QString::number(port));
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTHONUTF8", "1");
    d->start(plan_.program, args, plan_.dir, port, env);
}

void Debugger::over(const QString& why) {
    if (state_ == Idle) return;
    if (dap_) {
        dap_->disconnect(this);
        dap_->deleteLater();
        dap_ = nullptr;
    }
    configured_ = false;
    onceLine_ = -1;
    frames_.clear();
    threads_.clear();
    if (!why.isEmpty() && !quitting_) emit said(why, true);
    for (auto& l : breaks_)
        for (auto& b : l) b.verified = true;
    setState(Idle);
    emit framesChanged();
    if (restarting_) {
        restarting_ = false;
        const DebugPlan p = plan_;
        QTimer::singleShot(150, this, [this, p] { start(p); });
    }
}

void Debugger::stop() {
    if (!active()) return;
    quitting_ = true;
    if (compiler_) {
        QProcess* c = compiler_;
        compiler_ = nullptr;
        c->kill();
        c->deleteLater();
        return setState(Idle);
    }
    if (!dap_) return setState(Idle);
    DapClient* d = dap_;
    d->request("disconnect", {{"terminateDebuggee", true}}, [this, d](bool, const QJsonObject&, const QString&) {
        if (dap_ == d) over({});
    });
    QTimer::singleShot(1500, d, [this, d] {  // it doesn't listen
        if (dap_ == d) over({});
    });
}

void Debugger::restart() {
    if (!active()) return;
    restarting_ = true;
    stop();
    if (state_ == Idle) {  // it was still compiling
        restarting_ = false;
        start(plan_);
    }
}

void Debugger::resume() {
    if (state_ != Stopped) return;
    frames_.clear();
    dap_->request("continue", {{"threadId", thread_}});
    setState(Running);
    emit framesChanged();
}

void Debugger::pause() {
    if (state_ != Running) return;
    dap_->request("threads", {}, [this](bool ok, const QJsonObject& b, const QString&) {
        const QJsonArray a = b["threads"].toArray();
        if (ok && !a.isEmpty() && dap_) dap_->request("pause", {{"threadId", a[0].toObject()["id"].toInt()}});
    });
}

void Debugger::step(const QString& how) {
    if (state_ != Stopped) return;
    frames_.clear();
    dap_->request(how, {{"threadId", thread_}});
    setState(Running);
    emit framesChanged();
}

void Debugger::runTo(const QString& path, int line) {
    once_ = path;
    onceLine_ = line;
    if (!shown_.contains(key(path))) shown_[key(path)] = path;
    if (state_ != Stopped) return;
    sendBreakpoints(path);
    resume();
}

void Debugger::stoppedAt(const QJsonObject& b) {
    thread_ = b["threadId"].toInt(thread_);
    reason_ = b["text"].toString();
    const QString r = b["reason"].toString();
    const QString more = b["description"].toString();
    if (reason_.isEmpty()) reason_ = more;
    else if (!more.isEmpty() && !more.contains(reason_) && b["reason"].toString() == "exception") reason_ += ": " + more;
    else if (more.contains(reason_)) reason_ = more;
    if (r == "breakpoint" || r == "step" || r == "entry" || r == "pause" || r == "goto") reason_.clear();
    if (onceLine_ >= 0) {
        const QString p = once_;
        onceLine_ = -1;
        sendBreakpoints(p);
    }
    state_ = Stopped;
    loadFrames();
}

void Debugger::loadFrames() {
    dap_->request("threads", {}, [this](bool ok, const QJsonObject& b, const QString&) {
        if (!ok) return;
        threads_.clear();
        for (const auto& v : b["threads"].toArray()) threads_ << Thread{v.toObject()["id"].toInt(), v.toObject()["name"].toString()};
        if (!thread_ && !threads_.isEmpty()) thread_ = threads_.first().id;
    });
    dap_->request("stackTrace", {{"threadId", thread_}, {"startFrame", 0}, {"levels", 100}}, [this](bool ok, const QJsonObject& b, const QString&) {
        if (state_ != Stopped) return;
        frames_.clear();
        frame_ = 0;
        if (ok)
            for (const auto& v : b["stackFrames"].toArray()) {
                const QJsonObject o = v.toObject();
                Frame f;
                f.id = o["id"].toInt();
                f.name = o["name"].toString();
                f.line = o["line"].toInt() - 1;
                f.col = o["column"].toInt() - 1;
                f.path = QDir::fromNativeSeparators(o["source"].toObject()["path"].toString());
                frames_ << f;
            }
        // the first one whose source there is
        for (int i = 0; i < frames_.size(); ++i)
            if (!frames_[i].path.isEmpty() && QFileInfo::exists(frames_[i].path)) {
                frame_ = i;
                break;
            }
        emit stateChanged();
        emit framesChanged();
    });
}

void Debugger::pickFrame(int i) {
    if (i < 0 || i >= frames_.size()) return;
    frame_ = i;
    emit framesChanged();
}

void Debugger::pickThread(int id) {
    if (state_ != Stopped || id == thread_) return;
    thread_ = id;
    loadFrames();
}

void Debugger::scopes(const Vars& f) {
    if (state_ != Stopped || frames_.isEmpty()) return f({});
    dap_->request("scopes", {{"frameId", frames_[frame_].id}}, [f](bool ok, const QJsonObject& b, const QString&) { f(ok ? b["scopes"].toArray() : QJsonArray()); });
}

void Debugger::variables(int ref, const Vars& f) {
    if (state_ != Stopped || !ref) return f({});
    dap_->request("variables", {{"variablesReference", ref}}, [f](bool ok, const QJsonObject& b, const QString&) { f(ok ? b["variables"].toArray() : QJsonArray()); });
}

void Debugger::evaluate(const QString& e, const QString& context, const std::function<void(bool, const QString&, int, const QString&)>& f) {
    if (!dap_ || (state_ != Stopped && context != "repl")) return f(false, {}, 0, {});
    QJsonObject a{{"expression", e}, {"context", context}};
    if (!frames_.isEmpty()) a["frameId"] = frames_[frame_].id;
    dap_->request("evaluate", a, [f](bool ok, const QJsonObject& b, const QString& err) { f(ok, ok ? b["result"].toString() : err, b["variablesReference"].toInt(), b["type"].toString()); });
}

void Debugger::setVariable(int ref, const QString& name, const QString& value, const std::function<void(bool, const QString&)>& f) {
    if (state_ != Stopped) return f(false, {});
    dap_->request("setVariable", {{"variablesReference", ref}, {"name", name}, {"value", value}}, [f](bool ok, const QJsonObject& b, const QString& err) { f(ok, ok ? b["value"].toString() : err); });
}
