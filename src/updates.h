// Looks for newer versions, where it was told to look; when asked, downloads one, checks it and installs it.
#pragma once
#include <QObject>
#include <QNetworkReply>
#include <QPointer>

class QFile;
class QSettings;

struct Update {
    QString version, notes, url, sha256;
    QByteArray signature;  // of statement(), by Freepad's release key, in base64
    QString signatureUrl;  // or where it is: on GitHub the asset beside the installer, named like it with .sig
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
    void download(const Update& u);      // then ready(), or said() what went wrong
    void stop();                         // the download
    bool busy() const { return reply_; }
    bool downloading() const { return reply_ && fetching_; }
    int percent() const { return percent_; }  // of the download
    Update latest() const { return latest_; }  // the newer version found last; not valid(): none

    static bool newer(const QString& a, const QString& b);  // a than b
    static Update parse(const QByteArray& json);            // ours, or GitHub's "latest release"
    static bool allowed(const QString& url);                // https, or this PC
    static QString signer(const QString& file);             // who signed it; empty: nobody, or it doesn't check out
    // How Freepad's installer is started to update it: it waits until the process `pid` (this Freepad) is gone,
    // installs without asking anything, keeping the folder and choices of the last time, and opens Freepad again;
    // restore: with what was open
    static QStringList installArguments(qint64 pid, bool restore);
    static bool install(const QString& installer, qint64 pid, bool restore);
    static QString folder();                                // where downloads wait
    static void tidy();                                     // throws away what an earlier update downloaded

    // Freepad's release key (tools/release-key.ps1). An update is installed only when the key signed what it is,
    // so that even somebody who can publish on GitHub can't hand Freepads an installer of their own.
    static QByteArray statement(const QString& version, qint64 size, const QString& sha256);  // what is signed
    static bool genuine(const QByteArray& statement, const QByteArray& signature);  // signed with the release key?
    static QByteArray releaseKey();             // its public half, X and Y; empty: built without one
    static void useKey(const QByteArray& key);  // another public half, for the tests

signals:
    void found(const Update& u);
    void said(const QString& text, bool error);
    void progress(int percent);
    void ready(const QString& installer, const Update& u);  // checked; nothing is started by itself

private:
    QSettings* qs_;
    QPointer<QNetworkReply> reply_;
    bool fetching_ = false, stopped_ = false, quiet_ = true;
    int percent_ = 0;
    Update latest_;
    QString file_;  // downloaded and checked, in case it is asked for again
    Update fileFor_;
};
