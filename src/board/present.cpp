#include "present.h"

#include <QCloseEvent>
#include <QKeyEvent>
#include <QPainter>

#include "../i18n.h"
#include "../theme.h"

Presenter::Presenter(Board* board, int start, QWidget* parent) : QWidget(parent, Qt::Window | Qt::FramelessWindowHint), board_(board) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tx("Presenting"));
    setAccessibleName(tx("Presenting"));
    setMouseTracking(true);
    setCursor(Qt::BlankCursor);
    for (auto& f : board->frames()) {
        if (f->id == start) at_ = int(areas_.size());
        areas_ << f->outline().boundingRect();
        ids_ << f->id;
        names_ << std::static_pointer_cast<const FrameItem>(f)->title;
    }
    if (areas_.isEmpty()) {  // no frames: everything there is
        QRectF b = board->contentBounds();
        if (b.isEmpty()) b = QRectF(0, 0, 800, 450);
        areas_ << b.adjusted(-24, -24, 24, 24);
        ids_ << 0;
        names_ << QString();
    }
    clock_.start();
    timer_.setInterval(16);
    connect(&timer_, &QTimer::timeout, this, [this] {
        if (fade_ < 1) fade_ = qMin(1.0, fadeClock_.elapsed() / 220.0);
        while (!laser_.isEmpty() && clock_.elapsed() - laser_.first().ms > 900) laser_.removeFirst();
        if (fade_ >= 1 && laser_.isEmpty()) timer_.stop();
        update();
    });
    quiet_.setSingleShot(true);
    quiet_.setInterval(2600);
    connect(&quiet_, &QTimer::timeout, this, [this] {
        showBar_ = false;
        mouseIn_ = false;
        update();
    });
    quiet_.start();
}

QImage Presenter::draw(int page) {
    const double dpr = devicePixelRatioF();
    const QRectF a = areas_[page];
    const double scale = qMin(width() / a.width(), height() / a.height()) * dpr;
    QImage img = board_->render(board_->root(), a, scale, board_->state().background);
    img.setDevicePixelRatio(dpr);
    return img;
}

void Presenter::go(int page) {
    page = qBound(0, page, int(areas_.size()) - 1);
    if (page == at_ && !now_.isNull()) return;
    before_ = theme::motion() ? now_ : QImage();
    at_ = page;
    now_ = draw(page);
    laser_.clear();
    fade_ = before_.isNull() ? 1 : 0;
    fadeClock_.start();
    timer_.start();
    setAccessibleDescription(tx("Page %1 of %2").arg(at_ + 1).arg(areas_.size()) + ' ' + names_[at_]);
    update();
}

void Presenter::resizeEvent(QResizeEvent*) {
    now_ = draw(at_);
    before_ = {};
    fade_ = 1;
}

void Presenter::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QColor paper = board_->state().background;
    p.fillRect(rect(), paper.darker(paper.lightness() > 128 ? 104 : 130));
    auto put = [&](const QImage& i, double o) {
        if (i.isNull()) return;
        p.setOpacity(o);
        const QSizeF s = i.deviceIndependentSize();
        p.drawImage(QPointF((width() - s.width()) / 2, (height() - s.height()) / 2), i);
        p.setOpacity(1);
    };
    if (fade_ < 1) put(before_, 1 - fade_);
    put(now_, fade_);
    const qint64 now = clock_.elapsed();
    for (int i = 1; i < laser_.size(); ++i) {
        const double k = qBound(0.0, 1 - (now - laser_[i].ms) / 900.0, 1.0);
        p.setPen(QPen(QColor(255, 60, 60, int(70 * k)), 14 * k + 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(laser_[i - 1].at, laser_[i].at);
        p.setPen(QPen(QColor(255, 90, 90, int(255 * k)), 5 * k + 1, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(laser_[i - 1].at, laser_[i].at);
    }
    if (mouseIn_ && laserOn_) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 60, 60, 70));
        p.drawEllipse(mouse_, 12, 12);
        p.setBrush(QColor(255, 80, 80));
        p.drawEllipse(mouse_, 5, 5);
    }
    if (showBar_) {
        QString s = areas_.size() > 1 ? QString("%1 / %2").arg(at_ + 1).arg(areas_.size()) : QString();
        if (!names_[at_].isEmpty()) s += (s.isEmpty() ? "" : "   ") + names_[at_];
        s += (s.isEmpty() ? "" : "      ") + tx("Arrow keys turn the page, L: laser pointer, Esc: end");
        p.setFont(theme::font(theme::Type::Strong));
        const int w = p.fontMetrics().horizontalAdvance(s) + 36;
        const QRectF r((width() - w) / 2.0, height() - 52, w, 32);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(20, 20, 22, 215));
        p.drawRoundedRect(r, 16, 16);
        p.setPen(QColor("#f4f4f6"));
        p.drawText(r, Qt::AlignCenter, s);
    }
}

void Presenter::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
    case Qt::Key_Right:
    case Qt::Key_Down:
    case Qt::Key_PageDown:
    case Qt::Key_Space:
    case Qt::Key_Return:
    case Qt::Key_Enter: return go(at_ + 1);
    case Qt::Key_Left:
    case Qt::Key_Up:
    case Qt::Key_PageUp:
    case Qt::Key_Backspace: return go(at_ - 1);
    case Qt::Key_Home: return go(0);
    case Qt::Key_End: return go(int(areas_.size()) - 1);
    case Qt::Key_L:
        laserOn_ = !laserOn_;
        laser_.clear();
        setCursor(laserOn_ ? Qt::BlankCursor : Qt::ArrowCursor);
        return update();
    case Qt::Key_Escape:
    case Qt::Key_F5: close(); return;
    default: QWidget::keyPressEvent(e);
    }
}

void Presenter::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton || e->button() == Qt::ForwardButton) go(at_ + 1);
    else if (e->button() == Qt::RightButton || e->button() == Qt::BackButton) go(at_ - 1);
}

void Presenter::mouseMoveEvent(QMouseEvent* e) {
    mouse_ = e->position();
    mouseIn_ = true;
    if (laserOn_) laser_.append({mouse_, clock_.elapsed()});
    showBar_ = showBar_ || mouse_.y() > height() - 90;
    quiet_.start();
    timer_.start();
    update();
}

void Presenter::wheelEvent(QWheelEvent* e) {
    if (e->angleDelta().y()) go(at_ + (e->angleDelta().y() < 0 ? 1 : -1));
}

void Presenter::closeEvent(QCloseEvent* e) {
    emit closed(ids_[at_]);
    QWidget::closeEvent(e);
}
