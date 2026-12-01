#include "model.h"

#include "../i18n.h"

#include "modelutil.h"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QCborArray>
#include <QCborValue>
#include <QPainter>
#include <QPainterPathStroker>
#include <QTextCursor>
#include <QTextDocument>
#include <cmath>
#include <cstring>

// ---------------------------------------------------------------- items
int Item::newId() {
    static int n = 0;
    return ++n;
}

QTransform Item::matrix() const {
    QTransform t;
    t.translate(c.x(), c.y());
    t.rotate(rot);
    return t;
}

QRectF Item::bounds() const { return matrix().mapRect(paintRect()); }

QPolygonF Item::outline() const { return matrix().map(QPolygonF(localRect())); }

void Item::render(QPainter& p) const {
    p.save();
    if (atop) p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    p.setWorldTransform(matrix(), true);
    if (erase.isEmpty() && (opacity >= 1 || !overlaps())) {
        p.setOpacity(p.opacity() * opacity);
        paint(p);
        p.restore();
        return;
    }
    // through a buffer: erased parts are cut out of it, and opacity applies to the finished picture
    const QTransform dev = p.combinedTransform();
    QRect r = dev.mapRect(paintRect()).toAlignedRect().adjusted(-1, -1, 1, 1);
    r &= QRect(0, 0, p.device()->width(), p.device()->height());
    if (p.hasClipping()) r &= dev.mapRect(p.clipBoundingRect()).toAlignedRect().adjusted(-1, -1, 1, 1);
    if (!r.isEmpty()) {
        QImage img(r.size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter q(&img);
        q.setRenderHints(p.renderHints());
        q.setWorldTransform(dev * QTransform::fromTranslate(-r.x(), -r.y()));
        paint(q);
        q.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        for (auto& e : erase) {
            if (isDot(e.pts)) {
                q.setPen(Qt::NoPen);
                q.setBrush(Qt::black);
                q.drawEllipse(e.pts[0], e.width / 2, e.width / 2);
            } else {
                q.setBrush(Qt::NoBrush);
                q.setPen(QPen(Qt::black, e.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                q.drawPath(smooth(e.pts));
            }
        }
        q.end();
        p.resetTransform();
        p.setOpacity(p.opacity() * opacity);
        p.drawImage(r.topLeft(), img);
    }
    p.restore();
}

bool Item::hitLocal(QPointF p, double tol) const { return localRect().adjusted(-tol, -tol, tol, tol).contains(p); }

bool Item::hit(QPointF world, double tol) const {
    const QPointF p = matrix().inverted().map(world);
    if (!paintRect().adjusted(-tol, -tol, tol, tol).contains(p)) return false;
    for (auto& e : erase)
        if (polyDist(p, e.pts) <= e.width / 2) return false;
    return hitLocal(p, tol);
}

void Item::scaleBy(double sx, double sy) {
    w *= sx;
    h *= sy;
    for (auto& e : erase) {
        for (auto& p : e.pts) p = QPointF(p.x() * sx, p.y() * sy);
        e.width *= std::sqrt(sx * sy);
    }
}

void Item::flip(bool horizontal) {
    for (auto& e : erase)
        for (auto& p : e.pts) (horizontal ? p.rx() : p.ry()) *= -1;
    rot = -rot;
}

QPainterPath Item::shapePath() const {
    QPainterPath p;
    p.addRect(localRect());
    return p;
}

void Item::relink(const QVector<std::shared_ptr<Item>>& items, const QHash<int, int>& newIds) {
    QHash<int, int> groups;
    for (auto& it : items) {
        if (it->group) {
            int& g = groups[it->group];
            if (!g) g = newId();
            it->group = g;
        }
        if (it->kind() == Shape) {
            auto s = std::static_pointer_cast<ShapeItem>(it);
            s->fromId = newIds.value(s->fromId, 0);
            s->toId = newIds.value(s->toId, 0);
        }
    }
}

void Item::addErase(const QPolygonF& world, double width) {
    erase.append({width, matrix().inverted().map(world)});
}

bool Item::erasedAway() const {
    if (erase.isEmpty()) return false;
    const QRectF b = bounds();
    const double scale = qMin(1.5, 600 / qMax(1.0, qMax(b.width(), b.height())));
    QImage img((b.size() * scale).toSize() + QSize(2, 2), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(scale, scale);
    p.translate(-b.topLeft());
    auto solid = clone();
    solid->opacity = 1;
    solid->render(p);
    p.end();
    for (int y = 0; y < img.height(); ++y) {
        const auto* l = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x)
            if (qAlpha(l[x]) > 10) return false;
    }
    return true;
}

void Item::write(QCborMap& m) const {
    m[QLatin1String("x")] = c.x();
    m[QLatin1String("y")] = c.y();
    m[QLatin1String("w")] = w;
    m[QLatin1String("h")] = h;
    if (rot != 0) m[QLatin1String("rot")] = rot;
    if (opacity != 1) m[QLatin1String("op")] = opacity;
    m[QLatin1String("id")] = id;
    if (group) m[QLatin1String("gr")] = group;
    if (atop) m[QLatin1String("atop")] = true;
    if (!erase.isEmpty()) {
        QCborArray a;
        for (auto& e : erase) a.append(QCborArray{e.width, packPoints(e.pts)});
        m[QLatin1String("erase")] = a;
    }
}

void Item::read(const QCborMap& m) {
    c = QPointF(num(m, "x", 0), num(m, "y", 0));
    w = qAbs(num(m, "w", 0));
    h = qAbs(num(m, "h", 0));
    rot = num(m, "rot", 0);
    opacity = qBound(0.0, num(m, "op", 1), 1.0);
    fileId = int(m.value(QLatin1String("id")).toInteger());
    group = int(m.value(QLatin1String("gr")).toInteger());
    atop = m.value(QLatin1String("atop")).toBool();
    for (const auto& v : m.value(QLatin1String("erase")).toArray()) {
        const QCborArray a = v.toArray();
        EraseStroke e{qBound(.01, a.at(0).toDouble(10), 1e6), unpackPoints(a.at(1).toByteArray())};
        if (!e.pts.isEmpty()) erase.append(e);
    }
}

std::shared_ptr<Item> Item::fromCbor(const QCborMap& m) {
    std::shared_ptr<Item> it;
    switch (m.value(QLatin1String("k")).toInteger(-1)) {
    case Stroke: it = std::make_shared<StrokeItem>(); break;
    case Shape: it = std::make_shared<ShapeItem>(); break;
    case Text: it = std::make_shared<TextItem>(); break;
    case Image: it = std::make_shared<ImageItem>(); break;
    case Frame: it = std::make_shared<FrameItem>(); break;
    default: return nullptr;
    }
    it->read(m);
    if (it->kind() == Stroke && std::static_pointer_cast<StrokeItem>(it)->pts.isEmpty()) return nullptr;
    if (it->kind() == Image && std::static_pointer_cast<ImageItem>(it)->img.isNull()) return nullptr;
    return it;
}

// ---- strokes
std::shared_ptr<StrokeItem> StrokeItem::make(const QPolygonF& world, const QVector<float>& pr, const QColor& col, double w) {
    auto s = std::make_shared<StrokeItem>();
    const QRectF b = world.boundingRect();
    s->c = b.center();
    s->w = b.width();
    s->h = b.height();
    s->pts = world.translated(-s->c);
    s->pressure = pr;
    s->color = col;
    s->width = w;
    return s;
}

const QPainterPath& StrokeItem::path() const {
    if (path_.isEmpty()) path_ = pressure.isEmpty() ? smooth(pts) : ribbon(pts, pressure, width);
    return path_;
}

void StrokeItem::flip(bool horizontal) {
    Item::flip(horizontal);
    for (auto& p : pts) (horizontal ? p.rx() : p.ry()) *= -1;
    path_ = {};
}

void StrokeItem::paint(QPainter& p) const {
    if (pts.isEmpty()) return;
    if (brush != Round) {
        double along = 0;
        stamp(p, brush, pts, pressure, width, color, 0, &along);
        return;
    }
    if (isDot(pts)) {
        const double r = width / 2 * (pressure.isEmpty() ? 1 : qMax(.3f, pressure[0]));
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawEllipse(pts[0], r, r);
    } else if (pressure.isEmpty()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path());
    } else {
        p.fillPath(path(), color);
    }
}

bool StrokeItem::hitLocal(QPointF p, double tol) const { return polyDist(p, pts) <= width / 2 + tol; }

void StrokeItem::scaleBy(double sx, double sy) {
    Item::scaleBy(sx, sy);
    for (auto& p : pts) p = QPointF(p.x() * sx, p.y() * sy);
    width *= std::sqrt(sx * sy);
    path_ = {};
}

void StrokeItem::write(QCborMap& m) const {
    m[QLatin1String("k")] = int(Stroke);
    Item::write(m);
    m[QLatin1String("pts")] = packPoints(pts);
    if (!pressure.isEmpty())
        m[QLatin1String("pr")] = QByteArray(reinterpret_cast<const char*>(pressure.constData()), pressure.size() * 4);
    m[QLatin1String("col")] = col(color);
    m[QLatin1String("lw")] = width;
    if (highlighter) m[QLatin1String("hl")] = true;
    if (brush) m[QLatin1String("br")] = brush;
}

void StrokeItem::read(const QCborMap& m) {
    Item::read(m);
    pts = unpackPoints(m.value(QLatin1String("pts")).toByteArray());
    const QByteArray pr = m.value(QLatin1String("pr")).toByteArray();
    if (pr.size() / 4 == pts.size() && !pts.isEmpty()) {
        pressure.resize(pts.size());
        std::memcpy(pressure.data(), pr.constData(), size_t(pts.size()) * 4);
        for (float& f : pressure) f = std::isfinite(f) ? qBound(0.f, f, 1.f) : 1.f;
    }
    color = toCol(m.value(QLatin1String("col")), Qt::white);
    brush = int(qBound(qint64(0), m.value(QLatin1String("br")).toInteger(), qint64(Spray)));
    width = qBound(.05, num(m, "lw", 4), 1e5);
    highlighter = m.value(QLatin1String("hl")).toBool();
}

// ---- text
TextItem::TextItem() = default;

QTextDocument* TextItem::doc() const {
    if (!doc_) {
        doc_ = std::make_shared<QTextDocument>();
        doc_->setUndoRedoEnabled(false);
        doc_->setUseDesignMetrics(true);  // the same line breaks at every zoom
        doc_->setDocumentMargin(0);
        QFont f;
        f.setFamilies({family});
        f.setPixelSize(qMax(1, qRound(size)));
        doc_->setDefaultFont(f);
        if (!html_.isEmpty()) doc_->setHtml(html_);
        applyWidth(doc_.get(), boxW);
    }
    return doc_.get();
}

std::shared_ptr<QTextDocument> TextItem::copyDoc() const {
    std::shared_ptr<QTextDocument> d(doc()->clone());
    d->setUseDesignMetrics(true);
    d->setDocumentMargin(0);
    d->setDefaultFont(doc()->defaultFont());
    applyWidth(d.get(), boxW);
    return d;
}

void TextItem::setDoc(const std::shared_ptr<QTextDocument>& d) {
    doc_ = d;
    html_.clear();
}

void TextItem::applyWidth(QTextDocument* d, double boxW) {
    if (boxW > 0) {
        d->setTextWidth(boxW);
    } else {
        d->setTextWidth(-1);
        d->setTextWidth(std::ceil(d->idealWidth()) + 1);  // or centred lines have nothing to be centred in
    }
}

void TextItem::setBoxWidth(double worldW) {
    boxW = qMax(10.0, (worldW - 2 * margin()) / scale);
    doc_ = copyDoc();
    html_.clear();
    layout();
}

void TextItem::layout() {
    const QPointF tl = topLeft();
    const double m = margin();
    const double textW = boxW > 0 ? boxW : qMax(doc()->textWidth(), size * .6);
    w = textW * scale + 2 * m;
    h = qMax(minH, doc()->size().height() * scale + 2 * m);
    setTopLeft(tl);
}

void TextItem::setTopLeft(QPointF world) {
    QTransform r;
    r.rotate(rot);
    c = world - r.map(QPointF(-w / 2, -h / 2));
}

QTransform TextItem::docToWorld() const {
    return QTransform::fromScale(scale, scale) * QTransform::fromTranslate(-w / 2 + margin(), -h / 2 + margin()) * matrix();
}

bool TextItem::isEmpty() const { return doc()->isEmpty(); }

void TextItem::paint(QPainter& p) const {
    if (fill.alpha() > 0) {
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(localRect(), sticky ? 4 : 6, sticky ? 4 : 6);
        if (sticky) {  // the folded corner
            const double f = qMin(16.0, qMin(w, h) * .2);
            const QRectF r = localRect();
            const QPointF tri[] = {r.bottomRight() - QPointF(f, 0), r.bottomRight() - QPointF(f, f), r.bottomRight() - QPointF(0, f)};
            p.setBrush(QColor(0, 0, 0, 40));
            p.drawPolygon(tri, 3);
        }
    }
    p.save();
    p.translate(-w / 2 + margin(), -h / 2 + margin());
    p.scale(scale, scale);
    QAbstractTextDocumentLayout::PaintContext ctx;
    ctx.palette.setColor(QPalette::Text, color);
    doc()->documentLayout()->draw(&p, ctx);
    p.restore();
}

bool TextItem::hitLocal(QPointF p, double tol) const { return Item::hitLocal(p, tol); }

void TextItem::scaleBy(double sx, double sy) {
    const double s = sy > 0 && sx > 0 ? std::sqrt(sx * sy) : 1;
    Item::scaleBy(s, s);
    scale *= s;
    minH *= s;
    layout();
}

void TextItem::write(QCborMap& m) const {
    m[QLatin1String("k")] = int(Text);
    Item::write(m);
    m[QLatin1String("html")] = doc()->isEmpty() ? QString() : doc()->toHtml();
    m[QLatin1String("bw")] = boxW;
    m[QLatin1String("mh")] = minH;
    m[QLatin1String("sc")] = scale;
    m[QLatin1String("ff")] = family;
    m[QLatin1String("fs")] = size;
    m[QLatin1String("col")] = col(color);
    m[QLatin1String("fill")] = col(fill);
    if (sticky) m[QLatin1String("sticky")] = true;
}

void TextItem::read(const QCborMap& m) {
    Item::read(m);
    html_ = m.value(QLatin1String("html")).toString();
    boxW = qMax(0.0, num(m, "bw", 0));
    minH = qMax(0.0, num(m, "mh", 0));
    scale = qBound(.01, num(m, "sc", 1), 1000.0);
    family = m.value(QLatin1String("ff")).toString("Segoe UI");
    size = qBound(1.0, num(m, "fs", 24), 2000.0);
    color = toCol(m.value(QLatin1String("col")), QColor("#f0f0f4"));
    fill = toCol(m.value(QLatin1String("fill")), Qt::transparent);
    sticky = m.value(QLatin1String("sticky")).toBool();
}

// ---- images
void ImageItem::paint(QPainter& p) const {
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (crop == QRectF(0, 0, 1, 1)) p.drawImage(localRect(), img);
    else p.drawImage(localRect(), img, QRectF(crop.x() * img.width(), crop.y() * img.height(), crop.width() * img.width(), crop.height() * img.height()));
}

void ImageItem::write(QCborMap& m) const {
    m[QLatin1String("k")] = int(Image);
    Item::write(m);
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    m[QLatin1String("png")] = png;
    if (crop != QRectF(0, 0, 1, 1)) m[QLatin1String("crop")] = packPoints(QPolygonF{crop.topLeft(), crop.bottomRight()});
}

void ImageItem::read(const QCborMap& m) {
    Item::read(m);
    img.loadFromData(m.value(QLatin1String("png")).toByteArray(), "PNG");
    if (!img.isNull()) img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QPolygonF cr = unpackPoints(m.value(QLatin1String("crop")).toByteArray());
    if (cr.size() == 2) {
        crop = QRectF(cr[0], cr[1]).normalized() & QRectF(0, 0, 1, 1);
        if (crop.width() < .001 || crop.height() < .001) crop = QRectF(0, 0, 1, 1);
    }
}

void ImageItem::flip(bool horizontal) {
    Item::flip(horizontal);
    img = img.flipped(horizontal ? Qt::Horizontal : Qt::Vertical);
    crop = horizontal ? QRectF(1 - crop.right(), crop.y(), crop.width(), crop.height()) : QRectF(crop.x(), 1 - crop.bottom(), crop.width(), crop.height());
}

// ---------------------------------------------------------------- compositing
double LayerFx::extent() const {
    double e = 0;
    if (shadow) e = qMax(e, qMax(qAbs(shadowX), qAbs(shadowY)) + shadowBlur * 1.6);
    if (glow) e = qMax(e, glowSize * 1.8);
    if (stroke) e = qMax(e, strokeWidth + 1);
    return e;
}

bool LayerFx::operator==(const LayerFx& o) const {
    return shadow == o.shadow && glow == o.glow && stroke == o.stroke && overlay == o.overlay && shadowColor == o.shadowColor && glowColor == o.glowColor && strokeColor == o.strokeColor &&
           overlayColor == o.overlayColor && shadowX == o.shadowX && shadowY == o.shadowY && shadowBlur == o.shadowBlur && glowSize == o.glowSize && strokeWidth == o.strokeWidth;
}

bool looksAround(const QVector<Node>& nodes) {
    for (auto& n : nodes) {
        if (!n.visible) continue;
        if (n.fx.any() || (n.adjust && adjust::info(n.adjust).around)) return true;
        if (n.group && looksAround(n.children)) return true;
    }
    return false;
}

void composeNodes(QImage& dst, QPoint origin, const QVector<Node>& nodes, const QRect& r, const Compose& how) {
    struct Piece {
        QImage img;
        QPoint origin;
        bool ok = false;
    };
    auto maskOn = [&](const Node& n, QImage* img, const QRect& at) {  // img covers exactly `at`
        if (!n.hasMask || !n.maskOn || !how.mask) return;
        const QImage m = how.mask(n, at);
        if (m.isNull()) return;
        QPainter p(img);
        p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        p.drawImage(0, 0, m);
    };
    auto pieceOf = [&](const Node& n) {
        Piece p;
        const bool fx = n.fx.any(), masked = n.hasMask && n.maskOn && how.mask;
        const int ext = fx ? int(std::ceil(n.fx.extent() * how.scale)) + 2 : 0;
        const QRect R = r.adjusted(-ext, -ext, ext, ext);
        if (!n.group) {
            p.ok = how.content(n, R, &p.img, &p.origin);
        } else if (!n.children.isEmpty()) {
            p.img = QImage(R.size(), QImage::Format_ARGB32_Premultiplied);
            p.img.fill(Qt::transparent);
            p.origin = R.topLeft();
            composeNodes(p.img, p.origin, n.children, R, how);
            p.ok = true;
        }
        if (!p.ok || (!fx && !masked)) return p;
        p.img = p.img.copy(QRect(R.topLeft() - p.origin, R.size()));
        p.origin = R.topLeft();
        maskOn(n, &p.img, R);
        if (!fx) return p;
        QImage out(R.size(), QImage::Format_ARGB32_Premultiplied);
        out.fill(Qt::transparent);
        QPainter q(&out);
        if (n.fx.shadow) {
            QImage s = adjust::alphaOf(p.img, n.fx.shadowColor);
            adjust::blur(s, n.fx.shadowBlur * how.scale);
            q.drawImage(QPointF(n.fx.shadowX * how.scale, n.fx.shadowY * how.scale).toPoint(), s);
        }
        if (n.fx.glow) {
            QImage g = adjust::grown(p.img, n.fx.glowSize * how.scale * .25, n.fx.glowColor);
            adjust::blur(g, n.fx.glowSize * how.scale);
            q.drawImage(0, 0, g);
            q.drawImage(0, 0, g);
        }
        if (n.fx.stroke) q.drawImage(0, 0, adjust::grown(p.img, n.fx.strokeWidth * how.scale, n.fx.strokeColor));
        if (n.fx.overlay) q.drawImage(0, 0, adjust::alphaOf(p.img, n.fx.overlayColor));
        else q.drawImage(0, 0, p.img);
        q.end();
        p.img = out;
        return p;
    };
    // what is below, changed; only where `inside` is
    auto adjusted = [&](const Node& n, const Piece* inside, double opacity) {
        const QRect part(r.topLeft() - origin, r.size());
        QImage a = adjust::apply(dst.copy(part), n.adjust, n.adj, how.scale, how.at + r.topLeft()).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        maskOn(n, &a, r);
        if (inside) {
            QPainter p(&a);
            p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            p.drawImage(QPoint(0, 0), inside->img, QRect(r.topLeft() - inside->origin, r.size()));
        }
        QPainter p(&dst);
        p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        p.setOpacity(opacity);
        p.drawImage(part.topLeft(), a);
    };
    for (int i = 0; i < nodes.size(); ++i) {
        const Node& n = nodes[i];
        int last = i;  // the layers clipped to this one
        while (last + 1 < nodes.size() && nodes[last + 1].clip) ++last;
        if (!n.visible || n.opacity <= 0) {
            i = last;
            continue;
        }
        if (n.adjust) {
            adjusted(n, nullptr, n.opacity);
            i = last;
            continue;
        }
        if (n.group && n.blend == Blend::PassThrough && n.opacity >= 1 && last == i && !(n.hasMask && n.maskOn) && !n.fx.any()) {
            composeNodes(dst, origin, n.children, r, how);
            continue;
        }
        const Piece base = pieceOf(n);
        if (!base.ok) {
            i = last;
            continue;
        }
        const Blend mode = n.blend == Blend::PassThrough ? Blend::Normal : n.blend;
        composite(dst, r.topLeft() - origin, base.img, QRect(r.topLeft() - base.origin, r.size()), mode, n.opacity);
        for (int k = i + 1; k <= last; ++k) {
            if (!nodes[k].visible || nodes[k].opacity <= 0) continue;
            if (nodes[k].adjust) {
                adjusted(nodes[k], &base, nodes[k].opacity * n.opacity);
                continue;
            }
            const Piece q = pieceOf(nodes[k]);
            if (!q.ok) continue;
            QImage cut = q.img.copy(QRect(r.topLeft() - q.origin, r.size()));
            QPainter p(&cut);
            p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            p.setOpacity(1);
            p.drawImage(QPoint(0, 0), base.img, QRect(r.topLeft() - base.origin, r.size()));
            p.end();
            const Blend m = nodes[k].blend == Blend::PassThrough ? Blend::Normal : nodes[k].blend;
            composite(dst, r.topLeft() - origin, cut, cut.rect(), m, nodes[k].opacity * n.opacity);
        }
        i = last;
    }
}

// ---------------------------------------------------------------- board
namespace {
Node* findNode(QVector<Node>& v, int id) {
    for (auto& n : v) {
        if (n.id == id) return &n;
        if (n.group)
            if (Node* f = findNode(n.children, id)) return f;
    }
    return nullptr;
}

const Node* findNode(const QVector<Node>& v, int id) {
    for (auto& n : v) {
        if (n.id == id) return &n;
        if (n.group)
            if (const Node* f = findNode(n.children, id)) return f;
    }
    return nullptr;
}

int findParent(const QVector<Node>& v, int id, int self) {
    for (auto& n : v) {
        if (n.id == id) return self;
        if (n.group) {
            const int p = findParent(n.children, id, n.id);
            if (p >= 0) return p;
        }
    }
    return -1;
}

int indexIn(const QVector<Node>& v, int id) {
    for (int i = 0; i < v.size(); ++i)
        if (v[i].id == id) return i;
    return -1;
}

bool plain(const Node& n) {  // looks the same when its items move to another plain layer
    if (n.opacity < 1 || n.clip || n.adjust || n.hasMask || n.fx.any()) return false;
    if (!n.group) return n.blend == Blend::Normal;
    if (n.blend != Blend::Normal && n.blend != Blend::PassThrough) return false;
    for (auto& c : n.children)
        if (c.visible && !plain(c)) return false;
    return true;
}

void collect(const Node& n, QVector<ItemPtr>* out) {
    if (!n.visible) return;
    if (!n.group) {
        *out += n.items;
        return;
    }
    for (auto& c : n.children) collect(c, out);
}
}  // namespace

Board::Board(QObject* parent) : QObject(parent) {
    clear();
}

void Board::clear() {
    s_ = BoardState();
    Node n;
    n.id = nextNode_++;
    n.name = tx("Layer 1");
    s_.root = {n};
    s_.active = n.id;
    last_ = s_;
    undo_.clear();
    redo_.clear();
    serial_ = savedSerial_ = nextSerial_++;
    emit changed();
    emit historyChanged();
}

void Board::walk(const QVector<Node>& nodes, const std::function<void(const Node&)>& f) const {
    for (auto& n : nodes) {
        f(n);
        if (n.group) walk(n.children, f);
    }
}

void Board::setActive(int id) {
    if (!node(id) || s_.active == id) return;
    s_.active = id;
    last_.active = id;  // choosing a layer isn't an undo step
    emit changed();
}

const Node* Board::node(int id) const { return findNode(std::as_const(s_.root), id); }

Node* Board::edit(int id) { return findNode(s_.root, id); }

int Board::parentOf(int id) const { return qMax(0, findParent(s_.root, id, 0)); }

QVector<Node>* Board::listOf(int parent) {
    if (parent == 0) return &s_.root;
    Node* p = edit(parent);
    return p && p->group ? &p->children : nullptr;
}

bool Board::isShown(int id) const {
    for (int k = id; k;) {
        const Node* n = node(k);
        if (!n || !n->visible) return false;
        k = parentOf(k);
    }
    return true;
}

bool Board::isLocked(int id) const {
    for (int k = id; k;) {
        const Node* n = node(k);
        if (!n || n->locked) return true;
        k = parentOf(k);
    }
    return false;
}

int Board::layerCount() const {
    int c = 0;
    walk(s_.root, [&](const Node& n) { c += !n.group; });
    return c;
}

QString Board::freshName(bool group) const {
    const QString base = tx(group ? "Group" : "Layer") + " ";
    int max = 0;
    walk(s_.root, [&](const Node& n) {
        if (n.name.startsWith(base)) max = qMax(max, n.name.mid(base.size()).toInt());
    });
    return base + QString::number(max + 1);
}

int Board::addLayer(const QString& name, int above) {
    const int ref = above >= 0 ? above : s_.active;
    const Node* r = node(ref);
    int parent = r ? parentOf(ref) : 0;
    int index = -1;
    if (r && r->group && above < 0) {  // into the selected group, on top
        parent = ref;
        index = int(r->children.size());
    }
    QVector<Node>* list = listOf(parent);
    if (index < 0) index = r ? indexIn(*list, ref) + 1 : int(list->size());
    // a new layer goes above the ones clipped to this one, not between them
    while (index < list->size() && list->at(index).clip) ++index;
    Node n;
    n.id = nextNode_++;
    n.name = name.isEmpty() ? freshName(false) : name;
    list->insert(index, n);
    s_.active = n.id;
    commit("New layer");
    return n.id;
}

int Board::addGroup() {
    const int id = s_.active;
    const Node* a = node(id);
    Node g;
    g.id = nextNode_++;
    g.group = true;
    g.name = freshName(true);
    g.blend = Blend::PassThrough;
    const int parent = a ? parentOf(id) : 0;
    QVector<Node>* list = listOf(parent);
    const int i = a ? indexIn(*list, id) : int(list->size());
    if (a) {
        Node inner = list->at(i);
        g.clip = inner.clip;
        inner.clip = false;
        g.children = {inner};
        list->replace(i, g);
    } else {
        list->append(g);
    }
    s_.active = a ? id : g.id;
    commit("New group");
    return g.id;
}

void Board::ungroup(int id) {
    const Node* n = node(id);
    if (!n || !n->group) return;
    const QVector<Node> kids = n->children;
    QVector<Node>* list = listOf(parentOf(id));
    const int i = indexIn(*list, id);
    list->removeAt(i);
    for (int k = 0; k < kids.size(); ++k) list->insert(i + k, kids[k]);
    if (!kids.isEmpty()) s_.active = kids.last().id;
    fixActive();
    commit("Ungroup");
}

void Board::fixActive() {
    if (s_.root.isEmpty()) {
        Node n;
        n.id = nextNode_++;
        n.name = tx("Layer 1");
        s_.root = {n};
    }
    if (!node(s_.active)) s_.active = s_.root.last().id;
}

void Board::removeNode(int id) {
    if (!node(id)) return;
    const int parent = parentOf(id);
    QVector<Node>* list = listOf(parent);
    const int i = indexIn(*list, id);
    list->removeAt(i);
    if (s_.active == id || !node(s_.active)) {
        if (!list->isEmpty())
            s_.active = list->at(qMax(0, i - 1)).id;
        else
            s_.active = parent;
    }
    fixActive();
    commit("Delete layer");
}

int Board::duplicateNode(int id) {
    const Node* n = node(id);
    if (!n) return 0;
    QVector<std::shared_ptr<Item>> made;
    QHash<int, int> ids;
    std::function<Node(const Node&)> copy = [&](const Node& o) {
        Node d = o;
        d.id = nextNode_++;
        d.items.clear();
        for (auto& it : o.items) {
            auto c = it->clone();
            c->id = Item::newId();
            ids.insert(it->id, c->id);
            made.append(c);
            d.items.append(c);
        }
        d.children.clear();
        for (auto& c : o.children) d.children.append(copy(c));
        return d;
    };
    Node d = copy(*n);
    Item::relink(made, ids);
    d.name = n->name + " copy";
    QVector<Node>* list = listOf(parentOf(id));
    list->insert(indexIn(*list, id) + 1, d);
    s_.active = d.id;
    commit("Duplicate layer");
    return d.id;
}

void Board::moveNode(int id, int parent, int index) {
    const Node* n = node(id);
    if (!n) return;
    for (int k = parent; k; k = parentOf(k))
        if (k == id) return;  // into itself
    const int from = parentOf(id);
    QVector<Node>* src = listOf(from);
    if (!src || !listOf(parent)) return;
    const int old = indexIn(*src, id);
    if (from == parent && (index == old || index == old + 1)) return;
    const Node moved = src->takeAt(old);
    QVector<Node>* dst = listOf(parent);
    if (from == parent && old < index) --index;
    dst->insert(qBound(0, index, int(dst->size())), moved);
    commit("Move layer");
}

void Board::shiftNode(int id, int dir) {
    const int parent = parentOf(id);
    QVector<Node>* list = listOf(parent);
    const int i = list ? indexIn(*list, id) : -1;
    if (i < 0) return;
    const int to = dir > 0 ? i + 2 : i - 1;
    if (to >= 0 && to <= list->size()) return moveNode(id, parent, to);
    if (parent) {  // out of the group
        const int up = parentOf(parent);
        const int gi = indexIn(*listOf(up), parent);
        moveNode(id, up, dir > 0 ? gi + 1 : gi);
    }
}

ItemPtr Board::rasterize(const QVector<Node>& nodes) const {
    QRectF b;
    walk(nodes, [&](const Node& n) {
        for (auto& it : n.items) b |= it->bounds();
    });
    if (b.isEmpty()) return nullptr;
    b = b.toAlignedRect();
    const double scale = qMin(2.0, 8000 / qMax(b.width(), b.height()));
    auto im = std::make_shared<ImageItem>();
    im->img = render(nodes, b, scale, Qt::transparent);
    im->c = b.center();
    im->w = b.width();
    im->h = b.height();
    return im;
}

bool Board::mergeDown(int id, QString* why) {
    const Node* n = node(id);
    if (!n) return false;
    QVector<Node>* list = listOf(parentOf(id));
    const int i = indexIn(*list, id);
    if (n->group) {  // a group becomes one layer
        Node out;
        out.id = nextNode_++;
        out.name = n->name;
        out.visible = n->visible;
        out.locked = n->locked;
        out.clip = n->clip;
        out.opacity = n->opacity;
        out.blend = n->blend == Blend::PassThrough ? Blend::Normal : n->blend;
        bool simple = true;
        for (auto& c : n->children) simple = simple && (!c.visible || plain(c));
        if (simple) {
            for (auto& c : n->children) collect(c, &out.items);
        } else if (const ItemPtr im = rasterize(n->children)) {
            out.items = {im};
        }
        list->replace(i, out);
        s_.active = out.id;
        commit("Merge group");
        return true;
    }
    if (i == 0) {
        *why = "There is no layer below to merge into.";
        return false;
    }
    const Node below = list->at(i - 1), top = list->at(i);
    if (below.group) *why = "The layer below is a group. Merge the group first.";
    else if (below.locked || top.locked) *why = "One of the two layers is locked.";
    else if (!below.visible || !top.visible) *why = "One of the two layers is hidden.";
    if (!why->isEmpty()) return false;
    Node out = below;
    Node b2 = below, t2 = top;
    b2.clip = false;
    if (plain(b2) && plain(top)) {
        out.items += top.items;
    } else {  // opacity and blending get baked into a picture
        if (below.clip) t2.clip = false;
        const ItemPtr im = rasterize({b2, t2});
        out.items.clear();
        if (im) out.items = {im};
        out.opacity = 1;
        out.blend = Blend::Normal;
    }
    list->replace(i - 1, out);
    list->removeAt(i);
    s_.active = out.id;
    commit("Merge down");
    return true;
}

void Board::mergeVisible(const QString& name, const QString& label) {
    Node out;
    out.id = nextNode_++;
    out.name = name;
    QVector<Node> keep, vis;
    int at = -1;
    for (auto& n : s_.root) {
        if (n.visible) {
            if (at < 0) at = int(keep.size());
            vis.append(n);
        } else {
            keep.append(n);
        }
    }
    if (vis.isEmpty()) return;
    bool simple = true;
    for (auto& n : vis) simple = simple && plain(n);
    if (simple) {
        for (auto& n : vis) collect(n, &out.items);
    } else if (const ItemPtr im = rasterize(vis)) {
        out.items = {im};
    }
    keep.insert(at, out);
    s_.root = keep;
    s_.active = out.id;
    commit(label);
}

void Board::flatten() {
    QVector<Node> vis;
    for (auto& n : s_.root)
        if (n.visible) vis.append(n);
    s_.root = vis;
    if (vis.isEmpty()) {
        fixActive();
        commit("Flatten");
        return;
    }
    mergeVisible(tx("Layer 1"), "Flatten");
}

int Board::drawTarget(QString* why) {
    const Node* n = node(s_.active);
    if (!n) return 0;
    if (!isShown(n->id)) {
        *why = QString("“%1” is hidden. Show it or pick another layer.").arg(n->name);
        return 0;
    }
    if (isLocked(n->id)) {
        *why = QString("“%1” is locked. Unlock it or pick another layer.").arg(n->name);
        return 0;
    }
    if (n->group || n->adjust) return addLayer();
    return n->id;
}

QRectF Board::nodeBounds(int id) const {
    QRectF b;
    if (const Node* n = node(id))
        walk({*n}, [&](const Node& x) {
            for (auto& it : x.items) b |= it->bounds();
        });
    return b;
}

QRectF Board::contentBounds(bool visibleOnly) const {
    QRectF b;
    std::function<void(const QVector<Node>&)> go = [&](const QVector<Node>& v) {
        for (auto& n : v) {
            if (visibleOnly && !n.visible) continue;
            for (auto& it : n.items) b |= it->bounds();
            if (n.group) go(n.children);
        }
    };
    go(s_.root);
    return b;
}

// ---- items
Board::Ref Board::find(int itemId) const {
    Ref r;
    walk(s_.root, [&](const Node& n) {
        if (r) return;
        for (int i = 0; i < n.items.size(); ++i)
            if (n.items[i]->id == itemId) r = {n.id, i, n.items[i]};
    });
    return r;
}

Board::Ref Board::topItemAt(QPointF world, double tol, int only) const {
    std::function<Ref(const QVector<Node>&)> go = [&](const QVector<Node>& v) -> Ref {
        for (auto n = v.crbegin(); n != v.crend(); ++n) {
            if (!n->visible || n->locked) continue;
            if (n->group) {
                if (const Ref r = go(n->children)) return r;
                continue;
            }
            if (only && n->id != only) continue;
            for (int i = int(n->items.size()) - 1; i >= 0; --i)
                if (n->items[i]->hit(world, tol)) return {n->id, i, n->items[i]};
        }
        return {};
    };
    return go(s_.root);
}

QVector<int> Board::itemsIn(const QRectF& r, int only) const {
    QVector<int> out;
    std::function<void(const QVector<Node>&)> go = [&](const QVector<Node>& v) {
        for (auto& n : v) {
            if (!n.visible || n.locked) continue;
            if (n.group) go(n.children);
            else if (!only || n.id == only)
                for (auto& it : n.items)
                    if (r.intersects(it->bounds())) out.append(it->id);
        }
    };
    go(s_.root);
    return out;
}

void Board::addItem(int layer, const ItemPtr& it) {
    if (Node* n = edit(layer)) n->items.append(it);
}

void Board::replace(const ItemPtr& it) {
    const Ref r = find(it->id);
    if (r) edit(r.layer)->items[r.index] = it;
}

void Board::removeItems(const QVector<int>& ids) {
    std::function<void(QVector<Node>&)> go = [&](QVector<Node>& v) {
        for (auto& n : v) {
            n.items.removeIf([&](const ItemPtr& i) { return ids.contains(i->id); });
            if (n.group) go(n.children);
        }
    };
    go(s_.root);
}

void Board::reorder(const QVector<int>& ids, int how) {
    std::function<void(QVector<Node>&)> go = [&](QVector<Node>& v) {
        for (auto& n : v) {
            if (n.group) go(n.children);
            auto sel = [&](int i) { return ids.contains(n.items[i]->id); };
            const int c = int(n.items.size());
            if (how == 2 || how == -2) {
                QVector<ItemPtr> a, b;
                for (int i = 0; i < c; ++i) (sel(i) ? a : b).append(n.items[i]);
                if (!a.isEmpty()) n.items = how > 0 ? b + a : a + b;
            } else if (how == 1) {
                for (int i = c - 2; i >= 0; --i)
                    if (sel(i) && !sel(i + 1)) n.items.swapItemsAt(i, i + 1);
            } else {
                for (int i = 1; i < c; ++i)
                    if (sel(i) && !sel(i - 1)) n.items.swapItemsAt(i, i - 1);
            }
        }
    };
    go(s_.root);
}

void Board::moveToLayer(const QVector<int>& ids, int layer) {
    QVector<ItemPtr> items;
    walk(s_.root, [&](const Node& n) {
        for (auto& it : n.items)
            if (ids.contains(it->id)) items.append(it);
    });
    removeItems(ids);
    if (Node* n = edit(layer)) n->items += items;
}

int Board::itemCount() const {
    int c = 0;
    walk(s_.root, [&](const Node& n) { c += int(n.items.size()); });
    return c;
}

// ---- history
void Board::commit(const QString& label, const QString& key) {
    updateConnectors();
    const bool merge = !key.isEmpty() && !undo_.isEmpty() && undo_.last().key == key && mergeClock_.isValid() &&
                       mergeClock_.elapsed() < 1200;
    if (!merge) {
        undo_.append({last_, label, key, serial_});
        if (undo_.size() > 250) undo_.removeFirst();
    }
    redo_.clear();
    last_ = s_;
    serial_ = nextSerial_++;
    mergeClock_.restart();
    emit changed();
    emit historyChanged();
}

void Board::undo() {
    if (undo_.isEmpty()) return;
    const Entry e = undo_.takeLast();
    redo_.append({last_, e.label, {}, serial_});
    s_ = last_ = e.s;
    serial_ = e.serial;
    fixActive();
    mergeClock_.invalidate();
    emit changed();
    emit historyChanged();
}

void Board::redo() {
    if (redo_.isEmpty()) return;
    const Entry e = redo_.takeLast();
    undo_.append({last_, e.label, {}, serial_});
    s_ = last_ = e.s;
    serial_ = e.serial;
    fixActive();
    mergeClock_.invalidate();
    emit changed();
    emit historyChanged();
}

void Board::setSaved() {
    savedSerial_ = serial_;
    emit historyChanged();
}

void Board::setUnsaved() {
    savedSerial_ = 0;
    emit historyChanged();
}

void Board::setBackground(const QColor& c, int grid) {
    if (c == s_.background && grid == s_.grid) return;
    s_.background = c;
    s_.grid = grid;
    commit("Background", "background");
}

void Board::setStartBackground(const QColor& c) {
    s_.background = c;
    last_ = s_;
}

// ---- files
QByteArray Board::toBytes() const {
    std::function<QCborArray(const QVector<Node>&)> nodes = [&](const QVector<Node>& v) {
        QCborArray a;
        for (auto& n : v) {
            QCborMap m;
            m[QLatin1String("id")] = n.id;
            m[QLatin1String("name")] = n.name;
            m[QLatin1String("vis")] = n.visible;
            m[QLatin1String("lock")] = n.locked;
            m[QLatin1String("clip")] = n.clip;
            m[QLatin1String("op")] = n.opacity;
            m[QLatin1String("blend")] = QString::fromLatin1(blendInfo(n.blend).id);
            if (n.alphaLock) m[QLatin1String("alock")] = true;
            if (n.hasMask) {
                QCborArray mk;
                for (auto& it : n.mask) {
                    QCborMap im;
                    it->write(im);
                    mk.append(im);
                }
                m[QLatin1String("mask")] = mk;
                m[QLatin1String("maskOn")] = n.maskOn;
                m[QLatin1String("maskHides")] = n.maskHides;
            }
            if (n.adjust) {
                m[QLatin1String("adjust")] = QString::fromLatin1(adjust::info(n.adjust).id);
                QCborArray v;
                for (double d : n.adj) v.append(d);
                m[QLatin1String("adj")] = v;
            }
            if (n.fx.any()) {
                QCborMap f;
                if (n.fx.shadow) f[QLatin1String("shadow")] = QCborArray{col(n.fx.shadowColor), n.fx.shadowX, n.fx.shadowY, n.fx.shadowBlur};
                if (n.fx.glow) f[QLatin1String("glow")] = QCborArray{col(n.fx.glowColor), n.fx.glowSize};
                if (n.fx.stroke) f[QLatin1String("stroke")] = QCborArray{col(n.fx.strokeColor), n.fx.strokeWidth};
                if (n.fx.overlay) f[QLatin1String("overlay")] = QCborArray{col(n.fx.overlayColor)};
                m[QLatin1String("fx")] = f;
            }
            if (n.group) {
                m[QLatin1String("open")] = n.expanded;
                m[QLatin1String("layers")] = nodes(n.children);
            } else {
                QCborArray items;
                for (auto& it : n.items) {
                    QCborMap im;
                    it->write(im);
                    items.append(im);
                }
                m[QLatin1String("items")] = items;
            }
            a.append(m);
        }
        return a;
    };
    QCborMap root;
    root[QLatin1String("app")] = QString("Freepad board");
    root[QLatin1String("version")] = 2;
    root[QLatin1String("active")] = s_.active;
    root[QLatin1String("bg")] = col(s_.background);
    root[QLatin1String("grid")] = s_.grid;
    root[QLatin1String("layers")] = nodes(s_.root);
    return QCborValue(QCborKnownTags::Signature, root).toCbor();
}

bool Board::fromBytes(const QByteArray& data, QString* err) {
    QCborParserError pe;
    QCborValue v = QCborValue::fromCbor(data, &pe);
    if (v.isTag()) v = v.taggedValue();
    const QCborMap root = v.toMap();
    if (pe.error != QCborError::NoError || !QStringList{"Freepad board", "EG Freepad board", "EG Notepad board"}.contains(root.value(QLatin1String("app")).toString())) {
        if (err) *err = "This isn't a Freepad whiteboard, or it is damaged.";
        return false;
    }
    if (root.value(QLatin1String("version")).toInteger() > 2) {
        if (err) *err = "This whiteboard was made by a newer version of Freepad.";
        return false;
    }
    const qint64 active = root.value(QLatin1String("active")).toInteger();
    BoardState st;
    QVector<std::shared_ptr<Item>> read;
    QHash<int, int> ids;
    std::function<QVector<Node>(const QCborArray&, int)> nodes = [&](const QCborArray& a, int depth) {
        QVector<Node> out;
        for (const auto& e : a) {
            const QCborMap m = e.toMap();
            Node n;
            n.id = nextNode_++;
            if (m.value(QLatin1String("id")).toInteger(-1) == active) st.active = n.id;
            n.name = m.value(QLatin1String("name")).toString().left(200);
            n.visible = m.value(QLatin1String("vis")).toBool(true);
            n.locked = m.value(QLatin1String("lock")).toBool();
            n.clip = m.value(QLatin1String("clip")).toBool();
            n.opacity = qBound(0.0, num(m, "op", 1), 1.0);
            n.blend = blendFromId(m.value(QLatin1String("blend")).toString());
            n.group = m.contains(QLatin1String("layers"));
            n.alphaLock = m.value(QLatin1String("alock")).toBool();
            n.hasMask = m.contains(QLatin1String("mask"));
            n.maskOn = m.value(QLatin1String("maskOn")).toBool(true);
            n.maskHides = m.value(QLatin1String("maskHides")).toBool();
            for (const auto& i : m.value(QLatin1String("mask")).toArray())
                if (const auto it = Item::fromCbor(i.toMap()); it && it->kind() == Item::Stroke) n.mask.append(it);
            n.adjust = adjust::fromId(m.value(QLatin1String("adjust")).toString());
            if (n.adjust) {
                n.adj = adjust::defaults(n.adjust);
                const QCborArray v = m.value(QLatin1String("adj")).toArray();
                const auto& ps = adjust::info(n.adjust).params;
                for (int k = 0; k < ps.size() && k < v.size(); ++k) n.adj[size_t(k)] = qBound(ps[k].min, v.at(k).toDouble(ps[k].def), ps[k].max);
            }
            const QCborMap f = m.value(QLatin1String("fx")).toMap();
            auto nums = [](const QCborArray& a, int k, double def, double lo, double hi) {
                const double d = a.at(k).toDouble(def);
                return std::isfinite(d) ? qBound(lo, d, hi) : def;
            };
            if (const QCborArray a = f.value(QLatin1String("shadow")).toArray(); a.size() == 4) {
                n.fx.shadow = true;
                n.fx.shadowColor = toCol(a.at(0), Qt::black);
                n.fx.shadowX = nums(a, 1, 5, -200, 200);
                n.fx.shadowY = nums(a, 2, 7, -200, 200);
                n.fx.shadowBlur = nums(a, 3, 10, 0, 200);
            }
            if (const QCborArray a = f.value(QLatin1String("glow")).toArray(); a.size() == 2) {
                n.fx.glow = true;
                n.fx.glowColor = toCol(a.at(0), Qt::yellow);
                n.fx.glowSize = nums(a, 1, 14, 0, 200);
            }
            if (const QCborArray a = f.value(QLatin1String("stroke")).toArray(); a.size() == 2) {
                n.fx.stroke = true;
                n.fx.strokeColor = toCol(a.at(0), Qt::white);
                n.fx.strokeWidth = nums(a, 1, 4, 0, 100);
            }
            if (const QCborArray a = f.value(QLatin1String("overlay")).toArray(); a.size() == 1) {
                n.fx.overlay = true;
                n.fx.overlayColor = toCol(a.at(0), Qt::white);
            }
            if (n.group && depth < 32) {
                n.expanded = m.value(QLatin1String("open")).toBool(true);
                n.children = nodes(m.value(QLatin1String("layers")).toArray(), depth + 1);
            } else {
                if (n.blend == Blend::PassThrough) n.blend = Blend::Normal;
                for (const auto& i : m.value(QLatin1String("items")).toArray())
                    if (const auto it = Item::fromCbor(i.toMap())) {
                        n.items.append(it);
                        read.append(it);
                        if (it->fileId) ids.insert(it->fileId, it->id);
                    }
            }
            out.append(n);
        }
        return out;
    };
    st.root = nodes(root.value(QLatin1String("layers")).toArray(), 0);
    Item::relink(read, ids);
    st.background = toCol(root.value(QLatin1String("bg")), QColor("#17171a"));
    st.grid = int(qBound(qint64(0), root.value(QLatin1String("grid")).toInteger(1), qint64(3)));
    s_ = st;
    fixActive();
    last_ = s_;
    undo_.clear();
    redo_.clear();
    serial_ = savedSerial_ = nextSerial_++;
    emit changed();
    emit historyChanged();
    return true;
}

QImage Board::render(const QVector<Node>& nodes, const QRectF& world, double scale, const QColor& bg) const {
    QImage img((world.size() * scale).toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
    img.fill(bg);
    QTransform view;
    view.scale(scale, scale);
    view.translate(-world.x(), -world.y());
    Compose how;
    how.scale = scale;
    how.at = (world.topLeft() * scale).toPoint();
    auto draw = [&](QImage* out, const QVector<ItemPtr>& items, const QRect& r, bool mask) {
        QPainter p(out);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
        p.setWorldTransform(view * QTransform::fromTranslate(-r.x(), -r.y()));
        const QRectF seen = view.inverted().mapRect(QRectF(r));
        for (auto& it : items) {
            if (!seen.intersects(it->bounds())) continue;
            if (mask) p.setCompositionMode(std::static_pointer_cast<const StrokeItem>(it)->color.lightness() > 128 ? QPainter::CompositionMode_SourceOver : QPainter::CompositionMode_DestinationOut);
            it->render(p);
        }
    };
    how.content = [&](const Node& n, const QRect& r, QImage* out, QPoint* origin) {
        if (n.items.isEmpty()) return false;
        *out = QImage(r.size(), QImage::Format_ARGB32_Premultiplied);
        out->fill(Qt::transparent);
        *origin = r.topLeft();
        draw(out, n.items, r, false);
        return true;
    };
    how.mask = [&](const Node& n, const QRect& r) {
        QImage m(r.size(), QImage::Format_ARGB32_Premultiplied);
        m.fill(n.maskHides ? Qt::transparent : Qt::white);
        draw(&m, n.mask, r, true);
        return m;
    };
    composeNodes(img, QPoint(0, 0), nodes, img.rect(), how);
    return img;
}
