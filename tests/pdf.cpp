// PDFs: reading, changing and writing them.
#include "common.h"

#include <QBuffer>
#include <QClipboard>
#include <QPdfWriter>
#include <QPushButton>
#include <QPrinter>
#include <random>

#include <psapi.h>

#include "board/pdfpages.h"
#include "pdf/pdfdialogs.h"
#include "pdf/pdfdoc.h"
#include "pdf/pdfpage.h"
#include "pdf/pdfpanels.h"
#include "pdf/pdfrender.h"
#include "pdf/pdftext.h"

using namespace pdf;

namespace {
// three pages with a title, some lines and a drawing
QByteArray sample(int pages = 3, const QString& what = "Page") {
    QByteArray out;
    QBuffer b(&out);
    b.open(QIODevice::WriteOnly);
    QPdfWriter w(&b);
    w.setPageSize(QPageSize(QPageSize::A4));
    w.setPageMargins({});
    w.setResolution(72);
    w.setTitle("A sample");
    QPainter p(&w);
    for (int i = 0; i < pages; ++i) {
        if (i) w.newPage();
        QFont f("Arial");
        f.setPixelSize(24);
        p.setFont(f);
        p.drawText(QPointF(72, 100), what + " " + QString::number(i + 1));
        f.setPixelSize(12);
        p.setFont(f);
        p.drawText(QPointF(72, 140), "The quick brown fox jumps over the lazy dog.");
        p.drawText(QPointF(72, 160), QString::fromUtf8("Füchse und Öfen, naïve café, ½ Ω π"));
        p.drawText(QPointF(72, 180), "Number " + QString::number(1000 + i) + " here");
        p.fillRect(QRectF(72, 300, 200, 100), QColor(60, 120, 200));
    }
    p.end();
    return out;
}

// a PDF of these objects, written as simply as it goes
QByteArray handmade(const QList<QByteArray>& objs, const QByteArray& trailer = {}) {
    QByteArray b = "%PDF-1.4\n";
    QList<qint64> at;
    for (int i = 0; i < objs.size(); ++i) {
        at << b.size();
        b += QByteArray::number(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    const qint64 x = b.size();
    b += "xref\n0 " + QByteArray::number(objs.size() + 1) + "\n0000000000 65535 f \n";
    for (qint64 o : at) b += QByteArray::number(o).rightJustified(10, '0') + " 00000 n \n";
    return b + "trailer\n<</Size " + QByteArray::number(objs.size() + 1) + "/Root 1 0 R" + trailer + ">>\nstartxref\n" + QByteArray::number(x) + "\n%%EOF\n";
}
QByteArray stream(const QByteArray& b, const QByteArray& more = {}) { return "<</Length " + QByteArray::number(b.size()) + more + ">>\nstream\n" + b + "\nendstream"; }

QByteArray formFile() {
    return handmade({"<</Type/Catalog/Pages 2 0 R/AcroForm<</Fields[5 0 R 6 0 R 7 0 R 8 0 R]/DA(/Helv 0 Tf 0 g)/DR<</Font<</Helv 4 0 R>>>>>>>>",
                     "<</Type/Pages/Kids[3 0 R]/Count 1/MediaBox[0 0 400 500]>>",
                     "<</Type/Page/Parent 2 0 R/Resources<</Font<</F 4 0 R>>>>/Contents 9 0 R/Annots[5 0 R 6 0 R 10 0 R 11 0 R 8 0 R]>>",
                     "<</Type/Font/Subtype/Type1/BaseFont/Helvetica/Encoding/WinAnsiEncoding>>",
                     "<</Type/Annot/Subtype/Widget/FT/Tx/T(name)/TU(Your name)/Rect[100 420 300 440]/F 4/P 3 0 R/DA(/Helv 12 Tf 0 0 1 rg)>>",
                     "<</Type/Annot/Subtype/Widget/FT/Btn/T(agree)/Rect[100 380 116 396]/F 4/P 3 0 R/AS/Off/MK<</BC[0]/CA(4)>>/AP<</N<</Yes 12 0 R/Off 13 0 R>>>>>>",
                     "<</FT/Btn/Ff 49152/T(colour)/Kids[10 0 R 11 0 R]/V/Off>>",
                     "<</Type/Annot/Subtype/Widget/FT/Ch/Ff 131072/T(town)/Rect[100 300 300 320]/F 4/P 3 0 R/Opt[[(b)(Berlin)][(l)(London)][(p)(Paris)]]/V(l)/DA(/Helv 10 Tf 0 g)>>",
                     stream("BT /F 12 Tf 20 426 Td (Name) Tj ET"),
                     "<</Type/Annot/Subtype/Widget/Parent 7 0 R/Rect[100 350 114 364]/F 4/P 3 0 R/AS/Off/MK<</CA(l)>>/AP<</N<</red 12 0 R/Off 13 0 R>>>>>>",
                     "<</Type/Annot/Subtype/Widget/Parent 7 0 R/Rect[140 350 154 364]/F 4/P 3 0 R/AS/Off/MK<</CA(l)>>/AP<</N<</blue 12 0 R/Off 13 0 R>>>>>>",
                     stream("0 0 m 14 14 l S", "/Type/XObject/Subtype/Form/BBox[0 0 16 16]"), stream("", "/Type/XObject/Subtype/Form/BBox[0 0 16 16]")});
}

QByteArray written(const std::shared_ptr<Doc>& d, const State& s, const Options& o = {}) {
    QByteArray out;
    QBuffer b(&out);
    b.open(QIODevice::WriteOnly);
    QString err;
    if (!d->write(s, &b, o, &err)) qWarning("%s", qPrintable(err));
    return out;
}
std::shared_ptr<Doc> opened(const QByteArray& b, const QString& password = {}, File::Error* e = nullptr) {
    File::Error err;
    auto d = Doc::openBytes(Bytes::of(b), password, &err);
    if (e) *e = err;
    return d;
}
QString text(const std::shared_ptr<Doc>& d, int page) { return textOfPage(d->file(), d->sources[0]->sheets[page]).text; }

Mark ink() {
    Mark m;
    m.id = freshId();
    m.kind = Mark::Ink;
    m.color = QColor(200, 30, 30);
    m.width = 3;
    m.lines = {QPolygonF{{100, 100}, {120, 130}, {150, 110}, {180, 160}}};
    return m;
}
Mark boxed(Mark::Kind k, QRectF r) {
    Mark m;
    m.id = freshId();
    m.kind = k;
    m.box = r;
    m.color = QColor(30, 100, 200);
    return m;
}
// with a date that can be compared: it is written without its milliseconds
Mark dated(Mark m) {
    m.made = QDateTime::fromSecsSinceEpoch(1'700'000'000);
    return m;
}
QList<Mark> every() {
    QList<Mark> l;
    l << ink();
    Mark m = ink();
    m.kind = Mark::Marker;
    m.width = 12;
    m.color = QColor(255, 230, 0);
    l << m;
    for (auto k : {Mark::Highlight, Mark::Underline, Mark::Strike, Mark::Squiggly}) {
        m = boxed(k, {});
        m.lines = {QPolygonF{{72, 130}, {200, 130}, {200, 144}, {72, 144}}};
        m.text = "said";
        l << m;
    }
    m = boxed(Mark::Text, QRectF(80, 420, 220, 60));
    m.text = QString::fromUtf8("Two lines (with) \\ ümläuts\nand 漢字 → here");
    m.font = "Georgia";
    m.size = 14;
    m.bold = true;
    m.frame = true;
    m.fill = QColor(255, 250, 200);
    m.align = 1;
    m.angle = 30;
    l << m;
    m = boxed(Mark::Note, QRectF(400, 100, 20, 20));
    m.text = "a remark";
    m.author = QString::fromUtf8("Zoë");
    l << m;
    m = boxed(Mark::Rect, QRectF(300, 300, 80, 40));
    m.fill = QColor(0, 200, 100);
    m.opacity = .5;
    l << m;
    l << boxed(Mark::Oval, QRectF(300, 360, 80, 40));
    for (auto k : {Mark::Line, Mark::Arrow}) {
        m = boxed(k, {});
        m.lines = {QPolygonF{{300, 500}, {420, 560}}};
        m.width = 2;
        l << m;
    }
    m = boxed(Mark::Picture, QRectF(80, 600, 100, 60));
    QImage i(20, 12, QImage::Format_ARGB32);
    i.fill(Qt::transparent);
    for (int x = 0; x < 20; ++x) i.setPixelColor(x, x % 12, QColor(x * 12, 10, 200, 255 - x * 8));
    m.image = Doc::pngOrJpeg(i);
    l << m;
    m = boxed(Mark::Cover, QRectF(72, 170, 60, 14));
    m.fill = Qt::white;
    l << m;
    l << boxed(Mark::Black, QRectF(150, 170, 60, 14));
    m = boxed(Mark::Link, QRectF(72, 90, 80, 14));
    m.text = "https://example.org/a b";
    l << m;
    for (auto& x : l) x = dated(x);
    return l;
}
bool alike(Mark a, Mark b) {
    a.id = b.id = 0;
    auto r = [](double v) { return std::round(v * 100) / 100; };
    for (Mark* m : {&a, &b}) {
        m->box = QRectF(r(m->box.x()), r(m->box.y()), r(m->box.width()), r(m->box.height()));
        for (auto& l : m->lines)
            for (auto& p : l) p = {r(p.x()), r(p.y())};
        m->opacity = r(m->opacity);
        m->color = QColor::fromRgb(m->color.rgb());
        if (m->fill.isValid()) m->fill = QColor::fromRgb(m->fill.rgb());
        if (m->kind == Mark::Link) m->made = {};
        if (!m->image.isEmpty()) m->image = "x";
    }
    return a == b;
}

QString put(const QString& name, const QByteArray& b) {
    const QString f = dataDir->filePath(name);
    QFile x(f);
    if (!x.open(QIODevice::WriteOnly) || x.write(b) != b.size()) qWarning("not written");
    return f;
}
PdfPage* pdfIn(MainWindow& w) { return qobject_cast<PdfPage*>(w.currentPage()); }
void settle(PdfPage* p, int ms = 4000) {
    QElapsedTimer t;
    t.start();
    while (p->view()->baseOf(p->view()->currentPage()).isNull() && t.elapsed() < ms) QTest::qWait(20);
    QTest::qWait(150);
}
// on a page, in its measure
QPoint on(PdfPage* p, int page, QPointF at) { return p->view()->pageTransform(page).map(at).toPoint(); }
void pull(PdfPage* p, int page, QList<QPointF> pts, Qt::KeyboardModifiers m = {}) {
    QWidget* v = p->view()->viewport();
    QList<QPoint> q;
    for (auto& x : pts) q << on(p, page, x);
    QTest::mouseMove(v, q.first());
    QTest::mousePress(v, Qt::LeftButton, m, q.first());
    for (int i = 1; i < q.size(); ++i)
        for (int k = 1; k <= 6; ++k) {
            const QPointF at = QPointF(q[i - 1]) + QPointF(q[i] - q[i - 1]) * k / 6.;
            QMouseEvent e(QEvent::MouseMove, at, v->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, m);
            QApplication::sendEvent(v, &e);
        }
    QTest::mouseRelease(v, Qt::LeftButton, m, q.last());
}
}  // namespace

class Pdf : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        freshData();
        pdfpages::helper = QCoreApplication::applicationDirPath() + "/Freepad.exe";
    }

    void parts() {
        const QByteArray b = "<</A 12/B -3.5/C(a\\(b\\)\\n\\101)/D<48 65 6C6>/E[1 0 R true null/N#20x]/F<</G .5>>>>";
        Lexer l(b);
        Obj o;
        QByteArray w;
        QVERIFY(l.next(&o, &w, true));
        QCOMPARE(o.get("A").toInt(), 12);
        QCOMPARE(o.get("B").num(), -3.5);
        QCOMPARE(o.get("C").s, QByteArray("a(b)\nA"));
        QCOMPARE(o.get("D").s, QByteArray("Hel`"));
        QCOMPARE(o.get("E").arr().size(), 4);
        QCOMPARE(o.get("E").arr()[0].t, Obj::Ref);
        QCOMPARE(o.get("E").arr()[3].s, QByteArray("N x"));
        QCOMPARE(o.get("F").get("G").num(), .5);
        QByteArray out;
        write(o, &out);
        Lexer l2(out);
        Obj p;
        QVERIFY(l2.next(&p, &w, true));
        QByteArray again;
        write(p, &again);
        QCOMPARE(again, out);
        QCOMPARE(Obj::text(QString::fromUtf8("añ漢")).str(), QString::fromUtf8("añ漢"));
        QCOMPARE(textOf("\x80 \xa0"), QString::fromUtf8("• €"));
        QCOMPARE(number(1.50), QByteArray("1.5"));
        QCOMPARE(number(-0.00000001), QByteArray("0"));
        QCOMPARE(glyphText("Odieresis"), QString::fromUtf8("Ö"));
        QCOMPARE(glyphText("uni20AC"), QString::fromUtf8("€"));
        QCOMPARE(glyphText("f_f_i"), QString("ffi"));
        QCOMPARE(glyphText("scaron.alt"), QString::fromUtf8("š"));
        for (int n : {0, 1, 100, 70000}) {
            QByteArray r(n, 'x');
            for (int i = 0; i < n; ++i) r[i] = char(i * 7 % 251);
            QCOMPARE(unpacked(deflated(r), 1000000), r);
        }
    }

    void opens() {
        auto d = opened(sample());
        QVERIFY(d);
        QCOMPARE(d->first.pages.size(), 3);
        QVERIFY(qAbs(d->first.pages[0].size.width() - 595) < 2);
        QCOMPARE(d->first.info.value("Title"), QString("A sample"));
        const QString t = text(d, 1);
        QVERIFY2(t.contains("Page 2"), qPrintable(t));
        QVERIFY2(t.contains("The quick brown fox jumps over the lazy dog."), qPrintable(t));
        QVERIFY2(t.contains(QString::fromUtf8("Füchse und Öfen, naïve café, ½ Ω π")), qPrintable(t));
        // where it stands
        const PageText pt = textOfPage(d->file(), d->sources[0]->sheets[0]);
        const auto f = pt.find("quick brown", false, true);
        QCOMPARE(f.size(), 1);
        const auto q = pt.quads(f[0].first, f[0].second);
        QCOMPARE(q.size(), 1);
        const QRectF r = q[0].boundingRect();
        QVERIFY2(r.left() > 85 && r.left() < 105 && r.top() > 125 && r.bottom() < 147 && r.width() > 50 && r.width() < 90, qPrintable(QString("%1 %2 %3 %4").arg(r.left()).arg(r.top()).arg(r.width()).arg(r.height())));
        int a, b;
        pt.word(pt.at(r.center()), &a, &b);
        QVERIFY(QStringList({"quick", "brown"}).contains(pt.text.mid(a, b - a)));
        QCOMPARE(pt.find("QUICK", true, false).size(), 0);
        QCOMPARE(pt.find("ick", false, true).size(), 0);
    }

    void savesMarks_data() {
        QTest::addColumn<bool>("whole");
        QTest::newRow("added") << false;
        QTest::newRow("anew") << true;
    }
    void savesMarks() {
        QFETCH(bool, whole);
        const QByteArray was = sample();
        auto d = opened(was);
        State s = d->first;
        const auto marks = every();
        for (const Mark& m : marks) s.pages[1].marks << m;
        Options o;
        o.whole = whole;
        const QByteArray now = written(d, s, o);
        if (!whole) QVERIFY(now.startsWith(was));
        auto e = opened(now);
        QVERIFY(e);
        QCOMPARE(e->file().repaired(), false);
        QCOMPARE(e->first.pages.size(), 3);
        QVERIFY(text(e, 1).contains("quick brown fox"));  // the text is still text
        QCOMPARE(e->first.pages[0].marks.size(), 0);
        QCOMPARE(e->first.pages[1].marks.size(), marks.size());
        for (int i = 0; i < marks.size(); ++i) QVERIFY2(alike(e->first.pages[1].marks[i], marks[i]), qPrintable(QString::number(i)));
        // nothing changed: it is as it was
        const QByteArray third = written(e, e->first, o);
        auto f = opened(third);
        QCOMPARE(f->first.pages[1].marks.size(), marks.size());
        // one of them goes; then it is really gone
        State t = e->first;
        for (int i = 0; i < t.pages[1].marks.size(); ++i)
            if (t.pages[1].marks[i].kind == Mark::Note) t.pages[1].marks.removeAt(i--);
        const QByteArray less = written(e, t);
        auto g = opened(less);
        QCOMPARE(g->first.pages[1].marks.size(), marks.size() - 1);
        for (int n = 1; n < g->file().size(); ++n) QVERIFY(g->file().load(n).get("Contents").str() != "a remark");
        if (const QString out = qEnvironmentVariable("FREEPAD_PDFOUT"); !out.isEmpty()) {
            QFile x(out + (whole ? "/marks-whole.pdf" : "/marks-added.pdf"));
            if (x.open(QIODevice::WriteOnly)) x.write(now);
        }
    }

    void pages() {
        auto d = opened(sample(4));
        File::Error err;
        const int src = d->addSource(Bytes::of(sample(2, "Other")), {}, &err);
        QCOMPARE(src, 1);
        State s = d->first;
        s.pages.move(3, 0);             // 4 1 2 3
        s.pages.removeAt(2);            // 4 1 3
        s.pages[1].rotate = 90;
        PageState o = d->pageFrom(1, 1);
        o.marks << dated(ink());
        s.pages.insert(1, o);           // 4 Other2 1 3
        PageState e;
        e.id = freshId();
        e.src = -1;
        e.size = QSizeF(300, 200);
        QImage i(30, 20, QImage::Format_RGB32);
        i.fill(Qt::red);
        e.image = Doc::pngOrJpeg(i);
        s.pages << e;                   // 4 Other2 1 3 picture
        PageState twice = s.pages[0];   // and the first one once more
        twice.id = freshId();
        s.pages << twice;
        s.pages[3].crop = QRectF(50, 60, 300, 400);
        auto g = opened(written(d, s));
        QVERIFY(g);
        QVERIFY(!g->file().repaired());
        QCOMPARE(g->first.pages.size(), 6);
        QVERIFY(text(g, 0).startsWith("Page 4"));
        QVERIFY(text(g, 1).startsWith("Other 2"));
        QVERIFY(text(g, 2).startsWith("Page 1"));
        QVERIFY(text(g, 3).startsWith("Page 3"));
        QVERIFY(text(g, 4).isEmpty());
        QVERIFY(text(g, 5).startsWith("Page 4"));
        QCOMPARE(g->first.pages[2].rotate, 90);
        QCOMPARE(g->first.pages[1].marks.size(), 1);
        QCOMPARE(g->first.pages[4].size, QSizeF(300, 200));
        QVERIFY(qAbs(g->first.pages[3].size.width() - 300) < .1 && qAbs(g->first.pages[3].size.height() - 400) < .1);
        // the page that went is not in there any more
        bool there = false;
        for (int n = 1; n < g->file().size(); ++n) {
            const Obj x = g->file().load(n);
            if (x.t == Obj::Stream && g->file().decoded(x).contains("1001")) there = true;
        }
        QVERIFY(!there);
        // only one page
        Options only;
        only.pages = {s.pages[1].id};
        auto h = opened(written(d, s, only));
        QCOMPARE(h->first.pages.size(), 1);
        QVERIFY(text(h, 0).startsWith("Other 2"));
        if (const QString out = qEnvironmentVariable("FREEPAD_PDFOUT"); !out.isEmpty()) {
            QFile x(out + "/pages.pdf");
            if (x.open(QIODevice::WriteOnly)) x.write(written(d, s));
        }
    }

    void forms() {
        auto d = opened(formFile());
        QVERIFY(d);
        QCOMPARE(d->fields.size(), 4);
        QCOMPARE(d->fields[0].label, QString("Your name"));
        QCOMPARE(d->fields[0].size, 12.);
        QCOMPARE(d->fields[1].kind, Field::Check);
        QCOMPARE(d->fields[1].widgets[0].on, QByteArray("Yes"));
        QCOMPARE(d->fields[2].kind, Field::Radio);
        QCOMPARE(d->fields[2].widgets.size(), 2);
        QCOMPARE(d->fields[3].kind, Field::Combo);
        QCOMPARE(fieldShown(d->fields[3], d->fields[3].value), QString("London"));
        State s = d->first;
        s.fields[d->fields[0].num] = QString::fromUtf8("Zoë (Müller)");
        s.fields[d->fields[1].num] = "Yes";
        s.fields[d->fields[2].num] = "blue";
        s.fields[d->fields[3].num] = "p";
        for (bool whole : {false, true}) {
            Options o;
            o.whole = whole;
            auto e = opened(written(d, s, o));
            QVERIFY(e);
            QCOMPARE(e->fields.size(), 4);
            QCOMPARE(e->fields[0].value, QString::fromUtf8("Zoë (Müller)"));
            QCOMPARE(e->fields[1].value, QString("Yes"));
            QCOMPARE(e->fields[2].value, QString("blue"));
            QCOMPARE(fieldShown(e->fields[3], e->fields[3].value), QString("Paris"));
            QCOMPARE(e->file().load(e->fields[1].num).get("AS").s, QByteArray("Yes"));
            QCOMPARE(e->file().load(e->fields[2].widgets[0].num).get("AS").s, QByteArray("Off"));
            QCOMPARE(e->file().load(e->fields[2].widgets[1].num).get("AS").s, QByteArray("blue"));
            QVERIFY(e->file().get(e->file().get(e->file().load(e->fields[0].num), "AP"), "N").t == Obj::Stream);
        }
        Options flat;
        flat.flatten = true;
        auto f = opened(written(d, s, flat));
        QCOMPARE(f->fields.size(), 0);
        QVERIFY(text(f, 0).contains("Name"));
        QVERIFY(!f->file().load(f->sources[0]->sheets[0].num).dic().contains("Annots"));
        if (const QString out = qEnvironmentVariable("FREEPAD_PDFOUT"); !out.isEmpty()) {
            for (bool fl : {false, true}) {
                Options o;
                o.flatten = fl;
                QFile x(out + (fl ? "/form-flat.pdf" : "/form.pdf"));
                if (x.open(QIODevice::WriteOnly)) x.write(written(d, s, o));
            }
        }
    }

    void passwords() {
        auto d = opened(sample());
        State s = d->first;
        s.pages[0].marks << dated(ink());
        s.protect = State::Locked;
        s.userPassword = QString::fromUtf8("geheim ß");
        s.ownerPassword = "boss";
        s.permissions = -4 & ~(1 << 4);  // no copying
        const QByteArray b = written(d, s);
        QVERIFY(!b.contains("A sample"));
        File::Error e;
        QVERIFY(!opened(b, {}, &e));
        QCOMPARE(e, File::NeedsPassword);
        QVERIFY(!opened(b, "wrong", &e));
        auto u = opened(b, s.userPassword, &e);
        QVERIFY(u);
        QVERIFY(!u->file().owner());
        QVERIFY(!u->may(5));
        QVERIFY(u->may(3));
        QVERIFY(text(u, 0).contains("quick brown"));
        QCOMPARE(u->first.info.value("Title"), QString("A sample"));
        auto o = opened(b, "boss", &e);
        QVERIFY(o && o->file().owner() && o->may(5));
        QCOMPARE(o->first.pages[0].marks.size(), 1);
        // changed, it stays protected: added to, and anew
        for (bool whole : {false, true}) {
            State t = o->first;
            t.pages[1].marks = {dated(boxed(Mark::Note, QRectF(10, 10, 20, 20)))};
            t.pages[1].marks[0].text = "hidden words";
            Options op;
            op.whole = whole;
            const QByteArray c = written(o, t, op);
            QVERIFY(!c.contains("hidden words"));
            QVERIFY(!opened(c, {}, &e));
            auto v = opened(c, s.userPassword, &e);
            QVERIFY(v);
            QCOMPARE(v->first.pages[1].marks.size(), 1);
            QCOMPARE(v->first.pages[1].marks[0].text, QString("hidden words"));
            QVERIFY(text(v, 2).contains("quick brown"));
        }
        // and without one again
        State t = o->first;
        t.protect = State::Open;
        auto w = opened(written(o, t));
        QVERIFY(w && !w->file().encrypted());
        QVERIFY(text(w, 0).contains("quick brown"));
        if (const QString out = qEnvironmentVariable("FREEPAD_PDFOUT"); !out.isEmpty()) {
            QFile x(out + "/locked.pdf");
            if (x.open(QIODevice::WriteOnly)) x.write(b);
        }
    }

    void shows() {
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        const QString f = dataDir->filePath("show.pdf");
        auto d0 = opened(sample());
        State s = d0->first;
        Mark m = dated(boxed(Mark::Rect, QRectF(300, 300, 80, 40)));
        m.fill = QColor(0, 200, 100);
        s.pages[0].marks << m;
        QFile o(f);
        QVERIFY(o.open(QIODevice::WriteOnly));
        o.write(written(d0, s));
        o.close();
        File::Error err;
        auto d = Doc::open(f, {}, &err);
        QVERIFY(d);
        QCOMPARE(d->first.pages[0].marks.size(), 1);
        Renderer r;
        r.setFile(0, f, {});
        const QRectF all(0, 0, 1, 1);
        QElapsedTimer t;
        t.start();
        QImage i = r.now(0, 0, all, QSize(595, 842));
        QVERIFY(!i.isNull());
        qInfo("first %lld ms", t.restart());
        QCOMPARE(i.size(), QSize(595, 842));
        auto like = [](QColor a, QColor b) { return qAbs(a.red() - b.red()) + qAbs(a.green() - b.green()) + qAbs(a.blue() - b.blue()) < 12; };
        QVERIFY(like(i.pixelColor(150, 350), QColor(60, 120, 200)));
        QVERIFY(like(i.pixelColor(340, 320), QColor(0, 200, 100)));  // in the file itself it is there
        // what Freepad paints itself isn't in what it paints over
        r.setFile(0, d->shownFile(0, d->first), {});
        i = r.now(0, 0, all, QSize(595, 842));
        QVERIFY(like(i.pixelColor(150, 350), QColor(60, 120, 200)));
        QVERIFY(like(i.pixelColor(340, 320), Qt::white));
        t.restart();
        // a part of it, sharper
        i = r.now(0, 0, QRectF(0, .25, .5, .25), QSize(1190, 842));
        qInfo("a part %lld ms", t.restart());
        QCOMPARE(i.size(), QSize(1190, 842));
        QVERIFY(like(i.pixelColor(600, 500), QColor(60, 120, 200)));
        QVERIFY(like(i.pixelColor(40, 500), Qt::white));
        i = r.now(0, 2, all, QSize(1800, 2547));
        qInfo("a big one %lld ms", t.restart());
        QVERIFY(!i.isNull());
        QVERIFY(r.now(0, 99, all, QSize(100, 100)).isNull());
        QVERIFY(r.now(3, 0, all, QSize(100, 100), 5000).isNull());
        // one that breaks doesn't break the rest
        const QString bad = dataDir->filePath("bad.pdf");
        QFile b(bad);
        QVERIFY(b.open(QIODevice::WriteOnly));
        b.write(sample().left(300));
        b.close();
        r.setFile(1, bad, {});
        QVERIFY(r.now(1, 0, all, QSize(100, 100), 5000).isNull());
        QVERIFY(!r.now(0, 0, all, QSize(100, 100)).isNull());
        // with a password
        State l = d->first;
        l.protect = State::Locked;
        l.userPassword = QString::fromUtf8("geheim ß");
        const QString locked = dataDir->filePath("locked.pdf");
        QFile k(locked);
        QVERIFY(k.open(QIODevice::WriteOnly));
        k.write(written(d, l));
        k.close();
        // what Windows can't read it gets in a way it can
        auto ld = Doc::open(locked, l.userPassword, &err);
        QVERIFY(ld);
        const QString forIt = ld->shownFile(0, ld->first);
        QVERIFY(forIt != locked && !ld->sources[0]->shownPassword.isEmpty());
        QFile pl(forIt);
        QVERIFY(pl.open(QIODevice::ReadOnly) && !pl.readAll().contains("A sample"));
        pl.close();
        r.setFile(2, forIt, ld->sources[0]->shownPassword);
        QVERIFY(like(r.now(2, 0, all, QSize(595, 842)).pixelColor(150, 350), QColor(60, 120, 200)));
        r.setFile(2, forIt, "no");
        QVERIFY(r.now(2, 0, all, QSize(595, 842), 5000).isNull());
        // it ends
        QVERIFY(r.working());
        r.rest();
        QVERIFY(!r.working());
    }

    void damaged() {
        const QByteArray good = sample();
        // without its table, or with a wrong one
        QByteArray b = good;
        b.truncate(b.lastIndexOf("startxref"));
        auto d = opened(b);
        QVERIFY(d && d->file().repaired());
        QCOMPARE(d->first.pages.size(), 3);
        QVERIFY(text(d, 2).contains("Page 3"));
        State s = d->first;
        s.pages[0].marks << ink();
        auto e = opened(written(d, s));
        QVERIFY(e && !e->file().repaired());
        QCOMPARE(e->first.pages[0].marks.size(), 1);
        // something before it begins
        d = opened("garbage\r\n" + good);
        QVERIFY(d);
        QCOMPARE(d->first.pages.size(), 3);
        // a third of it is missing
        opened(good.left(good.size() * 2 / 3));
        QVERIFY(!opened("not a PDF at all"));
        QVERIFY(!opened(""));
        // in circles
        opened(handmade({"<</Type/Catalog/Pages 2 0 R>>", "<</Type/Pages/Kids[2 0 R 2 0 R]/Count 2/Parent 2 0 R>>"}));
        opened(handmade({"<</Type/Catalog/Pages 2 0 R/Outlines 4 0 R>>", "<</Type/Pages/Kids[3 0 R]>>", "<</Type/Page/Parent 2 0 R/Contents 5 0 R/Resources<</XObject<</X 5 0 R>>>>>>", "<</First 4 0 R/Next 4 0 R/Title(x)>>",
                         stream("/X Do", "/Subtype/Form/Resources<</XObject<</X 5 0 R>>>>")}));
        auto deep = QByteArray(5000, '[') + QByteArray(5000, ']');
        opened(handmade({"<</Type/Catalog/Pages 2 0 R/X " + deep + ">>", "<</Type/Pages/Kids[3 0 R]>>", "<</Type/Page/Parent 2 0 R>>"}));
    }

    void broken() {
        // whatever is in it: no crash, no endless wait
        std::mt19937 rnd(7);
        auto d0 = opened(sample());
        State s = d0->first;
        for (const Mark& m : every()) s.pages[0].marks << m;
        QList<QByteArray> from{written(d0, s), formFile()};
        Options o;
        o.whole = true;
        from << written(d0, s, o);
        const int rounds = qEnvironmentVariableIntValue("FREEPAD_FUZZ") > 0 ? qEnvironmentVariableIntValue("FREEPAD_FUZZ") : 150;
        QElapsedTimer longest;
        qint64 worst = 0;
        int worked = 0;
        for (int i = 0; i < rounds; ++i) {
            QByteArray b = from[i % from.size()];
            const int n = 1 + int(rnd() % 12);
            for (int k = 0; k < n; ++k) {
                const qsizetype at = qsizetype(rnd() % uint(b.size()));
                switch (rnd() % 5) {
                case 0: b[at] = char(rnd()); break;
                case 1: b.remove(at, rnd() % 40); break;
                case 2: b.insert(at, b.mid(qsizetype(rnd() % uint(b.size())), rnd() % 60)); break;
                case 3: b.replace(at, 1, QByteArray::number(rnd() % 100000)); break;
                default: b.truncate(qMax<qsizetype>(100, b.size() - qsizetype(rnd() % 2000))); break;
                }
            }
            longest.start();
            if (auto d = opened(b)) {
                ++worked;
                for (int p = 0; p < d->first.pages.size() && p < 5; ++p) {
                    textOfPage(d->file(), d->sources[0]->sheets[p]);
                    d->others(0, p);
                    d->links(0, p);
                }
                State t = d->first;
                t.pages[0].marks << ink();
                for (const Field& f : d->fields) t.fields[f.num] = "x";
                written(d, t);
                Options w;
                w.whole = true;
                w.flatten = i % 2;
                opened(written(d, t, w));
            }
            worst = qMax(worst, longest.elapsed());
        }
        qInfo("%d of %d could be opened, the slowest took %lld ms", worked, rounds, worst);
        QVERIFY(worst < 8000);
    }

    // ---- the editor
    void editor() {
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto w = window();
        w->resize(1200, 800);
        const QString f = put("edit.pdf", sample(6));
        w->openFiles({f});
        PdfPage* p = pdfIn(*w);
        QVERIFY(p);
        settle(p);
        View* v = p->view();
        QCOMPARE(v->pageCount(), 6);
        QVERIFY(!p->isModified());
        QVERIFY(!v->baseOf(0).isNull());
        QTest::qWait(400);
        shot(w.get(), "pdf-open");
        // draw
        v->setTool(pdf::Tool::Pen);
        pull(p, 0, {{300, 200}, {340, 260}, {400, 210}});
        QCOMPARE(v->state().pages[0].marks.size(), 1);
        QVERIFY(p->isModified());
        // what is drawn right after belongs to it
        pull(p, 0, {{300, 270}, {400, 270}});
        QCOMPARE(v->state().pages[0].marks.size(), 1);
        QCOMPARE(v->state().pages[0].marks[0].lines.size(), 2);
        p->undo();
        QCOMPARE(v->state().pages[0].marks[0].lines.size(), 1);
        // highlight some words
        QTRY_VERIFY(v->text(0));
        v->setTool(pdf::Tool::Highlight);
        pull(p, 0, {{73, 136}, {160, 136}});
        QCOMPARE(v->state().pages[0].marks.size(), 2);
        const Mark hl = v->state().pages[0].marks[1];
        QCOMPARE(hl.kind, Mark::Highlight);
        QCOMPARE(hl.lines.size(), 1);
        QVERIFY(hl.lines[0].boundingRect().width() > 60 && hl.lines[0].boundingRect().width() < 100);
        // a shape
        v->setTool(pdf::Tool::Rect);
        pull(p, 0, {{320, 300}, {420, 360}});
        QCOMPARE(v->state().pages[0].marks.last().kind, Mark::Rect);
        QVERIFY(qAbs(v->state().pages[0].marks.last().box.width() - 100) < 2);
        // text: click, write, done
        v->setTool(pdf::Tool::Text);
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, on(p, 0, {100, 240}));
        QPointer<QPlainTextEdit> ed = v->viewport()->findChild<QPlainTextEdit*>("pdfText");
        QVERIFY(ed);
        QTest::keyClicks(ed, "Hello there");
        QTest::qWait(150);
        shot(w.get(), "pdf-writing");
        QVERIFY2(ed, "somebody clicked");
        QTest::keyPress(ed, Qt::Key_Escape);
        QCOMPARE(v->state().pages[0].marks.size(), 4);
        const Mark tx = v->state().pages[0].marks.last();
        QCOMPARE(tx.text, QString("Hello there"));
        QVERIFY2(tx.box.width() > 50 && tx.box.width() < 120, qPrintable(QString::number(tx.box.width())));
        QTest::qWait(150);
        shot(w.get(), "pdf-marks");
        // nothing written leaves nothing
        const int before = v->version();
        v->setTool(pdf::Tool::Text);
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, on(p, 0, {100, 280}));
        QTest::keyPress(v->viewport()->findChild<QPlainTextEdit*>("pdfText"), Qt::Key_Escape);
        QCOMPARE(v->state().pages[0].marks.size(), 4);
        QCOMPARE(v->version(), before);
        // move it
        v->setTool(pdf::Tool::Select);
        pull(p, 0, {tx.box.center(), tx.box.center() + QPointF(50, 30)});
        QVERIFY(qAbs(v->mark(tx.id)->box.left() - tx.box.left() - 50) < 2);
        p->undo();
        QCOMPARE(v->mark(tx.id)->box, tx.box);
        p->redo();
        // its size
        v->select({tx.id});
        v->changeSelected([](Mark& m) { m.size = 30; });
        QCOMPARE(v->mark(tx.id)->size, 30.);
        // gone and back
        QTest::keyClick(v, Qt::Key_Delete);
        QCOMPARE(v->state().pages[0].marks.size(), 3);
        p->undo();
        QCOMPARE(v->state().pages[0].marks.size(), 4);
        // erased
        v->setTool(pdf::Tool::Eraser);
        pull(p, 0, {{290, 230}, {420, 230}});
        QCOMPARE(v->state().pages[0].marks.size(), 3);
        p->undo();
        QCOMPARE(v->state().pages[0].marks.size(), 4);
        // text is chosen and copied
        v->setTool(pdf::Tool::Select);
        pull(p, 0, {{73, 176}, {400, 176}});
        QVERIFY2(v->selectedText().startsWith("Number 1000"), qPrintable(v->selectedText()));
        p->copy();
        QVERIFY(QApplication::clipboard()->text().contains("1000 here"));
        // saved into the file, and there again
        QString err;
        QVERIFY2(p->save(f, &err), qPrintable(err));
        QVERIFY(!p->isModified());
        File::Error e;
        auto d = Doc::open(f, {}, &e);
        QVERIFY(d);
        QCOMPARE(d->first.pages[0].marks.size(), 4);
        QVERIFY(text(d, 0).contains("quick brown fox"));
        // closing it takes nothing with it
        QVERIFY(w->closePage(p));
        w->openFiles({f});
        p = pdfIn(*w);
        QVERIFY(p);
        QCOMPARE(p->view()->state().pages[0].marks.size(), 4);
        settle(p);
        QTest::qWait(300);
        shot(w.get(), "pdf-again");
    }

    void pageTools() {
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto w = window();
        w->resize(1200, 800);
        const QString f = put("tools.pdf", sample(5));
        w->openFiles({f});
        PdfPage* p = pdfIn(*w);
        QVERIFY(p);
        settle(p);
        View* v = p->view();
        auto ids = [&] {
            QVector<quint64> l;
            for (const auto& x : v->state().pages) l << x.id;
            return l;
        };
        const auto first = ids();
        p->panel()->thumbs()->choose({first[1], first[3]});
        p->rotatePages(90);
        QCOMPARE(v->state().pages[1].rotate, 90);
        QCOMPARE(v->state().pages[3].rotate, 90);
        p->movePages({first[1], first[3]}, 5);
        QCOMPARE(ids(), QVector<quint64>({first[0], first[2], first[4], first[1], first[3]}));
        p->movePages({first[3]}, 0);
        QCOMPARE(ids(), QVector<quint64>({first[3], first[0], first[2], first[4], first[1]}));
        p->undo();
        p->undo();
        p->undo();
        QCOMPARE(ids(), first);
        QCOMPARE(v->state().pages[1].rotate, 0);
        p->panel()->thumbs()->choose({first[0]});
        p->deletePages();
        QCOMPARE(v->pageCount(), 4);
        p->panel()->thumbs()->choose({first[1], first[2], first[3], first[4]});
        p->deletePages();  // one has to be left
        QCOMPARE(v->pageCount(), 4);
        p->panel()->thumbs()->choose({first[1]});
        p->duplicatePages();
        QCOMPARE(v->pageCount(), 5);
        p->insertBlank(1);
        QCOMPARE(v->pageCount(), 6);
        // pages of another PDF, and a picture
        const QString o = put("other.pdf", sample(3, "Other"));
        QVERIFY(p->insertFile(o, 2, {0, 2}, false));
        QCOMPARE(v->pageCount(), 8);
        QImage img(300, 200, QImage::Format_RGB32);
        img.fill(QColor(10, 200, 90));
        const QString pic = dataDir->filePath("pic.png");
        QVERIFY(img.save(pic));
        QVERIFY(p->insertFile(pic, 0, {}, false));
        QCOMPARE(v->pageCount(), 9);
        QVERIFY(!p->insertFile(put("no.pdf", "nothing"), 0, {}, false));
        // numbers on them, a watermark, a heading
        p->numberPages(4, "%1 / %2", 1, true, 10);
        QCOMPARE(v->state().pages[0].marks.size(), 0);
        QCOMPARE(v->state().pages[1].marks.size(), 1);
        QCOMPARE(v->state().pages[1].marks[0].text, QString("1 / 9"));
        p->watermark("DRAFT", Qt::red, .2, true, {3});
        QCOMPARE(v->state().pages[3].marks.size(), 2);
        p->addHeading("Here", 2, 100);
        p->addHeading("Before", 1, 0);
        QCOMPARE(v->state().outline.size(), 2);
        QCOMPARE(v->state().outline[0].title, QString("Before"));
        QTest::qWait(300);
        shot(w.get(), "pdf-pages");
        const int n = v->pageCount();
        QString err;
        QVERIFY2(p->save(f, &err), qPrintable(err));
        File::Error e;
        auto d = Doc::open(f, {}, &e);
        QVERIFY(d && !d->file().repaired());
        QCOMPARE(d->first.pages.size(), n);
        QVERIFY(text(d, 0).isEmpty());
        QVERIFY(text(d, 1).startsWith("Page 2"));
        QVERIFY(text(d, 2).isEmpty());
        QVERIFY2(text(d, 3).startsWith("Other 1"), qPrintable(text(d, 3)));
        QVERIFY(text(d, 4).startsWith("Other 3"));
        QVERIFY(text(d, 5).startsWith("Page 2"));
        QCOMPARE(d->first.outline.size(), 2);
        QCOMPARE(d->first.outline[1].title, QString("Here"));
        QCOMPARE(d->first.outline[1].to.page, 2);
        QVERIFY(qAbs(d->first.outline[1].to.y - 100) < 1);
        // some of them in a file of their own
        const QString part = dataDir->filePath("part.pdf");
        QCOMPARE(p->extractTo(part, {1, 3}), QString());
        d = Doc::open(part, {}, &e);
        QCOMPARE(d->first.pages.size(), 2);
        QVERIFY(text(d, 1).startsWith("Other 1"));
        // and as pictures
        const QString dir = dataDir->filePath("pics");
        QCOMPARE(p->exportPictures(dir, "png", 72, {0, 1}), QString());
        QImage out(dir + "/tools 1.png");
        QVERIFY(!out.isNull());
        QVERIFY(qAbs(out.pixelColor(out.width() / 2, out.height() / 2).green() - 200) < 3);
        out = QImage(dir + "/tools 2.png");
        QVERIFY(qAbs(out.width() - 595) < 3);
        QVERIFY(qAbs(out.pixelColor(150, 350).blue() - 200) < 6);
        // two beside each other
        v->setTwoUp(true);
        QVERIFY(v->pageRect(0).top() < v->pageRect(1).bottom() && v->pageRect(1).left() > v->pageRect(0).right());
        v->setTwoUp(false);
    }

    void turnedPages() {
        // what is done on a turned page stands where it was done
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto w = window();
        w->resize(1000, 900);
        for (int turn : {0, 90, 180, 270}) {
            const QString f = put(QString("turn%1.pdf").arg(turn), sample(1));
            w->openFiles({f});
            PdfPage* p = pdfIn(*w);
            settle(p);
            View* v = p->view();
            v->setFit(View::Fit::Page);
            if (turn) p->rotatePages(turn);
            QTRY_VERIFY(v->text(0));
            // the same place on the screen
            const QPointF at(v->pageRect(0).center());
            v->setTool(pdf::Tool::Text);
            QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, at.toPoint());
            QPointer<QPlainTextEdit> ed = v->viewport()->findChild<QPlainTextEdit*>("pdfText");
            QVERIFY(ed);
            QTest::keyClicks(ed, "Upright");
            QVERIFY2(ed, "somebody clicked");
            QTest::keyPress(ed, Qt::Key_Escape);
            const Mark m = v->state().pages[0].marks.last();
            const QPolygonF q = v->pageTransform(0).map(placed(m).map(QPolygonF(m.box)));
            // from its first corner it goes to the right
            QVERIFY2(qAbs(q[0].y() - q[1].y()) < 1 && q[1].x() > q[0].x(), qPrintable(QString::number(turn)));
            QVERIFY(QRectF(q.boundingRect()).adjusted(-30, -30, 30, 30).contains(at));
            v->setTool(pdf::Tool::Rect);
            pull(p, 0, {{300, 500}, {380, 560}});
            QVERIFY(qAbs(v->state().pages[0].marks.last().box.width() - 80) < 2);
            // text can be chosen on it
            v->setTool(pdf::Tool::Select);
            pull(p, 0, {{73, 136}, {200, 136}});
            QVERIFY2(v->selectedText().startsWith("The quick"), qPrintable(v->selectedText()));
            QString err;
            QVERIFY(p->save(f, &err));
            File::Error e;
            auto d = Doc::open(f, {}, &e);
            QCOMPARE(d->first.pages[0].rotate, turn);
            QCOMPARE(d->first.pages[0].marks.size(), 2);
            QVERIFY(alike(d->first.pages[0].marks[0], v->state().pages[0].marks[0]) || qAbs(d->first.pages[0].marks[0].box.x() - m.box.x()) < .1);
            QTest::qWait(250);
            shot(w.get(), QString("pdf-turned%1").arg(turn));
            // and others see it there too
            Renderer r;
            r.setFile(0, f, {});
            const bool side = turn % 180;
            const QImage img = r.now(0, 0, QRectF(0, 0, 1, 1), side ? QSize(842, 595) : QSize(595, 842));
            QVERIFY(!img.isNull());
            const QPointF c = v->localOf(v->state().pages[0]).map(QPointF(300, 530));
            bool red = false;
            for (int dx = -3; dx <= 3; ++dx)
                for (int dy = -3; dy <= 3; ++dy) {
                    const QPoint at2(qBound(0, int(c.x()) + dx, img.width() - 1), qBound(0, int(c.y()) + dy, img.height() - 1));
                    const QColor k = img.pixelColor(at2);
                    red = red || (k.red() > 180 && k.green() < 120);
                }
            QVERIFY2(red, qPrintable(QString::number(turn)));
        }
    }

    void fills() {
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto w = window();
        w->resize(1000, 800);
        const QString f = put("fill.pdf", formFile());
        w->openFiles({f});
        PdfPage* p = pdfIn(*w);
        QVERIFY(p);
        settle(p);
        View* v = p->view();
        QVERIFY(v->hasForm());
        auto center = [&](int field, int widget = 0) { return on(p, 0, v->doc()->fields[field].widgets[widget].box.center()); };
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, center(0));
        QPointer<QLineEdit> ed = v->viewport()->findChild<QLineEdit*>("pdfField");
        QVERIFY(ed);
        QCOMPARE(ed->toolTip(), QString("Your name"));
        QTest::keyClicks(ed, "Alex Example");
        QVERIFY2(ed, "somebody clicked");
        QTest::keyPress(ed, Qt::Key_Return);
        QCOMPARE(v->state().fields.value(v->doc()->fields[0].num), QString("Alex Example"));
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, center(1));
        QCOMPARE(v->state().fields.value(v->doc()->fields[1].num), QString("Yes"));
        QTest::qWait(600);
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, center(1));
        QCOMPARE(v->state().fields.value(v->doc()->fields[1].num), QString("Off"));
        QTest::qWait(600);
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, center(1));
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, center(2, 1));
        QCOMPARE(v->state().fields.value(v->doc()->fields[2].num), QString("blue"));
        // a list is chosen from
        QTimer::singleShot(300, [] {
            auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!m) return;
            for (auto* a : m->actions())
                if (a->text() == "Paris") m->setActiveAction(a);
            QTest::keyClick(m, Qt::Key_Return);
        });
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, center(3));
        QCOMPARE(v->state().fields.value(v->doc()->fields[3].num), QString("p"));
        QTest::qWait(200);
        shot(w.get(), "pdf-form");
        QString err;
        QVERIFY(p->save(f, &err));
        File::Error e;
        auto d = Doc::open(f, {}, &e);
        QCOMPARE(d->fields[0].value, QString("Alex Example"));
        QCOMPARE(d->fields[1].value, QString("Yes"));
        QCOMPARE(d->fields[2].value, QString("blue"));
        QCOMPARE(d->fields[3].value, QString("p"));
        // another reader shows what was filled in
        Renderer r;
        r.setFile(0, f, {});
        const QImage img = r.now(0, 0, QRectF(0, 0, 1, 1), QSize(800, 1000));
        bool blue = false;
        for (int x = 200; x < 400 && !blue; ++x)
            for (int y = 120; y < 160; ++y) {
                const QColor c = img.pixelColor(x, y);
                blue = blue || (c.blue() > 150 && c.red() < 90);
            }
        QVERIFY(blue);
    }

    void finds() {
        auto w = window();
        w->resize(1100, 800);
        const QString f = put("find.pdf", sample(30));
        w->openFiles({f});
        PdfPage* p = pdfIn(*w);
        View* v = p->view();
        // on a PDF, no key does two things
        {
            QHash<QString, QString> used;
            QStringList twice;
            for (const auto& c : w->commands()) {
                if (!c.action->isEnabled()) continue;
                for (const QKeySequence& k : c.action->shortcuts()) {
                    const QString s = k.toString();
                    if (used.contains(s)) twice << s + ": " + used[s] + " / " + c.id;
                    used.insert(s, c.id);
                }
            }
            QVERIFY2(twice.isEmpty(), qPrintable(twice.join(", ")));
        }
        trigger(*w, "Find in the PDF…");
        QCOMPARE(p->panel()->current(), QString("search"));
        v->find("quick brown", false, false);
        QTRY_VERIFY(!v->searching());
        QCOMPARE(v->hits().size(), 30);
        QCOMPARE(v->hit(), 0);
        QCOMPARE(v->hits()[29].what, QString("quick brown"));
        QVERIFY(v->hits()[0].before.endsWith("The "));
        QVERIFY(v->hits()[0].after.startsWith(" fox"));
        trigger(*w, "Find next in the PDF");
        QCOMPARE(v->hit(), 1);
        QCOMPARE(v->currentPage(), 1);
        trigger(*w, "Find previous in the PDF");
        trigger(*w, "Find previous in the PDF");
        QCOMPARE(v->hit(), 29);
        QTest::qWait(400);
        shot(w.get(), "pdf-find");
        v->find("1017", false, true);
        QTRY_VERIFY(!v->searching());
        QCOMPARE(v->hits().size(), 1);
        QCOMPARE(v->currentPage(), 17);
        v->find("QUICK", true, false);
        QTRY_VERIFY(!v->searching());
        QCOMPARE(v->hits().size(), 0);
        v->find("", false, false);
        QCOMPARE(v->hits().size(), 0);
    }

    void othersNotes() {
        // what another program has put there
        const QByteArray b = handmade({"<</Type/Catalog/Pages 2 0 R>>", "<</Type/Pages/Kids[3 0 R]/Count 1/MediaBox[0 0 400 500]>>",
                                       "<</Type/Page/Parent 2 0 R/Resources<<>>/Annots[4 0 R 5 0 R 6 0 R 7 0 R 8 0 R 9 0 R]>>",
                                       "<</Type/Annot/Subtype/Square/Rect[50 400 150 450]/C[1 0 0]/BS<</W 3>>/T(Kim)/Contents(look at this)/AP<</N 10 0 R>>/Popup 8 0 R>>",
                                       "<</Type/Annot/Subtype/Stamp/Rect[200 400 300 450]/T(Kim)/Contents(stamped)/AP<</N 11 0 R>>>>",
                                       "<</Type/Annot/Subtype/Text/Rect[50 300 70 320]/IRT 4 0 R/T(Sam)/Contents(I agree)>>",
                                       "<</Type/Annot/Subtype/Highlight/Rect[50 200 150 220]/C[1 1 0]/QuadPoints[50 220 150 220 50 200 150 200]>>",
                                       "<</Type/Annot/Subtype/Popup/Parent 4 0 R/Rect[300 300 380 350]>>", "<</Type/Annot/Subtype/Link/Rect[50 100 150 120]/A<</S/URI/URI(https://example.org)>>>>",
                                       stream("1 0 0 RG 3 w 51.5 401.5 97 47 re S", "/Type/XObject/Subtype/Form/BBox[50 400 150 450]"), stream("0 0 1 rg 200 400 100 50 re f", "/Type/XObject/Subtype/Form/BBox[200 400 300 450]")});
        auto d = opened(b);
        QVERIFY(d);
        const auto o = d->others(0, 0);
        QCOMPARE(o.size(), 3);
        QCOMPARE(o[0].mark.kind, Mark::Rect);
        QCOMPARE(o[0].mark.author, QString("Kim"));
        QCOMPARE(o[0].replies.size(), 1);
        QCOMPARE(o[0].replies[0].text, QString("I agree"));
        QVERIFY(!o[1].editable);
        QCOMPARE(o[2].mark.kind, Mark::Highlight);
        QCOMPARE(d->links(0, 0).size(), 1);
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto w = window();
        w->resize(900, 900);
        const QString f = put("notes.pdf", b);
        w->openFiles({f});
        PdfPage* p = pdfIn(*w);
        settle(p);
        View* v = p->view();
        // a click takes it up; nothing is changed by that
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, on(p, 0, {100, 51}));
        QCOMPARE(v->selection().size(), 1);
        QVERIFY(!p->isModified());
        QTest::qWait(500);
        pull(p, 0, {{100, 51}, {100, 91}});
        QVERIFY(p->isModified());
        const Mark moved = *v->mark(v->selection()[0]);
        QVERIFY(qAbs(moved.box.top() - 90) < 1.5);
        QTest::qWait(700);
        // the old one isn't in the picture below any more
        const QImage base = v->baseOf(0);
        const double k = base.width() / 400.;
        QVERIFY(base.pixelColor(int(100 * k), int(51.5 * k)).green() > 200);
        // the stamp can only go, and come back
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, on(p, 0, {250, 75}));
        QCOMPARE(v->selection().size(), 1);
        QCOMPARE(v->mark(v->selection()[0])->kind, Mark::Kept);
        QTest::keyClick(v, Qt::Key_Delete);
        QTest::qWait(700);
        QVERIFY(v->baseOf(0).pixelColor(int(250 * k), int(75 * k)).red() > 200);
        p->undo();
        QTest::qWait(700);
        QVERIFY(v->baseOf(0).pixelColor(int(250 * k), int(75 * k)).red() < 80);
        p->redo();
        QString err;
        QVERIFY(p->save(f, &err));
        File::Error e;
        auto g = Doc::open(f, {}, &e);
        QVERIFY(g);
        QCOMPARE(g->first.pages[0].marks.size(), 1);  // the moved one is Freepad's now
        QVERIFY(qAbs(g->first.pages[0].marks[0].box.top() - moved.box.top()) < .1);
        QCOMPARE(g->first.pages[0].marks[0].text, QString("look at this"));
        const auto left = g->others(0, 0);
        QCOMPARE(left.size(), 1);
        QCOMPARE(left[0].mark.kind, Mark::Highlight);
        QCOMPARE(g->links(0, 0).size(), 1);
        bool stamp = false;
        for (int n = 1; n < g->file().size(); ++n) stamp = stamp || g->file().load(n).get("Contents").str() == "stamped";
        QVERIFY(!stamp);
    }

    void blackened() {
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto w = window();
        w->resize(1000, 900);
        const QString f = put("black.pdf", sample(2));
        w->openFiles({f});
        PdfPage* p = pdfIn(*w);
        settle(p);
        View* v = p->view();
        QTRY_VERIFY(v->text(0));
        v->setTool(pdf::Tool::Black);
        pull(p, 0, {{60, 120}, {330, 148}});
        QCOMPARE(v->blackouts(), 1);
        v->setTool(pdf::Tool::Rect);
        pull(p, 0, {{300, 200}, {380, 260}});
        QTest::qWait(250);
        shot(w.get(), "pdf-black");
        QCOMPARE(p->blackOut(), 1);
        QCOMPARE(v->blackouts(), 0);
        QCOMPARE(v->state().pages[0].src, -1);
        QCOMPARE(v->state().pages[0].marks.size(), 1);
        QString err;
        QVERIFY2(p->save(f, &err), qPrintable(err));
        QFile raw(f);
        QVERIFY(raw.open(QIODevice::ReadOnly));
        File::Error e;
        auto d = Doc::open(f, {}, &e);
        QVERIFY(d);
        QCOMPARE(d->first.pages.size(), 2);
        QVERIFY(text(d, 0).isEmpty());
        QVERIFY(text(d, 1).contains("quick brown"));
        // in no part of it
        int words = 0;
        for (int n = 1; n < d->file().size(); ++n) {
            const Obj x = d->file().load(n);
            if (x.t == Obj::Stream && d->file().decoded(x).contains("BT")) ++words;
        }
        QCOMPARE(words, 1);
        Renderer r;
        r.setFile(0, f, {});
        const QImage img = r.now(0, 0, QRectF(0, 0, 1, 1), QSize(595, 842));
        QVERIFY(img.pixelColor(150, 135).lightness() < 10);
        QVERIFY(qAbs(img.pixelColor(150, 350).blue() - 200) < 10);
    }

    void reads() {
        // a picture of a page gets its words
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto w = window();
        w->resize(1000, 900);
        QImage img(1240, 600, QImage::Format_RGB32);
        img.fill(Qt::white);
        {
            QPainter q(&img);
            QFont fnt("Arial");
            fnt.setPixelSize(48);
            q.setFont(fnt);
            q.drawText(80, 140, "Invoice number 4711");
            q.drawText(80, 240, "Thank you very much");
        }
        const QString pic = dataDir->filePath("scan.png");
        QVERIFY(img.save(pic));
        auto* p = new PdfPage;
        QVERIFY(p->startFromPictures({pic}));
        w->adoptPage(p);
        settle(p);
        View* v = p->view();
        QVERIFY(!v->pageHasText(0));
        p->readPictures({0});
        QTRY_VERIFY_WITH_TIMEOUT(!p->reading(), 20000);
        const auto& words = v->state().pages[0].words;
        if (words.isEmpty()) QSKIP("no text recognition on this PC");
        QVERIFY(v->text(0)->text.contains("Invoice number 4711"));
        const QString f = dataDir->filePath("scan.pdf");
        QString err;
        QVERIFY2(p->save(f, &err), qPrintable(err));
        File::Error e;
        auto d = Doc::open(f, {}, &e);
        const PageText pt = textOfPage(d->file(), d->sources[0]->sheets[0]);
        QVERIFY2(pt.text.contains("Invoice number 4711"), qPrintable(pt.text));
        QVERIFY2(pt.text.contains("Thank you very much"), qPrintable(pt.text));
        // where it is seen
        const auto hit = pt.find("4711", false, true);
        QCOMPARE(hit.size(), 1);
        const QRectF r = pt.quads(hit[0].first, hit[0].second)[0].boundingRect();
        const double k = d->first.pages[0].size.width() / 1240;
        QVERIFY2(r.left() > 380 * k && r.right() < 640 * k && r.top() > 90 * k && r.bottom() < 170 * k, qPrintable(QString("%1 %2 %3 %4 %5").arg(r.left() / k).arg(r.right() / k).arg(r.top() / k).arg(r.bottom() / k).arg(k)));
        if (const QString out = qEnvironmentVariable("FREEPAD_PDFOUT"); !out.isEmpty()) QFile::copy(f, out + "/scan.pdf");
    }

    void session() {
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        const QString f = put("session.pdf", sample(4));
        const QByteArray was = [&] { QFile x(f); return x.open(QIODevice::ReadOnly) ? x.readAll() : QByteArray(); }();
        startWith("tabs");
        {
            auto w = window({f});
            PdfPage* p = pdfIn(*w);
            QVERIFY(p);
            settle(p);
            p->view()->addMark(1, dated(ink()));
            p->view()->goTo(2);
            QVERIFY(p->isModified());
            QVERIFY(w->saveSession());
            const QDir s(dataDir->filePath("session"));
            QCOMPARE(s.entryList({"*.pdf"}).size(), 2);  // what it was, and what was added
            QVERIFY(QFileInfo(s.filePath(s.entryList({"*-base.pdf"}).value(0))).size() == was.size());
            w->close();
        }
        QFile x(f);
        QVERIFY(x.open(QIODevice::ReadOnly));
        QCOMPARE(x.readAll(), was);  // the file itself wasn't touched
        x.close();
        {
            auto w = window();
            PdfPage* p = pdfIn(*w);
            QVERIFY(p);
            QTRY_VERIFY(p->ready());
            QVERIFY(p->isModified());
            QCOMPARE(p->path(), f);
            QCOMPARE(p->view()->state().pages[1].marks.size(), 1);
            QTRY_COMPARE(p->view()->currentPage(), 2);
            // pages gone: all of it is kept then
            p->panel()->thumbs()->choose({p->view()->state().pages[0].id});
            p->deletePages();
            QVERIFY(w->saveSession());
            const QDir s(dataDir->filePath("session"));
            QCOMPARE(s.entryList({"*.pdf"}).size(), 1);
            w->close();
        }
        {
            auto w = window();
            PdfPage* p = pdfIn(*w);
            QVERIFY(p);
            QTRY_VERIFY(p->ready());
            QCOMPARE(p->view()->pageCount(), 3);
            QCOMPARE(p->view()->state().pages[0].marks.size(), 1);
            QString err;
            QVERIFY(p->save(f, &err));
            QVERIFY(w->saveSession());
            QCOMPARE(QDir(dataDir->filePath("session")).entryList({"*.pdf"}).size(), 0);
            w->close();
        }
        File::Error e;
        auto d = Doc::open(f, {}, &e);
        QCOMPARE(d->first.pages.size(), 3);
        freshData();
    }

    void locked() {
        // opened with a password; what its author doesn't allow isn't done
        auto d = opened(sample());
        State s = d->first;
        s.protect = State::Locked;
        s.userPassword = "open me";
        s.ownerPassword = "boss";
        s.permissions = -4 & ~(1 << 3) & ~(1 << 4) & ~(1 << 5) & ~(1 << 8) & ~(1 << 10);
        const QString f = put("lockedview.pdf", written(d, s));
        auto w = window();
        auto type = [](const QString& pw, bool ok) {
            QTimer::singleShot(300, [pw, ok] {
                auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dlg) return;
                if (auto* e = dlg->findChild<QLineEdit*>()) e->setText(pw);
                ok ? dlg->accept() : dlg->reject();
            });
        };
        type("open me", true);
        w->openFiles({f});
        PdfPage* p = pdfIn(*w);
        QVERIFY(p && p->ready());
        View* v = p->view();
        QVERIFY(v->readOnly && !v->mayCopy && !v->mayPages);
        v->setTool(pdf::Tool::Pen);
        QCOMPARE(v->tool(), pdf::Tool::Select);
        p->rotatePages(90);
        QCOMPARE(v->state().pages[0].rotate, 0);
        QTest::qWait(400);
        shot(w.get(), "pdf-locked");
        // the owner may
        type("boss", true);
        for (auto* b : v->findChildren<QPushButton*>())
            if (b->isVisible() && b->text().contains("owner")) b->click();
        QVERIFY(!v->readOnly && v->mayCopy && v->mayPages);
        p->rotatePages(90);
        QString err;
        QVERIFY(p->save(f, &err));
        File::Error e;
        QVERIFY(!Doc::open(f, {}, &e));
        auto g = Doc::open(f, "open me", &e);
        QVERIFY(g);
        QCOMPARE(g->first.pages[0].rotate, 90);
        QVERIFY(!g->may(5));
        // a wrong one, and giving up
        QVERIFY(w->closePage(p));
        const int n = int(w->pages().size());
        type("nope", true);
        QTimer::singleShot(700, [] {
            if (auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget())) dlg->reject();
            QTimer::singleShot(300, [] {
                if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) box->accept();
            });
        });
        w->openFiles({f});
        QCOMPARE(int(w->pages().size()), n);
    }

    void cropsAndLinks() {
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto w = window();
        w->resize(1000, 900);
        const QString f = put("crop.pdf", sample(3));
        w->openFiles({f});
        PdfPage* p = pdfIn(*w);
        settle(p);
        View* v = p->view();
        v->setTool(pdf::Tool::Crop);
        pull(p, 0, {{50, 60}, {350, 440}});
        QCOMPARE(v->cropPage(), 0);
        v->applyCrop(false);
        QVERIFY(qAbs(v->state().pages[0].shown().width() - 300) < 2);
        QCOMPARE(v->state().pages[1].crop, QRectF());
        // what is on it stays where it was
        v->setTool(pdf::Tool::Rect);
        pull(p, 0, {{100, 200}, {200, 260}});
        QVERIFY(qAbs(v->state().pages[0].marks[0].box.left() - 100) < 1.5);
        QTest::qWait(500);
        const QImage b = v->baseOf(0);
        const double k = b.width() / v->state().pages[0].shown().width();
        QVERIFY(qAbs(b.pixelColor(int((150 - 50) * k), int((350 - 60) * k)).blue() - 200) < 10);
        Mark l;
        l.kind = Mark::Link;
        l.box = QRectF(72, 90, 100, 20);
        l.text = "#" + QString::number(v->state().pages[2].id);
        v->addMark(0, l);
        QString err;
        QVERIFY(p->save(f, &err));
        File::Error e;
        auto d = Doc::open(f, {}, &e);
        QVERIFY(qAbs(d->first.pages[0].size.width() - 300) < 2);
        QCOMPARE(d->first.pages[0].marks.size(), 2);
        const Mark back = d->first.pages[0].marks[1];
        QCOMPARE(back.kind, Mark::Link);
        QCOMPARE(back.text, "#" + QString::number(d->first.pages[2].id));
        // a file made from pages, and an empty one
        w->newPdf();
        p = pdfIn(*w);
        QVERIFY(p && p->ready());
        QCOMPARE(p->view()->pageCount(), 1);
        QVERIFY(p->isModified());
        p->view()->addMark(0, dated(ink()));
        const QString g = dataDir->filePath("new.pdf");
        QVERIFY(p->save(g, &err));
        QCOMPARE(Doc::open(g, {}, &e)->first.pages[0].marks.size(), 1);
        // which pages are meant
        bool ok = false;
        QCOMPARE(dialogs::pagesOf("1-3, 7, 9-", 10, &ok), QVector<int>({0, 1, 2, 6, 8, 9}));
        QVERIFY(ok);
        QCOMPARE(dialogs::pagesOf("", 2, &ok), QVector<int>({0, 1}));
        dialogs::pagesOf("3-99", 10, &ok);
        QVERIFY(!ok);
        dialogs::pagesOf("x", 10, &ok);
        QVERIFY(!ok);
        QCOMPARE(dialogs::pagesText({0, 1, 2, 6}), QString("1-3, 7"));
    }

    void asNote() {
        auto w = window();
        w->openFiles({put("asnote.pdf", sample(2))});
        PdfPage* p = pdfIn(*w);
        QVERIFY(p);
        emit p->noteWanted("asnote", p->allText({0, 1}));
        TextPage* n = note(*w);
        QVERIFY(n);
        QVERIFY(n->editor()->rawText().contains("Page 2"));
        QCOMPARE(n->title(), QString("asnote"));
        // a file that can't be read says so
        File::Error e;
        QVERIFY(!Doc::open(dataDir->filePath("nowhere.pdf"), {}, &e));
        QCOMPARE(e, File::Unreadable);
        // nothing is written over when it fails
        const QByteArray was = sample(1);
        const QString there = put("keep.pdf", was);
        Options o;
        o.pages = {999999};
        QVERIFY(!p->writeTo(there, o).isEmpty());
        QFile f(there);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), was);
    }

    // the one in the README
    void picture() {
        if (!qEnvironmentVariableIsSet("FREEPAD_SHOTS") || !QFileInfo::exists(pdfpages::helper)) QSKIP("only for pictures");
        QByteArray out;
        {
            QBuffer b(&out);
            b.open(QIODevice::WriteOnly);
            QPdfWriter pw(&b);
            pw.setPageSize(QPageSize(QPageSize::A4));
            pw.setPageMargins({});
            pw.setResolution(72);
            QPainter p(&pw);
            auto write = [&](double y, const QString& s, int px, bool bold = false, QColor c = QColor(40, 40, 45), double h = 60) {
                QFont f("Georgia");
                f.setPixelSize(px);
                f.setBold(bold);
                p.setFont(f);
                p.setPen(c);
                p.drawText(QRectF(64, y, 467, h), Qt::TextWordWrap, s);
            };
            const char* heads[] = {"A garden for the school yard", "What it costs", "When it is built", "Who helps"};
            for (int i = 0; i < 4; ++i) {
                if (i) pw.newPage();
                write(64, heads[i], 26, true, QColor(20, 70, 60));
                write(112, "The yard between the two buildings is empty for most of the year. With raised beds, a pond and a row of fruit trees it becomes a place to learn in, to rest, and to grow what the kitchen needs.", 12);
                write(176, "Forty families have said that they will help. The town gives the soil and half of the wood; the rest is paid from the summer fair. Nothing has to be taken from the budget for books.", 12);
                write(244, i == 1 ? "Costs by part" : "Hours of work by month", 15, true, QColor(20, 70, 60));
                const int v[] = {42, 71, 96, 58, 33, 20};
                const char* m[] = {"Mar", "Apr", "May", "Jun", "Jul", "Aug"};
                for (int k = 0; k < 6; ++k) {
                    p.fillRect(QRectF(80 + k * 72, 410 - v[k] * 1.3, 44, v[k] * 1.3), QColor(60, 140 + k * 8, 120));
                    QFont f("Segoe UI");
                    f.setPixelSize(10);
                    p.setFont(f);
                    p.setPen(QColor(90, 90, 95));
                    p.drawText(QRectF(80 + k * 72, 414, 44, 16), Qt::AlignCenter, m[k]);
                    p.drawText(QRectF(80 + k * 72, 394 - v[k] * 1.3, 44, 16), Qt::AlignCenter, QString::number(v[k]));
                }
                write(452, "Work begins in March with the beds along the south wall, where the sun is longest. The pond follows in May. By August the trees are planted, and the first lessons are held outside.", 12);
                write(516, "Please return this page, signed, before the end of the month.", 12);
            }
        }
        auto w = window();
        w->resize(1240, 760);
        w->openFiles({put("School garden.pdf", out)});
        PdfPage* p = pdfIn(*w);
        settle(p);
        View* v = p->view();
        auto mark = [&](const QString& what, Mark::Kind k, QColor c) {
            const auto pt = v->text(0, true);
            const auto f = pt->find(what, false, false);
            if (f.isEmpty()) return qWarning("not there: %s", qPrintable(what));
            Mark m;
            m.kind = k;
            m.color = c;
            m.lines = pt->quads(f[0].first, f[0].second);
            v->addMark(0, m, false);
        };
        mark("Forty families", Mark::Highlight, QColor(255, 224, 77));
        mark("half of the wood", Mark::Underline, QColor(46, 160, 67));
        mark("before the end of the month", Mark::Highlight, QColor(150, 220, 255));
        Mark m;
        m.kind = Mark::Ink;
        m.color = QColor(220, 40, 40);
        m.width = 2.4;
        QPolygonF ring;
        for (int k = 0; k <= 40; ++k) ring << QPointF(246 + std::cos(k * .165) * (38 + k * .08), 342 + std::sin(k * .165) * (64 + k * .1));
        m.lines = {ring};
        v->addMark(0, m, false);
        m = boxed(Mark::Arrow, {});
        m.color = QColor(220, 40, 40);
        m.width = 2.2;
        m.lines = {QPolygonF{{372, 288}, {296, 312}}};
        v->addMark(0, m, false);
        m = boxed(Mark::Text, QRectF(374, 268, 150, 40));
        m.color = QColor(200, 30, 30);
        m.font = "Segoe UI";
        m.size = 13;
        m.bold = true;
        m.text = "The busiest month:\nask the parents early";
        m.box.setHeight(textHeight(m, 150));
        v->addMark(0, m, false);
        m = boxed(Mark::Text, QRectF(360, 560, 150, 40));
        m.color = QColor(20, 40, 120);
        m.font = "Segoe Script";
        m.size = 24;
        m.text = "A. Example";
        m.box.setWidth(textWidth(m) + 4);
        m.box.setHeight(textHeight(m, m.box.width()));
        v->addMark(0, m, false);
        m = boxed(Mark::Text, QRectF(70, 560, 150, 40));
        m.color = QColor(30, 140, 60);
        m.font = "Arial";
        m.bold = true;
        m.frame = true;
        m.width = 2;
        m.align = 1;
        m.size = 20;
        m.text = "APPROVED";
        m.box.setHeight(textHeight(m, 150));
        m.angle = -6;
        v->addMark(0, m, true);
        m = boxed(Mark::Note, QRectF(536, 176, 20, 20));
        m.color = QColor(255, 209, 71);
        m.text = "The town has confirmed this by letter.";
        v->addMark(0, m, false);
        v->setFit(View::Fit::Page);
        QTest::qWait(900);
        shot(w.get(), "pdf-readme");
        v->setSaved();
    }

    void replaces() {
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto w = window();
        w->resize(1000, 900);
        const QString f = put("replace.pdf", sample(1));
        w->openFiles({f});
        PdfPage* p = pdfIn(*w);
        settle(p);
        View* v = p->view();
        QTRY_VERIFY(v->text(0));
        v->setTool(pdf::Tool::Select);
        // two words
        const auto pt = v->text(0);
        const auto hit = pt->find("quick brown", false, false)[0];
        const QRectF r = pt->quads(hit.first, hit.second)[0].boundingRect();
        pull(p, 0, {{r.left() + 1, r.center().y()}, {r.right() - 1, r.center().y()}});
        QCOMPARE(v->selectedText(), QString("quick brown"));
        v->replaceSelectedText();
        QPointer<QPlainTextEdit> ed = v->viewport()->findChild<QPlainTextEdit*>("pdfText");
        QVERIFY(ed);
        QCOMPARE(ed->toPlainText(), QString("quick brown"));
        ed->selectAll();
        QTest::keyClicks(ed, "slow grey");
        QTest::qWait(150);
        shot(w.get(), "pdf-replace1");
        QVERIFY2(ed, "somebody clicked");
        QTest::keyPress(ed, Qt::Key_Escape);
        const auto& ms = v->state().pages[0].marks;
        QCOMPARE(ms.size(), 2);
        QCOMPARE(ms[0].kind, Mark::Cover);
        QCOMPARE(ms[0].fill, QColor(Qt::white));
        QCOMPARE(ms[1].text, QString("slow grey"));
        QVERIFY(qAbs(ms[1].size - 12) < .5);
        v->select({});
        QTest::qWait(200);
        shot(w.get(), "pdf-replace2");
    }

    // FREEPAD_COST=1: what it takes; FREEPAD_PDFS: of those, else of one made here
    void costs() {
        if (!qEnvironmentVariableIsSet("FREEPAD_COST")) QSKIP("only when asked for");
        if (!QFileInfo::exists(pdfpages::helper)) QSKIP("no helper");
        auto mb = [](HANDLE h) {
            PROCESS_MEMORY_COUNTERS_EX c{};
            GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c), sizeof c);
            return c.PrivateUsage / 1048576.;
        };
        auto mine = [&] { return mb(GetCurrentProcess()); };
        auto cpu = [](HANDLE h) {
            FILETIME a, b, k, u;
            GetProcessTimes(h, &a, &b, &k, &u);
            auto n = [](const FILETIME& f) { return (quint64(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 10000.; };
            return n(k) + n(u);
        };
        QStringList files = qEnvironmentVariable("FREEPAD_PDFS").split(';', Qt::SkipEmptyParts);
        if (files.isEmpty()) files << put("cost.pdf", sample(300));
        auto w = window();
        w->resize(1300, 900);
        QTest::qWait(500);
        {
            const double c0 = cpu(GetCurrentProcess());
            QTest::qWait(3000);
            qInfo("doing nothing before: %.2f %%", (cpu(GetCurrentProcess()) - c0) / 30);
        }
        for (const QString& f : files) {
            const double start = mine();
            QElapsedTimer t;
            t.start();
            w->openFiles({f});
            const qint64 opened = t.elapsed();
            PdfPage* p = pdfIn(*w);
            if (!p) continue;
            View* v = p->view();
            while (v->baseOf(0).isNull() && t.elapsed() < 10000) QTest::qWait(2);
            const qint64 first = t.elapsed();
            QTest::qWait(1500);
            HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, DWORD(v->renderer()->processId()));
            const double there = mine() - start, helper = h ? mb(h) : 0;
            qInfo("%s: %d pages, %.1f MB. Open %lld ms, first page %lld ms. Freepad +%.1f MB, helper %.1f MB", qPrintable(QFileInfo(f).fileName()), v->pageCount(), QFileInfo(f).size() / 1e6, opened, first, there, helper);
            // through it
            double c0 = cpu(GetCurrentProcess()), h0 = h ? cpu(h) : 0;
            t.restart();
            for (int i = 0; i < qMin(60, v->pageCount()); ++i) {
                v->goTo(i, -1, false);
                QTest::qWait(60);
            }
            const double took = double(t.elapsed());
            QTest::qWait(800);
            qInfo("  60 pages scrolled: %.0f %% of one core here, %.0f %% in the helper; then +%.1f MB, helper %.1f MB", (cpu(GetCurrentProcess()) - c0) / took * 100, h ? (cpu(h) - h0) / took * 100 : 0, mine() - start, h ? mb(h) : 0);
            // finding
            t.restart();
            v->find("the", false, true);
            while (v->searching() && t.elapsed() < 30000) QTest::qWait(5);
            qInfo("  found %lld times in %lld ms, +%.1f MB", v->hits().size(), t.elapsed(), mine() - start);
            v->find({}, false, false);
            // drawing: a hundred strokes
            t.restart();
            c0 = cpu(GetCurrentProcess());
            v->goTo(0);
            for (int k = 0; k < 100; ++k) {
                Mark m = ink();
                moveBy(&m, QPointF(k % 10 * 20, k / 10 * 20));
                v->addMark(0, m, false);
                QCoreApplication::processEvents();
            }
            qInfo("  100 strokes: %lld ms", t.elapsed());
            t.restart();
            const QString to = dataDir->filePath("saved.pdf");
            const QString e = p->writeTo(to, {});
            qInfo("  saved in %lld ms%s", t.elapsed(), qPrintable(e));
            // doing nothing
            QTest::qWait(1500);
            c0 = cpu(GetCurrentProcess());
            h0 = h ? cpu(h) : 0;
            QTest::qWait(3000);
            qInfo("  doing nothing: %.2f %% here, %.2f %% in the helper", (cpu(GetCurrentProcess()) - c0) / 30, h ? (cpu(h) - h0) / 30 : 0);
            QTest::qWait(19000);
            qInfo("  after 20 s the helper is %s; Freepad +%.1f MB", v->renderer()->working() ? "still there" : "gone", mine() - start);
            if (h) CloseHandle(h);
            p->view()->setSaved();
            w->closePage(p);
            QTest::qWait(1500);
            qInfo("  closed: +%.1f MB", mine() - start);
        }
    }

    // FREEPAD_PDFS=<files, parted by ;>: those are read, changed, and written to FREEPAD_PDFOUT
    void real() {
        const auto files = qEnvironmentVariable("FREEPAD_PDFS").split(';', Qt::SkipEmptyParts);
        if (files.isEmpty()) QSKIP("no files given");
        const QString out = qEnvironmentVariable("FREEPAD_PDFOUT");
        int n = 0;
        for (const QString& f : files) {
            QElapsedTimer t;
            t.start();
            File::Error err;
            auto d = Doc::open(f, qEnvironmentVariable("FREEPAD_PDFPW"), &err);
            if (!d) {
                qInfo("%s: not opened (%d)", qPrintable(f), err);
                continue;
            }
            const qint64 open = t.restart();
            qsizetype letters = 0, odd = 0;
            int others = 0, links = 0;
            for (int p = 0; p < d->first.pages.size(); ++p) {
                const PageText pt = textOfPage(d->file(), d->sources[0]->sheets[p]);
                letters += pt.text.size();
                for (QChar c : pt.text) odd += c == QChar(0xfffd) || (c.unicode() >= 0xe000 && c.unicode() < 0xf900);
                others += int(d->others(0, p).size());
                links += int(d->links(0, p).size());
            }
            const qint64 read = t.restart();
            State s = d->first;
            for (const Mark& m : every()) s.pages[0].marks << m;
            QDir().mkpath(out);
            const QString base = out + "/" + QString::number(n++);
            auto save = [&](const QString& name, const State& st, const Options& o) {
                QFile x(base + name);
                QString e;
                if (!x.open(QIODevice::WriteOnly) || !d->write(st, &x, o, &e)) qWarning("%s", qPrintable(e));
                return x.size();
            };
            save("-added.pdf", s, {});
            const qint64 add = t.restart();
            Options w;
            w.whole = true;
            const qint64 big = save("-whole.pdf", s, w);
            const qint64 whole = t.restart();
            State r = d->first;
            if (r.pages.size() > 2) {
                r.pages.move(0, 2);
                r.pages.removeAt(1);
            }
            save("-pages.pdf", r, {});
            Options fl;
            fl.flatten = true;
            save("-flat.pdf", s, fl);
            Options sm;
            sm.picturesTo = 100;
            const qint64 small = save("-small.pdf", d->first, sm);
            qInfo("%s: %lld pages, %.1f MB, opened %lld ms, read %lld ms (%lld letters, %lld odd), added %lld ms, anew %lld ms, %d notes, %d links, %lld headings, %lld fields; anew %.1f MB, smaller %.1f MB", qPrintable(QFileInfo(f).fileName()), d->first.pages.size(),
                  QFileInfo(f).size() / 1e6, open, read, letters, odd, add, whole, others, links, d->first.outline.size(), d->fields.size(), big / 1e6, small / 1e6);
            qInfo().noquote() << text(d, qMin<int>(2, int(d->first.pages.size()) - 1)).left(300);
        }
    }
};

QTEST_MAIN(Pdf)
#include "pdf.moc"
