// Looks for newer versions, where it was told to look.
#pragma once
#include <QObject>
#include <QNetworkReply>
#include <QPointer>

class QFile;
class QSettings;

struct Update {
    QString version, notes, url, sha256;
    bool valid() const { return !version.isEmpty() && !url.isEmpty(); }
};

class Updates : public QObject {
    Q_OBJECT
public:
    explicit Updates(QSettings* qs, QObject* parent = nullptr);
    QString address() const;             // a page that says what is newest; empty: nowhere
    void setAddress(const QString& a);
    bool automatic() const;
    void setAutomatic(bool on);
    void check(bool quiet);              // quiet: says nothing unless there is something
    void checkDaily();
    void download(const Update& u);
    bool busy() const { return reply_; }

    static bool newer(const QString& a, const QString& b);  // a than b
    static Update parse(const QByteArray& json);            // ours, or GitHub's "latest release"
    static bool allowed(const QString& url);                // https, or this PC
    static QString signer(const QString& file);             // who signed it; empty: nobody, or it doesn't check out

signals:
    void found(const Update& u);
    void said(const QString& text, bool error);
    void progress(int percent);
    void ready(const QString& installer, const Update& u);  // checked; nothing is started by itself

private:
    QSettings* qs_;
    QPointer<QNetworkReply> reply_;
};
