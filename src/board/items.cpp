// Shapes, lines that are attached to things, frames, brushes; groups; pictures as SVG.
#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QPainter>
#include <QPainterPathStroker>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>

#include "model.h"
#include "modelutil.h"

// ---------------------------------------------------------------- shapes
namespace {
QPointF unit(QPointF d) {
    const double l = std::hypot(d.x(), d.y());
    return l > 1e-9 ? d / l : QPointF(1, 0);
}

QPointF sideDir(int side) {
    switch (side) {
    case 1: return {-1, 0};
    case 2: return {1, 0};
    case 3: return {0, -1};
    case 4: return {0, 1};
    default: return {};
    }
}
}  // namespace

QPainterPath ShapeItem::linePath(QPointF p, QPointF q) const {
    QPainterPath path(p);
    const QPointF d = q - p;
    if (route == Curve) {
        if (bent) {
            path.quadTo((p + q) / 2 + bend * 2, q);
        } else if (sideA || sideB) {
            const double len = qMax(24.0, std::hypot(d.x(), d.y()) * .45);
            const QPointF da = sideA ? sideDir(sideA) : unit(d), db = sideB ? sideDir(sideB) : -unit(d);
            path.cubicTo(p + da * len, q + db * len, q);
        } else {
            path.quadTo((p + q) / 2 + QPointF(-d.y(), d.x()) * .25, q);
        }
    } else if (route == Elbow) {
        const bool ha = sideA ? sideA <= 2 : qAbs(d.x()) >= qAbs(d.y()), hb = sideB ? sideB <= 2 : ha;
        if (ha && hb) {
            const double mx = (p.x() + q.x()) / 2 + bend.x();
            path.lineTo(mx, p.y());
            path.lineTo(mx, q.y());
        } else if (!ha && !hb) {
            const double my = (p.y() + q.y()) / 2 + bend.y();
            path.lineTo(p.x(), my);
            path.lineTo(q.x(), my);
        } else if (ha) {
            path.lineTo(q.x(), p.y());
        } else {
            path.lineTo(p.x(), q.y());
        }
        path.lineTo(q);
    } else {
        path.lineTo(q);
    }
    return path;
}

QPointF ShapeItem::middle() const { return linePath(a, b).pointAtPercent(.5); }

void ShapeItem::setEnds(QPointF wa, QPointF wb) {
    rot = 0;
    const QPointF m = (wa + wb) / 2;
    QRectF r = linePath(wa - m, wb - m).boundingRect();
    if (route == Straight) r = QRectF(wa - m, wb - m).normalized();
    c = m + r.center();
    w = r.width();
    h = r.height();
    a = wa - c;
    b = wb - c;
}

QPainterPath ShapeItem::path() const {
    QPainterPath p;
    const QRectF r = localRect();
    switch (type) {
    case Rect: p.addRect(r); break;
    case RoundRect: {
        const double k = qMin(qMin(w, h) / 2, qMax(8.0, qMin(w, h) * .14));
        p.addRoundedRect(r, k, k);
        break;
    }
    case Ellipse: p.addEllipse(r); break;
    case Triangle:
        p.moveTo(0, r.top());
        p.lineTo(r.bottomRight());
        p.lineTo(r.bottomLeft());
        p.closeSubpath();
        break;
    case Diamond:
        p.moveTo(0, r.top());
        p.lineTo(r.right(), 0);
        p.lineTo(0, r.bottom());
        p.lineTo(r.left(), 0);
        p.closeSubpath();
        break;
    case Star:
        for (int i = 0; i < 10; ++i) {
            const double k = i % 2 ? .42 : 1, ang = -M_PI / 2 + i * M_PI / 5;
            const QPointF q(std::cos(ang) * k * w / 2 / .9511, (std::sin(ang) * k + .0955) * h / 2 / .9045);
            if (i) p.lineTo(q);
            else p.moveTo(q);
        }
        p.closeSubpath();
        break;
    case Hexagon:
        p.moveTo(r.left() + w * .25, r.top());
        p.lineTo(r.right() - w * .25, r.top());
        p.lineTo(r.right(), 0);
        p.lineTo(r.right() - w * .25, r.bottom());
        p.lineTo(r.left() + w * .25, r.bottom());
        p.lineTo(r.left(), 0);
        p.closeSubpath();
        break;
    case Parallelogram:
        p.moveTo(r.left() + w * .2, r.top());
        p.lineTo(r.right(), r.top());
        p.lineTo(r.right() - w * .2, r.bottom());
        p.lineTo(r.left(), r.bottom());
        p.closeSubpath();
        break;
    case Bubble: {
        const double k = qMin(qMin(w, h) * .2, 18.0), tip = qMin(h * .22, 26.0);
        QPainterPath box;
        box.addRoundedRect(QRectF(r.left(), r.top(), w, h - tip), k, k);
        QPainterPath tail;
        tail.moveTo(r.left() + w * .2, r.bottom() - tip - 1);
        tail.lineTo(r.left() + w * .18, r.bottom());
        tail.lineTo(r.left() + w * .2 + qMin(w * .22, 30.0), r.bottom() - tip - 1);
        tail.closeSubpath();
        p = box.united(tail);
        break;
    }
    case Cylinder: {
        const double e = qMin(h * .3, w * .24);
        p.moveTo(r.left(), r.top() + e / 2);
        p.arcTo(QRectF(r.left(), r.top(), w, e), 180, -180);
        p.lineTo(r.right(), r.bottom() - e / 2);
        p.arcTo(QRectF(r.left(), r.bottom() - e, w, e), 0, -180);
        p.closeSubpath();
        break;
    }
    case Line:
    case Arrow: return linePath(a, b);
    }
    if (flipX || flipY) p = QTransform::fromScale(flipX ? -1 : 1, flipY ? -1 : 1).map(p);
    return p;
}

double ShapeItem::pad() const { return isLine() && (headAt(false) || headAt(true)) ? qMax(14.0, width * 4) : width * (type == Triangle || type == Star || type == Diamond ? 1.2 : .5) + 1; }

void ShapeItem::paint(QPainter& p) const {
    QPen pen(stroke, width, Qt::SolidLine, Qt::RoundCap, type == Rect ? Qt::MiterJoin : Qt::RoundJoin);
    if (dashed) {
        pen.setCapStyle(Qt::FlatCap);
        pen.setDashPattern({4, 3});
    }
    if (isLine()) {
        const QPainterPath whole = linePath(a, b);
        const double len = whole.length();
        if (len < .01) return;
        // the line stops inside its heads
        const double head = qMin(qMax(12.0, width * 4), len * .9 / (headAt(false) && headAt(true) ? 2 : 1));
        auto tangent = [&](bool end) {
            const double t = qBound(.0005, head * .6 / len, .5);
            return end ? unit(b - whole.pointAtPercent(1 - t)) : unit(a - whole.pointAtPercent(t));
        };
        const QPointF ua = tangent(false), ub = tangent(true);
        auto inset = [&](int hd) { return hd == Filled ? head * .75 : hd == DiamondHead ? head * .8 : hd == Dot ? head * .3 : 0.0; };
        const double cutA = inset(headAt(false)), cutB = inset(headAt(true));
        QPainterPath shown = whole;
        if (cutA > 0 || cutB > 0) {
            if (route == Straight) {
                shown = QPainterPath(a - ua * cutA);
                shown.lineTo(b - ub * cutB);
            } else {
                // along the path, so that curves keep their course
                shown = QPainterPath();
                const double t0 = cutA / len, t1 = 1 - cutB / len;
                const int n = qBound(8, int(len / 4), 400);
                for (int i = 0; i <= n; ++i) {
                    const QPointF q = whole.pointAtPercent(qBound(0.0, t0 + (t1 - t0) * i / n, 1.0));
                    if (i) shown.lineTo(q);
                    else shown.moveTo(q);
                }
            }
        }
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(shown);
        auto drawHead = [&](int hd, QPointF at, QPointF u) {
            if (!hd) return;
            const QPointF n(-u.y(), u.x());
            p.setPen(QPen(stroke, hd == Open || hd == Bar ? width : width * .5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(hd == Open || hd == Bar ? QBrush(Qt::NoBrush) : QBrush(stroke));
            switch (hd) {
            case Filled: {
                const QPointF tri[] = {at, at - u * head + n * head * .45, at - u * head - n * head * .45};
                p.drawPolygon(tri, 3);
                break;
            }
            case Open: {
                const QPointF tri[] = {at - u * head * .85 + n * head * .45, at, at - u * head * .85 - n * head * .45};
                p.drawPolyline(tri, 3);
                break;
            }
            case Dot: p.drawEllipse(at - u * head * .3, head * .3, head * .3); break;
            case Bar: p.drawLine(at + n * head * .5, at - n * head * .5); break;
            case DiamondHead: {
                const QPointF q[] = {at, at - u * head * .45 + n * head * .32, at - u * head * .9, at - u * head * .45 - n * head * .32};
                p.drawPolygon(q, 4);
                break;
            }
            default: break;
            }
        };
        drawHead(headAt(false), a, ua);
        drawHead(headAt(true), b, ub);
        return;
    }
    if (width > 0 && stroke.alpha() > 0) p.setPen(pen);
    else p.setPen(Qt::NoPen);
    if (grad) {
        const QRectF r = localRect();
        if (grad == 1) {
            const double ang = gradAngle * M_PI / 180;
            const QPointF d(std::cos(ang), std::sin(ang));
            const double half = (qAbs(d.x()) * w + qAbs(d.y()) * h) / 2;
            QLinearGradient g(-d * half, d * half);
            g.setColorAt(0, fill);
            g.setColorAt(1, fill2);
            p.setBrush(g);
        } else {
            QRadialGradient g(r.center(), qMax(w, h) / 2);
            g.setColorAt(0, fill);
            g.setColorAt(1, fill2);
            QTransform t;
            t.scale(w / qMax(w, h), h / qMax(w, h));
            QBrush b2(g);
            b2.setTransform(t);
            p.setBrush(b2);
        }
    } else {
        p.setBrush(QBrush(fill));
    }
    p.drawPath(path());
    if (type == Cylinder) {
        const double e = qMin(h * .3, w * .24);
        QPainterPath rim;
        rim.arcMoveTo(QRectF(-w / 2, -h / 2, w, e), 180);
        rim.arcTo(QRectF(-w / 2, -h / 2, w, e), 180, 180);
        p.setBrush(Qt::NoBrush);
        p.drawPath(flipY ? QTransform::fromScale(1, -1).map(rim) : rim);
    }
}

bool ShapeItem::hitLocal(QPointF p, double tol) const {
    if (isLine()) {
        double best = 1e18;
        for (const QPolygonF& poly : linePath(a, b).toSubpathPolygons()) best = qMin(best, polyDist(p, poly));
        return best <= qMax(width / 2, headAt(true) || headAt(false) ? width : 0) + tol;
    }
    const QPainterPath s = path();
    if ((fill.alpha() > 0 || grad) && s.contains(p)) return true;
    QPainterPathStroker st;
    st.setWidth(qMax(.1, width + tol * 2));
    return st.createStroke(s).contains(p);
}

void ShapeItem::scaleBy(double sx, double sy) {
    Item::scaleBy(sx, sy);
    a = QPointF(a.x() * sx, a.y() * sy);
    b = QPointF(b.x() * sx, b.y() * sy);
    bend = QPointF(bend.x() * sx, bend.y() * sy);
}

void ShapeItem::flip(bool horizontal) {
    Item::flip(horizontal);
    if (isLine()) {
        for (QPointF* p : {&a, &b, &bend}) (horizontal ? p->rx() : p->ry()) *= -1;
        fromId = toId = 0;  // where it was attached is elsewhere now
        auto turn = [&](int s) { return horizontal ? (s == 1 ? 2 : s == 2 ? 1 : s) : (s == 3 ? 4 : s == 4 ? 3 : s); };
        sideA = turn(sideA);
        sideB = turn(sideB);
    } else {
        (horizontal ? flipX : flipY) ^= true;
        gradAngle = horizontal ? 180 - gradAngle : -gradAngle;
    }
}

void ShapeItem::write(QCborMap& m) const {
    m[QLatin1String("k")] = int(Shape);
    Item::write(m);
    m[QLatin1String("t")] = int(type);
    m[QLatin1String("col")] = col(stroke);
    m[QLatin1String("fill")] = col(fill);
    m[QLatin1String("lw")] = width;
    if (dashed) m[QLatin1String("dash")] = true;
    if (isLine()) {
        m[QLatin1String("ab")] = packPoints(QPolygonF{a, b});
        if (headA) m[QLatin1String("ha")] = headA;
        if (headB >= 0) m[QLatin1String("hb")] = headB;
        if (route) m[QLatin1String("rt")] = route;
        if (bent || !bend.isNull()) m[QLatin1String("bend")] = packPoints(QPolygonF{bend});
        if (bent) m[QLatin1String("bent")] = true;
        if (fromId) {
            m[QLatin1String("from")] = fromId;
            m[QLatin1String("fromAt")] = packPoints(QPolygonF{fromAt});
        }
        if (toId) {
            m[QLatin1String("to")] = toId;
            m[QLatin1String("toAt")] = packPoints(QPolygonF{toAt});
        }
        if (sideA) m[QLatin1String("sa")] = sideA;
        if (sideB) m[QLatin1String("sb")] = sideB;
    }
    if (grad) {
        m[QLatin1String("grad")] = grad;
        m[QLatin1String("fill2")] = col(fill2);
        m[QLatin1String("ga")] = gradAngle;
    }
    if (flipX) m[QLatin1String("fx")] = true;
    if (flipY) m[QLatin1String("fy")] = true;
}

void ShapeItem::read(const QCborMap& m) {
    Item::read(m);
    auto small = [&](const char* k, int def, int lo, int hi) { return int(qBound(qint64(lo), m.value(QLatin1String(k)).toInteger(def), qint64(hi))); };
    auto point = [&](const char* k) {
        const QPolygonF p = unpackPoints(m.value(QLatin1String(k)).toByteArray());
        return p.isEmpty() ? QPointF() : p[0];
    };
    type = Type(small("t", 0, 0, Cylinder));
    stroke = toCol(m.value(QLatin1String("col")), Qt::white);
    fill = toCol(m.value(QLatin1String("fill")), Qt::transparent);
    width = qBound(0.0, num(m, "lw", 3), 1e5);
    dashed = m.value(QLatin1String("dash")).toBool();
    const QPolygonF ab = unpackPoints(m.value(QLatin1String("ab")).toByteArray());
    if (ab.size() == 2) {
        a = ab[0];
        b = ab[1];
    }
    headA = small("ha", 0, 0, DiamondHead);
    headB = small("hb", -1, -1, DiamondHead);
    route = small("rt", 0, 0, Elbow);
    bend = point("bend");
    bent = m.value(QLatin1String("bent")).toBool();
    fromId = int(m.value(QLatin1String("from")).toInteger());
    toId = int(m.value(QLatin1String("to")).toInteger());
    fromAt = point("fromAt");
    toAt = point("toAt");
    sideA = small("sa", 0, 0, 4);
    sideB = small("sb", 0, 0, 4);
    grad = small("grad", 0, 0, 2);
    fill2 = toCol(m.value(QLatin1String("fill2")), Qt::transparent);
    gradAngle = num(m, "ga", 90);
    flipX = m.value(QLatin1String("fx")).toBool();
    flipY = m.value(QLatin1String("fy")).toBool();
}

// ---------------------------------------------------------------- frames
void FrameItem::paint(QPainter& p) const {
    const QRectF r = localRect();
    p.setPen(QPen(line, 1.6));
    p.setBrush(fill);
    p.drawRoundedRect(r, 4, 4);
    QFont f("Segoe UI");
    f.setPixelSize(15);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(line);
    p.drawText(QRectF(r.left() + 2, r.top() - 25, qMax(60.0, w), 22), Qt::AlignLeft | Qt::AlignVCenter, title);
}

bool FrameItem::hitLocal(QPointF p, double tol) const {
    const QRectF r = localRect();
    // its edge and its title; inside it are other things
    if (QRectF(r.left(), r.top() - 26, qMin(w, 12.0 + title.size() * 9), 26).contains(p)) return true;
    return r.adjusted(-tol, -tol, tol, tol).contains(p) && !r.adjusted(tol + 2, tol + 2, -tol - 2, -tol - 2).contains(p);
}

void FrameItem::write(QCborMap& m) const {
    m[QLatin1String("k")] = int(Frame);
    Item::write(m);
    m[QLatin1String("title")] = title;
    m[QLatin1String("fill")] = col(fill);
    m[QLatin1String("col")] = col(line);
}

void FrameItem::read(const QCborMap& m) {
    Item::read(m);
    title = m.value(QLatin1String("title")).toString().left(200);
    fill = toCol(m.value(QLatin1String("fill")), Qt::transparent);
    line = toCol(m.value(QLatin1String("col")), QColor("#8a8a94"));
}

// ---------------------------------------------------------------- brushes
namespace {
quint32 noise(quint32 n) {
    n = (n ^ 61) ^ (n >> 16);
    n *= 9;
    n ^= n >> 4;
    n *= 0x27d4eb2d;
    return n ^ (n >> 15);
}
double rnd(quint32 n) { return (noise(n) & 0xffff) / 65535.0; }

// a round or rough blob, white, made once per kind and size
QImage blob(int brush, int px) {
    static QHash<int, QImage> cache;
    const int key = brush * 4096 + px;
    if (cache.contains(key)) return cache[key];
    QImage img(px, px, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    const double c = (px - 1) / 2.0, R = px / 2.0;
    for (int y = 0; y < px; ++y) {
        auto* l = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < px; ++x) {
            const double d = std::hypot(x - c, y - c) / R;
            double a = 0;
            switch (brush) {
            case StrokeItem::Air: a = d < 1 ? (1 - d) * (1 - d) * (1 + 2 * d) : 0; break;  // smooth to nothing
            case StrokeItem::Watercolor: a = qBound(0.0, (1 - d) * R, 1.0) * (.45 + .55 * qBound(0.0, (d - .55) / .4, 1.0)); break;
            case StrokeItem::Pencil: a = qBound(0.0, (1 - d) * R, 1.0) * (rnd(quint32(x * 131 + y * 7919)) > .42 ? .35 + .65 * rnd(quint32(x * 17 + y * 31)) : 0); break;
            case StrokeItem::Chalk: a = qBound(0.0, (1 - d) * R, 1.0) * (rnd(quint32(x / 2 * 131 + y / 2 * 7919)) > .5 ? .9 : rnd(quint32(x * 13 + y * 57)) > .8 ? .5 : 0); break;
            default: a = qBound(0.0, (1 - d) * R, 1.0);
            }
            const int v = int(a * 255 + .5);
            l[x] = qRgba(v, v, v, v);
        }
    }
    if (cache.size() > 200) cache.clear();
    cache.insert(key, img);
    return img;
}

QImage tinted(const QImage& white, const QColor& c) {
    QImage o = white;
    QPainter p(&o);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    QColor k = c;
    p.fillRect(o.rect(), k);
    return o;
}
}  // namespace

// Draws the stroke's points from `from` on; `along` remembers how far it got, so a stroke drawn bit by bit comes out
// the same as one drawn at once.
void StrokeItem::stamp(QPainter& p, int brush, const QPolygonF& pts, const QVector<float>& pr, double width, const QColor& c, int from, double* along) {
    if (pts.isEmpty()) return;
    auto pressureAt = [&](int i) { return pr.isEmpty() ? 1.0 : double(pr[qBound(0, i, int(pr.size()) - 1)]); };
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (brush == Calligraphy || brush == Marker) {  // a flat nib at an angle
        const double ang = (brush == Marker ? 90 : -45) * M_PI / 180;
        const QPointF nib(std::cos(ang) * width / 2, std::sin(ang) * width / 2);
        p.setPen(QPen(c, qMax(.6, width * (brush == Marker ? .3 : .16)), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(c);
        if (pts.size() == 1) p.drawLine(pts[0] - nib, pts[0] + nib);
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        for (int i = qMax(1, from); i < pts.size(); ++i) {
            const double k0 = brush == Marker ? 1 : .35 + .65 * pressureAt(i - 1), k1 = brush == Marker ? 1 : .35 + .65 * pressureAt(i);
            QPolygonF q{pts[i - 1] - nib * k0, pts[i] - nib * k1, pts[i] + nib * k1, pts[i - 1] + nib * k0};
            // all turning the same way, or overlaps would cancel out
            double area = 0;
            for (int j = 0; j < 4; ++j) area += q[j].x() * q[(j + 1) % 4].y() - q[(j + 1) % 4].x() * q[j].y();
            if (area < 0) std::reverse(q.begin(), q.end());
            path.addPolygon(q);
            path.closeSubpath();
        }
        p.drawPath(path);
        p.restore();
        return;
    }
    // stamps along the way
    const QTransform t = p.combinedTransform();
    const double scale = std::hypot(t.m11(), t.m12());
    const double size = brush == Air ? width * 1.5 : width;
    const int px = qBound(4, int(std::ceil(size * scale)), 512);
    QColor ink = c;
    double step = width * .12;
    switch (brush) {
    case Pencil: step = qMax(.35, width * .2); ink.setAlphaF(float(c.alphaF() * .55)); break;
    case Air: step = width * .14; ink.setAlphaF(float(c.alphaF() * .09)); break;
    case Chalk: step = width * .22; ink.setAlphaF(float(c.alphaF() * .7)); break;
    case Watercolor: step = width * .035; ink.setAlphaF(float(c.alphaF() * .036)); break;
    case Spray: step = width * .06; break;
    default: break;
    }
    step = qMax(step, .25);
    const QImage img = brush == Spray ? QImage() : tinted(blob(brush, px), ink);
    auto put = [&](QPointF at, double k, quint32 n) {
        if (brush == Spray) {
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            for (quint32 i = 0; i < 3; ++i) {
                const double a = rnd(n * 7 + i) * 2 * M_PI, r = std::sqrt(rnd(n * 13 + i * 3 + 1)) * width * k;
                const double dot = qMax(.35, width * .028) * (.5 + rnd(n * 5 + i));
                p.drawEllipse(at + QPointF(std::cos(a), std::sin(a)) * r, dot, dot);
            }
            return;
        }
        const double s = size * (brush == Air || brush == Watercolor ? .5 + .5 * k : .3 + .7 * k);
        QPointF q = at;
        if (brush == Pencil || brush == Chalk) {
            // turned at random, so that the grain doesn't repeat
            p.save();
            p.translate(q);
            p.rotate(rnd(n) * 360);
            p.drawImage(QRectF(-s / 2, -s / 2, s, s), img);
            p.restore();
            return;
        }
        if (brush == Watercolor) q += QPointF(rnd(n) - .5, rnd(n + 99) - .5) * width * .12;
        p.drawImage(QRectF(q.x() - s / 2, q.y() - s / 2, s, s), img);
    };
    if (pts.size() == 1) {
        for (quint32 i = 0; i < (brush == Air || brush == Watercolor ? 8u : brush == Spray ? 12u : 1u); ++i) put(pts[0], pressureAt(0), i);
        p.restore();
        return;
    }
    // how far it is to where we start
    double done = *along, pos = 0;
    for (int i = 1; i < qMax(1, from); ++i) pos += std::hypot((pts[i] - pts[i - 1]).x(), (pts[i] - pts[i - 1]).y());
    quint32 n = quint32(std::floor(done / step + .5));
    for (int i = qMax(1, from); i < pts.size(); ++i) {
        const QPointF d = pts[i] - pts[i - 1];
        const double len = std::hypot(d.x(), d.y());
        while (done <= pos + len) {
            const double f = len > 0 ? (done - pos) / len : 0;
            put(pts[i - 1] + d * f, pressureAt(i - 1) + (pressureAt(i) - pressureAt(i - 1)) * f, n++);
            done += step;
        }
        pos += len;
    }
    *along = done;
    p.restore();
}

// ---------------------------------------------------------------- groups, frames, attached lines
QVector<int> Board::groupOf(int itemId) const {
    const Ref r = find(itemId);
    if (!r || !r.item->group) return {itemId};
    QVector<int> out;
    walk(s_.root, [&](const Node& n) {
        for (auto& it : n.items)
            if (it->group == r.item->group) out << it->id;
    });
    return out;
}

QVector<int> Board::inFrame(int frameId) const {
    const Ref r = find(frameId);
    QVector<int> out;
    if (!r || r.item->kind() != Item::Frame) return out;
    const QPolygonF area = r.item->outline();
    walk(s_.root, [&](const Node& n) {
        if (isLocked(n.id)) return;
        for (auto& it : n.items)
            if (it->id != frameId && area.containsPoint(it->c, Qt::OddEvenFill) && it->w <= r.item->w + 1 && it->h <= r.item->h + 1) out << it->id;
    });
    return out;
}

QVector<ItemPtr> Board::frames() const {
    QVector<ItemPtr> out;
    walk(s_.root, [&](const Node& n) {
        if (!isShown(n.id)) return;
        for (auto& it : n.items)
            if (it->kind() == Item::Frame) out << it;
    });
    // row by row
    std::sort(out.begin(), out.end(), [](const ItemPtr& a, const ItemPtr& b) {
        const double ta = a->c.y() - a->h / 2, tb = b->c.y() - b->h / 2;
        if (qAbs(ta - tb) > qMin(a->h, b->h) / 2) return ta < tb;
        return a->c.x() < b->c.x();
    });
    return out;
}

Board::Ref Board::connectable(QPointF world, double tol, int except) const {
    std::function<Ref(const QVector<Node>&)> go = [&](const QVector<Node>& v) -> Ref {
        for (auto n = v.crbegin(); n != v.crend(); ++n) {
            if (!n->visible) continue;
            if (n->group) {
                if (const Ref r = go(n->children)) return r;
                continue;
            }
            for (int i = int(n->items.size()) - 1; i >= 0; --i) {
                const ItemPtr& it = n->items[i];
                if (it->id == except || it->kind() == Item::Stroke) continue;
                if (it->kind() == Item::Shape && std::static_pointer_cast<const ShapeItem>(it)->isLine()) continue;
                if (it->kind() == Item::Frame && !it->hit(world, tol)) continue;
                const QPointF p = it->matrix().inverted().map(world);
                if (it->localRect().adjusted(-tol, -tol, tol, tol).contains(p)) return {n->id, i, it};
            }
        }
        return {};
    };
    return go(s_.root);
}

QPointF Board::attachPoint(const Item& t, QPointF at, QPointF towards, int route, int* side) const {
    const QTransform m = t.matrix();
    const QPointF to = m.inverted().map(towards);
    auto sideOf = [&](QPointF local) {  // which edge of the box
        const double x = t.w > 0 ? local.x() / t.w : 0, y = t.h > 0 ? local.y() / t.h : 0;
        return qAbs(x) >= qAbs(y) ? (x < 0 ? 1 : 2) : (y < 0 ? 3 : 4);
    };
    constexpr double GAP = 4;
    if (!at.isNull()) {
        const QPointF local(at.x() * t.w, at.y() * t.h);
        *side = sideOf(local);
        return m.map(local);
    }
    if (route != ShapeItem::Straight) {  // from the middle of the nearer side
        const int s = sideOf(to);
        *side = s;
        const QPointF d = sideDir(s);
        return m.map(QPointF(d.x() * (t.w / 2 + GAP), d.y() * (t.h / 2 + GAP)));
    }
    *side = 0;
    const double far = std::hypot(to.x(), to.y());
    if (far < 1e-6) return m.map(QPointF(0, 0));
    // where the line to the middle crosses the outline
    QPointF best = QPointF(0, 0);
    double bestT = -1;
    for (const QPolygonF& poly : t.shapePath().toSubpathPolygons())
        for (int i = 1; i < poly.size(); ++i) {
            const QPointF p = poly[i - 1], r = poly[i] - poly[i - 1];
            const double den = to.x() * r.y() - to.y() * r.x();
            if (qAbs(den) < 1e-12) continue;
            const double u = (p.x() * r.y() - p.y() * r.x()) / den, v = (p.x() * to.y() - p.y() * to.x()) / den;
            if (u >= 0 && v >= -1e-9 && v <= 1 + 1e-9 && u > bestT && u <= 1) {
                bestT = u;
                best = to * u;
            }
        }
    if (bestT < 0) return m.map(QPointF(0, 0));
    return m.map(best + unit(to) * qMin(double(GAP), far * (1 - bestT)));
}

void Board::updateConnectors() {
    bool any = false;
    QHash<int, ItemPtr> byId;
    QVector<std::shared_ptr<const ShapeItem>> lines;
    walk(s_.root, [&](const Node& n) {
        for (auto& it : n.items)
            if (it->kind() == Item::Shape) {
                auto s = std::static_pointer_cast<const ShapeItem>(it);
                if (s->fromId || s->toId) {
                    lines << s;
                    any = true;
                }
            }
    });
    if (!any) return;
    walk(s_.root, [&](const Node& n) {
        for (auto& it : n.items) byId.insert(it->id, it);
    });
    for (auto& s : std::as_const(lines)) {
        const ItemPtr f = byId.value(s->fromId), t = byId.value(s->toId);
        QPointF a = s->worldA(), b = s->worldB();
        int sa = s->sideA, sb = s->sideB;
        // each end looks at the other: first roughly, then exactly
        const QPointF aimA = f ? f->c : a, aimB = t ? t->c : b;
        if (f) a = attachPoint(*f, s->fromAt, t ? (s->toAt.isNull() ? aimB : t->matrix().map(QPointF(s->toAt.x() * t->w, s->toAt.y() * t->h))) : b, s->route, &sa);
        if (t) b = attachPoint(*t, s->toAt, f ? (s->fromAt.isNull() ? aimA : f->matrix().map(QPointF(s->fromAt.x() * f->w, s->fromAt.y() * f->h))) : a, s->route, &sb);
        const int from = f ? s->fromId : 0, to = t ? s->toId : 0;
        const QPointF da = a - s->worldA(), db = b - s->worldB();
        if (from == s->fromId && to == s->toId && sa == s->sideA && sb == s->sideB && std::hypot(da.x(), da.y()) < .01 && std::hypot(db.x(), db.y()) < .01) continue;
        auto c = std::static_pointer_cast<ShapeItem>(s->clone());
        c->fromId = from;
        c->toId = to;
        c->sideA = sa;
        c->sideB = sb;
        c->setEnds(a, b);
        replace(c);
    }
}

QVector<Board::Ref> Board::search(const QString& text) const {
    QVector<Ref> out;
    if (text.trimmed().isEmpty()) return out;
    walk(s_.root, [&](const Node& n) {
        for (int i = 0; i < n.items.size(); ++i) {
            const ItemPtr& it = n.items[i];
            QString s;
            if (it->kind() == Item::Text) s = std::static_pointer_cast<const TextItem>(it)->doc()->toPlainText();
            else if (it->kind() == Item::Frame) s = std::static_pointer_cast<const FrameItem>(it)->title;
            if (s.contains(text, Qt::CaseInsensitive)) out.append({n.id, i, it});
        }
    });
    return out;
}

int Board::addAdjustment(int kind) {
    const int id = addLayer(QString::fromUtf8(adjust::info(kind).name));
    Node* n = edit(id);
    n->adjust = kind;
    n->adj = adjust::defaults(kind);
    last_ = s_;  // one step with adding it
    emit changed();
    return id;
}

void Board::addMask(int id, bool hide) {
    Node* n = edit(id);
    if (!n || n->hasMask) return;
    n->hasMask = true;
    n->maskOn = true;
    n->maskHides = hide;
    n->mask.clear();
    commit("Add mask");
}

void Board::invertMask(int id) {
    Node* n = edit(id);
    if (!n || !n->hasMask) return;
    n->maskHides = !n->maskHides;
    for (auto& i : n->mask) {
        auto c = std::static_pointer_cast<StrokeItem>(i->clone());
        c->color = c->color.lightness() > 128 ? Qt::black : Qt::white;
        i = c;
    }
    commit("Invert mask");
}

void Board::removeMask(int id, bool applyIt) {
    Node* n = edit(id);
    if (!n || !n->hasMask) return;
    if (applyIt && !n->group && !n->adjust && !n->items.isEmpty()) {
        Node alone = *n;
        alone.clip = false;
        alone.visible = true;
        alone.opacity = 1;
        alone.blend = Blend::Normal;
        alone.fx = LayerFx();
        if (const ItemPtr im = rasterize({alone})) n->items = {im};
    }
    n->hasMask = false;
    n->mask.clear();
    commit(applyIt ? "Apply mask" : "Delete mask");
}

// ---------------------------------------------------------------- SVG
namespace {
QString f(double v) {
    QString s = QString::number(v, 'f', 3);
    while (s.contains('.') && (s.endsWith('0') || s.endsWith('.'))) {
        const bool dot = s.endsWith('.');
        s.chop(1);
        if (dot) break;
    }
    return s == "-0" ? QString("0") : s;
}

QString d(const QPainterPath& p) {
    QString s;
    for (int i = 0; i < p.elementCount(); ++i) {
        const auto e = p.elementAt(i);
        if (e.isMoveTo()) s += "M" + f(e.x) + " " + f(e.y);
        else if (e.isLineTo()) s += "L" + f(e.x) + " " + f(e.y);
        else if (e.type == QPainterPath::CurveToElement) {
            const auto e2 = p.elementAt(i + 1), e3 = p.elementAt(i + 2);
            s += "C" + f(e.x) + " " + f(e.y) + " " + f(e2.x) + " " + f(e2.y) + " " + f(e3.x) + " " + f(e3.y);
            i += 2;
        }
    }
    return s;
}

QString paintOf(const QColor& c, const char* what) {
    if (c.alpha() == 0) return QString(" %1=\"none\"").arg(what);
    QString s = QString(" %1=\"%2\"").arg(what, c.name());
    if (c.alpha() < 255) s += QString(" %1-opacity=\"%2\"").arg(what, f(c.alphaF()));
    return s;
}

QString png(const QImage& img) {
    QByteArray b;
    QBuffer buf(&b);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return "data:image/png;base64," + QString::fromLatin1(b.toBase64());
}

const char* cssBlend(Blend b) {
    switch (b) {
    case Blend::Multiply: return "multiply";
    case Blend::Screen: return "screen";
    case Blend::Overlay: return "overlay";
    case Blend::Darken: return "darken";
    case Blend::Lighten: return "lighten";
    case Blend::ColorDodge: return "color-dodge";
    case Blend::ColorBurn: return "color-burn";
    case Blend::HardLight: return "hard-light";
    case Blend::SoftLight: return "soft-light";
    case Blend::Difference: return "difference";
    case Blend::Exclusion: return "exclusion";
    case Blend::Hue: return "hue";
    case Blend::Saturation: return "saturation";
    case Blend::Color: return "color";
    case Blend::Luminosity: return "luminosity";
    default: return nullptr;
    }
}
}  // namespace

QString Board::toSvg(const QRectF& area, const QColor& background) const {
    QString defs, body;
    int serial = 0;
    auto raster = [&](const QVector<ItemPtr>& items) {  // what SVG has no words for
        Node n;
        n.items = items;
        QRectF b;
        for (auto& it : items) b |= it->bounds();
        const double k = qMin(2.0, 4000 / qMax(1.0, qMax(b.width(), b.height())));
        return QString("<image x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" href=\"%5\"/>\n").arg(f(b.x()), f(b.y()), f(b.width()), f(b.height()), png(render({n}, b, k, Qt::transparent)));
    };
    auto one = [&](const ItemPtr& it) {
        if (!it->erase.isEmpty() || it->atop || (it->kind() == Item::Stroke && std::static_pointer_cast<const StrokeItem>(it)->brush != StrokeItem::Round && std::static_pointer_cast<const StrokeItem>(it)->brush != StrokeItem::Calligraphy))
            return raster({it});
        QString open = QString("<g transform=\"translate(%1 %2)%3\"%4>").arg(f(it->c.x()), f(it->c.y()), it->rot != 0 ? QString(" rotate(%1)").arg(f(it->rot)) : QString(), it->opacity < 1 ? QString(" opacity=\"%1\"").arg(f(it->opacity)) : QString());
        QString s;
        switch (it->kind()) {
        case Item::Stroke: {
            auto k = std::static_pointer_cast<const StrokeItem>(it);
            if (k->brush != StrokeItem::Round) return raster({it});
            if (isDot(k->pts)) s = QString("<circle cx=\"%1\" cy=\"%2\" r=\"%3\"%4/>").arg(f(k->pts[0].x()), f(k->pts[0].y()), f(k->width / 2), paintOf(k->color, "fill"));
            else if (k->pressure.isEmpty()) s = QString("<path d=\"%1\" fill=\"none\"%2 stroke-width=\"%3\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>").arg(d(smooth(k->pts)), paintOf(k->color, "stroke"), f(k->width));
            else s = QString("<path d=\"%1\"%2 fill-rule=\"nonzero\"/>").arg(d(ribbon(k->pts, k->pressure, k->width)), paintOf(k->color, "fill"));
            break;
        }
        case Item::Shape: {
            auto k = std::static_pointer_cast<const ShapeItem>(it);
            if (k->isLine() && (k->headAt(false) || k->headAt(true))) {
                const QPainterPath path = k->linePath(k->a, k->b);
                const double head = qMin(qMax(12.0, k->width * 4), path.length() * .9);
                auto headPath = [&](int hd, bool end) {
                    const double t = qBound(.0005, head * .6 / qMax(.01, path.length()), .5);
                    const QPointF at = end ? k->b : k->a, u = end ? unit(k->b - path.pointAtPercent(1 - t)) : unit(k->a - path.pointAtPercent(t)), n(-u.y(), u.x());
                    QPainterPath h;
                    if (hd == ShapeItem::Filled || hd == ShapeItem::DiamondHead) {
                        h.moveTo(at);
                        h.lineTo(at - u * (hd == ShapeItem::Filled ? head : head * .45) + n * head * (hd == ShapeItem::Filled ? .45 : .32));
                        if (hd == ShapeItem::DiamondHead) h.lineTo(at - u * head * .9);
                        h.lineTo(at - u * (hd == ShapeItem::Filled ? head : head * .45) - n * head * (hd == ShapeItem::Filled ? .45 : .32));
                        h.closeSubpath();
                    } else if (hd == ShapeItem::Dot) h.addEllipse(at - u * head * .3, head * .3, head * .3);
                    else if (hd == ShapeItem::Bar) {
                        h.moveTo(at + n * head * .5);
                        h.lineTo(at - n * head * .5);
                    } else if (hd == ShapeItem::Open) {
                        h.moveTo(at - u * head * .85 + n * head * .45);
                        h.lineTo(at);
                        h.lineTo(at - u * head * .85 - n * head * .45);
                    }
                    return h;
                };
                QString r = QString("<path d=\"%1\" fill=\"none\"%2 stroke-width=\"%3\" stroke-linecap=\"round\" stroke-linejoin=\"round\"%4/>").arg(d(path), paintOf(k->stroke, "stroke"), f(k->width), k->dashed ? QString(" stroke-dasharray=\"%1 %2\"").arg(f(k->width * 4), f(k->width * 3)) : QString());
                for (bool end : {false, true}) {
                    const int hd = k->headAt(end);
                    if (!hd) continue;
                    const bool filled = hd != ShapeItem::Open && hd != ShapeItem::Bar;
                    r += QString("<path d=\"%1\"%2%3 stroke-width=\"%4\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>").arg(d(headPath(hd, end)), filled ? paintOf(k->stroke, "fill") : QString(" fill=\"none\""), paintOf(k->stroke, "stroke"), f(filled ? k->width * .5 : k->width));
                }
                return open + r + "</g>\n";
            }
            QString fill = paintOf(k->fill, "fill");
            if (k->grad) {
                const QString id = QString("g%1").arg(++serial);
                auto stop = [](double at, const QColor& c) { return QString("<stop offset=\"%1\" stop-color=\"%2\" stop-opacity=\"%3\"/>").arg(f(at), c.name(), f(c.alphaF())); };
                const double ang = k->gradAngle * M_PI / 180;
                const QPointF dir(std::cos(ang), std::sin(ang));
                const double half = (qAbs(dir.x()) * k->w + qAbs(dir.y()) * k->h) / 2;
                defs += k->grad == 1 ? QString("<linearGradient id=\"%1\" gradientUnits=\"userSpaceOnUse\" x1=\"%2\" y1=\"%3\" x2=\"%4\" y2=\"%5\">").arg(id, f(-dir.x() * half), f(-dir.y() * half), f(dir.x() * half), f(dir.y() * half)) + stop(0, k->fill) + stop(1, k->fill2) + "</linearGradient>\n"
                                     : QString("<radialGradient id=\"%1\">").arg(id) + stop(0, k->fill) + stop(1, k->fill2) + "</radialGradient>\n";
                fill = QString(" fill=\"url(#%1)\"").arg(id);
            }
            s = QString("<path d=\"%1\"%2%3 stroke-width=\"%4\" stroke-linejoin=\"%5\" stroke-linecap=\"round\"%6/>").arg(d(k->shapePath()), k->isLine() ? QString(" fill=\"none\"") : fill, k->width > 0 ? paintOf(k->stroke, "stroke") : QString(), f(k->width), k->type == ShapeItem::Rect ? "miter" : "round", k->dashed ? QString(" stroke-dasharray=\"%1 %2\"").arg(f(k->width * 4), f(k->width * 3)) : QString());
            break;
        }
        case Item::Text: {
            auto k = std::static_pointer_cast<const TextItem>(it);
            if (k->fill.alpha() > 0) s += QString("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" rx=\"%5\"%6/>").arg(f(-k->w / 2), f(-k->h / 2), f(k->w), f(k->h), k->sticky ? "3" : "6", paintOf(k->fill, "fill"));
            // line by line, where the board puts them
            QTextDocument* doc = k->doc();
            doc->documentLayout()->documentSize();
            for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
                const QRectF br = doc->documentLayout()->blockBoundingRect(b);
                for (int i = 0; i < b.layout()->lineCount(); ++i) {
                    const QTextLine line = b.layout()->lineAt(i);
                    for (auto fr = b.begin(); !fr.atEnd(); ++fr) {
                        const int a = qMax(line.textStart(), fr.fragment().position() - b.position()), z = qMin(line.textStart() + line.textLength(), fr.fragment().position() - b.position() + fr.fragment().length());
                        if (a >= z) continue;
                        const QString text = b.text().mid(a, z - a);
                        if (text.trimmed().isEmpty()) continue;
                        const QTextCharFormat cf = fr.fragment().charFormat();
                        const QFont font = cf.font().resolve(doc->defaultFont());
                        const QColor c = cf.hasProperty(QTextFormat::ForegroundBrush) ? cf.foreground().color() : k->color;
                        const QPointF at = (br.topLeft() + QPointF(line.cursorToX(a), line.y() + line.ascent())) * k->scale + QPointF(-k->w / 2 + k->margin() * k->scale, -k->h / 2 + k->margin() * k->scale);
                        QString deco;
                        if (font.underline()) deco += "underline ";
                        if (font.strikeOut()) deco += "line-through";
                        s += QString("<text x=\"%1\" y=\"%2\" font-family=\"%3\" font-size=\"%4\"%5%6%7%8 xml:space=\"preserve\">%9</text>").arg(f(at.x()), f(at.y()), font.families().value(0, "Segoe UI").toHtmlEscaped(), f((font.pixelSize() > 0 ? font.pixelSize() : font.pointSizeF() * 96 / 72) * k->scale),
                            font.weight() > QFont::Medium ? QString(" font-weight=\"%1\"").arg(int(font.weight())) : QString(), font.italic() ? QString(" font-style=\"italic\"") : QString(), deco.isEmpty() ? QString() : QString(" text-decoration=\"%1\"").arg(deco.trimmed()), paintOf(c, "fill"), text.toHtmlEscaped());
                    }
                }
            }
            break;
        }
        case Item::Image: {
            auto k = std::static_pointer_cast<const ImageItem>(it);
            QImage im = k->img;
            if (k->crop != QRectF(0, 0, 1, 1)) im = im.copy(QRectF(k->crop.x() * im.width(), k->crop.y() * im.height(), k->crop.width() * im.width(), k->crop.height() * im.height()).toRect());
            s = QString("<image x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" preserveAspectRatio=\"none\" href=\"%5\"/>").arg(f(-k->w / 2), f(-k->h / 2), f(k->w), f(k->h), png(im));
            break;
        }
        case Item::Frame: {
            auto k = std::static_pointer_cast<const FrameItem>(it);
            s = QString("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" rx=\"4\"%5%6 stroke-width=\"1.6\"/><text x=\"%7\" y=\"%8\" font-family=\"Segoe UI\" font-weight=\"600\" font-size=\"15\"%9>%10</text>")
                    .arg(f(-k->w / 2), f(-k->h / 2), f(k->w), f(k->h), paintOf(k->fill, "fill"), paintOf(k->line, "stroke"), f(-k->w / 2 + 2), f(-k->h / 2 - 8), paintOf(k->line, "fill")).arg(k->title.toHtmlEscaped());
            break;
        }
        }
        return open + s + "</g>\n";
    };
    std::function<void(const QVector<Node>&)> go = [&](const QVector<Node>& v) {
        for (int i = 0; i < v.size(); ++i) {
            const Node& n = v[i];
            int last = i;
            while (last + 1 < v.size() && v[last + 1].clip) ++last;
            if (!n.visible || n.adjust) {
                i = last;
                continue;
            }
            // masks, clipping and effects become a picture
            if (last > i || (n.hasMask && n.maskOn) || n.fx.any()) {
                QVector<Node> part;
                for (int k = i; k <= last; ++k) part << v[k];
                QRectF b;
                walk(part, [&](const Node& x) {
                    for (auto& it : x.items) b |= it->bounds();
                });
                const double e = n.fx.extent() + 2;
                b = b.adjusted(-e, -e, e, e);
                if (!b.isEmpty()) body += QString("<image x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" href=\"%5\"/>\n").arg(f(b.x()), f(b.y()), f(b.width()), f(b.height()), png(render(part, b, qMin(2.0, 4000 / qMax(b.width(), b.height())), Qt::transparent)));
                i = last;
                continue;
            }
            QString attr;
            if (n.opacity < 1) attr += QString(" opacity=\"%1\"").arg(f(n.opacity));
            if (const char* css = cssBlend(n.blend)) attr += QString(" style=\"mix-blend-mode:%1\"").arg(css);
            body += QString("<g id=\"layer%1\"%2>\n").arg(n.id).arg(attr);
            if (n.group) go(n.children);
            for (auto& it : n.items)
                if (area.intersects(it->bounds())) body += one(it);
            body += "</g>\n";
        }
    };
    go(s_.root);
    QString out = QString("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%2\" viewBox=\"%3 %4 %1 %2\">\n").arg(f(area.width()), f(area.height()), f(area.x()), f(area.y()));
    if (!defs.isEmpty()) out += "<defs>\n" + defs + "</defs>\n";
    if (background.alpha() > 0) out += QString("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\"%5/>\n").arg(f(area.x()), f(area.y()), f(area.width()), f(area.height()), paintOf(background, "fill"));
    return out + body + "</svg>\n";
}
