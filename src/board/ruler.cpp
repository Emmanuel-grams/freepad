// The ruler and the protractor: they lie on the board, and the pen follows their edges.
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QtMath>

#include "../i18n.h"
#include "../theme.h"
#include "canvas.h"

using theme::t;

namespace {
const double LONG = 640, HIGH = 72, ROUND = 250, BASE = 30;  // in board units
bool inches() { return QLocale().measurementSystem() == QLocale::ImperialUSSystem; }
}  // namespace

void Canvas::setRuler(int kind) {
    if (kind && !ruler_.kind) {
        ruler_.c = toWorld(QPointF(width() / 2.0, height() / 2.0));
        ruler_.angle = 0;
    }
    ruler_.kind = kind;
    update();
    emit rulerChanged();
}

void Canvas::setRulerAt(const QPointF& world, double degrees) {
    ruler_.c = world;
    ruler_.angle = std::remainder(degrees, 360.0);
    update();
}

QTransform Canvas::rulerMatrix() const {
    QTransform m;
    m.translate(ruler_.c.x(), ruler_.c.y());
    m.rotate(ruler_.angle);
    return m;
}

// 0 not on it, 1 move it, 2 turn it
int Canvas::rulerHit(QPointF world) const {
    if (!ruler_.kind) return 0;
    const QPointF p = rulerMatrix().inverted().map(world);
    if (ruler_.kind == 1) {
        if (qAbs(p.x()) > LONG / 2 || qAbs(p.y()) > HIGH / 2) return 0;
        return qAbs(p.x()) > LONG / 2 - 46 ? 2 : 1;
    }
    if (p.y() > BASE || p.y() < -ROUND || (p.y() > 0 && qAbs(p.x()) > ROUND)) return 0;
    if (p.y() <= 0 && std::hypot(p.x(), p.y()) > ROUND) return 0;
    return p.y() <= 0 && std::hypot(p.x(), p.y()) > ROUND - 46 && qAbs(p.x()) > ROUND * .8 ? 2 : 1;
}

// which edge the pen is at: 0 none
int Canvas::rulerEdge(QPointF world) const {
    if (!ruler_.kind) return 0;
    const double near = 16 / zoom();
    const QPointF p = rulerMatrix().inverted().map(world);
    if (ruler_.kind == 1) {
        if (qAbs(p.x()) > LONG / 2 + near) return 0;
        if (qAbs(p.y() + HIGH / 2) < near) return 1;
        if (qAbs(p.y() - HIGH / 2) < near) return 2;
        return 0;
    }
    if (qAbs(p.x()) <= ROUND + near && qAbs(p.y() - BASE) < near) return 3;
    if (p.y() <= near && qAbs(std::hypot(p.x(), p.y()) - ROUND) < near) return 4;
    return 0;
}

QPointF Canvas::onEdge(QPointF world, int edge) const {
    if (!edge) return world;
    const QTransform m = rulerMatrix();
    QPointF p = m.inverted().map(world);
    if (edge == 1) p = QPointF(qBound(-LONG / 2, p.x(), LONG / 2), -HIGH / 2);
    else if (edge == 2) p = QPointF(qBound(-LONG / 2, p.x(), LONG / 2), HIGH / 2);
    else if (edge == 3) p = QPointF(qBound(-ROUND, p.x(), ROUND), BASE);
    else {
        const double r = std::hypot(p.x(), p.y());
        p = r > 0 ? p * (ROUND / r) : QPointF(0, -ROUND);
        if (p.y() > 0) p = QPointF(p.x() < 0 ? -ROUND : ROUND, 0);
    }
    return m.map(p);
}

bool Canvas::rulerDown(QPointF world) {
    const int h = rulerHit(world);
    // at its edge with the pen: drawing along it
    const bool draws = tool_ == Tool::Pen || tool_ == Tool::Highlighter || tool_ == Tool::Shape;
    if (!h || (draws && rulerEdge(world))) return false;
    rulerFrom_ = ruler_;
    rulerGrab_ = world;
    drag_ = h == 2 ? RulerTurn : RulerMove;
    setCursor(h == 2 ? Qt::PointingHandCursor : Qt::SizeAllCursor);
    return true;
}

void Canvas::rulerMove(QPointF world, Qt::KeyboardModifiers m) {
    if (drag_ == RulerMove) {
        ruler_.c = rulerFrom_.c + (world - rulerGrab_);
    } else {
        const QPointF a = rulerGrab_ - rulerFrom_.c, b = world - rulerFrom_.c;
        double d = rulerFrom_.angle + qRadiansToDegrees(std::atan2(b.y(), b.x()) - std::atan2(a.y(), a.x()));
        const double whole = std::round(d / 15) * 15;
        if (m & Qt::ShiftModifier || qAbs(d - whole) < 1.2) d = whole;
        ruler_.angle = std::remainder(d, 360.0);
    }
    update();
}

bool Canvas::rulerWheel(QPointF world, int delta, Qt::KeyboardModifiers m) {
    if (!rulerHit(world) || m & Qt::ControlModifier) return false;
    ruler_.angle = std::remainder(ruler_.angle + (delta > 0 ? -1 : 1) * (m & Qt::ShiftModifier ? 15 : 1), 360.0);
    update();
    return true;
}

void Canvas::rulerMenu(const QPoint& global) {
    QMenu m(this);
    QAction* a = m.addAction(tx("Ruler"), this, [this] { setRuler(1); });
    a->setCheckable(true);
    a->setChecked(ruler_.kind == 1);
    a = m.addAction(tx("Protractor"), this, [this] { setRuler(2); });
    a->setCheckable(true);
    a->setChecked(ruler_.kind == 2);
    m.addSeparator();
    m.addAction(tx("Angle…"), this, [this] {
        bool ok = false;
        double now = -ruler_.angle;
        if (now < 0) now += 360;
        const double d = QInputDialog::getDouble(this, "Freepad", tx("Angle in degrees:"), now, -360, 360, 1, &ok);
        if (ok) setRulerAt(ruler_.c, -d);
    });
    m.addAction(tx("Put it away"), this, [this] { setRuler(0); });
    m.exec(global);
}

void Canvas::paintRuler(QPainter& p) {
    if (!ruler_.kind) return;
    const double z = zoom();
    p.save();
    p.translate(toWidget(ruler_.c));
    p.rotate(ruler_.angle);
    p.scale(z, z);
    QColor fill = t().raised, line = t().text2, words = t().text;
    fill.setAlpha(205);
    const double hair = 1 / z;
    QPainterPath shape;
    if (ruler_.kind == 1) {
        shape.addRoundedRect(QRectF(-LONG / 2, -HIGH / 2, LONG, HIGH), 4, 4);
    } else {
        shape.moveTo(-ROUND, BASE);
        shape.lineTo(-ROUND, 0);
        shape.arcTo(QRectF(-ROUND, -ROUND, 2 * ROUND, 2 * ROUND), 180, -180);
        shape.lineTo(ROUND, BASE);
        shape.closeSubpath();
        QPainterPath hole;  // to see through
        hole.moveTo(-ROUND * .55, -14);
        hole.arcTo(QRectF(-ROUND * .55, -14 - ROUND * .55, ROUND * 1.1, ROUND * 1.1), 180, -180);
        hole.closeSubpath();
        shape = shape.subtracted(hole);
    }
    p.setBrush(fill);
    p.setPen(QPen(t().border, hair));
    p.drawPath(shape);
    QFont f = theme::font(theme::Type::Caption);
    f.setPixelSize(11);
    p.setFont(f);
    p.setPen(QPen(line, hair));
    // a ruler's marks, on a straight edge
    auto marks = [&](double from, double to, double y, int dir) {
        const bool in = inches();
        const double unit = in ? 96 : 96 / 2.54, small = in ? unit / 16 : unit / 10;
        const int step = z * small >= 3.4 ? 1 : in ? 4 : 5;
        const int n = int((to - from) / small);
        for (int i = 0; i <= n; i += step) {
            const double x = from + i * small;
            const int whole = in ? 16 : 10, half = in ? 8 : 5;
            p.drawLine(QPointF(x, y), QPointF(x, y + dir * (i % whole == 0 ? 16 : i % half == 0 ? 11 : in && i % 4 == 0 ? 8 : 6)));
            if (i % whole == 0) {
                p.setPen(QPen(words, hair));
                p.drawText(QRectF(x - 15, dir > 0 ? y + 16 : y - 30, 30, 14), Qt::AlignCenter, QString::number(i / whole));
                p.setPen(QPen(line, hair));
            }
        }
    };
    if (ruler_.kind == 1) {
        marks(-LONG / 2 + 12, LONG / 2 - 12, -HIGH / 2, 1);
        marks(-LONG / 2 + 12, LONG / 2 - 12, HIGH / 2, -1);
    } else {
        for (int a = 0; a <= 180; ++a) {
            if (a % 5 && z < .7) continue;
            const double r = qDegreesToRadians(double(a));
            const QPointF d(std::cos(r), -std::sin(r));
            const double in = a % 10 == 0 ? 16 : a % 5 == 0 ? 11 : 6;
            p.drawLine(d * (ROUND - in), d * ROUND);
            if (a % 10 == 0) {
                p.save();
                p.translate(d * (ROUND - 25));
                p.rotate(90 - a);
                p.setPen(QPen(words, hair));
                p.drawText(QRectF(-15, -7, 30, 14), Qt::AlignCenter, QString::number(a));
                p.restore();
            }
        }
        p.drawLine(QPointF(-8, 0), QPointF(8, 0));
        p.drawLine(QPointF(0, -8), QPointF(0, 8));
    }
    // how it lies
    double a = -ruler_.angle;
    if (a < 0) a += 360;
    if (ruler_.kind == 1 && a >= 180) a -= 180;
    p.setPen(QPen(t().accentText, hair));
    QFont big = theme::font(theme::Type::Strong);
    big.setPixelSize(14);
    p.setFont(big);
    p.drawText(ruler_.kind == 1 ? QRectF(-50, -9, 100, 18) : QRectF(-50, 4, 100, 20), Qt::AlignCenter, QLocale().toString(a, 'f', qAbs(a - std::round(a)) < .05 ? 0 : 1) + QStringLiteral("°"));
    p.restore();
}
