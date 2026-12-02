// How a PDF is written: what was changed is added to the file it came from, or all of it is written anew.
#include <QBuffer>
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QIODevice>
#include <QImageReader>
#include <QPainter>
#include <QRandomGenerator>
#include <cmath>
#include <functional>

#include "pdfdoc.h"
#include "pdftext.h"

namespace pdf {
namespace {
const char* KINDS[] = {"Ink", "Marker", "Highlight", "Underline", "Strike", "Squiggly", "Text", "Note", "Rect", "Oval", "Line", "Arrow", "Picture", "Cover", "Black", "Link", ""};
const char* SUBTYPES[] = {"Ink", "Ink", "Highlight", "Underline", "StrikeOut", "Squiggly", "FreeText", "Text", "Square", "Circle", "Line", "Line", "Stamp", "Square", "Redact", "Link", ""};

Obj colour(const QColor& c) { return Obj::numbers({c.redF(), c.greenF(), c.blueF()}); }
Obj rect(const QRectF& r) { return Obj::numbers({r.left(), r.top(), r.right(), r.bottom()}); }
double near(double v) { return std::round(v * 1000) / 1000; }
QRectF near(const QRectF& r) { return QRectF(QPointF(near(r.left()), near(r.top())), QPointF(near(r.right()), near(r.bottom()))); }

QByteArray withPredictor(const QByteArray& in, int row, int bpp) {
    // each row as it packs best
    QByteArray out;
    out.reserve(in.size() + in.size() / row + 1);
    const QByteArray none(row, '\0');
    for (qsizetype at = 0; at + row <= in.size(); at += row) {
        const uchar* c = reinterpret_cast<const uchar*>(in.constData() + at);
        const uchar* u = at ? c - row : reinterpret_cast<const uchar*>(none.constData());
        qint64 sum[3] = {0, 0, 0};
        for (int x = 0; x < row; ++x) {
            const int left = x >= bpp ? c[x - bpp] : 0;
            sum[0] += qAbs(int(qint8(c[x])));
            sum[1] += qAbs(int(qint8(c[x] - left)));
            sum[2] += qAbs(int(qint8(c[x] - u[x])));
        }
        const int k = sum[1] < sum[0] ? (sum[2] < sum[1] ? 2 : 1) : (sum[2] < sum[0] ? 2 : 0);
        out += char(k);
        for (int x = 0; x < row; ++x) out += char(k == 0 ? c[x] : k == 1 ? c[x] - (x >= bpp ? c[x - bpp] : 0) : c[x] - u[x]);
    }
    return out;
}

// what it says about itself: how many colours
int jpegColours(const QByteArray& b) {
    for (qsizetype i = 2; i + 9 < b.size();) {
        if (uchar(b[i]) != 0xff) return 0;
        const int m = uchar(b[i + 1]);
        if (m == 0xff) {
            ++i;
            continue;
        }
        if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) return uchar(b[i + 9]);
        if (m == 0xd8 || (m >= 0xd0 && m <= 0xd7)) {
            i += 2;
            continue;
        }
        i += 2 + (uchar(b[i + 2]) << 8 | uchar(b[i + 3]));
    }
    return 0;
}
}  // namespace

class Writer {
public:
    Writer(const Doc& d, const State& s, const Options& o) : d(d), f(d.file()), s(s), o(o), next(f.size()) {}
    void build();
    QByteArray added();                 // behind the file it came from
    bool whole(QIODevice* out, QString* err);

private:
    int fresh() { return next++; }
    int add(const Obj& x) {
        const int n = fresh();
        objs.insert(n, x);
        return n;
    }
    Obj load(int n) const {
        const auto it = objs.constFind(n);
        return it != objs.constEnd() ? *it : f.load(n);
    }
    Obj resolve(Obj x) const {
        for (int k = 0; x.t == Obj::Ref && k < 30; ++k) x = load(int(x.i));
        return x.t == Obj::Ref ? Obj() : x;
    }
    Obj get(const Obj& x, const char* key) const { return resolve(x.get(key)); }
    Obj inherited(const File& from, int num, const char* key) const;
    Obj copy(const File& from, const Obj& x, int depth = 0);
    void copyAll(const File& from);
    int image(const QByteArray& bytes, QSize* size = nullptr);
    int form(const QVector<Piece>& pieces, const Sheet& sh, const QRectF& box, double opacity, bool field);
    int annot(const Mark& m, const PageState& p, const Sheet& sh, int page, bool first);
    void page(int i);
    const QSet<int>& hiddenOf(int src) {
        if (!hidden.contains(src)) hidden.insert(src, d.hidden(src, s));
        return hidden[src];
    }
    Obj invisible(const PageState& p, const Sheet& sh, Obj* fonts);
    void finishFonts();
    void flatten(Obj* dict, const Array& annots, const QRectF& box, QByteArray* content, Obj* xobjects);
    void form();
    void outline();
    void addContent(Obj* dict, const File* from, const QByteArray& before, const QByteArray& after);
    void write(int num, const Obj& x, QIODevice* out, const QHash<int, int>* renumber);
    void refs(const Obj& x, QVector<int>* out) const;
    Obj smaller(int num, Obj x);

    const Doc& d;
    const File& f;
    const State& s;
    const Options o;
    QHash<int, Obj> objs;
    int next;
    QVector<PageState> pages;
    QVector<int> nums;
    QHash<quint64, int> numOf;
    QSet<int> used;                      // of the file's pages
    QHash<int, int> copied, copiedPages; // from the file that is copied from
    QVector<QPair<int, int>> toCopy;
    QHash<QByteArray, QPair<int, QSize>> images;
    QHash<char32_t, int> letters;
    QVector<char32_t> letterList;
    QVector<int> fontNums;
    QHash<quint64, const Mark*> before;
    QHash<int, QSet<int>> hidden;
    Dict trailer;
    QSet<int> dropped;
    bool treeChanged = false;
    QHash<int, QSizeF> shownAs;
};

Obj Writer::inherited(const File& from, int num, const char* key) const {
    QSet<int> seen;
    Obj p = from.load(num);
    for (int k = 0; k < 60 && p.hasDict(); ++k) {
        const Obj v = p.get(key);
        if (!v.isNull()) return v;
        const Obj up = p.get("Parent");
        if (up.t != Obj::Ref || seen.contains(int(up.i))) break;
        seen << int(up.i);
        p = from.load(int(up.i));
    }
    return {};
}

// a thing of another file, with all that belongs to it
Obj Writer::copy(const File& from, const Obj& x, int depth) {
    if (depth > 120) return {};
    switch (x.t) {
    case Obj::Ref: {
        const int n = int(x.i);
        if (copiedPages.contains(n)) return Obj::ref(copiedPages.value(n));
        if (copied.contains(n)) return Obj::ref(copied.value(n));
        const Obj to = from.load(n);
        if (to.isNull()) return {};
        const Obj type = to.get("Type");
        if (type.isName("Page") || type.isName("Pages") || type.isName("Catalog") || type.isName("StructTreeRoot") || type.isName("StructElem")) return {};
        const int mine = fresh();
        copied.insert(n, mine);
        toCopy.append({n, mine});
        return Obj::ref(mine);
    }
    case Obj::Arr: {
        Array a;
        for (const Obj& e : x.arr()) a << copy(from, e, depth + 1);
        return Obj::array(a);
    }
    case Obj::Dic:
    case Obj::Stream: {
        Dict m;
        for (auto it = x.dic().begin(); it != x.dic().end(); ++it) m.insert(it.key(), copy(from, it.value(), depth + 1));
        return x.t == Obj::Dic ? Obj::dict(m) : Obj::stream(m, x.s);
    }
    default: return x;
    }
}
void Writer::copyAll(const File& from) {
    while (!toCopy.isEmpty()) {
        const auto [n, mine] = toCopy.takeLast();
        objs.insert(mine, copy(from, from.load(n)));
    }
}

int Writer::image(const QByteArray& bytes, QSize* size) {
    const QByteArray key = QCryptographicHash::hash(bytes, QCryptographicHash::Sha1);
    if (images.contains(key)) {
        if (size) *size = images[key].second;
        return images[key].first;
    }
    Dict m{{"Type", Obj::name("XObject")}, {"Subtype", Obj::name("Image")}, {"BitsPerComponent", Obj::integer(8)}};
    int num = 0;
    QSize sz;
    const int colours = bytes.startsWith("\xff\xd8") ? jpegColours(bytes) : 0;
    if (colours == 1 || colours == 3) {
        QBuffer b;
        b.setData(bytes);
        b.open(QIODevice::ReadOnly);
        sz = QImageReader(&b, "jpeg").size();
        if (sz.isValid()) {
            m.insert("Width", Obj::integer(sz.width()));
            m.insert("Height", Obj::integer(sz.height()));
            m.insert("ColorSpace", Obj::name(colours == 1 ? "DeviceGray" : "DeviceRGB"));
            m.insert("Filter", Obj::name("DCTDecode"));
            num = add(Obj::stream(m, bytes));
        }
    }
    if (!num) {
        QImage img = QImage::fromData(bytes);
        sz = img.size();
        if (!img.isNull()) {
            const bool alpha = img.hasAlphaChannel();
            const bool grey = !alpha && img.isGrayscale();
            const QImage c = img.convertToFormat(QImage::Format_ARGB32);
            const int w = sz.width(), h = sz.height(), n = grey ? 1 : 3;
            QByteArray px(qsizetype(w) * h * n, Qt::Uninitialized), mask;
            if (alpha) mask.resize(qsizetype(w) * h);
            uchar* to = reinterpret_cast<uchar*>(px.data());
            for (int y = 0; y < h; ++y) {
                const QRgb* l = reinterpret_cast<const QRgb*>(c.constScanLine(y));
                for (int x = 0; x < w; ++x) {
                    *to++ = uchar(qRed(l[x]));
                    if (!grey) {
                        *to++ = uchar(qGreen(l[x]));
                        *to++ = uchar(qBlue(l[x]));
                    }
                    if (alpha) mask[qsizetype(y) * w + x] = char(qAlpha(l[x]));
                }
            }
            auto parms = [&](int colors) { return Obj::dict({{"Predictor", Obj::integer(15)}, {"Colors", Obj::integer(colors)}, {"Columns", Obj::integer(w)}}); };
            m.insert("Width", Obj::integer(w));
            m.insert("Height", Obj::integer(h));
            m.insert("ColorSpace", Obj::name(grey ? "DeviceGray" : "DeviceRGB"));
            m.insert("Filter", Obj::name("FlateDecode"));
            m.insert("DecodeParms", parms(n));
            if (alpha) {
                Dict k{{"Type", Obj::name("XObject")}, {"Subtype", Obj::name("Image")}, {"BitsPerComponent", Obj::integer(8)}, {"Width", Obj::integer(w)}, {"Height", Obj::integer(h)},
                       {"ColorSpace", Obj::name("DeviceGray")}, {"Filter", Obj::name("FlateDecode")}, {"DecodeParms", parms(1)}};
                m.insert("SMask", Obj::ref(add(Obj::stream(k, deflated(withPredictor(mask, w, 1))))));
            }
            num = add(Obj::stream(m, deflated(withPredictor(px, w * n, n))));
        }
    }
    images.insert(key, {num, sz});
    if (size) *size = sz;
    return num;
}

// what it looks like, as others show it
int Writer::form(const QVector<Piece>& pieces, const Sheet& sh, const QRectF& box, double opacity, bool field) {
    QByteArray c = field ? "/Tx BMC\nq\n" : "q\n";
    Dict gs, xo;
    if (field) c += number(box.left()) + ' ' + number(box.top()) + ' ' + number(box.width()) + ' ' + number(box.height()) + " re W n\n";
    c += "1 0 0 -1 " + number(sh.box.left()) + ' ' + number(sh.box.bottom()) + " cm\n";
    QByteArray now;
    for (const Piece& p : pieces) {
        const QByteArray want = p.multiply ? "M" : opacity < 1 ? "N" : "";
        if (want != now) {
            if (want.isEmpty()) {
                gs.insert("O", Obj::dict({{"ca", Obj::integer(1)}, {"CA", Obj::integer(1)}, {"BM", Obj::name("Normal")}}));
                c += "/O gs\n";
            } else {
                gs.insert(want, Obj::dict({{"ca", Obj::real(opacity)}, {"CA", Obj::real(opacity)}, {"BM", Obj::name(p.multiply ? "Multiply" : "Normal")}}));
                c += '/' + want + " gs\n";
            }
            now = want;
        }
        if (!p.image.isEmpty()) {
            const int n = image(p.image);
            if (!n) continue;
            const QByteArray name = "I" + QByteArray::number(n);
            xo.insert(name, Obj::ref(n));
            const QTransform t = QTransform(1, 0, 0, -1, 0, 1) * p.at;  // pictures stand the other way up
            c += "q " + number(t.m11()) + ' ' + number(t.m12()) + ' ' + number(t.m21()) + ' ' + number(t.m22()) + ' ' + number(t.dx()) + ' ' + number(t.dy()) + " cm /" + name + " Do Q\n";
            continue;
        }
        if (p.fill.isValid()) c += rgb(p.fill, false);
        if (p.stroke.isValid() && p.width > 0) c += rgb(p.stroke, true) + number(p.width) + " w " + (p.round ? "1 J 1 j\n" : "0 J 0 j\n");
        c += ops(p.path);
        const bool st = p.stroke.isValid() && p.width > 0, fi = p.fill.isValid();
        const bool even = p.path.fillRule() == Qt::OddEvenFill;
        c += fi && st ? (even ? "B*\n" : "B\n") : fi ? (even ? "f*\n" : "f\n") : st ? "S\n" : "n\n";
    }
    c += field ? "Q\nEMC\n" : "Q\n";
    Obj res = Obj::dict();
    if (!gs.isEmpty()) res.set("ExtGState", Obj::dict(gs));
    if (!xo.isEmpty()) res.set("XObject", Obj::dict(xo));
    return add(Obj::stream({{"Type", Obj::name("XObject")}, {"Subtype", Obj::name("Form")}, {"BBox", rect(box)}, {"Resources", res}, {"Filter", Obj::name("FlateDecode")}}, deflated(c)));
}

int Writer::annot(const Mark& m, const PageState& p, const Sheet& sh, int pageNum, bool first) {
    int num = 0;
    Obj a = Obj::dict();
    if (const auto it = d.origin_.constFind(m.id); it != d.origin_.constEnd() && first && it->first == 0 && p.src == 0 && it->second > 0) {
        num = it->second;
        if (before.contains(m.id) && *before.value(m.id) == m) return num;  // as it was
        const Obj old = f.load(num);
        for (const char* k : {"NM", "Subj", "CreationDate", "StructParent", "OC", "IRT", "RT"})
            if (old.dic().contains(k)) a.set(k, old.get(k));
    } else {
        num = fresh();
    }
    const QByteArray when = dateText(m.made.isValid() ? m.made : QDateTime::currentDateTime());
    QRectF r = near(sh.out(bounds(m)));
    if (r.width() < 1) r.adjust(-.5, 0, .5, 0);
    if (r.height() < 1) r.adjust(0, -.5, 0, .5);
    a.set("Type", Obj::name("Annot"));
    a.set("Subtype", Obj::name(SUBTYPES[m.kind]));
    a.set("Rect", rect(r));
    a.set("P", Obj::ref(pageNum));
    a.set("F", Obj::integer(4));
    a.set("M", Obj::string(when));
    if (!a.dic().contains("CreationDate")) a.set("CreationDate", Obj::string(when));
    if (!a.dic().contains("NM")) a.set("NM", Obj::string("fpad-" + QByteArray::number(QRandomGenerator::system()->generate64(), 36)));
    if (!m.author.isEmpty()) a.set("T", Obj::text(m.author));
    if (m.kind != Mark::Link && !m.text.isEmpty()) a.set("Contents", Obj::text(m.text));
    if (m.opacity < 1) a.set("CA", Obj::real(m.opacity));
    Dict mine{{"V", Obj::integer(1)}, {"K", Obj::name(KINDS[m.kind])}, {"R", rect(r)}, {"D", Obj::string(when)}, {"W", Obj::real(m.width)}, {"S", Obj::real(m.size)},
              {"Z", Obj::integer((m.bold ? 1 : 0) | (m.italic ? 2 : 0) | (m.frame ? 4 : 0) | m.align << 4)}, {"L", colour(m.color)}};
    if (m.fill.isValid()) mine.insert("I", colour(m.fill));
    if (m.angle != 0) mine.insert("A", Obj::real(m.angle));
    if (!m.font.isEmpty()) mine.insert("F", Obj::text(m.font));
    if (m.boxed()) {
        const QPointF tl = sh.out(m.box.topLeft());
        mine.insert("B", Obj::numbers({near(tl.x()), near(tl.y()), near(m.box.width()), near(m.box.height())}));
    } else {
        Array all;
        for (const auto& l : m.lines) {
            QVector<double> v;
            for (const QPointF& q : l) {
                const QPointF u = sh.out(q);
                v << near(u.x()) << near(u.y());
            }
            all << Obj::numbers(v);
        }
        mine.insert("N", Obj::array(all));
    }
    const Obj line = Obj::dict({{"W", Obj::real(m.width)}, {"S", Obj::name("S")}});
    switch (m.kind) {
    case Mark::Ink:
    case Mark::Marker:
        a.set("InkList", mine.value("N"));
        a.set("C", colour(m.color));
        a.set("BS", line);
        break;
    case Mark::Highlight:
    case Mark::Underline:
    case Mark::Strike:
    case Mark::Squiggly: {
        QVector<double> v;
        for (const auto& q : m.lines)
            if (q.size() >= 4)
                for (int k : {0, 1, 3, 2}) {
                    const QPointF u = sh.out(q[k]);
                    v << near(u.x()) << near(u.y());
                }
        a.set("QuadPoints", Obj::numbers(v));
        a.set("C", colour(m.color));
        break;
    }
    case Mark::Text: {
        a.set("DA", Obj::string(QByteArray(m.bold ? "/HeBo " : "/Helv ") + number(m.size) + " Tf " + rgb(m.color, false).trimmed()));
        a.set("Q", Obj::integer(m.align));
        if (m.fill.isValid()) a.set("C", colour(m.fill));
        a.set("BS", Obj::dict({{"W", Obj::real(m.frame ? m.width : 0)}, {"S", Obj::name("S")}}));
        const int turn = ((int(std::lround(-m.angle)) % 360) + 360) % 360;
        if (turn && turn % 90 == 0) a.set("Rotate", Obj::integer(turn));
        break;
    }
    case Mark::Note:
        a.set("Name", Obj::name("Comment"));
        a.set("C", colour(m.color));
        break;
    case Mark::Rect:
    case Mark::Oval:
        if (m.width > 0) a.set("C", colour(m.color));
        if (m.fill.isValid()) a.set("IC", colour(m.fill));
        a.set("BS", line);
        break;
    case Mark::Line:
    case Mark::Arrow:
        if (!m.lines.isEmpty() && m.lines[0].size() >= 2) {
            const QPointF u = sh.out(m.lines[0][0]), v = sh.out(m.lines[0][1]);
            a.set("L", Obj::numbers({near(u.x()), near(u.y()), near(v.x()), near(v.y())}));
        }
        a.set("C", colour(m.color));
        a.set("BS", line);
        a.set("LE", Obj::array({Obj::name("None"), Obj::name(m.kind == Mark::Arrow ? "OpenArrow" : "None")}));
        break;
    case Mark::Picture:
        a.set("Name", Obj::name("Image"));
        mine.insert("G", Obj::ref(image(m.image)));
        break;
    case Mark::Cover:
        a.set("IC", colour(m.fill.isValid() ? m.fill : QColor(Qt::white)));
        a.set("BS", Obj::dict({{"W", Obj::integer(0)}}));
        break;
    case Mark::Black: {
        const QPolygonF q = placed(m).map(QPolygonF(m.box));
        QVector<double> v;
        for (int k : {0, 1, 3, 2}) {
            const QPointF u = sh.out(q[k]);
            v << near(u.x()) << near(u.y());
        }
        a.set("QuadPoints", Obj::numbers(v));
        a.set("IC", Obj::numbers({0, 0, 0}));
        break;
    }
    case Mark::Kept: break;
    case Mark::Link: {
        a.set("Border", Obj::numbers({0, 0, 0}));
        a.set("H", Obj::name("I"));
        if (m.text.startsWith('#')) {
            const int to = numOf.value(m.text.mid(1).toULongLong(), 0);
            if (to) a.set("Dest", Obj::array({Obj::ref(to), Obj::name("Fit")}));
        } else {
            a.set("A", Obj::dict({{"S", Obj::name("URI")}, {"URI", Obj::string(m.text.toUtf8())}}));
        }
        break;
    }
    }
    if (m.kind != Mark::Link) a.set("AP", Obj::dict({{"N", Obj::ref(form(look(m), sh, r, m.opacity, false))}}));
    a.set("FPAD_Mark", Obj::dict(mine));
    objs.insert(num, a);
    return num;
}

// something before and after what is on the page
void Writer::addContent(Obj* dict, const File*, const QByteArray& before, const QByteArray& after) {
    Array parts;
    const Obj c = dict->get("Contents");
    const Obj r = resolve(c);
    if (r.t == Obj::Arr) parts = r.arr();
    else if (c.t == Obj::Ref && r.t == Obj::Stream) parts << c;
    auto stream = [&](const QByteArray& b) { return Obj::ref(add(Obj::stream({{"Filter", Obj::name("FlateDecode")}}, deflated(b)))); };
    parts.prepend(stream(before));
    parts << stream(after);
    dict->set("Contents", Obj::array(parts));
}

// words that aren't seen, but can be found and copied
Obj Writer::invisible(const PageState& p, const Sheet& sh, Obj* fonts) {
    QByteArray c = "\nBT 3 Tr\n";
    for (const Word& w : p.words) {
        const auto t = (w.text + ' ').toUcs4();
        if (w.text.isEmpty() || w.box.width() < .1 || w.box.height() < .1) continue;
        const bool side = w.turn % 180;
        const double len = side ? w.box.height() : w.box.width(), high = side ? w.box.width() : w.box.height();
        const double scale = len / (high * double(t.size() - 1));
        // where its first letter stands, and where it goes from there
        QPointF at;
        double cs = 1, sn = 0;
        switch (w.turn) {
        case 90: at = w.box.bottomRight(), cs = 0, sn = 1; break;
        case 180: at = w.box.topRight(), cs = -1; break;
        case 270: at = w.box.topLeft(), cs = 0, sn = -1; break;
        default: at = w.box.bottomLeft(); break;
        }
        const QPointF u = sh.out(at) + QPointF(-sn, cs) * (high * .2);
        c += number(cs * high) + ' ' + number(sn * high) + ' ' + number(-sn * high) + ' ' + number(cs * high) + ' ' + number(u.x()) + ' ' + number(u.y()) + " Tm " + number(scale * 100) + " Tz\n";
        int font = -1;
        QByteArray run;
        auto flush = [&] {
            if (run.isEmpty()) return;
            if (fontNums.value(font) == 0) {
                while (fontNums.size() <= font) fontNums << 0;
                fontNums[font] = fresh();
            }
            const QByteArray name = "FpT" + QByteArray::number(font);
            fonts->set(name, Obj::ref(fontNums[font]));
            c += "/" + name + " 1 Tf <" + run.toHex() + "> Tj\n";
            run.clear();
        };
        for (const uint ch : t) {
            int n = letters.value(ch, -1);
            if (n < 0) {
                n = int(letterList.size());
                letters.insert(ch, n);
                letterList << ch;
            }
            if (n / 200 != font) {
                flush();
                font = n / 200;
            }
            run += char(n % 200 + 1);
        }
        flush();
    }
    c += "ET\n";
    return Obj::string(c);
}

void Writer::finishFonts() {
    if (fontNums.isEmpty()) return;
    const int empty = add(Obj::stream({}, "1000 0 0 -200 1000 800 d1\n"));
    for (int k = 0; k < fontNums.size(); ++k) {
        if (!fontNums[k]) continue;
        const int n = int(qMin<qsizetype>(200, letterList.size() - k * 200));
        Array widths, names{Obj::integer(1)};
        QByteArray map = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n/CMapName /FpT def\n/CMapType 2 def\n1 begincodespacerange\n<01> <FF>\nendcodespacerange\n";
        for (int at = 0; at < n; at += 100) {
            const int some = qMin(100, n - at);
            map += QByteArray::number(some) + " beginbfchar\n";
            for (int i = 0; i < some; ++i) {
                const char32_t c = letterList[k * 200 + at + i];
                QByteArray u;
                for (QChar q : QString::fromUcs4(&c, 1)) u += QByteArray::number(q.unicode(), 16).rightJustified(4, '0');
                map += "<" + QByteArray::number(at + i + 1, 16).rightJustified(2, '0') + "> <" + u + ">\n";
            }
            map += "endbfchar\n";
        }
        map += "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
        for (int i = 0; i < n; ++i) {
            widths << Obj::integer(1000);
            names << Obj::name("g");
        }
        objs.insert(fontNums[k], Obj::dict({{"Type", Obj::name("Font")}, {"Subtype", Obj::name("Type3")}, {"FontBBox", Obj::numbers({0, -200, 1000, 800})}, {"FontMatrix", Obj::numbers({.001, 0, 0, .001, 0, 0})},
                                            {"FirstChar", Obj::integer(1)}, {"LastChar", Obj::integer(n)}, {"Widths", Obj::array(widths)}, {"CharProcs", Obj::dict({{"g", Obj::ref(empty)}})},
                                            {"Encoding", Obj::dict({{"Type", Obj::name("Encoding")}, {"Differences", Obj::array(names)}})}, {"Resources", Obj::dict()},
                                            {"ToUnicode", Obj::ref(add(Obj::stream({{"Filter", Obj::name("FlateDecode")}}, deflated(map))))}}));
    }
}

// what was put onto the page becomes part of it
void Writer::flatten(Obj*, const Array& annots, const QRectF&, QByteArray* content, Obj* xobjects) {
    for (const Obj& ref : annots) {
        const Obj a = resolve(ref);
        const Obj sub = get(a, "Subtype");
        if (sub.isName("Link") || sub.isName("Popup")) continue;
        const qint64 flags = get(a, "F").toInt();
        if (flags & 2 || flags & 32) continue;
        Obj n = get(a, "AP").get("N");
        Obj ap = resolve(n);
        if (ap.t == Obj::Dic) {
            const Obj as = get(a, "AS");
            n = ap.get(as.t == Obj::Name ? as.s.constData() : "Off");
            ap = resolve(n);
        }
        if (ap.t != Obj::Stream || n.t != Obj::Ref) continue;
        auto nums4 = [&](const Obj& x) {
            QVector<double> v;
            for (const Obj& e : resolve(x).arr()) v << resolve(e).num();
            return v;
        };
        const auto bb = nums4(ap.get("BBox")), mx = nums4(ap.get("Matrix")), rc = nums4(a.get("Rect"));
        if (bb.size() < 4 || rc.size() < 4) continue;
        const QTransform m = mx.size() >= 6 ? QTransform(mx[0], mx[1], mx[2], mx[3], mx[4], mx[5]) : QTransform();
        const QRectF b = m.mapRect(QRectF(QPointF(qMin(bb[0], bb[2]), qMin(bb[1], bb[3])), QPointF(qMax(bb[0], bb[2]), qMax(bb[1], bb[3]))));
        const QRectF r(QPointF(qMin(rc[0], rc[2]), qMin(rc[1], rc[3])), QPointF(qMax(rc[0], rc[2]), qMax(rc[1], rc[3])));
        if (b.width() <= 0 || b.height() <= 0) continue;
        const double sx = r.width() / b.width(), sy = r.height() / b.height();
        const QByteArray name = "FpA" + QByteArray::number(n.i);
        xobjects->set(name, n);
        *content += "q " + number(sx) + " 0 0 " + number(sy) + ' ' + number(r.left() - b.left() * sx) + ' ' + number(r.top() - b.top() * sy) + " cm /" + name + " Do Q\n";
    }
}

void Writer::page(int i) {
    const PageState& p = pages[i];
    const int num = nums[i];
    const bool ours = p.src == 0 && !objs.contains(num) && used.contains(num);
    const bool first = ours;
    const Doc::Source* src = p.src >= 0 ? d.sources[p.src].get() : nullptr;
    Sheet sh;
    Obj dict;
    Array annots;
    bool changed = treeChanged;
    if (src) {
        sh = src->sheets[p.sheet];
        const Obj base = src->file.load(sh.num);
        const Array as = src->file.get(base, "Annots").arr();
        bool someGone = false;
        auto keyAt = [&](int k) { return as[k].t == Obj::Ref ? int(as[k].i) : -(sh.num * 4096 + k + 1); };
        for (int k = 0; k < as.size(); ++k) {
            const int key = keyAt(k);
            if (hiddenOf(p.src).contains(key)) {
                someGone = true;
                continue;
            }
            const QByteArray sub = src->file.get(src->file.resolve(as[k]), "Subtype").s;
            if (o.noMarks && sub != "Widget" && sub != "Link") {
                someGone = true;
                continue;
            }
            annots << as[k];
        }
        if (first) {
            dict = base;
            changed = changed || someGone;
            if (treeChanged)
                for (const char* k : {"Resources", "MediaBox", "CropBox"})
                    if (!dict.dic().contains(k))
                        if (const Obj v = inherited(src->file, sh.num, k); !v.isNull()) dict.set(k, v);
        } else {
            // a copy of it, with all that belongs to it
            dict = Obj::dict({{"Type", Obj::name("Page")}});
            Obj whole = base;
            for (const char* k : {"Parent", "StructParents", "B", "AA", "Annots", "Thumb", "PieceInfo"}) whole.remove(k);
            for (const char* k : {"Resources", "MediaBox", "CropBox"})
                if (!whole.dic().contains(k))
                    if (const Obj v = inherited(src->file, sh.num, k); !v.isNull()) whole.set(k, v);
            Array mine;
            const bool same = p.src == 0;
            for (const Obj& a : std::as_const(annots)) {
                Obj x = src->file.resolve(a);
                const QByteArray sub = src->file.get(x, "Subtype").s;
                if (sub == "Popup") continue;
                for (const char* k : {"P", "Parent", "Popup", "StructParent", "AA"}) x.remove(k);
                if (sub == "Link" && !same) {
                    // only to pages that come along
                    if (x.dic().contains("Dest") || src->file.get(src->file.get(x, "A"), "S").s != "URI") {
                        const Place to = d.targetOf(src->file, src->pageOf, src->sheets, x);
                        x.remove("A");
                        x.remove("Dest");
                        if (to.page < 0 || !copiedPages.contains(src->sheets[to.page].num)) continue;
                        x.set("Dest", Obj::array({Obj::ref(src->sheets[to.page].num), Obj::name("Fit")}));
                    }
                }
                if (sub == "Widget") {  // only what it looks like
                    Obj n = src->file.get(x, "AP").get("N");
                    const Obj ap = src->file.resolve(n);
                    if (ap.t == Obj::Dic) n = ap.get(src->file.get(x, "AS").t == Obj::Name ? src->file.get(x, "AS").s.constData() : "Off");
                    if (src->file.resolve(n).t != Obj::Stream) continue;
                    x = Obj::dict({{"Type", Obj::name("Annot")}, {"Subtype", Obj::name("Stamp")}, {"Rect", x.get("Rect")}, {"F", Obj::integer(4)}, {"AP", Obj::dict({{"N", n}})}});
                }
                x.remove("IRT");
                mine << Obj::ref(add(same ? x : copy(src->file, x)));
            }
            annots = mine;
            for (auto it = whole.dic().begin(); it != whole.dic().end(); ++it) dict.set(it.key(), same ? it.value() : copy(src->file, it.value()));
            if (!same) copyAll(src->file);
            changed = true;
        }
        if (p.rotate != sh.rotate || (!first && p.rotate)) {
            dict.set("Rotate", Obj::integer(p.rotate));
            changed = true;
        } else if (treeChanged) {
            dict.set("Rotate", Obj::integer(p.rotate));
        }
    } else {
        sh.box = QRectF({0, 0}, p.size);
        dict = Obj::dict({{"Type", Obj::name("Page")}, {"MediaBox", Obj::numbers({0, 0, p.size.width(), p.size.height()})}, {"Resources", Obj::dict()}});
        if (p.rotate) dict.set("Rotate", Obj::integer(p.rotate));
        if (!p.image.isEmpty())
            if (const int n = image(p.image)) {
                dict.set("Resources", Obj::dict({{"XObject", Obj::dict({{"Im0", Obj::ref(n)}})}}));
                const QByteArray c = "q " + number(p.size.width()) + " 0 0 " + number(p.size.height()) + " 0 0 cm /Im0 Do Q\n";
                dict.set("Contents", Obj::ref(add(Obj::stream({}, c))));
            }
        changed = true;
    }
    if (!p.crop.isNull()) {
        dict.set("CropBox", rect(near(sh.out(p.crop))));
        changed = true;
    }
    if (!o.noMarks)
        for (const Mark& m : p.marks) {
            if (m.kind == Mark::Kept) continue;
            annots << Obj::ref(annot(m, p, sh, num, first));
            changed = true;
        }
    QByteArray after;
    Obj fonts = Obj::dict(), xobjects = Obj::dict();
    if (!p.words.isEmpty()) after += invisible(p, sh, &fonts).s;
    if (o.flatten) {
        flatten(&dict, annots, sh.box, &after, &xobjects);
        Array left;
        for (const Obj& a : std::as_const(annots))
            if (get(resolve(a), "Subtype").isName("Link")) left << a;
        changed = changed || left.size() != annots.size();
        annots = left;
    }
    if (!after.isEmpty()) {
        Obj res = dict.dic().contains("Resources") ? get(dict, "Resources") : src ? resolve(inherited(src->file, sh.num, "Resources")) : Obj::dict();
        if (!res.hasDict()) res = Obj::dict();
        auto merge = [&](const char* k, const Obj& with) {
            if (with.dic().isEmpty()) return;
            Obj have = get(res, k);
            if (!have.hasDict()) have = Obj::dict();
            for (auto it = with.dic().begin(); it != with.dic().end(); ++it) have.set(it.key(), it.value());
            res.set(k, have);
        };
        merge("Font", fonts);
        merge("XObject", xobjects);
        dict.set("Resources", res);
        addContent(&dict, nullptr, "q\n", "\nQ\n" + after);
        changed = true;
    }
    if (!changed) return;
    if (annots.isEmpty()) dict.remove("Annots");
    else dict.set("Annots", Obj::array(annots));
    objs.insert(num, dict);
}

void Writer::form() {
    if (s.fields.isEmpty()) return;
    for (auto it = s.fields.begin(); it != s.fields.end(); ++it) {
        const Field* x = nullptr;
        for (const Field& k : d.fields)
            if (k.num == it.key()) x = &k;
        if (!x) continue;
        Obj fo = load(x->num);
        if (!fo.hasDict()) continue;
        const QString& v = it.value();
        const bool tick = x->kind == Field::Check || x->kind == Field::Radio;
        if (tick) {
            fo.set("V", Obj::name(v.isEmpty() ? QByteArray("Off") : v.toLatin1()));
        } else if (x->kind == Field::List && x->several && v.contains('\n')) {
            Array a;
            for (const QString& k : v.split('\n')) a << Obj::text(k);
            fo.set("V", Obj::array(a));
        } else {
            fo.set("V", Obj::text(x->kind == Field::Text ? QString(v).replace('\n', '\r') : v));
        }
        fo.remove("I");
        fo.remove("RV");
        objs.insert(x->num, fo);
        for (const Field::Widget& w : x->widgets) {
            Obj wo = load(w.num);
            if (tick) {
                wo.set("AS", Obj::name(!w.on.isEmpty() && v == QString::fromLatin1(w.on) ? w.on : QByteArray("Off")));
            } else {
                const Sheet& sh = d.sources[0]->sheets[w.page];
                const QRectF r = near(sh.out(w.box));
                wo.set("AP", Obj::dict({{"N", Obj::ref(form(fieldLook(*x, w, v, false), sh, r, 1, true))}}));
            }
            objs.insert(w.num, wo);
        }
    }
}

void Writer::outline() {
    const Obj root = trailer.value("Root");
    Obj cat = resolve(root);
    struct Item {
        Heading h;
        int num = 0, parent = -1;
        QVector<int> kids;
    };
    QVector<Item> items;
    QVector<int> at;  // the last one of each depth
    // without those whose page is gone, unless there is something below
    QVector<Heading> list;
    for (int i = 0; i < s.outline.size(); ++i) {
        const Heading& h = s.outline[i];
        const bool gone = h.target && !numOf.contains(h.target);
        if (gone) {
            bool below = false;
            for (int k = i + 1; k < s.outline.size() && s.outline[k].depth > h.depth; ++k) below = below || !s.outline[k].target || numOf.contains(s.outline[k].target);
            if (!below) continue;
        }
        list << h;
    }
    for (const Heading& h : std::as_const(list)) {
        Item it;
        it.h = h;
        it.num = fresh();
        const int depth = qMin(h.depth, int(at.size()));
        it.parent = depth > 0 ? at[depth - 1] : -1;
        at.resize(depth);
        at << int(items.size());
        if (it.parent >= 0) items[it.parent].kids << int(items.size());
        items << it;
    }
    if (items.isEmpty()) {
        cat.remove("Outlines");
        objs.insert(int(root.i), cat);
        return;
    }
    const int top = fresh();
    QVector<int> tops;
    for (int i = 0; i < items.size(); ++i)
        if (items[i].parent < 0) tops << i;
    for (int i = 0; i < items.size(); ++i) {
        const Item& it = items[i];
        const QVector<int>& row = it.parent < 0 ? tops : items[it.parent].kids;
        const int k = int(row.indexOf(i));
        Obj x = Obj::dict({{"Title", Obj::text(it.h.title)}, {"Parent", Obj::ref(it.parent < 0 ? top : items[it.parent].num)}});
        if (k > 0) x.set("Prev", Obj::ref(items[row[k - 1]].num));
        if (k + 1 < row.size()) x.set("Next", Obj::ref(items[row[k + 1]].num));
        if (!it.kids.isEmpty()) {
            x.set("First", Obj::ref(items[it.kids.first()].num));
            x.set("Last", Obj::ref(items[it.kids.last()].num));
            x.set("Count", Obj::integer(-it.kids.size()));
        }
        if (const int to = numOf.value(it.h.target, 0)) {
            Obj y;
            if (it.h.to.y >= 0) {
                const PageState& p = pages[int(nums.indexOf(to))];
                const double top = p.src >= 0 ? d.sources[p.src]->sheets[p.sheet].box.bottom() : p.size.height();
                y = Obj::real(near(top - it.h.to.y));
            }
            x.set("Dest", Obj::array({Obj::ref(to), Obj::name("XYZ"), Obj(), y, Obj()}));
        } else if (!it.h.to.url.isEmpty()) {
            x.set("A", Obj::dict({{"S", Obj::name("URI")}, {"URI", Obj::string(it.h.to.url.toUtf8())}}));
        }
        objs.insert(it.num, x);
    }
    objs.insert(top, Obj::dict({{"Type", Obj::name("Outlines")}, {"First", Obj::ref(items[tops.first()].num)}, {"Last", Obj::ref(items[tops.last()].num)}, {"Count", Obj::integer(tops.size())}}));
    cat.set("Outlines", Obj::ref(top));
    objs.insert(int(root.i), cat);
}

void Writer::build() {
    trailer = f.trailer();
    for (const PageState& p : s.pages)
        if (o.pages.isEmpty() || o.pages.contains(p.id)) pages << p;
    for (const PageState& p : d.first.pages)
        for (const Mark& m : p.marks) before.insert(m.id, &m);
    const auto& sheets = d.sources[0]->sheets;
    treeChanged = pages.size() != sheets.size();
    for (int i = 0; i < pages.size() && !treeChanged; ++i) treeChanged = pages[i].src != 0 || pages[i].sheet != i;
    QHash<int, QHash<int, int>> newPages;  // by file: from its page to the first new one
    for (const PageState& p : std::as_const(pages)) {
        int n = 0;
        if (p.src == 0 && !used.contains(sheets[p.sheet].num)) {
            n = sheets[p.sheet].num;
            used << n;
        } else {
            n = fresh();
            if (p.src > 0 && !newPages[p.src].contains(d.sources[p.src]->sheets[p.sheet].num)) newPages[p.src].insert(d.sources[p.src]->sheets[p.sheet].num, n);
        }
        nums << n;
        numOf.insert(p.id, n);
    }
    for (const Sheet& sh : sheets)
        if (!used.contains(sh.num)) dropped << sh.num;
    form();
    // the pages of one file after those of another
    QVector<int> files{-1, 0};
    for (auto it = newPages.begin(); it != newPages.end(); ++it) files << it.key();
    QSet<int> done;
    for (int src : files) {
        copied.clear();
        toCopy.clear();
        copiedPages = newPages.value(src);
        for (int i = 0; i < pages.size(); ++i)
            if (pages[i].src == src) page(i);
    }
    finishFonts();
    const Obj rootRef = trailer.value("Root");
    const int rootNum = int(rootRef.i);
    if (treeChanged) {
        Obj cat = resolve(rootRef);
        const Obj tree = cat.get("Pages");
        const int treeNum = tree.t == Obj::Ref ? int(tree.i) : fresh();
        Array kids;
        for (int i = 0; i < pages.size(); ++i) {
            Obj p = load(nums[i]);
            p.set("Parent", Obj::ref(treeNum));
            p.set("Type", Obj::name("Page"));
            objs.insert(nums[i], p);
            kids << Obj::ref(nums[i]);
        }
        objs.insert(treeNum, Obj::dict({{"Type", Obj::name("Pages")}, {"Kids", Obj::array(kids)}, {"Count", Obj::integer(kids.size())}}));
        cat.set("Pages", Obj::ref(treeNum));
        cat.remove("PageLabels");
        // where it opened may be gone
        cat.remove("OpenAction");
        objs.insert(rootNum, cat);
    }
    if (s.outlineChanged || !dropped.isEmpty()) outline();
    Obj cat = resolve(rootRef);
    bool catChanged = false;
    if ((!s.fields.isEmpty() || o.flatten || !dropped.isEmpty()) && cat.dic().contains("AcroForm")) {
        Obj af = get(cat, "AcroForm");
        if (o.flatten) {
            cat.remove("AcroForm");
        } else {
            af.remove("XFA");
            if (!dropped.isEmpty()) {
                // fields that stand on no page any more
                QSet<int> gone;
                for (const Field& x : d.fields) {
                    bool left = false;
                    for (const auto& w : x.widgets) left = left || !dropped.contains(sheets[w.page].num);
                    if (!left) gone << x.num;
                }
                std::function<bool(const Obj&, int)> prune = [&](const Obj& ref, int depth) {  // anything left of it?
                    if (ref.t != Obj::Ref || depth > 30) return true;
                    if (gone.contains(int(ref.i))) return false;
                    Obj n = load(int(ref.i));
                    const Array kids = get(n, "Kids").arr();
                    if (kids.isEmpty()) return true;
                    Array left;
                    for (const Obj& k : kids)
                        if (prune(k, depth + 1)) left << k;
                    if (left.isEmpty()) return false;
                    if (left.size() != kids.size()) {
                        n.set("Kids", Obj::array(left));
                        objs.insert(int(ref.i), n);
                    }
                    return true;
                };
                Array left;
                for (const Obj& k : get(af, "Fields").arr())
                    if (prune(k, 0)) left << k;
                af.set("Fields", Obj::array(left));
            }
            if (const Obj r = cat.get("AcroForm"); r.t == Obj::Ref) objs.insert(int(r.i), af);
            else cat.set("AcroForm", af);
        }
        catChanged = true;
    }
    if (s.noInfo) {
        trailer.remove("Info");
        cat.remove("Metadata");
        cat.remove("PieceInfo");
        catChanged = true;
    } else {
        Obj info = resolve(trailer.value("Info"));
        if (!info.hasDict()) info = Obj::dict();
        if (s.infoChanged) {
            for (auto it = s.info.begin(); it != s.info.end(); ++it) {
                if (it.value().isEmpty()) info.remove(it.key());
                else if (it.key() != "CreationDate" && it.key() != "ModDate") info.set(it.key(), Obj::text(it.value()));
            }
            cat.remove("Metadata");  // it says the same, in another way
            catChanged = true;
        }
        info.set("ModDate", Obj::string(dateNow()));
        const Obj r = trailer.value("Info");
        const int n = r.t == Obj::Ref ? int(r.i) : fresh();
        objs.insert(n, info);
        trailer.insert("Info", Obj::ref(n));
    }
    if (catChanged) objs.insert(rootNum, cat);
}

void Writer::write(int num, const Obj& x, QIODevice* out, const QHash<int, int>* renumber) {
    QByteArray b = QByteArray::number(num) + " 0 obj\n";
    pdf::write(x, &b, renumber);
    b += "\nendobj\n";
    out->write(b);
}

QByteArray Writer::added() {
    QByteArray b = "\n";
    const qint64 base = f.data().size();
    QList<int> list = objs.keys();
    std::sort(list.begin(), list.end());
    QMap<int, qint64> at;
    for (int n : list) {
        Obj x = objs.value(n);
        f.encrypt(&x, n);
        at.insert(n, base + b.size());
        b += QByteArray::number(n) + " 0 obj\n";
        pdf::write(x, &b);
        b += "\nendobj\n";
    }
    Dict t;
    for (const char* k : {"Root", "Info", "ID", "Encrypt"})
        if (trailer.contains(k)) t.insert(k, trailer.value(k));
    if (const QByteArray id = f.id(); !id.isEmpty()) {
        QByteArray now(16, '\0');
        QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(now.data()), 4);
        t.insert("ID", Obj::array({Obj::string(id), Obj::string(now)}));
    }
    t.insert("Prev", Obj::integer(f.startXref()));
    const qint64 x = base + b.size();
    if (f.usesXrefStream()) {
        const int self = next++;
        at.insert(self, x);
        t.insert("Type", Obj::name("XRef"));
        t.insert("Size", Obj::integer(next));
        t.insert("W", Obj::array({Obj::integer(1), Obj::integer(5), Obj::integer(1)}));
        Array index;
        QByteArray rows;
        for (auto it = at.begin(); it != at.end();) {
            const int from = it.key();
            int n = 0;
            while (it != at.end() && it.key() == from + n) {
                rows += char(1);
                for (int k = 4; k >= 0; --k) rows += char(it.value() >> (8 * k));
                rows += char(0);
                ++n;
                ++it;
            }
            index << Obj::integer(from) << Obj::integer(n);
        }
        t.insert("Index", Obj::array(index));
        t.insert("Filter", Obj::name("FlateDecode"));
        b += QByteArray::number(self) + " 0 obj\n";
        pdf::write(Obj::stream(t, deflated(rows)), &b);
        b += "\nendobj\n";
    } else {
        t.insert("Size", Obj::integer(next));
        b += "xref\n0 1\n0000000000 65535 f \n";
        for (auto it = at.begin(); it != at.end();) {
            const int from = it.key();
            QByteArray rows;
            int n = 0;
            while (it != at.end() && it.key() == from + n) {
                rows += QByteArray::number(it.value()).rightJustified(10, '0') + " 00000 n \n";
                ++n;
                ++it;
            }
            b += QByteArray::number(from) + ' ' + QByteArray::number(n) + '\n' + rows;
        }
        b += "trailer\n";
        pdf::write(Obj::dict(t), &b);
        b += '\n';
    }
    b += "startxref\n" + QByteArray::number(x) + "\n%%EOF\n";
    return b;
}

void Writer::refs(const Obj& x, QVector<int>* out) const {
    if (x.t == Obj::Ref) {
        if (!dropped.contains(int(x.i))) out->append(int(x.i));
    } else if (x.t == Obj::Arr) {
        for (const Obj& e : x.arr()) refs(e, out);
    } else if (x.hasDict()) {
        for (auto it = x.dic().begin(); it != x.dic().end(); ++it)
            if (!(x.t == Obj::Stream && it.key() == "Length")) refs(it.value(), out);
    }
}

// a picture with no more dots than are seen
Obj Writer::smaller(int num, Obj x) {
    if (o.picturesTo <= 0 || !get(x, "Subtype").isName("Image") || !shownAs.contains(num)) return x;
    for (const char* k : {"ImageMask", "Mask", "Decode", "Intent"})
        if (x.dic().contains(k)) return x;
    const int w = int(get(x, "Width").toInt()), h = int(get(x, "Height").toInt());
    if (w < 64 || h < 64 || qint64(w) * h > 200'000'000 || get(x, "BitsPerComponent").toInt(8) != 8) return x;
    const Obj cs = get(x, "ColorSpace");
    int n = cs.isName("DeviceRGB") ? 3 : cs.isName("DeviceGray") ? 1 : 0;
    if (cs.t == Obj::Arr && !cs.arr().isEmpty() && resolve(cs.arr()[0]).isName("ICCBased") && cs.arr().size() > 1) n = int(get(resolve(cs.arr()[1]), "N").toInt());
    if (n != 1 && n != 3) return x;
    const QSizeF pts = shownAs.value(num);
    const double k = qMin(1., qMax(pts.width() / 72 * o.picturesTo / w, pts.height() / 72 * o.picturesTo / h));
    bool picture = false;
    const QByteArray data = f.decoded(x, &picture);
    QImage img;
    if (picture) {
        const Obj fl = get(x, "Filter");
        if (!(fl.isName("DCTDecode") || (fl.t == Obj::Arr && fl.arr().size() && resolve(fl.arr().last()).isName("DCTDecode")))) return x;
        if (jpegColours(data) != n) return x;
        img = QImage::fromData(data);
    } else if (data.size() >= qint64(w) * h * n) {
        img = QImage(reinterpret_cast<const uchar*>(data.constData()), w, h, qsizetype(w) * n, n == 1 ? QImage::Format_Grayscale8 : QImage::Format_RGB888).copy();
    }
    if (img.isNull()) return x;
    if (k < .77) img = img.scaled(qMax(1, int(w * k)), qMax(1, int(h * k)), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QByteArray out;
    QBuffer b(&out);
    b.open(QIODevice::WriteOnly);
    img.convertToFormat(n == 1 ? QImage::Format_Grayscale8 : QImage::Format_RGB888).save(&b, "JPEG", 75);
    if (out.isEmpty() || out.size() > x.s.size() * 9 / 10) return x;
    Dict m = x.dic();
    m.insert("Width", Obj::integer(img.width()));
    m.insert("Height", Obj::integer(img.height()));
    m.insert("Filter", Obj::name("DCTDecode"));
    m.remove("DecodeParms");
    return Obj::stream(m, out);
}

bool Writer::whole(QIODevice* out, QString* err) {
    const bool sealed = s.protect == State::Locked || !o.older.isEmpty(), plain = s.protect == State::Open || !f.encrypted();
    QByteArray fresh(16, '\0');
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(fresh.data()), 4);
    Lock lock;
    if (sealed) lock = o.older.isEmpty() ? Lock::make(s.userPassword, s.ownerPassword, s.permissions) : Lock::older(o.older, fresh);
    if (sealed && lock.v == 5) {
        const Obj r = trailer.value("Root");
        Obj cat = resolve(r);
        cat.set("Extensions", Obj::dict({{"ADBE", Obj::dict({{"BaseVersion", Obj::name("1.7")}, {"ExtensionLevel", Obj::integer(8)}})}}));
        objs.insert(int(r.i), cat);
    }
    if (o.picturesTo > 0) shownAs = pictureSizes(f, d.sources[0]->sheets);
    // everything that can be reached
    QVector<int> order;
    QHash<int, int> to;
    QVector<int> todo;
    auto reach = [&](int n) {
        if (n <= 0 || to.contains(n)) return;
        to.insert(n, int(order.size()) + 1);
        order << n;
        todo << n;
    };
    for (const char* k : {"Root", "Info"})
        if (const Obj r = trailer.value(k); r.t == Obj::Ref) reach(int(r.i));
    QSet<int> streams;
    while (!todo.isEmpty()) {
        const int n = todo.takeLast();
        const Obj x = load(n);
        if (x.t == Obj::Stream) streams << n;
        QVector<int> r;
        refs(x, &r);
        for (int k : std::as_const(r)) reach(k);
        if (order.size() % 4096 == 0) f.keepOnly(16'000'000);
    }
    auto protectedBytes = [&](const QByteArray& b, int num) { return sealed ? lock.seal(b, num) : plain ? b : f.encryptBytes(b, num, true); };
    std::function<void(Obj*, int)> strings = [&](Obj* x, int num) {  // and what is in them
        if (x->t == Obj::String) x->s = sealed ? lock.seal(x->s, num) : f.encryptBytes(x->s, num, false);
        else if (x->t == Obj::Arr) {
            auto a = std::make_shared<Array>(x->arr());
            for (auto& e : *a) strings(&e, num);
            x->a = a;
        } else if (x->hasDict()) {
            auto m = std::make_shared<Dict>(x->dic());
            for (auto it = m->begin(); it != m->end(); ++it) strings(&it.value(), num);
            x->m = m;
        }
    };
    qint64 at = 0;
    bool good = true;
    auto put = [&](const QByteArray& b) {
        good = good && out->write(b) == b.size();
        at += b.size();
    };
    put("%PDF-1.7\n%\xe2\xe3\xcf\xd3\n");
    int count = int(order.size()) + 1;
    struct Where {
        int type = 0;
        qint64 a = 0;
        int b = 0;
    };
    QVector<Where> where(count);
    // the big ones stand for themselves, the small ones are packed together
    QVector<int> batch;
    QByteArray body, head;
    auto flush = [&] {
        if (batch.isEmpty()) return;
        const int num = count++;
        where.resize(count);
        for (int k = 0; k < batch.size(); ++k) where[batch[k]] = {2, num, k};
        Dict m{{"Type", Obj::name("ObjStm")}, {"N", Obj::integer(batch.size())}, {"First", Obj::integer(head.size())}, {"Filter", Obj::name("FlateDecode")}};
        where[num] = {1, at, 0};
        QByteArray b = QByteArray::number(num) + " 0 obj\n";
        pdf::write(Obj::stream(m, protectedBytes(deflated(head + body), num)), &b);
        put(b + "\nendobj\n");
        batch.clear();
        body.clear();
        head.clear();
    };
    for (int k = 0; k < order.size() && good; ++k) {
        const int num = k + 1;
        Obj x = load(order[k]);
        if (x.t == Obj::Stream) {
            x = smaller(order[k], x);
            if (!x.dic().contains("Filter") && x.s.size() > 200) {
                x.set("Filter", Obj::name("FlateDecode"));
                x.s = deflated(x.s);
            }
            if (sealed || !plain) {
                const QByteArray raw = x.s;
                const bool readable = !sealed && f.openMetadata() && get(x, "Type").isName("Metadata");
                Obj dic = Obj::dict(x.dic());
                strings(&dic, num);
                x = Obj::stream(dic.dic(), readable ? raw : protectedBytes(raw, num));
            }
            where[num] = {1, at, 0};
            QByteArray b = QByteArray::number(num) + " 0 obj\n";
            pdf::write(x, &b, &to);
            put(b + "\nendobj\n");
        } else {
            QByteArray b;
            pdf::write(x, &b, &to);
            head += QByteArray::number(num) + ' ' + QByteArray::number(body.size()) + ' ';
            body += b + '\n';
            batch << num;
            if (batch.size() >= 100) flush();
        }
        if (k % 2048 == 0) f.keepOnly(16'000'000);
    }
    flush();
    Dict t{{"Type", Obj::name("XRef")}, {"W", Obj::array({Obj::integer(1), Obj::integer(5), Obj::integer(2)})}, {"Filter", Obj::name("FlateDecode")}};
    for (const char* k : {"Root", "Info"})
        if (const Obj r = trailer.value(k); r.t == Obj::Ref && to.contains(int(r.i))) t.insert(k, Obj::ref(to.value(int(r.i))));
    t.insert("ID", Obj::array({Obj::string(f.id().isEmpty() || sealed ? fresh : f.id()), Obj::string(fresh)}));
    if (sealed) t.insert("Encrypt", lock.dict);
    else if (!plain) t.insert("Encrypt", f.resolve(f.trailer().value("Encrypt")));
    const int self = count++;
    where.resize(count);
    where[self] = {1, at, 0};
    t.insert("Size", Obj::integer(count));
    QByteArray rows;
    for (const Where& w : std::as_const(where)) {
        rows += char(w.type);
        for (int k = 4; k >= 0; --k) rows += char(w.a >> (8 * k));
        rows += char(w.b >> 8);
        rows += char(w.b);
    }
    const qint64 x = at;
    QByteArray b = QByteArray::number(self) + " 0 obj\n";
    pdf::write(Obj::stream(t, deflated(rows)), &b);
    put(b + "\nendobj\nstartxref\n" + QByteArray::number(x) + "\n%%EOF\n");
    if (!good && err) *err = out->errorString();
    return good;
}

// ---------------------------------------------------------------- from outside
bool Doc::needsWhole(const State& s) const {
    if (file().repaired() || file().offset() > 0 || file().oldNumbers() || s.protect != State::Keep || s.noInfo) return true;
    // what was taken away shall be gone
    QSet<int> there;
    for (const PageState& p : s.pages)
        if (p.src == 0) there << p.sheet;
    if (there.size() < sources[0]->sheets.size()) return true;
    if (isSigned) return false;
    QSet<int> live;
    for (const PageState& p : s.pages)
        for (const Mark& m : p.marks)
            if (const auto it = origin_.constFind(m.id); it != origin_.constEnd()) live << it->second;
    for (int key : hidden(0, s)) {
        if (live.contains(key)) continue;
        if (key > 0 && file().get(file().load(key), "Subtype").isName("Popup")) continue;
        return true;
    }
    return false;
}

QByteArray Doc::update(const State& s) const {
    const Options o;
    Writer w(*this, s, o);
    w.build();
    return w.added();
}

bool Doc::write(const State& s, QIODevice* out, const Options& o, QString* err) const {
    Writer w(*this, s, o);
    w.build();
    if (o.whole || o.flatten || o.noMarks || o.picturesTo > 0 || !o.pages.isEmpty() || needsWhole(s)) return w.whole(out, err);
    const QByteArray& b = file().data();
    if (out->write(b) == b.size()) {
        const QByteArray a = w.added();
        if (out->write(a) == a.size()) return true;
    }
    if (err) *err = out->errorString();
    return false;
}

// the pages without what Freepad shows itself
QString Doc::shownFile(int src, const State& st) {
    Source& s = *sources[src];
    const QSet<int> without = hidden(src, st);
    const bool newer = s.file.encryption() == 5;  // what Windows' reader doesn't know: for it, the copy is locked in an older way
    if (without.isEmpty() && !newer && !s.bytes->path.isEmpty()) {
        s.shownPassword = s.password;
        return s.bytes->path;
    }
    if (s.shown && s.shownWithout == without) return s.shown->path;
    const QString path = tempFile();
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return s.bytes->path;
    bool ok;
    if (src == 0) {
        State bare;
        for (const PageState& p : first.pages) {
            PageState q = p;
            q.marks.clear();
            bare.pages << q;
        }
        // those that stay are there
        for (auto it = s.kept.begin(); it != s.kept.end(); ++it)
            if (!without.contains(it.key())) {
                Mark m;
                m.id = it.value();
                m.kind = Mark::Kept;
                bare.pages[0].marks << m;
            }
        Options op;
        s.shownPassword = s.password;
        if (newer) {
            QByteArray key(16, '\0');
            QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(key.data()), 4);
            op.older = key.toHex();
            s.shownPassword = QString::fromLatin1(op.older);
        }
        Writer w(*this, bare, op);
        w.build();
        QString err;
        if (newer || file().repaired() || file().offset() > 0 || file().oldNumbers()) ok = w.whole(&out, &err);
        else {
            ok = out.write(file().data()) == file().data().size();
            ok = ok && out.write(w.added()) > 0;
        }
    } else {
        File::Error e;
        auto own = openBytes(s.bytes, s.password, &e);
        if (own) {
            own->sources[0]->managed += without;
            QFile from(own->shownFile(0, own->first));
            ok = from.open(QIODevice::ReadOnly) && out.write(from.readAll()) > 0;
            s.shownPassword = own->sources[0]->shownPassword;
        } else {
            ok = false;
        }
    }
    out.close();
    if (!ok) {
        QFile::remove(path);
        return s.bytes->path;
    }
    s.shown = Bytes::file(path, true);
    s.shownWithout = without;
    return s.shown ? path : s.bytes->path;
}
}  // namespace pdf
