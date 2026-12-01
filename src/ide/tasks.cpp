#include "tasks.h"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QToolButton>
#include <QVBoxLayout>

#include "../i18n.h"
#include "../theme.h"
#include "../winapi.h"
#include "tools.h"

namespace tasks {
namespace {
QByteArray read(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString quoted(const QString& s) { return s.contains(' ') && !s.startsWith('"') ? "\"" + s + "\"" : s; }

QMap<QString, QString> envOf(const QJsonObject& o) {
    QMap<QString, QString> m;
    for (auto it = o.begin(); it != o.end(); ++it) m[it.key()] = it.value().toString();
    return m;
}
}  // namespace

QByteArray plainJson(QByteArray in) {
    QByteArray out;
    out.reserve(in.size());
    bool text = false;
    for (qsizetype i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (text) {
            out += c;
            if (c == '\\' && i + 1 < in.size()) out += in[++i];
            else if (c == '"') text = false;
        } else if (c == '"') {
            text = true;
            out += c;
        } else if (c == '/' && i + 1 < in.size() && in[i + 1] == '/') {
            while (i + 1 < in.size() && in[i + 1] != '\n') ++i;
        } else if (c == '/' && i + 1 < in.size() && in[i + 1] == '*') {
            const qsizetype e = in.indexOf("*/", i + 2);
            i = e < 0 ? in.size() : e + 1;
        } else {
            out += c;
        }
    }
    // a comma before a closing bracket
    static const QRegularExpression comma(",(\\s*[\\]}])");
    return QString::fromUtf8(out).replace(comma, "\\1").toUtf8();
}

QString file(const QString& folder) { return folder + "/.freepad/tasks.json"; }

bool makeFile(const QString& folder, QString* err) {
    const QString f = file(folder);
    if (QFileInfo::exists(f)) return true;
    QDir().mkpath(QFileInfo(f).absolutePath());
    QFile out(f);
    if (!out.open(QIODevice::WriteOnly)) {
        *err = out.errorString();
        return false;
    }
    out.write("// Tasks of this project. Run them with \"Run a task\" (Shift+F7), the one marked as build with Ctrl+F7.\n"
              "{\n"
              "  \"tasks\": [\n"
              "    {\n"
              "      \"name\": \"Say hello\",\n"
              "      \"command\": \"echo Hello\",\n"
              "      \"dir\": \"\",\n"
              "      \"env\": {},\n"
              "      \"build\": true\n"
              "    }\n"
              "  ]\n"
              "}\n");
    return true;
}

QVector<Task> find(const QString& folder) {
    QVector<Task> out;
    if (folder.isEmpty()) return out;
    const QDir d(folder);
    auto add = [&](const QString& name, const QString& command, const QString& source, bool build = false, const QString& dir = {}) {
        Task t;
        t.name = name;
        t.command = command;
        t.dir = dir.isEmpty() ? folder : dir;
        t.source = source;
        t.build = build;
        out << t;
    };
    // the project's own
    for (const auto& v : QJsonDocument::fromJson(plainJson(read(file(folder)))).object()["tasks"].toArray()) {
        const QJsonObject o = v.toObject();
        Task t;
        t.name = o["name"].toString();
        t.command = o["command"].toString();
        t.dir = o["dir"].toString().isEmpty() ? folder : QDir::cleanPath(d.absoluteFilePath(o["dir"].toString()));
        t.env = envOf(o["env"].toObject());
        t.build = o["build"].toBool();
        t.source = ".freepad";
        if (!t.name.isEmpty() && !t.command.isEmpty()) out << t;
    }
    // Visual Studio Code's
    for (const auto& v : QJsonDocument::fromJson(plainJson(read(folder + "/.vscode/tasks.json"))).object()["tasks"].toArray()) {
        const QJsonObject o = v.toObject();
        const QString type = o["type"].toString("process");
        if (type != "shell" && type != "process") continue;
        Task t;
        t.name = o["label"].toString(o["taskName"].toString());
        t.command = type == "process" ? quoted(o["command"].toString()) : o["command"].toString();
        for (const auto& a : o["args"].toArray()) t.command += " " + quoted(a.isObject() ? a.toObject()["value"].toString() : a.toString());
        const QJsonObject opt = o["options"].toObject();
        auto expand = [&](QString s) { return s.replace("${workspaceFolder}", QDir::toNativeSeparators(folder)).replace("${workspaceRoot}", QDir::toNativeSeparators(folder)); };
        if (t.command.contains("${file")) continue;  // needs a file to go with it
        t.command = expand(t.command);
        t.dir = opt["cwd"].toString().isEmpty() ? folder : expand(opt["cwd"].toString());
        t.env = envOf(opt["env"].toObject());
        const QJsonValue g = o["group"];
        t.build = (g.isString() ? g.toString() : g.toObject()["kind"].toString()) == "build";
        t.source = ".vscode";
        if (!t.name.isEmpty() && !t.command.trimmed().isEmpty()) out << t;
    }
    if (d.exists("package.json")) {
        const QJsonObject s = QJsonDocument::fromJson(read(folder + "/package.json")).object()["scripts"].toObject();
        const QString pm = d.exists("pnpm-lock.yaml") ? "pnpm" : d.exists("yarn.lock") ? "yarn" : d.exists("bun.lockb") || d.exists("bun.lock") ? "bun" : "npm";
        for (auto it = s.begin(); it != s.end(); ++it) add(it.key(), pm + " run " + it.key(), "package.json", it.key() == "build");
        add("install", pm + " install", "package.json");
    }
    for (const QString mk : {"Makefile", "makefile", "GNUmakefile"})
        if (d.exists(mk)) {
            static const QRegularExpression re("^([A-Za-z0-9][A-Za-z0-9_.-]*)\\s*:(?!=)", QRegularExpression::MultilineOption);
            const QString text = QString::fromUtf8(read(folder + "/" + mk));
            QSet<QString> seen;
            auto it = re.globalMatch(text);
            while (it.hasNext() && seen.size() < 60) {
                const QString n = it.next().captured(1);
                if (seen.contains(n)) continue;
                add(n, (tools::find("make").isEmpty() && !tools::find("mingw32-make").isEmpty() ? QString("mingw32-make ") : QString("make ")) + n, mk, seen.isEmpty());
                seen << n;
            }
            break;
        }
    if (d.exists("CMakeLists.txt")) {
        add("Configure", "cmake -S . -B build", "CMake");
        add("Build", "cmake --build build", "CMake", true);
        add("Clean", "cmake --build build --target clean", "CMake");
    }
    if (d.exists("Cargo.toml")) {
        add("build", "cargo build", "Cargo", true);
        add("build --release", "cargo build --release", "Cargo");
        add("run", "cargo run", "Cargo");
        add("test", "cargo test", "Cargo");
        add("clippy", "cargo clippy", "Cargo");
    }
    if (d.exists("go.mod")) {
        add("build", "go build ./...", "Go", true);
        add("test", "go test ./...", "Go");
        add("vet", "go vet ./...", "Go");
    }
    const QStringList net = d.entryList({"*.sln", "*.slnx", "*.csproj", "*.fsproj", "*.vbproj"}, QDir::Files);
    if (!net.isEmpty()) {
        add("build", "dotnet build", ".NET", true);
        add("run", "dotnet run", ".NET");
        add("test", "dotnet test", ".NET");
    }
    if (d.exists("pom.xml")) {
        const QString mvn = d.exists("mvnw.cmd") ? "mvnw.cmd" : "mvn";
        add("package", mvn + " package", "Maven", true);
        add("test", mvn + " test", "Maven");
        add("clean", mvn + " clean", "Maven");
    }
    if (d.exists("build.gradle") || d.exists("build.gradle.kts")) {
        const QString g = d.exists("gradlew.bat") ? "gradlew.bat" : "gradle";
        add("build", g + " build", "Gradle", true);
        add("test", g + " test", "Gradle");
        add("run", g + " run", "Gradle");
    }
    if (d.exists("pyproject.toml") || d.exists("requirements.txt")) {
        const QString py = d.exists(".venv/Scripts/python.exe") ? ".venv\\Scripts\\python.exe" : tools::find("py").isEmpty() ? "python" : "py";
        if (d.exists("requirements.txt")) add("Install what it needs", py + " -m pip install -r requirements.txt", "Python");
        if (d.exists("pyproject.toml")) add("Install it here", py + " -m pip install -e .", "Python");
        if (!d.exists(".venv")) add("Make a virtual environment", py + " -m venv .venv", "Python");
    }
    if (d.exists("build.zig")) add("build", "zig build", "Zig", true);
    if (d.exists("pubspec.yaml")) add("get", "dart pub get", "Dart");
    if (d.exists("justfile") || d.exists("Justfile")) {
        static const QRegularExpression re("^@?([A-Za-z0-9_-]+)[^:=\\n]*:(?!=)", QRegularExpression::MultilineOption);
        auto it = re.globalMatch(QString::fromUtf8(read(folder + (d.exists("justfile") ? "/justfile" : "/Justfile"))));
        while (it.hasNext()) {
            const QString n = it.next().captured(1);
            add(n, "just " + n, "just");
        }
    }
    return out;
}
}  // namespace tasks

// ---------------------------------------------------------------- running a file
QString RunSetup::toText() const {
    if (isEmpty()) return {};
    QJsonObject e;
    for (auto it = env.begin(); it != env.end(); ++it) e[it.key()] = it.value();
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"args", args}, {"dir", dir}, {"env", e}}).toJson(QJsonDocument::Compact));
}

RunSetup RunSetup::fromText(const QString& s) {
    const QJsonObject o = QJsonDocument::fromJson(s.toUtf8()).object();
    RunSetup r;
    r.args = o["args"].toString();
    r.dir = o["dir"].toString();
    const QJsonObject e = o["env"].toObject();
    for (auto it = e.begin(); it != e.end(); ++it) r.env[it.key()] = it.value().toString();
    return r;
}

RunDialog::RunDialog(const QString& title, const RunSetup& s, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tx("Run with arguments"));
    setMinimumWidth(480);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(12);
    v->addWidget(theme::label(title, theme::Type::Title));
    auto* f = new QFormLayout;
    f->setHorizontalSpacing(14);
    f->setVerticalSpacing(10);
    args_ = new QLineEdit(s.args);
    args_->setPlaceholderText("--name value \"with spaces\"");
    args_->setFont(QFont(theme::monoFamily()));
    f->addRow(tx("Arguments"), args_);
    auto* row = new QHBoxLayout;
    dir_ = new QLineEdit(s.dir);
    dir_->setPlaceholderText(tx("The file's folder"));
    auto* pick = theme::iconButton("folder", "Choose…", 14);
    row->addWidget(dir_, 1);
    row->addWidget(pick);
    f->addRow(tx("Folder"), row);
    env_ = new QPlainTextEdit;
    QStringList lines;
    for (auto it = s.env.begin(); it != s.env.end(); ++it) lines << it.key() + "=" + it.value();
    env_->setPlainText(lines.join('\n'));
    env_->setPlaceholderText("NAME=value");
    env_->setFixedHeight(84);
    env_->setTabChangesFocus(true);
    env_->setFont(QFont(theme::monoFamily()));
    f->addRow(tx("Environment"), env_);
    v->addLayout(f);
    auto* note = theme::label("Kept for this file. Running and debugging use it from now on.", theme::Type::Caption, "hint");
    v->addWidget(note);
    auto* b = new QHBoxLayout;
    auto* clear = new QPushButton(tx("Clear"));
    auto* cancel = new QPushButton(tx("Cancel"));
    auto* ok = new QPushButton(tx("Run"));
    ok->setProperty("accent", true);
    ok->setDefault(true);
    b->addWidget(clear);
    b->addStretch(1);
    b->addWidget(cancel);
    b->addWidget(ok);
    v->addLayout(b);
    connect(pick, &QToolButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tx("Folder"), dir_->text());
        if (!d.isEmpty()) dir_->setText(QDir::toNativeSeparators(d));
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        args_->clear();
        dir_->clear();
        env_->clear();
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    winapi::setCaptionColor(winId(), theme::t().panel);
}

RunSetup RunDialog::setup() const {
    RunSetup s;
    s.args = args_->text().trimmed();
    s.dir = dir_->text().trimmed();
    for (const QString& l : env_->toPlainText().split('\n')) {
        const int eq = int(l.indexOf('='));
        if (eq > 0) s.env[l.left(eq).trimmed()] = l.mid(eq + 1).trimmed();
    }
    return s;
}
