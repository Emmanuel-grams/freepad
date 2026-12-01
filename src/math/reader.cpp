#include "reader.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QMutex>
#include <QPainter>
#include <QRegularExpression>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <numeric>

#include "engine.h"
#include "formulamodel.h"
#include "mathnet.h"
#include "winwords.h"

namespace reader {
namespace {
// ---------------------------------------------------------------- the small reader, while it is needed
QMutex gate;
std::shared_ptr<const MathNet> net_;
std::atomic<qint64> used{0}, bytes{0};
QString file_;

std::shared_ptr<const MathNet> net() {
    QMutexLocker l(&gate);
    used = QDateTime::currentMSecsSinceEpoch();
    if (!net_) {
        QFile f(file_.isEmpty() ? QStringLiteral(":/math/reader.bin") : file_);
        auto n = std::make_shared<MathNet>();
        if (!f.open(QIODevice::ReadOnly) || !n->load(f.readAll())) return nullptr;
        bytes = n->bytes();
        net_ = n;
    }
    return net_;
}

void later() {
    used = QDateTime::currentMSecsSinceEpoch();
    if (!qApp) return;
    QMetaObject::invokeMethod(qApp, [] {
        QTimer::singleShot(31'000, qApp, [] {
            if (QDateTime::currentMSecsSinceEpoch() - used >= 30'000) unload();
        });
    });
}

// ---------------------------------------------------------------- what hangs together in a picture
struct Part {
    QRect r;
    int px = 0;
};
QVector<Part> parts(const QImage& g, int threshold = 70) {
    const int W = g.width(), H = g.height();
    QVector<int> id(qsizetype(W) * H, -1), up;
    auto root = [&](int i) {
        while (up[i] != i) i = up[i] = up[up[i]];
        return i;
    };
    for (int y = 0; y < H; ++y) {
        const uchar* s = g.constScanLine(y);
        for (int x = 0; x < W; ++x) {
            if (s[x] < threshold) continue;
            int at = -1;
            auto look = [&](int xx, int yy) {
                if (xx < 0 || xx >= W || yy < 0) return;
                const int k = id[qsizetype(yy) * W + xx];
                if (k < 0) return;
                const int r = root(k);
                if (at < 0) at = r;
                else if (r != at) up[std::max(r, at)] = std::min(r, at), at = std::min(r, at);
            };
            look(x - 1, y);
            look(x - 1, y - 1);
            look(x, y - 1);
            look(x + 1, y - 1);
            if (at < 0) {
                at = int(up.size());
                up << at;
            }
            id[qsizetype(y) * W + x] = at;
        }
    }
    QHash<int, Part> h;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            if (const int k = id[qsizetype(y) * W + x]; k >= 0) {
                Part& p = h[root(k)];
                p.r = p.px ? p.r.united(QRect(x, y, 1, 1)) : QRect(x, y, 1, 1);
                ++p.px;
            }
    QVector<Part> out;
    for (auto& p : h)
        if (p.px > 1) out << p;
    std::sort(out.begin(), out.end(), [](const Part& a, const Part& b) { return a.r.x() != b.r.x() ? a.r.x() < b.r.x() : a.r.y() < b.r.y(); });
    return out;
}

// how tall letters and digits are
double typical(const QVector<Part>& all) {
    int most = 0;
    for (auto& p : all)
        if (p.r.width() < 4 * p.r.height()) most = std::max(most, p.r.height());
    QVector<int> h;
    for (auto& p : all)
        if (p.r.width() < 3 * p.r.height() && p.r.height() > .16 * most) h << p.r.height();
    if (h.isEmpty()) {
        for (auto& p : all) h << std::max(p.r.height(), p.r.width() / 2);
        if (h.isEmpty()) return 0;
    }
    std::sort(h.begin(), h.end());
    return h[h.size() / 2];
}

// the same, but of digits rather than of small letters
double tall(const QVector<Part>& all) {
    const double m = typical(all);
    QVector<int> h;
    for (auto& p : all)
        if (p.r.height() <= 2.2 * m && p.r.height() > .5 * m) h << p.r.height();
    std::sort(h.begin(), h.end());
    return h.isEmpty() ? m : h[int(h.size() * .75)];
}

const QSet<QString>& known() {
    static const QSet<QString> k = {"sin", "cos", "tan", "cot", "sec", "csc", "log", "exp", "lim", "min", "max", "arcsin", "arccos", "arctan", "sinh", "cosh", "tanh", "sqrt", "root", "abs", "mod", "det", "gcd", "lcm", "kmh", "mph", "dx", "dy", "dt", "alpha", "beta"};
    return k;
}
bool wordy(const QString& s) {
    static const QRegularExpression w(R"([^\W\d_]{3,})", QRegularExpression::UseUnicodePropertiesOption);
    auto it = w.globalMatch(s);
    while (it.hasNext()) {
        const QString x = it.next().captured().toLower();
        if (known().contains(x)) continue;
        QSet<QChar> letters(x.begin(), x.end());
        if (letters.size() > 1) return true;
    }
    return false;
}

// short words that aren't part of a formula
const QSet<QString>& joins() {
    static const QSet<QString> j = {"is", "of", "to", "as", "at", "if", "by", "it", "we", "an", "or", "what", "ist", "von", "de", "la", "le", "el"};
    return j;
}

// "5 km in mi" without its spaces
QString spaced(const QString& s) {
    static const QRegularExpression units(R"(^([\d.,]+)([a-zA-Z/]+?)in([a-zA-Z/]+)$)");
    const auto m = units.match(QString(s).remove(' '));
    static const QSet<QString> u = {"km", "m", "cm", "mm", "kg", "g", "h", "min", "s", "mph", "km/h", "m/s", "L", "ml", "lb", "ft", "in", "mi", "oz", "yd"};
    if (m.hasMatch() && u.contains(m.captured(2)) && u.contains(m.captured(3))) return m.captured(1) + " " + m.captured(2) + " in " + m.captured(3);
    return s;
}
}  // namespace

bool useFile(const QString& file) {
    unload();
    file_ = file;
    return net() != nullptr;
}
bool loaded() {
    QMutexLocker l(&gate);
    return bool(net_);
}
qint64 memory() { return bytes; }
void unload() {
    QMutexLocker l(&gate);
    net_.reset();
}

// ---------------------------------------------------------------- pictures
QImage cleaned(const QImage& p) {
    const QImage s = p.convertToFormat(QImage::Format_RGB32);
    const int W = s.width(), H = s.height();
    if (W < 3 || H < 3) return {};
    // the paper is what there is most of
    int bg[3];
    for (int c = 0; c < 3; ++c) {
        QVector<int> n(256, 0);
        for (int y = 0; y < H; ++y) {
            const QRgb* l = reinterpret_cast<const QRgb*>(s.constScanLine(y));
            for (int x = 0; x < W; ++x) ++n[(l[x] >> (16 - 8 * c)) & 255];
        }
        int best = 0, at = 0;
        for (int i = 0; i < 256; ++i) {
            int sum = 0;
            for (int k = std::max(0, i - 3); k <= std::min(255, i + 3); ++k) sum += n[k];
            if (sum > best) best = sum, at = i;
        }
        bg[c] = at;
    }
    QImage out(W, H, QImage::Format_Grayscale8);
    QVector<int> n(256, 0);
    for (int y = 0; y < H; ++y) {
        const QRgb* l = reinterpret_cast<const QRgb*>(s.constScanLine(y));
        uchar* o = out.scanLine(y);
        for (int x = 0; x < W; ++x) {
            const int d[3] = {std::abs(qRed(l[x]) - bg[0]), std::abs(qGreen(l[x]) - bg[1]), std::abs(qBlue(l[x]) - bg[2])};
            // coloured edges of letters count as grey
            o[x] = uchar((std::max({d[0], d[1], d[2]}) + (d[0] + d[1] + d[2]) / 3) / 2);
            ++n[o[x]];
        }
    }
    int top = 255;
    for (int sum = 0; top > 0 && (sum += n[top]) < std::max(6, W * H / 700); --top) {
    }
    if (top < 22) return {};
    const double low = top * .14;
    for (int y = 0; y < H; ++y) {
        uchar* o = out.scanLine(y);
        for (int x = 0; x < W; ++x) o[x] = uchar(qBound(0.0, (o[x] - low) / (top - low) * 255, 255.0));
    }
    // frames and what is cut off at the edges
    for (auto& q : parts(out)) {
        const bool edge = q.r.left() == 0 || q.r.top() == 0 || q.r.right() == W - 1 || q.r.bottom() == H - 1;
        const bool frame = (q.r.width() > .85 * W && q.r.height() > .85 * H && q.px < .25 * W * H && W > 40);
        const bool rule = edge && (q.r.width() > .7 * W || q.r.height() > .9 * H) && (q.r.height() <= 4 || q.r.width() <= 4);
        if (!frame && !rule && !(edge && q.px < 6)) continue;
        for (int y = q.r.top(); y <= q.r.bottom(); ++y) {
            uchar* o = out.scanLine(y);
            if (frame) {  // only its lines
                for (int x : {q.r.left(), q.r.left() + 1, q.r.left() + 2, q.r.right() - 2, q.r.right() - 1, q.r.right()})
                    if (x >= 0 && x < W) o[x] = 0;
                if (y <= q.r.top() + 2 || y >= q.r.bottom() - 2) std::memset(o + q.r.left(), 0, size_t(q.r.width()));
            } else {
                std::memset(o + q.r.left(), 0, size_t(q.r.width()));
            }
        }
    }
    return out;
}

// what is written by hand is one formula, unless there is a clear gap
static QVector<QRect> rows(const QImage& g) {
    const auto all = parts(g);
    if (all.isEmpty()) return {};
    const double T = tall(all);
    QVector<QRect> l;
    for (auto& p : all) l << p.r;
    std::sort(l.begin(), l.end(), [](const QRect& a, const QRect& b) { return a.top() < b.top(); });
    QVector<QRect> out{l[0]};
    for (auto& r : l) {
        if (r.top() - out.last().bottom() > .7 * T && out.last().height() > .6 * T) out << r;
        else out.last() = out.last().united(r);
    }
    return out;
}

QVector<QRect> lines(const QImage& g) {
    const auto all = parts(g);
    QVector<QRect> out;
    if (all.isEmpty() || all.size() > 700) return out;
    const double T = tall(all);
    QVector<int> up(all.size());
    std::iota(up.begin(), up.end(), 0);
    auto root = [&](int i) {
        while (up[i] != i) i = up[i] = up[up[i]];
        return i;
    };
    for (int i = 0; i < all.size(); ++i)
        for (int j = 0; j < i; ++j) {
            const QRect &a = all[i].r, &b = all[j].r;
            const int over = std::min(a.bottom(), b.bottom()) - std::max(a.top(), b.top()) + 1;
            const int gap = -over;
            const bool sideways = std::min(a.right(), b.right()) - std::max(a.left(), b.left()) >= 0;
            // the small ones above and below a sum
            const bool tiny = std::min(a.height(), b.height()) < .8 * T;
            bool one = over >= .3 * std::min(a.height(), b.height());
            const QRect& taller = a.height() > b.height() ? a : b;
            const bool big = taller.height() > 1.25 * T && taller.width() > .5 * taller.height() && taller.width() < 1.35 * taller.height();
            // raised, or set lower
            const int apart = std::max(a.left(), b.left()) - std::min(a.right(), b.right());
            if (!one && !sideways) one = over > -.1 * T && apart < .7 * T;
            if (!one && sideways) one = gap < .22 * T || (tiny && gap < .4 * T) || (big && std::min(a.height(), b.height()) < 1.2 * T && gap < .85 * T + 1.5);
            if (one) up[std::max(root(i), root(j))] = std::min(root(i), root(j));
        }
    // the line of a fraction has something above and below it, and is as wide as both
    for (int i = 0; i < all.size(); ++i) {
        const QRect& a = all[i].r;
        if (a.height() >= .3 * T || a.width() <= .45 * T) continue;
        QVector<int> over, under;
        for (int j = 0; j < all.size(); ++j) {
            const QRect& b = all[j].r;
            if (j == i || b.height() < .35 * T || b.left() < a.left() - .4 * T || b.right() > a.right() + .4 * T) continue;
            if (const int gap = a.top() - b.bottom(); gap > 0 && gap < 1.05 * T + 1.5) over << j;
            if (const int gap = b.top() - a.bottom(); gap > 0 && gap < 1.05 * T + 1.5) under << j;
        }
        if (over.isEmpty() || under.isEmpty()) continue;
        for (int j : over + under) up[std::max(root(i), root(j))] = std::min(root(i), root(j));
    }
    QHash<int, QRect> h;
    for (int i = 0; i < all.size(); ++i) {
        QRect& r = h[root(i)];
        r = r.isNull() ? all[i].r : r.united(all[i].r);
    }
    for (auto& r : h) out << r;
    // specks belong to what is next to them
    for (int i = int(out.size()) - 1; i >= 0 && out.size() > 1; --i) {
        if (out[i].height() > .35 * T) continue;
        int best = -1, dist = 1 << 30;
        for (int j = 0; j < out.size(); ++j) {
            if (j == i) continue;
            const int d = std::max({0, out[j].top() - out[i].bottom(), out[i].top() - out[j].bottom()});
            if (d < dist) dist = d, best = j;
        }
        if (best >= 0 && dist < .9 * T) out[best] = out[best].united(out[i]);
        if (best >= 0) out.removeAt(i);
    }
    std::sort(out.begin(), out.end(), [](const QRect& a, const QRect& b) { return a.top() < b.top(); });
    return out;
}

Piece piece(const QImage& g) {
    Piece p;
    const auto all = parts(g);
    if (all.isEmpty()) return p;
    QRect r;
    for (auto& q : all) r = r.isNull() ? q.r : r.united(q.r);
    double k = 22.0 / std::max(3.0, typical(all));
    k = qBound(.05, k, 6.0);
    k = std::min({k, 880.0 / r.width(), 176.0 / r.height()});
    const QImage cut = g.copy(r.adjusted(-2, -2, 2, 2));
    const QImage s = std::fabs(k - 1) < .04 ? cut : cut.scaled(std::max(2, int(std::lround(cut.width() * k))), std::max(2, int(std::lround(cut.height() * k))), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
    const int m = 5;
    p.w = (s.width() + 2 * m + 7) / 8 * 8;
    p.h = std::max(16, (s.height() + 2 * m + 7) / 8 * 8);
    p.px.assign(size_t(p.w) * p.h, 0);
    for (int y = 0; y < s.height(); ++y) {
        const uchar* l = s.constScanLine(y);
        for (int x = 0; x < s.width(); ++x) p.px[size_t(y + m) * p.w + x + m] = float(l[x]) / 255.0f;
    }
    return p;
}

QImage drawn(const QVector<QPolygonF>& strokes) {
    QRectF all;
    QVector<Part> boxes;
    for (auto& s : strokes) {
        if (s.isEmpty()) continue;
        const QRectF b = s.boundingRect();
        all = all.isNull() ? b.adjusted(0, 0, .01, .01) : all.united(b);
        boxes << Part{QRectF(b.topLeft() * 16, b.size() * 16 + QSizeF(1, 1)).toAlignedRect(), 2};
    }
    if (boxes.isEmpty()) return {};
    // strokes that cross are one sign
    for (bool again = true; again;) {
        again = false;
        for (int i = 0; i < boxes.size() && !again; ++i)
            for (int j = 0; j < i; ++j) {
                const QRect o = boxes[i].r.intersected(boxes[j].r);
                if (o.width() < .3 * std::min(boxes[i].r.width(), boxes[j].r.width()) || o.height() < .3 * std::min(boxes[i].r.height(), boxes[j].r.height()) || o.isEmpty()) continue;
                // what stands under a root or beside an integral keeps its own size
                if (std::max(boxes[i].r.width(), boxes[j].r.width()) > 3 * std::min(boxes[i].r.width(), boxes[j].r.width()) + 64) continue;
                boxes[j].r = boxes[j].r.united(boxes[i].r);
                boxes.removeAt(i);
                again = true;
                break;
            }
    }
    const double T = typical(boxes) / 16;
    double k = 22.0 / std::max(.5, T);
    k = std::min({k, 1800.0 / all.width(), 1200.0 / all.height()});
    const int m = 6;
    QImage img(int(all.width() * k) + 2 * m + 2, int(all.height() * k) + 2 * m + 2, QImage::Format_Grayscale8);
    img.fill(0);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(m, m);
    p.scale(k, k);
    p.translate(-all.topLeft());
    QPen pen(Qt::white, 2.1 / k, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    for (auto& s : strokes) {
        const QRectF b = s.boundingRect();
        if (s.size() < 2 || std::max(b.width(), b.height()) * k < 1.5) {
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawEllipse(s.isEmpty() ? QPointF() : b.center(), 1.6 / k, 1.6 / k);
        } else {
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(s);
        }
    }
    return img;
}

// ---------------------------------------------------------------- what was read
QString latexOf(const QStringList& t) {
    QString out;
    int i = 0;
    std::function<QString()> group;
    auto add = [](QString& s, const QString& w) {
        // a command ends where a letter begins
        static const QRegularExpression command(R"(\\[a-zA-Z]+$)");
        if (!w.isEmpty() && w[0].isLetter() && s.contains(command)) s += ' ';
        s += w;
    };
    std::function<QString(bool)> run = [&](bool inside) {
        QString s;
        while (i < t.size()) {
            const QString& w = t[i];
            if (w == "}") {
                if (inside) return s;
                ++i;
                continue;
            }
            ++i;
            if (w == "{") {
                s += "{" + run(true) + "}";
                ++i;
            } else if (w == "\\root") {
                const QString a = group(), b = group();
                s += "\\sqrt[" + a + "]{" + b + "}";
            } else if (w == "\\frac") {
                const QString a = group(), b = group();
                s += "\\frac{" + a + "}{" + b + "}";
            } else if (w == "\\caret") {
                s += "^";
            } else if (w == "\\degree") {
                s += QStringLiteral("°");
            } else if (w == "\\%") {
                s += "%";
            } else {
                add(s, w);
            }
        }
        return s;
    };
    group = [&]() -> QString {
        if (i >= t.size()) return {};
        if (t[i] != "{") return t[i++];
        ++i;
        const QString s = run(true);
        ++i;
        return s;
    };
    while (i < t.size()) out += run(false);
    return out;
}

// braces that hold nothing together: {\frac{a}{b}}
static QString withoutBraces(const QString& s) {
    QString out;
    int i = 0;
    std::function<void(bool)> run = [&](bool inside) {
        int need = 0;  // how many groups what stands before it takes
        while (i < s.size()) {
            const QChar c = s[i];
            if (c == '}') {
                if (inside) return;
                ++i;
                continue;
            }
            if (c == '\\') {
                int e = i + 1;
                while (e < s.size() && s[e].isLetter()) ++e;
                if (e == i + 1) ++e;
                const QString w = s.mid(i, e - i);
                out += w;
                i = e;
                if (w == "\\frac" || w == "\\dfrac" || w == "\\tfrac" || w == "\\binom") need = 2;
                else if (w == "\\sqrt") {
                    need = 1;
                    while (i < s.size() && s[i] == ' ') ++i;
                    if (i < s.size() && s[i] == '[')
                        while (i < s.size()) {
                            out += s[i];
                            if (s[i++] == ']') break;
                        }
                } else if (need > 0) --need;
                continue;
            }
            if (c == '{') {
                ++i;
                const bool keep = need > 0;
                if (keep) --need;
                out += keep ? "{" : " ";
                run(true);
                out += keep ? "}" : " ";
                ++i;
                continue;
            }
            if (c == '^' || c == '_') need = 1;
            else if (c != ' ' && need > 0) --need;
            out += c;
            ++i;
        }
    };
    while (i < s.size()) run(false);
    return out;
}

// only the brackets it can't be read without
static cas::T bare(const cas::T& t) {
    if (!t) return t;
    if (t->k == cas::Tree::Paren && t->s.isEmpty() && t->a.size() == 1) return bare(t->a[0]);
    QVector<cas::T> a;
    for (auto& x : t->a) a << bare(x);
    return cas::tree(t->k, t->s, a, t->dot);
}

// spacing, fonts and the like mean nothing here
static QString tidyLatex(QString s) {
    static const QRegularExpression space(R"(\\(?:[!,;:> ]|quad|qquad|hfill|displaystyle|textstyle|scriptstyle|limits|nolimits|left(?=\s*\.)|right(?=\s*\.))(?![a-zA-Z]))"), kern(R"(\\(?:hspace|vspace|kern|mkern|hskip|mskip)\s*(?:\{[^{}]*\}|[-\d.]+\s*(?:em|pt|mu|ex)?))");
    s.replace(kern, " ");
    s.replace(space, " ");
    static const QRegularExpression font(R"(\\(?:mathrm|mathbf|mathit|mathsf|mathtt|textsf|texttt|boldsymbol|bm|textrm|textbf|textit|text|textsc|mathop|mathbin|mathrel|operatorname|mathord|pmb|rm|bf|it)\s*\*?\s*\{([^{}]*)\})");
    for (int n = 0; n < 8 && s.contains(font); ++n) s.replace(font, " \\1 ");
    s.replace(QRegularExpression(R"(\\(?:rm|bf|it|boldmath)\b)"), " ");
    s.replace(QStringLiteral("\\mathord"), " ").replace(QStringLiteral("\\lbrack"), "[").replace(QStringLiteral("\\rbrack"), "]").replace(QStringLiteral("\\vert"), "|").replace(QStringLiteral("\\ast"), "*").replace(QStringLiteral("\\colon"), ":").replace(QStringLiteral("\\prime"), "'");
    s.replace(QRegularExpression(R"(\^\s*\{\s*\\circ\s*\})"), QStringLiteral("°"));
    // e and epsilon look alike, and only one of them is raised to powers
    s.replace(QRegularExpression(R"(\\(?:var)?epsilon\s*(?=\^))"), "e");
    // s i n, written apart
    for (const char* f : {"arcsin", "arccos", "arctan", "sinh", "cosh", "tanh", "sin", "cos", "tan", "cot", "sec", "csc", "ln", "log", "lim", "exp"}) {
        QStringList l;
        for (const char* c = f; *c; ++c) l << QString(QChar(*c));
        s.replace(QRegularExpression("(?<![a-zA-Z\\\\])" + l.join("\\s+") + "(?![a-zA-Z])"), "\\" + QString::fromLatin1(f) + " ");
    }
    s = withoutBraces(s).simplified();
    static const QRegularExpression raised(R"(\s*([\^_])\s*)"), by(R"((?<![a-zA-Z\\])d\s+([a-z])(?![a-zA-Z]))");
    s.replace(raised, "\\1");
    if (s.contains("\\int")) s.replace(by, "d\\1");
    return s;
}

QString asText(const QString& latex, const cas::Options& o, bool* understood) {
    QString s = tidyLatex(latex).trimmed();
    // a full stop at the end of the sentence, a number in front of the task
    static const QRegularExpression end(R"([.,;]\s*$)"), begin(R"(^\s*(?:\(?\d{1,2}\s*[).]|\(?[a-h]\s*\))\s+(?=\S))");
    s.remove(end);
    if (understood) *understood = false;
    if (s.contains(QRegularExpression(QStringLiteral("[$€£]")))) {  // money
        QString t = s;
        t.replace("\\$", "$").replace("\\times", QStringLiteral("×")).replace("\\cdot", QStringLiteral("·")).replace("\\div", QStringLiteral("÷"));
        if (!t.contains('\\')) {
            t.remove('{').remove('}');
            if (understood) *understood = true;
            return t.simplified();
        }
    }
    const QString money = spaced(s);
    if (money != s) {
        if (understood) *understood = true;
        return money;
    }
    cas::Budget b(400'000);
    static const QRegularExpression defines(R"(^\s*[a-zA-Z]\s*\(\s*[a-zA-Z]\s*\)\s*=)");
    const bool definition = s.contains(defines);  // f(x) = …, which isn't f times x
    for (int round = 0; round < 2; ++round) {
        QString body = s.trimmed();
        // an equals sign at the end asks
        const bool asks = body.endsWith('=');
        if (asks) body.chop(1);
        if (!definition) try {
            const cas::Reading r = cas::parse(body, {}, o, 1);
            if (r.ok && r.tree) {
                if (understood) *understood = true;
                return cas::plain(bare(r.tree), o) + (asks ? " =" : "");
            }
        } catch (const cas::Stop&) {
        } catch (const cas::Error&) {
        }
        // definitions and the like are the engine's
        const QString typed = cas::fromLatex(body).simplified();
        cas::Engine e;
        e.options = o;
        e.budget = 400'000;
        if (e.answer(typed).ok) {
            if (understood) *understood = true;
            return typed + (asks ? " =" : "");
        }
        if (!s.contains(begin)) break;
        s.remove(begin);
    }
    return s;
}

static Reading small(const QImage& whiteOnBlack, const cas::Options& o, const Cancelled& cancelled, bool hand = false) {
    Reading r;
    r.by = "small";
    const auto n = net();
    if (!n) {
        r.error = "The formula reader isn't complete";
        return r;
    }
    QStringList text, latex;
    r.sure = 1;
    for (const QRect& l : (hand ? rows(whiteOnBlack) : lines(whiteOnBlack)).mid(0, 10)) {
        if (cancelled && cancelled()) return {};
        const Piece p = piece(whiteOnBlack.copy(l.adjusted(-1, -1, 1, 1)));
        if (!p.w) continue;
        const auto g = n->read(p.px, p.w, p.h, 4);
        if (g.empty()) continue;
        // the likeliest that makes sense
        int best = 0;
        QString t, x;
        for (int i = 0; i < int(g.size()); ++i) {
            if (i && g[size_t(i)].score < g[0].score - .35) break;
            QStringList w;
            for (int k : g[size_t(i)].tokens) w << n->tokens().value(k);
            bool ok = false;
            const QString lx = latexOf(w), tx = asText(lx, o, &ok);
            if (i == 0 || ok) {
                t = tx;
                x = lx;
                best = i;
            }
            if (ok) break;
        }
        r.sure = std::min(r.sure, g[size_t(best)].sure);
        text << t;
        latex << x;
    }
    later();
    r.text = text.join('\n');
    r.latex = latex.join("\n");
    if (text.isEmpty()) {
        r.sure = 0;
        r.error = "Nothing could be read here";
    }
    return r;
}

// "Solve 2x + 5 = 17": the words by Windows, what is between them by the small reader
static Reading withWords(const QImage& p, const QImage& whiteOnBlack, const cas::Options& o, const Cancelled& cancelled) {
    Reading none;
    for (double k : {2.0, 3.0, 1.0}) {  // Windows doesn't see everything at every size
        const auto lines = winwords::read(p, k);
        if (cancelled && cancelled()) return {};
        if (std::none_of(lines.begin(), lines.end(), [](const winwords::Line& l) { return wordy(l.text); })) return none;
        QStringList text;
        QVector<bool> has;
        for (auto& l : lines) {
            if (cancelled && cancelled()) return {};
            QString best = l.text;
            if (wordy(l.text)) {
                // from word to word
                QString out;
                double from = 0;
                bool any = false;
                auto between = [&](double to) {
                    const QRect cut = QRectF(QPointF(from, l.where.top() - l.where.height() * .25), QPointF(to, l.where.bottom() + l.where.height() * .25)).toAlignedRect() & whiteOnBlack.rect();
                    if (cut.width() < l.where.height() * .9) return;
                    QImage part = whiteOnBlack.copy(cut);
                    if (part.isNull() || reader::lines(part).isEmpty()) return;
                    const Reading m = small(part, o, cancelled);
                    if (!m.ok() || m.sure < .25) return;
                    out += " " + QString(m.text).replace('\n', ' ');
                    any = true;
                };
                for (auto& w : l.words) {
                    if (!wordy(w.text) && !joins().contains(w.text.toLower())) continue;
                    if (w.where.left() - from > l.where.height()) between(w.where.left() - 1);
                    out += " " + w.text;
                    from = w.where.right() + 1;
                }
                between(qMin(double(whiteOnBlack.width()), l.where.right() + l.where.height() * 3));
                if (any) best = out.simplified();
            }
            static const QRegularExpression of(R"(([\d%])\s*o\s*f\s*(?=[\d(]))"), money(R"(\bS(?=\d))"), percent(R"((\d)\s*[0o°]/[0o]\b)");
            best.replace(of, "\\1 of ").replace(money, "$").replace(percent, "\\1%");
            text << best;
        }
        for (const bool mixed : {true, false}) {
            QStringList l = text;
            if (!mixed)
                for (int i = 0; i < l.size(); ++i) l[i] = lines[i].text;
            const auto found = cas::answers(l, o, true, cancelled);
            QStringList t;
            static const QRegularExpression number(R"(^[\d.,\s]*$)");
            for (auto& a : found)
                if (wordy(l[a.line]) && !a.found.problem.contains(number)) t << a.found.problem;
            if (t.isEmpty()) continue;
            Reading r;
            r.by = "words";
            r.text = t.join('\n');
            r.sure = .8;
            return r;
        }
    }
    return none;
}

Reading strokes(const QVector<QPolygonF>& s, const cas::Options& o, const Cancelled& cancelled) { return small(drawn(s), o, cancelled, true); }

Reading picture(const QImage& p, const cas::Options& o, const Cancelled& cancelled) {
    const QImage g = cleaned(p);
    if (g.isNull() || lines(g).isEmpty()) {
        Reading r;
        r.error = "Nothing could be read here";
        return r;
    }
    // lines with words in them are read as text
    if (Reading r = withWords(p, g, o, cancelled); r.ok() || (cancelled && cancelled())) return r;
    Reading r = small(g, o, cancelled);
    if (cancelled && cancelled()) return {};
    bool understood = r.ok();
    for (auto& l : r.latex.split('\n', Qt::SkipEmptyParts)) {
        bool u = false;
        asText(l, o, &u);
        understood = understood && u;
    }
    if (formulamodel::installed() && formulamodel::possible() && (!understood || r.sure < .9)) {
        QStringList text, latex;
        bool all = true;
        for (const QRect& l : lines(g).mid(0, 10)) {
            if (cancelled && cancelled()) return {};
            QImage cut(l.width() + 16, l.height() + 16, QImage::Format_Grayscale8);
            cut.fill(255);
            for (int y = 0; y < l.height(); ++y) {
                const uchar* s = g.constScanLine(l.top() + y) + l.left();
                uchar* d = cut.scanLine(y + 8) + 8;
                for (int x = 0; x < l.width(); ++x) d[x] = uchar(255 - s[x]);
            }
            QString e;
            const QString x = formulamodel::read(cut, cancelled, &e);
            if (x.isEmpty()) continue;
            bool u = false;
            text << asText(x, o, &u);
            latex << x;
            all = all && u;
        }
        if (!text.isEmpty() && (all || !understood)) {
            r.text = text.join('\n');
            r.latex = latex.join('\n');
            r.by = "large";
            r.sure = std::max(r.sure, all ? .8 : .3);
            r.error.clear();
        }
    }
    return r;
}

bool looksLikeMath(const Reading& r, double least) {
    if (!r.ok() || r.sure < least) return false;
    const QString& s = r.text;
    static const QRegularExpression relation(QStringLiteral("[=<>≤≥]")), op(QStringLiteral("[-+−×÷·*/^√∫∑²³⁴]|lim|d/d")), digit(R"(\d)");
    if (s.size() < 3) return false;
    if (s.contains(relation)) return s.contains(digit) || s.contains(op);
    return s.contains(QStringLiteral("∫")) || s.contains("d/d") || s.contains("lim") || s.contains(QStringLiteral("∑")) || (s.contains(digit) && s.contains(op));
}
}  // namespace reader
