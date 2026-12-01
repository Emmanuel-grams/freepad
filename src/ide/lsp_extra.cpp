// Language servers, continued: quick fixes, semantic colours, inlay hints, formatting before saving, project symbols.
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFileInfo>
#include <QPointer>
#include <QTextBlock>
#include <QThreadPool>

#include "../i18n.h"
#include "../textio.h"
#include "lsp.h"

// ---------------------------------------------------------------- what we can do, for the server to know
QJsonObject LspServer::moreCapabilities(QJsonObject text) {
    QJsonObject kinds{{"valueSet", QJsonArray{"", "quickfix", "refactor", "refactor.extract", "refactor.inline", "refactor.rewrite", "source", "source.organizeImports", "source.fixAll"}}};
    text["codeAction"] = QJsonObject{{"codeActionLiteralSupport", QJsonObject{{"codeActionKind", kinds}}},
                                     {"isPreferredSupport", true},
                                     {"disabledSupport", true},
                                     {"dataSupport", true},
                                     {"resolveSupport", QJsonObject{{"properties", QJsonArray{"edit", "command"}}}}};
    QJsonArray types, mods;
    for (auto& t : tokenTypes()) types.append(t);
    for (const char* m : {"declaration", "definition", "readonly", "static", "deprecated", "abstract", "async", "modification", "documentation", "defaultLibrary"}) mods.append(m);
    text["semanticTokens"] = QJsonObject{{"requests", QJsonObject{{"full", true}}}, {"tokenTypes", types}, {"tokenModifiers", mods}, {"formats", QJsonArray{"relative"}}, {"multilineTokenSupport", false}, {"overlappingTokenSupport", false}};
    text["inlayHint"] = QJsonObject{{"resolveSupport", QJsonObject{{"properties", QJsonArray{}}}}};
    QJsonObject completion = text["completion"].toObject();
    QJsonObject item = completion["completionItem"].toObject();
    item["resolveSupport"] = QJsonObject{{"properties", QJsonArray{"documentation", "detail", "additionalTextEdits"}}};
    completion["completionItem"] = item;
    text["completion"] = completion;
    return text;
}

const QStringList& LspServer::tokenTypes() {
    static const QStringList l = {"namespace", "type", "class", "enum", "interface", "struct", "typeParameter", "parameter", "variable", "property", "enumMember", "event",
                                  "function", "method", "macro", "keyword", "modifier", "comment", "string", "number", "regexp", "operator", "decorator"};
    return l;
}

// ---------------------------------------------------------------- colours and hints
void LspDoc::refreshExtras() {
    if (!opened_ || !ed_ || !srv_ || srv_->dead() || ed_->blockCount() > 12000) return;
    const QJsonObject sem = srv_->caps()["semanticTokensProvider"].toObject();
    if (Editor::look.semantic && (sem["full"].toBool() || sem["full"].isObject())) {
        const int version = version_;
        ask("textDocument/semanticTokens/full", {{"textDocument", textDoc()}}, [this, version, sem](const QJsonValue& r) {
            if (!ed_ || version != version_ || !r.isObject()) return;
            QVector<int> types, mods;
            for (const auto& t : sem["legend"]["tokenTypes"].toArray()) {
                QString name = t.toString();
                if (name == "attribute" || name == "builtinAttribute") name = "decorator";
                else if (name == "selfKeyword" || name == "builtinType") name = name == "builtinType" ? "type" : "keyword";
                else if (name == "member") name = "method";
                else if (name == "concept" || name == "typeAlias") name = "type";
                else if (name == "constParameter" || name == "const" || name == "static") name = "enumMember";
                types << int(LspServer::tokenTypes().indexOf(name));
            }
            for (const auto& m : sem["legend"]["tokenModifiers"].toArray()) mods << (m.toString() == "readonly" ? 1 : m.toString() == "deprecated" ? 32 : 0);
            QHash<int, QVector<SemToken>> out;
            const QJsonArray d = r.toObject()["data"].toArray();
            int line = 0, col = 0;
            for (int i = 0; i + 4 < d.size(); i += 5) {
                const int dl = d[i].toInt(), dc = d[i + 1].toInt();
                line += dl;
                col = dl ? dc : col + dc;
                SemToken t;
                t.col = col;
                t.length = d[i + 2].toInt();
                t.type = types.value(d[i + 3].toInt(), -1);
                const int bits = d[i + 4].toInt();
                for (int k = 0; k < mods.size(); ++k)
                    if (bits >> k & 1) t.mods |= mods[k];
                if (t.type >= 0) out[line] << t;
            }
            ed_->setSemantic(out);
        });
    } else if (!Editor::look.semantic) {
        ed_->setSemantic({});
    }
    if (Editor::look.inlays && srv_->can("inlayHintProvider")) {
        const int version = version_;
        const QJsonObject range{{"start", pos(0, 0)}, {"end", pos(ed_->blockCount() - 1, int(ed_->document()->lastBlock().text().size()))}};
        ask("textDocument/inlayHint", {{"textDocument", textDoc()}, {"range", range}}, [this, version](const QJsonValue& r) {
            if (!ed_ || version != version_) return;
            QHash<int, QVector<Inlay>> out;
            for (const auto& v : r.toArray()) {
                const QJsonObject o = v.toObject();
                Inlay h;
                if (o["label"].isString()) h.text = o["label"].toString();
                else
                    for (const auto& p : o["label"].toArray()) h.text += p.toObject()["value"].toString();
                h.text = h.text.trimmed();
                if (h.text.isEmpty()) continue;
                if (h.text.size() > 30) h.text = h.text.left(28) + "…";
                h.col = o["position"]["character"].toInt();
                out[o["position"]["line"].toInt()] << h;
            }
            for (auto& l : out) std::sort(l.begin(), l.end(), [](const Inlay& a, const Inlay& b) { return a.col < b.col; });
            ed_->setInlays(out);
        });
    } else if (!Editor::look.inlays) {
        ed_->setInlays({});
    }
}

// ---------------------------------------------------------------- quick fixes
void LspDoc::codeActions(int line, int col, int endLine, int endCol, const std::function<void(const QVector<CodeAction>&)>& f) {
    if (!opened_ || !ed_ || !srv_ || !srv_->can("codeActionProvider")) return f({});
    sendChange();
    QJsonArray diags;
    for (auto& d : ed_->diagnostics())
        if (d.line <= endLine && d.endLine >= line && !d.raw.isEmpty()) diags.append(d.raw);
    const QJsonObject range{{"start", pos(line, col)}, {"end", pos(endLine, endCol)}};
    ask("textDocument/codeAction", {{"textDocument", textDoc()}, {"range", range}, {"context", QJsonObject{{"diagnostics", diags}, {"triggerKind", 1}}}}, [f](const QJsonValue& r) {
        QVector<CodeAction> out;
        for (const auto& v : r.toArray()) {
            const QJsonObject o = v.toObject();
            if (o.contains("disabled")) continue;
            CodeAction a;
            a.title = o["title"].toString();
            a.kind = o["kind"].toString();
            a.preferred = o["isPreferred"].toBool();
            a.raw = o;
            if (!a.title.isEmpty()) out << a;
        }
        std::stable_sort(out.begin(), out.end(), [](const CodeAction& a, const CodeAction& b) {
            auto rank = [](const CodeAction& x) { return x.preferred ? 0 : x.kind.startsWith("quickfix") ? 1 : x.kind.startsWith("refactor") ? 2 : 3; };
            return rank(a) < rank(b);
        });
        f(out);
    });
}

void LspDoc::applyAction(const CodeAction& a) {
    if (!srv_) return;
    auto run = [this](const QJsonObject& o) {
        if (o["edit"].isObject()) emit applyEdit(o["edit"].toObject());
        // a command by itself, or after the edit
        const QJsonObject c = o["command"].isObject() ? o["command"].toObject() : o["command"].isString() ? o : QJsonObject();
        if (!c.isEmpty()) ask("workspace/executeCommand", {{"command", c["command"]}, {"arguments", c["arguments"]}}, [](const QJsonValue&) {});
    };
    const bool resolves = srv_->caps()["codeActionProvider"]["resolveProvider"].toBool();
    if (!a.raw["edit"].isObject() && !a.raw["command"].isString() && resolves)
        ask("codeAction/resolve", a.raw, [this, run, a](const QJsonValue& r) {
            const QJsonObject o = r.toObject();
            if (!o["edit"].isObject() && o["command"].isUndefined() && a.raw["command"].isUndefined()) emit message(tx("The language server has no change for that."));
            run(o.isEmpty() ? a.raw : o);
        });
    else run(a.raw);
}

// after a suggestion was accepted: what comes with it, like an import at the top
void LspDoc::completed(const QJsonObject& raw) {
    if (!srv_ || raw.isEmpty()) return;
    auto apply = [this](const QJsonArray& edits) {
        if (!edits.isEmpty()) emit applyEdit(QJsonObject{{"changes", QJsonObject{{uri_, edits}}}});
    };
    const QJsonArray edits = raw["additionalTextEdits"].toArray();
    if (!edits.isEmpty()) return apply(edits);
    if (!srv_->caps()["completionProvider"]["resolveProvider"].toBool()) return;
    const int version = version_;
    const QPointer<Editor> ed = ed_;
    const int lines = ed ? ed->blockCount() : 0;
    ask("completionItem/resolve", raw, [this, apply, ed, lines, version](const QJsonValue& r) {
        // only while the text above is what the answer is about
        if (ed && ed->blockCount() == lines && version_ <= version + 1) apply(r.toObject()["additionalTextEdits"].toArray());
    });
}

// ---------------------------------------------------------------- formatting and waiting for it
bool LspDoc::formatNow(int milliseconds) {
    if (!canFormat() || !ed_ || !opened_) return false;
    change_.start();
    sendChange();
    auto loop = std::make_shared<QEventLoop>();
    auto answer = std::make_shared<QJsonArray>();
    auto done = std::make_shared<bool>(false);
    const int version = version_;
    ask("textDocument/formatting", {{"textDocument", textDoc()}, {"options", QJsonObject{{"tabSize", ed_->tabWidth()}, {"insertSpaces", ed_->useSpaces()}}}}, [=](const QJsonValue& r) {
        *answer = r.toArray();
        *done = true;
        loop->quit();
    });
    QTimer::singleShot(milliseconds, loop.get(), &QEventLoop::quit);
    const QPointer<LspDoc> alive(this);
    loop->exec(QEventLoop::ExcludeUserInputEvents);
    if (!alive || !*done || !ed_ || version != version_ || answer->isEmpty()) return false;
    emit applyEdit(QJsonObject{{"changes", QJsonObject{{uri_, *answer}}}});
    return true;
}

// ---------------------------------------------------------------- symbols of the whole project
namespace lsp {
void workspaceSymbols(const QString& query, const std::function<void(const QVector<ProjectSymbol>&)>& f) {
    for (auto* s : allServers())
        if (s->can("workspaceSymbolProvider")) {
            s->request("workspace/symbol", {{"query", query}}, [f](const QJsonValue& r) {
                QVector<ProjectSymbol> out;
                for (const auto& v : r.toArray()) {
                    const QJsonObject o = v.toObject();
                    ProjectSymbol p;
                    p.name = o["name"].toString();
                    p.container = o["containerName"].toString();
                    p.kind = o["kind"].toInt(12);
                    p.path = toPath(o["location"]["uri"].toString());
                    p.line = o["location"]["range"]["start"]["line"].toInt();
                    p.col = o["location"]["range"]["start"]["character"].toInt();
                    out << p;
                    if (out.size() > 400) break;
                }
                f(out);
            });
        }
}

void guessProjectSymbols(const QString& folder, QObject* who, const std::function<void(const QVector<ProjectSymbol>&)>& f) {
    static const QHash<QString, QString> langs = {{"md", "Markdown"}, {"css", "CSS"}, {"scss", "SCSS"}, {"less", "LESSCSS"}, {"sql", "SQL"}, {"toml", "TOML"}, {"ini", "INI Files"}};
    static const QSet<QString> code = {"py", "js", "jsx", "ts", "tsx", "mjs", "c", "h", "cpp", "hpp", "cc", "cxx", "cs", "java", "kt", "rs", "go", "rb", "php", "swift", "dart", "lua", "pl", "scala", "hs", "ml", "ex", "exs", "jl", "nim", "zig", "ps1", "sh", "vb", "fs", "pas", "r", "clj", "lisp", "el", "erl", "gd"};
    static const QSet<QString> skip = {".git", "node_modules", "build", "dist", "target", ".venv", "venv", "__pycache__", ".idea", ".vs", "bin", "obj", "out", "vendor"};
    const QPointer<QObject> alive(who);
    QThreadPool::globalInstance()->start([folder, alive, f] {
        QVector<ProjectSymbol> out;
        QStringList dirs{folder};
        int files = 0;
        while (!dirs.isEmpty() && files < 3000 && out.size() < 20000) {
            const QString d = dirs.takeFirst();
            for (const QFileInfo& i : QDir(d).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name)) {
                if (i.isDir()) {
                    if (!skip.contains(i.fileName())) dirs << i.filePath();
                    continue;
                }
                const QString suffix = i.suffix().toLower();
                if ((!code.contains(suffix) && !langs.contains(suffix)) || i.size() > 400'000) continue;
                QByteArray data;
                if (!textio::readFile(i.filePath(), &data, nullptr) || data.left(2000).contains('\0')) continue;
                ++files;
                for (auto& s : guessSymbols(textio::decode(data).text, langs.value(suffix))) {
                    ProjectSymbol p;
                    p.name = s.name;
                    p.kind = s.kind;
                    p.path = QDir::fromNativeSeparators(i.filePath());
                    p.line = s.line;
                    p.col = s.col;
                    out << p;
                }
            }
        }
        QMetaObject::invokeMethod(qApp, [alive, f, out] {
            if (alive) f(out);
        }, Qt::QueuedConnection);
    });
}
}  // namespace lsp
