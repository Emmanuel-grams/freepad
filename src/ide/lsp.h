// A client for language servers (the Language Server Protocol), and small built-in checks where there is none.
#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <functional>

#include "completion.h"
#include "editor.h"

struct Symbol {
    QString name, detail;
    int kind = 12, line = 0, col = 0, endLine = 0, depth = 0;
};

struct Location {
    QString path;
    int line = 0, col = 0, endLine = 0, endCol = 0;
    QString text;
};

struct CodeAction {
    QString title, kind;
    bool preferred = false;
    QJsonObject raw;
};

struct ProjectSymbol {
    QString name, container, path;
    int kind = 12, line = 0, col = 0;
};

class LspServer : public QObject {
    Q_OBJECT
public:
    using Reply = std::function<void(const QJsonValue& result)>;

    LspServer(const QString& name, const QString& program, const QStringList& args, const QString& root, QObject* parent);
    ~LspServer() override;

    QString name() const { return name_; }
    bool ready() const { return ready_; }
    bool dead() const { return dead_; }
    const QJsonObject& caps() const { return caps_; }
    int request(const QString& method, const QJsonObject& params, const Reply& f);
    void notify(const QString& method, const QJsonObject& params);
    bool can(const char* capability) const;
    int users = 0;
    static const QStringList& tokenTypes();  // what Editor::setSemantic counts by

signals:
    void becameReady();
    void died(const QString& why);
    void diagnostics(const QString& path, const QVector<Diagnostic>& d);
    void editRequested(const QJsonObject& workspaceEdit);
    void refreshWanted();

private:
    static QJsonObject moreCapabilities(QJsonObject text);
    void send(const QJsonObject& o);
    void readMore();
    void handle(const QJsonObject& o);

    QString name_, root_;
    QProcess* proc_;
    QByteArray buf_;
    QHash<int, Reply> waiting_;
    QList<QJsonObject> queue_;   // until it is initialised
    QJsonObject caps_;
    int next_ = 1;
    bool ready_ = false, dead_ = false;
    QString lastError_;
};

// One open document, connected to a server (or to the built-in checks).
class LspDoc : public QObject {
    Q_OBJECT
public:
    LspDoc(Editor* ed, const QString& path, const QString& lang, QObject* parent);
    ~LspDoc() override;

    LspServer* server() const { return srv_; }
    QString status() const;      // for the status bar
    QString path() const { return path_; }
    void saved();
    void requestSymbols(const std::function<void(const QVector<Symbol>&)>& f);
    void definition(int line, int col);
    void references(int line, int col);
    void rename(int line, int col, const QString& name);
    void format();
    bool formatNow(int milliseconds);  // waits for it
    void codeActions(int line, int col, int endLine, int endCol, const std::function<void(const QVector<CodeAction>&)>& f);
    void applyAction(const CodeAction& a);
    void completed(const QJsonObject& raw);
    void refreshExtras();  // semantic colours and inlay hints
    bool canFix() const { return srv_ && srv_->can("codeActionProvider"); }
    bool canRename() const { return srv_ && srv_->can("renameProvider"); }
    bool canFormat() const { return srv_ && srv_->can("documentFormattingProvider"); }

signals:
    void statusChanged();
    void openLocation(const Location& l);
    void foundReferences(const QString& title, const QList<Location>& l);
    void applyEdit(const QJsonObject& workspaceEdit);
    void message(const QString& text);
    void diagnosticsChanged();

private:
    QJsonObject pos(int line, int col) const;
    QJsonObject textDoc() const;
    void ask(const QString& method, const QJsonObject& params, const LspServer::Reply& f);
    void open();
    void sendChange();
    void builtInCheck();

    QPointer<Editor> ed_;
    QString path_, lang_, uri_;
    QPointer<LspServer> srv_;
    QTimer change_, check_, extras_;
    QPointer<QProcess> checker_;
    int version_ = 1;
    bool opened_ = false;
};

namespace lsp {
QString toUri(const QString& path);
QString toPath(const QString& uri);
QString rootFor(const QString& path);             // the project a file belongs to
void setWorkspace(const QString& folder);
void shutdown();
QList<LspServer*> allServers();
void workspaceSymbols(const QString& query, const std::function<void(const QVector<ProjectSymbol>&)>& f);  // may answer more than once
void guessProjectSymbols(const QString& folder, QObject* who, const std::function<void(const QVector<ProjectSymbol>&)>& f);
QVector<Symbol> guessSymbols(const QString& text, const QString& lang);  // an outline without a server
}  // namespace lsp
