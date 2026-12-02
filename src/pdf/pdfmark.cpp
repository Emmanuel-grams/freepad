#include "pdfmark.h"

#include <QCache>
#include <QGlyphRun>
#include <QPainter>
#include <QRawFont>
#include <QTextLayout>
#include <QTextOption>
#include <atomic>
#include <cmath>

namespace pdf {
namespace {
constexpr double UNIT = 100;  // letters are laid out this big, then made smaller

struct Lines {
    QPainterPath path;
    double width = 0, height = 0;
};

Lines setText(const Mark& m, double width, bool outlines) {
    Lines r;
    QFont f(m.font.isEmpty() ? QStringLiteral("Arial") : m.font);
    f.setPixelSize(int(UNIT));
    f.setBold(m.bold);
    f.setItalic(m.italic);
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setStyleStrategy(QFont::StyleStrategy(QFont::PreferOutline | QFont::NoSubpixelAntialias));
    const double k = qMax(.5, m.size) / UNIT;
    double y = 0;
    const QFontMetricsF fm(f);
    const auto paras = m.text.split('\n');
    for (const QString& para : paras) {
        if (para.isEmpty()) {
            y += fm.lineSpacing();
            continue;
        }
        QTextLayout l(para, f);
        QTextOption o(m.align == 1 ? Qt::AlignHCenter : m.align == 2 ? Qt::AlignRight : Qt::AlignLeft);
        o.setWrapMode(width > 0 ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::NoWrap);
        o.setUseDesignMetrics(true);
        l.setTextOption(o);
        l.beginLayout();
        for (;;) {
            QTextLine line = l.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(width > 0 ? qMax(UNIT / 4, width / k) : 1e6);
            line.setPosition({0, y});
            y += line.height();
            r.width = qMax(r.width, line.naturalTextWidth() * k);
        }
        l.endLayout();
        if (!outlines) continue;
        for (const QGlyphRun& g : l.glyphRuns()) {
            const QRawFont raw = g.rawFont();
            const auto idx = g.glyphIndexes();
            const auto pos = g.positions();
            for (int i = 0; i < idx.size() && i < pos.size(); ++i) r.path.addPath(raw.pathForGlyph(idx[i]).translated(pos[i]));
        }
    }
    r.height = y * k;
    r.path = QTransform::fromScale(k, k).map(r.path);
    r.path.setFillRule(Qt::WindingFill);
    return r;
}

double pad(const Mark& m) { return m.frame ? qMax(2., m.width + 2) : 2; }

QPainterPath arrowHead(QPointF from, QPointF to, double w) {
    QPainterPath p;
    const double a = std::atan2(to.y() - from.y(), to.x() - from.x()), len = qMax(7., w * 4.2);
    auto at = [&](double off) { return to - QPointF(std::cos(a + off), std::sin(a + off)) * len; };
    p.moveTo(at(.5));
    p.lineTo(to);
    p.lineTo(at(-.5));
    return p;
}
}  // namespace

bool Mark::operator==(const Mark& o) const {
    return id == o.id && kind == o.kind && box == o.box && angle == o.angle && lines == o.lines && color == o.color && fill == o.fill && width == o.width && opacity == o.opacity && frame == o.frame && text == o.text &&
           font == o.font && size == o.size && bold == o.bold && italic == o.italic && align == o.align && image == o.image && author == o.author && made == o.made;
}

quint64 freshId() {
    static std::atomic<quint64> n{1};
    return n++;
}

const QImage& pictureOf(const QByteArray& b) {
    static QCache<size_t, QImage> cache(64 * 1024);  // in KB
    static const QImage none;
    const size_t k = qHash(b);
    if (QImage* i = cache.object(k)) return *i;
    auto* i = new QImage(QImage::fromData(b));
    if (i->isNull()) {
        delete i;
        return none;
    }
    const int kb = int(qBound(qsizetype(1), i->sizeInBytes() / 1024, qsizetype(60 * 1024)));
    if (!cache.insert(k, i, kb)) return none;
    return *cache.object(k);
}

QPainterPath smooth(const QPolygonF& l) {
    QPainterPath p;
    if (l.isEmpty()) return p;
    p.moveTo(l[0]);
    if (l.size() == 1) {
        p.lineTo(l[0] + QPointF(.01, 0));
        return p;
    }
    if (l.size() == 2) {
        p.lineTo(l[1]);
        return p;
    }
    for (int i = 1; i < l.size() - 1; ++i) {
        const QPointF end = i == l.size() - 2 ? l[i + 1] : (l[i] + l[i + 1]) / 2;
        p.quadTo(l[i], end);
    }
    return p;
}

QTransform placed(const Mark& m) {
    QTransform t;
    if (m.angle == 0) return t;
    const QPointF c = m.box.center();
    t.translate(c.x(), c.y());
    t.rotate(m.angle);
    t.translate(-c.x(), -c.y());
    return t;
}

QVector<Piece> look(const Mark& m) {
    QVector<Piece> out;
    auto filled = [&](const QPainterPath& p, const QColor& c, bool multiply = false) {
        Piece x;
        x.path = p;
        x.fill = c;
        x.multiply = multiply;
        out << x;
    };
    auto stroked = [&](const QPainterPath& p, const QColor& c, double w, bool multiply = false, bool round = true) {
        Piece x;
        x.path = p;
        x.stroke = c;
        x.width = w;
        x.multiply = multiply;
        x.round = round;
        out << x;
    };
    switch (m.kind) {
    case Mark::Ink:
    case Mark::Marker: {
        QPainterPath p;
        for (auto& l : m.lines) p.addPath(smooth(l));
        stroked(p, m.color, m.width, m.kind == Mark::Marker);
        break;
    }
    case Mark::Highlight: {
        QPainterPath p;
        p.setFillRule(Qt::WindingFill);
        for (auto& q : m.lines) {
            p.addPolygon(q);
            p.closeSubpath();
        }
        filled(p, m.color, true);
        break;
    }
    case Mark::Underline:
    case Mark::Strike:
    case Mark::Squiggly: {
        QPainterPath p;
        double w = 1;
        for (auto& q : m.lines) {
            if (q.size() < 4) continue;
            const QPointF down = q[3] - q[0];
            const double h = std::hypot(down.x(), down.y());
            w = qBound(.5, h * .06, 4.);
            const double at = m.kind == Mark::Strike ? .58 : .94;
            const QPointF a = q[0] + down * at, b = q[1] + (q[2] - q[1]) * at;
            p.moveTo(a);
            if (m.kind != Mark::Squiggly) {
                p.lineTo(b);
            } else {
                const QPointF run = b - a;
                const double len = std::hypot(run.x(), run.y());
                const int n = qBound(1, int(len / qMax(1.5, h * .14)), 2000);
                for (int i = 1; i <= n; ++i) p.lineTo(a + run * (double(i) / n) + down * (i % 2 ? -.07 : .04));
            }
        }
        stroked(p, m.color, w, false, false);
        break;
    }
    case Mark::Rect:
    case Mark::Oval: {
        QPainterPath p;
        const double in = m.width / 2;
        const QRectF r = m.box.adjusted(in, in, -in, -in).normalized();
        if (m.kind == Mark::Rect) p.addRect(r);
        else p.addEllipse(r);
        p = placed(m).map(p);
        if (m.fill.isValid()) filled(p, m.fill);
        if (m.width > 0) stroked(p, m.color, m.width, false, false);
        break;
    }
    case Mark::Line:
    case Mark::Arrow: {
        if (m.lines.isEmpty() || m.lines[0].size() < 2) break;
        QPainterPath p;
        p.moveTo(m.lines[0][0]);
        p.lineTo(m.lines[0][1]);
        if (m.kind == Mark::Arrow) p.addPath(arrowHead(m.lines[0][0], m.lines[0][1], m.width));
        stroked(p, m.color, m.width);
        break;
    }
    case Mark::Text: {
        const QTransform t = placed(m);
        QPainterPath b;
        const double in = m.frame ? m.width / 2 : 0;
        b.addRect(m.box.adjusted(in, in, -in, -in));
        if (m.fill.isValid()) filled(t.map(b), m.fill);
        if (m.frame && m.width > 0) stroked(t.map(b), m.color, m.width, false, false);
        const double d = pad(m);
        const Lines l = setText(m, m.box.width() - 2 * d, true);
        if (!l.path.isEmpty()) filled(t.map(l.path.translated(m.box.left() + d, m.box.top() + d)), m.color);
        break;
    }
    case Mark::Note: {
        const QRectF r = m.box.adjusted(.7, .7, -.7, -.7);
        QPainterPath p;
        p.addRoundedRect(r, 3.5, 3.5);
        filled(p, m.color);
        const QColor ink = qGray(m.color.rgb()) > 120 ? QColor(40, 40, 40) : QColor(250, 250, 250);
        stroked(p, m.color.darker(150), .8);
        QPainterPath l;
        for (int i = 0; i < 3; ++i) {
            const double y = r.top() + r.height() * (.3 + i * .21);
            l.moveTo(r.left() + r.width() * .22, y);
            l.lineTo(r.left() + r.width() * (i == 2 ? .58 : .78), y);
        }
        stroked(l, ink, 1.1);
        break;
    }
    case Mark::Picture: {
        Piece x;
        x.image = m.image;
        QTransform t = placed(m);
        x.at = QTransform(m.box.width(), 0, 0, m.box.height(), m.box.left(), m.box.top()) * t;
        out << x;
        break;
    }
    case Mark::Cover:
    case Mark::Black: {
        QPainterPath p;
        p.addRect(m.box);
        filled(placed(m).map(p), m.kind == Mark::Black ? QColor(Qt::black) : m.fill.isValid() ? m.fill : QColor(Qt::white));
        break;
    }
    case Mark::Link:
    case Mark::Kept: break;
    }
    return out;
}

void paint(QPainter* p, const Mark& m) {
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    const double all = p->opacity();
    for (const Piece& x : look(m)) {
        p->setOpacity(all * m.opacity);
        p->setCompositionMode(x.multiply ? QPainter::CompositionMode_Multiply : QPainter::CompositionMode_SourceOver);
        if (!x.image.isEmpty()) {
            const QImage& i = pictureOf(x.image);
            if (i.isNull()) continue;
            p->save();
            p->setTransform(x.at, true);
            p->drawImage(QRectF(0, 0, 1, 1), i);
            p->restore();
            continue;
        }
        p->setBrush(x.fill.isValid() ? QBrush(x.fill) : QBrush(Qt::NoBrush));
        p->setPen(x.stroke.isValid() && x.width > 0 ? QPen(x.stroke, x.width, Qt::SolidLine, x.round ? Qt::RoundCap : Qt::FlatCap, x.round ? Qt::RoundJoin : Qt::MiterJoin) : QPen(Qt::NoPen));
        p->drawPath(x.path);
    }
    p->restore();
}

QRectF bounds(const Mark& m) {
    if (m.boxed()) return placed(m).mapRect(m.box);
    QRectF r;
    for (auto& l : m.lines) r = r.isNull() ? l.boundingRect() : r.united(l.boundingRect().adjusted(0, 0, 1e-6, 1e-6));
    const double w = m.onText() ? 1 : m.ends() ? (m.kind == Mark::Arrow ? qMax(7., m.width * 4.2) : m.width) : m.width / 2 + .5;
    return r.adjusted(-w, -w, w, w);
}

bool touches(const Mark& m, QPointF at, double near) {
    if (!bounds(m).adjusted(-near, -near, near, near).contains(at)) return false;
    if (m.boxed()) {
        const QPointF q = placed(m).inverted().map(at);
        if (!m.box.adjusted(-near, -near, near, near).contains(q)) return false;
        if ((m.kind == Mark::Rect || m.kind == Mark::Oval) && !m.fill.isValid()) {
            const double in = near + m.width;
            if (m.kind == Mark::Rect) return !m.box.adjusted(in, in, -in, -in).contains(q) || m.box.width() < 2 * in || m.box.height() < 2 * in;
            const QPointF c = m.box.center();
            const double rx = m.box.width() / 2, ry = m.box.height() / 2;
            if (rx < in || ry < in) return true;
            auto inside = [&](double a, double b) { return std::pow((q.x() - c.x()) / a, 2) + std::pow((q.y() - c.y()) / b, 2) <= 1; };
            return inside(rx + near, ry + near) && !inside(rx - in, ry - in);
        }
        return true;
    }
    if (m.onText()) {
        for (auto& q : m.lines)
            if (q.boundingRect().adjusted(-near / 2, -near / 2, near / 2, near / 2).contains(at)) return true;
        return false;
    }
    const double d = near + m.width / 2;
    for (auto& l : m.lines) {
        if (l.size() == 1 && std::hypot(l[0].x() - at.x(), l[0].y() - at.y()) <= d) return true;
        for (int i = 0; i + 1 < l.size(); ++i) {
            const QPointF a = l[i], v = l[i + 1] - a;
            const double n = QPointF::dotProduct(v, v), t = n > 0 ? qBound(0., QPointF::dotProduct(at - a, v) / n, 1.) : 0;
            const QPointF o = a + v * t - at;
            if (std::hypot(o.x(), o.y()) <= d) return true;
        }
    }
    return false;
}

void moveBy(Mark* m, QPointF d) {
    m->box.translate(d);
    for (auto& l : m->lines) l.translate(d);
}

void scaleTo(Mark* m, const QRectF& from, const QRectF& to) {
    const double sx = from.width() > .01 ? to.width() / from.width() : 1, sy = from.height() > .01 ? to.height() / from.height() : 1;
    auto map = [&](QPointF p) { return QPointF(to.left() + (p.x() - from.left()) * sx, to.top() + (p.y() - from.top()) * sy); };
    m->box = QRectF(map(m->box.topLeft()), map(m->box.bottomRight())).normalized();
    for (auto& l : m->lines)
        for (auto& p : l) p = map(p);
}

double textHeight(const Mark& m, double width) {
    const double d = pad(m);
    return setText(m, qMax(4., width - 2 * d), false).height + 2 * d;
}
double textWidth(const Mark& m) { return setText(m, 0, false).width + 2 * pad(m) + m.size * .08; }

QByteArray ops(const QPainterPath& path) {
    QByteArray o;
    auto pt = [&](QPointF p) { o += number(std::round(p.x() * 1000) / 1000) + ' ' + number(std::round(p.y() * 1000) / 1000) + ' '; };
    QPointF start, last;
    bool open = false;
    auto close = [&] {
        if (open && last == start) o += "h\n";
        open = false;
    };
    for (int i = 0; i < path.elementCount(); ++i) {
        const auto e = path.elementAt(i);
        switch (e.type) {
        case QPainterPath::MoveToElement:
            close();
            pt(e);
            o += "m\n";
            start = last = e;
            break;
        case QPainterPath::LineToElement:
            pt(e);
            o += "l\n";
            last = e;
            open = true;
            break;
        case QPainterPath::CurveToElement:
            if (i + 2 < path.elementCount()) {
                pt(e);
                pt(path.elementAt(i + 1));
                pt(path.elementAt(i + 2));
                o += "c\n";
                last = path.elementAt(i + 2);
                open = true;
                i += 2;
            }
            break;
        default: break;
        }
    }
    close();
    return o;
}

QByteArray rgb(const QColor& c, bool stroke) { return number(c.redF()) + ' ' + number(c.greenF()) + ' ' + number(c.blueF()) + (stroke ? " RG\n" : " rg\n"); }
}  // namespace pdf
