#include "mathview.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

#include "../theme.h"

using cas::T;
using cas::Tree;

namespace mathtype {
namespace {
QFont fontOf(double px, bool italic, bool sans = false) {
    QFont f(sans ? "Segoe UI" : "Cambria");
    f.setPixelSize(std::max(5, int(std::lround(px))));
    f.setItalic(italic);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

struct Setter {
    QColor c;
    bool comma;

    Box text(const QString& s, double px, bool italic, bool sans = false) const {
        const QFont f = fontOf(px, italic, sans);
        const QFontMetricsF fm(f);
        Box b;
        // a slanting letter leans out of its box
        const double lean = italic && !s.isEmpty() ? std::max(0.0, fm.boundingRect(s).right() - fm.horizontalAdvance(s)) : 0;
        b.w = fm.horizontalAdvance(s) + lean;
        b.up = px * .74;
        b.down = px * .22;
        b.draw = [s, f, col = c](QPainter& p, QPointF at) {
            p.setFont(f);
            p.setPen(col);
            p.drawText(at, s);
        };
        return b;
    }

    static Box row(const QVector<Box>& l, double gap = 0) {
        Box b;
        for (int i = 0; i < l.size(); ++i) {
            b.w += l[i].w + (i ? gap : 0);
            b.up = std::max(b.up, l[i].up);
            b.down = std::max(b.down, l[i].down);
        }
        b.draw = [l, gap](QPainter& p, QPointF at) {
            for (auto& x : l) {
                if (x.draw) x.draw(p, at);
                at.rx() += x.w + gap;
            }
        };
        return b;
    }

    static Box space(double w) {
        Box b;
        b.w = w;
        return b;
    }

    Box brackets(const Box& in, double px, QChar kind = '(') const {
        const double h = in.up + in.down, side = kind == '|' ? px * .28 : std::min(px * .42, px * .22 + h * .09), pad = px * .05;
        Box b;
        b.w = in.w + 2 * side;
        b.up = in.up + pad;
        b.down = in.down + pad;
        b.draw = [=, col = c, box = in, up = b.up, down = b.down](QPainter& p, QPointF at) {
            QPen pen(col, std::max(1.1, px / 15), Qt::SolidLine, Qt::RoundCap);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            const double top = at.y() - up, bottom = at.y() + down, l = at.x() + side * .25, r = at.x() + side * .8;
            if (kind == '|') {
                p.drawLine(QPointF(at.x() + side / 2, top), QPointF(at.x() + side / 2, bottom));
                p.drawLine(QPointF(at.x() + side * 1.5 + box.w, top), QPointF(at.x() + side * 1.5 + box.w, bottom));
            } else if (kind == '(') {
                QPainterPath a;
                a.moveTo(r, top);
                a.quadTo(l - side * .25, (top + bottom) / 2, r, bottom);
                p.drawPath(a);
                const double m = at.x() + side + box.w / 2;
                QPainterPath z;
                z.moveTo(2 * m - r, top);
                z.quadTo(2 * m - (l - side * .25), (top + bottom) / 2, 2 * m - r, bottom);
                p.drawPath(z);
            }
            if (box.draw) box.draw(p, QPointF(at.x() + side, at.y()));
        };
        return b;
    }

    Box fraction(const Box& n, const Box& d, double px) const {
        const double axis = px * .26, gap = px * .17, line = std::max(1.0, px / 17), pad = px * .12;
        Box b;
        b.w = std::max(n.w, d.w) + 2 * pad;
        b.up = axis + gap + n.down + n.up;
        b.down = d.up + d.down + gap - axis;
        b.draw = [=, col = c](QPainter& p, QPointF at) {
            if (n.draw) n.draw(p, QPointF(at.x() + (b.w - n.w) / 2, at.y() - axis - gap - n.down));
            if (d.draw) d.draw(p, QPointF(at.x() + (b.w - d.w) / 2, at.y() - axis + gap + d.up));
            p.fillRect(QRectF(at.x() + pad * .3, at.y() - axis - line / 2, b.w - pad * .6, line), col);
        };
        return b;
    }

    Box raised(const Box& base, const Box& e, double px) const {
        const double shift = std::max(px * .36, base.up - px * .34);
        Box b;
        b.w = base.w + px * .04 + e.w;
        b.up = std::max(base.up, shift + e.up);
        b.down = std::max(base.down, e.down - shift);
        b.draw = [=](QPainter& p, QPointF at) {
            if (base.draw) base.draw(p, at);
            if (e.draw) e.draw(p, QPointF(at.x() + base.w + px * .04, at.y() - shift));
        };
        return b;
    }

    Box lowered(const Box& base, const Box& e, double px) const {
        const double shift = px * .2;
        Box b;
        b.w = base.w + e.w;
        b.up = base.up;
        b.down = std::max(base.down, shift + e.down);
        b.draw = [=](QPainter& p, QPointF at) {
            if (base.draw) base.draw(p, at);
            if (e.draw) e.draw(p, QPointF(at.x() + base.w, at.y() + shift));
        };
        return b;
    }

    Box root(const Box& in, const Box* index, double px) const {
        const double line = std::max(1.0, px / 17), gap = px * .12, tick = px * .48;
        const double lead = index ? std::max(0.0, index->w - tick * .45) : 0;
        Box b;
        b.w = lead + tick + in.w + px * .12;
        b.up = in.up + gap + line;
        b.down = in.down + px * .03;
        Box idx;
        if (index) {
            idx = *index;
            b.up = std::max(b.up, in.up * .55 + idx.up + idx.down);
        }
        const bool has = index;
        b.draw = [=, col = c](QPainter& p, QPointF at) {
            const double x = at.x() + lead, top = at.y() - in.up - gap, bottom = at.y() + in.down;
            QPen pen(col, line, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
            QPainterPath a;
            a.moveTo(x, at.y() - px * .2);
            a.lineTo(x + tick * .22, at.y() - px * .28);
            a.lineTo(x + tick * .52, bottom);
            a.lineTo(x + tick * .92, top);
            a.lineTo(x + tick + in.w + px * .1, top);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPath(a);
            if (has && idx.draw) idx.draw(p, QPointF(x + tick * .4 - idx.w, at.y() - in.up * .5));
            if (in.draw) in.draw(p, QPointF(x + tick, at.y()));
        };
        return b;
    }

    // ∫, Σ with what is above and below
    Box sign(const QString& s, double px, const Box* below, const Box* above, bool beside) const {
        const double big = px * (beside ? 1.75 : 1.5);
        QFont f("Cambria Math");
        f.setPixelSize(int(big));
        QPainterPath g;
        g.addText(0, 0, f, s);
        const QRectF r = g.boundingRect();
        g.translate(-r.left(), -r.center().y());
        const double axis = px * .26, h = r.height() / 2;
        Box lo, hi;
        if (below) lo = *below;
        if (above) hi = *above;
        Box b;
        if (beside) {
            b.w = r.width() + std::max(lo.w, hi.w) + px * .12;
            b.up = axis + h + (above ? hi.up * .4 : 0);
            b.down = h - axis + (below ? lo.down + lo.up * .3 : 0);
        } else {
            b.w = std::max({r.width(), lo.w, hi.w}) + px * .12;
            b.up = axis + h + (above ? hi.up + hi.down + px * .08 : 0);
            b.down = h - axis + (below ? lo.up + lo.down + px * .08 : 0);
        }
        b.draw = [=, col = c](QPainter& p, QPointF at) {
            p.save();
            p.translate(at.x() + (beside ? 0 : (b.w - px * .12 - r.width()) / 2), at.y() - axis);
            p.fillPath(g, col);
            p.restore();
            if (beside) {
                if (lo.draw) lo.draw(p, QPointF(at.x() + r.width() * .62, at.y() - axis + h + lo.up * .3));
                if (hi.draw) hi.draw(p, QPointF(at.x() + r.width() + px * .04, at.y() - axis - h + hi.up * .6));
            } else {
                const double m = at.x() + (b.w - px * .12) / 2;
                if (lo.draw) lo.draw(p, QPointF(m - lo.w / 2, at.y() - axis + h + px * .08 + lo.up));
                if (hi.draw) hi.draw(p, QPointF(m - hi.w / 2, at.y() - axis - h - px * .08 - hi.down));
            }
        };
        return b;
    }

    static int level(const T& t) {
        switch (t->k) {
        case Tree::Rel: return 0;
        case Tree::Add:
        case Tree::PlusMinus:
        case Tree::Neg: return 1;
        case Tree::Mul: return t->a.size() == 1 ? level(t->a[0]) : 2;
        case Tree::Div: return 3;  // the line holds it together
        case Tree::Integral:
        case Tree::Derivative:
        case Tree::Sum:
        case Tree::Product:
        case Tree::Lim: return 2;
        case Tree::Pow:
        case Tree::Fact:
        case Tree::Percent: return 4;
        default: return 5;
        }
    }

    Box at(const T& t, int least, double px, int depth) const {
        const Box b = set(t, px, depth);
        return level(t) < least ? brackets(b, px) : b;
    }

    Box op(const QString& s, double px) const { return row({space(px * .22), text(s, px, false), space(px * .22)}); }

    Box set(const T& t, double px, int depth) const {
        if (!t) return {};
        const double small = std::max(px * .68, 9.0);
        switch (t->k) {
        case Tree::Number: {
            QString s = t->s;
            if (comma) s.replace('.', ',');
            return text(s, px, false);
        }
        case Tree::Name: {
            const int u = int(t->s.indexOf('_'));
            if (u > 0) return lowered(text(t->s.left(u), px, true), text(t->s.mid(u + 1), small, false), px);
            return text(t->s, px, t->s.size() == 1);
        }
        case Tree::Const: return text(t->s == "pi" ? QStringLiteral("π") : t->s == "inf" ? QStringLiteral("∞") : t->s, px, t->s == "e" || t->s == "i");
        case Tree::Unit: return text(t->s, px, false);
        case Tree::Text: return text(t->s, px * .92, false, true);
        case Tree::Add: {
            QVector<Box> l;
            for (int i = 0; i < t->a.size(); ++i) {
                const T& x = t->a[i];
                if (x->k == Tree::Neg) {
                    l << (i ? op(QStringLiteral("−"), px) : text(QStringLiteral("−"), px, false));
                    l << at(x->a[0], 2, px, depth);
                } else {
                    if (i) l << op("+", px);
                    l << at(x, i ? 2 : 1, px, depth);
                }
            }
            return row(l);
        }
        case Tree::PlusMinus:
            if (t->a.size() == 1) return row({text(QStringLiteral("±"), px, false), at(t->a[0], 2, px, depth)});
            return row({at(t->a[0], 1, px, depth), op(QStringLiteral("±"), px), at(t->a[1], 2, px, depth)});
        case Tree::Neg: return row({text(QStringLiteral("−"), px, false), at(t->a[0], 2, px, depth)});
        case Tree::Mul: {
            if (t->s == "quantity") return row({at(t->a[0], 2, px, depth), space(px * .2), set(t->a[1], px, depth)});
            if (t->s == "mixed") return row({set(t->a[0], px, depth), space(px * .08), set(t->a[1], px * .9, depth)});
            if (t->s == "of") return row({at(t->a[0], 2, px, depth), space(px * .25), text("of", px * .92, false, true), space(px * .25), at(t->a[1], 2, px, depth)});
            QVector<Box> l;
            for (int i = 0; i < t->a.size(); ++i) {
                const T& x = t->a[i];
                if (i) {
                    if (t->dot) l << op(QStringLiteral("·"), px);
                    else if (x->k == Tree::Number) l << op(QStringLiteral("·"), px);
                    else l << space(x->k == Tree::Fn || t->a[i - 1]->k == Tree::Fn || t->a[i - 1]->k == Tree::Root ? px * .18 : px * .06);
                }
                l << at(x, i ? 3 : 2, px, depth);
            }
            return row(l);
        }
        case Tree::Div: {
            if (t->s == "units") return row({set(t->a[0], px, depth), text("/", px, false), at(t->a[1], 4, px, depth)});
            const double p = depth ? std::max(px * .86, 9.0) : px;
            return fraction(set(t->a[0], p, depth + 1), set(t->a[1], p, depth + 1), px);
        }
        case Tree::Pow: {
            const T& b = t->a[0];
            if (b->k == Tree::Fn && b->a.size() == 1) {  // sin²(x)
                return row({raised(text(name(b->s), px, false), set(t->a[1], small, depth + 1), px), brackets(set(b->a[0], px, depth), px)});
            }
            const Box base = level(b) <= 4 ? brackets(set(b, px, depth), px) : set(b, px, depth);
            return raised(base, set(t->a[1], small, depth + 1), px);
        }
        case Tree::Root: {
            const Box in = set(t->a[0], px, depth);
            if (t->a.size() == 1) return root(in, nullptr, px);
            const Box idx = set(t->a[1], std::max(px * .58, 8.0), depth + 1);
            return root(in, &idx, px);
        }
        case Tree::Fn:
        case Tree::Call: {
            if (t->s == "points") {
                QVector<Box> l;
                for (int i = 0; i < t->a.size(); ++i) {
                    if (i) l << text(", ", px, false);
                    QVector<Box> in;
                    for (int k = 0; k < t->a[i]->a.size(); ++k) {
                        if (k) in << text(comma ? "; " : ", ", px, false);
                        in << set(t->a[i]->a[k], px, depth);
                    }
                    l << brackets(row(in), px);
                }
                return row(l);
            }
            if (t->s == "ncr" && t->a.size() == 2) {
                const Box n = set(t->a[0], small, depth + 1), k = set(t->a[1], small, depth + 1);
                Box b;
                b.w = std::max(n.w, k.w);
                b.up = px * .26 + n.height() + px * .06;
                b.down = k.height() - px * .26 + px * .06;
                b.draw = [=](QPainter& p, QPointF at) {
                    n.draw(p, QPointF(at.x() + (b.w - n.w) / 2, at.y() - px * .3 - n.down));
                    k.draw(p, QPointF(at.x() + (b.w - k.w) / 2, at.y() - px * .2 + k.up));
                };
                return brackets(b, px);
            }
            if (t->s == "log" && t->a.size() == 2) return row({lowered(text("log", px, false), set(t->a[0], small, depth + 1), px), brackets(set(t->a[1], px, depth), px)});
            QVector<Box> in;
            for (int i = 0; i < t->a.size(); ++i) {
                if (i) in << text(comma ? "; " : ", ", px, false);
                in << set(t->a[i], px, depth);
            }
            return row({text(name(t->s), px, t->k == Tree::Call), brackets(row(in), px)});
        }
        case Tree::Fact: return row({at(t->a[0], 5, px, depth), text("!", px, false)});
        case Tree::Percent: return row({at(t->a[0], 4, px, depth), space(px * .12), text("%", px, false)});
        case Tree::Degree: return row({at(t->a[0], 4, px, depth), text(QStringLiteral("°"), px, false)});
        case Tree::Abs: return brackets(set(t->a[0], px, depth), px, '|');
        case Tree::Paren: return t->s == "quantity" ? set(t->a[0], px, depth) : brackets(set(t->a[0], px, depth), px);
        case Tree::Rel: {
            static const QHash<QString, QString> h = {{"<=", "≤"}, {">=", "≥"}, {"!=", "≠"}};
            return row({set(t->a[0], px, depth), op(h.value(t->s, t->s), px), space(px * .02), set(t->a[1], px, depth)});
        }
        case Tree::Matrix: {
            QVector<QVector<Box>> cells;
            QVector<double> wide, up, down;
            const double small2 = t->a.size() > 5 ? std::max(px * .8, 10.0) : px;
            for (auto& r : t->a) {
                QVector<Box> l;
                double u = small2 * .74, d = small2 * .22;
                for (int j = 0; j < r->a.size(); ++j) {
                    l << set(r->a[j], small2, depth + 1);
                    if (j >= wide.size()) wide << 0;
                    wide[j] = std::max(wide[j], l.last().w);
                    u = std::max(u, l.last().up);
                    d = std::max(d, l.last().down);
                }
                cells << l;
                up << u;
                down << d;
            }
            const double gapX = px * .75, gapY = px * .3;
            double w = 0, h = 0;
            for (double x : std::as_const(wide)) w += x;
            w += gapX * std::max<qsizetype>(0, wide.size() - 1);
            for (int i = 0; i < up.size(); ++i) h += up[i] + down[i] + (i ? gapY : 0);
            Box b;
            b.w = w;
            b.up = h / 2 + px * .26;
            b.down = h / 2 - px * .26;
            b.draw = [=](QPainter& p, QPointF at) {
                double y = at.y() - b.up;
                for (int i = 0; i < cells.size(); ++i) {
                    double x = at.x();
                    for (int j = 0; j < cells[i].size(); ++j) {
                        if (cells[i][j].draw) cells[i][j].draw(p, QPointF(x + (wide[j] - cells[i][j].w) / 2, y + up[i]));
                        x += wide[j] + gapX;
                    }
                    y += up[i] + down[i] + gapY;
                }
            };
            return brackets(b, px);
        }
        case Tree::List: {
            if (t->s == "system") {
                QVector<Box> l;
                double w = 0, h = 0;
                for (auto& x : t->a) {
                    l << set(x, px, depth);
                    w = std::max(w, l.last().w);
                    h += l.last().height() + px * .3;
                }
                h -= px * .3;
                Box b;
                const double side = px * .5;
                b.w = w + side;
                b.up = h / 2 + px * .26;
                b.down = h / 2 - px * .26;
                b.draw = [=, col = c](QPainter& p, QPointF at) {
                    double y = at.y() - b.up;
                    const double top = y, bottom = y + h, mid = (top + bottom) / 2, x = at.x() + side * .5, k = side * .3;
                    QPainterPath br;
                    br.moveTo(x + k, top);
                    br.quadTo(x, top, x, top + k);
                    br.lineTo(x, mid - k);
                    br.quadTo(x, mid, x - k, mid);
                    br.quadTo(x, mid, x, mid + k);
                    br.lineTo(x, bottom - k);
                    br.quadTo(x, bottom, x + k, bottom);
                    p.setPen(QPen(col, std::max(1.0, px / 16)));
                    p.setBrush(Qt::NoBrush);
                    p.drawPath(br);
                    for (auto& z : l) {
                        z.draw(p, QPointF(at.x() + side + px * .1, y + z.up));
                        y += z.height() + px * .3;
                    }
                };
                return b;
            }
            QVector<Box> l;
            for (int i = 0; i < t->a.size(); ++i) {
                if (i) l << (t->s == "or" ? space(px * 1.1) : text(comma ? "; " : ", ", px, false));
                l << set(t->a[i], px, depth);
            }
            return row(l);
        }
        case Tree::Integral: {
            Box lo, hi;
            const bool limits = t->a.size() == 4;
            if (limits) {
                lo = set(t->a[2], small, depth + 1);
                hi = set(t->a[3], small, depth + 1);
            }
            return row({sign(QStringLiteral("∫"), px, limits ? &lo : nullptr, limits ? &hi : nullptr, true), at(t->a[0], 2, px, depth), space(px * .2), text("d", px, false), set(t->a[1], px, depth)});
        }
        case Tree::Derivative: return row({fraction(text("d", px * .9, false), row({text("d", px * .9, false), set(t->a[1], px * .9, depth)}), px), space(px * .12), at(t->a[0], 3, px, depth)});
        case Tree::Sum:
        case Tree::Product: {
            const Box lo = row({set(t->a[1], small, depth + 1), text("=", small, false), set(t->a[2], small, depth + 1)}), hi = set(t->a[3], small, depth + 1);
            return row({sign(t->k == Tree::Sum ? QStringLiteral("∑") : QStringLiteral("∏"), px, &lo, &hi, false), at(t->a[0], 2, px, depth)});
        }
        case Tree::Lim: {
            const Box top = text("lim", px, false);
            const Box under = row({set(t->a[1], small, depth + 1), text(QStringLiteral("→"), small, false), set(t->a[2], small, depth + 1), text(t->s, small, false)}, small * .12);
            Box b;
            b.w = std::max(top.w, under.w);
            b.up = top.up;
            b.down = top.down + under.up + under.down;
            b.draw = [=](QPainter& p, QPointF at) {
                top.draw(p, QPointF(at.x() + (b.w - top.w) / 2, at.y()));
                under.draw(p, QPointF(at.x() + (b.w - under.w) / 2, at.y() + top.down + under.up * .9));
            };
            return row({b, space(px * .2), at(t->a[0], 2, px, depth)});
        }
        default: return text("?", px, false);
        }
    }

    static QString name(const QString& f) {
        static const QHash<QString, QString> h = {{"asin", "arcsin"}, {"acos", "arccos"}, {"atan", "arctan"}, {"log2", "log₂"}, {"npr", "nPr"}, {"stdev", "σ"}};
        return h.value(f, f);
    }
};
}  // namespace

Box layout(const T& t, double px, const QColor& c, bool comma) { return Setter{c, comma}.set(t, px, 0); }
}  // namespace mathtype

// ---------------------------------------------------------------- a widget of it
MathView::MathView(QWidget* parent) : QWidget(parent) {
    color_ = [] { return theme::t().text; };
    QSizePolicy p(QSizePolicy::Preferred, QSizePolicy::Preferred);
    p.setHeightForWidth(true);
    setSizePolicy(p);
}

void MathView::setMath(const T& t, double px, bool comma) {
    t_ = t;
    px_ = px;
    comma_ = comma;
    cas::Options o;
    o.decimalComma = comma;
    const QString s = t ? cas::plain(t, o) : QString();
    setAccessibleName(s);
    setToolTip(s.size() > 40 ? s.left(600) : QString());
    updateGeometry();
    update();
}

void MathView::setColor(const std::function<QColor()>& c) {
    color_ = c;
    update();
}

mathtype::Box MathView::box(double width) const {
    if (!t_) return {};
    mathtype::Box b = mathtype::layout(t_, px_, color_(), comma_);
    // smaller when there isn't room; solutions below each other
    if (b.w > width && t_->k == Tree::List && (t_->s == "or" || t_->s.isEmpty()) && t_->a.size() > 1) {
        QVector<mathtype::Box> l;
        double w = 0, h = 0;
        for (auto& x : t_->a) {
            l << mathtype::layout(x, px_, color_(), comma_);
            w = std::max(w, l.last().w);
            h += l.last().height() + px_ * .3;
        }
        mathtype::Box v;
        v.w = w;
        v.up = l[0].up;
        v.down = h - px_ * .3 - v.up;
        const double gap = px_ * .3;
        v.draw = [l, gap, up = v.up](QPainter& p, QPointF at) {
            double y = at.y() - up;
            for (auto& x : l) {
                x.draw(p, QPointF(at.x(), y + x.up));
                y += x.height() + gap;
            }
        };
        b = v;
    }
    for (double px = px_ * .88; b.w > width && px > px_ * .55 && px > 9; px *= .88) b = mathtype::layout(t_, px, color_(), comma_);
    return b;
}

QStringList MathView::wrapped(double width) const {
    cas::Options o;
    o.decimalComma = comma_;
    const QString s = t_ ? cas::plain(t_, o) : QString();
    const QFontMetricsF fm(theme::font(theme::Type::Body));
    QStringList out;
    QString line;
    for (QChar c : s) {
        if (fm.horizontalAdvance(line + c) > width && !line.isEmpty()) {
            out << line;
            line.clear();
        }
        line += c;
        if (out.size() > 60) break;
    }
    if (!line.isEmpty()) out << line;
    return out;
}

QSize MathView::sizeHint() const {
    const auto b = t_ ? mathtype::layout(t_, px_, Qt::black, comma_) : mathtype::Box();
    return QSize(int(std::ceil(std::min(b.w, 520.0))) + 2, heightForWidth(int(std::min(b.w + 2, 520.0))));
}

QSize MathView::minimumSizeHint() const { return QSize(40, int(px_ * 1.2)); }

int MathView::heightForWidth(int w) const {
    const auto b = box(w - 2);
    if (b.w > w) return int(wrapped(w - 2).size() * QFontMetricsF(theme::font(theme::Type::Body)).lineSpacing()) + 4;
    return int(std::ceil(std::max(b.height(), px_ * 1.1))) + 4;
}

void MathView::paintEvent(QPaintEvent*) {
    if (!t_) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto b = box(width() - 2);
    if (b.w > width()) {  // as text
        p.setFont(theme::font(theme::Type::Body));
        p.setPen(color_());
        double y = 2;
        const QFontMetricsF fm(p.font());
        for (auto& l : wrapped(width() - 2)) {
            p.drawText(QPointF(1, y + fm.ascent()), l);
            y += fm.lineSpacing();
        }
        return;
    }
    b.draw(p, QPointF(1, (height() - b.height()) / 2 + b.up));
}
