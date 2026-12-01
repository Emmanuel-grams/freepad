#include "plotview.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "../i18n.h"
#include "../theme.h"
#include "syntax.h"

using theme::t;

PlotView::PlotView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setCursor(Qt::CrossCursor);
    setMinimumSize(160, 120);
    setAccessibleName(tx("Graph"));
}

QColor PlotView::color(int i) {
    switch (i % 4) {
    case 0: return t().accent;
    case 1: return t().info;
    case 2: return t().good;
    default: return t().warn;
    }
}

double PlotView::value(int i, double x) const { return cas::realValue(curves_[i].f, {{"x", x}}); }

void PlotView::setCurves(const QVector<cas::Curve>& c, double from, double to) {
    curves_ = c.mid(0, 4);
    from_ = from;
    to_ = to;
    QStringList l;
    for (auto& k : curves_) l << "y = " + k.label;
    setAccessibleDescription(l.join(", "));
    home();
    update();
}

void PlotView::home() {
    if (curves_.isEmpty()) return;
    if (from_ < to_) {
        x0_ = from_;
        x1_ = to_;
    } else {
        // where something happens: zeros, turning points, where curves meet
        QVector<double> at;
        const int N = 1600;
        for (int c = 0; c < curves_.size(); ++c) {
            double lx = -20, l = value(c, lx), l2 = std::nan("");
            int here = 0;
            for (int i = 1; i <= N && here < 40; ++i) {
                const double x = -20 + 40.0 * i / N, v = value(c, x);
                if (std::isfinite(v) && std::isfinite(l)) {
                    if ((v > 0) != (l > 0) && std::fabs(v - l) < 50) {
                        at << x;
                        ++here;
                    }
                    if (std::isfinite(l2) && (v - l) * (l - l2) < 0 && std::fabs(v - l) < 5) {
                        at << lx;
                        ++here;
                    }
                }
                l2 = l;
                l = v;
                lx = x;
            }
            if (c && curves_.size() > 1) {
                double ld = std::nan("");
                for (int i = 0; i <= N; ++i) {
                    const double x = -20 + 40.0 * i / N, d = value(c, x) - value(0, x);
                    if (std::isfinite(d) && std::isfinite(ld) && (d > 0) != (ld > 0) && std::fabs(d - ld) < 50) at << x;
                    ld = d;
                }
            }
        }
        std::sort(at.begin(), at.end());
        if (at.isEmpty()) {
            x0_ = -8;
            x1_ = 8;
        } else if (at.size() > 14) {  // again and again
            x0_ = -7;
            x1_ = 7;
        } else {
            const double w = at.last() - at.first(), pad = std::max(2.0, w * .45);
            x0_ = std::min(at.first() - pad, -1.0);
            x1_ = std::max(at.last() + pad, 1.0);
        }
    }
    fitHeight();
    findMarks();
}

void PlotView::fitHeight() {
    QVector<double> v;
    for (int c = 0; c < curves_.size(); ++c)
        for (int i = 0; i <= 300; ++i) {
            const double y = value(c, x0_ + (x1_ - x0_) * i / 300);
            if (std::isfinite(y)) v << y;
        }
    if (v.size() < 4) {
        y0_ = -5;
        y1_ = 5;
        return;
    }
    std::sort(v.begin(), v.end());
    // what shoots up doesn't set the scale
    double lo = v[int(v.size() * .04)], hi = v[int((v.size() - 1) * .96)];
    const double full = v.last() - v.first(), most = hi - lo;
    if (full < 2.2 * most || most == 0) {
        lo = v.first();
        hi = v.last();
    }
    if (hi - lo < 1e-9 * (1 + std::fabs(hi))) {
        lo -= 1;
        hi += 1;
    }
    const double w = hi - lo;
    if (lo > 0 && lo < w * 1.2) lo = 0;
    if (hi < 0 && -hi < w * 1.2) hi = 0;
    const double pad = (hi - lo) * .12;
    y0_ = lo - pad;
    y1_ = hi + pad;
}

void PlotView::findMarks() {
    marks_.clear();
    if (curves_.isEmpty()) return;
    const int N = 1200;
    const double w = x1_ - x0_;
    auto refine = [](const std::function<double(double)>& g, double a, double b) {
        double ga = g(a);
        for (int i = 0; i < 60; ++i) {
            const double m = (a + b) / 2, gm = g(m);
            if ((gm > 0) == (ga > 0)) {
                a = m;
                ga = gm;
            } else {
                b = m;
            }
        }
        return (a + b) / 2;
    };
    auto add = [&](double x, double y, const QString& what) {
        if (!std::isfinite(y) || y < y0_ || y > y1_ || marks_.size() > 24) return;
        for (auto& m : marks_)
            if (std::fabs(m.x - x) < w * 2e-3 && std::fabs(m.y - y) < (y1_ - y0_) * 2e-3) return;
        marks_.append({x, y, what});
    };
    auto f0 = [&](double x) { return value(0, x); };
    if (curves_.size() > 1) {  // where they meet
        for (int c = 1; c < curves_.size(); ++c) {
            auto d = [&](double x) { return value(c, x) - value(0, x); };
            double l = d(x0_);
            for (int i = 1; i <= N; ++i) {
                const double x = x0_ + w * i / N, v = d(x);
                if (std::isfinite(v) && std::isfinite(l) && (v > 0) != (l > 0)) {
                    const double r = refine(d, x - w / N, x);
                    if (std::fabs(d(r)) < 1e-6 * (1 + std::fabs(f0(r)))) add(r, f0(r), "Where they meet");
                }
                l = v;
            }
        }
    }
    double l = f0(x0_), l2 = std::nan("");
    for (int i = 1; i <= N; ++i) {
        const double x = x0_ + w * i / N, v = f0(x);
        if (std::isfinite(v) && std::isfinite(l)) {
            if (curves_.size() == 1) {
                if (v == 0) add(x, 0, "Zero");
                else if (l != 0 && (v > 0) != (l > 0)) {
                    const double r = refine(f0, x - w / N, x);
                    if (std::fabs(f0(r)) < 1e-6 * (1 + std::fabs(v) + std::fabs(l))) add(r, 0, "Zero");
                }
            }
            if (curves_.size() == 1 && std::isfinite(l2) && (v - l) * (l - l2) < 0) {
                const double h = w / N / 50;
                auto d = [&](double y) { return (f0(y + h) - f0(y - h)) / (2 * h); };
                const double a = x - 2 * w / N;
                if ((d(a) > 0) != (d(x) > 0)) {
                    const double r = refine(d, a, x);
                    if (std::fabs(d(r)) < 1e-3 * (1 + std::fabs(d(a)))) add(r, f0(r), d(a) > 0 ? "Highest point" : "Lowest point");
                }
            }
        }
        l2 = l;
        l = v;
    }
}

static double niceStep(double range, double want) {
    const double raw = range / want, p = std::pow(10.0, std::floor(std::log10(raw))), m = raw / p;
    return (m < 1.5 ? 1 : m < 3.5 ? 2 : m < 7.5 ? 5 : 10) * p;
}

static QString tick(double v, double step) {
    if (std::fabs(v) < step * 1e-6) return "0";
    const int digits = std::max(0, int(-std::floor(std::log10(step) + 1e-9)));
    QString s = std::fabs(v) >= 1e6 || step < 1e-5 ? QString::number(v, 'g', 4) : QString::number(v, 'f', digits);
    return s.replace('-', QChar(0x2212));
}

void PlotView::draw(QPainter& p, const QSizeF& size, bool hover) const {
    p.setRenderHint(QPainter::Antialiasing);
    const double W = size.width(), H = size.height();
    auto X = [&](double x) { return (x - x0_) / (x1_ - x0_) * W; };
    auto Y = [&](double y) { return H - (y - y0_) / (y1_ - y0_) * H; };
    // the grid
    const double sx = niceStep(x1_ - x0_, W / 64), sy = niceStep(y1_ - y0_, H / 42);
    QColor grid = t().line, axis = t().text3;
    if (theme::highContrast()) grid.setAlpha(80);  // lines as strong as the curve would hide it
    p.setFont(theme::font(theme::Type::Caption));
    const double ax = qBound(0.0, Y(0), H), ay = qBound(0.0, X(0), W);
    p.setPen(QPen(grid, 1));
    for (double x = std::ceil(x0_ / sx) * sx; x <= x1_; x += sx) p.drawLine(QPointF(std::floor(X(x)) + .5, 0), QPointF(std::floor(X(x)) + .5, H));
    for (double y = std::ceil(y0_ / sy) * sy; y <= y1_; y += sy) p.drawLine(QPointF(0, std::floor(Y(y)) + .5), QPointF(W, std::floor(Y(y)) + .5));
    p.setPen(QPen(axis, 1.2));
    if (y0_ <= 0 && y1_ >= 0) p.drawLine(QPointF(0, ax), QPointF(W, ax));
    if (x0_ <= 0 && x1_ >= 0) p.drawLine(QPointF(ay, 0), QPointF(ay, H));
    p.setPen(t().text3);
    const QFontMetricsF fm(p.font());
    for (double x = std::ceil(x0_ / sx) * sx; x <= x1_; x += sx) {
        if (std::fabs(x) < sx * 1e-6) continue;
        const QString s = tick(x, sx);
        const double w = fm.horizontalAdvance(s), px = X(x);
        if (px < w / 2 || px > W - w / 2) continue;
        p.drawText(QPointF(px - w / 2, ax + fm.ascent() + 3 > H - 2 ? ax - 4 : ax + fm.ascent() + 2), s);
    }
    for (double y = std::ceil(y0_ / sy) * sy; y <= y1_; y += sy) {
        if (std::fabs(y) < sy * 1e-6) continue;
        const QString s = tick(y, sy);
        const double w = fm.horizontalAdvance(s), py = Y(y);
        if (py < 8 || py > H - 8) continue;
        p.drawText(QPointF(ay - w - 5 < 2 ? ay + 5 : ay - w - 5, py + fm.ascent() / 2 - 2), s);
    }
    // the curves
    p.setClipRect(QRectF(0, 0, W, H));
    for (int c = int(curves_.size()) - 1; c >= 0; --c) {
        QPainterPath path;
        bool down = false;
        double ly = 0;
        const int n = int(W * 1.5);
        for (int i = 0; i <= n; ++i) {
            const double px = W * i / n, v = value(c, x0_ + (x1_ - x0_) * i / n), py = std::isfinite(v) ? Y(v) : 0;
            if (!std::isfinite(v) || py < -40 * H || py > 40 * H) {
                down = false;
                continue;
            }
            if (down && std::fabs(py - ly) > H * 1.2 && (py < 0) != (ly < 0)) down = false;  // a pole, not a wall
            if (down) path.lineTo(px, py);
            else path.moveTo(px, py);
            down = true;
            ly = py;
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(color(c), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    }
    for (auto& m : marks_) {
        p.setPen(QPen(t().panel, 1.5));
        p.setBrush(color(0));
        p.drawEllipse(QPointF(X(m.x), Y(m.y)), 4, 4);
    }
    // which is which
    if (curves_.size() > 1) {
        double y = 8;
        for (int c = 0; c < curves_.size(); ++c) {
            const QString s = fm.elidedText("y = " + curves_[c].label, Qt::ElideRight, W * .5);
            const double w = fm.horizontalAdvance(s) + 24;
            QColor bg = t().panel;
            bg.setAlpha(215);
            p.setPen(Qt::NoPen);
            p.setBrush(bg);
            p.drawRoundedRect(QRectF(W - w - 8, y, w, 18), 5, 5);
            p.setBrush(color(c));
            p.drawEllipse(QPointF(W - w + 2, y + 9), 3.5, 3.5);
            p.setPen(t().text2);
            p.drawText(QPointF(W - w + 11, y + 13), s);
            y += 21;
        }
    }
    if (!hover) return;
    // the point under the mouse, or the special one near it
    double x = x0_ + hover_.x() / W * (x1_ - x0_);
    QString what;
    double y = std::nan("");
    for (auto& m : marks_)
        if (std::hypot(X(m.x) - hover_.x(), Y(m.y) - hover_.y()) < 12 || (std::fabs(X(m.x) - hover_.x()) < 5 && what.isEmpty())) {
            x = m.x;
            y = m.y;
            what = tx(m.what) + ": ";
        }
    if (std::isnan(y)) y = value(0, x);
    if (!std::isfinite(y)) return;
    cas::Options o;
    o.digits = 4;
    const QString s = what + "(" + cas::decimal(std::fabs(x) < 1e-9 ? 0 : x, o) + ", " + cas::decimal(std::fabs(y) < 1e-9 ? 0 : y, o) + ")";
    const QPointF at(X(x), Y(y));
    p.setPen(QPen(t().text3, 1, Qt::DotLine));
    p.drawLine(QPointF(at.x(), 0), QPointF(at.x(), H));
    p.setPen(QPen(t().text, 1.5));
    p.setBrush(color(0));
    p.drawEllipse(at, 5, 5);
    const double w = fm.horizontalAdvance(s) + 16;
    QRectF r(at.x() + 10, at.y() - 30, w, 22);
    if (r.right() > W - 4) r.moveRight(at.x() - 10);
    if (r.top() < 4) r.moveTop(at.y() + 10);
    r.moveLeft(qBound(4.0, r.left(), std::max(4.0, W - w - 4)));
    p.setPen(QPen(t().border, 1));
    p.setBrush(t().raised);
    p.drawRoundedRect(r, 6, 6);
    p.setPen(t().text);
    p.drawText(r, Qt::AlignCenter, s);
}

void PlotView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 8, 8);
    p.fillPath(clip, t().field);
    p.save();
    p.setClipPath(clip);
    draw(p, size(), over_ && !dragging_);
    p.restore();
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(t().border, 1));
    p.drawPath(clip);
}

QImage PlotView::picture(const QSize& size, double scale) const {
    QImage img(size * scale, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.scale(scale, scale);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(QPointF(0, 0), QSizeF(size)).adjusted(.5, .5, -.5, -.5), 10, 10);
    p.fillPath(clip, t().field);
    p.setClipPath(clip);
    draw(p, size, false);
    p.setClipping(false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(t().border, 1));
    p.drawPath(clip);
    return img;
}

void PlotView::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    dragging_ = true;
    drag_ = e->position();
    setCursor(Qt::ClosedHandCursor);
}

void PlotView::mouseMoveEvent(QMouseEvent* e) {
    over_ = true;
    hover_ = e->position();
    if (dragging_) {
        const QPointF d = e->position() - drag_;
        drag_ = e->position();
        const double dx = d.x() / width() * (x1_ - x0_), dy = d.y() / height() * (y1_ - y0_);
        x0_ -= dx;
        x1_ -= dx;
        y0_ += dy;
        y1_ += dy;
    }
    update();
}

void PlotView::mouseReleaseEvent(QMouseEvent*) {
    if (!dragging_) return;
    dragging_ = false;
    setCursor(Qt::CrossCursor);
    findMarks();
    update();
}

void PlotView::mouseDoubleClickEvent(QMouseEvent*) {
    home();
    update();
}

void PlotView::wheelEvent(QWheelEvent* e) {
    const double k = std::pow(1.0016, -e->angleDelta().y());
    const double w = (x1_ - x0_) * k, h = (y1_ - y0_) * k;
    if (w > 1e-6 && w < 1e8 && h > 1e-9 && h < 1e12) {
        const double fx = e->position().x() / width(), fy = 1 - e->position().y() / height();
        const double cx = x0_ + fx * (x1_ - x0_), cy = y0_ + fy * (y1_ - y0_);
        x0_ = cx - fx * w;
        x1_ = x0_ + w;
        y0_ = cy - fy * h;
        y1_ = y0_ + h;
        findMarks();
        update();
    }
    e->accept();
}

void PlotView::leaveEvent(QEvent*) {
    over_ = false;
    update();
}
