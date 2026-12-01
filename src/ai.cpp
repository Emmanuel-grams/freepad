#include "ai.h"

#include <QApplication>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QUrl>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>

#include "i18n.h"

namespace ai {
namespace {
constexpr const char* VERSION = "2026-10-21";
const wchar_t* TARGET = L"Freepad assistant";

QString target(const QString& provider) { return QString::fromWCharArray(TARGET) + " (" + provider + ")"; }

bool anthropic() { return opt().provider == "anthropic"; }

QString base() {
    QString u = opt().url.trimmed().isEmpty() ? usualUrl(opt().provider) : opt().url.trimmed();
    while (u.endsWith('/')) u.chop(1);
    return u;
}

QString model() { return opt().model.isEmpty() ? usualModel(opt().provider) : opt().model; }

// Claude's newer models take an effort; the older ones refuse a request with one
bool takesEffort(const QString& m) {
    static const QRegularExpression re("^claude-(fable|mythos|opus-5|sonnet-5|haiku-5|opus-4-[6-9]|sonnet-4-6)");
    return re.match(m).hasMatch();
}

// those that may decline, and can hand over to another model within the same request
bool handsOver(const QString& m) {
    static const QStringList l = {"claude-opus-5-5", "claude-opus-5", "claude-fable-5-2", "claude-fable-5-1", "claude-sonnet-5-5"};
    return l.contains(m);
}

QNetworkRequest request(const QString& path) {
    QNetworkRequest r{QUrl(base() + path)};
    r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    r.setHeader(QNetworkRequest::UserAgentHeader, "Freepad");
    // a key goes where it was meant to go, and nowhere else
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    const QString k = key();
    if (anthropic()) {
        r.setRawHeader("anthropic-version", VERSION);
        if (!k.isEmpty()) r.setRawHeader("x-api-key", k.toUtf8());
    } else if (!k.isEmpty()) {
        r.setRawHeader("Authorization", "Bearer " + k.toUtf8());
    }
    return r;
}

QString errorOf(QNetworkReply* r, const QByteArray& body) {
    const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    QString s = o["error"].isString() ? o["error"].toString() : o["error"].toObject()["message"].toString();
    if (code == 401 || code == 403) return tx("The key wasn't accepted.") + (s.isEmpty() ? QString() : " " + s);
    if (code == 404) return tx("There is no such model or address.") + (s.isEmpty() ? QString() : " " + s);
    if (code == 429) return tx("Too many requests just now. Try again in a while.") + (s.isEmpty() ? QString() : " " + s);
    if (code >= 500) return tx("The service has a problem just now (%1).").arg(code) + (s.isEmpty() ? QString() : " " + s);
    if (code >= 300 && code < 400) return tx("The address leads somewhere else. Use the one it leads to.");
    if (s.isEmpty()) s = code ? tx("The service answered with %1.").arg(code) : r->errorString();
    return s;
}
}  // namespace

Options& opt() {
    static Options o;
    return o;
}

void load(QSettings* q) {
    Options& o = opt();
    o = Options();
    o.on = q->value("ai/on", false).toBool();
    o.provider = q->value("ai/provider", o.provider).toString() == "compatible" ? "compatible" : "anthropic";
    o.url = q->value("ai/url").toString();
    o.model = q->value("ai/model").toString();
    o.complete = q->value("ai/complete", false).toBool();
    o.completeModel = q->value("ai/completeModel").toString();
    const QString e = q->value("ai/effort", o.effort).toString();
    if (QStringList{"low", "medium", "high"}.contains(e)) o.effort = e;
}

void save(QSettings* q) {
    const Options& o = opt();
    q->setValue("ai/on", o.on);
    q->setValue("ai/provider", o.provider);
    q->setValue("ai/url", o.url);
    q->setValue("ai/model", o.model);
    q->setValue("ai/complete", o.complete);
    q->setValue("ai/completeModel", o.completeModel);
    q->setValue("ai/effort", o.effort);
}

QString usualUrl(const QString& provider) { return provider == "anthropic" ? "https://api.anthropic.com" : "http://localhost:11434/v1"; }
QString usualModel(const QString& provider) { return provider == "anthropic" ? "claude-opus-5-5" : QString(); }

QString key() {
    // for tests, which have no business in the person's credential store
    if (qEnvironmentVariableIsSet("FREEPAD_DATA")) return qApp ? qApp->property("aiKey").toString() : QString();
    PCREDENTIALW c = nullptr;
    const std::wstring t = target(opt().provider).toStdWString();
    if (!CredReadW(t.c_str(), CRED_TYPE_GENERIC, 0, &c)) return {};
    const QString k = QString::fromUtf8(reinterpret_cast<const char*>(c->CredentialBlob), int(c->CredentialBlobSize));
    CredFree(c);
    return k;
}

bool setKey(const QString& k) {
    if (qEnvironmentVariableIsSet("FREEPAD_DATA")) {
        qApp->setProperty("aiKey", k);
        return true;
    }
    std::wstring t = target(opt().provider).toStdWString();
    if (k.isEmpty()) return CredDeleteW(t.c_str(), CRED_TYPE_GENERIC, 0);
    QByteArray b = k.toUtf8();
    CREDENTIALW c{};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = t.data();
    c.CredentialBlobSize = DWORD(b.size());
    c.CredentialBlob = reinterpret_cast<LPBYTE>(b.data());
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;
    std::wstring user = L"Freepad";
    c.UserName = user.data();
    return CredWriteW(&c, 0);
}

bool ready(QString* why) {
    if (!opt().on) {
        *why = tx("The assistant is off. Turn it on in the settings.");
        return false;
    }
    if (anthropic() && key().isEmpty() && opt().url.isEmpty()) {
        *why = tx("The assistant needs a key. Put yours into the settings.");
        return false;
    }
    if (model().isEmpty()) {
        *why = tx("Choose a model in the settings first.");
        return false;
    }
    return true;
}

QNetworkAccessManager* net() {
    static QNetworkAccessManager* n = new QNetworkAccessManager(qApp);
    return n;
}

QNetworkReply* complete(const QString& before, const QString& after, const QString& language, QObject* who, const std::function<void(const QString&)>& f) {
    const QString m = opt().completeModel.isEmpty() ? model() : opt().completeModel;
    const QString sys = "You complete code in an editor. You get the text before and after the cursor. Reply with exactly the text to insert at the cursor and nothing else: no explanation, no code fence, "
                        "nothing that is already there. Keep it short: the rest of the line, or the few lines that clearly belong next. If nothing useful can be added, reply with nothing.";
    const QString ask = "Language: " + language + "\n<before>" + before + "</before>\n<after>" + after + "</after>";
    QJsonObject body;
    QNetworkRequest r;
    if (anthropic()) {
        r = request("/v1/messages");
        body = {{"model", m}, {"max_tokens", 4000}, {"system", sys}, {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", ask}}}}};
        if (takesEffort(m)) body["output_config"] = QJsonObject{{"effort", "low"}};
        if (handsOver(m)) {
            body["fallbacks"] = "default";
            r.setRawHeader("anthropic-beta", "server-side-fallback-2026-07-01");
        }
    } else {
        r = request("/chat/completions");
        body = {{"model", m}, {"max_tokens", 400}, {"messages", QJsonArray{QJsonObject{{"role", "system"}, {"content", sys}}, QJsonObject{{"role", "user"}, {"content", ask}}}}};
    }
    QNetworkReply* reply = net()->post(r, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QObject::connect(reply, &QNetworkReply::finished, who, [reply, f] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) return f({});
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        QString s;
        if (o.contains("content")) {
            if (o["stop_reason"].toString() == "refusal") return f({});
            for (const auto& b : o["content"].toArray())
                if (b.toObject()["type"].toString() == "text") s += b.toObject()["text"].toString();
        } else {
            s = o["choices"].toArray().at(0).toObject()["message"].toObject()["content"].toString();
        }
        // some can't help themselves
        static const QRegularExpression fence("^\\s*```[\\w+#-]*\\n([\\s\\S]*?)\\n?```\\s*$"), think("<think>[\\s\\S]*?</think>\\s*");
        s.remove(think);
        if (const auto x = fence.match(s); x.hasMatch()) s = x.captured(1);
        f(s.remove('\r'));
    });
    return reply;
}

void models(QObject* who, const std::function<void(const QStringList&, const QString&)>& f) {
    QNetworkReply* r = net()->get(request(anthropic() ? "/v1/models?limit=100" : "/models"));
    QObject::connect(r, &QNetworkReply::finished, who, [r, f] {
        r->deleteLater();
        const QByteArray b = r->readAll();
        const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (r->error() != QNetworkReply::NoError || code >= 300) return f({}, errorOf(r, b));
        QStringList l;
        for (const auto& v : QJsonDocument::fromJson(b).object()["data"].toArray()) l << v.toObject()["id"].toString();
        l.removeAll(QString());
        f(l, {});
    });
}
}  // namespace ai

// ---------------------------------------------------------------- chat
AiChat::AiChat(QObject* parent) : QObject(parent) {}

AiChat::~AiChat() {
    if (reply_) {
        reply_->disconnect(this);
        reply_->abort();
        reply_->deleteLater();
    }
}

void AiChat::ask(const QString& text) {
    if (reply_) return;
    QString why;
    if (!ai::ready(&why)) return (void)emit failed(why);
    messages_.append(QJsonObject{{"role", "user"}, {"content", text}});
    buffer_.clear();
    blocks_ = {};
    whole_.clear();
    stopReason_.clear();
    error_.clear();
    const QString m = ai::model();
    QNetworkRequest r;
    QJsonObject body;
    if (ai::anthropic()) {
        r = ai::request("/v1/messages");
        // the conversation so far is the same each time: kept ready on the other side
        body = {{"model", m}, {"max_tokens", 64000}, {"stream", true}, {"messages", messages_}, {"cache_control", QJsonObject{{"type", "ephemeral"}}}};
        if (!system.isEmpty()) body["system"] = system;
        if (ai::takesEffort(m)) body["output_config"] = QJsonObject{{"effort", ai::opt().effort}};
        if (ai::handsOver(m)) {
            body["fallbacks"] = "default";
            r.setRawHeader("anthropic-beta", "server-side-fallback-2026-07-01");
        }
    } else {
        r = ai::request("/chat/completions");
        QJsonArray all;
        if (!system.isEmpty()) all.append(QJsonObject{{"role", "system"}, {"content", system}});
        for (const auto& x : std::as_const(messages_)) all.append(x);
        body = {{"model", m}, {"stream", true}, {"messages", all}};
    }
    r.setRawHeader("Accept", "text/event-stream");
    reply_ = ai::net()->post(r, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply_, &QNetworkReply::readyRead, this, &AiChat::read);
    connect(reply_, &QNetworkReply::finished, this, &AiChat::done);
}

void AiChat::read() {
    if (!reply_ || reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() >= 300) return;  // an error; read when it is complete
    buffer_ += reply_->readAll();
    for (qsizetype i; (i = buffer_.indexOf('\n')) >= 0;) {
        const QByteArray l = buffer_.left(i).trimmed();
        buffer_.remove(0, i + 1);
        if (!l.startsWith("data:")) continue;
        const QByteArray d = l.mid(5).trimmed();
        if (d == "[DONE]") continue;
        event(QJsonDocument::fromJson(d).object());
        if (!reply_) return;
    }
}

void AiChat::event(const QJsonObject& o) {
    const QString type = o["type"].toString();
    auto say = [this](const QString& s) {
        if (s.isEmpty()) return;
        whole_ += s;
        emit text(s);
    };
    if (type == "content_block_start") {
        const int i = o["index"].toInt();
        while (blocks_.size() <= i) blocks_.append(QJsonObject());
        blocks_[i] = o["content_block"].toObject();
        if (o["content_block"].toObject()["type"].toString() == "text") say(o["content_block"].toObject()["text"].toString());
    } else if (type == "content_block_delta") {
        const int i = o["index"].toInt();
        if (i >= blocks_.size()) return;
        QJsonObject b = blocks_[i].toObject();
        const QJsonObject d = o["delta"].toObject();
        const QString k = d["type"].toString();
        if (k == "text_delta") {
            b["text"] = b["text"].toString() + d["text"].toString();
            say(d["text"].toString());
        } else if (k == "thinking_delta") {
            b["thinking"] = b["thinking"].toString() + d["thinking"].toString();
        } else if (k == "signature_delta") {
            b["signature"] = b["signature"].toString() + d["signature"].toString();
        }
        blocks_[i] = b;
    } else if (type == "message_delta") {
        stopReason_ = o["delta"].toObject()["stop_reason"].toString();
    } else if (type == "error") {
        error_ = o["error"].toObject()["message"].toString();
    } else if (o.contains("choices")) {  // the other language
        const QJsonObject c = o["choices"].toArray().at(0).toObject();
        say(c["delta"].toObject()["content"].toString());
        const QString f = c["finish_reason"].toString();
        if (!f.isEmpty()) stopReason_ = f == "length" ? "max_tokens" : f == "content_filter" ? "refusal" : "end_turn";
    }
}

void AiChat::done() {
    if (!reply_) return;
    QNetworkReply* r = reply_;
    const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (code < 300) read();
    const bool bad = code >= 300 || (r->error() != QNetworkReply::NoError && whole_.isEmpty());
    const QString why = !error_.isEmpty() ? error_ : bad ? ai::errorOf(r, r->readAll()) : QString();
    reply_ = nullptr;
    r->deleteLater();
    if (!why.isEmpty()) {
        messages_.removeLast();  // asked in vain: it can be asked again
        return (void)emit failed(why);
    }
    const bool refused = stopReason_ == "refusal";
    if (refused && whole_.isEmpty()) {
        messages_.removeLast();
        return (void)emit failed(tx("The model declined to answer that."));
    }
    // as it came, thoughts included: they belong to the conversation
    QJsonValue content = whole_;
    if (!blocks_.isEmpty()) content = blocks_;
    messages_.append(QJsonObject{{"role", "assistant"}, {"content", content}});
    emit finished(whole_, stopReason_ == "max_tokens" ? tx("The answer was cut off.") : refused ? tx("The model stopped here and declined to go on.") : stopReason_.isEmpty() ? tx("The answer broke off.") : QString());
}

void AiChat::stop() {
    if (!reply_) return;
    QNetworkReply* r = reply_;
    reply_ = nullptr;
    r->disconnect(this);
    r->abort();
    r->deleteLater();
    if (whole_.isEmpty()) messages_.removeLast();
    else messages_.append(QJsonObject{{"role", "assistant"}, {"content", whole_}});  // the part that was said
    emit finished(whole_, tx("Stopped."));
}

void AiChat::clear() {
    if (reply_) {
        reply_->disconnect(this);
        reply_->abort();
        reply_->deleteLater();
        reply_ = nullptr;
    }
    messages_ = {};
}
