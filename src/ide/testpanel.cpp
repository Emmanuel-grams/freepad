#include "testpanel.h"

#include "../motionfx.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProcess>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>

#include "../i18n.h"
#include "../winapi.h"
#include "../theme.h"
#include "../widgets.h"
#include "panels.h"
#include "tools.h"

using theme::t;

namespace {
QString readText(const QString& path, qint64 max = 400'000) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.read(max)) : QString();
}

QStringList testFiles(const QString& folder, const QStringList& patterns, int max) {
    static const QSet<QString> skip = {"node_modules", ".git", ".venv", "venv", "__pycache__", "build", "dist", "target", "bin", "obj", ".tox"};
    QStringList out, dirs{folder};
    int seen = 0;
    while (!dirs.isEmpty() && out.size() < max && seen < 3000) {
        const QDir d(dirs.takeFirst());
        ++seen;
        for (const QString& f : d.entryList(patterns, QDir::Files)) out << d.filePath(f);
        for (const QString& s : d.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks))
            if (!skip.contains(s)) dirs << d.filePath(s);
    }
    return out;
}

QString pythonIn(const QString& folder) {
    for (const char* v : {".venv", "venv", "env"})
        if (const QString p = folder + "/" + v + "/Scripts/python.exe"; QFileInfo::exists(p)) return p;
    for (const char* n : {"py", "python", "python3"})
        if (const QString p = tools::find(n); !p.isEmpty()) return p;
    return {};
}

QIcon stateIcon(TestCase::State s) {
    switch (s) {
    case TestCase::Passed: return theme::icon("accept", theme::Tint::Good);
    case TestCase::Failed: return theme::icon("error", theme::Tint::Bad);
    case TestCase::Skipped: return theme::icon("minus", theme::Tint::Warn);
    case TestCase::Running: return theme::icon("refresh", theme::Tint::Accent);
    case TestCase::Queued: return theme::icon("more", theme::Tint::Dim);
    default: return theme::icon("beaker", theme::Tint::Dim);
    }
}
}  // namespace

// ---------------------------------------------------------------- runner
TestRunner::TestRunner(QObject* parent) : QObject(parent) {}

void TestRunner::setFolder(const QString& dir) {
    if (dir == folder_) return;
    stop();
    folder_ = dir;
    kind_ = {};
    tests_.clear();
    index_.clear();
    output_.clear();
    emit changed();
}

int TestRunner::count(TestCase::State s) const {
    int n = 0;
    for (auto& x : tests_) n += x.state == s;
    return n;
}

TestCase* TestRunner::test(const QString& id, bool make) {
    const int i = index_.value(id, -1);
    if (i >= 0) return &tests_[i];
    if (!make) return nullptr;
    TestCase c;
    c.id = id;
    c.name = id.section("::", -1);
    c.group = id.contains("::") ? id.section("::", 0, -2) : kind_.name;
    tests_ << c;
    index_.insert(id, int(tests_.size()) - 1);
    QMetaObject::invokeMethod(this, &TestRunner::changed, Qt::QueuedConnection);
    return &tests_.last();
}

void TestRunner::result(const QString& id, TestCase::State s, double seconds) {
    TestCase* c = test(id);
    c->state = s;
    if (seconds >= 0) c->seconds = seconds;
    emit updated();
}

void TestRunner::note(const QString& id, const QString& text) {
    if (TestCase* c = test(id, false); c && c->output.size() < 60000) c->output += text + "\n";
}

void TestRunner::stop() {
    if (!busy()) return;
    proc_->disconnect(this);
    // whatever it started goes too
    winapi::killTree(proc_->processId());
    proc_->kill();
    proc_->deleteLater();
    proc_ = nullptr;
    running_ = false;
    for (auto& x : tests_)
        if (x.state == TestCase::Queued || x.state == TestCase::Running) x.state = TestCase::Unknown;
    emit updated();
    emit finished(count(TestCase::Passed), count(TestCase::Failed));
}

void TestRunner::start(const QStringList& command, const std::function<void(int)>& done, bool lines) {
    if (command.isEmpty()) return;
    buffer_.clear();
    auto* p = new QProcess(this);
    proc_ = p;
    p->setWorkingDirectory(folder_);
    p->setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
    e.insert("PYTHONUTF8", "1");
    e.insert("PYTHONUNBUFFERED", "1");
    e.insert("PYTHONDONTWRITEBYTECODE", "1");
    e.insert("NO_COLOR", "1");
    e.insert("FORCE_COLOR", "0");
    e.insert("CARGO_TERM_COLOR", "never");
    p->setProcessEnvironment(e);
    auto read = [this, p, lines] {
        const QString s = QString::fromUtf8(p->readAllStandardOutput()).remove('\r');
        if (output_.size() < 2'000'000) output_ += s;
        buffer_ += s;
        if (!lines) return;
        for (qsizetype i; (i = buffer_.indexOf('\n')) >= 0;) {
            const QString l = buffer_.left(i);
            buffer_.remove(0, i + 1);
            if (kind_.readLine) kind_.readLine(l, this);
        }
        emit updated();
    };
    connect(p, &QProcess::readyReadStandardOutput, this, read);
    connect(p, &QProcess::finished, this, [this, p, read, done, lines](int code, QProcess::ExitStatus) {
        read();
        if (lines && !buffer_.isEmpty() && kind_.readLine) kind_.readLine(buffer_, this);
        p->deleteLater();
        if (proc_ == p) proc_ = nullptr;
        done(code);
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, done](QProcess::ProcessError er) {
        if (er != QProcess::FailedToStart) return;
        output_ += p->errorString() + "\n";
        p->deleteLater();
        if (proc_ == p) proc_ = nullptr;
        done(-1);
    });
    p->start(command.first(), command.mid(1));
}

bool TestRunner::findKind() {
    const QDir d(folder_);
    kind_ = {};
    const QString python = pythonIn(folder_);
    if (!python.isEmpty()) {
        const QStringList files = testFiles(folder_, {"test_*.py", "*_test.py", "tests.py"}, 60);
        bool unit = false, plain = false;
        for (auto& f : files) {
            const QString s = readText(f, 60'000);
            if (s.contains("unittest")) unit = true;
            static const QRegularExpression def("^(async )?def test_", QRegularExpression::MultilineOption);
            if (s.contains("pytest") || def.match(s).hasMatch()) plain = true;
        }
        const bool asked = d.exists("pytest.ini") || d.exists("conftest.py") || readText(folder_ + "/pyproject.toml").contains("[tool.pytest") || readText(folder_ + "/setup.cfg").contains("[tool:pytest]");
        if (asked || plain) {
            kind_ = pytest(python);
            return true;
        }
        if (unit) {
            kind_ = unittest(python);
            return true;
        }
    }
    if (d.exists("Cargo.toml") && !tools::find("cargo").isEmpty()) kind_ = cargo();
    else if (d.exists("go.mod") && !tools::find("go").isEmpty()) kind_ = go();
    else if (d.exists("package.json")) {
        const QString pk = readText(folder_ + "/package.json");
        if (pk.contains("\"vitest\"")) kind_ = jest(true);
        else if (pk.contains("\"jest\"")) kind_ = jest(false);
        else if (pk.contains("node --test") || !testFiles(folder_, {"*.test.js", "*.test.mjs", "*.test.cjs"}, 1).isEmpty()) kind_ = node();
    } else if (!d.entryList({"*.sln", "*.slnx", "*.csproj"}, QDir::Files).isEmpty() && !tools::find("dotnet").isEmpty()) kind_ = dotnet();
    else if (d.exists("build/CTestTestfile.cmake") && !tools::find("ctest").isEmpty()) kind_ = ctest("build");
    return !kind_.id.isEmpty();
}

void TestRunner::discover() {
    if (busy() || folder_.isEmpty()) return;
    tools::forget();
    tests_.clear();
    index_.clear();
    output_.clear();
    if (!findKind()) {
        emit changed();
        return;
    }
    const QStringList c = kind_.list ? kind_.list() : QStringList();
    if (c.isEmpty()) {
        emit changed();
        return;
    }
    start(c, [this](int code) {
        // pytest that isn't installed: Python's own runs many of the same tests
        if (kind_.id == "pytest" && code != 0 && output_.contains("No module named pytest")) {
            const QString python = pythonIn(folder_);
            kind_ = unittest(python);
            output_.clear();
            return start(kind_.list(), [this](int) {
                QVector<TestCase> l;
                kind_.readList(output_, l);
                for (auto& x : l) *test(x.id) = x;
                if (l.isEmpty()) emit said(tx("These tests need pytest, which isn't installed."));
                emit changed();
            }, false);
        }
        QVector<TestCase> l;
        kind_.readList(output_, l);
        for (auto& x : l) *test(x.id) = x;
        emit changed();
        emit updated();
    }, false);
    emit updated();
}

void TestRunner::run(const QStringList& ids) {
    if (busy() || folder_.isEmpty()) return;
    if (kind_.id.isEmpty() && !findKind()) return emit said(tx("No tests found in this folder."));
    output_.clear();
    temp_ = QDir::tempPath() + "/freepad-tests-" + QUuid::createUuid().toString(QUuid::Id128).left(10);
    for (auto& x : tests_)
        if (ids.isEmpty() || ids.contains(x.id)) {
            x.state = TestCase::Queued;
            x.seconds = -1;
            x.output.clear();
        }
    running_ = true;
    emit updated();
    start(kind_.run(ids), [this](int) {
        if (kind_.finished) kind_.finished(this);
        QFile::remove(temp_);
        running_ = false;
        // what never came up wasn't run
        for (auto& x : tests_)
            if (x.state == TestCase::Queued || x.state == TestCase::Running) x.state = TestCase::Unknown;
        emit changed();
        emit updated();
        emit finished(count(TestCase::Passed), count(TestCase::Failed));
    }, true);
}

// ---------------------------------------------------------------- the kinds
TestKind TestRunner::pytest(const QString& py) {
    TestKind k;
    k.id = "pytest";
    k.name = "pytest";
    k.list = [py] { return QStringList{py, "-m", "pytest", "--collect-only", "-q", "--no-header", "-p", "no:cacheprovider"}; };
    k.run = [py](const QStringList& ids) { return QStringList{py, "-m", "pytest", "-v", "--tb=short", "--no-header", "-p", "no:cacheprovider"} + ids; };
    const QString folder = folder_;
    auto make = [folder](const QString& id) {
        TestCase c;
        c.id = id;
        c.name = id.section("::", 1).replace("::", " › ");
        c.group = id.section("::", 0, 0);
        c.file = folder + "/" + c.group;
        return c;
    };
    k.readList = [make](const QString& out, QVector<TestCase>& l) {
        for (const QString& s : out.split('\n'))
            if (s.contains("::") && !s.startsWith(' ') && !s.startsWith("ERROR") && !s.startsWith("<")) l << make(s.trimmed());
    };
    auto inFailures = std::make_shared<QString>();
    auto section = std::make_shared<bool>(false);
    k.readLine = [make, inFailures, section](const QString& s, TestRunner* r) {
        static const QRegularExpression res(R"(^(\S+::.+?)\s+(PASSED|FAILED|ERROR|SKIPPED|XFAIL|XPASS)\b)");
        static const QRegularExpression title(R"(^_{3,} (.+?) _{3,}$)");
        const auto m = res.match(s);
        if (m.hasMatch() && !*section) {
            const QString id = m.captured(1);
            if (!r->test(id, false)) *r->test(id) = make(id);
            const QString v = m.captured(2);
            r->result(id, v == "PASSED" || v == "XPASS" || v == "XFAIL" ? TestCase::Passed : v == "SKIPPED" ? TestCase::Skipped : TestCase::Failed);
            return;
        }
        if (s.contains("= FAILURES =") || s.contains("= ERRORS =")) *section = true;
        if (s.contains("= short test summary")) {
            *section = false;
            inFailures->clear();
        }
        if (!*section) return;
        if (const auto t2 = title.match(s); t2.hasMatch()) {
            QString name = t2.captured(1);
            name.remove("ERROR at setup of ").replace('.', "::");
            inFailures->clear();
            for (auto& x : r->tests())
                if (x.id.endsWith("::" + name) && x.state == TestCase::Failed && x.output.isEmpty()) {
                    *inFailures = x.id;
                    break;
                }
            return;
        }
        if (!inFailures->isEmpty()) r->note(*inFailures, s);
    };
    return k;
}

TestKind TestRunner::unittest(const QString& py) {
    TestKind k;
    k.id = "unittest";
    k.name = "unittest";
    const QString folder = folder_;
    k.list = [py] {
        return QStringList{py, "-X", "utf8", "-c",
                           "import unittest\n"
                           "def walk(s):\n"
                           " for x in s:\n"
                           "  if isinstance(x, unittest.TestSuite): yield from walk(x)\n"
                           "  else: yield x\n"
                           "for pat in ('test*.py','*_test.py'):\n"
                           " for x in walk(unittest.defaultTestLoader.discover('.', pattern=pat)):\n"
                           "  print('TEST', x.id())\n"};
    };
    k.run = [py](const QStringList& ids) { return ids.isEmpty() ? QStringList{py, "-m", "unittest", "discover", "-v"} : QStringList{py, "-m", "unittest", "-v"} + ids; };
    auto make = [folder](const QString& id) {
        TestCase c;
        c.id = id;
        c.name = id.section('.', -1);
        c.group = id.section('.', 0, -2);
        // the module may be nested
        const QStringList p = id.split('.');
        for (int n = int(p.size()) - 1; n > 0; --n)
            if (const QString f = folder + "/" + p.mid(0, n).join('/') + ".py"; QFileInfo::exists(f)) {
                c.file = f;
                break;
            }
        return c;
    };
    k.readList = [make](const QString& out, QVector<TestCase>& l) {
        QSet<QString> seen;
        for (const QString& s : out.split('\n'))
            if (s.startsWith("TEST ") && !s.contains("_FailedTest") && !seen.contains(s)) {
                seen << s;
                l << make(s.mid(5).trimmed());
            }
    };
    auto now = std::make_shared<QString>();
    k.readLine = [make, now](const QString& s, TestRunner* r) {
        static const QRegularExpression res(R"(^(\w+) \(([\w.]+)\)(?:.*?) \.\.\. (ok|FAIL|ERROR|skipped|expected failure)?)"), head(R"(^(?:FAIL|ERROR): (\w+) \(([\w.]+)\))");
        auto idOf = [](const QString& name, const QString& where) { return where.endsWith("." + name) ? where : where + "." + name; };
        if (const auto m = res.match(s); m.hasMatch()) {
            const QString id = idOf(m.captured(1), m.captured(2)), v = m.captured(3);
            if (!r->test(id, false)) *r->test(id) = make(id);
            r->result(id, v == "ok" || v == "expected failure" ? TestCase::Passed : v == "skipped" ? TestCase::Skipped : v.isEmpty() ? TestCase::Running : TestCase::Failed);
            *now = v.isEmpty() ? id : QString();
            return;
        }
        if (const auto m = head.match(s); m.hasMatch()) {
            const QString id = idOf(m.captured(1), m.captured(2));
            r->result(id, TestCase::Failed);
            *now = id;
            return;
        }
        if (s.startsWith("=====") || (s.startsWith("Ran ") && s.contains(" test"))) return now->clear();
        if (now->isEmpty()) return;
        if (s == "ok") r->result(*now, TestCase::Passed);  // it printed something before its result
        else if (!s.startsWith("-----")) r->note(*now, s);
    };
    return k;
}

TestKind TestRunner::cargo() {
    TestKind k;
    k.id = "cargo";
    k.name = "cargo test";
    const QString exe = tools::find("cargo");
    k.list = [exe] { return QStringList{exe, "test", "--", "--list"}; };
    k.run = [exe](const QStringList& ids) { return ids.isEmpty() ? QStringList{exe, "test"} : QStringList{exe, "test", "--", "--exact"} + ids; };
    k.readList = [](const QString& out, QVector<TestCase>& l) {
        for (const QString& s : out.split('\n'))
            if (s.endsWith(": test")) {
                TestCase c;
                c.id = s.left(s.size() - 6).trimmed();
                c.name = c.id.section("::", -1);
                c.group = c.id.contains("::") ? c.id.section("::", 0, -2) : QString("tests");
                l << c;
            }
    };
    auto now = std::make_shared<QString>();
    k.readLine = [now](const QString& s, TestRunner* r) {
        static const QRegularExpression res(R"(^test (\S+)(?: - should panic)? \.\.\. (ok|FAILED|ignored))"), head(R"(^---- (\S+) stdout ----$)");
        if (const auto m = res.match(s); m.hasMatch()) return r->result(m.captured(1), m.captured(2) == "ok" ? TestCase::Passed : m.captured(2) == "ignored" ? TestCase::Skipped : TestCase::Failed);
        if (const auto m = head.match(s); m.hasMatch()) {
            *now = m.captured(1);
            return;
        }
        if (s == "failures:" || s.startsWith("test result:")) now->clear();
        else if (!now->isEmpty()) r->note(*now, s);
    };
    return k;
}

TestKind TestRunner::go() {
    TestKind k;
    k.id = "go";
    k.name = "go test";
    const QString exe = tools::find("go");
    k.list = [exe] { return QStringList{exe, "test", "-list", ".", "-json", "./..."}; };
    k.run = [exe](const QStringList& ids) {
        if (ids.isEmpty()) return QStringList{exe, "test", "-json", "./..."};
        QStringList names;
        for (auto& i : ids) names << QRegularExpression::escape(i.section("::", -1));
        QStringList pk;
        for (auto& i : ids)
            if (!pk.contains(i.section("::", 0, -2))) pk << i.section("::", 0, -2);
        return QStringList{exe, "test", "-json", "-run", "^(" + names.join('|') + ")$"} + pk;
    };
    k.readList = [](const QString& out, QVector<TestCase>& l) {
        static const QRegularExpression name("^(Test|Example|Fuzz)\\w+$");
        for (const QString& s : out.split('\n')) {
            const QJsonObject o = QJsonDocument::fromJson(s.toUtf8()).object();
            const QString n = o["Output"].toString().trimmed();
            if (o["Action"].toString() != "output" || !name.match(n).hasMatch()) continue;
            TestCase c;
            c.group = o["Package"].toString();
            c.name = n;
            c.id = c.group + "::" + n;
            l << c;
        }
    };
    k.readLine = [](const QString& s, TestRunner* r) {
        const QJsonObject o = QJsonDocument::fromJson(s.toUtf8()).object();
        const QString n = o["Test"].toString(), a = o["Action"].toString();
        if (n.isEmpty()) return;
        const QString id = o["Package"].toString() + "::" + n;
        if (a == "run") r->result(id, TestCase::Running);
        else if (a == "pass" || a == "fail" || a == "skip") r->result(id, a == "pass" ? TestCase::Passed : a == "fail" ? TestCase::Failed : TestCase::Skipped, o["Elapsed"].toDouble(-1));
        else if (a == "output") r->note(id, o["Output"].toString().trimmed());
    };
    return k;
}

TestKind TestRunner::ctest(const QString& build) {
    TestKind k;
    k.id = "ctest";
    k.name = "ctest";
    const QString exe = tools::find("ctest");
    k.list = [exe, build] { return QStringList{exe, "--test-dir", build, "-N"}; };
    k.run = [exe, build](const QStringList& ids) {
        QStringList a{exe, "--test-dir", build, "--output-on-failure"};
        if (!ids.isEmpty()) {
            QStringList q;
            for (auto& i : ids) q << QRegularExpression::escape(i);
            a << "-R" << "^(" + q.join('|') + ")$";
        }
        return a;
    };
    k.readList = [](const QString& out, QVector<TestCase>& l) {
        static const QRegularExpression re("^\\s*Test\\s+#\\d+: (.+)$");
        for (const QString& s : out.split('\n'))
            if (const auto m = re.match(s); m.hasMatch()) {
                TestCase c;
                c.id = c.name = m.captured(1).trimmed();
                c.group = "ctest";
                l << c;
            }
    };
    auto now = std::make_shared<QString>();
    k.readLine = [now](const QString& s, TestRunner* r) {
        static const QRegularExpression begin(R"(^\s*Start\s+\d+: (.+)$)"), end(R"(^\s*\d+/\d+ Test\s+#\d+: (.+?) \.*\s*(\*\*\*\S+|Passed|\S+)\s+([\d.]+) sec)");
        if (const auto m = begin.match(s); m.hasMatch()) {
            now->clear();
            return r->result(m.captured(1).trimmed(), TestCase::Running);
        }
        if (const auto m = end.match(s); m.hasMatch()) {
            const QString id = m.captured(1).trimmed(), v = m.captured(2);
            r->result(id, v == "Passed" ? TestCase::Passed : v.contains("Skipped") ? TestCase::Skipped : TestCase::Failed, m.captured(3).toDouble());
            *now = v == "Passed" ? QString() : id;
            return;
        }
        if (s.contains("% tests passed")) now->clear();
        if (!now->isEmpty()) r->note(*now, s);
    };
    return k;
}

TestKind TestRunner::dotnet() {
    TestKind k;
    k.id = "dotnet";
    k.name = "dotnet test";
    const QString exe = tools::find("dotnet");
    k.list = [exe] { return QStringList{exe, "test", "--list-tests", "--nologo"}; };
    k.run = [exe](const QStringList& ids) {
        QStringList a{exe, "test", "--nologo", "--logger", "console;verbosity=normal"};
        if (!ids.isEmpty()) {
            QStringList q;
            for (auto& i : ids) q << "FullyQualifiedName~" + i.section('(', 0, 0);
            a << "--filter" << q.join('|');
        }
        return a;
    };
    k.readList = [](const QString& out, QVector<TestCase>& l) {
        bool on = false;
        for (const QString& s : out.split('\n')) {
            if (s.startsWith("The following Tests are available")) on = true;
            else if (on && s.startsWith("    ")) {
                TestCase c;
                c.id = s.trimmed();
                c.name = c.id.section('.', -1);
                c.group = c.id.section('.', 0, -2);
                l << c;
            }
        }
    };
    auto now = std::make_shared<QString>();
    k.readLine = [now](const QString& s, TestRunner* r) {
        static const QRegularExpression res(R"(^\s+(Passed|Failed|Skipped) (\S.*?)(?: \[(?:< )?([\d.]+) (ms|s)\])?$)");
        if (const auto m = res.match(s); m.hasMatch()) {
            const QString v = m.captured(1), id = m.captured(2);
            r->result(id, v == "Passed" ? TestCase::Passed : v == "Failed" ? TestCase::Failed : TestCase::Skipped, m.captured(3).isEmpty() ? -1 : m.captured(3).toDouble() / (m.captured(4) == "ms" ? 1000 : 1));
            *now = v == "Failed" ? id : QString();
            return;
        }
        if (!now->isEmpty()) r->note(*now, s);
    };
    return k;
}

TestKind TestRunner::jest(bool vitest) {
    TestKind k;
    k.id = vitest ? "vitest" : "jest";
    k.name = k.id;
    const QString npx = tools::find("npx.cmd").isEmpty() ? tools::find("npx") : tools::find("npx.cmd");
    k.run = [this, npx, vitest](const QStringList& ids) {
        QStringList a = vitest ? QStringList{npx, "vitest", "run", "--reporter=json", "--outputFile=" + temp_} : QStringList{npx, "jest", "--json", "--outputFile=" + temp_};
        if (!ids.isEmpty()) {
            QStringList q;
            for (auto& i : ids) q << QRegularExpression::escape(i.section("::", -1));
            a << "-t" << "(" + q.join('|') + ")$";
        }
        return a;
    };
    const QString folder = folder_;
    k.finished = [folder](TestRunner* r) {
        for (const auto& f : QJsonDocument::fromJson(readText(r->tempFile(), 50'000'000).toUtf8()).object()["testResults"].toArray()) {
            const QString file = QDir::fromNativeSeparators(f.toObject()["name"].toString());
            const QString rel = QDir(folder).relativeFilePath(file);
            for (const auto& v : f.toObject()["assertionResults"].toArray()) {
                const QJsonObject o = v.toObject();
                const QString id = rel + "::" + o["fullName"].toString();
                TestCase* c = r->test(id);
                c->file = file;
                c->group = rel;
                c->name = o["fullName"].toString();
                const QString s = o["status"].toString();
                r->result(id, s == "passed" ? TestCase::Passed : s == "failed" ? TestCase::Failed : TestCase::Skipped, o["duration"].toDouble(-1000) / 1000);
                for (const auto& m : o["failureMessages"].toArray()) r->note(id, m.toString());
            }
        }
    };
    return k;
}

TestKind TestRunner::node() {
    TestKind k;
    k.id = "node";
    k.name = "node --test";
    const QString exe = tools::find("node");
    k.run = [exe](const QStringList& ids) {
        QStringList a{exe, "--test", "--test-reporter=tap"};
        for (auto& i : ids) a << "--test-name-pattern=^" + QRegularExpression::escape(i) + "$";
        return a;
    };
    auto now = std::make_shared<QString>();
    k.readLine = [now](const QString& s, TestRunner* r) {
        static const QRegularExpression res(R"(^\s*(not ok|ok) \d+ - (.+?)( # (?:SKIP|TODO).*)?$)"), ms(R"(^\s*duration_ms: ([\d.]+))");
        if (const auto m = res.match(s); m.hasMatch()) {
            const QString id = m.captured(2);
            if (id.endsWith(".js") || id.endsWith(".mjs") || id.endsWith(".cjs")) return now->clear();  // the file itself
            r->result(id, !m.captured(3).isEmpty() ? TestCase::Skipped : m.captured(1) == "ok" ? TestCase::Passed : TestCase::Failed);
            *now = id;
            return;
        }
        if (now->isEmpty()) return;
        if (const auto m = ms.match(s); m.hasMatch()) {
            if (TestCase* c = r->test(*now, false)) c->seconds = m.captured(1).toDouble() / 1000;
            return;
        }
        if (s.trimmed() == "...") return now->clear();
        if (TestCase* c = r->test(*now, false); c && c->state == TestCase::Failed && s.trimmed() != "---") r->note(*now, s.mid(2));
    };
    return k;
}

// ---------------------------------------------------------------- panel
TestPanel::TestPanel(QWidget* parent) : QWidget(parent) {
    runner_ = new TestRunner(this);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    all_ = theme::iconButton("play", "Run all tests", 13);
    failed_ = theme::iconButton("undo", "Run those that failed", 13);
    stop_ = theme::iconButton("stop", "Stop", 12);
    auto* rf = theme::iconButton("refresh", "Look for tests", 13);
    v->addWidget(panelHeader("Tests", {all_, failed_, stop_, rf}));
    stack_ = new QStackedWidget;
    empty_ = new EmptyState("beaker", "No tests", "Open a folder with tests: Python, Rust, Go, JavaScript, .NET and CMake projects are recognised.", "Look again");
    stack_->addWidget(empty_);
    auto* page = new QWidget;
    auto* pv = new QVBoxLayout(page);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(0);
    summary_ = theme::label({}, theme::Type::Caption, "dim");
    summary_->setContentsMargins(14, 0, 10, 8);
    pv->addWidget(summary_);
    split_ = new QSplitter(Qt::Vertical);
    tree_ = new QTreeWidget;
    tree_->setHeaderHidden(true);
    tree_->setRootIsDecorated(true);
    tree_->setIndentation(14);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setUniformRowHeights(true);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setAccessibleName(tx("Tests"));
    useRichRows(tree_);
    out_ = new QPlainTextEdit;
    out_->setReadOnly(true);
    out_->setFrameShape(QFrame::NoFrame);
    QFont mono(theme::monoFamily());
    mono.setPixelSize(12);
    out_->setFont(mono);
    out_->setLineWrapMode(QPlainTextEdit::NoWrap);
    out_->setPlaceholderText(tx("What a test printed, and why it failed."));
    out_->setAccessibleName(tx("Test output"));
    split_->addWidget(tree_);
    split_->addWidget(out_);
    split_->setStretchFactor(0, 1);
    split_->setSizes({400, 160});
    pv->addWidget(split_, 1);
    stack_->addWidget(page);
    v->addWidget(stack_, 1);

    soon_ = new QTimer(this);
    soon_->setSingleShot(true);
    soon_->setInterval(60);
    connect(soon_, &QTimer::timeout, this, &TestPanel::refresh);
    connect(all_, &QToolButton::clicked, this, &TestPanel::runAll);
    connect(failed_, &QToolButton::clicked, this, &TestPanel::runFailed);
    connect(stop_, &QToolButton::clicked, runner_, &TestRunner::stop);
    connect(rf, &QToolButton::clicked, runner_, &TestRunner::discover);
    connect(empty_, &EmptyState::clicked, runner_, &TestRunner::discover);
    connect(runner_, &TestRunner::changed, this, &TestPanel::rebuild);
    connect(runner_, &TestRunner::updated, this, [this] {
        if (!soon_->isActive()) soon_->start();
    });
    connect(runner_, &TestRunner::said, this, [this](const QString& s) { emit said(s, true); });
    connect(runner_, &TestRunner::finished, this, [this](int ok, int bad) {
        refresh();
        if (bad) {  // show the first one that failed
            for (auto& x : runner_->tests())
                if (x.state == TestCase::Failed) {
                    if (auto* it = itemOf(x.id)) {
                        it->parent()->setExpanded(true);
                        tree_->setCurrentItem(it);
                    }
                    break;
                }
        }
        emit said(bad ? tx("%1 of %2 tests failed.").arg(bad).arg(ok + bad) : tx("All %1 tests passed.").arg(ok), bad > 0);
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this, &TestPanel::showOutput);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it) {
        if (auto* c = runner_->test(it->data(0, Qt::UserRole).toString(), false)) emit openTest(c->file, c->name.section(" › ", -1).section('[', 0, 0));
    });
    connect(tree_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QTreeWidgetItem* it = tree_->itemAt(at);
        if (!it) return;
        const QStringList ids = idsOf(it);
        QMenu m(this);
        m.addAction(theme::icon("play"), "Run", this, [this, ids] { runner_->run(ids); })->setEnabled(!runner_->busy());
        if (auto* c = runner_->test(it->data(0, Qt::UserRole).toString(), false)) m.addAction("Go to the test", this, [this, f = c->file, n = c->name.section(" › ", -1).section('[', 0, 0)] { emit openTest(f, n); });
        m.exec(tree_->viewport()->mapToGlobal(at));
    });
    rebuild();
}

void TestPanel::setFolder(const QString& dir) {
    looked_ = looked_ && dir == runner_->folder();
    runner_->setFolder(dir);
    if (isVisible()) shown();
}

void TestPanel::shown() {
    if (looked_ || runner_->folder().isEmpty()) return;
    looked_ = true;
    runner_->discover();
}

void TestPanel::runAll() {
    runner_->run();
}

void TestPanel::runFailed() {
    QStringList ids;
    for (auto& x : runner_->tests())
        if (x.state == TestCase::Failed) ids << x.id;
    if (!ids.isEmpty()) runner_->run(ids);
}

QTreeWidgetItem* TestPanel::itemOf(const QString& id) const {
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        for (int k = 0; k < tree_->topLevelItem(i)->childCount(); ++k)
            if (tree_->topLevelItem(i)->child(k)->data(0, Qt::UserRole).toString() == id) return tree_->topLevelItem(i)->child(k);
    return nullptr;
}

QStringList TestPanel::idsOf(QTreeWidgetItem* it) const {
    if (it->parent()) return {it->data(0, Qt::UserRole).toString()};
    QStringList l;
    for (int k = 0; k < it->childCount(); ++k) l << it->child(k)->data(0, Qt::UserRole).toString();
    return l;
}

void TestPanel::rebuild() {
    const QString cur = tree_->currentItem() ? tree_->currentItem()->data(0, Qt::UserRole).toString() : QString();
    QSet<QString> closed;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        if (!tree_->topLevelItem(i)->isExpanded()) closed << tree_->topLevelItem(i)->text(0);
    const QSignalBlocker b(tree_);
    tree_->clear();
    QHash<QString, QTreeWidgetItem*> groups;
    for (auto& x : runner_->tests()) {
        QTreeWidgetItem*& g = groups[x.group];
        if (!g) {
            g = new QTreeWidgetItem(tree_);
            g->setText(0, x.group);
            g->setExpanded(!closed.contains(x.group));
        }
        auto* it = new QTreeWidgetItem(g);
        it->setText(0, x.name);
        it->setData(0, Qt::UserRole, x.id);
        if (x.id == cur) tree_->setCurrentItem(it);
    }
    const bool have = !runner_->tests().isEmpty();
    stack_->setCurrentIndex(have || runner_->busy() || !runner_->kindName().isEmpty() ? 1 : 0);
    if (!have) empty_->setText("No tests", runner_->folder().isEmpty() ? "Open a folder with tests: Python, Rust, Go, JavaScript, .NET and CMake projects are recognised." : "No tests were found in this folder. Python, Rust, Go, JavaScript, .NET and CMake projects are recognised.");
    refresh();
}

void TestPanel::refresh() {
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        auto* g = tree_->topLevelItem(i);
        int bad = 0, ok = 0, busy = 0;
        for (int k = 0; k < g->childCount(); ++k) {
            auto* it = g->child(k);
            const TestCase* c = runner_->test(it->data(0, Qt::UserRole).toString(), false);
            if (!c) continue;
            bad += c->state == TestCase::Failed;
            ok += c->state == TestCase::Passed;
            busy += c->state == TestCase::Running || c->state == TestCase::Queued;
            it->setIcon(0, stateIcon(c->state));
            it->setData(0, Qt::UserRole + 21, c->seconds >= 0 ? (c->seconds < 1 ? QString("%1 ms").arg(qRound(c->seconds * 1000)) : QString("%1 s").arg(c->seconds, 0, 'f', 1)) : QString());
        }
        g->setIcon(0, stateIcon(bad ? TestCase::Failed : busy ? TestCase::Running : ok == g->childCount() ? TestCase::Passed : TestCase::Unknown));
        g->setData(0, Qt::UserRole + 24, bad ? QString("%1/%2").arg(g->childCount() - bad).arg(g->childCount()) : QString::number(g->childCount()));
        g->setData(0, Qt::UserRole + 25, bad ? "bad" : ok == g->childCount() ? "good" : "");
    }
    const bool busy = runner_->busy();
    motion::setBusy(this, busy);
    all_->setVisible(!busy);
    failed_->setVisible(!busy);
    stop_->setVisible(busy);
    const int bad = runner_->count(TestCase::Failed), ok = runner_->count(TestCase::Passed), skipped = runner_->count(TestCase::Skipped);
    failed_->setEnabled(bad > 0);
    QStringList s;
    if (ok) s << tx("%1 passed").arg(ok);
    if (bad) s << tx("%1 failed").arg(bad);
    if (skipped) s << tx("%1 skipped").arg(skipped);
    if (s.isEmpty()) s << (busy ? tx("Working…") : runner_->tests().isEmpty() ? tx("Run the tests to see them here") : tx("%1 tests").arg(runner_->tests().size()));
    summary_->setText(runner_->kindName() + ":  " + s.join(", "));
    showOutput();
}

void TestPanel::showOutput() {
    QString s;
    if (auto* it = tree_->currentItem())
        if (const auto* c = runner_->test(it->data(0, Qt::UserRole).toString(), false)) s = c->output;
    if (s.isEmpty()) s = runner_->output();
    if (out_->toPlainText() == s) return;
    const bool end = out_->verticalScrollBar()->value() >= out_->verticalScrollBar()->maximum() - 2;
    out_->setPlainText(s);
    if (end && runner_->busy()) out_->verticalScrollBar()->setValue(out_->verticalScrollBar()->maximum());
}
