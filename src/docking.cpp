#include "docking.h"

#include <QElapsedTimer>
#include <QPainter>
#include <QSettings>
#include <QWidget>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cmath>

#include "theme.h"

namespace {
constexpr int GAP = 8;  // logical pixels
constexpr int MAGNET = 26;

class Ghost : public QWidget {
public:
    Ghost()
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                               Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor fill = theme::t().accent;
        fill.setAlpha(46);
        p.setBrush(fill);
        p.setPen(QPen(theme::t().accent, 2));
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 8, 8);
    }
};
}  // namespace

const QVector<SizePreset>& CornerDock::presets() {
    static const QVector<SizePreset> p = {
        {"mini", "Mini", .20, .30},       {"small", "Small", .26, .40},    {"medium", "Medium", .33, .50},
        {"quarter", "Quarter", .50, .50}, {"tall", "Tall side", .30, 1.0}, {"wide", "Wide strip", .50, .30},
        {"fit", "Fit to contents", 0, 0}, {"keep", "Keep current size", 0, 0},
    };
    return p;
}

CornerDock::CornerDock(QWidget* win) : QObject(win), win_(win), way_(win, [this] { step(); }, 1) {
    refitTimer_.setSingleShot(true);
    refitTimer_.setInterval(250);
    connect(&refitTimer_, &QTimer::timeout, this, &CornerDock::refit);
}

QRect CornerDock::now() const { return way_.running() ? to_ : winapi::visibleRect(win_->winId()); }

// One window that moves, not one that is gone here and back there.
void CornerDock::send(const QRect& to, bool glide) {
    const bool same = winapi::monitorAt(to.center()).name == winapi::monitorOf(win_->winId()).name;  // another monitor may have another scaling
    if (!glide || !same || !motion::on() || !win_->isVisible()) {
        if (way_.running() && to == to_) return;
        way_.set(1);
        winapi::place(win_->winId(), to);
        return;
    }
    from_ = winapi::visibleRect(win_->winId());
    to_ = to;
    heavy_ = false;
    if (from_ == to_) return;
    way_.set(0);
    way_.to(1, motion::NORMAL, motion::Ease::Move);
}

void CornerDock::step() {
    const double k = way_.now();
    if (k <= 0 || !to_.isValid()) return;
    if (k >= 1) {
        winapi::place(win_->winId(), to_);
        return;
    }
    auto at = [k](int a, int b) { return int(std::lround(a + (b - a) * k)); };
    QRect r(at(from_.x(), to_.x()), at(from_.y(), to_.y()), at(from_.width(), to_.width()), at(from_.height(), to_.height()));
    if (heavy_) r.setSize(to_.size());  // too much to lay out again and again: it has its size, and only moves
    QElapsedTimer t;
    t.start();
    winapi::place(win_->winId(), r);
    if (t.elapsed() > 22) heavy_ = true;
}

QString CornerDock::sizeLabel() const {
    for (auto& p : presets())
        if (p.key == sizeKey_) return p.label;
    return QString("Custom (%1 × %2 %)").arg(qRound(custom_.width() * 100)).arg(qRound(custom_.height() * 100));
}

QRect CornerDock::targetRect(Corner c, const winapi::Monitor& m) const {
    const double dpr = win_->devicePixelRatioF();
    const int g = gap_ ? qRound(GAP * dpr) : 0;
    const QRect area = m.work.adjusted(g, g, -g, -g);
    QSize size;
    const QSize chrome = (winapi::visibleRect(win_->winId()).size() - win_->size() * dpr).expandedTo(QSize(0, 0));  // the frame
    if (sizeKey_ == "keep") {
        size = now().size();
    } else if (sizeKey_ == "fit") {
        const QSize want = contentSize ? contentSize() : win_->size();
        size = want * dpr + chrome;
        size = size.boundedTo(QSize(qRound(area.width() * .62), qRound(area.height() * .92)));
    } else {
        QSizeF share = custom_;
        for (auto& p : presets())
            if (p.key == sizeKey_) share = QSizeF(p.w, p.h);
        size = QSize(qRound(m.work.width() * share.width()), qRound(m.work.height() * share.height()));
    }
    const QSize minimum = win_->minimumSize() * dpr + (win_->isMaximized() ? QSize(2, 2) : chrome);
    size = size.expandedTo(minimum).boundedTo(area.size());
    QRect r(area.topLeft(), size);
    if (c == Corner::TopRight || c == Corner::BottomRight) r.moveRight(area.right());
    if (c == Corner::BottomLeft || c == Corner::BottomRight) r.moveBottom(area.bottom());
    return r;
}

void CornerDock::dock(Corner c, const winapi::Monitor& mon) {
    if (c == Corner::None) return undock();
    const bool max = win_->isMaximized();
    if (max || win_->isFullScreen() || win_->isMinimized()) win_->showNormal();
    if (corner_ == Corner::None) {
        restore_ = now();
        wasMax_ = max;
    }
    const winapi::Monitor m = mon.valid() ? mon : winapi::monitorOf(win_->winId());
    if (!m.valid()) return;
    corner_ = c;
    monitorName_ = m.name;
    apply(true);
    emit changed();
}

void CornerDock::apply(bool glide) {
    if (corner_ == Corner::None) return;
    winapi::Monitor m;
    for (auto& x : winapi::monitors())
        if (x.name == monitorName_) m = x;
    if (!m.valid()) {  // that monitor is gone
        m = winapi::monitorOf(win_->winId());
        monitorName_ = m.name;
    }
    if (!m.valid()) return;
    const QRect target = targetRect(corner_, m);
    send(target, glide);
    // a monitor with another scaling makes Windows resize the window once more
    if (!way_.running() && winapi::visibleRect(win_->winId()) != target) winapi::place(win_->winId(), targetRect(corner_, m));
}

void CornerDock::undock() {
    if (corner_ == Corner::None) return;
    corner_ = Corner::None;
    const bool max = wasMax_ || win_->isMaximized();
    if (restore_.isValid() && winapi::monitorAt(restore_.center()).full.intersects(restore_)) {
        if (win_->isMaximized() || win_->isFullScreen()) win_->showNormal();
        send(restore_, !max);
    }
    if (max) win_->showMaximized();
    wasMax_ = false;
    emit changed();
}

void CornerDock::refit() {
    if (corner_ == Corner::None || inMove_ || win_->isMinimized() || win_->isMaximized() || win_->isFullScreen())
        return;
    apply();
}

void CornerDock::nextMonitor() {
    const auto all = winapi::monitors();
    if (all.size() < 2) return;
    const winapi::Monitor cur = winapi::monitorOf(win_->winId());
    int i = 0;
    for (int k = 0; k < all.size(); ++k)
        if (all[k].name == cur.name) i = k;
    const winapi::Monitor next = all[(i + 1) % all.size()];
    if (corner_ != Corner::None) return dock(corner_, next);
    const Qt::WindowStates was = win_->windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen);
    if (was) win_->showNormal();
    QRect r = winapi::visibleRect(win_->winId());
    r.translate(next.work.topLeft() - cur.work.topLeft());
    r.setSize(r.size().boundedTo(next.work.size()));
    if (r.right() > next.work.right()) r.moveRight(next.work.right());
    if (r.bottom() > next.work.bottom()) r.moveBottom(next.work.bottom());
    winapi::place(win_->winId(), r);
    if (was) win_->setWindowState(win_->windowState() | was);
}

void CornerDock::setSizeKey(const QString& key) {
    sizeKey_ = key;
    apply(true);
    emit changed();
}

void CornerDock::setCustomShare(const QSizeF& share) {
    custom_ = QSizeF(qBound(.08, share.width(), 1.0), qBound(.08, share.height(), 1.0));
    sizeKey_ = "custom";
    apply(true);
    emit changed();
}

void CornerDock::setGap(bool on) {
    gap_ = on;
    apply(true);
    emit changed();
}

void CornerDock::setMagnet(bool on) {
    magnet_ = on;
    emit changed();
}

Corner CornerDock::cornerNear(const QRect& v, winapi::Monitor* mon) const {
    const QPoint cur = winapi::cursorPos();
    const winapi::Monitor m = winapi::monitorAt(cur);
    if (!m.valid()) return Corner::None;
    // with the cursor on the very edge of the screen Windows does its own snapping
    if (!m.full.adjusted(2, 2, -2, -2).contains(cur)) return Corner::None;
    *mon = m;
    const double dpr = win_->devicePixelRatioF();
    const int in = qRound(MAGNET * dpr), out = qRound(120 * dpr);
    auto close = [&](int d) { return d <= in && d >= -out; };  // d: how far inside the work area the edge is
    const bool l = close(v.left() - m.work.left()), t = close(v.top() - m.work.top());
    const bool r = close(m.work.right() - v.right()), b = close(m.work.bottom() - v.bottom());
    if (t && l) return Corner::TopLeft;
    if (t && r) return Corner::TopRight;
    if (b && l) return Corner::BottomLeft;
    if (b && r) return Corner::BottomRight;
    return Corner::None;
}

void CornerDock::showGhost(const QRect& r) {
    if (!ghost_) ghost_ = new Ghost;
    if (!ghost_->isVisible()) {
        ghost_->show();
        motion::popIn(ghost_, 0);
    }
    SetWindowPos(reinterpret_cast<HWND>(ghost_->winId()), HWND_TOPMOST, r.x(), r.y(), r.width(), r.height(),
                 SWP_NOACTIVATE);
}

void CornerDock::hideGhost() {
    if (ghost_) ghost_->hide();
}

void CornerDock::handleNative(void* message) {
    const MSG* msg = static_cast<MSG*>(message);
    switch (msg->message) {
    case WM_ENTERSIZEMOVE: {
        if (way_.running()) way_.stop();  // taken in hand
        inMove_ = true;
        dragStart_ = winapi::visibleRect(win_->winId());
        const QRect w = winapi::windowRect(win_->winId());
        dragMargins_ = QMargins(dragStart_.left() - w.left(), dragStart_.top() - w.top(),
                                w.right() - dragStart_.right(), w.bottom() - dragStart_.bottom());
        break;
    }
    case WM_MOVING: {
        if (!magnet_ || !inMove_) break;
        const RECT* rc = reinterpret_cast<const RECT*>(msg->lParam);
        const QRect v =
            QRect(rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top).marginsRemoved(dragMargins_);
        winapi::Monitor m;
        const Corner c = cornerNear(v, &m);
        // dragging out of a corner: don't pull the window straight back
        const bool leaving = corner_ != Corner::None && (v.topLeft() - dragStart_.topLeft()).manhattanLength() < 60;
        if (c != Corner::None && !leaving)
            showGhost(targetRect(c, m));
        else
            hideGhost();
        break;
    }
    case WM_EXITSIZEMOVE: {
        const bool ghostUp = ghost_ && ghost_->isVisible();
        hideGhost();
        inMove_ = false;
        const QRect v = winapi::visibleRect(win_->winId());
        if (v == dragStart_) break;
        if (v.size() != dragStart_.size()) {
            if (corner_ != Corner::None) {  // resized by hand: keep that size, stay in the corner
                const winapi::Monitor m = winapi::monitorOf(win_->winId());
                if (m.name == monitorName_ && !win_->isMaximized()) {
                    custom_ = QSizeF(double(v.width()) / m.work.width(), double(v.height()) / m.work.height());
                    sizeKey_ = "custom";
                    apply();
                } else {
                    corner_ = Corner::None;
                }
                emit changed();
            }
            break;
        }
        if (ghostUp) {
            winapi::Monitor m;
            const Corner c = cornerNear(v, &m);
            if (c != Corner::None) {
                const bool was = corner_ != Corner::None;
                dock(c, m);
                if (!was) restore_ = dragStart_;
                break;
            }
        }
        if (corner_ != Corner::None) {
            if ((v.topLeft() - dragStart_.topLeft()).manhattanLength() < 24) {
                apply(true);  // just a nudge
            } else {
                corner_ = Corner::None;
                wasMax_ = false;
                // pulled out: as big as it was before, where it is now, still under the mouse
                if (restore_.isValid() && !win_->isMaximized()) {
                    const QPoint at = winapi::cursorPos();
                    const winapi::Monitor m = winapi::monitorAt(v.center());
                    QRect r(v.topLeft(), restore_.size());
                    if (v.contains(at)) r.moveLeft(at.x() - int(qint64(at.x() - v.left()) * r.width() / qMax(1, v.width())));
                    if (m.valid()) {
                        r.setSize(r.size().boundedTo(m.work.size()));
                        r.moveLeft(qBound(m.work.left(), r.left(), m.work.right() - r.width() + 1));
                        r.moveTop(qBound(m.work.top(), r.top(), m.work.bottom() - r.height() + 1));
                    }
                    send(r, true);
                }
                emit changed();
            }
        }
        break;
    }
    case WM_DISPLAYCHANGE:
        refitTimer_.start();
        break;
    case WM_SETTINGCHANGE:
        if (msg->wParam == SPI_SETWORKAREA) refitTimer_.start();
        break;
    default:
        break;
    }
}

void CornerDock::load(QSettings& qs) {
    sizeKey_ = qs.value("dock/size", "medium").toString();
    custom_ = qs.value("dock/custom", QSizeF(.33, .5)).toSizeF();
    gap_ = qs.value("dock/gap", true).toBool();
    magnet_ = qs.value("dock/magnet", true).toBool();
    corner_ = Corner(qBound(0, qs.value("dock/corner", 0).toInt(), 4));
    monitorName_ = qs.value("dock/monitor").toString();
    restore_ = qs.value("dock/restore").toRect();
    wasMax_ = qs.value("dock/restoreMax", false).toBool();
}

void CornerDock::save(QSettings& qs) const {
    qs.setValue("dock/size", sizeKey_);
    qs.setValue("dock/custom", custom_);
    qs.setValue("dock/gap", gap_);
    qs.setValue("dock/magnet", magnet_);
    qs.setValue("dock/corner", int(corner_));
    qs.setValue("dock/monitor", monitorName_);
    qs.setValue("dock/restore", restore_);
    qs.setValue("dock/restoreMax", wasMax_);
}
