// The larger formula reader: Pix2Text's MFR 1.5 (MIT), fetched only when somebody asks for it, and run by Windows' own
// ONNX runtime. Nothing is sent anywhere.
#pragma once
#include <QCryptographicHash>
#include <QFile>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <atomic>
#include <functional>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace formulamodel {
struct Part {
    QString name, sha256;
    qint64 size;
};
QVector<Part> parts();
QString source();        // the address they come from
qint64 size();           // of all of them
void setFolder(const QString& dir);
QString folder();
bool possible();         // Windows has what runs it
bool installed();
void remove();
QString read(const QImage& picture, const std::function<bool()>& cancelled = {}, QString* error = nullptr);  // as LaTeX; waits for its turn
bool loaded();
void unload();           // frees the memory; it is loaded again when it is needed
void unloadLater();      // half a minute after it was last used
void useSource(const QString& url);  // for tests

class Download : public QObject {
    Q_OBJECT
public:
    explicit Download(QObject* parent = nullptr);
    ~Download() override;
    void start();
    void cancel();
    bool running() const { return running_; }
    qint64 done() const { return done_; }
signals:
    void progress(qint64 done, qint64 all);
    void finished(const QString& error);  // nothing: it is there

private:
    void next();
    void fail(const QString& error);
    QNetworkAccessManager* net_ = nullptr;
    QPointer<QNetworkReply> reply_;
    QFile file_;
    std::unique_ptr<QCryptographicHash> hash_;
    int part_ = -1;
    qint64 done_ = 0, before_ = 0;
    bool running_ = false;
};
Download* download();    // the one there is; it goes on when the settings are closed
}  // namespace formulamodel
