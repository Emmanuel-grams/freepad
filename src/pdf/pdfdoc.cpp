#include "pdfdoc.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QImageReader>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUuid>
#include <cmath>
#include <functional>

namespace pdf {
namespace {
QRectF rectOf(const File& f, const Obj& o) {
    const Array a = f.resolve(o).arr();
    if (a.size() < 4) return {};
    double v[4];
    for (int i = 0; i < 4; ++i) v[i] = qBound(-1e6, f.resolve(a[i]).num(), 1e6);
    return QRectF(QPointF(qMin(v[0], v[2]), qMin(v[1], v[3])), QPointF(qMax(v[0], v[2]), qMax(v[1], v[3])));
}

QColor colorOf(const File& f, const Obj& o) {
    const Array a = f.resolve(o).arr();
    double v[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4 && i < a.size(); ++i) v[i] = qBound(0., f.resolve(a[i]).num(), 1.);
    if (a.size() == 1) return QColor::fromRgbF(float(v[0]), float(v[0]), float(v[0]));
    if (a.size() == 3) return QColor::fromRgbF(float(v[0]), float(v[1]), float(v[2]));
    if (a.size() == 4) return QColor::fromRgbF(float((1 - v[0]) * (1 - v[3])), float((1 - v[1]) * (1 - v[3])), float((1 - v[2]) * (1 - v[3])));
    return {};
}

// "/Helv 12 Tf 0 g"
void readLook(const QByteArray& da, QByteArray* font, double* size, QColor* color) {
    Lexer l(da);
    QVector<Obj> had;
    Obj o;
    QByteArray w;
    while (l.next(&o, &w, false)) {
        if (w.isEmpty()) {
            had << o;
            continue;
        }
        const int n = int(had.size());
        auto v = [&](int back) { return float(qBound(0., had[n - back].num(), 1.)); };
        if (w == "Tf" && n >= 2) {
            *font = had[n - 2].s;
            *size = qBound(0., had[n - 1].num(), 400.);
        } else if (w == "g" && n >= 1) *color = QColor::fromRgbF(v(1), v(1), v(1));
        else if (w == "rg" && n >= 3) *color = QColor::fromRgbF(v(3), v(2), v(1));
        else if (w == "k" && n >= 4) *color = QColor::fromRgbF((1 - v(4)) * (1 - v(1)), (1 - v(3)) * (1 - v(1)), (1 - v(2)) * (1 - v(1)));
        had.clear();
    }
}

int keyOf(const Obj& ref, int pageNum, int index) { return ref.t == Obj::Ref ? int(ref.i) : -(pageNum * 4096 + index + 1); }

const char* KINDS[] = {"Ink", "Marker", "Highlight", "Underline", "Strike", "Squiggly", "Text", "Note", "Rect", "Oval", "Line", "Arrow", "Picture", "Cover", "Black", "Link"};

QByteArray imageBytes(const File& f, const Obj& st) {
    // only pictures that were put there by Freepad: JPEG, or plain colours
    if (st.t != Obj::Stream) return {};
    const int w = int(f.get(st, "Width").toInt()), h = int(f.get(st, "Height").toInt());
    if (w < 1 || h < 1 || qint64(w) * h > 120'000'000) return {};
    bool picture = false;
    const QByteArray data = f.decoded(st, &picture);
    if (picture) return f.get(st, "Filter").isName("DCTDecode") || f.get(st, "Filter").t == Obj::Arr ? data : QByteArray();
    const bool grey = f.get(st, "ColorSpace").isName("DeviceGray");
    if (data.size() < qint64(w) * h * (grey ? 1 : 3) || f.get(st, "BitsPerComponent").toInt(8) != 8) return {};
    const uchar* bits = reinterpret_cast<const uchar*>(data.constData());
    QImage img = grey ? QImage(bits, w, h, w, QImage::Format_Grayscale8).copy() : QImage(bits, w, h, qsizetype(w) * 3, QImage::Format_RGB888).copy();
    const Obj mask = f.get(st, "SMask");
    if (mask.t == Obj::Stream) {
        const QByteArray m = f.decoded(mask);
        if (m.size() >= qint64(w) * h && f.get(mask, "Width").toInt() == w && f.get(mask, "Height").toInt() == h) {
            img = img.convertToFormat(QImage::Format_ARGB32);
            img.setAlphaChannel(QImage(reinterpret_cast<const uchar*>(m.constData()), w, h, w, QImage::Format_Alpha8).copy());
        }
    }
    QByteArray out;
    QBuffer b(&out);
    b.open(QIODevice::WriteOnly);
    img.save(&b, "PNG");
    return out;
}

// what is in a tree of names
Obj named(const File& f, const Obj& node, const QByteArray& name, int depth, int* budget) {
    if (depth > 30 || --*budget < 0) return {};
    const Array names = f.get(node, "Names").arr();
    for (int i = 0; i + 1 < names.size(); i += 2)
        if (f.resolve(names[i]).s == name) return f.resolve(names[i + 1]);
    for (const Obj& k : f.get(node, "Kids").arr()) {
        const Obj kid = f.resolve(k);
        const Array lim = f.get(kid, "Limits").arr();
        if (lim.size() == 2 && (name < f.resolve(lim[0]).s || name > f.resolve(lim[1]).s)) continue;
        const Obj r = named(f, kid, name, depth + 1, budget);
        if (!r.isNull()) return r;
    }
    return {};
}
}  // namespace

int State::indexOf(quint64 id) const {
    for (int i = 0; i < pages.size(); ++i)
        if (pages[i].id == id) return i;
    return -1;
}

QDateTime dateOf(const QString& s) {
    static const QRegularExpression re("(\\d{4})(\\d\\d)?(\\d\\d)?(\\d\\d)?(\\d\\d)?(\\d\\d)?([Zz+-])?(\\d\\d)?'?(\\d\\d)?");
    const auto m = re.match(s);
    if (!m.hasMatch()) return {};
    auto n = [&](int i, int other) { return m.captured(i).isEmpty() ? other : m.captured(i).toInt(); };
    int off = 0;
    if (m.captured(7) == "+" || m.captured(7) == "-") off = (n(8, 0) * 3600 + n(9, 0) * 60) * (m.captured(7) == "-" ? -1 : 1);
    const QDate d(n(1, 2000), n(2, 1), n(3, 1));
    const QTime t(qMin(23, n(4, 0)), qMin(59, n(5, 0)), qMin(59, n(6, 0)));
    if (m.captured(7).isEmpty()) return QDateTime(d, t);
    return QDateTime(d, t, QTimeZone::fromSecondsAheadOfUtc(qBound(-50000, off, 50000))).toLocalTime();
}
QByteArray dateText(const QDateTime& when) {
    const QDateTime d = when.toUTC();
    return "D:" + d.toString("yyyyMMddHHmmss").toLatin1() + "Z";
}
QByteArray dateNow() { return dateText(QDateTime::currentDateTimeUtc()); }

QString Doc::tempFile() {
    const QString dir = QDir::tempPath() + "/Freepad";
    QDir().mkpath(dir);
    return dir + "/pdf-" + QUuid::createUuid().toString(QUuid::Id128) + ".pdf";
}
void Doc::cleanTemp() {
    // what an end without warning has left there; what is in use can't be removed
    QDir d(QDir::tempPath() + "/Freepad");
    const QDateTime old = QDateTime::currentDateTime().addSecs(-3600);
    for (const QFileInfo& f : d.entryInfoList({"pdf-*.pdf"}, QDir::Files))
        if (f.lastModified() < old) QFile::remove(f.filePath());
}

// ---------------------------------------------------------------- opening
std::shared_ptr<Doc> Doc::open(const QString& path, const QString& password, File::Error* err) {
    *err = File::Unreadable;
    const QString copy = tempFile();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || !f.copy(copy)) return nullptr;
    QFile::setPermissions(copy, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser);
    f.close();
    auto b = Bytes::file(copy, true);
    if (!b) {
        QFile::remove(copy);
        return nullptr;
    }
    return openBytes(b, password, err);
}

std::shared_ptr<Doc> Doc::openBytes(std::shared_ptr<Bytes> b, const QString& password, File::Error* err) {
    auto d = std::make_shared<Doc>();
    auto s = std::make_shared<Source>();
    s->bytes = b;
    s->password = password;
    d->sources << s;
    if (!d->read(password, err)) return nullptr;
    return d;
}

int Doc::addSource(const QString& path, const QString& password, File::Error* err) {
    *err = File::Unreadable;
    const QString copy = tempFile();
    if (!QFile::copy(path, copy)) return -1;
    QFile::setPermissions(copy, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser);
    auto b = Bytes::file(copy, true);
    return b ? addSource(b, password, err) : -1;
}
int Doc::addSource(std::shared_ptr<Bytes> b, const QString& password, File::Error* err) {
    auto s = std::make_shared<Source>();
    s->bytes = b;
    s->password = password;
    if (!s->file.open(b, password)) return *err = s->file.error(), -1;
    readPages(s.get());
    if (s->sheets.isEmpty()) return *err = File::Broken, -1;
    *err = File::Fine;
    sources << s;
    return int(sources.size()) - 1;
}

std::shared_ptr<Doc> Doc::empty(QSizeF size) {
    // the smallest file there is
    QByteArray b = "%PDF-1.7\n%\xe2\xe3\xcf\xd3\n";
    QVector<qint64> at;
    auto obj = [&](const QByteArray& o) {
        at << b.size();
        b += QByteArray::number(at.size()) + " 0 obj\n" + o + "\nendobj\n";
    };
    obj("<</Type/Catalog/Pages 2 0 R>>");
    obj("<</Type/Pages/Kids[3 0 R]/Count 1>>");
    obj("<</Type/Page/Parent 2 0 R/MediaBox[0 0 " + number(size.width()) + " " + number(size.height()) + "]/Resources<<>>>>");
    const qint64 x = b.size();
    b += "xref\n0 4\n0000000000 65535 f \n";
    for (qint64 o : at) b += QByteArray::number(o).rightJustified(10, '0') + " 00000 n \n";
    b += "trailer\n<</Size 4/Root 1 0 R>>\nstartxref\n" + QByteArray::number(x) + "\n%%EOF\n";
    const QString copy = tempFile();
    QFile f(copy);
    if (!f.open(QIODevice::WriteOnly) || f.write(b) != b.size()) return nullptr;
    f.close();
    File::Error err;
    return openBytes(Bytes::file(copy, true), {}, &err);
}

bool Doc::read(const QString& password, File::Error* err) {
    Source* s = sources[0].get();
    if (!s->file.open(s->bytes, password)) return *err = s->file.error(), false;
    readPages(s);
    if (s->sheets.isEmpty()) return *err = File::Broken, false;
    *err = File::Fine;
    for (int i = 0; i < s->sheets.size(); ++i) first.pages << pageFrom(0, i);
    const Obj info = file().resolve(file().trailer().value("Info"));
    for (const char* k : {"Title", "Author", "Subject", "Keywords", "Creator", "Producer", "CreationDate", "ModDate"})
        if (const Obj v = file().get(info, k); v.t == Obj::String) first.info.insert(k, v.str());
    readForm();
    readOutline();
    // what Freepad has put there before is Freepad's again
    for (int i = 0; i < s->sheets.size(); ++i) {
        const Sheet& sh = s->sheets[i];
        const Obj page = file().load(sh.num);
        if (!page.dic().contains("Annots")) continue;
        const Array as = file().get(page, "Annots").arr();
        for (int k = 0; k < as.size() && k < 4000; ++k) {
            const Obj a = file().resolve(as[k]);
            if (!a.dic().contains("FPAD_Mark")) continue;
            Mark m;
            bool own = false;
            if (!readMark(file(), sh, a, &m, &own) || !own) continue;
            const int key = keyOf(as[k], sh.num, k);
            s->managed << key;
            if (const Obj pop = a.get("Popup"); pop.t == Obj::Ref) s->managed << int(pop.i);
            origin_.insert(m.id, {0, key});
            if (m.kind == Mark::Link && m.text.startsWith('#')) m.text = "#" + QString::number(first.pages.value(m.text.mid(1).toInt()).id);
            first.pages[i].marks << m;
        }
    }
    return true;
}

PageState Doc::pageFrom(int src, int sheet) const {
    PageState p;
    p.id = freshId();
    p.src = src;
    p.sheet = sheet;
    const Sheet& s = sources[src]->sheets[sheet];
    p.rotate = s.rotate;
    p.size = s.box.size();
    return p;
}

void Doc::readPages(Source* s) const {
    const File& f = s->file;
    struct Node {
        Obj ref;
        QRectF media, crop;
        int rotate = 0;
    };
    const Obj root = f.resolve(f.trailer().value("Root"));
    QVector<Node> todo{{root.get("Pages"), {}, {}, 0}};
    QSet<int> seen;
    auto add = [&](int num, const Obj& o, Node n) {
        QRectF media = n.media.width() > 1 && n.media.height() > 1 ? n.media : QRectF(0, 0, 612, 792);
        QRectF box = n.crop.width() > 1 && n.crop.height() > 1 ? n.crop.intersected(media) : media;
        if (box.width() < 1 || box.height() < 1) box = media;
        Q_UNUSED(o);
        Sheet sh;
        sh.num = num;
        sh.box = box;
        sh.rotate = ((n.rotate % 360) + 360) % 360 / 90 * 90;
        s->pageOf.insert(num, int(s->sheets.size()));
        s->sheets << sh;
    };
    while (!todo.isEmpty() && s->sheets.size() < 100000) {
        Node n = todo.takeLast();
        const int num = n.ref.t == Obj::Ref ? int(n.ref.i) : 0;
        if (num && seen.contains(num)) continue;
        if (num) seen.insert(num);
        const Obj o = f.resolve(n.ref);
        if (o.t != Obj::Dic) continue;
        if (o.dic().contains("MediaBox")) n.media = rectOf(f, o.get("MediaBox"));
        if (o.dic().contains("CropBox")) n.crop = rectOf(f, o.get("CropBox"));
        if (o.dic().contains("Rotate")) n.rotate = int(qBound<qint64>(qint64(-3600), f.get(o, "Rotate").toInt(), qint64(3600)));
        const Obj kids = f.get(o, "Kids");
        if (kids.t == Obj::Arr) {
            const Array k = kids.arr();
            for (int i = int(k.size()) - 1; i >= 0; --i) todo << Node{k[i], n.media, n.crop, n.rotate};
        } else if (num) {
            add(num, o, n);
        }
    }
    if (s->sheets.isEmpty())  // the tree is broken: every page there is
        for (int i = 1; i < f.size() && s->sheets.size() < 100000; ++i) {
            const Obj o = f.load(i);
            if (o.t == Obj::Dic && o.get("Type").isName("Page")) add(i, o, {Obj::ref(i), rectOf(f, o.get("MediaBox")), rectOf(f, o.get("CropBox")), int(f.get(o, "Rotate").toInt() % 360)});
        }
}

// ---------------------------------------------------------------- where things go
Place Doc::placeOf(const File& f, const QHash<int, int>& pageOf, const QVector<Sheet>& sheets, const Obj& dest, int depth) const {
    Place p;
    if (depth > 6) return p;
    const Obj d = f.resolve(dest);
    if (d.t == Obj::Arr && !d.arr().isEmpty()) {
        const Obj page = d.arr()[0];
        if (page.t == Obj::Ref) p.page = pageOf.value(int(page.i), -1);
        else if (page.t == Obj::Int && page.i >= 0 && page.i < sheets.size()) p.page = int(page.i);
        if (p.page >= 0 && d.arr().size() > 2) {
            const QByteArray how = f.resolve(d.arr()[1]).s;
            const int at = how == "XYZ" ? 3 : how == "FitH" || how == "FitBH" ? 2 : how == "FitR" ? 5 : -1;
            if (at > 0 && at < d.arr().size())
                if (const Obj y = f.resolve(d.arr()[at]); y.isNum()) p.y = qMax(0., sheets[p.page].in(0, y.num()).y());
        }
        return p;
    }
    if (d.hasDict()) return placeOf(f, pageOf, sheets, d.get("D"), depth + 1);
    if (d.t == Obj::Name || d.t == Obj::String) {
        const Obj root = f.resolve(f.trailer().value("Root"));
        Obj o = f.get(f.get(root, "Dests"), d.s.constData());
        if (o.isNull()) {
            int budget = 20000;
            o = named(f, f.get(f.get(root, "Names"), "Dests"), d.s, 0, &budget);
        }
        if (!o.isNull() && o.t != Obj::Name && o.t != Obj::String) return placeOf(f, pageOf, sheets, o, depth + 1);
    }
    return p;
}

Place Doc::targetOf(const File& f, const QHash<int, int>& pageOf, const QVector<Sheet>& sheets, const Obj& dict) const {
    if (dict.dic().contains("Dest")) return placeOf(f, pageOf, sheets, dict.get("Dest"));
    const Obj a = f.get(dict, "A");
    const QByteArray s = f.get(a, "S").s;
    if (s == "GoTo") return placeOf(f, pageOf, sheets, a.get("D"));
    Place p;
    if (s == "URI") p.url = QString::fromUtf8(f.get(a, "URI").s);
    if (s == "Named") p.named = f.get(a, "N").s;
    return p;
}

QVector<PageLink> Doc::links(int src, int sheet) const {
    QVector<PageLink> out;
    const Source& s = *sources[src];
    const Sheet& sh = s.sheets[sheet];
    const Array as = s.file.get(s.file.load(sh.num), "Annots").arr();
    for (int k = 0; k < as.size() && k < 8000; ++k) {
        if (s.managed.contains(keyOf(as[k], sh.num, k))) continue;
        const Obj a = s.file.resolve(as[k]);
        if (!s.file.get(a, "Subtype").isName("Link")) continue;
        PageLink l;
        l.box = sh.in(rectOf(s.file, a.get("Rect")));
        l.to = targetOf(s.file, s.pageOf, s.sheets, a);
        if (l.to.is()) out << l;
    }
    return out;
}

void Doc::readOutline() {
    const File& f = file();
    const Obj root = f.resolve(f.trailer().value("Root"));
    QSet<int> seen;
    std::function<void(const Obj&, int)> walk = [&](const Obj& firstItem, int depth) {
        Obj ref = firstItem;
        while (ref.t == Obj::Ref && !seen.contains(int(ref.i)) && first.outline.size() < 20000 && depth < 40) {
            seen << int(ref.i);
            const Obj o = f.resolve(ref);
            if (!o.hasDict()) return;
            Heading h;
            h.title = f.get(o, "Title").str().simplified();
            h.depth = depth;
            h.to = targetOf(f, sources[0]->pageOf, sources[0]->sheets, o);
            if (h.to.page >= 0) h.target = first.pages[h.to.page].id;
            first.outline << h;
            walk(o.get("First"), depth + 1);
            ref = o.get("Next");
        }
    };
    walk(f.get(root, "Outlines").get("First"), 0);
}

// ---------------------------------------------------------------- forms
void Doc::readForm() {
    const File& f = file();
    const Obj root = f.resolve(f.trailer().value("Root"));
    const Obj form = f.get(root, "AcroForm");
    if (!form.hasDict()) return;
    xfa = !f.get(form, "XFA").isNull();
    const Array top = f.get(form, "Fields").arr();
    if (top.isEmpty()) return;
    const Source& s = *sources[0];
    QHash<int, int> widgetPage;
    bool scanned = false;
    auto pageOfWidget = [&](int num, const Obj& w) {
        if (const Obj p = w.get("P"); p.t == Obj::Ref && s.pageOf.contains(int(p.i))) return s.pageOf.value(int(p.i));
        if (!scanned) {
            scanned = true;
            for (int i = 0; i < s.sheets.size(); ++i)
                for (const Obj& a : f.get(f.load(s.sheets[i].num), "Annots").arr())
                    if (a.t == Obj::Ref) widgetPage.insert(int(a.i), i);
        }
        return widgetPage.value(num, -1);
    };
    struct Got {
        QByteArray ft, da;
        qint64 ff = 0, q = 0, max = 0;
        Obj v, opt;
        QString name;
    };
    QSet<int> seen;
    std::function<void(const Obj&, Got, int)> walk = [&](const Obj& ref, Got g, int depth) {
        if (ref.t != Obj::Ref || depth > 30 || seen.contains(int(ref.i)) || fields.size() > 20000) return;
        seen << int(ref.i);
        const Obj o = f.resolve(ref);
        if (!o.hasDict()) return;
        if (const Obj x = f.get(o, "FT"); x.t == Obj::Name) g.ft = x.s;
        if (const Obj x = f.get(o, "DA"); x.t == Obj::String) g.da = x.s;
        if (const Obj x = f.get(o, "Ff"); x.isNum()) g.ff = x.toInt();
        if (const Obj x = f.get(o, "Q"); x.isNum()) g.q = x.toInt();
        if (const Obj x = f.get(o, "MaxLen"); x.isNum()) g.max = x.toInt();
        if (const Obj x = f.get(o, "V"); !x.isNull()) g.v = x;
        if (const Obj x = f.get(o, "Opt"); x.t == Obj::Arr) g.opt = x;
        if (const Obj x = f.get(o, "T"); x.t == Obj::String) g.name += (g.name.isEmpty() ? "" : ".") + x.str();
        if (o.dic().contains("AA")) scripts = true;
        const Array kids = f.get(o, "Kids").arr();
        bool named = false;
        for (const Obj& k : kids) named = named || f.resolve(k).dic().contains("T");
        if (named) {
            for (const Obj& k : kids) walk(k, g, depth + 1);
            return;
        }
        Field x;
        x.num = int(ref.i);
        x.name = g.name;
        x.label = f.get(o, "TU").str();
        const auto flag = [&](int bit) { return bool(g.ff >> (bit - 1) & 1); };
        x.readOnly = flag(1);
        x.required = flag(2);
        x.align = int(qBound<qint64>(qint64(0), g.q, qint64(2)));
        QByteArray font;
        readLook(g.da.isEmpty() ? f.get(form, "DA").s : g.da, &font, &x.size, &x.color);
        if (g.ft == "Tx") {
            x.kind = Field::Text;
            x.multi = flag(13);
            x.password = flag(14);
            x.maxLen = int(qBound<qint64>(qint64(0), g.max, qint64(100000)));
            x.comb = flag(25) && x.maxLen > 0 && !x.multi && !x.password;
            x.value = g.v.t == Obj::Stream ? textOf(f.decoded(g.v)) : g.v.str();
            x.value.replace("\r\n", "\n").replace('\r', '\n');
        } else if (g.ft == "Btn") {
            x.kind = flag(17) ? Field::Button : flag(16) ? Field::Radio : Field::Check;
            x.noOff = flag(15);
            x.value = g.v.str();
        } else if (g.ft == "Ch") {
            x.kind = flag(18) ? Field::Combo : Field::List;
            x.editable = flag(19);
            x.several = flag(22);
            for (const Obj& k : g.opt.arr()) {
                const Obj e = f.resolve(k);
                if (e.t == Obj::Arr && e.arr().size() >= 2) {
                    x.exports << f.resolve(e.arr()[0]).str();
                    x.options << f.resolve(e.arr()[1]).str();
                } else {
                    x.exports << e.str();
                    x.options << e.str();
                }
            }
            if (g.v.t == Obj::Arr) {
                QStringList l;
                for (const Obj& k : g.v.arr()) l << f.resolve(k).str();
                x.value = l.join('\n');
            } else {
                x.value = g.v.str();
            }
        } else if (g.ft == "Sig") {
            x.kind = Field::Sign;
            if (g.v.hasDict()) isSigned = true;
        } else {
            return;
        }
        auto widget = [&](const Obj& r, const Obj& w) {
            if (r.t != Obj::Ref) return;
            Field::Widget v;
            v.num = int(r.i);
            v.page = pageOfWidget(v.num, w);
            if (v.page < 0) return;
            v.box = s.sheets[v.page].in(rectOf(f, w.get("Rect")));
            const qint64 fl = f.get(w, "F").toInt();
            v.hidden = fl & 2 || fl & 32;
            const Obj mk = f.get(w, "MK");
            v.back = colorOf(f, mk.get("BG"));
            v.border = colorOf(f, mk.get("BC"));
            v.rotate = int(f.get(mk, "R").toInt() % 360);
            if (const QByteArray ca = f.get(mk, "CA").s; !ca.isEmpty()) v.sign = ca[0];
            else if (x.kind == Field::Radio) v.sign = 'l';
            const Obj n = f.get(f.get(w, "AP"), "N");
            if (n.t == Obj::Dic)
                for (auto it = n.dic().begin(); it != n.dic().end(); ++it)
                    if (it.key() != "Off") v.on = it.key();
            x.widgets << v;
        };
        if (kids.isEmpty()) widget(ref, o);
        for (const Obj& k : kids) widget(k, f.resolve(k));
        if (x.kind == Field::Check && !x.widgets.isEmpty() && x.value.isEmpty()) {
            // some say it only there
            const QByteArray as = f.get(f.load(x.widgets[0].num), "AS").s;
            x.value = as.isEmpty() ? "Off" : QString::fromLatin1(as);
        }
        if (!x.widgets.isEmpty()) fields << x;
    };
    for (const Obj& t : top) walk(t, {}, 0);
    if (f.get(f.get(root, "Names"), "JavaScript").hasDict() || root.dic().contains("AA")) scripts = true;
}

Field* Doc::field(int num) {
    for (auto& f : fields)
        if (f.num == num) return &f;
    return nullptr;
}

// ---------------------------------------------------------------- what others have put there
bool Doc::readMark(const File& f, const Sheet& sh, const Obj& a, Mark* m, bool* own) const {
    *own = false;
    m->id = freshId();
    const QByteArray sub = f.get(a, "Subtype").s;
    const QRectF rect = rectOf(f, a.get("Rect"));
    m->author = f.get(a, "T").str();
    m->text = f.get(a, "Contents").str();
    m->text.replace("\r\n", "\n").replace('\r', '\n');
    m->made = dateOf(f.get(a, "M").str());
    m->color = colorOf(f, a.get("C"));
    const bool hadColor = m->color.isValid();
    if (!hadColor) m->color = Qt::black;
    m->opacity = qBound(0., f.get(a, "CA").num(1), 1.);
    auto polygon = [&](const Obj& o) {
        QPolygonF p;
        const Array c = f.resolve(o).arr();
        for (int i = 0; i + 1 < c.size() && i < 200000; i += 2) p << sh.in(qBound(-1e6, f.resolve(c[i]).num(), 1e6), qBound(-1e6, f.resolve(c[i + 1]).num(), 1e6));
        return p;
    };

    const Obj mine = f.get(a, "FPAD_Mark");
    if (mine.hasDict() && rectOf(f, mine.get("R")) == rect && f.get(mine, "D").s == f.get(a, "M").s) {
        const QByteArray k = f.get(mine, "K").s;
        int kind = -1;
        for (int i = 0; i < int(std::size(KINDS)); ++i)
            if (k == KINDS[i]) kind = i;
        if (kind < 0) return false;
        m->kind = Mark::Kind(kind);
        const Array b = f.get(mine, "B").arr();
        if (b.size() == 4) {
            const QPointF tl = sh.in(f.resolve(b[0]).num(), f.resolve(b[1]).num());
            m->box = QRectF(tl, QSizeF(qBound(0., f.resolve(b[2]).num(), 1e5), qBound(0., f.resolve(b[3]).num(), 1e5)));
        }
        for (const Obj& l : f.get(mine, "N").arr()) m->lines << polygon(l);
        m->angle = std::fmod(f.get(mine, "A").num(), 360);
        m->width = qBound(0., f.get(mine, "W").num(1.5), 200.);
        m->size = qBound(1., f.get(mine, "S").num(12), 1000.);
        m->font = f.get(mine, "F").str();
        const qint64 z = f.get(mine, "Z").toInt();
        m->bold = z & 1;
        m->italic = z & 2;
        m->frame = z & 4;
        m->align = int(z >> 4 & 3);
        m->color = colorOf(f, mine.get("L"));
        m->fill = colorOf(f, mine.get("I"));
        if (m->kind == Mark::Picture) {
            m->image = imageBytes(f, f.get(mine, "G"));
            if (m->image.isEmpty()) return false;
        }
        if (m->kind == Mark::Link) {
            const Place to = targetOf(f, sources[0]->pageOf, sources[0]->sheets, a);
            m->text = to.page >= 0 ? "#" + QString::number(to.page) : to.url;
        }
        if (m->boxed() ? m->box.isEmpty() : m->lines.isEmpty()) return false;
        *own = true;
        return true;
    }

    double w = 1;
    if (const Obj bs = f.get(a, "BS"); bs.hasDict()) w = f.get(bs, "W").num(1);
    else if (const Array b = f.get(a, "Border").arr(); b.size() >= 3) w = f.resolve(b[2]).num(1);
    m->width = qBound(0., w, 200.);
    QRectF inner = rect;
    if (const Array rd = f.get(a, "RD").arr(); rd.size() == 4) {
        const QRectF in = rect.adjusted(f.resolve(rd[0]).num(), f.resolve(rd[1]).num(), -f.resolve(rd[2]).num(), -f.resolve(rd[3]).num());
        if (in.width() > 0 && in.height() > 0) inner = in;
    }
    m->box = sh.in(inner);
    if (sub == "Ink") {
        m->kind = Mark::Ink;
        for (const Obj& l : f.get(a, "InkList").arr()) m->lines << polygon(l);
        m->lines.removeIf([](const QPolygonF& p) { return p.isEmpty(); });
        return !m->lines.isEmpty();
    }
    if (sub == "Highlight" || sub == "Underline" || sub == "StrikeOut" || sub == "Squiggly") {
        m->kind = sub == "Highlight" ? Mark::Highlight : sub == "Underline" ? Mark::Underline : sub == "StrikeOut" ? Mark::Strike : Mark::Squiggly;
        const QPolygonF q = polygon(a.get("QuadPoints"));
        for (int i = 0; i + 3 < q.size(); i += 4) m->lines << QPolygonF{q[i], q[i + 1], q[i + 3], q[i + 2]};  // as it is written by all
        if (m->lines.isEmpty()) m->lines << QPolygonF{m->box.topLeft(), m->box.topRight(), m->box.bottomRight(), m->box.bottomLeft()};
        return true;
    }
    if (sub == "FreeText") {
        m->kind = Mark::Text;
        m->fill = hadColor ? m->color : QColor();
        m->color = Qt::black;
        QByteArray font;
        m->size = 12;
        readLook(f.get(a, "DA").s, &font, &m->size, &m->color);
        if (m->size < 1) m->size = 12;
        m->bold = font.contains("Bold") || font == "HeBo" || font == "TiBo";
        m->font = font.startsWith("Ti") || font.contains("Times") ? "Times New Roman" : font.startsWith("Co") ? "Courier New" : "Arial";
        m->align = int(qBound<qint64>(qint64(0), f.get(a, "Q").toInt(), qint64(2)));
        m->frame = m->width > 0 && (a.dic().contains("BS") || a.dic().contains("Border"));
        const int turned = int(f.get(a, "Rotate").toInt() % 360);
        if (turned) {
            m->angle = -turned;
            if (turned % 180) {
                const QPointF c = m->box.center();
                m->box = QRectF(c.x() - m->box.height() / 2, c.y() - m->box.width() / 2, m->box.height(), m->box.width());
            }
        }
        return m->box.width() > 2 && m->box.height() > 2;
    }
    if (sub == "Text") {
        m->kind = Mark::Note;
        if (!hadColor) m->color = QColor(255, 209, 71);
        m->box = QRectF(m->box.topLeft(), QSizeF(20, 20));
        return true;
    }
    if (sub == "Square" || sub == "Circle") {
        m->kind = sub == "Square" ? Mark::Rect : Mark::Oval;
        m->fill = colorOf(f, a.get("IC"));
        if (!hadColor) m->width = 0;
        return m->box.width() > 1 && m->box.height() > 1;
    }
    if (sub == "Line") {
        const QPolygonF l = polygon(a.get("L"));
        if (l.size() < 2) return false;
        QPointF from = l[0], to = l[1];
        m->kind = Mark::Line;
        const Array le = f.get(a, "LE").arr();
        auto arrow = [&](int i) { return i < le.size() && f.resolve(le[i]).s.contains("Arrow"); };
        if (arrow(0) && arrow(1)) return false;
        if (arrow(0)) std::swap(from, to);
        if (arrow(0) || arrow(1)) m->kind = Mark::Arrow;
        m->lines = {QPolygonF{from, to}};
        return true;
    }
    return false;
}

QVector<Other> Doc::others(int src, int sheet) const {
    QVector<Other> out;
    const Source& s = *sources[src];
    const File& f = s.file;
    const Sheet& sh = s.sheets[sheet];
    const Obj page = f.load(sh.num);
    if (!page.dic().contains("Annots")) return out;
    const Array as = f.get(page, "Annots").arr();
    QHash<int, QVector<Reply>> replies;
    QHash<int, int> parent;
    for (int k = 0; k < as.size() && k < 8000; ++k) {
        const int key = keyOf(as[k], sh.num, k);
        if (s.managed.contains(key) || s.kept.contains(key)) continue;
        const Obj a = f.resolve(as[k]);
        const QByteArray sub = f.get(a, "Subtype").s;
        if (sub.isEmpty() || sub == "Popup" || sub == "Widget" || sub == "Link" || sub == "PrinterMark" || sub == "TrapNet") continue;
        if (const Obj irt = a.get("IRT"); irt.t == Obj::Ref && sub == "Text") {
            if (!a.dic().contains("State")) replies[int(irt.i)] << Reply{f.get(a, "T").str(), f.get(a, "Contents").str(), dateOf(f.get(a, "M").str())};
            parent.insert(key, int(irt.i));
            continue;
        }
        if (f.get(a, "F").toInt() & 2) continue;  // hidden
        Other o;
        o.key = key;
        o.type = sub;
        bool own = false;
        o.editable = readMark(f, sh, a, &o.mark, &own) && src == 0;
        if (!o.editable) {
            o.mark.kind = Mark::Rect;
            o.mark.box = sh.in(rectOf(f, a.get("Rect")));
        }
        out << o;
    }
    // an answer to an answer belongs to what was said first
    for (auto& o : out) {
        QVector<int> of{o.key};
        for (int i = 0; i < of.size() && i < 200; ++i) {
            o.replies += replies.value(of[i]);
            for (auto it = parent.begin(); it != parent.end(); ++it)
                if (it.value() == of[i]) of << it.key();
        }
    }
    return out;
}

Mark Doc::adopt(int src, const Other& o) {
    Mark m = o.mark;
    m.id = freshId();
    Source& s = *sources[src];
    if (!o.editable) {
        m.kind = Mark::Kept;
        s.kept.insert(o.key, m.id);
        return m;
    }
    origin_.insert(m.id, {src, o.key});
    s.managed << o.key;
    if (o.key > 0)
        if (const Obj pop = s.file.load(o.key).get("Popup"); pop.t == Obj::Ref) s.managed << int(pop.i);
    return m;
}

QSet<int> Doc::hidden(int src, const State& st) const {
    const Source& s = *sources[src];
    QSet<int> h = s.managed;
    if (s.kept.isEmpty()) return h;
    QSet<quint64> live;
    for (const PageState& p : st.pages)
        for (const Mark& m : p.marks)
            if (m.kind == Mark::Kept) live << m.id;
    for (auto it = s.kept.begin(); it != s.kept.end(); ++it) {
        if (live.contains(it.value())) continue;
        h << it.key();
        if (it.key() > 0)
            if (const Obj pop = s.file.load(it.key()).get("Popup"); pop.t == Obj::Ref) h << int(pop.i);
    }
    return h;
}

QVector<Doc::Attachment> Doc::attachments() const {
    QVector<Attachment> out;
    const File& f = file();
    int budget = 5000;
    auto add = [&](const Obj& spec, const QString& other) {
        const Obj s = f.resolve(spec);
        if (!s.hasDict() || out.size() > 500) return;
        const Obj ef = f.get(s, "EF");
        Obj st = f.get(ef, "UF");
        if (st.t != Obj::Stream) st = f.get(ef, "F");
        if (st.t != Obj::Stream) return;
        QString name = f.get(s, "UF").str();
        if (name.isEmpty()) name = f.get(s, "F").str();
        if (name.isEmpty()) name = other;
        // only a name, whatever it says about places
        name = name.section(QRegularExpression("[\\\\/:]"), -1).remove(QRegularExpression("[<>\"|?*\\x00-\\x1f]")).trimmed();
        out << Attachment{name.isEmpty() ? QStringLiteral("file") : name, st};
    };
    std::function<void(const Obj&, int)> walk = [&](const Obj& node, int depth) {
        if (depth > 30 || --budget < 0) return;
        const Array names = f.get(node, "Names").arr();
        for (int i = 0; i + 1 < names.size(); i += 2) add(names[i + 1], f.resolve(names[i]).str());
        for (const Obj& k : f.get(node, "Kids").arr()) walk(f.resolve(k), depth + 1);
    };
    walk(f.get(f.get(f.resolve(f.trailer().value("Root")), "Names"), "EmbeddedFiles"), 0);
    for (const Sheet& sh : sources[0]->sheets) {
        const Obj page = f.load(sh.num);
        if (!page.dic().contains("Annots")) continue;
        for (const Obj& a : f.get(page, "Annots").arr())
            if (const Obj o = f.resolve(a); f.get(o, "Subtype").isName("FileAttachment")) add(o.get("FS"), {});
    }
    return out;
}

// ---------------------------------------------------------------- how a form looks
QString fieldShown(const Field& f, const QString& v) {
    if (f.kind == Field::Combo || f.kind == Field::List) {
        QStringList l = v.split('\n');
        for (QString& x : l)
            if (const int i = int(f.exports.indexOf(x)); i >= 0) x = f.options.value(i);
        return l.join(", ");
    }
    if (f.password) return QString(v.size(), '*');
    return v;
}

QVector<Piece> fieldLook(const Field& f, const Field::Widget& w, const QString& value, bool cover) {
    QVector<Piece> out;
    const QRectF r = w.box;
    auto fill = [&](const QPainterPath& p, const QColor& c) {
        Piece x;
        x.path = p;
        x.fill = c;
        out << x;
    };
    QPainterPath box;
    box.addRect(r);
    if (w.back.isValid()) fill(box, w.back);
    else if (cover) fill(box, Qt::white);
    if (w.border.isValid()) {
        Piece x;
        x.path.addRect(r.adjusted(.5, .5, -.5, -.5));
        x.stroke = w.border;
        x.width = 1;
        x.round = false;
        out << x;
    }
    if (f.kind == Field::Check || f.kind == Field::Radio) {
        if (value != QString::fromLatin1(w.on) || value.isEmpty() || value == "Off") return out;
        const double d = qMin(r.width(), r.height());
        const QRectF q(r.center().x() - d / 2, r.center().y() - d / 2, d, d);
        QPainterPath p;
        auto at = [&](double x, double y) { return QPointF(q.left() + x * d, q.top() + y * d); };
        Piece x;
        x.round = true;
        x.stroke = f.color;
        x.width = qMax(.8, d * .1);
        switch (w.sign) {
        case 'l': p.addEllipse(q.adjusted(d * .26, d * .26, -d * .26, -d * .26)); break;
        case 'n': p.addRect(q.adjusted(d * .25, d * .25, -d * .25, -d * .25)); break;
        case 'u': p.addPolygon(QPolygonF{at(.5, .2), at(.8, .5), at(.5, .8), at(.2, .5), at(.5, .2)}); break;
        case 'H':
        case '8':
            p.moveTo(at(.25, .25));
            p.lineTo(at(.75, .75));
            p.moveTo(at(.75, .25));
            p.lineTo(at(.25, .75));
            if (w.sign == 'H') {
                p.moveTo(at(.5, .18));
                p.lineTo(at(.5, .82));
            }
            x.path = p;
            out << x;
            return out;
        default:
            p.moveTo(at(.2, .55));
            p.lineTo(at(.42, .76));
            p.lineTo(at(.8, .24));
            x.path = p;
            out << x;
            return out;
        }
        fill(p, f.color);
        return out;
    }
    const QString shown = fieldShown(f, value);
    if (shown.isEmpty()) return out;
    // as if it stood straight, then turned
    const bool side = w.rotate % 180;
    Mark m;
    m.kind = Mark::Text;
    const QSizeF s = side ? r.size().transposed() : r.size();
    m.box = QRectF(r.center().x() - s.width() / 2, r.center().y() - s.height() / 2, s.width(), s.height());
    m.angle = -w.rotate;
    m.color = f.color;
    m.font = "Arial";
    m.align = f.align;
    m.text = shown;
    m.size = f.size;
    if (f.comb) {
        const double cell = s.width() / qMax(1, f.maxLen);
        m.size = f.size > 0 ? f.size : qBound(4., qMin(s.height() * .7, cell * 1.3), 24.);
        const QString t = shown.left(f.maxLen);
        for (int i = 0; i < t.size(); ++i) {
            Mark c = m;
            c.text = t.mid(i, 1);
            c.align = 1;
            c.angle = 0;
            const double h = textHeight(c, cell + 8);
            c.box = QRectF(m.box.left() + i * cell - 4, m.box.center().y() - h / 2, cell + 8, h);
            for (Piece p : look(c)) {
                p.path = placed(m).map(p.path);
                out << p;
            }
        }
        return out;
    }
    if (f.kind == Field::List) m.text = QString(value).replace(", ", "\n");
    const bool lines = f.multi || f.kind == Field::List;
    if (f.kind == Field::List) {
        QStringList l = value.split('\n');
        for (QString& x : l)
            if (const int i = int(f.exports.indexOf(x)); i >= 0) x = f.options.value(i);
        m.text = l.join('\n');
    }
    if (m.size <= 0) {
        m.size = lines ? 12 : qBound(4., s.height() * .66, 12.);
        if (lines)
            while (m.size > 4 && textHeight(m, s.width()) > s.height()) m.size -= .5;
        else
            while (m.size > 4 && textWidth(m) > s.width()) m.size -= .5;
    }
    if (!lines) {
        m.text.replace('\n', ' ');
        const double h = textHeight(m, 1e5), width = textWidth(m);
        m.box = QRectF(m.box.left(), m.box.center().y() - h / 2, m.box.width(), h);
        if (width > m.box.width()) {  // more than fits: what is too much is cut off
            m.align = 0;
            m.box.setWidth(width + 4);
        }
        QTransform t;
        const QPointF c = r.center();
        t.translate(c.x(), c.y());
        t.rotate(m.angle);
        t.translate(-c.x(), -c.y());
        m.angle = 0;
        for (Piece p : look(m)) {
            p.path = t.map(p.path);
            out << p;
        }
        return out;
    }
    out += look(m);
    return out;
}

QByteArray Doc::pngOrJpeg(const QImage& in) {
    QByteArray png, jpg;
    bool clear = false;
    if (in.hasAlphaChannel()) {
        const QImage a = in.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < a.height() && !clear; ++y) {
            const QRgb* l = reinterpret_cast<const QRgb*>(a.constScanLine(y));
            for (int x = 0; x < a.width(); ++x)
                if (qAlpha(l[x]) < 255) {
                    clear = true;
                    break;
                }
        }
    }
    auto save = [&](const QImage& i, const char* f, int q) {
        QByteArray b;
        QBuffer d(&b);
        d.open(QIODevice::WriteOnly);
        i.save(&d, f, q);
        return b;
    };
    png = save(clear ? in : in.convertToFormat(in.isGrayscale() ? QImage::Format_Grayscale8 : QImage::Format_RGB888), "PNG", -1);
    if (clear || png.size() < 400'000) return png;
    jpg = save(in.convertToFormat(in.isGrayscale() ? QImage::Format_Grayscale8 : QImage::Format_RGB888), "JPEG", 88);
    return !jpg.isEmpty() && jpg.size() * 2 < png.size() ? jpg : png;
}
}  // namespace pdf
