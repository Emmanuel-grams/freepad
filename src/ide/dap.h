// A client for debuggers that speak the Debug Adapter Protocol.
#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <functional>

class QTcpSocket;

class DapClient : public QObject {
    Q_OBJECT
public:
    using Reply = std::function<void(bool ok, const QJsonObject& body, const QString& error)>;
    explicit DapClient(QObject* parent = nullptr);
    ~DapClient() override;

    // port 0: over the program's own input and output
    void start(const QString& program, const QStringList& args, const QString& dir, int port = 0, const QProcessEnvironment& env = QProcessEnvironment::systemEnvironment());
    void request(const QString& command, const QJsonObject& args = {}, const Reply& f = {});
    void respond(const QJsonObject& request, bool ok, const QJsonObject& body = {});
    void stop();
    bool alive() const;
    const QJsonObject& caps() const { return caps_; }
    void setCaps(const QJsonObject& c);
    bool can(const char* capability) const { return caps_.value(QLatin1String(capability)).toBool(); }

signals:
    void ready();                                                 // connected
    void event(const QString& name, const QJsonObject& body);
    void asked(const QString& command, const QJsonObject& request);  // it wants something from us
    void ended(const QString& why);
    void errorText(const QString& s);                             // what the adapter itself printed

private:
    void read(const QByteArray& d);
    void write(const QByteArray& d);
    void connectLater(int tries);
    void gone(const QString& why);

    QProcess* proc_ = nullptr;
    QTcpSocket* sock_ = nullptr;
    QByteArray buf_;
    QList<QByteArray> queue_;
    QHash<int, Reply> waiting_;
    QJsonObject caps_;
    int seq_ = 1, port_ = 0;
    bool ready_ = false, over_ = false;
};
