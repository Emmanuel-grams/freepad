// An assistant, if somebody wants one: off until it is turned on, with the person's own key or a model on their own PC.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QNetworkReply>
#include <QPointer>
#include <QStringList>
#include <functional>

class QNetworkAccessManager;
class QNetworkRequest;
class QSettings;

namespace ai {
struct Options {
    bool on = false;
    QString provider = "anthropic";  // or "compatible": a server that speaks OpenAI's language, like Ollama or LM Studio
    QString url;                     // empty: the usual one
    QString model;                   // empty: the usual one
    bool complete = false;           // suggestions while typing code
    QString completeModel;
    QString effort = "medium";
};
Options& opt();
void load(QSettings* qs);
void save(QSettings* qs);
QString usualUrl(const QString& provider);
QString usualModel(const QString& provider);
QString key();                       // from Windows' credential store
bool setKey(const QString& k);       // empty: forget it
bool ready(QString* why);            // turned on, and has what it needs
}  // namespace ai

// One conversation.
class AiChat : public QObject {
    Q_OBJECT
public:
    explicit AiChat(QObject* parent = nullptr);
    ~AiChat() override;
    void ask(const QString& text);
    void stop();
    void clear();
    bool busy() const { return reply_; }
    QString system;
    const QJsonArray& messages() const { return messages_; }

signals:
    void text(const QString& more);
    void finished(const QString& whole, const QString& note);  // note: cut off, declined…
    void failed(const QString& why);

private:
    void read();
    void event(const QJsonObject& o);
    void done();
    QPointer<QNetworkReply> reply_;
    QByteArray buffer_;
    QJsonArray messages_, blocks_;
    QString whole_, stopReason_, error_;
};

namespace ai {
// one short answer, for suggestions while typing; returns what can be used to stop it
QNetworkReply* complete(const QString& before, const QString& after, const QString& language, QObject* who, const std::function<void(const QString& text)>& f);
void models(QObject* who, const std::function<void(const QStringList& ids, const QString& error)>& f);
QNetworkAccessManager* net();
}  // namespace ai
