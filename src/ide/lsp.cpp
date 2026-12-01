#include "lsp.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QTextBlock>
#include <QUrl>
#include <QXmlStreamReader>

#include "../theme.h"
#include "../winapi.h"
#include "tools.h"

namespace {
QString workspace;

QList<LspServer*>& servers() {
    static QList<LspServer*> l;
    return l;
}

QString markup(const QJsonValue& v) {  // MarkupContent, MarkedString or a list of them
    if (v.isString()) return v.toString();
    if (v.isArray()) {
        QStringList l;
        for (const auto& x : v.toArray()) l << markup(x);
        l.removeAll(QString());
        return l.join("\n\n");
    }
    const QJsonObject o = v.toObject();
    if (o.contains("language")) return "```" + o["language"].toString() + "\n" + o["value"].toString() + "\n```";
    return o["value"].toString();
}

Location location(const QJsonObject& o) {
    Location l;
    const bool link = o.contains("targetUri");
    l.path = lsp::toPath(o[link ? "targetUri" : "uri"].toString());
    const QJsonObject r = o[link ? "targetSelectionRange" : "range"].toObject();
    l.line = r["start"]["line"].toInt();
    l.col = r["start"]["character"].toInt();
    l.endLine = r["end"]["line"].toInt();
    l.endCol = r["end"]["character"].toInt();
    return l;
}

QString lineOf(const QString& path, int line) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    for (int i = 0; i < line && !f.atEnd(); ++i) f.readLine();
    return QString::fromUtf8(f.readLine()).trimmed();
}
}  // namespace

// ---------------------------------------------------------------- helpers
namespace lsp {
QString toUri(const QString& path) { return QString::fromLatin1(QUrl::fromLocalFile(QDir::fromNativeSeparators(path)).toEncoded()); }

QString toPath(const QString& uri) {
    QString p = QUrl(uri).toLocalFile();
    if (p.isEmpty()) p = QUrl::fromPercentEncoding(uri.toUtf8()).remove("file:///");
    if (p.size() > 1 && p[1] == ':') p[0] = p[0].toUpper();  // servers disagree about the drive letter
    return QDir::fromNativeSeparators(p);
}

void setWorkspace(const QString& folder) { workspace = folder; }
QList<LspServer*> allServers() { return servers(); }

QString rootFor(const QString& path) {
    const QString dir = QFileInfo(path).absolutePath();
    if (!workspace.isEmpty() && (dir + "/").startsWith(QDir::fromNativeSeparators(workspace) + "/", Qt::CaseInsensitive)) return workspace;
    static const QStringList marks = {".git", "package.json", "Cargo.toml", "go.mod", "pyproject.toml", "setup.py", "CMakeLists.txt", "compile_commands.json", "pom.xml",
                                      "build.gradle", "build.gradle.kts", "Gemfile", "composer.json", "mix.exs", "stack.yaml", "dune-project", "build.zig", "pubspec.yaml", "tsconfig.json"};
    QDir d(dir);
    for (int i = 0; i < 8; ++i) {
        for (auto& m : marks)
            if (d.exists(m)) return d.absolutePath();
        if (!d.cdUp()) break;
    }
    return dir;
}

void shutdown() {
    const auto all = servers();
    servers().clear();
    qDeleteAll(all);
}

QVector<Symbol> guessSymbols(const QString& text, const QString& lang) {
    QVector<Symbol> out;
    struct R {
        QRegularExpression re;
        int kind;
    };
    static const QVector<R> rules = {
        {QRegularExpression(R"(^\s*(?:export\s+|default\s+|public\s+|private\s+|protected\s+|internal\s+|abstract\s+|final\s+|sealed\s+|static\s+|partial\s+|pub(?:\([^)]*\))?\s+|data\s+|open\s+|case\s+)*(?:class|struct|interface|trait|enum|union|object|protocol|record|impl|contract|actor|type|module|namespace|package|theorem|lemma|entity|architecture)\s+([A-Za-z_][\w.:<>]*))"), 5},
        {QRegularExpression(R"(^\s*(?:export\s+|default\s+|public\s+|private\s+|protected\s+|internal\s+|static\s+|async\s+|override\s+|virtual\s+|inline\s+|extern\s+|unsafe\s+|const\s+|pub(?:\([^)]*\))?\s+|local\s+|suspend\s+|open\s+|final\s+|abstract\s+)*(?:def|fn|func|fun|function|sub|proc|procedure|method|macro|defn-?|defmacro|defun|let\s+rec|subroutine|task|rule|void)\s+\*?([A-Za-z_][\w.:?!]*))", QRegularExpression::CaseInsensitiveOption), 12},
        {QRegularExpression(R"(^\s*\((?:def[a-z-]*|define(?:-[a-z]+)?)\s+\(?([^\s()]+))"), 12},
        {QRegularExpression(R"(^\s*(?:export\s+)?(?:const|let|var)\s+([A-Za-z_$][\w$]*)\s*=\s*(?:async\s*)?(?:\([^)]*\)|[A-Za-z_$][\w$]*)\s*=>)"), 12},
        {QRegularExpression(R"(^(?!\s*(?:return|else|if|for|while|switch|catch|case|throw|new|delete|using|import|from|await|yield|do)\b)\s*(?:[A-Za-z_][\w:<>,*&\[\]]*[\s*&]+)+([A-Za-z_~][\w:~]*)\s*\([^;=]*\)\s*(?:const|noexcept|override|throws\s+[\w., ]+)?\s*\{?\s*$)"), 12},
    };
    static const QRegularExpression heading(R"(^(#{1,6})\s+(.+?)\s*#*$)"), section(R"(^\s*\[+([^\]]+)\]+\s*$)"), css(R"(^([^{}@;]+?)\s*\{)"), make(R"(^([A-Za-z0-9_./-]+)\s*:(?!=))"), sqlRe(R"(^\s*create\s+(?:or\s+replace\s+)?(?:table|view|function|procedure|trigger|index)\s+(?:if\s+not\s+exists\s+)?([\w."\[\]]+))", QRegularExpression::CaseInsensitiveOption);
    const QStringList lines = text.split('\n');
    if (lines.size() > 30000) return out;
    bool fence = false;
    for (int i = 0; i < lines.size() && out.size() < 3000; ++i) {
        const QString& s = lines[i];
        if (s.size() > 400) continue;
        Symbol y;
        y.line = i;
        if (lang == "Markdown" || lang == "R Markdown" || lang == "Quarto") {
            if (s.startsWith("```")) fence = !fence;
            const auto m = heading.match(s);
            if (fence || !m.hasMatch()) continue;
            y.name = m.captured(2);
            y.kind = 15;
            y.depth = int(m.capturedLength(1)) - 1;
            out << y;
            continue;
        }
        if (lang == "INI Files" || lang == "TOML" || lang == "InnoSetup" || lang == "EditorConfig") {
            const auto m = section.match(s);
            if (!m.hasMatch()) continue;
            y.name = m.captured(1);
            y.kind = 3;
            out << y;
            continue;
        }
        if (lang == "CSS" || lang == "SCSS" || lang == "LESSCSS") {
            const auto m = css.match(s);
            if (!m.hasMatch() || s.trimmed().startsWith("//")) continue;
            y.name = m.captured(1).simplified();
            y.kind = 5;
            int ws = 0;
            while (ws < s.size() && s[ws].isSpace()) ++ws;
            y.depth = ws / 2;
            out << y;
            continue;
        }
        if (lang == "Makefile") {
            const auto m = make.match(s);
            if (!m.hasMatch() || m.captured(1).startsWith('.')) continue;
            y.name = m.captured(1);
            out << y;
            continue;
        }
        if (lang.startsWith("SQL")) {
            const auto m = sqlRe.match(s);
            if (!m.hasMatch()) continue;
            y.name = m.captured(1);
            y.kind = 23;
            out << y;
            continue;
        }
        const QString tr = s.trimmed();
        if (tr.isEmpty() || tr.startsWith("//") || tr.startsWith('*') || (tr.startsWith('#') && !tr.startsWith("#["))) continue;
        for (auto& r : rules) {
            const auto m = r.re.match(s);
            if (!m.hasMatch()) continue;
            y.name = m.captured(1);
            y.kind = r.kind;
            y.col = int(m.capturedStart(1));
            int ws = 0;
            for (QChar c : s) {
                if (c == ' ') ++ws;
                else if (c == '\t') ws += 4;
                else break;
            }
            y.depth = ws;
            out << y;
            break;
        }
    }
    // indentation to nesting depth
    QVector<int> stack;
    for (auto& y : out) {
        if (y.kind == 15) continue;
        while (!stack.isEmpty() && stack.last() >= y.depth) stack.removeLast();
        const int d = int(stack.size());
        stack << y.depth;
        y.depth = d;
        if (d > 0 && y.kind == 12) y.kind = 6;
    }
    for (auto& y : out)
        while (y.name.endsWith(':')) y.name.chop(1);
    return out;
}
}  // namespace lsp

// ---------------------------------------------------------------- server
LspServer::LspServer(const QString& name, const QString& program, const QStringList& args, const QString& root, QObject* parent)
    : QObject(parent), name_(name), root_(root) {
    proc_ = new QProcess(this);
    proc_->setWorkingDirectory(root);
    connect(proc_, &QProcess::readyReadStandardOutput, this, &LspServer::readMore);
    connect(proc_, &QProcess::readyReadStandardError, this, [this] { lastError_ = QString::fromUtf8(proc_->readAllStandardError()).trimmed().section('\n', -1); });
    auto gone = [this](const QString& why) {
        if (dead_) return;
        dead_ = true;
        ready_ = false;
        waiting_.clear();
        servers().removeAll(this);
        emit died(why);
    };
    connect(proc_, &QProcess::errorOccurred, this, [this, gone](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) gone(proc_->errorString());
    });
    connect(proc_, &QProcess::finished, this, [this, gone] { gone(lastError_); });
    proc_->start(program, args);

    const QString uri = lsp::toUri(root);
    auto yes = [](std::initializer_list<const char*> keys) {
        QJsonObject o;
        for (auto k : keys) o[QLatin1String(k)] = true;
        return o;
    };
    QJsonObject completionItem{{"snippetSupport", true}, {"documentationFormat", QJsonArray{"markdown", "plaintext"}}, {"labelDetailsSupport", true}};
    QJsonObject text{
        {"synchronization", yes({"didSave"})},
        {"completion", QJsonObject{{"completionItem", completionItem}, {"contextSupport", true}}},
        {"hover", QJsonObject{{"contentFormat", QJsonArray{"markdown", "plaintext"}}}},
        {"signatureHelp", QJsonObject{{"signatureInformation", QJsonObject{{"parameterInformation", yes({"labelOffsetSupport"})}}}}},
        {"definition", yes({"linkSupport"})},
        {"references", QJsonObject{}},
        {"rename", QJsonObject{}},
        {"formatting", QJsonObject{}},
        {"documentSymbol", yes({"hierarchicalDocumentSymbolSupport"})},
        {"publishDiagnostics", QJsonObject{}},
    };
    QJsonObject params{
        {"processId", QCoreApplication::applicationPid()},
        {"clientInfo", QJsonObject{{"name", "Freepad"}}},
        {"rootUri", uri},
        {"rootPath", QDir::toNativeSeparators(root)},
        {"workspaceFolders", QJsonArray{QJsonObject{{"uri", uri}, {"name", QFileInfo(root).fileName()}}}},
        {"capabilities", QJsonObject{{"textDocument", moreCapabilities(text)},
                                     {"workspace", QJsonObject{{"applyEdit", true}, {"configuration", true}, {"workspaceFolders", true}, {"workspaceEdit", yes({"documentChanges"})}, {"executeCommand", QJsonObject{}}, {"symbol", QJsonObject{}}, {"semanticTokens", yes({"refreshSupport"})}, {"inlayHint", yes({"refreshSupport"})}}},
                                     {"window", yes({"workDoneProgress"})},
                                     {"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}}}},
    };
    const int id = next_++;
    waiting_[id] = [this](const QJsonValue& r) {
        caps_ = r.toObject()["capabilities"].toObject();
        ready_ = true;
        send({{"jsonrpc", "2.0"}, {"method", "initialized"}, {"params", QJsonObject{}}});
        const auto q = queue_;
        queue_.clear();
        for (auto& o : q) send(o);
        emit becameReady();
    };
    send({{"jsonrpc", "2.0"}, {"id", id}, {"method", "initialize"}, {"params", params}});
}

LspServer::~LspServer() {
    proc_->disconnect(this);
    if (proc_->state() == QProcess::NotRunning) return;
    send({{"jsonrpc", "2.0"}, {"id", next_++}, {"method", "shutdown"}});
    send({{"jsonrpc", "2.0"}, {"method", "exit"}});
    if (!proc_->waitForFinished(250)) {
        // wrappers (cmd, py) leave their child behind otherwise
        winapi::killTree(proc_->processId());
        proc_->waitForFinished(500);
    }
}

bool LspServer::can(const char* c) const {
    const QJsonValue v = caps_.value(QLatin1String(c));
    return ready_ && (v.isObject() || v.toBool());
}

void LspServer::send(const QJsonObject& o) {
    if (dead_) return;
    const QByteArray body = QJsonDocument(o).toJson(QJsonDocument::Compact);
    proc_->write("Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
}

int LspServer::request(const QString& method, const QJsonObject& params, const Reply& f) {
    const int id = next_++;
    waiting_[id] = f;
    const QJsonObject o{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
    if (ready_) send(o);
    else queue_ << o;
    return id;
}

void LspServer::notify(const QString& method, const QJsonObject& params) {
    const QJsonObject o{{"jsonrpc", "2.0"}, {"method", method}, {"params", params}};
    if (ready_) send(o);
    else queue_ << o;
}

void LspServer::readMore() {
    buf_ += proc_->readAllStandardOutput();
    for (;;) {
        const qsizetype head = buf_.indexOf("\r\n\r\n");
        if (head < 0) return;
        qsizetype len = -1;
        for (const QByteArray& l : buf_.left(head).split('\n'))
            if (l.trimmed().toLower().startsWith("content-length:")) len = l.mid(l.indexOf(':') + 1).trimmed().toLongLong();
        if (len < 0 || len > 200'000'000) {  // not what we speak
            buf_.clear();
            return;
        }
        if (buf_.size() < head + 4 + len) return;
        const QByteArray body = buf_.mid(head + 4, len);
        buf_.remove(0, head + 4 + len);
        QPointer<LspServer> alive(this);
        handle(QJsonDocument::fromJson(body).object());
        if (!alive) return;
    }
}

void LspServer::handle(const QJsonObject& o) {
    const QString method = o["method"].toString();
    if (method.isEmpty()) {
        const Reply f = waiting_.take(o["id"].toInt(-1));
        if (f) f(o.contains("error") ? QJsonValue() : o["result"]);
        return;
    }
    if (o.contains("id")) {  // it asks us something
        QJsonValue result;
        if (method == "workspace/configuration") {
            QJsonArray a;
            for (const auto& i : o["params"]["items"].toArray()) {
                Q_UNUSED(i);
                a.append(QJsonValue());
            }
            result = a;
        } else if (method == "workspace/workspaceFolders") {
            result = QJsonArray{QJsonObject{{"uri", lsp::toUri(root_)}, {"name", QFileInfo(root_).fileName()}}};
        } else if (method == "workspace/applyEdit") {
            emit editRequested(o["params"]["edit"].toObject());
            result = QJsonObject{{"applied", true}};
        } else if (method.startsWith("workspace/") && method.endsWith("/refresh")) {
            QTimer::singleShot(0, this, &LspServer::refreshWanted);
        }
        send({{"jsonrpc", "2.0"}, {"id", o["id"]}, {"result", result}});
        return;
    }
    if (method == "textDocument/publishDiagnostics") {
        QVector<Diagnostic> out;
        for (const auto& v : o["params"]["diagnostics"].toArray()) {
            const QJsonObject d = v.toObject(), r = d["range"].toObject();
            Diagnostic x;
            x.line = r["start"]["line"].toInt();
            x.col = r["start"]["character"].toInt();
            x.endLine = r["end"]["line"].toInt();
            x.endCol = r["end"]["character"].toInt();
            x.severity = d["severity"].toInt(1);
            x.message = d["message"].toString();
            x.source = d["source"].toString();
            x.raw = d;
            out << x;
        }
        emit diagnostics(lsp::toPath(o["params"]["uri"].toString()), out);
    }
}

// ---------------------------------------------------------------- document
LspDoc::LspDoc(Editor* ed, const QString& path, const QString& lang, QObject* parent)
    : QObject(parent), ed_(ed), path_(QDir::fromNativeSeparators(path)), lang_(lang), uri_(lsp::toUri(path)) {
    change_.setSingleShot(true);
    change_.setInterval(220);
    connect(&change_, &QTimer::timeout, this, &LspDoc::sendChange);
    check_.setSingleShot(true);
    check_.setInterval(700);
    connect(&check_, &QTimer::timeout, this, &LspDoc::builtInCheck);

    extras_.setSingleShot(true);
    extras_.setInterval(450);
    connect(&extras_, &QTimer::timeout, this, &LspDoc::refreshExtras);

    const auto s = tools::serverFor(lang);
    if (!s.program.isEmpty()) {
        const QString root = lsp::rootFor(path_);
        for (auto* x : servers())
            if (x->name() == s.name && x->property("root").toString() == root) srv_ = x;
        if (!srv_) {
            srv_ = new LspServer(s.name, s.program, s.args, root, qApp);
            srv_->setProperty("root", root);
            servers() << srv_;
        }
        ++srv_->users;
        connect(srv_, &LspServer::becameReady, this, [this] {
            open();
            emit statusChanged();
        });
        connect(srv_, &LspServer::died, this, [this](const QString& why) {
            opened_ = false;
            if (ed_) {
                ed_->setDiagnostics({});
                ed_->setSemantic({});
                ed_->setInlays({});
            }
            emit message(QString("The language server %1 stopped. %2").arg(srv_ ? srv_->name() : QString(), why));
            emit statusChanged();
            emit diagnosticsChanged();
        });
        connect(srv_, &LspServer::diagnostics, this, [this](const QString& p, const QVector<Diagnostic>& d) {
            if (!ed_ || p.compare(path_, Qt::CaseInsensitive) != 0) return;
            ed_->setDiagnostics(d);
            emit diagnosticsChanged();
        });
        connect(srv_, &LspServer::editRequested, this, [this](const QJsonObject& e) {
            // one document passes it on: the window changes every file it names
            QJsonObject ch = e["changes"].toObject();
            QStringList uris = ch.keys();
            for (const auto& v : e["documentChanges"].toArray()) uris << v.toObject().value("textDocument").toObject().value("uri").toString();
            for (auto& u : uris)
                if (lsp::toPath(u).compare(path_, Qt::CaseInsensitive) == 0) return emit applyEdit(e);
        });
        connect(srv_, &LspServer::refreshWanted, &extras_, qOverload<>(&QTimer::start));
        connect(ed_, &Editor::completionAccepted, this, &LspDoc::completed);
        if (srv_->ready()) open();
    }
    connect(ed_->document(), &QTextDocument::contentsChanged, this, [this] {
        if (srv_ && !srv_->dead()) change_.start();
        else check_.start();
    });
    connect(ed_, &Editor::completionWanted, this, [this](int line, int col, const QString& trigger, int id) {
        if (!opened_ || !srv_ || !srv_->can("completionProvider")) return;
        sendChange();
        QJsonObject p{{"textDocument", textDoc()}, {"position", pos(line, col)}};
        const QJsonArray triggers = srv_->caps()["completionProvider"]["triggerCharacters"].toArray();
        p["context"] = trigger.isEmpty() || !triggers.contains(trigger.right(1)) ? QJsonObject{{"triggerKind", 1}} : QJsonObject{{"triggerKind", 2}, {"triggerCharacter", trigger.right(1)}};
        ask("textDocument/completion", p, [this, id](const QJsonValue& r) {
            if (!ed_) return;
            const QJsonArray a = r.isArray() ? r.toArray() : r.toObject()["items"].toArray();
            QVector<CompletionItem> out;
            out.reserve(a.size());
            for (const auto& v : a) {
                const QJsonObject o = v.toObject();
                CompletionItem i;
                i.label = o["label"].toString().trimmed();
                i.insert = o["textEdit"].isObject() ? o["textEdit"]["newText"].toString() : o["insertText"].toString(i.label);
                i.detail = o["labelDetails"]["detail"].toString() + o["detail"].toString();
                i.doc = markup(o["documentation"]);
                i.sort = o["sortText"].toString(i.label);
                i.kind = o["kind"].toInt(1);
                i.snippet = o["insertTextFormat"].toInt(1) == 2;
                if (i.snippet && !i.insert.contains('$')) i.snippet = false;
                i.raw = o;
                // "print(value)" as a label: what you type is only the name
                if (!i.snippet && i.insert.contains('(') && i.insert == i.label && i.kind <= 4) i.insert = i.insert.section('(', 0, 0);
                out << i;
                if (out.size() > 3000) break;
            }
            ed_->addCompletions(out, id);
        });
    });
    connect(ed_, &Editor::hoverWanted, this, [this](int line, int col, int id) {
        if (!opened_ || !srv_ || !srv_->can("hoverProvider") || ed_->property("debugging").toBool()) return;
        sendChange();
        ask("textDocument/hover", {{"textDocument", textDoc()}, {"position", pos(line, col)}}, [this, id](const QJsonValue& r) {
            if (ed_ && r.isObject()) ed_->showHover(markup(r.toObject()["contents"]), id);
        });
    });
    connect(ed_, &Editor::signatureWanted, this, [this](int line, int col) {
        if (!opened_ || !srv_ || !srv_->can("signatureHelpProvider")) return;
        sendChange();
        ask("textDocument/signatureHelp", {{"textDocument", textDoc()}, {"position", pos(line, col)}}, [this](const QJsonValue& r) {
            if (!ed_) return;
            const QJsonObject o = r.toObject();
            const QJsonArray sigs = o["signatures"].toArray();
            if (sigs.isEmpty()) return ed_->showSignature({});
            const QJsonObject s = sigs[qBound(0, o["activeSignature"].toInt(), int(sigs.size()) - 1)].toObject();
            const QString label = s["label"].toString();
            const int active = s.contains("activeParameter") ? s["activeParameter"].toInt() : o["activeParameter"].toInt();
            const QJsonValue pl = s["parameters"].toArray().at(active).toObject()["label"];
            int a = -1, e = -1;
            if (pl.isArray()) {
                a = pl.toArray()[0].toInt();
                e = pl.toArray()[1].toInt();
            } else if (pl.isString() && !pl.toString().isEmpty()) {
                a = int(label.indexOf(pl.toString(), qMax<qsizetype>(0, label.indexOf('('))));
                e = a + int(pl.toString().size());
            }
            QString html = a >= 0 && e <= label.size() ? label.left(a).toHtmlEscaped() + QString("<b style='color:%1'>").arg(theme::t().accentText.name()) + label.mid(a, e - a).toHtmlEscaped() + "</b>" + label.mid(e).toHtmlEscaped()
                                                       : label.toHtmlEscaped();
            html = QString("<span style='font-family:\"%1\"'>%2</span>").arg(theme::monoFamily(), html);
            const QString doc = markup(s["documentation"]).section("\n\n", 0, 0).trimmed();
            if (!doc.isEmpty() && doc.size() < 300) html += QString("<br><span style='color:%1'>%2</span>").arg(theme::t().text2.name(), doc.toHtmlEscaped());
            ed_->showSignature(html);
        });
    });
    connect(ed_, &Editor::definitionWanted, this, &LspDoc::definition);
    if (!srv_) QTimer::singleShot(300, this, &LspDoc::builtInCheck);
}

// An answer that comes when its document is closed already is nobody's.
void LspDoc::ask(const QString& method, const QJsonObject& params, const LspServer::Reply& f) {
    srv_->request(method, params, [alive = QPointer<LspDoc>(this), f](const QJsonValue& r) {
        if (alive) f(r);
    });
}

LspDoc::~LspDoc() {
    if (ed_) ed_->disconnect(this);
    if (srv_) {
        if (opened_) srv_->notify("textDocument/didClose", {{"textDocument", textDoc()}});
        --srv_->users;
        LspServer* s = srv_;
        if (s->users <= 0) QTimer::singleShot(20000, s, [s] {  // not at once: the next file may need it
            if (s->users <= 0) {
                servers().removeAll(s);
                s->deleteLater();
            }
        });
    }
    if (checker_) checker_->kill();
}

QString LspDoc::status() const {
    if (!srv_) return {};
    return srv_->dead() ? srv_->name() + " stopped" : srv_->ready() ? srv_->name() : srv_->name() + "…";
}

QJsonObject LspDoc::pos(int line, int col) const { return {{"line", line}, {"character", col}}; }
QJsonObject LspDoc::textDoc() const { return {{"uri", uri_}}; }

void LspDoc::open() {
    if (opened_ || !ed_ || !srv_) return;
    opened_ = true;
    srv_->notify("textDocument/didOpen", {{"textDocument", QJsonObject{{"uri", uri_}, {"languageId", tools::languageId(lang_)}, {"version", version_}, {"text", ed_->rawText()}}}});
    extras_.start();
}

void LspDoc::sendChange() {
    if (!change_.isActive() && sender() != &change_) return;
    change_.stop();
    if (!opened_ || !ed_ || !srv_ || srv_->dead()) return;
    ++version_;
    srv_->notify("textDocument/didChange", {{"textDocument", QJsonObject{{"uri", uri_}, {"version", version_}}}, {"contentChanges", QJsonArray{QJsonObject{{"text", ed_->rawText()}}}}});
    extras_.start();
}

void LspDoc::saved() {
    if (!opened_ || !srv_ || !ed_) return;
    sendChange();
    srv_->notify("textDocument/didSave", {{"textDocument", textDoc()}, {"text", ed_->rawText()}});
}

void LspDoc::requestSymbols(const std::function<void(const QVector<Symbol>&)>& f) {
    if (!ed_) return;
    if (!opened_ || !srv_ || !srv_->can("documentSymbolProvider")) return f(lsp::guessSymbols(ed_->rawText(), lang_));
    sendChange();
    ask("textDocument/documentSymbol", {{"textDocument", textDoc()}}, [this, f](const QJsonValue& r) {
        QVector<Symbol> out;
        std::function<void(const QJsonArray&, int)> walk = [&](const QJsonArray& a, int depth) {
            for (const auto& v : a) {
                const QJsonObject o = v.toObject();
                const bool tree = o.contains("selectionRange");
                const QJsonObject range = tree ? o["selectionRange"].toObject() : o["location"]["range"].toObject();
                Symbol s;
                s.name = o["name"].toString();
                s.detail = o["detail"].toString();
                s.kind = o["kind"].toInt(12);
                s.line = range["start"]["line"].toInt();
                s.col = range["start"]["character"].toInt();
                s.endLine = tree ? o["range"]["end"]["line"].toInt() : range["end"]["line"].toInt();
                s.depth = depth;
                // every little variable makes an outline useless
                if (!(s.kind == 13 && depth > 0)) out << s;
                if (out.size() < 4000) walk(o["children"].toArray(), depth + 1);
            }
        };
        walk(r.toArray(), 0);
        if (!r.toArray().isEmpty() && !r.toArray().first().toObject().contains("selectionRange")) {
            // an older kind of answer, without nesting: what lies inside what tells
            std::stable_sort(out.begin(), out.end(), [](const Symbol& a, const Symbol& b) { return a.line != b.line ? a.line < b.line : a.endLine > b.endLine; });
            QVector<Symbol> nested;
            QVector<int> ends;
            for (Symbol s : std::as_const(out)) {
                while (!ends.isEmpty() && ends.last() < s.line) ends.removeLast();
                s.depth = int(ends.size());
                const bool import = ed_ && lang_ == "Python" && QRegularExpression("^\\s*(from|import)\\b").match(ed_->document()->findBlockByNumber(s.line).text()).hasMatch();
                if ((s.kind == 13 && s.depth > 0) || s.kind == 2 || import) continue;  // little variables, imports
                nested << s;
                if (s.endLine > s.line && (s.kind == 5 || s.kind == 6 || s.kind == 12 || s.kind == 3 || s.kind == 11 || s.kind == 23)) ends << s.endLine;
            }
            out = nested;
        }
        if (out.isEmpty() && ed_) out = lsp::guessSymbols(ed_->rawText(), lang_);
        f(out);
    });
}

void LspDoc::definition(int line, int col) {
    if (!ed_) return;
    auto local = [this, line, col] {
        // without a server: the outline's entry, or the first place the word appears in this file
        const QString w = ed_ ? ed_->wordAt(ed_->positionOf(line, col)) : QString();
        if (w.isEmpty()) return;
        for (auto& s : lsp::guessSymbols(ed_->rawText(), lang_))
            if (s.name == w || s.name.endsWith("." + w) || s.name.endsWith("::" + w)) {
                emit openLocation({path_, s.line, s.col, s.line, s.col + int(w.size()), {}});
                return;
            }
        emit message(QString("No definition of “%1” found.").arg(w));
    };
    if (!opened_ || !srv_ || !srv_->can("definitionProvider")) return local();
    sendChange();
    ask("textDocument/definition", {{"textDocument", textDoc()}, {"position", pos(line, col)}}, [this, local](const QJsonValue& r) {
        const QJsonArray a = r.isArray() ? r.toArray() : r.isObject() ? QJsonArray{r} : QJsonArray();
        if (a.isEmpty()) return local();
        emit openLocation(location(a[0].toObject()));
    });
}

void LspDoc::references(int line, int col) {
    if (!ed_) return;
    const QString w = ed_->wordAt(ed_->positionOf(line, col));
    if (w.isEmpty()) return;
    if (!opened_ || !srv_ || !srv_->can("referencesProvider")) {
        QList<Location> l;
        const QRegularExpression re("\\b" + QRegularExpression::escape(w) + "\\b");
        for (QTextBlock b = ed_->document()->begin(); b.isValid(); b = b.next()) {
            auto it = re.globalMatch(b.text());
            while (it.hasNext()) {
                const auto m = it.next();
                l << Location{path_, b.blockNumber(), int(m.capturedStart()), b.blockNumber(), int(m.capturedEnd()), b.text().trimmed()};
            }
        }
        emit foundReferences(QString("“%1” in this file").arg(w), l);
        return;
    }
    sendChange();
    ask("textDocument/references", {{"textDocument", textDoc()}, {"position", pos(line, col)}, {"context", QJsonObject{{"includeDeclaration", true}}}}, [this, w](const QJsonValue& r) {
        QList<Location> l;
        for (const auto& v : r.toArray()) {
            Location x = location(v.toObject());
            x.text = x.path.compare(path_, Qt::CaseInsensitive) == 0 && ed_ ? ed_->document()->findBlockByNumber(x.line).text().trimmed() : lineOf(x.path, x.line);
            l << x;
            if (l.size() > 2000) break;
        }
        emit foundReferences(QString("References to “%1”").arg(w), l);
    });
}

void LspDoc::rename(int line, int col, const QString& name) {
    if (!ed_) return;
    if (!canRename()) {  // without a server: every whole word in this file
        const QString w = ed_->wordAt(ed_->positionOf(line, col));
        if (w.isEmpty()) return;
        QTextCursor c(ed_->document());
        c.beginEditBlock();
        QTextCursor f(ed_->document());
        int n = 0;
        for (;;) {
            f = ed_->document()->find(w, f, QTextDocument::FindWholeWords | QTextDocument::FindCaseSensitively);
            if (f.isNull()) break;
            f.insertText(name);
            ++n;
        }
        c.endEditBlock();
        emit message(QString("Renamed %1 places in this file.").arg(n));
        return;
    }
    sendChange();
    ask("textDocument/rename", {{"textDocument", textDoc()}, {"position", pos(line, col)}, {"newName", name}}, [this](const QJsonValue& r) {
        if (r.isObject()) emit applyEdit(r.toObject());
        else emit message("The language server couldn't rename this.");
    });
}

void LspDoc::format() {
    if (!canFormat() || !ed_) {
        emit message(srv_ ? "This language server doesn't format code." : "Formatting needs a language server for this language.");
        return;
    }
    sendChange();
    ask("textDocument/formatting", {{"textDocument", textDoc()}, {"options", QJsonObject{{"tabSize", ed_->tabWidth()}, {"insertSpaces", ed_->useSpaces()}}}}, [this](const QJsonValue& r) {
        if (r.toArray().isEmpty()) emit message("Nothing to format.");
        else emit applyEdit(QJsonObject{{"changes", QJsonObject{{uri_, r.toArray()}}}});
    });
}

// Syntax errors for the most common languages even when no server is installed.
void LspDoc::builtInCheck() {
    if (!ed_ || (srv_ && !srv_->dead())) return;
    const QString text = ed_->rawText();
    auto at = [](const QString& s, qint64 off) {
        Diagnostic d;
        const QStringView before = QStringView(s).left(qBound<qint64>(0, off, s.size()));
        d.line = int(before.count('\n'));
        d.col = int(before.size() - before.lastIndexOf('\n') - 1);
        d.endLine = d.line;
        d.endCol = d.col;
        return d;
    };
    if (lang_ == "JSON") {
        QVector<Diagnostic> out;
        if (!text.trimmed().isEmpty()) {
            QJsonParseError e;
            const QByteArray utf8 = text.toUtf8();
            QJsonDocument::fromJson(utf8, &e);
            if (e.error != QJsonParseError::NoError) {
                Diagnostic d = at(text, QString::fromUtf8(utf8.left(e.offset)).size());
                d.message = e.errorString();
                d.source = "JSON";
                out << d;
            }
        }
        ed_->setDiagnostics(out);
        emit diagnosticsChanged();
    } else if (lang_ == "XML") {
        QVector<Diagnostic> out;
        QXmlStreamReader x(text);
        while (!x.atEnd()) x.readNext();
        if (x.hasError() && !text.trimmed().isEmpty()) {
            Diagnostic d;
            d.line = d.endLine = qMax(0, int(x.lineNumber()) - 1);
            d.col = d.endCol = int(x.columnNumber());
            d.message = x.errorString();
            d.source = "XML";
            out << d;
        }
        ed_->setDiagnostics(out);
        emit diagnosticsChanged();
    } else if (lang_ == "Python") {
        QString py = tools::find("py");
        if (py.isEmpty()) py = tools::find("python");
        if (py.isEmpty()) return;
        if (checker_) checker_->kill();
        auto* p = new QProcess(this);
        checker_ = p;
        connect(p, &QProcess::finished, this, [this, p](int, QProcess::ExitStatus) {
            p->deleteLater();
            if (!ed_ || p != checker_) return;
            QVector<Diagnostic> out;
            for (const auto& v : QJsonDocument::fromJson(p->readAllStandardOutput()).array()) {
                const QJsonObject o = v.toObject();
                Diagnostic d;
                d.line = qMax(0, o["line"].toInt() - 1);
                d.col = qMax(0, o["col"].toInt() - 1);
                d.endLine = o["end"].toInt() > 0 ? o["end"].toInt() - 1 : d.line;
                d.endCol = o["ecol"].toInt() > 0 ? o["ecol"].toInt() - 1 : d.col;
                d.severity = o["sev"].toInt(1);
                d.message = o["msg"].toString();
                d.source = "Python";
                out << d;
            }
            ed_->setDiagnostics(out);
            emit diagnosticsChanged();
        });
        // only parsed, never run
        p->start(py, {"-I", "-X", "utf8", "-W", "ignore", "-c",
                      "import sys,json,warnings\n"
                      "s=sys.stdin.buffer.read().decode('utf-8','replace')\n"
                      "out=[]\n"
                      "try:\n compile(s,'file','exec',dont_inherit=True)\n"
                      "except SyntaxError as e:\n out.append(dict(line=e.lineno or 1,col=e.offset or 1,end=getattr(e,'end_lineno',0) or 0,ecol=getattr(e,'end_offset',0) or 0,msg=e.msg))\n"
                      "except ValueError as e:\n out.append(dict(line=1,col=1,msg=str(e)))\n"
                      "print(json.dumps(out))"});
        p->write(text.toUtf8());
        p->closeWriteChannel();
    }
}
