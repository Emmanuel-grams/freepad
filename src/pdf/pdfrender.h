// Pictures of the pages, made by another Freepad with Windows' PDF reader; it ends when there is nothing to do for a while.
#pragma once
#include <QHash>
#include <QImage>
#include <QObject>
#include <QRectF>
#include <QTimer>

class QProcess;

namespace pdf {
class Renderer : public QObject {
    Q_OBJECT
public:
    explicit Renderer(QObject* parent = nullptr);
    ~Renderer() override;
    void setFile(int key, const QString& file, const QString& password);  // another one by that name: pictures come from that
    // a part of a page, 0 to 1, as the file shows it; the more urgent the number, the sooner
    quint64 ask(int key, int page, const QRectF& part, QSize size, int urgent = 0);
    void cancel(quint64 id);
    QImage now(int key, int page, const QRectF& part, QSize size, int ms = 30000);  // waits for it
    bool working() const { return p_ != nullptr; }
    qint64 processId() const;
    void rest();  // ends it

signals:
    void done(quint64 id, const QImage& img);
    void failed(quint64 id);

private:
    struct Job {
        quint64 id = 0;
        int key = 0, page = 0, urgent = 0, tries = 0;
        QRectF part;
        QSize size;
    };
    struct Source {
        QString file, password;
        bool told = false;
    };
    void next();
    void read();
    void ended();
    void start();
    QProcess* p_ = nullptr;
    QVector<Job> todo_;
    Job at_;           // what it is doing
    bool busy_ = false;
    QHash<int, Source> files_;
    QByteArray in_;
    qint64 need_ = 0;  // of the picture that is coming
    QSize coming_;
    int format_ = 0, row_ = 0, fails_ = 0;
    quint64 id_ = 0;
    QTimer idle_;
};
}  // namespace pdf
