#include "pdfrender.h"

#include <QEventLoop>
#include <QProcess>

#include "../board/pdfpages.h"

namespace pdf {
Renderer::Renderer(QObject* parent) : QObject(parent) {
    idle_.setSingleShot(true);
    idle_.setInterval(20000);
    connect(&idle_, &QTimer::timeout, this, &Renderer::rest);
}
Renderer::~Renderer() { rest(); }

qint64 Renderer::processId() const { return p_ ? p_->processId() : 0; }

void Renderer::rest() {
    idle_.stop();
    if (!p_) return;
    QProcess* p = p_;
    p_ = nullptr;
    busy_ = false;
    in_.clear();
    need_ = 0;
    for (auto& f : files_) f.told = false;
    p->disconnect(this);
    p->closeWriteChannel();
    if (!p->waitForFinished(200)) {
        p->kill();
        p->waitForFinished(1000);
    }
    delete p;
}

void Renderer::start() {
    if (p_ || pdfpages::helper.isEmpty()) return;
    p_ = new QProcess(this);
    p_->setProcessChannelMode(QProcess::SeparateChannels);
    p_->setStandardErrorFile(QProcess::nullDevice());
    connect(p_, &QProcess::readyReadStandardOutput, this, &Renderer::read);
    connect(p_, &QProcess::finished, this, &Renderer::ended);
    connect(p_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) ended();
    });
    p_->start(pdfpages::helper, {"--pdf", "stay"});
}

void Renderer::setFile(int key, const QString& file, const QString& password) {
    auto& s = files_[key];
    if (s.file == file && s.password == password) return;
    s = {file, password, false};
}

quint64 Renderer::ask(int key, int page, const QRectF& part, QSize size, int urgent) {
    Job j;
    j.id = ++id_;
    j.key = key;
    j.page = page;
    j.part = part;
    j.size = size;
    j.urgent = urgent;
    int at = 0;
    while (at < todo_.size() && todo_[at].urgent >= urgent) ++at;
    todo_.insert(at, j);
    QMetaObject::invokeMethod(this, &Renderer::next, Qt::QueuedConnection);
    return j.id;
}

void Renderer::cancel(quint64 id) {
    todo_.removeIf([&](const Job& j) { return j.id == id; });
}

void Renderer::next() {
    if (busy_ || todo_.isEmpty()) return;
    idle_.stop();
    if (fails_ > 4) {  // it won't work
        const auto all = todo_;
        todo_.clear();
        for (const Job& j : all) emit failed(j.id);
        return;
    }
    start();
    if (!p_) {
        const Job j = todo_.takeFirst();
        emit failed(j.id);
        return;
    }
    at_ = todo_.takeFirst();
    busy_ = true;
    auto& s = files_[at_.key];
    if (!s.told) {
        s.told = true;
        p_->write("o " + QByteArray::number(at_.key) + ' ' + s.file.toUtf8().toHex() + " -" + s.password.toUtf8().toHex() + '\n');
    }
    p_->write(QString("r %1 %2 %3 %4 %5 %6 %7 %8 %9\n")
                  .arg(at_.id)
                  .arg(at_.key)
                  .arg(at_.page)
                  .arg(at_.size.width())
                  .arg(at_.size.height())
                  .arg(at_.part.left(), 0, 'f', 7)
                  .arg(at_.part.top(), 0, 'f', 7)
                  .arg(at_.part.width(), 0, 'f', 7)
                  .arg(at_.part.height(), 0, 'f', 7)
                  .toLatin1());
}

void Renderer::read() {
    if (!p_) return;
    for (;;) {
        if (need_ > 0) {
            if (p_->bytesAvailable() < need_) return;
            const QByteArray data = p_->read(need_);
            need_ = 0;
            const QImage img = QImage(reinterpret_cast<const uchar*>(data.constData()), coming_.width(), coming_.height(), row_, QImage::Format(format_)).copy();
            const quint64 id = at_.id;
            busy_ = false;
            fails_ = 0;
            idle_.start();
            emit done(id, img);
            if (!p_) return;
            next();
            continue;
        }
        if (!p_->canReadLine()) return;
        const auto w = p_->readLine().trimmed().split(' ');
        if (w[0] == "i" && w.size() >= 6) {
            coming_ = QSize(w[2].toInt(), w[3].toInt());
            format_ = w[4].toInt();
            row_ = w[5].toInt();
            need_ = qint64(row_) * coming_.height();
            if (coming_.width() < 1 || coming_.height() < 1 || need_ > 400'000'000 || (format_ != QImage::Format_Grayscale8 && format_ != QImage::Format_RGB888) || row_ < coming_.width()) {
                // nothing that it would say
                p_->kill();
                return;
            }
        } else if (w[0] == "f") {
            const quint64 id = at_.id;
            busy_ = false;
            idle_.start();
            emit failed(id);
            if (!p_) return;
            next();
        }
    }
}

void Renderer::ended() {
    if (!p_) return;
    p_->disconnect(this);
    p_->deleteLater();
    p_ = nullptr;
    in_.clear();
    need_ = 0;
    ++fails_;
    for (auto& f : files_) f.told = false;
    if (busy_) {
        busy_ = false;
        // once more, then it is that page
        if (++at_.tries < 2) todo_.prepend(at_);
        else emit failed(at_.id);
    }
    next();
}

QImage Renderer::now(int key, int page, const QRectF& part, QSize size, int ms) {
    QImage out;
    QEventLoop loop;
    const quint64 id = ask(key, page, part, size, 1000);
    connect(this, &Renderer::done, &loop, [&](quint64 i, const QImage& img) {
        if (i != id) return;
        out = img;
        loop.quit();
    });
    connect(this, &Renderer::failed, &loop, [&](quint64 i) {
        if (i == id) loop.quit();
    });
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    cancel(id);
    return out;
}
}  // namespace pdf
