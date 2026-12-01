// Small helpers the board's parts share.
#pragma once
#include <QByteArray>
#include <QCborMap>
#include <QCborValue>
#include <QColor>
#include <QPainterPath>
#include <QPolygonF>
#include <QVector>
#include <cmath>
#include <cstring>

namespace boardutil {
inline double segDist(QPointF p, QPointF a, QPointF b) {
    const QPointF d = b - a;
    const double len2 = QPointF::dotProduct(d, d);
    double t = len2 > 0 ? QPointF::dotProduct(p - a, d) / len2 : 0;
    t = qBound(0.0, t, 1.0);
    const QPointF q = a + d * t - p;
    return std::hypot(q.x(), q.y());
}

inline double polyDist(QPointF p, const QPolygonF& l) {
    if (l.isEmpty()) return 1e18;
    if (l.size() == 1) return std::hypot(p.x() - l[0].x(), p.y() - l[0].y());
    double best = 1e18;
    for (int i = 1; i < l.size(); ++i) best = qMin(best, segDist(p, l[i - 1], l[i]));
    return best;
}

inline QPainterPath smooth(const QPolygonF& pts) {
    QPainterPath path;
    if (pts.isEmpty()) return path;
    path.moveTo(pts[0]);
    for (int i = 1; i + 1 < pts.size(); ++i) path.quadTo(pts[i], (pts[i] + pts[i + 1]) / 2);
    if (pts.size() > 1) path.lineTo(pts.last());
    return path;
}

inline bool isDot(const QPolygonF& pts) {
    for (auto& p : pts)
        if (std::hypot(p.x() - pts[0].x(), p.y() - pts[0].y()) > .05) return false;
    return true;
}

// a band whose width follows the pressure
inline QPainterPath ribbon(const QPolygonF& pts, const QVector<float>& pr, double width) {
    struct S {
        QPointF p;
        double r;
    };
    auto radius = [&](int i) { return width / 2 * (.18 + .82 * double(pr[qMin(i, int(pr.size()) - 1)])); };
    QVector<S> s;
    s.append({pts[0], radius(0)});
    QPointF prev = pts[0];
    double prevR = radius(0);
    for (int i = 1; i + 1 < pts.size(); ++i) {
        const QPointF mid = (pts[i] + pts[i + 1]) / 2;
        const double r = radius(i);
        for (int k = 1; k <= 4; ++k) {
            const double t = k / 4.0, u = 1 - t;
            s.append({prev * (u * u) + pts[i] * (2 * u * t) + mid * (t * t), prevR + (r - prevR) * t});
        }
        prev = mid;
        prevR = r;
    }
    s.append({pts.last(), radius(int(pts.size()) - 1)});

    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    path.addEllipse(s.first().p, s.first().r, s.first().r);
    path.addEllipse(s.last().p, s.last().r, s.last().r);
    for (int i = 1; i < s.size(); ++i) {
        const QPointF d = s[i].p - s[i - 1].p;
        const double len = std::hypot(d.x(), d.y());
        if (len < 1e-6) continue;
        const QPointF n(-d.y() / len, d.x() / len);
        // in the same turning direction as addEllipse(), or overlaps would cancel out
        QPolygonF q{s[i - 1].p - n * s[i - 1].r, s[i].p - n * s[i].r, s[i].p + n * s[i].r, s[i - 1].p + n * s[i - 1].r};
        path.addPolygon(q);
        path.closeSubpath();
        // round the joints, or tight curves show notches
        if (i + 1 < s.size()) path.addEllipse(s[i].p, s[i].r, s[i].r);
    }
    return path;
}

inline QByteArray packPoints(const QPolygonF& p) {
    QByteArray b(p.size() * 8, Qt::Uninitialized);
    auto* f = reinterpret_cast<float*>(b.data());
    for (auto& q : p) {
        *f++ = float(q.x());
        *f++ = float(q.y());
    }
    return b;
}

inline QPolygonF unpackPoints(const QByteArray& b) {
    QPolygonF p;
    const qsizetype n = b.size() / 8;
    p.reserve(n);
    for (qsizetype i = 0; i < n; ++i) {
        float xy[2];
        std::memcpy(xy, b.constData() + i * 8, 8);
        if (std::isfinite(xy[0]) && std::isfinite(xy[1])) p.append(QPointF(xy[0], xy[1]));
    }
    return p;
}

inline QCborValue col(const QColor& c) { return qint64(c.rgba()); }
inline QColor toCol(const QCborValue& v, const QColor& def) {
    return v.isInteger() ? QColor::fromRgba(QRgb(v.toInteger())) : def;
}
inline double num(const QCborMap& m, const char* k, double def) {
    const double d = m.value(QLatin1String(k)).toDouble(def);
    return std::isfinite(d) ? qBound(-1e8, d, 1e8) : def;
}
}  // namespace boardutil

using namespace boardutil;
