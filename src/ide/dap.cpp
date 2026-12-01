#include "dap.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QTcpSocket>
#include <QTimer>

#include "../i18n.h"
#include "../winapi.h"

DapClient::DapClient(QObject* parent) : QObject(parent) {}

DapClient::~DapClient() {
    over_ = true;
    stop();
}

bool DapClient::alive() const { return proc_ && !over_; }

void DapClient::start(const QString& program, const QStringList& args, const QString& dir, int port, const QProcessEnvironment& env) {
    port_ = port;
    proc_ = new QProcess(this);
    proc_->setWorkingDirectory(dir);
    proc_->setProcessEnvironment(env);
    connect(proc_, &QProcess::readyReadStandardError, this, [this] { emit errorText(QString::fromUtf8(proc_->readAllStandardError())); });
    connect(proc_, &QProcess::readyReadStandardOutput, this, [this] {
        const QByteArray d = proc_->readAllStandardOutput();
        if (port_) emit errorText(QString::fromUtf8(d));
        else read(d);
    });
    connect(proc_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) gone(proc_->errorString());
    });
    connect(proc_, &QProcess::finished, this, [this](int code) { gone(code ? tx("The debugger ended with code %1.").arg(code) : QString()); });
    connect(proc_, &QProcess::started, this, [this] {
        if (port_) return connectLater(60);
        ready_ = true;
        emit ready();
    });
    proc_->start(program, args);
}

void DapClient::connectLater(int tries) {  // it needs a moment before it listens
    if (over_) return;
    if (tries <= 0) return gone(tx("The debugger doesn't answer."));
    if (sock_) sock_->deleteLater();
    sock_ = new QTcpSocket(this);
    QTcpSocket* s = sock_;
    connect(s, &QTcpSocket::connected, this, [this, s] {
        if (s != sock_) return;
        ready_ = true;
        emit ready();
        for (auto& q : std::as_const(queue_)) s->write(q);
        queue_.clear();
    });
    connect(s, &QTcpSocket::readyRead, this, [this, s] { read(s->readAll()); });
    connect(s, &QTcpSocket::errorOccurred, this, [this, s, tries] {
        if (s != sock_ || over_) return;
        if (ready_) return gone({});
        QTimer::singleShot(120, this, [this, tries] { connectLater(tries - 1); });
    });
    s->connectToHost(QHostAddress::LocalHost, quint16(port_));
}

void DapClient::gone(const QString& why) {
    if (over_) return;
    over_ = true;
    waiting_.clear();
    emit ended(why);
}

void DapClient::stop() {
    if (!proc_) return;
    proc_->disconnect(this);
    if (sock_) sock_->disconnect(this);
    if (proc_->state() != QProcess::NotRunning) {
        // wrappers leave their child behind otherwise
        winapi::killTree(proc_->processId());
        proc_->waitForFinished(500);
    }
}

void DapClient::write(const QByteArray& d) {
    if (over_) return;
    if (!port_) proc_->write(d);
    else if (ready_) sock_->write(d);
    else queue_ << d;
}

static QByteArray packed(const QJsonObject& o) {
    const QByteArray body = QJsonDocument(o).toJson(QJsonDocument::Compact);
    return "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
}

void DapClient::request(const QString& command, const QJsonObject& args, const Reply& f) {
    if (over_) {
        if (f) f(false, {}, tx("The debugger has ended."));
        return;
    }
    const int id = seq_++;
    if (f) waiting_[id] = f;
    QJsonObject o{{"seq", id}, {"type", "request"}, {"command", command}};
    if (!args.isEmpty()) o["arguments"] = args;
    write(packed(o));
}

void DapClient::respond(const QJsonObject& r, bool ok, const QJsonObject& body) {
    QJsonObject o{{"seq", seq_++}, {"type", "response"}, {"request_seq", r["seq"]}, {"command", r["command"]}, {"success", ok}};
    if (!body.isEmpty()) o["body"] = body;
    write(packed(o));
}

void DapClient::setCaps(const QJsonObject& c) {
    for (auto it = c.begin(); it != c.end(); ++it) caps_[it.key()] = it.value();
}

void DapClient::read(const QByteArray& d) {
    buf_ += d;
    const QPointer<DapClient> alive(this);
    while (alive) {
        const qsizetype head = buf_.indexOf("\r\n\r\n");
        if (head < 0) return;
        const qsizetype at = buf_.indexOf("Content-Length:");
        if (at < 0 || at > head) {
            buf_.remove(0, head + 4);
            continue;
        }
        const qsizetype len = buf_.mid(at + 15, head - at - 15).trimmed().split('\r').first().toLongLong();
        if (len <= 0 || len > 200'000'000) {
            buf_.clear();
            return;
        }
        if (buf_.size() < head + 4 + len) return;
        const QJsonObject o = QJsonDocument::fromJson(buf_.mid(head + 4, len)).object();
        buf_.remove(0, head + 4 + len);
        const QString type = o["type"].toString();
        if (type == "response") {
            const Reply f = waiting_.take(o["request_seq"].toInt(-1));
            const bool ok = o["success"].toBool();
            QString err = o["message"].toString();
            const QJsonObject detail = o["body"].toObject()["error"].toObject();
            if (!detail["format"].toString().isEmpty()) {
                err = detail["format"].toString();
                const QJsonObject v = detail["variables"].toObject();
                for (auto it = v.begin(); it != v.end(); ++it) err.replace("{" + it.key() + "}", it.value().toString());
            }
            if (f) f(ok, o["body"].toObject(), ok ? QString() : err);
        } else if (type == "event") {
            emit event(o["event"].toString(), o["body"].toObject());
        } else if (type == "request") {
            emit asked(o["command"].toString(), o);
        }
    }
}
