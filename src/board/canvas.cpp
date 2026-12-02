#include "canvas.h"

#include "../access.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QBuffer>
#include <QCborArray>
#include <QCborValue>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImageReader>
#include <QInputDialog>
#include <QInputMethodEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QTabletEvent>
#include <QTextBlock>
#include <QTextDocumentFragment>
#include <QTextList>
#include <QUrl>
#include <cmath>
#include <cstring>

#include "../i18n.h"
#include "../theme.h"

namespace {
constexpr double MIN_ZOOM = .05, MAX_ZOOM = 32;
const char* MIME = "application/x-freepad-items";

QPolygonF tailOf(const QPolygonF& pts) {
    const int n = int(pts.size());
    if (n < 2) return pts;
    return {n == 2 ? pts[0] : (pts[n - 2] + pts[n - 1]) / 2, pts[n - 1]};
}

double factor(double pr) { return .18 + .82 * pr; }  // the same curve as the finished stroke

double angleOf(QPointF v) { return std::atan2(v.y(), v.x()) * 180 / M_PI; }

// moves the picture in place; what comes into view keeps old pixels until it is drawn again
void scrollImage(QImage& img, QPoint d) {
    const int w = img.width() - qAbs(d.x()), h = img.height() - qAbs(d.y());
    if (w <= 0 || h <= 0) return;
    const qsizetype stride = img.bytesPerLine(), bytes = qsizetype(w) * 4;
    uchar* base = img.bits();
    const int sx = qMax(0, -d.x()) * 4, tx = qMax(0, d.x()) * 4, sy = qMax(0, -d.y()), ty = qMax(0, d.y());
    for (int i = 0; i < h; ++i) {
        const int k = d.y() > 0 ? h - 1 - i : i;  // never over rows that are still needed
        std::memmove(base + (ty + k) * stride + tx, base + (sy + k) * stride + sx, size_t(bytes));
    }
}

bool isImageFile(const QString& path) {
    return QImageReader::supportedImageFormats().contains(QFileInfo(path).suffix().toLower().toLatin1());
}
}  // namespace

ToolOptions Canvas::opt;

Canvas::Canvas(Board* board, QWidget* parent) : QWidget(parent), glide_(this, [this] { glideStep(); }, 1), pulse_(this, [this] { update(); }, 1), board_(board) {
    setMouseTracking(true);
    setTabletTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_InputMethodEnabled);
    setAcceptDrops(true);
    setAttribute(Qt::WA_AcceptTouchEvents);
    setMinimumSize(60, 60);
    laserTimer_.setInterval(16);
    connect(&laserTimer_, &QTimer::timeout, this, [this] {
        const qint64 now = laserClock_.elapsed();
        while (!laser_.isEmpty() && now - laser_.first().ms > 900) laser_.removeFirst();
        if (laser_.isEmpty()) laserTimer_.stop();
        update();
    });
    holdTimer_.setSingleShot(true);
    holdTimer_.setInterval(620);
    connect(&holdTimer_, &QTimer::timeout, this, &Canvas::recogniseNow);
    z_ = devicePixelRatioF();
    off_ = QPointF(40, 40) * z_;
    redrawTimer_.setSingleShot(true);
    redrawTimer_.setInterval(70);
    connect(&redrawTimer_, &QTimer::timeout, this, &Canvas::fullRender);
    blinkTimer_.setInterval(530);
    connect(&blinkTimer_, &QTimer::timeout, this, &Canvas::blink);
    connect(board_, &Board::changed, this, &Canvas::sync);
    updateCursor();
}

// ---------------------------------------------------------------- view
QTransform Canvas::view() const { return QTransform(z_, 0, 0, z_, off_.x(), off_.y()); }

QSize Canvas::physSize() const {
    const double d = devicePixelRatioF();
    return QSize(qMax(1, int(std::ceil(width() * d))), qMax(1, int(std::ceil(height() * d))));
}

QRect Canvas::physRect(const QRectF& world) const {
    return view().mapRect(world).toAlignedRect().adjusted(-2, -2, 2, 2) & all();
}

QPointF Canvas::toWorld(QPointF w) const { return (w * devicePixelRatioF() - off_) / z_; }
QPointF Canvas::toWidget(QPointF w) const { return (w * z_ + off_) / devicePixelRatioF(); }

void Canvas::updatePhys(const QRect& r) {
    const double d = devicePixelRatioF();
    update(QRectF(r.x() / d, r.y() / d, r.width() / d, r.height() / d).toAlignedRect().adjusted(-1, -1, 1, 1));
}

void Canvas::setZoom(double zoom, QPointF anchor) {
    zoom = qBound(MIN_ZOOM, zoom, MAX_ZOOM);
    if (std::fabs(zoom - 1) < .02) zoom = 1;
    const auto [z0, off0] = viewGoal();  // where it is going to be
    const QPointF w = (anchor * devicePixelRatioF() - off0) / z0;
    const double z = zoom * devicePixelRatioF();
    glideView(z, anchor * devicePixelRatioF() - w * z);
}

void Canvas::zoomStep(bool in, bool middle) {
    const QPointF at = hoverIn_ && !middle ? hover_ : QPointF(rect().center());
    setZoom(viewGoal().first / devicePixelRatioF() * (in ? 1.25 : .8), at);
}

void Canvas::zoomReset() { setZoom(1, rect().center()); }

void Canvas::fit(bool glide) {
    const QRectF b = board_->contentBounds();
    if (b.isEmpty()) {
        const double d = devicePixelRatioF();
        const QPointF off = QPointF(insets.left() + 40, insets.top() + 30) * d;
        return glide ? glideView(d, off) : moveView(d, off);
    }
    QRectF a = QRectF(rect()).marginsRemoved(QMarginsF(insets)).adjusted(20, 20, -20, -20);  // what the panels leave free
    if (a.width() < 80 || a.height() < 80) a = QRectF(rect()).adjusted(10, 10, -10, -10);
    const double z = qMin(2.0, qBound(MIN_ZOOM, qMin(a.width() / b.width(), a.height() / b.height()), 4.0));
    setView(z, b.center() - (a.center() - QRectF(rect()).center()) / z, glide);
}

void Canvas::setView(double zoom, QPointF c, bool glide) {
    const double z = qBound(MIN_ZOOM, zoom, MAX_ZOOM) * devicePixelRatioF();
    const QPointF off = QPointF(rect().center()) * devicePixelRatioF() - c * z;
    glide ? glideView(z, off) : moveView(z, off);
}

QPair<double, QPointF> Canvas::viewGoal() const { return glide_.running() ? glideTo_ : qMakePair(z_, off_); }

// On its way the point that doesn't move stays where it is, so it looks like coming closer rather than like sliding.
void Canvas::glideView(double z, QPointF off) {
    if (overScreen_) return;
    if (!motion::on() || !isVisible() || comp_.isNull()) return moveView(z, off);
    glideFrom_ = {z_, off_};
    glideTo_ = {z, QPointF(std::round(off.x()), std::round(off.y()))};
    glide_.set(0);
    glide_.to(1, motion::FAST, motion::Ease::Enter);
}

void Canvas::glideStep() {
    const double k = glide_.now();
    if (k <= 0) return;
    const auto [z0, a] = glideFrom_;
    const auto [z1, b] = glideTo_;
    gliding_ = k < 1;
    if (k >= 1) {
        moveView(z1, b);
        if (stale_) fullRender();
    } else if (std::fabs(z1 - z0) < 1e-9) {
        moveView(z1, a + (b - a) * k);
    } else {
        const double z = z0 * std::pow(z1 / z0, k);
        const QPointF still = (a - b) / (z1 - z0);  // in the world
        moveView(z, a + still * z0 - still * z);
    }
    gliding_ = false;
}

void Canvas::pulse(const QRectF& world) {
    if (!motion::on() || world.isEmpty()) return;
    pulseAt_ = world;
    pulse_.set(0);
    pulse_.to(1, 620, motion::Ease::Enter);
}

void Canvas::moveView(double z, QPointF off) {
    if (!gliding_ && glide_.running() && glide_.now() < 1) glide_.stop();  // somebody took it over
    if (overScreen_) return;
    off = QPointF(std::round(off.x()), std::round(off.y()));  // whole pixels, so panning can move the picture as it is
    if (z == z_ && off == off_) return;
    const QPoint d = (off - off_).toPoint();
    const bool pan = z == z_ && !stale_ && !comp_.isNull() && qAbs(d.x()) < comp_.width() && qAbs(d.y()) < comp_.height();
    if (pan) {
        off_ = off;
        const QRect a = all();
        // shift what is there, draw only the strips that come into view
        QVector<QRect> strips;
        if (d.x()) strips << QRect(d.x() > 0 ? 0 : a.width() + d.x(), 0, qAbs(d.x()), a.height());
        if (d.y()) strips << QRect(0, d.y() > 0 ? 0 : a.height() + d.y(), a.width(), qAbs(d.y()));
        for (auto& c : cache_) {
            if (c.img.isNull()) continue;
            scrollImage(c.img, d);
            for (auto& r : strips) renderItems(c, r, true);
        }
        // the grid sits on whole pixels too, so the finished picture can move the same way
        scrollImage(comp_, d);
        scrollImage(bg_, d);
        for (auto& r : strips) {
            drawBackground(r);
            compose(r);
        }
        update();
    } else {
        if (!stale_) {
            staleZ_ = z_;
            staleOff_ = off_;
        }
        z_ = z;
        off_ = off;
        if (lastFullMs_ > (gliding_ ? 9 : 35) && !comp_.isNull()) {  // a heavy board: stretch the old picture until the wheel rests
            stale_ = true;
            redrawTimer_.start();
            update();
        } else {
            fullRender();
        }
    }
    emit viewChanged();
}

// ---------------------------------------------------------------- rendering
void Canvas::setOverScreen() {
    overScreen_ = true;
    z_ = devicePixelRatioF();
    off_ = QPointF(0, 0);
    fullRender();
    update();
}

void Canvas::drawBackground(const QRect& r) {
    if (bg_.size() != physSize()) bg_ = QImage(physSize(), QImage::Format_ARGB32_Premultiplied);
    const BoardState& s = board_->state();
    bgColor_ = s.background;
    bgGrid_ = s.grid;
    QPainter p(&bg_);
    p.setClipRect(r);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(r, overScreen_ ? QColor(0, 0, 0, 1) : s.background);  // Windows gives the mouse to what is below where there is nothing at all
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    if (s.grid == 0 || overScreen_) return;
    const double d = devicePixelRatioF();
    const double lum = .3 * s.background.redF() + .59 * s.background.greenF() + .11 * s.background.blueF();
    double step = 24 * z_;
    while (step < 14 * d) step *= 4;
    while (step > 64 * d) step /= 2;
    // line k is at round(k * step) from the board's origin, which is on a whole pixel: the grid moves as one
    const int kx0 = int(std::floor((r.left() - off_.x()) / step)) - 1, kx1 = int(std::ceil((r.right() - off_.x()) / step)) + 1;
    const int ky0 = int(std::floor((r.top() - off_.y()) / step)) - 1, ky1 = int(std::ceil((r.bottom() - off_.y()) / step)) + 1;
    auto gx = [&](int k) { return off_.x() + std::round(k * step); };
    auto gy = [&](int k) { return off_.y() + std::round(k * step); };
    if (s.grid == 1) {
        QPolygonF pts;
        pts.reserve(qsizetype(kx1 - kx0 + 1) * (ky1 - ky0 + 1));
        for (int y = ky0; y <= ky1; ++y)
            for (int x = kx0; x <= kx1; ++x) pts << QPointF(gx(x), gy(y));
        p.setPen(QPen(lum < .5 ? QColor(255, 255, 255, 34) : QColor(0, 0, 0, 50), qMax(1.0, std::round(1.6 * d)), Qt::SolidLine, Qt::SquareCap));
        p.drawPoints(pts);
    } else {
        p.setPen(QPen(lum < .5 ? QColor(255, 255, 255, 14) : QColor(0, 0, 0, 22), qMax(1.0, std::floor(d))));
        for (int y = ky0; y <= ky1; ++y) p.drawLine(QPointF(r.left(), gy(y)), QPointF(r.right() + 1, gy(y)));
        if (s.grid == 2)
            for (int x = kx0; x <= kx1; ++x) p.drawLine(QPointF(gx(x), r.top()), QPointF(gx(x), r.bottom() + 1));
    }
}

void Canvas::renderItems(Cache& c, const QRect& r, bool clear) {
    if (r.isEmpty()) return;
    QPainter p(&c.img);
    p.setClipRect(r);
    if (clear) {
        p.setCompositionMode(QPainter::CompositionMode_Clear);
        p.fillRect(r, Qt::transparent);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    }
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    p.setWorldTransform(view());
    for (auto& it : std::as_const(c.items))
        if (r.intersects(physRect(it->bounds()))) it->render(p);
}

QRect Canvas::syncLayer(const Node& n) {
    Cache& c = cache_[n.id];
    const bool fresh = c.img.isNull() || c.img.size() != physSize();
    if (!fresh && c.items.constData() == n.items.constData() && c.items.size() == n.items.size()) return {};
    if (fresh) {
        c.items = n.items;
        if (n.items.isEmpty()) {
            c.img = {};
            return {};
        }
        c.img = QImage(physSize(), QImage::Format_ARGB32_Premultiplied);
        c.img.fill(Qt::transparent);
        renderItems(c, all(), false);
        return all();
    }
    // what is different? compare from both ends, then element by element
    const QVector<ItemPtr> old = c.items, &now = n.items;
    qsizetype a = 0, oe = old.size(), ne = now.size();
    while (a < oe && a < ne && old[a] == now[a]) ++a;
    while (oe > a && ne > a && old[oe - 1] == now[ne - 1]) --oe, --ne;
    c.items = now;
    if (a == oe && oe == old.size()) {  // only added on top
        QRect dirty;
        QPainter p(&c.img);
        p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
        p.setWorldTransform(view());
        for (qsizetype i = a; i < ne; ++i) {
            const QRect r = physRect(now[i]->bounds());
            if (r.isEmpty()) continue;
            now[i]->render(p);
            dirty |= r;
        }
        return dirty;
    }
    QRect dirty;
    const bool same = oe - a == ne - a;
    for (qsizetype i = a; i < oe; ++i)
        if (!same || old[i] != now[i]) dirty |= physRect(old[i]->bounds());
    for (qsizetype i = a; i < ne; ++i)
        if (!same || old[i] != now[i]) dirty |= physRect(now[i]->bounds());
    renderItems(c, dirty, true);
    return dirty;
}

void Canvas::signature(const QVector<Node>& v, QByteArray* out) const {
    for (auto& n : v) {
        const qint64 parts[] = {n.id, n.visible, n.clip, int(n.blend), qint64(n.opacity * 10000), n.group, n.adjust, n.hasMask && n.maskOn, n.maskHides, n.mask.size(), n.mask.isEmpty() ? 0 : qint64(n.mask.last().get())};
        out->append(reinterpret_cast<const char*>(parts), sizeof(parts));
        out->append(reinterpret_cast<const char*>(n.adj.data()), sizeof(double) * n.adj.size());
        if (n.fx.any()) {
            const double f[] = {double(n.fx.shadow), double(n.fx.glow), double(n.fx.stroke), double(n.fx.overlay), double(n.fx.shadowColor.rgba()), double(n.fx.glowColor.rgba()), double(n.fx.strokeColor.rgba()), double(n.fx.overlayColor.rgba()),
                                n.fx.shadowX, n.fx.shadowY, n.fx.shadowBlur, n.fx.glowSize, n.fx.strokeWidth};
            out->append(reinterpret_cast<const char*>(f), sizeof(f));
        }
        if (n.group) {
            signature(n.children, out);
            out->append(')');
        }
    }
}

void Canvas::sync() {
    // forget selected items that no longer exist (undo, deleted layers)
    QVector<int> keep;
    for (int id : std::as_const(sel_)) {
        const auto r = board_->find(id);
        if (r && board_->isShown(r.layer) && !board_->isLocked(r.layer)) keep << id;
    }
    const bool selChanged = keep != sel_;
    if (maskEdit_ && (board_->active() != maskEdit_ || !board_->node(maskEdit_) || !board_->node(maskEdit_)->hasMask)) {
        maskEdit_ = 0;
        emit maskEditChanged();
    }
    if (cropId_ && !board_->find(cropId_)) cropId_ = 0;
    sel_ = keep;
    if (edit_.id && !board_->find(edit_.id)) {
        edit_ = TextEdit();
        blinkTimer_.stop();
    }
    if (!stale_ && isVisible()) {
        QSet<int> alive;
        QRect dirty;
        std::function<void(const QVector<Node>&)> go = [&](const QVector<Node>& v) {
            for (auto& n : v) {
                if (!n.visible) continue;
                if (n.group) {
                    go(n.children);
                } else {
                    alive.insert(n.id);
                    dirty |= syncLayer(n);
                }
            }
        };
        go(board_->root());
        cache_.removeIf([&](QHash<int, Cache>::iterator it) { return !alive.contains(it.key()); });
        QByteArray sig;
        signature(board_->root(), &sig);
        if (sig != sig_) {
            sig_ = sig;
            dirty = all();
        }
        if (board_->state().background != bgColor_ || board_->state().grid != bgGrid_ || bg_.size() != physSize()) {
            drawBackground(all());
            dirty = all();
        }
        compose(dirty);
    }
    update();
    if (selChanged) emit selectionChanged();
}

bool Canvas::layerPiece(const Node& n, const QRect& r, QImage* img, QPoint* origin) {
    const auto it = cache_.constFind(n.id);
    const bool has = it != cache_.constEnd() && !it->img.isNull();
    const bool stroke = liveLayer_ == n.id && !pts_.isEmpty() && !maskEdit_;
    const bool shape = preview_ && liveLayer_ == n.id;
    if (!stroke && !shape) {
        if (!has) return false;
        *img = it->img;
        *origin = QPoint(0, 0);
        return true;
    }
    // the stroke or shape being drawn, in its place in the layer stack
    if (has) {
        *img = it->img.copy(r);
    } else {
        *img = QImage(r.size(), QImage::Format_ARGB32_Premultiplied);
        img->fill(Qt::transparent);
    }
    *origin = r.topLeft();
    QPainter p(img);
    if (stroke) {
        QImage l = live_.copy(r);
        if (liveErase_ || opt.brush == StrokeItem::Round || tool_ == Tool::Highlighter) {
            QPainter q(&l);
            q.setRenderHint(QPainter::Antialiasing);
            q.setWorldTransform(view() * QTransform::fromTranslate(-r.x(), -r.y()));
            const QPolygonF t = tailOf(pts_);
            const double w = liveWidth_ * (prs_.isEmpty() ? 1 : factor(prs_.last()));
            q.setPen(QPen(liveColor_, w, Qt::SolidLine, Qt::RoundCap));
            if (t.size() == 1 || t[0] == t[1])
                q.drawPoint(t[0]);
            else
                q.drawLine(t[0], t[1]);
        }
        p.setCompositionMode(liveErase_ ? QPainter::CompositionMode_DestinationOut : n.alphaLock ? QPainter::CompositionMode_SourceAtop : QPainter::CompositionMode_SourceOver);
        p.setOpacity(liveErase_ ? 1 : liveOpacity_);
        p.drawImage(0, 0, l);
    } else {
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        p.setWorldTransform(view() * QTransform::fromTranslate(-r.x(), -r.y()));
        preview_->render(p);
    }
    return true;
}

void Canvas::compose(const QRect& r0) {
    QRect r = r0 & all();
    if (r.isEmpty()) return;
    if (looksAround(board_->root())) {  // a change here shows elsewhere too
        r = all();
        update();
    }
    if (comp_.size() != physSize()) comp_ = QImage(physSize(), QImage::Format_ARGB32_Premultiplied);
    {
        QPainter p(&comp_);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.drawImage(r.topLeft(), bg_, r);
    }
    Compose how;
    how.content = [this](const Node& n, const QRect& q, QImage* img, QPoint* o) { return layerPiece(n, q, img, o); };
    how.mask = [this](const Node& n, const QRect& q) { return maskPiece(n, q); };
    how.scale = z_;
    how.at = -off_.toPoint();
    composeNodes(comp_, QPoint(0, 0), board_->root(), r, how);
}

void Canvas::fullRender() {
    QElapsedTimer t;
    t.start();
    stale_ = false;
    redrawTimer_.stop();
    cache_.clear();
    comp_ = {};
    bg_ = {};
    sig_.clear();
    bgGrid_ = -1;
    sync();
    lastFullMs_ = t.elapsed();
}

void Canvas::resizeEvent(QResizeEvent*) { fullRender(); }

void Canvas::showEvent(QShowEvent*) { sync(); }

void Canvas::paintEvent(QPaintEvent* e) {
    if (comp_.isNull() || bg_.size() != physSize()) {
        if (!stale_) fullRender();
    }
    QPainter p(this);
    const double d = devicePixelRatioF();
    if (stale_) {
        p.fillRect(e->rect(), board_->state().background);
        p.save();
        p.scale(1 / d, 1 / d);
        const double k = z_ / staleZ_;
        p.translate(off_.x() - staleOff_.x() * k, off_.y() - staleOff_.y() * k);
        p.scale(k, k);
        p.drawImage(0, 0, comp_);
        p.restore();
    } else {
        const QRectF t = e->rect();
        if (overScreen_) p.setCompositionMode(QPainter::CompositionMode_Source);
        p.drawImage(t, comp_, QRectF(t.x() * d, t.y() * d, t.width() * d, t.height() * d));
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    }
    p.setRenderHint(QPainter::Antialiasing);
    paintSelection(p);
    paintRuler(p);
    paintOverlays(p);
    if (edit_.id) paintTextEdit(p);
    if (drag_ == Marquee || drag_ == MakeText) {
        QColor f = theme::t().accent;
        f.setAlpha(drag_ == Marquee ? 30 : 12);
        p.setBrush(f);
        p.setPen(QPen(theme::t().accent, 1, Qt::DashLine));
        p.drawRect(marquee_);
    }
    // the brush outline
    const bool brush = tool_ == Tool::Pen || tool_ == Tool::Highlighter || tool_ == Tool::Eraser;
    if (brush && hoverIn_ && drag_ != Pan && cursor().shape() == Qt::BlankCursor) {
        const double size = tool_ == Tool::Pen ? opt.penSize : tool_ == Tool::Highlighter ? opt.highlighterSize : opt.eraserSize;
        const double r = size * zoom() / 2;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 160), 2.4));
        p.drawEllipse(hover_, r, r);
        p.setPen(QPen(QColor(255, 255, 255, 220), 1));
        p.drawEllipse(hover_, r, r);
        p.drawPoint(hover_);
    }
}

// ---------------------------------------------------------------- tools
void Canvas::setTool(Tool t) {
    if (edit_.id) finishText();
    if (cropId_) finishCrop(true);
    if (maskEdit_ && t != Tool::Pen && t != Tool::Eraser && t != Tool::Hand && t != Tool::Highlighter) setMaskEdit(0);
    if (tool_ == t) return;
    cancelDrag();
    tool_ = t;
    if (t != Tool::Select && t != Tool::Lasso) select({});
    if (t == Tool::Laser) laserClock_.start();
    updateCursor();
    update();
    emit toolChanged(t);
}

void Canvas::updateCursor() {
    Qt::CursorShape s = Qt::ArrowCursor;
    const double size = tool_ == Tool::Pen ? opt.penSize : tool_ == Tool::Highlighter ? opt.highlighterSize : opt.eraserSize;
    if (drag_ == Pan) {
        s = Qt::ClosedHandCursor;
    } else {
        switch (tool_) {
        case Tool::Hand: s = Qt::OpenHandCursor; break;
        case Tool::Pen:
        case Tool::Highlighter:
        case Tool::Eraser: s = size * zoom() >= 8 ? Qt::BlankCursor : Qt::CrossCursor; break;
        case Tool::Shape:
        case Tool::Sticky:
        case Tool::Eyedropper:
        case Tool::Lasso:
        case Tool::Frame:
        case Tool::Fill:
        case Tool::Laser: s = Qt::CrossCursor; break;
        case Tool::Text: s = Qt::IBeamCursor; break;
        case Tool::Select: {
            if (edit_.id) {
                const auto it = editItem();
                if (it && it->outline().containsPoint(toWorld(hover_), Qt::OddEvenFill)) s = Qt::IBeamCursor;
                break;
            }
            if (cropId_) {
                s = cropHandleAt(hover_) >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor;
                break;
            }
            const int h = handleAt(hover_);
            if (h >= 0 && h < 8) {
                const Frame f = frame();
                static const double dirs[] = {225, 270, 315, 0, 45, 90, 135, 180};
                const double a = std::fmod(dirs[h] + f.rot + 360 * 4, 180);
                s = a < 22.5 || a >= 157.5 ? Qt::SizeHorCursor : a < 67.5 ? Qt::SizeFDiagCursor : a < 112.5 ? Qt::SizeVerCursor : Qt::SizeBDiagCursor;
            } else if (h == 8) {
                s = Qt::PointingHandCursor;
            } else if (h >= 10) {
                s = Qt::CrossCursor;
            } else if (board_->topItemAt(toWorld(hover_), 4 / zoom(), opt.autoSelect ? 0 : board_->active())) {
                s = Qt::SizeAllCursor;
            }
            break;
        }
        }
    }
    if (cursor().shape() != s) setCursor(s);
}

void Canvas::cancelDrag() {
    if (drag_ == Draw || drag_ == Erase) {
        pts_.clear();
        prs_.clear();
        liveLayer_ = 0;
        compose(all());
    }
    if (preview_) setPreview(nullptr);
    guides_.clear();
    attachTo_ = 0;
    lasso_.clear();
    holdTimer_.stop();
    if (drag_ == CropDrag && cropStart_) {
        board_->replace(orig_.value(0, cropStart_));
        board_->touch();
    }
    if (drag_ == Move || drag_ == Resize || drag_ == Rotate || drag_ == LineEnd || drag_ == Bend) {
        if (duplicated_) board_->removeItems(sel_);
        else for (auto& it : std::as_const(orig_)) board_->replace(it);
        board_->touch();
    }
    if (drag_ == EraseObjects && erasedAny_) board_->commit("Erase");
    drag_ = NoDrag;
    update();
}

// ---------------------------------------------------------------- pointer
void Canvas::mousePressEvent(QMouseEvent* e) {
    if (tabletDown_) return;
    down(e->position(), 1, e->button(), e->modifiers(), false);
}

void Canvas::mouseMoveEvent(QMouseEvent* e) {
    if (tabletDown_) return;
    move(e->position(), 1, e->modifiers());
}

void Canvas::mouseReleaseEvent(QMouseEvent* e) {
    if (tabletDown_) return;
    up(e->position());
}

void Canvas::tabletEvent(QTabletEvent* e) {
    switch (e->type()) {
    case QEvent::TabletPress:
        tabletDown_ = true;
        pressureSeen_ = true;
        penSeen_ = true;
        down(e->position(), e->pressure(), e->button(), e->modifiers(),
             e->pointerType() == QPointingDevice::PointerType::Eraser);
        break;
    case QEvent::TabletMove:
        move(e->position(), e->pressure(), e->modifiers());
        break;
    case QEvent::TabletRelease:
        up(e->position());
        tabletDown_ = false;
        pressureSeen_ = false;
        break;
    default:
        break;
    }
    e->accept();
}

void Canvas::down(QPointF pos, double pr, Qt::MouseButton b, Qt::KeyboardModifiers m, bool eraserTip) {
    setFocus();
    if (drag_ != NoDrag) return;
    hover_ = last_ = press_ = pos;
    pressWorld_ = toWorld(pos);
    moved_ = false;
    mods_ = m;
    if (b == Qt::MiddleButton || (b == Qt::LeftButton && tool_ == Tool::Hand)) {
        drag_ = Pan;
        updateCursor();
        return;
    }
    if (b != Qt::LeftButton) return;
    edge_ = 0;
    if (ruler_.kind && !edit_.id && rulerDown(pressWorld_)) return;
    const QPointF w = pressWorld_;

    if (edit_.id) {  // inside the text box: place the caret; outside: done editing
        const auto it = editItem();
        if (it && it->outline().containsPoint(w, Qt::OddEvenFill)) {
            edit_.cur.setPosition(docPosAt(w), m & Qt::ShiftModifier ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
            drag_ = TextSelect;
            caretOn_ = true;
            update();
            emit formatChanged();
            return;
        }
        finishText();
        if (tool_ == Tool::Text || tool_ == Tool::Sticky) setTool(Tool::Select);
        // falls through: the click also does what the tool does
    }

    QString why;
    const Tool t = eraserTip ? Tool::Eraser : tool_;
    switch (t) {
    case Tool::Select: {
        if (cropId_) {
            handle_ = cropHandleAt(pos);
            const auto r = board_->find(cropId_);
            if (handle_ >= 0 && r) {
                orig_ = {r.item};
                drag_ = CropDrag;
                return;
            }
            finishCrop(true);
            return;
        }
        handle_ = handleAt(pos);
        if (handle_ >= 0) {
            orig_ = selectedItems();
            origFrame_ = frame();
            duplicated_ = false;
            drag_ = handle_ == 8 ? Rotate : handle_ == 12 ? Bend : handle_ >= 10 ? LineEnd : Resize;
            return;
        }
        const auto hit = board_->topItemAt(w, 4 / zoom(), opt.autoSelect ? 0 : board_->active());
        if (hit) {
            // groups are picked as one; with Ctrl, what is in them
            const QVector<int> ids = m & Qt::ControlModifier ? QVector<int>{hit.item->id} : board_->groupOf(hit.item->id);
            if (m & Qt::ShiftModifier) {
                QVector<int> s = sel_;
                if (s.contains(hit.item->id)) s.removeIf([&](int i) { return ids.contains(i); });
                else s += ids;
                select(s);
            } else if (!sel_.contains(hit.item->id)) {
                select(ids);
            }
            if (opt.autoSelect) board_->setActive(hit.layer);
            if (sel_.contains(hit.item->id)) beginMove(w);
        } else {
            // inside the frame of a selection also moves it
            const Frame f = frame();
            if (f.valid && !f.line && QRectF(-f.w / 2, -f.h / 2, f.w, f.h).contains(f.matrix().inverted().map(w)) &&
                !(m & Qt::ShiftModifier)) {
                beginMove(w);
                return;
            }
            if (!(m & Qt::ShiftModifier)) select({});
            marquee_ = QRectF(pos, pos);
            drag_ = Marquee;
        }
        return;
    }
    case Tool::Lasso:
        if (!(m & Qt::ShiftModifier)) select({});
        lasso_ = QPolygonF{w};
        drag_ = LassoDrag;
        return;
    case Tool::Frame:
        if (!(liveLayer_ = board_->drawTarget(&why))) return emit toast(why);
        drag_ = MakeFrame;
        return;
    case Tool::Fill: fillAt(w); return;
    case Tool::Laser:
        laser_.append({w, laserClock_.elapsed(), true});
        laserTimer_.start();
        drag_ = LaserDrag;
        return;
    case Tool::Pen:
    case Tool::Highlighter:
        if (maskEdit_) liveLayer_ = maskEdit_;
        else if (!(liveLayer_ = board_->drawTarget(&why))) return emit toast(why);
        drag_ = Draw;
        strokeBegin(w, pr, false);
        return;
    case Tool::Eraser:
        if (opt.eraseWhole && !maskEdit_) {
            drag_ = EraseObjects;
            erasedAny_ = false;
            eraseObjectsAt(w, w);
            return;
        }
        if (maskEdit_) liveLayer_ = maskEdit_;
        else if (!(liveLayer_ = board_->drawTarget(&why))) return emit toast(why);
        drag_ = Erase;
        strokeBegin(w, pr, true);
        return;
    case Tool::Shape:
        if (!(liveLayer_ = board_->drawTarget(&why))) return emit toast(why);
        pressWorld_ = snapPoint(w, m);
        drag_ = MakeShape;
        return;
    case Tool::Text:
    case Tool::Sticky: {
        if (t == Tool::Text) {
            const auto hit = board_->topItemAt(w, 2 / zoom());
            if (hit && hit.item->kind() == Item::Text) {
                board_->setActive(hit.layer);
                select({hit.item->id});
                return beginText(hit.item->id, false, w);
            }
        }
        if (!board_->drawTarget(&why)) return emit toast(why);
        marquee_ = QRectF(pos, pos);
        drag_ = MakeText;
        return;
    }
    case Tool::Eyedropper:
        drag_ = Pick;
        move(pos, pr, m);
        return;
    case Tool::Hand:
        return;
    }
}

void Canvas::move(QPointF pos, double pr, Qt::KeyboardModifiers m) {
    const QPointF old = hover_;
    hover_ = pos;
    hoverIn_ = true;
    mods_ = m;
    const QPointF w = toWorld(pos);
    if (drag_ != NoDrag && (pos - press_).manhattanLength() > 3) moved_ = true;
    if (drag_ == RulerMove || drag_ == RulerTurn) return rulerMove(w, m);
    switch (drag_) {
    case NoDrag: {
        updateCursor();
        const bool brush = cursor().shape() == Qt::BlankCursor;
        if (brush) {
            const int r = int(qMax(opt.penSize, qMax(opt.highlighterSize, opt.eraserSize)) * zoom() / 2) + 4;
            update(QRectF(old, QSizeF(1, 1)).adjusted(-r, -r, r, r).toAlignedRect());
            update(QRectF(pos, QSizeF(1, 1)).adjusted(-r, -r, r, r).toAlignedRect());
        }
        break;
    }
    case Pan:
        moveView(z_, off_ + (pos - last_) * devicePixelRatioF());
        break;
    case Draw:
    case Erase:
        strokeAdd(w, pr);
        break;
    case EraseObjects:
        eraseObjectsAt(toWorld(last_), w);
        update();
        break;
    case MakeShape:
        if (moved_) setPreview(shapeFor(pressWorld_, snapPoint(w, m), m));
        break;
    case MakeFrame: {
        if (!moved_) break;
        auto f = std::make_shared<FrameItem>();
        f->line = board_->state().background.lightness() > 128 ? QColor("#7a7a86") : QColor("#9a9aa6");
        const QRectF r = QRectF(pressWorld_, snapPoint(w, m)).normalized();
        f->c = r.center();
        f->w = r.width();
        f->h = r.height();
        f->title = tx("Frame %1").arg(board_->frames().size() + 1);
        setPreview(f);
        update();
        break;
    }
    case LassoDrag:
        lasso_ << w;
        update();
        break;
    case Bend:
        if (moved_) dragBend(w);
        break;
    case CropDrag:
        if (moved_) dragCrop(w, m);
        break;
    case LaserDrag:
        laser_.append({w, laserClock_.elapsed(), false});
        laserTimer_.start();
        update();
        break;
    case TouchPinch:
    case RulerMove:
    case RulerTurn: break;
    case Marquee:
    case MakeText:
        marquee_ = QRectF(press_, pos).normalized();
        update();
        break;
    case Move:
        if (moved_) dragMove(w, m);
        break;
    case Resize:
    case LineEnd:
        if (moved_) dragResize(w, m);
        break;
    case Rotate:
        if (moved_) dragRotate(w, m);
        break;
    case TextSelect:
        edit_.cur.setPosition(docPosAt(w), QTextCursor::KeepAnchor);
        caretOn_ = true;
        update();
        emit formatChanged();
        break;
    case Pick: {
        const QPoint at = (pos * devicePixelRatioF()).toPoint();
        if (comp_.rect().contains(at)) emit colorPicked(comp_.pixelColor(at));
        break;
    }
    }
    last_ = pos;
    emit hovered(w);
}

void Canvas::up(QPointF pos) {
    const Drag d = drag_;
    const QPointF w = toWorld(pos);
    switch (d) {
    case NoDrag: return;
    case RulerMove:
    case RulerTurn: break;
    case Draw:
    case Erase:
        strokeEnd();
        break;
    case EraseObjects:
        if (erasedAny_) board_->commit("Erase");
        break;
    case MakeShape: {
        auto s = std::static_pointer_cast<ShapeItem>(preview_);
        const int layer = liveLayer_;
        preview_.reset();
        liveLayer_ = 0;
        if (s && (s->w * zoom() > 2 || s->h * zoom() > 2)) {
            board_->addItem(layer, s);
            board_->commit("Shape");
        } else {
            compose(all());
        }
        break;
    }
    case MakeFrame: {
        auto f = preview_;
        const int layer = liveLayer_;
        preview_.reset();
        liveLayer_ = 0;
        if (f && f->w * zoom() > 8 && f->h * zoom() > 8) {
            f->id = Item::newId();
            board_->addItem(layer, f);
            // under what is in it
            board_->reorder({f->id}, -2);
            board_->commit("Frame");
            setTool(Tool::Select);
            select({f->id});
        } else compose(all());
        break;
    }
    case LassoDrag: {
        QVector<int> s = mods_ & Qt::ShiftModifier ? sel_ : QVector<int>();
        if (lasso_.size() > 2) {
            QPainterPath area;
            area.addPolygon(lasso_);
            area.closeSubpath();
            area.setFillRule(Qt::WindingFill);
            for (int id : board_->itemsIn(lasso_.boundingRect(), opt.autoSelect ? 0 : board_->active())) {
                const auto r = board_->find(id);
                QPainterPath box;
                box.addPolygon(r.item->outline());
                box.closeSubpath();
                if ((area.contains(r.item->c) || area.contains(box)) && !s.contains(id)) s << id;
            }
        }
        lasso_.clear();
        drag_ = NoDrag;
        setTool(Tool::Select);
        select(withGroups(s));
        break;
    }
    case Bend:
        if (moved_) board_->commit("Bend");
        orig_.clear();
        break;
    case CropDrag: orig_.clear(); break;
    case LaserDrag: break;
    case Marquee: {
        const QRectF area(toWorld(marquee_.topLeft()), toWorld(marquee_.bottomRight()));
        drag_ = NoDrag;
        if (moved_) {
            QVector<int> s = mods_ & Qt::ShiftModifier ? sel_ : QVector<int>();
            for (int id : board_->itemsIn(area, opt.autoSelect ? 0 : board_->active()))
                if (!s.contains(id)) s << id;
            select(withGroups(s));
        }
        break;
    }
    case MakeText: {
        drag_ = NoDrag;
        newText(toWorld(marquee_.topLeft()), moved_ ? toWorld(marquee_.bottomRight()) : toWorld(marquee_.topLeft()),
                tool_ == Tool::Sticky);
        break;
    }
    case Move:
    case Resize:
    case Rotate:
    case LineEnd:
        if (moved_) {
            board_->commit(d == Move ? (duplicated_ ? "Duplicate" : "Move") : d == Rotate ? "Rotate" : "Resize");
        } else if (d == Move && !(mods_ & Qt::ShiftModifier) && sel_.size() > 1) {
            if (const auto hit = board_->topItemAt(w, 4 / zoom())) select(board_->groupOf(hit.item->id));
        }
        orig_.clear();
        break;
    default:
        break;
    }
    drag_ = NoDrag;
    guides_.clear();
    attachTo_ = 0;
    holdTimer_.stop();
    updateCursor();
    update();
}

void Canvas::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    const QPointF w = toWorld(e->position());
    if (edit_.id) {
        const auto it = editItem();
        if (it && it->outline().containsPoint(w, Qt::OddEvenFill)) {
            edit_.cur.setPosition(docPosAt(w));
            edit_.cur.select(QTextCursor::WordUnderCursor);
            update();
            emit formatChanged();
            return;
        }
    }
    if (tool_ == Tool::Select) {
        const auto hit = board_->topItemAt(w, 4 / zoom());
        cancelDrag();
        if (cropId_) return finishCrop(true);
        if (hit && hit.item->kind() == Item::Text) {
            select({hit.item->id});
            beginText(hit.item->id, false, w);
        } else if (hit && hit.item->kind() == Item::Image) {
            startCrop(hit.item->id);
        } else if (hit && hit.item->kind() == Item::Frame) {
            select({hit.item->id});
            bool ok = false;
            auto f = std::static_pointer_cast<FrameItem>(hit.item->clone());
            const QString name = QInputDialog::getText(this, tx("Frame"), tx("Name:"), QLineEdit::Normal, f->title, &ok);
            if (ok) {
                f->title = name;
                board_->replace(f);
                board_->commit("Rename");
            }
        } else if (hit && hit.item->kind() == Item::Shape && !std::static_pointer_cast<const ShapeItem>(hit.item)->isLine()) {
            // words in the middle of a shape, kept together with it
            QString why;
            if (!board_->drawTarget(&why)) return emit toast(why);
            newText(hit.item->c, hit.item->c, false);
            if (edit_.id) {
                const auto t = editItem();
                auto c = std::static_pointer_cast<TextItem>(t->clone());
                auto shape = hit.item->clone();
                if (!shape->group) shape->group = Item::newId();
                c->group = shape->group;
                c->c = shape->c;
                board_->replace(shape);
                board_->replace(c);
                board_->touch();
                applyAlignment(Qt::AlignHCenter);
            }
        } else if (!hit) {  // an empty spot: start typing there
            QString why;
            if (!board_->drawTarget(&why)) return emit toast(why);
            newText(w, w, false);
        }
        return;
    }
    mousePressEvent(e);
}

void Canvas::wheelEvent(QWheelEvent* e) {
    const QPoint a = e->angleDelta();
    if (drag_ != NoDrag && drag_ != Pan) return e->accept();
    if (ruler_.kind && a.y() && rulerWheel(toWorld(e->position()), a.y(), e->modifiers())) return e->accept();
    const bool touchpad = !e->pixelDelta().isNull() || a.y() % 120 || a.x() % 120;
    const double d = devicePixelRatioF();
    if (e->modifiers() & Qt::ControlModifier || (!touchpad && !(e->modifiers() & (Qt::ShiftModifier | Qt::AltModifier)))) {
        if (a.y()) setZoom(viewGoal().first / d * std::pow(1.0015, a.y()), e->position());
    } else if (touchpad) {
        const QPoint px = e->pixelDelta().isNull() ? a / 2 : e->pixelDelta();
        moveView(z_, off_ + QPointF(px) * d);
    } else {  // Shift: sideways, Alt: up and down
        const double v = (a.y() ? a.y() : a.x()) * .6;
        moveView(z_, off_ + (e->modifiers() & Qt::ShiftModifier ? QPointF(v, 0) : QPointF(0, v)) * d);
    }
    updateCursor();
    e->accept();
}

void Canvas::leaveEvent(QEvent*) {
    hoverIn_ = false;
    update();
}

// ---------------------------------------------------------------- drawing
void Canvas::strokeBegin(QPointF w, double pr, bool erase) {
    emit strokeStarted();
    edge_ = erase ? 0 : rulerEdge(w);
    w = onEdge(w, edge_);
    liveErase_ = erase;
    const bool hl = tool_ == Tool::Highlighter;
    liveWidth_ = erase ? opt.eraserSize : hl ? opt.highlighterSize : opt.penSize;
    liveColor_ = erase ? QColor(Qt::black) : opt.color;
    liveOpacity_ = (hl ? opt.highlighterOpacity : opt.penOpacity) / 100.0;
    live_ = QImage(physSize(), QImage::Format_ARGB32_Premultiplied);
    live_.fill(Qt::transparent);
    pts_ = {w};
    prs_.clear();
    if (pressureSeen_ && opt.pressure && !erase && !hl) prs_ << float(pr);
    along_ = 0;
    if (maskEdit_) {
        liveColor_ = erase ? Qt::white : Qt::black;
        if (!erase) liveOpacity_ = opt.penOpacity / 100.0;
    }
    if (!erase && !hl) {
        if (opt.brush != StrokeItem::Round) {
            QPainter p(&live_);
            p.setRenderHint(QPainter::Antialiasing);
            p.setWorldTransform(view());
            double a = 0;
            StrokeItem::stamp(p, opt.brush, pts_, prs_, liveWidth_, liveColor_, 0, &a);
        }
        holdTimer_.start();
    }
    smoothPos_ = w;
    smoothPr_ = pr;
    const double pad = liveWidth_ * (opt.brush == StrokeItem::Round ? .5 : 1.1) + 2 / z_;
    tailDirty_ = physRect(QRectF(w, w).adjusted(-pad, -pad, pad, pad));
    compose(tailDirty_);
    updatePhys(tailDirty_);
}

void Canvas::paintSegment(QPainter& p, int i) {
    // the curve around point i, from halfway before it to halfway after it
    const QPointF a = i == 1 ? pts_[0] : (pts_[i - 1] + pts_[i]) / 2, b = (pts_[i] + pts_[i + 1]) / 2;
    if (prs_.isEmpty()) {
        QPainterPath path(a);
        path.quadTo(pts_[i], b);
        p.setPen(QPen(liveColor_, liveWidth_, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        return;
    }
    QPointF prev = a;
    const double r0 = factor(prs_[qMax(0, i - 1)]), r1 = factor(prs_[i]);
    for (int k = 1; k <= 4; ++k) {
        const double t = k / 4.0, u = 1 - t;
        const QPointF q = a * (u * u) + pts_[i] * (2 * u * t) + b * (t * t);
        p.setPen(QPen(liveColor_, liveWidth_ * (r0 + (r1 - r0) * t), Qt::SolidLine, Qt::RoundCap));
        p.drawLine(prev, q);
        prev = q;
    }
}

void Canvas::strokeAdd(QPointF w, double pr) {
    if (pts_.isEmpty()) return;
    w = onEdge(w, edge_);
    if (mods_ & Qt::ShiftModifier && !liveErase_) {  // a straight line
        pts_ = {pts_[0], w};
        if (!prs_.isEmpty()) prs_ = {prs_[0], prs_[0]};
        live_.fill(Qt::transparent);
        if (opt.brush != StrokeItem::Round && tool_ == Tool::Pen) {
            QPainter p(&live_);
            p.setRenderHint(QPainter::Antialiasing);
            p.setWorldTransform(view());
            along_ = 0;
            StrokeItem::stamp(p, opt.brush, pts_, prs_, liveWidth_, liveColor_, 0, &along_);
        }
        const QRect before = tailDirty_;
        const double pad = liveWidth_ * (opt.brush == StrokeItem::Round ? .5 : 1.1) + 2 / z_;
        tailDirty_ = physRect(pts_.boundingRect().adjusted(-pad, -pad, pad, pad));
        smoothPos_ = w;
        compose(before | tailDirty_);
        updatePhys(before | tailDirty_);
        return;
    }
    const double follow = liveErase_ ? 1 : 1 - opt.smoothing / 100.0 * .88;
    smoothPos_ += (w - smoothPos_) * follow;
    smoothPr_ += (pr - smoothPr_) * .5;
    const QPointF d = smoothPos_ - pts_.last();
    if (std::hypot(d.x(), d.y()) * z_ < .8) return;
    pts_ << smoothPos_;
    if (!prs_.isEmpty()) prs_ << float(smoothPr_);
    if (tool_ == Tool::Pen && !liveErase_) holdTimer_.start();
    const bool stamped = !liveErase_ && tool_ == Tool::Pen && opt.brush != StrokeItem::Round;
    if (stamped) {
        QPainter p(&live_);
        p.setRenderHint(QPainter::Antialiasing);
        p.setWorldTransform(view());
        StrokeItem::stamp(p, opt.brush, pts_, prs_, liveWidth_, liveColor_, int(pts_.size()) - 1, &along_);
    }
    QRectF area(pts_.last(), pts_.last());
    const int n = int(pts_.size());
    if (n >= 3 && !stamped) {
        QPainter p(&live_);
        p.setRenderHint(QPainter::Antialiasing);
        p.setWorldTransform(view());
        paintSegment(p, n - 2);
    }
    for (int k = qMax(0, n - 3); k < n; ++k) area |= QRectF(pts_[k], QSizeF(1e-6, 1e-6));
    const double pad = liveWidth_ * (stamped ? 1.1 : .5) + 3 / z_;
    const QRect r = physRect(area.adjusted(-pad, -pad, pad, pad));
    const QRect dirty = r | tailDirty_;
    tailDirty_ = r;
    compose(dirty);
    updatePhys(dirty);
    // the brush outline
    const int br = int(liveWidth_ * zoom() / 2) + 4;
    update(QRectF(last_, QSizeF(1, 1)).adjusted(-br, -br, br, br).toAlignedRect());
    update(QRectF(hover_, QSizeF(1, 1)).adjusted(-br, -br, br, br).toAlignedRect());
}

void Canvas::strokeEnd() {
    // smoothing lags behind; finish where the pointer is
    const QPointF end = toWorld(hover_);
    if (!pts_.isEmpty() && pts_.size() > 1 && std::hypot((end - pts_.last()).x(), (end - pts_.last()).y()) * z_ > .8) {
        pts_ << end;
        if (!prs_.isEmpty()) prs_ << prs_.last();
    }
    if (edge_)  // the smoothing has left it
        for (auto& p : pts_) p = onEdge(p, edge_);
    const QPolygonF pts = pts_;
    const QVector<float> prs = prs_;
    const int layer = liveLayer_;
    pts_.clear();
    prs_.clear();
    liveLayer_ = 0;
    live_ = {};
    if (pts.isEmpty()) return;
    holdTimer_.stop();
    if (maskEdit_) {  // black hides, white shows
        auto s = StrokeItem::make(pts, prs, liveErase_ ? Qt::white : Qt::black, liveWidth_);
        s->opacity = liveErase_ ? 1 : liveOpacity_;
        if (tool_ == Tool::Pen) s->brush = opt.brush;
        if (Node* m = board_->edit(maskEdit_)) {
            m->mask.append(s);
            board_->commit("Paint mask");
        }
        return;
    }
    if (!liveErase_) {
        if (tool_ == Tool::Pen && opt.tidy && pts.size() > 5) {
            if (auto neat = recognise(pts)) {
                auto shape = std::static_pointer_cast<ShapeItem>(neat);
                shape->stroke = liveColor_;
                shape->width = liveWidth_;
                shape->opacity = liveOpacity_;
                board_->addItem(layer, shape);
                board_->commit("Shape");
                return;
            }
        }
        auto s = StrokeItem::make(pts, prs, liveColor_, liveWidth_);
        s->opacity = liveOpacity_;
        s->highlighter = tool_ == Tool::Highlighter;
        if (tool_ == Tool::Pen) s->brush = opt.brush;
        if (const Node* n = board_->node(layer)) s->atop = n->alphaLock;
        board_->addItem(layer, s);
        board_->commit(s->highlighter ? "Highlight" : "Draw");
        if (!s->highlighter) emit strokeDrawn(s->id);
        return;
    }
    // cut the eraser's path out of everything it crossed on this layer
    const Node* n = board_->node(layer);
    if (!n) return;
    const double r = liveWidth_ / 2;
    const QRectF area = pts.boundingRect().adjusted(-r, -r, r, r);
    QVector<ItemPtr> next;
    bool any = false;
    for (auto& it : n->items) {
        if (!area.intersects(it->bounds())) {
            next << it;
            continue;
        }
        auto c = it->clone();
        c->addErase(pts, liveWidth_);
        any = true;
        if (!c->erasedAway()) next << c;
    }
    if (any) {
        board_->edit(layer)->items = next;
        board_->commit("Erase");
    } else {
        compose(all());
    }
}

void Canvas::eraseObjectsAt(QPointF a, QPointF b) {
    const double len = std::hypot((b - a).x(), (b - a).y());
    const int steps = qMax(1, int(len * zoom() / 4));
    QVector<int> gone;
    for (int i = 0; i <= steps; ++i) {
        const QPointF p = a + (b - a) * (double(i) / steps);
        const auto hit = board_->topItemAt(p, opt.eraserSize / 4, board_->active());
        if (hit && !gone.contains(hit.item->id)) gone << hit.item->id;
    }
    if (gone.isEmpty()) return;
    erasedAny_ = true;
    board_->removeItems(gone);
    board_->touch();
}

void Canvas::setPreview(const std::shared_ptr<Item>& it) {
    QRect dirty;
    if (preview_) dirty |= physRect(preview_->bounds());
    preview_ = it;
    if (preview_) dirty |= physRect(preview_->bounds());
    compose(dirty);
    updatePhys(dirty);
}

std::shared_ptr<ShapeItem> Canvas::shapeFor(QPointF a, QPointF b, Qt::KeyboardModifiers m) const {
    auto s = std::make_shared<ShapeItem>();
    s->type = opt.shape;
    s->stroke = opt.color;
    s->fill = opt.fill;
    s->width = opt.shapeWidth;
    s->dashed = opt.dashed;
    s->grad = opt.grad;
    s->fill2 = opt.fill2;
    s->gradAngle = opt.gradAngle;
    if (const Node* n = board_->node(liveLayer_)) s->atop = n->alphaLock;
    if (s->isLine()) {
        s->grad = 0;
        s->headA = opt.headA;
        s->headB = opt.headB;
        s->route = opt.route;
        if (opt.attach && !(m & Qt::AltModifier)) {
            s->fromId = attachAt(pressWorld_, 0, &s->fromAt);
            s->toId = attachAt(b, 0, &s->toAt);
            if (s->toId && s->toId == s->fromId) s->toId = 0;
            int side = 0;
            const auto f = board_->find(s->fromId), t = board_->find(s->toId);
            if (f) {
                a = board_->attachPoint(*f.item, s->fromAt, t ? t.item->c : b, s->route, &side);
                s->sideA = side;
            }
            if (t) {
                b = board_->attachPoint(*t.item, s->toAt, f ? f.item->c : a, s->route, &side);
                s->sideB = side;
            }
            const_cast<Canvas*>(this)->attachTo_ = s->toId;
        }
        if (m & Qt::ShiftModifier && !s->toId) {
            const QPointF d = b - a;
            const double ang = std::round(angleOf(d) / 15) * 15 * M_PI / 180, len = std::hypot(d.x(), d.y());
            b = a + QPointF(std::cos(ang), std::sin(ang)) * len;
        }
        s->setEnds(a, b);
        return s;
    }
    QPointF d = b - a;
    if (m & Qt::ShiftModifier) {
        const double k = qMax(qAbs(d.x()), qAbs(d.y()));
        d = QPointF(d.x() < 0 ? -k : k, d.y() < 0 ? -k : k);
    }
    QRectF r = QRectF(a, a + d).normalized();
    if (m & Qt::AltModifier) r = QRectF(a - d, a + d).normalized();  // from the middle
    s->c = r.center();
    s->w = r.width();
    s->h = r.height();
    return s;
}

// ---------------------------------------------------------------- selection
QTransform Canvas::Frame::matrix() const {
    QTransform t;
    t.translate(c.x(), c.y());
    t.rotate(rot);
    return t;
}

QVector<ItemPtr> Canvas::selectedItems() const {
    QVector<ItemPtr> out;
    for (int id : sel_)
        if (const auto r = board_->find(id)) out << r.item;
    return out;
}

void Canvas::select(const QVector<int>& ids) {
    if (ids == sel_) return;
    sel_ = ids;
    update();
    emit selectionChanged();
    emit formatChanged();
}

void Canvas::selectAll() {
    if (edit_.id) {
        edit_.cur.select(QTextCursor::Document);
        update();
        return;
    }
    if (tool_ != Tool::Select) setTool(Tool::Select);
    select(board_->itemsIn(board_->contentBounds().adjusted(-1, -1, 1, 1), opt.autoSelect ? 0 : board_->active()));
}

Canvas::Frame Canvas::frame() const {
    Frame f;
    const auto items = selectedItems();
    if (items.isEmpty()) return f;
    f.valid = true;
    if (items.size() == 1) {
        const ItemPtr& it = items[0];
        f.c = it->c;
        f.w = it->w;
        f.h = it->h;
        f.rot = it->rot;
        f.line = it->kind() == Item::Shape && std::static_pointer_cast<const ShapeItem>(it)->isLine();
        return f;
    }
    QRectF b;
    for (auto& it : items) b |= it->outline().boundingRect().adjusted(-.01, -.01, .01, .01);
    f.c = b.center();
    f.w = b.width();
    f.h = b.height();
    f.uniform = true;
    return f;
}

QPointF Canvas::handlePos(const Frame& f, int h) const {
    if (f.line) {
        const auto s = std::static_pointer_cast<const ShapeItem>(selectedItems().first());
        return toWidget(h == 10 ? s->worldA() : h == 11 ? s->worldB() : s->matrix().map(s->middle()));
    }
    static const double hx[] = {-1, 0, 1, 1, 1, 0, -1, -1}, hy[] = {-1, -1, -1, 0, 1, 1, 1, 0};
    const double pad = 5 / zoom();
    const QTransform m = f.matrix();
    if (h == 8) return toWidget(m.map(QPointF(0, -f.h / 2 - pad - 24 / zoom())));
    return toWidget(m.map(QPointF(hx[h] * (f.w / 2 + pad), hy[h] * (f.h / 2 + pad))));
}

int Canvas::handleAt(QPointF p) const {
    if (tool_ != Tool::Select || edit_.id) return -1;
    const Frame f = frame();
    if (!f.valid) return -1;
    auto near = [&](int h, double r) {
        const QPointF d = handlePos(f, h) - p;
        return std::hypot(d.x(), d.y()) <= r;
    };
    if (f.line) {
        if (near(10, 9)) return 10;
        if (near(11, 9)) return 11;
        const auto s = std::static_pointer_cast<const ShapeItem>(selectedItems().first());
        return s->route != ShapeItem::Straight && near(12, 9) ? 12 : -1;
    }
    if (near(8, 9)) return 8;
    for (int h : {0, 2, 4, 6})
        if (near(h, 8)) return h;
    if (!f.uniform)
        for (int h : {1, 3, 5, 7}) {
            const double side = (h == 1 || h == 5 ? f.w : f.h) * zoom();
            if (side > 26 && near(h, 7)) return h;
        }
    return -1;
}

void Canvas::beginMove(QPointF w) {
    drag_ = Move;
    pressWorld_ = w;
    orig_ = selectedItems();
    // a frame takes along what is in it
    QSet<int> have;
    for (auto& it : std::as_const(orig_)) have.insert(it->id);
    for (int i = 0; i < orig_.size(); ++i)
        if (orig_[i]->kind() == Item::Frame)
            for (int id : board_->inFrame(orig_[i]->id))
                if (!have.contains(id)) {
                    have.insert(id);
                    orig_ << board_->find(id).item;
                }
    duplicated_ = false;
}

void Canvas::dragMove(QPointF w, Qt::KeyboardModifiers m) {
    if (m & Qt::AltModifier && !duplicated_) {  // leave the originals, drag copies
        duplicated_ = true;
        QVector<ItemPtr> copies;
        QVector<std::shared_ptr<Item>> made;
        QHash<int, int> linked;
        QVector<int> ids;
        for (auto& it : std::as_const(orig_)) {
            auto c = it->clone();
            c->id = Item::newId();
            linked.insert(it->id, c->id);
            made << c;
        }
        Item::relink(made, linked);
        int at = 0;
        for (auto& it : std::as_const(orig_)) {
            board_->replace(it);
            auto c = made[at++];
            const int layer = board_->find(it->id).layer;
            board_->addItem(layer, c);
            copies << c;
            ids << c->id;
        }
        orig_ = copies;
        sel_ = ids;
        emit selectionChanged();
    }
    QPointF d = w - pressWorld_;
    if (m & Qt::ShiftModifier) d = qAbs(d.x()) > qAbs(d.y()) ? QPointF(d.x(), 0) : QPointF(0, d.y());
    QRectF box;
    for (auto& it : std::as_const(orig_))
        if (it->kind() != Item::Shape || !std::static_pointer_cast<const ShapeItem>(it)->fromId) box |= it->outline().boundingRect();
    d += snapMove(box.translated(d), m);
    for (auto& it : std::as_const(orig_)) {
        auto c = it->clone();
        c->c += d;
        if (c->kind() == Item::Shape) {  // a line dragged by itself comes off what it was attached to
            auto s = std::static_pointer_cast<ShapeItem>(c);
            auto gone = [&](int id) {
                for (auto& o : std::as_const(orig_))
                    if (o->id == id) return false;
                return true;
            };
            if (s->fromId && gone(s->fromId)) s->fromId = 0;
            if (s->toId && gone(s->toId)) s->toId = 0;
        }
        board_->replace(c);
    }
    board_->touch();
}

void Canvas::dragResize(QPointF w, Qt::KeyboardModifiers m) {
    if (orig_.isEmpty()) return;
    if (drag_ == LineEnd) {
        auto s = std::static_pointer_cast<ShapeItem>(orig_[0]->clone());
        QPointF a = s->worldA(), b = s->worldB();
        QPointF& moving = handle_ == 10 ? a : b;
        const QPointF fixed = handle_ == 10 ? b : a;
        moving = w;
        if (m & Qt::ShiftModifier) {
            const QPointF d = w - fixed;
            const double ang = std::round(angleOf(d) / 15) * 15 * M_PI / 180, len = std::hypot(d.x(), d.y());
            moving = fixed + QPointF(std::cos(ang), std::sin(ang)) * len;
        }
        if (opt.attach && !(m & Qt::AltModifier)) {
            QPointF at;
            const int id = attachAt(w, s->id, &at);
            attachTo_ = id;
            (handle_ == 10 ? s->fromId : s->toId) = id;
            (handle_ == 10 ? s->fromAt : s->toAt) = at;
        } else {
            attachTo_ = 0;
            (handle_ == 10 ? s->fromId : s->toId) = 0;
        }
        if (!(handle_ == 10 ? s->fromId : s->toId)) {
            if (!(m & Qt::ShiftModifier)) moving = snapPoint(w, m);
            (handle_ == 10 ? s->sideA : s->sideB) = 0;
        }
        s->setEnds(a, b);
        s->erase.clear();
        board_->replace(s);
        board_->touch();
        return;
    }
    static const int hx[] = {-1, 0, 1, 1, 1, 0, -1, -1}, hy[] = {-1, -1, -1, 0, 1, 1, 1, 0};
    const int x = hx[handle_], y = hy[handle_];
    const Frame& f = origFrame_;
    const QTransform m0 = f.matrix();
    const QPointF p = m0.inverted().map(qFuzzyIsNull(f.rot) ? snapPoint(w - QPointF(x, y) * (5 / zoom()), m) + QPointF(x, y) * (5 / zoom()) : w) + QPointF(-x, -y) * (5 / zoom());
    const QPointF anchor(-x * f.w / 2, -y * f.h / 2);  // the opposite corner stays where it is
    const double least = 4 / zoom();
    double nw = x ? qMax(least, (p.x() - anchor.x()) * x) : f.w;
    double nh = y ? qMax(least, (p.y() - anchor.y()) * y) : f.h;
    double sx = f.w > 1e-6 ? nw / f.w : 1, sy = f.h > 1e-6 ? nh / f.h : 1;
    const Item::Kind kind = orig_[0]->kind();
    const bool corner = x && y;
    bool keep = corner && (f.uniform || kind == Item::Image || kind == Item::Text);
    if (corner && m & Qt::ShiftModifier) keep = f.uniform || kind == Item::Text || !keep;
    if (keep) sx = sy = f.w < 1e-6 ? sy : f.h < 1e-6 ? sx : (sx + sy) / 2;

    if (!f.uniform) {
        auto c = orig_[0]->clone();
        if (kind == Item::Text && !corner) {
            auto t = std::static_pointer_cast<TextItem>(c);
            if (x) t->setBoxWidth(nw);
            else {
                t->minH = nh;
                t->layout();
            }
        } else {
            c->scaleBy(sx, sy);
        }
        // put the anchor back, with the size the item really has now
        const QPointF local = anchor + QPointF(x * c->w / 2, y * c->h / 2);
        c->c = m0.map(local);
        board_->replace(c);
    } else {
        const QPointF aw = m0.map(anchor);
        for (auto& it : std::as_const(orig_)) {
            auto c = it->clone();
            const QPointF tl = it->c;
            c->scaleBy(sx, sx);
            c->c = aw + (tl - aw) * sx;
            board_->replace(c);
        }
    }
    board_->touch();
}

void Canvas::dragRotate(QPointF w, Qt::KeyboardModifiers m) {
    const QPointF c = origFrame_.c;
    double turn = angleOf(w - c) - angleOf(pressWorld_ - c);
    if (m & Qt::ShiftModifier) turn = std::round((origFrame_.rot + turn) / 15) * 15 - origFrame_.rot;
    else if (std::fabs(std::remainder(origFrame_.rot + turn, 90)) < 2) turn = std::round((origFrame_.rot + turn) / 90) * 90 - origFrame_.rot;
    QTransform t;
    t.translate(c.x(), c.y());
    t.rotate(turn);
    t.translate(-c.x(), -c.y());
    for (auto& it : std::as_const(orig_)) {
        auto n = it->clone();
        n->c = t.map(it->c);
        n->rot = std::remainder(it->rot + turn, 360);
        board_->replace(n);
    }
    board_->touch();
}

void Canvas::paintSelection(QPainter& p) {
    if (sel_.isEmpty() || cropId_) return;
    const QColor acc = theme::t().accent;
    const auto items = selectedItems();
    const Frame f = frame();
    if (!f.valid) return;
    p.setBrush(Qt::NoBrush);
    if (items.size() > 1) {
        QColor soft = acc;
        soft.setAlpha(130);
        p.setPen(QPen(soft, 1));
        for (auto& it : items) {
            QPolygonF o;
            for (auto& q : it->outline()) o << toWidget(q);
            p.drawPolygon(o);
        }
    }
    auto knob = [&](QPointF q, bool round) {
        p.setPen(QPen(acc, 1.4));
        p.setBrush(QColor("#f4f4f6"));
        if (round) p.drawEllipse(q, 4.6, 4.6);
        else p.drawRoundedRect(QRectF(q.x() - 4, q.y() - 4, 8, 8), 1.6, 1.6);
    };
    if (f.line) {
        knob(handlePos(f, 10), true);
        knob(handlePos(f, 11), true);
        const auto s = std::static_pointer_cast<const ShapeItem>(items.first());
        if (s->route != ShapeItem::Straight) knob(handlePos(f, 12), false);
        return;
    }
    const double pad = 5 / zoom();
    QPolygonF box;
    const QTransform m = f.matrix();
    for (QPointF q : {QPointF(-1, -1), QPointF(1, -1), QPointF(1, 1), QPointF(-1, 1)})
        box << toWidget(m.map(QPointF(q.x() * (f.w / 2 + pad), q.y() * (f.h / 2 + pad))));
    p.setPen(QPen(acc, 1.2, edit_.id ? Qt::DashLine : Qt::SolidLine));
    p.drawPolygon(box);
    if (edit_.id || drag_ == Move) return;
    p.drawLine((box[0] + box[1]) / 2, handlePos(f, 8));
    knob(handlePos(f, 8), true);
    for (int h : {0, 2, 4, 6}) knob(handlePos(f, h), false);
    if (!f.uniform)
        for (int h : {1, 3, 5, 7}) {
            const double side = (h == 1 || h == 5 ? f.w : f.h) * zoom();
            if (side > 26) knob(handlePos(f, h), false);
        }
}

void Canvas::deleteSelection() {
    if (edit_.id) {
        edit_.cur.removeSelectedText();
        return textChanged();
    }
    if (sel_.isEmpty()) return;
    board_->removeItems(sel_);
    board_->commit("Delete");
}

void Canvas::duplicateSelection() {
    QVector<int> ids;
    QVector<std::shared_ptr<Item>> made;
    QHash<int, int> linked;
    for (auto& it : selectedItems()) {
        auto c = it->clone();
        c->id = Item::newId();
        c->c += QPointF(18, 18);
        linked.insert(it->id, c->id);
        made << c;
        ids << c->id;
    }
    Item::relink(made, linked);
    int at = 0;
    for (auto& it : selectedItems()) board_->addItem(board_->find(it->id).layer, made[at++]);
    if (ids.isEmpty()) return;
    sel_ = ids;
    board_->commit("Duplicate");
    emit selectionChanged();
}

QMimeData* Canvas::selectionMime() const {
    if (edit_.id) {
        if (!edit_.cur.hasSelection()) return nullptr;
        auto* md = new QMimeData;
        md->setText(edit_.cur.selection().toPlainText());
        md->setHtml(edit_.cur.selection().toHtml());
        return md;
    }
    const auto items = selectedItems();
    if (items.isEmpty()) return nullptr;
    QCborArray a;
    QRectF b;
    QStringList text;
    Node n;
    for (auto& it : items) {
        QCborMap m;
        it->write(m);
        a.append(m);
        b |= it->bounds();
        n.items << it;
        if (it->kind() == Item::Text) text << std::static_pointer_cast<const TextItem>(it)->doc()->toPlainText();
    }
    auto* md = new QMimeData;
    md->setData(MIME, QCborValue(a).toCbor());
    md->setImageData(board_->render({n}, b, qMin(2.0, 6000 / qMax(b.width(), b.height())), Qt::transparent));
    if (text.size() == items.size()) md->setText(text.join(QChar(10)));
    return md;
}

void Canvas::copySelection(bool cut) {
    QMimeData* md = selectionMime();
    if (!md) return;
    QApplication::clipboard()->setMimeData(md);
    pasteShift_ = 0;
    if (cut) deleteSelection();
}

void Canvas::paste() { pasteMime(QApplication::clipboard()->mimeData()); }

void Canvas::pasteMime(const QMimeData* md) {
    if (!md) return;
    if (edit_.id) {
        if (md->hasText()) {
            edit_.cur.insertText(md->text());
            textChanged();
        }
        return;
    }
    QString why;
    const int layer = board_->drawTarget(&why);
    if (!layer) return emit toast(why);
    if (md->hasFormat(MIME)) {
        QVector<std::shared_ptr<Item>> items;
        QRectF b;
        for (const auto& v : QCborValue::fromCbor(md->data(MIME)).toArray())
            if (auto it = Item::fromCbor(v.toMap())) {
                items << it;
                b |= it->bounds();
            }
        if (items.isEmpty()) return;
        QHash<int, int> linked;
        for (auto& it : items) linked.insert(it->fileId, it->id);
        Item::relink(items, linked);
        // next to the original when it is in view, otherwise in the middle of the view
        const QRectF seen(toWorld(QPointF(0, 0)), toWorld(QPointF(width(), height())));
        pasteShift_ += 18;
        const QPointF d = seen.contains(b.center()) ? QPointF(pasteShift_, pasteShift_) : center() - b.center();
        QVector<int> ids;
        for (auto& it : items) {
            it->c += d;
            board_->addItem(layer, it);
            ids << it->id;
        }
        if (tool_ != Tool::Select) setTool(Tool::Select);
        board_->commit("Paste");
        select(ids);
        QRectF all;
        for (auto& it : items) all |= it->bounds();
        pulse(all);
        return;
    }
    if (md->hasUrls()) {
        bool any = false;
        for (auto& u : md->urls())
            if (u.isLocalFile() && isImageFile(u.toLocalFile())) {
                insertImageFile(u.toLocalFile(), center());
                any = true;
            }
        if (any) return;
    }
    if (md->hasImage()) return insertImage(qvariant_cast<QImage>(md->imageData()), center());
    if (md->hasText() && !md->text().trimmed().isEmpty()) {
        auto t = std::make_shared<TextItem>();
        t->family = opt.font;
        t->size = opt.fontSize;
        t->color = opt.color;
        t->fill = opt.textFill;
        auto doc = t->copyDoc();
        doc->setPlainText(md->text());
        t->setDoc(doc);
        TextItem::applyWidth(doc.get(), 0);
        if (doc->textWidth() > 700) {
            t->boxW = 700;
            TextItem::applyWidth(doc.get(), 700);
        }
        t->layout();
        t->c = center();
        board_->addItem(layer, t);
        if (tool_ != Tool::Select) setTool(Tool::Select);
        board_->commit("Paste");
        select({t->id});
    }
}

void Canvas::reorder(int how) {
    if (sel_.isEmpty()) return;
    board_->reorder(sel_, how);
    board_->commit("Arrange");
}

void Canvas::nudge(QPointF d) {
    const auto items = edited([&](Item& i) { i.c += d; });
    if (!items.isEmpty()) board_->commit("Move", "nudge");
}

QVector<ItemPtr> Canvas::edited(const std::function<void(Item&)>& f) {
    QVector<ItemPtr> out;
    for (auto& it : selectedItems()) {
        auto c = it->clone();
        f(*c);
        board_->replace(c);
        out << c;
    }
    return out;
}

void Canvas::insertImage(const QImage& src, QPointF at) {
    if (src.isNull()) return;
    QString why;
    const int layer = board_->drawTarget(&why);
    if (!layer) return emit toast(why);
    auto it = std::make_shared<ImageItem>();
    QImage img = src;
    if (qMax(img.width(), img.height()) > 8000) img = img.scaled(8000, 8000, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    it->img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    // at most most of the view
    const double room = qMin(1.0, qMin(width() * .8 / zoom() / img.width(), height() * .8 / zoom() / img.height()));
    it->w = img.width() * room;
    it->h = img.height() * room;
    it->c = at;
    board_->addItem(layer, it);
    if (tool_ != Tool::Select) setTool(Tool::Select);
    board_->commit("Image");
    select({it->id});
    pulse(it->bounds());
}

void Canvas::insertImageFile(const QString& path, QPointF at) {
    QImageReader r(path);
    r.setAutoTransform(true);
    QImageReader::setAllocationLimit(1024);
    const QImage img = r.read();
    if (img.isNull()) return emit toast(QString("Couldn't open %1: %2").arg(QFileInfo(path).fileName(), r.errorString()));
    insertImage(img, at);
}

void Canvas::dragEnterEvent(QDragEnterEvent* e) {
    const QMimeData* md = e->mimeData();
    bool ok = md->hasImage();
    for (auto& u : md->urls()) ok = ok || (u.isLocalFile() && isImageFile(u.toLocalFile()));
    if (ok) e->acceptProposedAction();
    else e->ignore();  // other files open in tabs
}

void Canvas::dropEvent(QDropEvent* e) {
    const QPointF at = toWorld(e->position());
    for (auto& u : e->mimeData()->urls())
        if (u.isLocalFile() && u.toLocalFile().endsWith(".pdf", Qt::CaseInsensitive)) {
            e->acceptProposedAction();
            emit pdfDropped(u.toLocalFile());
            return;
        }
    bool any = false;
    QPointF d;
    for (auto& u : e->mimeData()->urls())
        if (u.isLocalFile() && isImageFile(u.toLocalFile())) {
            insertImageFile(u.toLocalFile(), at + d);
            d += QPointF(24, 24);
            any = true;
        }
    if (!any && e->mimeData()->hasImage()) insertImage(qvariant_cast<QImage>(e->mimeData()->imageData()), at);
    e->acceptProposedAction();
}

void Canvas::contextMenuEvent(QContextMenuEvent* e) {
    if (rulerHit(toWorld(e->pos()))) return rulerMenu(e->globalPos());
    if (edit_.id) return;
    if (e->reason() == QContextMenuEvent::Mouse && tool_ == Tool::Select) {
        const auto hit = board_->topItemAt(toWorld(e->pos()), 4 / zoom());
        if (hit && !sel_.contains(hit.item->id)) select({hit.item->id});
    }
    QMenu m(this);
    const bool has = !sel_.isEmpty();
    m.addAction("Cut", this, [this] { copySelection(true); })->setEnabled(has);
    m.addAction("Copy", this, [this] { copySelection(false); })->setEnabled(has);
    m.addAction("Paste", this, &Canvas::paste);
    m.addAction("Duplicate", this, &Canvas::duplicateSelection)->setEnabled(has);
    m.addAction("Delete", this, &Canvas::deleteSelection)->setEnabled(has);
    m.addSeparator();
    QMenu* lm = m.addMenu("Move to layer");
    lm->setEnabled(has);
    std::function<void(const QVector<Node>&)> go = [&](const QVector<Node>& v) {
        for (auto n = v.crbegin(); n != v.crend(); ++n) {
            if (n->group) {
                go(n->children);
                continue;
            }
            const int id = n->id;
            auto* a = lm->addAction(n->name, this, [this, id] {
                board_->moveToLayer(sel_, id);
                board_->setActive(id);
                board_->commit("Move to layer");
            });
            a->setEnabled(!board_->isLocked(id) && board_->isShown(id));
        }
    };
    go(board_->root());
    if (mathMenu) mathMenu(&m);
    if (has) {
        fillArrangeMenu(m.addMenu("Arrange"));
        if (canFilter()) {
            if (sel_.size() == 1) m.addAction("Crop", this, [this] { startCrop(sel_[0]); });
            fillFilterMenu(m.addMenu("Filter"));
        }
        m.addSeparator();
    }
    m.addAction("Select all", this, &Canvas::selectAll);
    m.exec(e->globalPos());
}

// ---------------------------------------------------------------- formatting
void Canvas::applyColor(const QColor& c) {
    if (edit_.id) {
        QTextCharFormat f;
        f.setForeground(c);
        return applyFormat(f);
    }
    if (sel_.isEmpty()) return;
    edited([&](Item& i) {
        if (i.kind() == Item::Stroke) static_cast<StrokeItem&>(i).color = c;
        else if (i.kind() == Item::Shape) static_cast<ShapeItem&>(i).stroke = c;
        else if (i.kind() == Item::Text) {
            auto& t = static_cast<TextItem&>(i);
            t.color = c;
            auto d = t.copyDoc();
            QTextCursor cur(d.get());
            cur.select(QTextCursor::Document);
            QTextCharFormat f;
            f.setForeground(c);
            cur.mergeCharFormat(f);
            t.setDoc(d);
        }
    });
    board_->commit("Colour", "color");
}

void Canvas::applyFill(const QColor& c) {
    const QVector<int> keep = sel_;
    if (edit_.id) sel_ = {edit_.id};
    if (!sel_.isEmpty()) {
        edited([&](Item& i) {
            if (i.kind() == Item::Shape) static_cast<ShapeItem&>(i).fill = c;
            else if (i.kind() == Item::Text) {
                auto& t = static_cast<TextItem&>(i);
                t.fill = c;
                t.layout();
            }
        });
        if (edit_.id) {
            edit_.changed = true;
            board_->touch();
        } else {
            board_->commit("Fill", "fill");
        }
    }
    sel_ = keep;
}

void Canvas::applyWidth(double w) {
    if (sel_.isEmpty() || edit_.id) return;
    edited([&](Item& i) {
        if (i.kind() == Item::Stroke) {
            static_cast<StrokeItem&>(i).setWidth(w);
        } else if (i.kind() == Item::Shape) {
            static_cast<ShapeItem&>(i).width = w;
        }
    });
    board_->commit("Width", "width");
}

void Canvas::applyDash(bool on) {
    if (sel_.isEmpty() || edit_.id) return;
    edited([&](Item& i) {
        if (i.kind() == Item::Shape) static_cast<ShapeItem&>(i).dashed = on;
    });
    board_->commit("Dashes", "dash");
}

QTextCharFormat Canvas::currentFormat() const {
    if (edit_.id) return edit_.cur.charFormat();
    for (auto& it : selectedItems())
        if (it->kind() == Item::Text) {
            QTextCursor c(std::static_pointer_cast<const TextItem>(it)->doc());
            c.movePosition(QTextCursor::NextCharacter);
            return c.charFormat();
        }
    return {};
}

Qt::Alignment Canvas::currentAlignment() const {
    if (edit_.id) return edit_.cur.blockFormat().alignment();
    for (auto& it : selectedItems())
        if (it->kind() == Item::Text)
            return QTextCursor(std::static_pointer_cast<const TextItem>(it)->doc()).blockFormat().alignment();
    return Qt::AlignLeft;
}

void Canvas::applyFormat(const QTextCharFormat& f) {
    if (edit_.id) {
        edit_.cur.mergeCharFormat(f);
        return textChanged();
    }
    bool any = false;
    edited([&](Item& i) {
        if (i.kind() != Item::Text) return;
        any = true;
        auto& t = static_cast<TextItem&>(i);
        auto d = t.copyDoc();
        QTextCursor cur(d.get());
        cur.select(QTextCursor::Document);
        cur.mergeCharFormat(f);
        TextItem::applyWidth(d.get(), t.boxW);
        t.setDoc(d);
        t.layout();
    });
    if (any) board_->commit("Text style", "format");
    emit formatChanged();
}

void Canvas::applyAlignment(Qt::Alignment a) {
    QTextBlockFormat f;
    f.setAlignment(a);
    if (edit_.id) {
        edit_.cur.mergeBlockFormat(f);
        return textChanged();
    }
    bool any = false;
    edited([&](Item& i) {
        if (i.kind() != Item::Text) return;
        any = true;
        auto& t = static_cast<TextItem&>(i);
        auto d = t.copyDoc();
        QTextCursor cur(d.get());
        cur.select(QTextCursor::Document);
        cur.mergeBlockFormat(f);
        TextItem::applyWidth(d.get(), t.boxW);
        t.setDoc(d);
    });
    if (any) board_->commit("Align", "align");
    emit formatChanged();
}

void Canvas::toggleBullets() {
    auto toggle = [](QTextCursor c) {
        if (QTextList* l = c.currentList()) {
            c.beginEditBlock();
            QTextBlock b = c.document()->findBlock(c.selectionStart());
            const int end = c.selectionEnd();
            while (b.isValid() && b.position() <= end) {
                if (b.textList() == l || b.textList()) {
                    QTextBlockFormat bf = b.blockFormat();
                    bf.setObjectIndex(-1);
                    bf.setIndent(0);
                    QTextCursor(b).setBlockFormat(bf);
                }
                b = b.next();
            }
            c.endEditBlock();
        } else {
            c.createList(QTextListFormat::ListDisc);
        }
    };
    if (edit_.id) {
        toggle(edit_.cur);
        return textChanged();
    }
    bool any = false;
    edited([&](Item& i) {
        if (i.kind() != Item::Text) return;
        any = true;
        auto& t = static_cast<TextItem&>(i);
        auto d = t.copyDoc();
        QTextCursor cur(d.get());
        cur.select(QTextCursor::Document);
        toggle(cur);
        TextItem::applyWidth(d.get(), t.boxW);
        t.setDoc(d);
        t.layout();
    });
    if (any) board_->commit("Bullets");
}

// ---------------------------------------------------------------- text
std::shared_ptr<const TextItem> Canvas::editItem() const {
    const auto r = board_->find(edit_.id);
    return r && r.item->kind() == Item::Text ? std::static_pointer_cast<const TextItem>(r.item) : nullptr;
}

void Canvas::newText(QPointF a, QPointF b, bool sticky) {
    QString why;
    if (!board_->drawTarget(&why)) return emit toast(why);
    const int layer = opt.textOnNewLayer ? board_->addLayer(sticky ? "Note" : "Text") : board_->drawTarget(&why);
    auto t = std::make_shared<TextItem>();
    t->family = opt.font;
    t->size = opt.fontSize;
    t->sticky = sticky;
    if (sticky) {
        t->fill = opt.stickyColor;
        t->color = QColor("#1d1d20");
    } else {
        t->color = opt.color;
        t->fill = opt.textFill;
    }
    const QSizeF drawn(qAbs(b.x() - a.x()), qAbs(b.y() - a.y()));
    const bool box = drawn.width() * zoom() > 12;
    if (sticky) {
        const double side = box ? drawn.width() : 200;
        t->boxW = qMax(30.0, side - 2 * t->margin());
        t->minH = box ? qMax(40.0, drawn.height()) : 200;
    } else if (box) {
        t->boxW = qMax(20.0, drawn.width() - 2 * t->margin());
        t->minH = drawn.height() * zoom() > 12 ? drawn.height() : 0;
    }
    t->layout();
    // a click puts the text line where the pointer is
    t->setTopLeft(box || sticky ? QPointF(qMin(a.x(), b.x()), qMin(a.y(), b.y()))
                                : a - QPointF(t->margin(), t->margin() + t->size * .66));
    if (sticky && !box) t->c = a;
    board_->addItem(layer, t);
    board_->touch();
    if (tool_ != Tool::Select) {
        tool_ = Tool::Select;
        emit toolChanged(tool_);
    }
    beginText(t->id, true, a);
}

void Canvas::beginText(int id, bool isNew, QPointF at) {
    const auto r = board_->find(id);
    if (!r || r.item->kind() != Item::Text) return;
    const auto t = std::static_pointer_cast<const TextItem>(r.item);
    cancelDrag();
    edit_ = TextEdit();
    edit_.id = id;
    edit_.isNew = isNew;
    edit_.doc = t->copyDoc();
    edit_.doc->setUndoRedoEnabled(true);
    edit_.before = {r.item};
    edit_.cur = QTextCursor(edit_.doc.get());
    if (isNew) {
        QTextCharFormat f;
        f.setForeground(t->color);
        f.setFontFamilies({t->family});
        f.setProperty(QTextFormat::FontPixelSize, qRound(t->size));
        edit_.cur.mergeCharFormat(f);
        edit_.cur.mergeBlockCharFormat(f);
    } else {
        edit_.cur.setPosition(docPosAt(at));
    }
    sel_ = {id};
    caretOn_ = true;
    blinkTimer_.start();
    setFocus();
    updateCursor();
    update();
    emit selectionChanged();
    emit formatChanged();
}

void Canvas::textChanged() {
    const auto t = editItem();
    if (!t) return;
    auto c = std::static_pointer_cast<TextItem>(t->clone());
    TextItem::applyWidth(edit_.doc.get(), c->boxW);
    std::shared_ptr<QTextDocument> d(edit_.doc->clone());
    d->setUndoRedoEnabled(false);
    d->setUseDesignMetrics(true);
    d->setDocumentMargin(0);
    d->setDefaultFont(edit_.doc->defaultFont());
    TextItem::applyWidth(d.get(), c->boxW);
    c->setDoc(d);
    c->layout();
    edit_.changed = true;
    caretOn_ = true;
    blinkTimer_.start();
    board_->replace(c);
    board_->touch();
    emit formatChanged();
}

std::shared_ptr<const TextItem> Canvas::currentText() const {
    if (edit_.id) return editItem();
    if (sel_.size() != 1 || tool_ != Tool::Select) return nullptr;
    const auto r = board_->find(sel_[0]);
    return r && r.item->kind() == Item::Text ? std::static_pointer_cast<const TextItem>(r.item) : nullptr;
}

int Canvas::textLine() const { return edit_.id ? edit_.cur.blockNumber() : -1; }

bool Canvas::atLineEnd() const { return edit_.id && !edit_.cur.hasSelection() && edit_.cur.block().text().mid(edit_.cur.positionInBlock()).trimmed().isEmpty(); }

void Canvas::addToText(int id, int line, const QString& s) {
    const auto write = [&](QTextDocument* d) {
        const QTextBlock b = d->findBlockByNumber(qBound(0, line, d->blockCount() - 1));
        QTextCursor c(b);
        c.movePosition(QTextCursor::EndOfBlock);
        c.insertText(s);
        return c;
    };
    if (edit_.id == id) {
        const QTextCursor c = write(edit_.doc.get());
        edit_.cur.setPosition(c.position());
        return textChanged();
    }
    const auto r = board_->find(id);
    if (!r || r.item->kind() != Item::Text) return;
    if (board_->isLocked(r.layer)) return emit toast(tx("That layer is locked."));
    auto t = std::static_pointer_cast<TextItem>(r.item->clone());
    auto d = t->copyDoc();
    write(d.get());
    TextItem::applyWidth(d.get(), t->boxW);
    t->setDoc(d);
    t->layout();
    board_->replace(t);
    board_->commit("Answer");
    emit selectionChanged();
}

void Canvas::insertPicture(const QImage& img, QSizeF size, QPointF topLeft, const QString& label) {
    if (img.isNull()) return;
    if (edit_.id) finishText();
    QString why;
    const int layer = board_->drawTarget(&why);
    if (!layer) return emit toast(why);
    auto it = std::make_shared<ImageItem>();
    it->img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    it->w = size.width();
    it->h = size.height();
    it->c = topLeft + QPointF(size.width(), size.height()) / 2;
    board_->addItem(layer, it);
    if (tool_ != Tool::Select) setTool(Tool::Select);
    board_->commit(label);
    select({it->id});
    if (!QRectF(toWorld(QPointF(0, 0)), toWorld(QPointF(width(), height()))).contains(it->bounds())) setView(zoom(), it->bounds().center(), true);
    pulse(it->bounds());
}

void Canvas::finishText() {
    if (!edit_.id) return;
    const TextEdit e = edit_;
    const auto t = editItem();
    edit_ = TextEdit();
    blinkTimer_.stop();
    if (t) {
        const bool empty = t->doc()->toPlainText().trimmed().isEmpty() && !t->sticky;
        if (empty) {
            board_->removeItems({e.id});
            sel_.clear();
            if (e.isNew) board_->touch();
            else board_->commit("Delete text");
        } else if (e.isNew || e.changed) {
            board_->commit(e.isNew ? "Text" : "Edit text");
        }
    }
    updateCursor();
    update();
    emit selectionChanged();
    emit formatChanged();
}

void Canvas::textUndo(bool redo) {
    if (!edit_.id) return;
    if (redo) edit_.doc->redo(&edit_.cur);
    else edit_.doc->undo(&edit_.cur);
    textChanged();
}

int Canvas::docPosAt(QPointF world) const {
    const auto t = editItem();
    if (!t || !edit_.doc) return 0;
    const QPointF p = t->docToWorld().inverted().map(world);
    return qMax(0, edit_.doc->documentLayout()->hitTest(p, Qt::FuzzyHit));
}

QRectF Canvas::caretRect() const {
    const QTextBlock b = edit_.cur.block();
    const QTextLayout* l = b.layout();
    const int pos = edit_.cur.positionInBlock();
    const QTextLine line = l->lineForTextPosition(pos);
    if (!line.isValid()) return QRectF(l->position(), QSizeF(1, edit_.doc->defaultFont().pixelSize() * 1.3));
    return QRectF(l->position() + QPointF(line.cursorToX(pos), line.y()), QSizeF(1, line.height()));
}

void Canvas::paintTextEdit(QPainter& p) {
    const auto t = editItem();
    if (!t) return;
    const double d = devicePixelRatioF();
    p.save();
    p.setWorldTransform(t->docToWorld() * view() * QTransform::fromScale(1 / d, 1 / d), true);
    if (edit_.cur.hasSelection()) {
        QColor sel = theme::t().accent;
        sel.setAlpha(90);
        const int a = edit_.cur.selectionStart(), z = edit_.cur.selectionEnd();
        for (QTextBlock b = edit_.doc->findBlock(a); b.isValid() && b.position() <= z; b = b.next()) {
            const QTextLayout* l = b.layout();
            for (int i = 0; i < l->lineCount(); ++i) {
                const QTextLine line = l->lineAt(i);
                const int s = qMax(a - b.position(), line.textStart());
                const int e = qMin(z - b.position(), line.textStart() + line.textLength());
                if (s > e || (s == e && z - b.position() <= line.textStart() + line.textLength())) continue;
                const double x0 = line.cursorToX(s);
                double x1 = line.cursorToX(e);
                if (z - b.position() > line.textStart() + line.textLength()) x1 += line.height() * .25;  // the line break
                p.fillRect(QRectF(l->position() + QPointF(x0, line.y()), QSizeF(x1 - x0, line.height())), sel);
            }
        }
    }
    if (caretOn_ && hasFocus()) {
        QRectF c = caretRect();
        c.setWidth((access::opt().caret - .4) / (t->scale * zoom()));
        QColor col = edit_.cur.charFormat().foreground().style() == Qt::NoBrush ? t->color : edit_.cur.charFormat().foreground().color();
        p.fillRect(c, col);
    }
    p.restore();
}

void Canvas::blink() {
    caretOn_ = !caretOn_;
    if (const auto t = editItem()) updatePhys(physRect(t->bounds()).adjusted(-4, -4, 4, 4));
}

bool Canvas::textKey(QKeyEvent* e) {
    QTextCursor& c = edit_.cur;
    static const std::pair<QKeySequence::StandardKey, QTextCursor::MoveOperation> moves[] = {
        {QKeySequence::MoveToNextChar, QTextCursor::Right},
        {QKeySequence::MoveToPreviousChar, QTextCursor::Left},
        {QKeySequence::MoveToNextWord, QTextCursor::NextWord},
        {QKeySequence::MoveToPreviousWord, QTextCursor::PreviousWord},
        {QKeySequence::MoveToNextLine, QTextCursor::Down},
        {QKeySequence::MoveToPreviousLine, QTextCursor::Up},
        {QKeySequence::MoveToStartOfLine, QTextCursor::StartOfLine},
        {QKeySequence::MoveToEndOfLine, QTextCursor::EndOfLine},
        {QKeySequence::MoveToStartOfDocument, QTextCursor::Start},
        {QKeySequence::MoveToEndOfDocument, QTextCursor::End},
    };
    static const std::pair<QKeySequence::StandardKey, QTextCursor::MoveOperation> selects[] = {
        {QKeySequence::SelectNextChar, QTextCursor::Right},
        {QKeySequence::SelectPreviousChar, QTextCursor::Left},
        {QKeySequence::SelectNextWord, QTextCursor::NextWord},
        {QKeySequence::SelectPreviousWord, QTextCursor::PreviousWord},
        {QKeySequence::SelectNextLine, QTextCursor::Down},
        {QKeySequence::SelectPreviousLine, QTextCursor::Up},
        {QKeySequence::SelectStartOfLine, QTextCursor::StartOfLine},
        {QKeySequence::SelectEndOfLine, QTextCursor::EndOfLine},
        {QKeySequence::SelectStartOfDocument, QTextCursor::Start},
        {QKeySequence::SelectEndOfDocument, QTextCursor::End},
    };
    auto moved = [&] {
        caretOn_ = true;
        blinkTimer_.start();
        update();
        emit formatChanged();
        return true;
    };
    for (auto& [k, op] : moves)
        if (e->matches(k)) {
            if (c.hasSelection() && (op == QTextCursor::Left || op == QTextCursor::Right))
                c.setPosition(op == QTextCursor::Left ? c.selectionStart() : c.selectionEnd());
            else
                c.movePosition(op);
            return moved();
        }
    for (auto& [k, op] : selects)
        if (e->matches(k)) {
            c.movePosition(op, QTextCursor::KeepAnchor);
            return moved();
        }
    if (e->matches(QKeySequence::Undo)) return textUndo(false), true;
    if (e->matches(QKeySequence::Redo)) return textUndo(true), true;
    if (e->matches(QKeySequence::Copy)) return copySelection(false), true;
    if (e->matches(QKeySequence::Cut)) return copySelection(true), true;
    if (e->matches(QKeySequence::Paste)) return paste(), true;
    if (e->matches(QKeySequence::SelectAll)) {
        c.select(QTextCursor::Document);
        return moved();
    }
    auto flip = [&](auto get, auto set) {
        QTextCharFormat f;
        set(f, !get(c.charFormat()));
        applyFormat(f);
        return true;
    };
    if (e->matches(QKeySequence::Bold))
        return flip([](const QTextCharFormat& f) { return f.fontWeight() >= QFont::Bold; },
                    [](QTextCharFormat& f, bool on) { f.setFontWeight(on ? QFont::Bold : QFont::Normal); });
    if (e->matches(QKeySequence::Italic))
        return flip([](const QTextCharFormat& f) { return f.fontItalic(); },
                    [](QTextCharFormat& f, bool on) { f.setFontItalic(on); });
    if (e->matches(QKeySequence::Underline))
        return flip([](const QTextCharFormat& f) { return f.fontUnderline(); },
                    [](QTextCharFormat& f, bool on) { f.setFontUnderline(on); });
    if (e->matches(QKeySequence::DeleteStartOfWord) || e->matches(QKeySequence::DeleteEndOfWord)) {
        if (!c.hasSelection())
            c.movePosition(e->matches(QKeySequence::DeleteStartOfWord) ? QTextCursor::PreviousWord : QTextCursor::NextWord,
                           QTextCursor::KeepAnchor);
        c.removeSelectedText();
        return textChanged(), true;
    }
    switch (e->key()) {
    case Qt::Key_Escape:
        finishText();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (e->modifiers() & Qt::ControlModifier) return finishText(), true;
        if (c.currentList() && c.block().text().isEmpty()) {  // Enter on an empty bullet ends the list
            toggleBullets();
            return true;
        }
        c.insertBlock();
        return textChanged(), true;
    case Qt::Key_Backspace:
        if (c.hasSelection()) c.removeSelectedText();
        else if (c.atBlockStart() && c.currentList()) return toggleBullets(), true;
        else c.deletePreviousChar();
        return textChanged(), true;
    case Qt::Key_Delete:
        c.deleteChar();
        return textChanged(), true;
    case Qt::Key_Tab:
        if (tabWanted && tabWanted()) return true;
        c.insertText("\t");
        return textChanged(), true;
    default:
        break;
    }
    const QString s = e->text();
    const auto mod = e->modifiers() & (Qt::ControlModifier | Qt::AltModifier);
    const bool altGr = mod == (Qt::ControlModifier | Qt::AltModifier);
    if (!s.isEmpty() && (mod == Qt::NoModifier || altGr) && (s[0].isPrint() || s[0].isSurrogate())) {
        c.insertText(s);
        return textChanged(), true;
    }
    return false;
}

void Canvas::inputMethodEvent(QInputMethodEvent* e) {
    if (edit_.id && !e->commitString().isEmpty()) {
        edit_.cur.insertText(e->commitString());
        textChanged();
    }
    e->accept();
}

QVariant Canvas::inputMethodQuery(Qt::InputMethodQuery q) const {
    if (q == Qt::ImEnabled) return edit_.id != 0;
    if (q == Qt::ImCursorRectangle && edit_.id)
        if (const auto t = editItem()) {
            const QRectF c = t->docToWorld().mapRect(caretRect());
            return QRectF(toWidget(c.topLeft()), toWidget(c.bottomRight()));
        }
    return QWidget::inputMethodQuery(q);
}

void Canvas::focusOutEvent(QFocusEvent* e) {
    if (spaceHeld_) {
        spaceHeld_ = false;
        tool_ = beforeSpace_;
        updateCursor();
        emit toolChanged(tool_);
    }
    update();
    QWidget::focusOutEvent(e);
}

// ---------------------------------------------------------------- keys
bool Canvas::event(QEvent* e) {
    if (e->type() == QEvent::ShortcutOverride && edit_.id) {
        // while typing, the window's shortcuts for these keys have to wait
        auto* k = static_cast<QKeyEvent*>(e);
        const auto mod = k->modifiers() & (Qt::ControlModifier | Qt::AltModifier);
        static const QList<int> ctrl = {Qt::Key_A, Qt::Key_B, Qt::Key_C, Qt::Key_I, Qt::Key_U, Qt::Key_V, Qt::Key_X,
                                        Qt::Key_Y, Qt::Key_Z, Qt::Key_Left, Qt::Key_Right, Qt::Key_Home, Qt::Key_End,
                                        Qt::Key_Backspace, Qt::Key_Delete, Qt::Key_Return, Qt::Key_Enter};
        const bool plain = mod == Qt::NoModifier && (k->key() < Qt::Key_F1 || k->key() > Qt::Key_F35);
        if (plain || (mod == Qt::ControlModifier && ctrl.contains(k->key()) && !(k->modifiers() & Qt::ShiftModifier && k->key() != Qt::Key_Z && k->key() < Qt::Key_Escape))) {
            e->accept();
            return true;
        }
    }
    if (e->type() == QEvent::DevicePixelRatioChange) fullRender();
    if (e->type() == QEvent::TouchBegin || e->type() == QEvent::TouchUpdate || e->type() == QEvent::TouchEnd || e->type() == QEvent::TouchCancel) return touchEvent(static_cast<QTouchEvent*>(e));
    return QWidget::event(e);
}

void Canvas::keyPressEvent(QKeyEvent* e) {
    if (edit_.id) {
        if (!textKey(e)) e->ignore();
        return;
    }
    const auto mod = e->modifiers() & ~Qt::KeypadModifier;
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat() && mod == Qt::NoModifier && drag_ == NoDrag) {
        spaceHeld_ = true;
        beforeSpace_ = tool_;
        tool_ = Tool::Hand;
        updateCursor();
        update();
        return;
    }
    if (mod == Qt::NoModifier || mod == Qt::ShiftModifier) {
        const double step = mod == Qt::ShiftModifier ? 10 : 1;
        auto size = [&](bool up) {
            double* v = tool_ == Tool::Eraser ? &opt.eraserSize : tool_ == Tool::Highlighter ? &opt.highlighterSize
                        : tool_ == Tool::Shape ? &opt.shapeWidth : &opt.penSize;
            *v = qBound(1.0, up ? qMax(*v + 1, *v * 1.15) : qMin(*v - 1, *v / 1.15), 400.0);
            updateCursor();
            update();
            emit brushSizeChanged();
        };
        switch (e->key()) {
        case Qt::Key_Delete:
        case Qt::Key_Backspace: return deleteSelection();
        case Qt::Key_Left: return nudge(QPointF(-step, 0));
        case Qt::Key_Right: return nudge(QPointF(step, 0));
        case Qt::Key_Up: return nudge(QPointF(0, -step));
        case Qt::Key_Down: return nudge(QPointF(0, step));
        case Qt::Key_BracketLeft: return size(false);
        case Qt::Key_BracketRight: return size(true);
        case Qt::Key_Escape:
            if (cropId_ && drag_ == NoDrag) return finishCrop(false);
            if (drag_ != NoDrag) cancelDrag();
            else if (!sel_.isEmpty()) select({});
            else if (tool_ != Tool::Select) setTool(Tool::Select);
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_F2:
            if (cropId_) return finishCrop(true);
            if (sel_.size() == 1) {
                beginText(sel_[0], false, {});
                if (edit_.id) edit_.cur.select(QTextCursor::Document);
            }
            return;
        case Qt::Key_V: return setTool(Tool::Select);
        case Qt::Key_B:
        case Qt::Key_P: return setTool(Tool::Pen);
        case Qt::Key_M: return setTool(Tool::Highlighter);
        case Qt::Key_E: return setTool(Tool::Eraser);
        case Qt::Key_T: return setTool(Tool::Text);
        case Qt::Key_N: return setTool(Tool::Sticky);
        case Qt::Key_I: return setTool(Tool::Eyedropper);
        case Qt::Key_H: return setTool(Tool::Hand);
        case Qt::Key_U: return setTool(Tool::Shape);
        case Qt::Key_Q: return setTool(Tool::Lasso);
        case Qt::Key_F: return setTool(Tool::Frame);
        case Qt::Key_G: return setTool(Tool::Fill);
        case Qt::Key_K: return setTool(Tool::Laser);
        case Qt::Key_L:
        case Qt::Key_A:
        case Qt::Key_R:
        case Qt::Key_O:
            opt.shape = e->key() == Qt::Key_L   ? ShapeItem::Line
                        : e->key() == Qt::Key_A ? ShapeItem::Arrow
                        : e->key() == Qt::Key_R ? ShapeItem::Rect
                                                : ShapeItem::Ellipse;
            setTool(Tool::Shape);
            emit toolChanged(tool_);
            return;
        default: break;
        }
    }
    e->ignore();
}

void Canvas::keyReleaseEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Space && spaceHeld_ && !e->isAutoRepeat()) {
        spaceHeld_ = false;
        tool_ = beforeSpace_;
        if (drag_ == Pan) drag_ = NoDrag;
        updateCursor();
        update();
        return;
    }
    QWidget::keyReleaseEvent(e);
}
