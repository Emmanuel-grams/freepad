// Mathematics: the engine, finding problems in what is written, and how the answers are shown.
#include "common.h"
#include "crash.h"

#include <QClipboard>
#include <QMenu>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QSpinBox>
#include <QTcpServer>
#include <QTcpSocket>
#include <QWheelEvent>

#include "access.h"
#include "appcore.h"
#include "board/boardmath.h"
#include "i18n.h"
#include "math/algebra.h"
#include "math/calculus.h"
#include "math/engine.h"
#include "math/mathcard.h"
#include "math/mathview.h"
#include "math/notemath.h"
#include "math/plotview.h"
#include "math/reader.h"
#include "math/formulamodel.h"
#include "math/mathnet.h"
#include "math/screenbox.h"
#include "math/winwords.h"
#include "spell.h"

#include <psapi.h>

using namespace cas;

namespace {
bool ready(TextPage* p) {
    return QTest::qWaitFor([&] { return !p->math()->working(); }, 8000);
}
void write(TextPage* p, const QString& s) {
    p->editor()->setPlainText(s);
    QVERIFY(ready(p));
}
// Pop-ups close when another program comes to the front, which the PC's user may cause at any time. Here they stay,
// unless the test itself closes them.
int closing = 0;
struct Stay : QObject {
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() != QEvent::Close || closing || qApp->applicationState() == Qt::ApplicationActive || !(qobject_cast<MathCard*>(o) || qobject_cast<Palette*>(o))) return false;
        e->ignore();
        return true;
    }
};
#define CLOSING(what)     do {         ++closing;         what;         --closing;     } while (false)
MathCard* answered(MathCard* c) {
    if (c && !QTest::qWaitFor([&] { return c->isVisible() && !c->working(); }, 8000)) qWarning("no answer");
    return c;
}
QString ask(const QString& s, Options o = {}) {
    Engine e;
    e.options = o;
    const Answer a = e.answer(s);
    return a.ok ? a.text : "ERR " + a.error;
}
QString shown(const QStringList& lines, int line, bool everything = true, Options o = {}) {
    for (auto& a : answers(lines, o, everything))
        if (a.line == line) return a.shown;
    return {};
}
// other programs may hold it for a moment
bool clip(const QString& s) {
    if (QTest::qWaitFor([&] { return QGuiApplication::clipboard()->text() == s; }, 1500)) return true;
    // or for longer: then nothing can be said about it
    if (OpenClipboard(nullptr)) {
        CloseClipboard();
        return false;
    }
    qWarning("another program holds the clipboard");
    return true;
}
QPushButton* button(QWidget* w, const QString& text) {
    for (auto* b : w->findChildren<QPushButton*>())
        if (b->text() == text) return b;
    return nullptr;
}
QAction* moreAction(MathCard* c, const QString& text) {
    QMenu* m = c->findChild<QMenu*>();
    emit m->aboutToShow();
    for (auto* a : m->actions())
        if (a->text() == text) return a;
    return nullptr;
}
void finished(TextPage* p) { p->editor()->document()->setModified(false); }
}  // namespace

class MathTests : public QObject {
    Q_OBJECT
private slots:
    void init() { freshData(); }
    void cleanup() { i18n::set("en"); }
    void cleanupTestCase() { delete dataDir; }

    // ------------------------------------------------------------ the engine
    void problems_data() {
        QTest::addColumn<QString>("problem");
        QTest::addColumn<QString>("answer");
        const std::pair<const char*, const char*> l[] = {
            // numbers, exactly
            {"2+2", "4"}, {"1/3 + 1/4", "7/12 ≈ 0.5833333333"}, {"0.1+0.2", "0.3"}, {"2^100", "1267650600228229401496703205376"}, {"sqrt(8)", "2√2 ≈ 2.8284271247"},
            {"√2 * √8", "4"}, {"(1+√2)^2", "3 + 2√2 ≈ 5.8284271247"}, {"3 + 4 * 2 / (1 - 5)^2", "3.5"}, {"-2^2", "−4"}, {"2^3^2", "512"}, {"5!", "120"}, {"10 % 3", "1"}, {"17 mod 5", "2"},
            {"1,000 + 2,500", "3500"}, {"2½ + 1¼", "3.75"}, {"0xff + 1", "256"}, {"255 in hex", "0xff"}, {"i^2", "−1"}, {"(2+3i)*(1-i)", "5 + i"}, {"gcd(84, 126)", "42"}, {"lcm(4, 6)", "12"},
            {"7 choose 2", "21"}, {"square root of 144", "12"}, {"log(1000)", "3"}, {"log_2(8)", "3"}, {"ln(e^5)", "5"}, {"sin(30°)", "0.5"}, {"cos(pi/3)", "0.5"}, {"|3 - 8|", "5"}, {"median(3, 1, 2)", "2"}, {"mean of 3, 4, 8", "5"},
            // percent
            {"15% of 240", "36"}, {"80 + 15%", "92"}, {"200 - 25%", "150"}, {"20% off 80", "64"}, {"30 is what % of 120", "25 %"}, {"% change from 80 to 100", "25 %"},
            // units
            {"5 ft 3 in in cm", "160.02 cm"}, {"20 °C in °F", "68 °F"}, {"60 mph * 2.5 h", "150 mi"}, {"180 km / 2.5 h", "72 km/h"}, {"3 kg * 9.81 m/s^2", "29.43 N"}, {"1 GB / 100 Mbps", "80 s"}, {"5 kg in g", "5000 g"},
            // equations
            {"2x + 5 = 17", "x = 6"}, {"x^2 - 5x + 6 = 0", "x = 2 or x = 3"}, {"x^2 = 2", "x = −√2 or x = √2"}, {"x^3 - 6x^2 + 11x - 6 = 0", "x = 1 or x = 2 or x = 3"}, {"ln(x) = 3", "x = e³ ≈ 20.0855369232"},
            {"sqrt(x+1) = 4", "x = 15"}, {"|x-3| = 5", "x = −2 or x = 8"}, {"e^(2x) - 3e^x + 2 = 0", "x = 0 or x = ln(2)"}, {"x^5 - x - 1 = 0", "x ≈ 1.1673039783"}, {"sin(x) = 1/2", "x = π/6 + k·2π or x = 5π/6 + k·2π"},
            {"x + y = 10; x - y = 4", "x = 7, y = 3"}, {"x + y + z = 6, 2y + 5z = -4, 2x + 5y - z = 27", "x = 5, y = 3, z = −2"}, {"x/(x-1) = 1/(x-1)", "no solution"},
            // inequalities
            {"x^2 - 4 > 0", "x < −2 or x > 2"}, {"(x-1)/(x+2) <= 0", "−2 < x ≤ 1"}, {"1/x < 2", "x < 0 or x > 1/2"}, {"|x - 1| < 3", "−2 < x < 4"}, {"x^2 + 1 < 0", "no solution"},
            // calculus
            {"derivative of x^3 sin(x)", "x²(x cos(x) + 3sin(x))"}, {"d/dx ln(x^2+1)", "2x/(x² + 1)"}, {"differentiate x^x", "x^x·(ln(x) + 1)"}, {"∫ x^2 dx", "x³/3 + C"}, {"integrate x^2 e^x", "e^x·(x² − 2x + 2) + C"},
            {"∫_0^1 x^2 dx", "1/3 ≈ 0.3333333333"}, {"integrate x^4 e^(-x)", "e^(−x)(−x⁴ − 4x³ − 12x² − 24x − 24) + C"}, {"integrate e^x sin(x)^2", "e^x·(5 − 2sin(2x) − cos(2x))/10 + C"}, {"integrate 1/x from 1 to e", "1"}, {"integrate e^(-x^2) from -inf to inf", "√π ≈ 1.7724538509"}, {"limit of sin(x)/x as x -> 0", "1"}, {"limit of (1+1/x)^x as x -> inf", "e ≈ 2.7182818285"},
            {"taylor sin(x) at 0 order 7", "x − x³/6 + x⁵/120 − x⁷/5040"}, {"sum of k^2 from k=1 to 10", "385"},
            // rewriting
            {"simplify (x^2-1)/(x-1)", "x + 1"}, {"factor x^4 - 16", "(x − 2)(x + 2)(x² + 4)"}, {"factor 360", "2³ · 3² · 5"}, {"expand (a+b)^3", "a³ + 3a²b + 3a·b² + b³"}, {"sin^2(x) + cos^2(x)", "1"},
            // LaTeX
            {"\\frac{3}{4} + \\frac{1}{2}", "1.25"}, {"\\int_0^{\\pi} \\sin(x) dx", "2"}, {"x^{2} = 9", "x = −3 or x = 3"}, {"x\\sqrt{2} - 2 = 0", "x = √2 ≈ 1.4142135624"},
            // what can't be done says so
            {"1/0", "ERR Division by zero"}, {"5 m + 3 kg", "ERR These measures don't go together"}};
        for (auto& [p, a] : l) QTest::newRow(p) << QString::fromUtf8(p) << QString::fromUtf8(a);
    }
    void problems() {
        QFETCH(QString, problem);
        QFETCH(QString, answer);
        QCOMPARE(ask(problem), answer);
    }

    void steps() {
        Engine e;
        Answer a = e.answer("x^2 - 5x + 6 = 0");
        QVERIFY(a.ok);
        QCOMPARE(a.kind, QString("solve"));
        QVERIFY(a.steps.size() >= 2);
        QCOMPARE(a.steps[0].text, QString("The equation"));
        QVERIFY(!a.curves.isEmpty());
        a = e.answer("integrate x e^x");
        QStringList texts;
        for (auto& s : a.steps) texts << s.text;
        QVERIFY2(texts.first().startsWith("Integrated by parts"), qPrintable(texts.join('|')));
        QVERIFY(texts.contains("That gives"));
        a = e.answer("derivative of sin(x^2)");
        QVERIFY(!a.steps.isEmpty());
        QCOMPARE(a.text, QString("2x cos(x²)"));
    }

    void names() {
        Engine e;
        QVERIFY(e.answer("a = 12").ok);
        QVERIFY(e.answer("f(x) = x^2 + a").ok);
        QCOMPARE(e.answer("f(3)").text, QString("21"));
        QCOMPARE(e.answer("a / 8").text, QString("1.5"));
    }

    void settings() {
        Options o;
        o.degrees = true;
        QCOMPARE(ask("sin(30)", o), QString("0.5"));
        QVERIFY(ask("sin(30)").contains("−0.988"));
        o = {};
        o.digits = 3;
        QCOMPARE(ask("2/3 + 0.0", o).section(' ', -1), QString("0.667"));
        o = {};
        o.decimalComma = true;
        QCOMPARE(ask("3,5 * 2", o), QString("7"));
        QCOMPARE(ask("7 / 2", o), QString("3,5"));
        QCOMPARE(ask("mean(1,5; 2,5)", o), QString("2"));
    }

    // whatever is written: it ends, quickly, and doesn't fall over
    void anything() {
        const QString bits[] = {"x", "y", "2", "3.5", "+", "-", "*", "/", "^", "(", ")", "=", "<", ">", "sin", "cos", "ln", "sqrt", "∫", "dx", " ", ",", ";", "|", "!", "%", "°", "π", "e", "i", "√", "²", "½", "d/dx", "lim", "->", "from", "to",
                                "sum", "factor", "solve", "plot", "5 m", "kg", "€", "$", "\\frac", "{", "}", "_", "0", "inf", "1e9", ".", "in", "of", "total", "and"};
        QRandomGenerator r(7);
        QElapsedTimer all;
        all.start();
        qint64 worst = 0;
        QString slow;
        QStringList lines;
        for (int n = 0; n < 3000; ++n) {
            QString s;
            const int parts = 1 + r.bounded(12);
            for (int i = 0; i < parts; ++i) s += bits[r.bounded(int(std::size(bits)))] + (r.bounded(3) ? "" : " ");
            QElapsedTimer t;
            t.start();
            Engine e;
            e.budget = 400'000;
            const Answer a = e.answer(s);
            if (a.ok) {
                plain(a.problem);
                latex(a.problem);
                for (auto& x : a.results) {
                    plain(x.math);
                    latex(x.math);
                    mathtype::layout(x.math, 20, Qt::black);
                }
            }
            if (t.elapsed() > worst) {
                worst = t.elapsed();
                slow = s;
            }
            lines << s;
        }
        qInfo("3000 in %lld ms, the slowest %lld ms: %s", all.elapsed(), worst, qPrintable(slow));
        QVERIFY(worst < 3000);
        QElapsedTimer t;
        t.start();
        answers(lines, {}, true);
        qInfo("as one note: %lld ms", t.elapsed());
        // nested deeply
        Engine().answer(QString(1500, '(') + "1" + QString(1500, ')'));
        Engine().answer(QString(3000, '-') + "1");
        Engine().answer("2" + QString("^2").repeated(1500));
        Engine().answer("x" + QString("/x").repeated(1800));
        Engine().answer("1" + QString("%").repeated(3000));
        Engine().answer("x" + QString("!").repeated(3000));
        Engine().answer(QString::fromUtf8("±1").repeated(1500));
        Engine().answer(QString("sin(").repeated(900) + "x");
        Engine().answer(QString("1+").repeated(1900) + "1");
        Engine().answer("99999999999!");
        Engine().answer("9^9^9^9");
        Engine().answer("x^100000 = 1");
        Engine().answer("expand (x+y+z)^400");
        Engine().answer("factor 1000000000000000000000000000057");
    }

    // ------------------------------------------------------------ finding it
    void finding_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("answer");
        const std::pair<const char*, const char*> l[] = {
            {"12.5 % of 80 =", "10"}, {"Rent: 3*450 + 20 =", "1370"}, {"- [ ] 3 * 4 =", "12"}, {"12 € + 8 € =", "20 €"}, {"$20 + $35.50 =", "$55.50"}, {"x^2 - 5x + 6 = 0", "x = 2 or x = 3"}, {"1) x^2 - 5x + 6 = 0", "x = 2 or x = 3"},
            {"a) 3x - 7 = 2", "x = 3"}, {"What is 15% of 240?", "36"}, {"Solve 2x + 5 = 17", "x = 6"}, {"$\\frac{1}{2} + \\frac{1}{3}$", "5/6 ≈ 0.8333333333"}, {"100 km/h in m/s", "≈ 27.7777777778 m/s"}, {"Integrate x^2 from 0 to 3", "9"},
            // none of these asks for anything
            {"Meeting on 12/05/2024 at 14:30", ""}, {"Call 555-1234 or +49 30 123456", ""}, {"Room 3-5, floor 2", ""}, {"version 3.2.0", ""}, {"2024-11-30", ""}, {"I have 3 apples and 4 pears.", ""}, {"what is love?", ""}, {"solve the problem", ""},
            {"C++ is a language", ""}, {"if x > 3 then stop", ""}, {"Pages 10-20", ""}, {"e-mail: x@y.com", ""}, {"50/50", ""}, {"a = b", ""}, {"https://example.com/a?b=1+2", ""}, {"3 + 4 = 7", ""}, {"The price = 80", ""}};
        for (auto& [p, a] : l) QTest::newRow(p) << QString::fromUtf8(p) << QString::fromUtf8(a);
    }
    void finding() {
        QFETCH(QString, line);
        QFETCH(QString, answer);
        QCOMPARE(shown({line}, 0), answer);
    }

    void wholeNotes() {
        const QStringList l = {"Milk 3.50", "Bread 2.80", "Apples 4.20", "total =", "", "x + y = 10", "x - y = 4", "", "price = 80", "tax = 19%", "price * (1 + tax) =", "", "Hotel 4 * 89.50 =", "Train 2 * 34.20 =", "total ="};
        QCOMPARE(shown(l, 3), QString("10.50"));
        QCOMPARE(shown(l, 5), QString());
        QCOMPARE(shown(l, 6), QString("x = 7, y = 3"));
        QCOMPARE(shown(l, 10), QString("95.2"));
        QCOMPARE(shown(l, 14), QString("426.40"));
        // only what asks
        QCOMPARE(shown({"x^2 = 9", "2 + 3 ="}, 0, false), QString());
        QCOMPARE(shown({"x^2 = 9", "2 + 3 ="}, 1, false), QString("5"));
        // names after the note
        Names n;
        answers({"a = 5", "b = a + 1"}, {}, false, {}, &n);
        QVERIFY(n.known("a") && n.known("b"));
        // given up at once
        int asked = 0;
        answers(QStringList(1000, "1 + 1 ="), {}, true, [&] { return ++asked > 10; });
        QVERIFY(asked < 20);
    }

    void longNotes() {
        QStringList l;
        for (int i = 0; i < 4000; ++i) l << (i % 10 == 0 ? QString("%1 * 1.19 =").arg(i) : QString("Line %1 of a long note, with words and a number or two: %2.").arg(i).arg(i * 7));
        QElapsedTimer t;
        t.start();
        const auto r = answers(l, {}, true);
        qInfo("4000 lines: %lld ms, %d answers", t.elapsed(), int(r.size()));
        QCOMPARE(r.size(), 400);
        QVERIFY(t.elapsed() < 4000);
    }

    // ------------------------------------------------------------ set in type
    void typeset() {
        Engine e;
        for (const QString s : {"x^2 - 5x + 6 = 0", "(x-1)/(x+2) <= 0", "∫_0^1 sqrt(x^2+1) dx", "sum of 1/k^2 from k=1 to inf", "limit of sin(x)/x as x -> 0", "d/dx sin(x)^2", "x + y = 10; x - y = 4", "10 choose 3", "|x - 3| = 5", "cbrt(27) + 2½", "log_2(8)", "5 km in mi"}) {
            const Answer a = e.answer(s);
            QVERIFY2(a.problem, qPrintable(s));
            const auto b = mathtype::layout(a.problem, 20, Qt::black);
            QVERIFY2(b.w > 10 && b.height() > 12, qPrintable(s));
            // nothing of it is outside its box
            const int pad = 24;
            QImage img(int(b.w) + 2 * pad, int(b.height()) + 2 * pad, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::white);
            {
                QPainter p(&img);
                p.setRenderHint(QPainter::Antialiasing);
                b.draw(p, QPointF(pad, pad + b.up));
            }
            int out = 0, in = 0;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x) {
                    if (qGray(img.pixel(x, y)) > 128) continue;
                    const bool inside = x >= pad - 3 && x <= pad + b.w + 3 && y >= pad - 3 && y <= pad + b.height() + 3;
                    ++(inside ? in : out);
                }
            QVERIFY2(in > 20 && out == 0, qPrintable(QString("%1: %2 inside, %3 outside").arg(s).arg(in).arg(out)));
        }
        // smaller, or below each other, where there isn't room
        MathView v;
        v.setMath(e.answer("x^4 - 5x^2 + 4 = 0").results.first().math, 24);
        QVERIFY(v.heightForWidth(120) > v.heightForWidth(600));
        v.setMath(fromEx(expand(toEx(parse("(x+y+1)^9", {}, {}).tree, {}, {}))), 24);
        v.resize(200, v.heightForWidth(200));
        v.grab();
        QVERIFY(v.height() > 60);
    }

    void graphs() {
        Engine e;
        Answer a = e.answer("plot x^3 - 3x");
        QVERIFY(a.ok);
        PlotView v;
        v.resize(400, 220);
        v.setCurves(a.curves, a.from, a.to);
        QStringList what;
        QVector<double> zeros;
        for (auto& m : v.marks()) {
            what << m.what;
            if (m.what == "Zero") zeros << m.x;
        }
        QCOMPARE(zeros.size(), 3);
        QVERIFY(qAbs(zeros[0] + std::sqrt(3.0)) < 1e-6);
        QVERIFY(qAbs(zeros[2] - std::sqrt(3.0)) < 1e-6);
        QVERIFY(what.contains("Highest point") && what.contains("Lowest point"));
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        const QImage first = v.grab().toImage();
        const QRectF was = v.range();
        QWheelEvent in(QPointF(200, 110), v.mapToGlobal(QPointF(200, 110)), {}, QPoint(0, 240), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&v, &in);
        QVERIFY(v.range().width() < was.width());
        QTest::mousePress(&v, Qt::LeftButton, {}, QPoint(200, 110));
        QMouseEvent mv(QEvent::MouseMove, QPointF(240, 110), v.mapToGlobal(QPointF(240, 110)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        const double x0 = v.range().left();
        QApplication::sendEvent(&v, &mv);
        QTest::mouseRelease(&v, Qt::LeftButton, {}, QPoint(240, 110));
        QVERIFY(v.range().left() < x0);
        QVERIFY(diff(first, v.grab().toImage()) > 20);
        QTest::mouseDClick(&v, Qt::LeftButton, {}, QPoint(200, 110));
        QCOMPARE(v.range(), was);
        // where two meet
        a = e.answer("plot x^2 and x + 2");
        QVERIFY(a.ok);
        QCOMPARE(a.curves.size(), 2);
        v.setCurves(a.curves);
        QCOMPARE(v.marks().size(), 2);
        // what can't be drawn everywhere
        for (const QString s : {"plot 1/x", "plot tan(x)", "plot ln(x)", "plot sqrt(x-3)", "plot e^(x^2)", "plot 5", "plot x^x", "plot floor(x)", "plot 1/(x^2-1)"}) {
            a = e.answer(s);
            QVERIFY2(a.ok, qPrintable(s));
            v.setCurves(a.curves, a.from, a.to);
            v.grab();
            QVERIFY(std::isfinite(v.range().height()) && v.range().height() != 0);
        }
        QVERIFY(!v.picture(QSize(300, 200), 2).isNull());
        QCOMPARE(v.picture(QSize(300, 200), 2).size(), QSize(600, 400));
    }

    // ------------------------------------------------------------ in notes
    void inNotes() {
        auto w = window();
        TextPage* p = note(*w);
        Editor* e = p->editor();
        write(p, "12.5 % of 80 =\nx^2 - 5x + 6 = 0\nnothing here\n");
        QCOMPARE(e->math().size(), 2);
        QCOMPARE(e->math()[0].text, QString("10"));
        QCOMPARE(e->math()[0].fill, QString("10"));
        QVERIFY(e->math()[0].asks);
        QCOMPARE(e->math()[1].text, QString("x = 2 or x = 3"));
        QVERIFY(!e->math()[1].asks);
        // it is there to be seen
        const QRectF r = e->mathRect(1);
        QVERIFY(r.width() > 40 && r.left() > 80);
        const QImage with = e->grab().toImage();
        e->setMath({});
        QVERIFY(diff(with, e->grab().toImage()) > 40);
        p->math()->refresh();
        QVERIFY(ready(p));
        // typing: the answer follows
        QTextCursor c(e->document()->findBlockByNumber(2));
        c.movePosition(QTextCursor::EndOfBlock);
        e->setTextCursor(c);
        QTest::keyClick(e, Qt::Key_Return);
        QTest::keyClicks(e, "3 * 14 =");
        QVERIFY(ready(p));
        QCOMPARE(e->math().value(3).text, QString("42"));
        // Tab writes it
        QTest::keyClick(e, Qt::Key_Tab);
        QCOMPARE(e->document()->findBlockByNumber(3).text(), QString("3 * 14 = 42"));
        QVERIFY(ready(p));
        QVERIFY(!e->math().contains(3));
        e->undo();
        QCOMPARE(e->document()->findBlockByNumber(3).text(), QString("3 * 14 ="));
        QVERIFY(ready(p));
        // in the middle of a line it is only a tab
        c = QTextCursor(e->document()->findBlockByNumber(3));
        c.setPosition(c.position() + 2);
        e->setTextCursor(c);
        QTest::keyClick(e, Qt::Key_Tab);
        QVERIFY(e->document()->findBlockByNumber(3).text().startsWith("3 ") && !e->document()->findBlockByNumber(3).text().contains("42"));
        finished(p);
    }

    void linesMove() {
        auto w = window();
        TextPage* p = note(*w);
        Editor* e = p->editor();
        write(p, "a\n2 + 3 =\n4 + 5 =");
        QCOMPARE(e->math().value(1).text, QString("5"));
        // a line comes above: until they are worked out again, they have moved along
        QTextCursor c(e->document());
        e->setTextCursor(c);
        QTest::keyClick(e, Qt::Key_Return);
        QCOMPARE(e->math().value(2).text, QString("5"));
        QCOMPARE(e->math().value(3).text, QString("9"));
        QVERIFY(ready(p));
        QCOMPARE(e->math().value(2).text, QString("5"));
        // an answer that isn't right any more isn't written
        c = QTextCursor(e->document()->findBlockByNumber(2));
        c.movePosition(QTextCursor::EndOfBlock);
        e->setTextCursor(c);
        QTest::keyClick(e, Qt::Key_Backspace);
        QTest::keyClicks(e, "0 =");
        QTest::keyClick(e, Qt::Key_Tab);
        QVERIFY(!e->document()->findBlockByNumber(2).text().contains("= 5"));
        finished(p);
    }

    void where() {
        auto w = window();
        TextPage* p = note(*w);
        Editor* e = p->editor();
        const QString s = "```\n2 + 3 =\n```\n4 + 5 =\nx^2 = 9\n";
        p->setLanguage("Markdown", true);
        write(p, s);
        QVERIFY(!e->math().contains(1));
        QCOMPARE(e->math().value(3).text, QString("9"));
        // code is code
        p->setLanguage("Python", true);
        QVERIFY(ready(p));
        QVERIFY(e->math().isEmpty());
        p->setLanguage("", true);
        QVERIFY(ready(p));
        QCOMPARE(e->math().size(), 3);
        // as it is set
        Editor::look.math = 1;
        w->refreshMath();
        QVERIFY(ready(p));
        QCOMPARE(e->math().size(), 2);
        Editor::look.math = 0;
        w->refreshMath();
        QVERIFY(e->math().isEmpty());
        e->insertPlainText("7 * 6 =");
        QVERIFY(ready(p));
        QVERIFY(e->math().isEmpty());
        Editor::look.math = 2;
        Editor::look.mathDegrees = true;
        Editor::look.mathDigits = 3;
        write(p, "sin(30) =\n2/3 =");
        QCOMPARE(e->math().value(0).text, QString("0.5"));
        QCOMPARE(e->math().value(1).text, QString("0.667"));
        // not in what can't be written
        e->setReadOnly(true);
        QVERIFY(ready(p));
        QVERIFY(e->math().isEmpty());
        e->setReadOnly(false);
        QVERIFY(ready(p));
        QCOMPARE(e->math().size(), 2);
        finished(p);
    }

    void narrow() {
        auto w = window();
        w->resize(420, 400);
        TextPage* p = note(*w);
        write(p, "A line that is quite long and ends with 12.5 % of 80 =\nx^4 - 5x^2 + 4 = 0 is an equation\nx^4 - 5x^2 + 4 = 0");
        Editor* e = p->editor();
        for (int i = 0; i < 3; ++i) {
            if (!e->math().contains(i)) continue;
            const QRectF r = e->mathRect(i);
            QVERIFY2(r.right() <= e->viewport()->width() && r.left() >= 0 && r.width() >= 8, qPrintable(QString("%1 %2 %3").arg(i).arg(r.left()).arg(r.right())));
        }
        QVERIFY(e->math().contains(2));
        e->grab();
        finished(p);
    }

    void spelling() {
        if (!spell::available()) QSKIP("no dictionary");
        auto w = window();
        TextPage* p = note(*w);
        Editor* e = p->editor();
        write(p, "wrrong wordd\n∫ x·e^xq dx =\n");
        e->refreshMarks();
        QVERIFY(QTest::qWaitFor([&] { return !e->extraSelections().isEmpty(); }, 2000));
        QTest::qWait(400);
        for (auto& s : e->extraSelections())
            if (s.format.underlineStyle() == QTextCharFormat::WaveUnderline && e->math().contains(s.cursor.blockNumber())) QFAIL("a formula is marked as misspelt");
        finished(p);
    }

    // it goes on while the window is being used, and ends when its page does
    void besideTheWindow() {
        auto w = window();
        TextPage* p = note(*w);
        QStringList l;
        for (int i = 0; i < 1500; ++i) l << QString("integrate x^%1 sin(x) e^x =").arg(i % 7 + 1);
        QElapsedTimer t;
        t.start();
        p->editor()->setPlainText(l.join('\n'));
        QTest::qWait(150);
        for (int i = 0; i < 20; ++i) {
            p->editor()->insertPlainText("x");
            QTest::qWait(5);
        }
        QVERIFY(p->math()->working());
        // closed in the middle of it
        finished(p);
        w.reset();
        QTest::qWait(100);
        QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
        QCoreApplication::processEvents();
    }

    // ------------------------------------------------------------ the card
    void card() {
        auto w = window();
        TextPage* p = note(*w);
        Editor* e = p->editor();
        write(p, "x^2 - 5x + 6 = 0\n12.5 % of 80 =\n");
        // a click on the answer
        const QPoint at = e->mathRect(0).center().toPoint();
        QTest::mouseMove(e->viewport(), at);
        QMouseEvent mv(QEvent::MouseMove, QPointF(at), e->viewport()->mapToGlobal(QPointF(at)), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(e->viewport(), &mv);
        QCOMPARE(e->viewport()->cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(e->viewport(), Qt::LeftButton, {}, at);
        QPointer<MathCard> c;
        for (auto* x : QApplication::topLevelWidgets())
            if (auto* k = qobject_cast<MathCard*>(x); k && k->isVisible()) c = k;
        QVERIFY(c);
        QCOMPARE(c->answer().text, QString("x = 2 or x = 3"));
        QCOMPARE(c->field()->text(), QString("x^2 - 5x + 6 = 0"));
        QVERIFY(c->plot());
        QCOMPARE(c->plot()->marks().size(), 3);
        // the steps
        const int h = c->height();
        c->showSteps(false);
        const int closed = c->height();
        c->showSteps(true);
        QVERIFY(c->height() > closed || c->findChild<QScrollArea*>()->verticalScrollBar()->maximum() > 0);
        Q_UNUSED(h);
        QVERIFY(c->copySteps().contains("The equation"));
        // another problem in the same card
        c->field()->selectAll();
        QTest::keyClicks(c->field(), "x^2 = 49");
        QVERIFY(QTest::qWaitFor([&] { return !c->working(); }, 4000));
        QCOMPARE(c->answer().text, QString("x = −7 or x = 7"));
        c->field()->selectAll();
        QTest::keyClicks(c->field(), "x^2 = = (");
        QVERIFY(QTest::qWaitFor([&] { return !c->working(); }, 4000));
        QVERIFY(!c->answer().ok);
        QVERIFY(!button(c, "Copy")->isEnabled());
        CLOSING(QTest::keyClick(c->field(), Qt::Key_Escape));
        QVERIFY(QTest::qWaitFor([&] { return !c; }, 1000));
        // written down: an equation's answer goes below it
        c = answered(p->math()->openCard(0));
        CLOSING(button(c, "Write it down")->click());
        QCOMPARE(e->document()->findBlockByNumber(1).text(), QString("x = 2 or x = 3"));
        QVERIFY(ready(p));
        // what was asked for goes behind it; Enter does it
        c = answered(p->math()->openCard(2));
        QVERIFY(c);
        CLOSING(QTest::keyClick(c->field(), Qt::Key_Return));
        QCOMPARE(e->document()->findBlockByNumber(2).text(), QString("12.5 % of 80 = 10"));
        // the ways to copy
        QVERIFY(ready(p));
        write(p, "∫ x^2/2 dx");
        c = answered(p->math()->openCard(0));
        CLOSING(button(c, "Copy")->click());
        QVERIFY(clip(QString("x³/6 + C")));
        QTest::qWait(400);
        c = answered(p->math()->openCard(0));
        CLOSING(moreAction(c, "Copy as LaTeX")->trigger());
        QVERIFY(clip(QString("\\frac{x^{3}}{6} + C")));
        QTest::qWait(400);
        c = answered(p->math()->openCard(0));
        CLOSING(moreAction(c, "Copy as a picture")->trigger());
        if (OpenClipboard(nullptr)) {
            CloseClipboard();
            QVERIFY(QTest::qWaitFor([] { return !QGuiApplication::clipboard()->image().isNull(); }, 3000));
        }
        c = answered(p->math()->openCard(0));
        QVERIFY(!moreAction(c, "Put the graph on the board"));  // that is for boards
        CLOSING(c->close());
        finished(p);
    }

    void cardFits() {
        auto w = window();
        TextPage* p = note(*w);
        write(p, "x^5 - 5x^4 + 5x^3 + 5x^2 - 6x = 0\n\nintegrate x^5 e^(2x) sin(x)\n\nexpand (x + y + 2)^12\n");
        for (int line : {0, 2, 4}) {
            MathCard* c = answered(p->math()->openCard(line));
            QVERIFY2(c, qPrintable(QString::number(line)));
            for (bool on : {false, true}) {
                c->showSteps(on);
                QTest::qWait(30);
                const QRect area = c->screen()->availableGeometry();
                QVERIFY(area.contains(c->geometry()));
                auto* s = c->findChild<QScrollArea*>();
                // nothing is cut off at the sides, and what doesn't fit can be scrolled to
                QVERIFY2(s->widget()->width() <= s->viewport()->width(), qPrintable(QString("%1 %2: %3 in %4, at least %5").arg(line).arg(on).arg(s->widget()->width()).arg(s->viewport()->width()).arg(s->widget()->minimumSizeHint().width())));
                for (auto* m : s->widget()->findChildren<MathView*>())
                    if (m->isVisible()) QVERIFY2(m->height() + 2 >= qMin(m->heightForWidth(m->width()), 2000), qPrintable(QString("%1: %2 for %3").arg(line).arg(m->height()).arg(m->heightForWidth(m->width()))));
            }
            CLOSING(c->close());
        }
        finished(p);
    }

    void namesInCard() {
        auto w = window();
        TextPage* p = note(*w);
        write(p, "a = 12\n3 * a =\na = 100\n");
        MathCard* c = answered(p->math()->openCard(1));
        QCOMPARE(c->answer().text, QString("36"));
        // what it stands for at that line, not at the end
        c->field()->selectAll();
        QTest::keyClicks(c->field(), "a + 1");
        QVERIFY(QTest::qWaitFor([&] { return !c->working(); }, 4000));
        QCOMPARE(c->answer().text, QString("13"));
        CLOSING(c->close());
        finished(p);
    }

    void solveCommand() {
        auto w = window();
        TextPage* p = note(*w);
        Editor* e = p->editor();
        write(p, "We need 3x + 4 = 19 for this\nfactor x^2 - 1\n");
        // the current line
        e->goTo(1);
        MathCard* c = answered(p->math()->solve());
        QVERIFY(c);
        QCOMPARE(c->answer().text, QString("(x − 1)(x + 1)"));
        CLOSING(c->close());
        // what is selected
        e->selectRange(0, 8, 0, 19);
        QCOMPARE(e->textCursor().selectedText(), QString("3x + 4 = 19"));
        trigger(*w, "Solve math");
        QPointer<MathCard> k;
        QVERIFY(QTest::qWaitFor([&] {
            for (auto* x : QApplication::topLevelWidgets())
                if (auto* m = qobject_cast<MathCard*>(x); m && m->isVisible()) k = m;
            return bool(k);
        }, 4000));
        QCOMPARE(k->answer().text, QString("x = 5"));
        CLOSING(k->close());
        QVERIFY(QTest::qWaitFor([&] { return !k; }, 1000));
        // nothing there: the calculator
        e->goTo(2);
        trigger(*w, "Solve math");
        auto* pal = w->findChild<Palette*>();
        QVERIFY(pal && pal->isVisible());
        QCOMPARE(pal->findChild<QLineEdit*>()->text(), QString("="));
        CLOSING(pal->close());
        finished(p);
    }

    void calculator() {
        auto w = window();
        TextPage* p = note(*w);
        write(p, "price = 80\n");
        w->openPalette("=");
        auto* pal = w->findChild<Palette*>();
        auto* f = pal->findChild<QLineEdit*>();
        f->setText("= 12.5 % of price");
        QCOMPARE(pal->titleAt(0), QString("= 10"));
        CLOSING(QTest::keyClick(f, Qt::Key_Return));
        QVERIFY(clip(QString("10")));
        w->openPalette("= x^2 = 2");
        QCOMPARE(pal->titleAt(0), QString("x = −√2 or x = √2"));
        bool steps = false;
        for (int i = 0; i < pal->shownCount(); ++i) steps = steps || pal->titleAt(i) == "Show the steps";
        QVERIFY(steps);
        trigger(*w, "Find anything…");
        QCOMPARE(f->text(), QString(">"));
        QTest::keyClicks(f, "=6*7");
        QCOMPARE(pal->titleAt(0), QString("= 42"));
        f->setText("= 5 +");
        QVERIFY(pal->shownCount() >= 1);
        CLOSING(pal->close());
        finished(p);
    }

    // ------------------------------------------------------------ on whiteboards
    void onBoards() {
        auto w = window();
        BoardPage* b = w->newBoard();
        Canvas* k = b->canvas();
        QTest::qWait(60);
        auto done = [&] { return QTest::qWaitFor([&] { return !b->math()->working(); }, 5000); };
        k->setTool(Tool::Text);
        QTest::mouseClick(k, Qt::LeftButton, {}, QPoint(300, 160));
        QTest::keyClicks(k, "Groceries");
        QVERIFY(done());
        QVERIFY(!b->math()->chip()->isVisible());
        QTest::keyClick(k, Qt::Key_Return);
        QTest::keyClicks(k, "3 * 14 =");
        QVERIFY(done());
        MathChip* chip = b->math()->chip();
        QVERIFY(chip->isVisible());
        QCOMPARE(chip->text(), QString("= 42"));
        QVERIFY(k->rect().contains(chip->geometry()));
        // Tab writes it
        QTest::keyClick(k, Qt::Key_Tab);
        QCOMPARE(k->currentText()->doc()->toPlainText(), QString("Groceries\n3 * 14 = 42"));
        QVERIFY(done());
        QVERIFY(!chip->isVisible());
        QVERIFY(k->editingText());
        // another line, with several answers: the one where the cursor is
        QTest::keyClick(k, Qt::Key_Return);
        QTest::keyClicks(k, "x^2 = 9");
        QTest::keyClick(k, Qt::Key_Return);
        QTest::keyClicks(k, "10 / 4 =");
        QVERIFY(done());
        QCOMPARE(chip->text(), QString("= 2.5"));
        QTest::keyClick(k, Qt::Key_Up);
        QVERIFY(done());
        QCOMPARE(chip->text(), QString("x = −3 or x = 3"));
        // its card; the graph goes onto the board
        QTest::mouseClick(chip, Qt::LeftButton);
        QPointer<MathCard> c;
        for (auto* x : QApplication::topLevelWidgets())
            if (auto* m = qobject_cast<MathCard*>(x); m && m->isVisible()) c = m;
        QVERIFY(c);
        QCOMPARE(c->answer().text, QString("x = −3 or x = 3"));
        const int before = int(k->board()->itemCount());
        CLOSING(moreAction(c, "Put the graph on the board")->trigger());
        QCOMPARE(int(k->board()->itemCount()), before + 1);
        QCOMPARE(k->selection().size(), 1);
        QCOMPARE(k->selectedItems().first()->kind(), Item::Image);
        QVERIFY(!chip->isVisible());
        b->undo();
        QCOMPARE(int(k->board()->itemCount()), before);
        // a text box that is only selected
        int id = 0;
        for (auto& n : k->board()->root())
            for (auto& i : n.items)
                if (i->kind() == Item::Text) id = i->id;
        QVERIFY(id);
        k->select({id});
        QVERIFY(done());
        QVERIFY(chip->isVisible());
        c = answered(b->math()->openCard());
        QVERIFY(c);
        CLOSING(button(c, "Write it down")->click());
        QVERIFY(std::static_pointer_cast<const TextItem>(k->board()->find(id).item)->doc()->toPlainText().contains("10 / 4 = 2.5"));
        b->undo();
        QVERIFY(!std::static_pointer_cast<const TextItem>(k->board()->find(id).item)->doc()->toPlainText().contains("= 2.5"));
        // zoomed and moved, the label stays with it
        k->select({id});
        QVERIFY(done());
        const QPoint was = chip->pos();
        k->setZoom(1.5, QPointF(0, 0));
        QVERIFY(chip->isHidden() || chip->pos() != was);
        k->select({});
        QVERIFY(!chip->isVisible());
        k->board()->setSaved();
    }

    void stickyNotes() {
        auto w = window();
        BoardPage* b = w->newBoard();
        Canvas* k = b->canvas();
        QTest::qWait(60);
        k->setTool(Tool::Sticky);
        QTest::mouseClick(k, Qt::LeftButton, {}, QPoint(400, 300));
        QTest::keyClicks(k, "d/dx x^3");
        QVERIFY(QTest::qWaitFor([&] { return !b->math()->working(); }, 5000));
        QVERIFY(b->math()->chip()->isVisible());
        QCOMPARE(b->math()->chip()->text(), QString("3x²"));
        // off
        Editor::look.math = 0;
        w->refreshMath();
        QVERIFY(!b->math()->chip()->isVisible());
        k->finishText();
        // closed while it is at work
        Editor::look.math = 2;
        w->refreshMath();
        k->board()->setSaved();
        w.reset();
        QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
        QCoreApplication::processEvents();
    }

    // ------------------------------------------------------------ reading
    // both ways to compute give the same
    void kernels() {
        const Kernels &a = kernelsBase(), &b = kernelsAvx2();
        if (!__builtin_cpu_supports("avx2") || !__builtin_cpu_supports("fma")) QSKIP("this PC has no AVX2");
        QRandomGenerator r(3);
        auto some = [&](int n) {
            std::vector<float> v(static_cast<size_t>(n));
            for (auto& x : v) x = float(r.generateDouble() * 2 - 1);
            return v;
        };
        auto same = [](const std::vector<float>& p, const std::vector<float>& q) {
            for (size_t i = 0; i < p.size(); ++i)
                if (std::fabs(p[i] - q[i]) > 2e-3 * (1 + std::fabs(p[i]))) return false;
            return true;
        };
        {
            const auto x = some(5 * 37), w = some(37 * 51), o = some(51);
            std::vector<float> p(5 * 51), q(5 * 51);
            a.linear(x.data(), 5, 37, 51, w.data(), o.data(), p.data());
            b.linear(x.data(), 5, 37, 51, w.data(), o.data(), q.data());
            QVERIFY(same(p, q));
            // and it is what it should be
            double v = o[3];
            for (int i = 0; i < 37; ++i) v += double(x[size_t(37 + i)]) * w[size_t(i * 51 + 3)];
            QVERIFY(std::fabs(v - p[51 + 3]) < 1e-3);
        }
        {
            auto p = some(4 * 19), q = p;
            const auto g = some(19), o = some(19);
            a.norm(p.data(), 4, 19, g.data(), o.data());
            b.norm(q.data(), 4, 19, g.data(), o.data());
            QVERIFY(same(p, q));
            a.hardswish(p.data(), int(p.size()));
            b.hardswish(q.data(), int(q.size()));
            QVERIFY(same(p, q));
        }
        {
            const auto x = some(9 * 11 * 8), w = some(49 * 8), o = some(8);
            std::vector<float> p(9 * 11 * 8), q(9 * 11 * 8);
            a.depthwise(x.data(), 9, 11, 8, w.data(), o.data(), p.data());
            b.depthwise(x.data(), 9, 11, 8, w.data(), o.data(), q.data());
            QVERIFY(same(p, q));
        }
        {
            const auto x = some(10 * 12 * 3), w = some(9 * 3 * 7), o = some(7);
            std::vector<float> p(5 * 6 * 7), q(5 * 6 * 7);
            a.conv(x.data(), 10, 12, 3, 7, 3, 1, w.data(), o.data(), p.data());
            b.conv(x.data(), 10, 12, 3, 7, 3, 1, w.data(), o.data(), q.data());
            QVERIFY(same(p, q));
        }
    }

    void whatWasRead_data() {
        QTest::addColumn<QString>("latex");
        QTest::addColumn<QString>("text");
        const std::pair<const char*, const char*> l[] = {
            {"x^{2}-5x+6=0", "x² − 5x + 6 = 0"}, {"\\frac{3}{4}+\\frac{1}{2}", "3/4 + 1/2"}, {"\\frac{d}{dx}\\sin(x^{2})", "d/dx sin(x²)"}, {"\\sqrt[3]{27}", "∛27"}, {"2x+5=17.", "2x + 5 = 17"},
            {"12.5\\%\\cdot 80=", "12.5 % · 80 ="}, {"x = { \\frac { - b \\pm { \\sqrt { b ^ { 2 } - 4 c } } } { 2 a } }", "x = (−b ± √(b² − 4c))/(2a)"}, {"v ^ { k } \\! > \\! 3", "v^k > 3"}, {"\\int _ { 0 } ^ { 1 } x ^ { 2 } \\, d x", "∫_0^1 x² dx"},
            {"\\mathrm { l n } ( x ) = 3", "ln(x) = 3"}, {"s i n ( x )", "sin(x)"}, {"1) 3x-7=2", "3x − 7 = 2"}, {"$20+$35.50=", "$20+$35.50="}, {"5kminmi", "5 km in mi"}, {"\\sum_{k=1}^{n}k^{2}", "Σ_(k=1)^n k²"}, {"f(x)=x^{3}-3x", "f(x)=x^3-3x"}};
        for (auto& [a, b] : l) QTest::newRow(a) << QString::fromUtf8(a) << QString::fromUtf8(b);
    }
    void whatWasRead() {
        QFETCH(QString, latex);
        QFETCH(QString, text);
        bool ok = false;
        QCOMPARE(reader::asText(latex, {}, &ok), text);
        QVERIFY(ok);
    }

    void tokens() {
        QCOMPARE(reader::latexOf({"\\frac", "{", "x", "^", "{", "2", "}", "}", "{", "2", "}", "+", "\\sin", "x"}), QString("\\frac{x^{2}}{2}+\\sin x"));
        QCOMPARE(reader::latexOf({"\\root", "{", "3", "}", "{", "x", "}", "=", "2"}), QString("\\sqrt[3]{x}=2"));
        QCOMPARE(reader::latexOf({"x", "\\caret", "2"}), QString("x^2"));
        // whatever it says
        for (const QStringList& l : {QStringList{"\\frac"}, {"{", "{"}, {"}", "}"}, {"\\frac", "{", "1"}, {"\\root", "{", "}"}, {"^", "_", "^"}}) reader::latexOf(l);
    }

    void linesOfPictures() {
        auto paint = [](const QString& s, int px, bool dark, int space = 130) {
            QImage img(420, 60 + int(s.count('\n')) * px * 2, QImage::Format_RGB32);
            img.fill(dark ? QColor("#1e1e22") : Qt::white);
            QPainter p(&img);
            QFont f("Segoe UI");
            f.setPixelSize(px);
            p.setFont(f);
            p.setPen(dark ? QColor("#eeeeee") : Qt::black);
            int y = 10 + px;
            for (auto& l : s.split('\n')) {
                p.drawText(12, y, l);
                y += px * space / 100;
            }
            return img;
        };
        QCOMPARE(reader::lines(reader::cleaned(paint("2x + 5 = 17", 16, false))).size(), 1);
        QCOMPARE(reader::lines(reader::cleaned(paint("x + y = 10\nx - y = 4", 16, true))).size(), 2);
        QCOMPARE(reader::lines(reader::cleaned(paint("3y + gp = 1\n4y - qj = 5\n7 + 2 = 9", 18, false))).size(), 3);
        // a fraction is one line
        Engine e;
        for (const QString s : {"3/4 + 1/2", "(x^2-1)/(x-1)", "limit of sin(x)/x as x -> 0", "sum of k^2 from k=1 to n", "d/dx sin(x)", "x^2 + y_1 = 3"}) {
            Answer a = e.answer(s);
            QVERIFY(a.problem);
            QImage on(700, 200, QImage::Format_RGB32);
            on.fill(Qt::white);
            QPainter p(&on);
            p.drawImage(20, 20, MathCard::picture(a.problem, 26, Qt::black, 1, false));
            p.end();
            QVERIFY2(reader::lines(reader::cleaned(on)).size() == 1, qPrintable(s + QString(": %1 lines").arg(reader::lines(reader::cleaned(on)).size())));
        }
        // black on white or white on black, it's the same; a frame around it isn't read
        const QImage light = reader::cleaned(paint("2x + 5", 16, false)), dark = reader::cleaned(paint("2x + 5", 16, true));
        QVERIFY(qGray(light.pixel(0, 0)) < 20 && qGray(dark.pixel(0, 0)) < 20);
        QImage framed = paint("2x + 5", 16, false);
        {
            QPainter p(&framed);
            p.setPen(QPen(Qt::black, 2));
            p.drawRect(framed.rect().adjusted(1, 1, -2, -2));
        }
        const auto l = reader::lines(reader::cleaned(framed));
        QCOMPARE(l.size(), 1);
        QVERIFY(l[0].width() < 100);
        // nothing
        QImage none(100, 50, QImage::Format_RGB32);
        none.fill(Qt::white);
        QVERIFY(reader::cleaned(none).isNull());
        QVERIFY(!reader::picture(none, {}).ok());
        QVERIFY(!reader::picture(QImage(), {}).ok());
        // the size doesn't matter
        const auto small = reader::piece(reader::cleaned(paint("x = 4", 11, false))), big = reader::piece(reader::cleaned(paint("x = 4", 44, false)));
        QVERIFY(qAbs(small.h - big.h) <= 16 && qAbs(small.w - big.w) < small.w * .25);
    }

    void printed() {
        const QStringList problems = {"2x + 5 = 17", "x² − 5x + 6 = 0", "128 * 46 - 3 =", "(3 + 4) * 2 =", "3x + 2y = 12", "x^2 = 49", "100 / 8 =", "y = 2x + 1"};
        int ok = 0, all = 0;
        QElapsedTimer t;
        t.start();
        QStringList bad;
        for (const QString font : {"Segoe UI", "Arial", "Consolas", "Times New Roman", "Cambria"})
            for (bool dark : {false, true})
                for (auto& s : problems) {
                    QImage img(360, 56, QImage::Format_RGB32);
                    img.fill(dark ? QColor("#202024") : QColor("#fafafa"));
                    QPainter p(&img);
                    QFont f(font);
                    f.setPixelSize(15 + all % 8);
                    p.setFont(f);
                    p.setPen(dark ? QColor("#e8e8ee") : QColor("#101010"));
                    p.drawText(14, 36, s);
                    p.end();
                    const auto r = reader::picture(img, {});
                    const QString want = reader::asText(QString(s).replace('*', QStringLiteral("·")).replace(QStringLiteral("²"), "^2").replace(QStringLiteral("−"), "-"), {});
                    const QString got = QString(r.text).replace(QStringLiteral("×"), QStringLiteral("·")).replace('*', QStringLiteral("·"));
                    ++all;
                    if (QString(got).remove(' ') == QString(want).remove(' ')) ++ok;
                    else bad << s + " (" + font + "): " + r.text;
                }
        qInfo("%d of %d read, %lld ms each%s", ok, all, t.elapsed() / all, qPrintable(bad.isEmpty() ? QString() : "; " + bad.join(" | ")));
        QVERIFY(ok >= all * 9 / 10);
        // formulas as they are set
        Engine e;
        int good = 0, some = 0;
        for (const QString s : {"x^2 - 5x + 6 = 0", "3/4 + 1/2", "sqrt(x+1) = 4", "(x^2-1)/(x-1)", "x^3 - 3x + 2", "1/(x-1) + 1/(x+1) = 1", "2^10 - 5", "sin(x)^2"}) {
            const Answer a = e.answer(s);
            QImage on(500, 120, QImage::Format_RGB32);
            on.fill(Qt::white);
            QPainter p(&on);
            p.drawImage(20, 20, MathCard::picture(a.problem, 24, Qt::black, 1, false));
            p.end();
            const auto r = reader::picture(on, {});
            ++some;
            if (r.ok() && e.answer(r.text).text == a.text) ++good;
            else qInfo("%s: %s", qPrintable(s), qPrintable(r.text));
        }
        QVERIFY(good >= some - 2);
    }

    // signs as a pen draws them, in a box of 1
    static QVector<QPolygonF> sign(QChar c) {
        auto arc = [](double cx, double cy, double rx, double ry, double from, double to) {
            QPolygonF p;
            for (int i = 0; i <= 20; ++i) {
                const double a = (from + (to - from) * i / 20) * M_PI / 180;
                p << QPointF(cx + rx * std::cos(a), cy + ry * std::sin(a));
            }
            return p;
        };
        switch (c.unicode()) {
        case '0': return {arc(.3, .5, .28, .5, -90, 270)};
        case '1': return {QPolygonF{{.1, .25}, {.3, 0}, {.3, 1}}};
        case '2': return {arc(.3, .28, .28, .28, -170, 40) + QPolygonF{{.05, 1}, {.62, .98}}};
        case '3': return {arc(.27, .25, .25, .25, -150, 90) + arc(.27, .74, .3, .25, -90, 140)};
        case '4': return {QPolygonF{{.4, 0}, {.02, .65}, {.65, .65}}, QPolygonF{{.45, .35}, {.43, 1}}};
        case '5': return {QPolygonF{{.55, .02}, {.14, .02}, {.1, .45}} + arc(.28, .68, .28, .3, -120, 130)};
        case '6': return {QPolygonF{{.45, 0}, {.2, .3}, {.06, .65}} + arc(.3, .72, .25, .27, 180, 520)};
        case '7': return {QPolygonF{{.03, .03}, {.6, .03}, {.22, 1}}};
        case '8': return {arc(.3, .26, .22, .25, 90, 450) + arc(.3, .76, .27, .25, -90, 270)};
        case '9': return {arc(.3, .28, .24, .27, 0, -360) + QPolygonF{{.54, .3}, {.5, 1}}};
        case '+': return {QPolygonF{{.05, .55}, {.6, .55}}, QPolygonF{{.32, .28}, {.32, .85}}};
        case '-': return {QPolygonF{{.05, .55}, {.5, .55}}};
        case '=': return {QPolygonF{{.05, .42}, {.55, .42}}, QPolygonF{{.05, .66}, {.55, .66}}};
        case 'x': return {QPolygonF{{.05, .42}, {.5, 1}}, QPolygonF{{.5, .42}, {.05, 1}}};
        default: return {};
        }
    }
    static QVector<QPolygonF> written(const QString& s, QPointF at, double size) {
        QVector<QPolygonF> out;
        double x = at.x();
        QRandomGenerator r(5);
        for (int i = 0; i < s.size(); ++i) {
            double k = size, y = at.y();
            QChar c = s[i];
            if (c == '^') {  // the next one is raised
                c = s[++i];
                k = size * .6;
                y -= size * .35;
                x -= size * .18;
            }
            for (auto p : sign(c)) {
                for (auto& q : p) q = QPointF(x + q.x() * k + r.generateDouble() * .02 * k, y + q.y() * k + r.generateDouble() * .02 * k);
                out << p;
            }
            x += k * .85;
        }
        return out;
    }

    void byHand() {
        int ok = 0, all = 0;
        QStringList bad;
        for (const QString s : {"2+3=", "x^2=9", "47+18=", "3x+4=19", "90-35=", "x^2-5x+6=0", "128+46=", "7x=56", "x^2+1", "600-24="})
            for (double size : {18.0, 44.0, 130.0}) {
                const auto r = reader::strokes(written(s, {300, 200}, size), {});
                ++all;
                if (QString(r.text).remove(' ') == reader::asText(s, {}).remove(' ')) ++ok;
                else bad << s + ": " + r.text;
            }
        qInfo("%d of %d read%s", ok, all, qPrintable(bad.isEmpty() ? QString() : "; " + bad.join(" | ")));
        QVERIFY(ok >= all * 8 / 10);
        // drawings aren't math
        QRandomGenerator r(11);
        int taken = 0;
        for (int n = 0; n < 40; ++n) {
            QVector<QPolygonF> l;
            for (int k = 0; k < 1 + int(r.bounded(6)); ++k) {
                QPolygonF p;
                double x = 100 + r.bounded(300), y = 100 + r.bounded(200), a = r.generateDouble() * 6.28;
                for (int i = 0; i < 40; ++i) {
                    a += r.generateDouble() - .5;
                    x += std::cos(a) * 9;
                    y += std::sin(a) * 9;
                    p << QPointF(x, y);
                }
                l << p;
            }
            const auto q = reader::strokes(l, {});
            if (reader::looksLikeMath(q) && !answers(q.text.split('\n'), {}, true).isEmpty()) ++taken;
        }
        qInfo("%d of 40 scribbles taken for math", taken);
        QVERIFY(taken <= 3);
        QVERIFY(!reader::strokes({}, {}).ok());
        QVERIFY(!reader::strokes({QPolygonF()}, {}).ok());
    }

    void memoryIsFreed() {
        reader::strokes(written("2+3=", {0, 0}, 40), {});
        QVERIFY(reader::loaded());
        QVERIFY(reader::memory() > 1'000'000 && reader::memory() < 40'000'000);
        reader::unload();
        QVERIFY(!reader::loaded());
        QVERIFY(reader::strokes(written("2+3=", {0, 0}, 40), {}).ok());  // and comes back
        reader::unload();
    }

    static void drawOn(Canvas* k, const QVector<QPolygonF>& strokes) {
        for (auto& s : strokes) {
            QList<QPoint> l;
            for (auto& p : s)
                if (l.isEmpty() || (l.last() - p.toPoint()).manhattanLength() > 1) l << p.toPoint();
            if (l.size() < 2) l << l.first() + QPoint(1, 0);
            drag(k, l);
        }
    }

    void handwritingOnBoards() {
        auto w = window();
        w->resize(1200, 800);
        BoardPage* b = w->newBoard();
        Canvas* k = b->canvas();
        QTest::qWait(60);
        auto done = [&] { return QTest::qWaitFor([&] { return !b->math()->working(); }, 8000); };
        k->setTool(Tool::Pen);
        Canvas::opt.smoothing = 0;
        drawOn(k, written("47+18=", {200, 220}, 60));
        QVERIFY(done());
        MathChip* chip = b->math()->chip();
        QVERIFY2(chip->isVisible(), qPrintable(b->math()->handwriting().text + QString(" %1, %2 strokes").arg(b->math()->handwriting().sure).arg(b->board()->itemCount())));
        QCOMPARE(chip->text(), QString("47 + 18 = 65"));
        // out of the way of the pen: not below, not to the right of it
        QVERIFY(chip->geometry().bottom() < 220);
        // the pen goes on: the label goes, and comes back with what is there then
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(700, 600), k->mapToGlobal(QPointF(700, 600)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(k, &press);
        QVERIFY(!chip->isVisible());
        QMouseEvent up(QEvent::MouseButtonRelease, QPointF(700, 600), k->mapToGlobal(QPointF(700, 600)), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(k, &up);
        QVERIFY(done());
        b->undo();
        // its card
        k->selectAll();
        k->setTool(Tool::Select);
        k->selectAll();
        QVERIFY(done());
        QVERIFY(chip->isVisible());
        MathCard* c = answered(b->math()->solve());
        QVERIFY(c);
        QCOMPARE(c->answer().text, QString("65"));
        QVERIFY(moreAction(c, "Turn the handwriting into text"));
        const int before = b->board()->itemCount();
        CLOSING(button(c, "Write it down")->click());
        QCOMPARE(b->board()->itemCount(), before + 1);
        b->undo();
        // into text
        k->selectAll();
        QVERIFY(done());
        QVERIFY(b->math()->intoText());
        QVERIFY(QTest::qWaitFor([&] { return b->board()->itemCount() == 1; }, 4000));
        QCOMPARE(k->selectedItems().first()->kind(), Item::Text);
        QCOMPARE(std::static_pointer_cast<const TextItem>(k->selectedItems().first())->doc()->toPlainText(), QString("47 + 18 ="));
        b->undo();
        QVERIFY(b->board()->itemCount() > 3);
        // erased: there is nothing to say any more
        k->selectAll();
        QVERIFY(done());
        k->deleteSelection();
        QVERIFY(!chip->isVisible());
        // two lines that belong together
        k->setTool(Tool::Pen);
        drawOn(k, written("x^2=9", {200, 220}, 60));
        QVERIFY(done());
        QCOMPARE(chip->text(), QStringLiteral("x² = 9  →  x = −3 or x = 3"));
        // as it is set
        k->selectAll();
        Editor::look.handwriting = 1;
        w->refreshMath();
        QVERIFY(!chip->isVisible());
        drawOn(k, written("2+3=", {200, 500}, 60));
        QVERIFY(done());
        QVERIFY(!chip->isVisible());
        Editor::look.handwriting = 0;
        w->refreshMath();
        k->setTool(Tool::Select);
        k->selectAll();
        QVERIFY(done());
        QVERIFY(!chip->isVisible());
        Editor::look.handwriting = 2;
        // what is written and what is only drawn
        k->board()->setSaved();
    }

    void picturesOnBoards() {
        auto w = window();
        BoardPage* b = w->newBoard();
        Canvas* k = b->canvas();
        QTest::qWait(60);
        QImage img(400, 80, QImage::Format_RGB32);
        img.fill(Qt::white);
        {
            QPainter p(&img);
            QFont f("Segoe UI");
            f.setPixelSize(26);
            p.setFont(f);
            p.drawText(20, 50, "2x + 5 = 17");
        }
        k->insertImage(img, k->center());
        QCOMPARE(k->selection().size(), 1);
        QVERIFY(b->math()->canRead());
        MathCard* c = answered(b->math()->solve());
        QVERIFY(c);
        QCOMPARE(c->answer().text, QString("x = 6"));
        QCOMPARE(c->field()->text(), QString("2x + 5 = 17"));
        QVERIFY(c->reading().ok());
        CLOSING(button(c, "Write it down")->click());
        QCOMPARE(b->board()->itemCount(), 2);
        k->board()->setSaved();
    }

    // ------------------------------------------------------------ the screen
    void onTheScreen() {
        auto w = window();
        TextPage* p = note(*w);
        QPixmap shot(700, 300);
        shot.fill(Qt::white);
        {
            QPainter q(&shot);
            QFont f("Segoe UI");
            f.setPixelSize(20);
            q.setFont(f);
            q.drawText(40, 60, "Some words that have nothing to do with it");
            q.drawText(40, 150, "3x + 4 = 19");
            q.drawText(40, 240, "Solve 2x + 5 = 17");
        }
        const auto real = ScreenBox::shots;
        const QRect at(w->mapToGlobal(QPoint(40, 60)), shot.size());
        ScreenBox::shots = [=] { return QVector<ScreenBox::Shot>{{at, shot}}; };
        ScreenBox::start(w.get(), false);
        QCOMPARE(ScreenBox::boxes().size(), 1);
        ScreenBox* s = ScreenBox::boxes().first();
        s->grab();
        // dragging a box
        QTest::mousePress(s, Qt::LeftButton, {}, QPoint(30, 120));
        QMouseEvent mv(QEvent::MouseMove, QPointF(260, 170), s->mapToGlobal(QPointF(260, 170)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(s, &mv);
        QCOMPARE(s->box(), QRectF(30, 120, 230, 50));
        s->grab();
        QTest::mouseRelease(s, Qt::LeftButton, {}, QPoint(260, 170));
        QPointer<MathCard> c = answered(s->card());
        QVERIFY(c);
        QCOMPARE(c->answer().text, QString("x = 5"));
        QCOMPARE(c->field()->text(), QString("3x + 4 = 19"));
        // into the note
        CLOSING(button(c, "Write it in a note")->click());
        QVERIFY(p->editor()->toPlainText().contains(QStringLiteral("3x + 4 = 19  →  x = 5")));
        QVERIFY(QTest::qWaitFor([] { return !ScreenBox::running(); }, 2000));  // gone with its card
        // words
        ScreenBox::start(w.get(), false);
        s = ScreenBox::boxes().first();
        s->choose(QRectF(30, 210, 300, 45));
        c = answered(s->card());
        QVERIFY(c);
        if (winwords::possible() && c->reading().by == "words") QCOMPARE(c->answer().text, QString("x = 6"));
        else QWARN("Windows' text recogniser isn't here");
        // nothing there
        CLOSING(c->close());
        QVERIFY(QTest::qWaitFor([] { return !ScreenBox::running(); }, 2000));
        ScreenBox::start(w.get(), false);
        s = ScreenBox::boxes().first();
        s->choose(QRectF(400, 100, 200, 60));
        c = answered(s->card());
        QVERIFY(c && !c->answer().ok);
        CLOSING(c->close());
        QVERIFY(QTest::qWaitFor([] { return !ScreenBox::running(); }, 2000));
        // Esc, a click beside it, the same keys once more
        ScreenBox::start(w.get(), false);
        QTest::mouseClick(ScreenBox::boxes().first(), Qt::LeftButton, {}, QPoint(100, 100));
        QVERIFY(ScreenBox::running());
        QTest::keyClick(ScreenBox::boxes().first(), Qt::Key_Escape);
        QVERIFY(!ScreenBox::running());
        ScreenBox::start(w.get(), false);
        ScreenBox::start(w.get(), false);
        QVERIFY(!ScreenBox::running());
        // out of the way first
        trigger(*w, QStringLiteral("Read math on the screen…"));
        QCOMPARE(w->windowOpacity(), 0.0);
        QVERIFY(QTest::qWaitFor([] { return !ScreenBox::boxes().isEmpty(); }, 2000));
        QVERIFY(w->windowOpacity() > .9);
        // closed while it is reading
        ScreenBox::boxes().first()->choose(QRectF(30, 120, 230, 50));
        ScreenBox::cancel();
        QTest::qWait(50);
        QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
        QCoreApplication::processEvents();
        ScreenBox::shots = real;
        finished(p);
    }

    // ------------------------------------------------------------ the larger reader
    void fetching() {
        formulamodel::setFolder(dataDir->path() + "/formula");
        QVERIFY(!formulamodel::installed());
        QString error;
        QImage any(50, 50, QImage::Format_RGB32);
        any.fill(Qt::white);
        QVERIFY(formulamodel::read(any, {}, &error).isEmpty() && !error.isEmpty());
        // what isn't what it should be isn't kept
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray body = "not a model";
        int asked = 0;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            auto* s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [&, s] {
                if (!s->readAll().contains("\r\n\r\n")) return;
                ++asked;
                s->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        });
        const QString usual = formulamodel::source();
        QVERIFY(usual.startsWith("https://"));
        formulamodel::useSource(QString("http://127.0.0.1:%1/").arg(server.serverPort()));
        formulamodel::Download d;
        QStringList said;
        connect(&d, &formulamodel::Download::finished, this, [&](const QString& e) { said << e; });
        d.start();
        QVERIFY(d.running());
        QVERIFY(QTest::qWaitFor([&] { return !said.isEmpty(); }, 5000));
        QVERIFY(!said.last().isEmpty() && !d.running() && asked == 1);
        QVERIFY(!formulamodel::installed());
        QCOMPARE(QDir(formulamodel::folder()).entryList(QDir::Files).size(), 0);
        // the right length isn't enough
        body = QByteArray(int(formulamodel::parts().first().size), 'x');
        d.start();
        QVERIFY(QTest::qWaitFor([&] { return said.size() == 2; }, 5000));
        QVERIFY(!said.last().isEmpty());
        QCOMPARE(QDir(formulamodel::folder()).entryList(QDir::Files).size(), 0);
        // given up
        body.clear();
        d.start();
        d.cancel();
        QVERIFY(!d.running());
        QTest::qWait(50);
        QCOMPARE(QDir(formulamodel::folder()).entryList(QDir::Files).size(), 0);
        formulamodel::useSource(usual);
        // what is there, and how it is taken away
        QDir().mkpath(formulamodel::folder());
        for (auto& p : formulamodel::parts()) {
            QFile f(formulamodel::folder() + "/" + p.name);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.resize(p.size);
        }
        QVERIFY(formulamodel::installed());
        // broken files don't bring anything down
        error.clear();
        QVERIFY(formulamodel::read(any, {}, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        formulamodel::remove();
        QVERIFY(!formulamodel::installed() && !QDir(formulamodel::folder()).exists());
    }

    void largerReader() {
        const QString dir = qEnvironmentVariable("FREEPAD_FORMULA");
        if (dir.isEmpty() || !formulamodel::possible()) QSKIP("only with the model");
        formulamodel::setFolder(dir);
        QVERIFY(formulamodel::installed());
        Engine e;
        const Answer a = e.answer("(x^2 - 1)/(sqrt(x) + 1) = 3");
        QImage on(600, 160, QImage::Format_RGB32);
        on.fill(Qt::white);
        QPainter p(&on);
        p.drawImage(20, 20, MathCard::picture(a.problem, 28, Qt::black, 1, false));
        p.end();
        QString error;
        QElapsedTimer t;
        t.start();
        const QString x = formulamodel::read(on, {}, &error);
        qInfo("%s in %lld ms", qPrintable(x), t.elapsed());
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(x.contains("\\frac") && x.contains("\\sqrt"));
        QVERIFY(formulamodel::loaded());
        formulamodel::unload();
        QVERIFY(!formulamodel::loaded());
        formulamodel::setFolder({});
    }

    // ------------------------------------------------------------ settings and languages
    void kept() {
        {
            auto w = window();
            SettingsDialog d(w.get(), "Notes");
            d.show();
            for (auto* s : d.findChildren<Segmented*>())
                if (s->texts().contains("Everywhere")) emit s->picked("1");
                else if (s->texts().contains("Degrees")) emit s->picked("deg");
                else if (s->texts().contains("While writing")) emit s->picked("1");
            for (auto* s : d.findChildren<QSpinBox*>())
                if (s->maximum() == 15) s->setValue(4);
            QCOMPARE(Editor::look.math, 1);
            QVERIFY(Editor::look.mathDegrees);
            QCOMPARE(Editor::look.mathDigits, 4);
            QCOMPARE(Editor::look.handwriting, 1);
            d.close();
            w->close();
        }
        Editor::look = Editor::Look();
        auto w = window();
        QCOMPARE(Editor::look.math, 1);
        QVERIFY(Editor::look.mathDegrees);
        QCOMPARE(Editor::look.mathDigits, 4);
        QCOMPARE(Editor::look.handwriting, 1);
    }

    // every step, label and complaint has its words in the other languages
    void translated() {
        for (const QString id : {"es", "fr", "de"}) {
            QSet<QString> keys;
            QFile f(QStringLiteral(FREEPAD_SOURCE_DIR "/src/lang/") + id + ".tsv");
            QVERIFY(f.open(QIODevice::ReadOnly));
            for (const QByteArray& l : f.readAll().split('\n')) keys.insert(QString::fromUtf8(l.left(l.indexOf('\t'))));
            QSet<QString> missing;
            auto need = [&](const QString& s) {
                if (!s.isEmpty() && !keys.contains(s)) missing.insert(s);
            };
            for (const QString p : {"2x + 5 = 17", "x^2 - 5x + 6 = 0", "x^2 + x + 1 = 0", "x^3 = 8", "x^4 - 5x^2 + 4 = 0", "sqrt(x+1) = 4", "sqrt(x) + sqrt(x+5) = 5", "|x-3| = 5", "ln(x) + ln(x+2) = ln(8)", "3^(x+1) = 27", "e^(2x) - 3e^x + 2 = 0",
                                   "sin(x) = 1/2", "sin(2x) = cos(x)", "sin(x) + cos(x) = 1", "cos(2x) + sin(x) = 0", "x + 1/x = 3", "x^5 - x - 1 = 0", "x + y = 10; x - y = 4", "x^2 + y^2 = 25; x + y = 7", "x^2 - 4 > 0", "1/x < 2", "integrate x^3/(x^2+1)^2",
                                   "integrate (2x+3)/(x^2+3x+2)", "integrate sin(x)^2", "integrate sin(x)^3 cos(x)^2", "integrate tan(x)^3", "integrate e^x sin(x)", "integrate x^4 e^x", "integrate sqrt(1-x^2)", "integrate x ln(x)", "integrate cos(sqrt(x))",
                                   "integrate 1/(1+e^x)", "integrate e^(-x^2) from -inf to inf", "integrate x^2 from 0 to 3", "integrate sin(3x) cos(x)", "integrate sin(x)/x from 0 to pi", "derivative of (x^2+1)/(x-1)", "derivative of x^3 sin(x)", "derivative of x^x",
                                   "derivative of sqrt(x^2+1)", "limit of sin(x)/x as x->0", "limit of (1+1/x)^x as x->inf", "limit of (3x^2+1)/(2x^2-5) as x->inf", "limit of 1/x as x->0", "factor x^4 - 16", "expand (x+1)^5", "simplify 1/x + 1/(x+1)", "factor 360",
                                   "plot x^3 - 3x", "is 97 prime", "255 in hex", "7/3", "1 = 2", "taylor sin(x) at 0 order 7", "2^100", "x = x", "x = x + 1", "5 m + 3 kg", "1/0", "2 +", "(2", "2)", "1 = 2 =", "3 apples", "sin", "plot x y", "a x = b"}) {
                Engine e;
                const Answer a = e.answer(p);
                if (!a.ok) {
                    i18n::set(id);
                    if (!a.error.contains(QChar(0x201c))) need(a.error);
                    i18n::set("en");
                }
                for (auto& s : a.steps) need(s.text);
                for (auto& r : a.results) need(r.label);
                if (a.ok && a.results.isEmpty() && a.kind != "definition") qWarning("nothing to show for %s", qPrintable(p));
            }
            QVERIFY2(missing.isEmpty(), qPrintable(id + ": " + QStringList(missing.begin(), missing.end()).join(" | ")));
        }
        i18n::set("de");
        QCOMPARE(ask("x^2 = 9"), QString("x = −3 oder x = 3"));
        QCOMPARE(MathCard::errorText(QStringLiteral("“q” isn't known")), QStringLiteral("„q“ ist unbekannt"));
        auto w = window();
        i18n::set("de");
        TextPage* p = note(*w);
        write(p, "x^2 = 9\n");
        MathCard* c = answered(p->math()->openCard(0));
        QStringList labels;
        for (auto* l : c->findChildren<QLabel*>()) labels << l->text();
        QVERIFY2(labels.contains("Gleichung") && labels.contains(QStringLiteral("Lösungen")), qPrintable(labels.join('|')));
        QVERIFY(button(c, "Hinschreiben"));
        CLOSING(c->close());
        finished(p);
    }

    // what it takes: memory and processor time; not part of the usual tests
    void cost() {
        if (!qEnvironmentVariableIsSet("FREEPAD_COST")) QSKIP("only to measure");
        struct Use {
            double cpu, own, all;
        };
        auto now = [] {
            FILETIME a, b, k, u;
            GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
            auto ms = [](const FILETIME& f) { return (double(f.dwHighDateTime) * 4294967296.0 + f.dwLowDateTime) / 10000; };
            PROCESS_MEMORY_COUNTERS_EX m{};
            GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
            return Use{ms(k) + ms(u), m.PrivateUsage / 1e6, m.WorkingSetSize / 1e6};
        };
        auto say = [&](const QString& what, const Use& from, qint64 wall, int times = 1) {
            const Use to = now();
            qInfo("%-58s %7.1f ms of processor time  %6.0f ms by the clock  memory %+6.1f MB (%.0f MB)", qPrintable(what), (to.cpu - from.cpu) / times, double(wall) / times, to.own - from.own, to.own);
        };
        QElapsedTimer t;
        auto w = window();
        if (qEnvironmentVariableIsSet("FREEPAD_FORMULA")) formulamodel::setFolder(qEnvironmentVariable("FREEPAD_FORMULA"));
        TextPage* p = note(*w);
        Editor* e = p->editor();
        QStringList longOne;
        for (int i = 0; i < 4000; ++i) longOne << (i % 10 == 0 ? QString("%1 * 1.19 =").arg(i) : QString("Line %1 of a long note, with words and a number or two: %2.").arg(i).arg(i * 7));
        const QString typed = "We need 12.5 % of 80 for this and x^2 = 9 ";
        for (const bool big : {false, true})
            for (const int math : {0, 2}) {
                Editor::look.math = math;
                w->refreshMath();
                e->setPlainText(big ? longOne.join('\n') : QString("Budget\nHotel 4 * 89.50 =\ntotal =\n"));
                QVERIFY(ready(p));
                QTest::qWait(400);
                QTextCursor c(e->document());
                c.movePosition(QTextCursor::End);
                e->setTextCursor(c);
                const Use u = now();
                t.start();
                for (int k = 0; k < 4; ++k)
                    for (QChar ch : typed) QTest::keyClick(e, ch.toLatin1(), {}, 60);
                QVERIFY(ready(p));
                say(QString("typing %1 characters, %2, math %3").arg(typed.size() * 4).arg(big ? "4000 lines" : "a short note").arg(math ? "on" : "off"), u, t.elapsed());
            }
        Editor::look.math = 2;
        w->refreshMath();
        write(p, "x^2 - 5x + 6 = 0\n");
        {
            const Use u = now();
            t.start();
            MathCard* c = answered(p->math()->openCard(0));
            say("opening the answer card", u, t.elapsed());
            CLOSING(c->close());
            QTest::qWait(50);
        }
        finished(p);
        BoardPage* b = w->newBoard();
        Canvas* k = b->canvas();
        QTest::qWait(200);
        k->setTool(Tool::Pen);
        for (const int hand : {0, 2}) {
            Editor::look.handwriting = hand;
            reader::unload();
            w->refreshMath();
            const Use u = now();
            t.start();
            drawOn(k, written("47+18=", {200.0, 160.0 + hand * 100}, 60));
            QTest::qWait(700);
            QVERIFY(QTest::qWaitFor([&] { return !b->math()->working(); }, 5000));
            say(QString("writing 47+18= by hand, reading %1").arg(hand ? "on" : "off"), u, t.elapsed());
        }
        {
            reader::unload();
            QTest::qWait(50);
            const Use u = now();
            t.start();
            reader::strokes(written("3x+4=19", {0, 0}, 40), {});
            say("the small reader: loading it and the first formula", u, t.elapsed());
            const Use v = now();
            t.start();
            for (int i = 0; i < 20; ++i) reader::strokes(written("x^2-5x+6=0", {0, 0}, 40), {});
            say("the small reader: each further formula", v, t.elapsed(), 20);
            reader::unload();
            QTest::qWait(50);
            qInfo("the small reader: gone again, memory %+.1f MB", now().own - u.own);
        }
        {
            QPixmap shot(1920, 1080);
            shot.fill(Qt::white);
            {
                QPainter q(&shot);
                QFont f("Segoe UI");
                f.setPixelSize(20);
                q.setFont(f);
                q.drawText(60, 150, "3x + 4 = 19");
            }
            const auto real = ScreenBox::shots;
            {
                const Use u = now();
                t.start();
                const auto all = real();
                say(QString("taking the picture of %1 screens").arg(all.size()), u, t.elapsed());
            }
            const QPoint corner = w->mapToGlobal(QPoint(0, 0));
            ScreenBox::shots = [=] { return QVector<ScreenBox::Shot>{{QRect(corner, QSize(600, 300)), shot}}; };
            const Use u = now();
            t.start();
            ScreenBox::start(w.get(), false);
            ScreenBox::boxes().first()->choose(QRectF(10, 20, 200, 50));
            MathCard* c = answered(ScreenBox::boxes().first()->card());
            say("reading a box on the screen, until the answer is there", u, t.elapsed());
            CLOSING(c->close());
            QTest::qWait(200);
            ScreenBox::shots = real;
        }
        if (formulamodel::installed()) {
            QImage on(600, 160, QImage::Format_RGB32);
            on.fill(Qt::white);
            QPainter q(&on);
            Engine en;
            q.drawImage(20, 20, MathCard::picture(en.answer("(x^2 - 1)/(sqrt(x) + 1) = 3").problem, 28, Qt::black, 1, false));
            q.end();
            const Use u = now();
            t.start();
            formulamodel::read(on);
            say("the formula model: loading it and the first formula", u, t.elapsed());
            const Use v = now();
            t.start();
            for (int i = 0; i < 5; ++i) formulamodel::read(on);
            say("the formula model: each further formula", v, t.elapsed(), 5);
            formulamodel::unload();
            QTest::qWait(100);
            qInfo("the formula model: gone again, memory %+.1f MB", now().own - u.own);
        }
        {
            QTest::qWait(1500);
            const Use u = now();
            t.start();
            QTest::qWait(5000);
            say("doing nothing for 5 seconds", u, t.elapsed());
        }
        k->board()->setSaved();
    }

    // the real screens, for a second; not part of the usual tests
    void realScreens() {
        if (!qEnvironmentVariableIsSet("FREEPAD_REAL")) QSKIP("covers the screens for a moment");
        auto w = window();
        for (auto* s : QGuiApplication::screens()) {
            QLabel l;
            l.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
            l.setStyleSheet("background: white; color: black;");
            QFont f("Segoe UI");
            f.setPixelSize(24);
            l.setFont(f);
            l.setText("  3x + 4 = 19");
            l.setGeometry(QRect(s->geometry().topLeft() + QPoint(300, 260), QSize(260, 60)));
            l.show();
            QVERIFY(QTest::qWaitForWindowExposed(&l));
            QTest::qWait(250);
            ScreenBox::start(w.get(), false);
            QCOMPARE(ScreenBox::boxes().size(), QGuiApplication::screens().size());
            ScreenBox* b = nullptr;
            for (auto* x : ScreenBox::boxes())
                if (x->geometry().contains(l.geometry().center())) b = x;
            QVERIFY(b);
            QCOMPARE(b->geometry(), s->geometry());
            b->choose(QRectF(l.geometry().adjusted(10, 4, -10, -4).translated(-b->pos())));
            MathCard* c = answered(b->card());
            QVERIFY(c);
            qInfo("%s: %s, %s", qPrintable(s->name()), qPrintable(c->field()->text()), qPrintable(c->answer().text));
            QCOMPARE(c->answer().text, QString("x = 5"));
            QVERIFY(s->geometry().contains(c->geometry()));
            CLOSING(c->close());
            QVERIFY(QTest::qWaitFor([] { return !ScreenBox::running(); }, 2000));
        }
    }

    // real handwriting, from a file; not part of the usual tests
    void readInkFile() {
        const QString f = qEnvironmentVariable("FREEPAD_INK");
        if (f.isEmpty()) QSKIP("only with a file");
        if (qEnvironmentVariableIsSet("FREEPAD_NET")) QVERIFY(reader::useFile(qEnvironmentVariable("FREEPAD_NET")));
        QFile in(f), out(qEnvironmentVariable("FREEPAD_INK_OUT"));
        QVERIFY(in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly));
        QElapsedTimer t;
        t.start();
        int n = 0;
        for (const QByteArray& l : in.readAll().split('\n')) {
            QVector<QPolygonF> strokes;
            for (const auto& s : QJsonDocument::fromJson(l).array()) {
                QPolygonF p;
                for (const auto& q : s.toArray()) p << QPointF(q.toArray()[0].toDouble(), q.toArray()[1].toDouble());
                strokes << p;
            }
            const auto r = reader::strokes(strokes, {});
            out.write(QByteArray::number(r.sure, 'f', 3) + '\t' + QString(r.latex).replace('\n', ' ').toUtf8() + '\n');
            ++n;
        }
        qInfo("%d in %lld ms", n, t.elapsed());
    }

    // how much of what other programs show is read; not part of the usual tests
    void readReal() {
        const QString dir = qEnvironmentVariable("FREEPAD_READ");
        if (dir.isEmpty()) QSKIP("only with pictures");
        if (qEnvironmentVariableIsSet("FREEPAD_NET")) QVERIFY(reader::useFile(qEnvironmentVariable("FREEPAD_NET")));
        if (qEnvironmentVariableIsSet("FREEPAD_FORMULA")) formulamodel::setFolder(qEnvironmentVariable("FREEPAD_FORMULA"));
        const QImage page(dir + "/page.png");
        auto list = [&](const QString& f) {
            QFile x(dir + "/" + f);
            if (!x.open(QIODevice::ReadOnly)) return QJsonArray();
            return QJsonDocument::fromJson(x.readAll()).array();
        };
        const auto formulas = list("formulas.json"), texts = list("texts.json");
        const Options o;
        const char* groups[] = {"KaTeX 16 px", "KaTeX 21 px, dark", "MathML 19 px", "Segoe UI", "Consolas, dark", "Arial", "Times"};
        for (int g = 0; g < 7; ++g) {
            const bool text = g > 2;
            const auto& l = text ? texts : formulas;
            int ok = 0;
            QElapsedTimer t;
            t.start();
            QStringList bad;
            for (int i = 0; i < l.size(); ++i) {
                const QRect r = text ? QRect(i % 3 * 420, i / 3 * 60 + (g - 3) * 240 + 3300, 420, 60) : QRect(i % 3 * 420, i / 3 * 110 + g * 1100, 420, 110);
                const reader::Reading got = reader::picture(page.copy(r), o);
                const QString want = text ? QString() : reader::asText(l[i].toString(), o);
                Engine e1, e2;
                QString a, b;
                if (text) {
                    Found f = find(l[i].toString(), e1);
                    a = e1.answer(f.found ? f.problem : l[i].toString()).text;
                    b = e2.answer(QString(got.text).remove(QRegularExpression("=\\s*$"))).text;
                    if (got.text.contains(QRegularExpression(QStringLiteral("[$€£]")))) b = shown({got.text.endsWith('=') ? got.text : got.text + " ="}, 0);
                    if (l[i].toString().contains('$')) a = shown({l[i].toString()}, 0);
                } else {
                    a = want;
                    b = got.text;
                }
                if (!a.isEmpty() && a == b) ++ok;
                else if (qEnvironmentVariableIsSet("FREEPAD_WORDS") && text) {
                    QStringList w;
                    for (auto& x : winwords::read(page.copy(r))) w << x.text;
                    bad << w.join(" / ");
                } else bad << QString("%1 -> %2 [%3 %4] %5").arg(l[i].toString(), got.text, got.by).arg(got.sure, 0, 'f', 2).arg(got.by == "large" ? got.latex : QString());
            }
            qInfo("%s: %d of %d, %lld ms each", groups[g], ok, int(l.size()), t.elapsed() / l.size());
            for (auto& x : std::as_const(bad)) qInfo("    %s", qPrintable(x));
        }
    }

    void gallery() {
        if (qEnvironmentVariable("FREEPAD_SHOTS").isEmpty()) QSKIP("only for pictures");
        auto w = window();
        w->resize(1100, 720);
        TextPage* p = note(*w);
        write(p, QStringLiteral("Budget for the trip\nHotel 4 * 89.50 =\nTrain 2 * 34.20 =\nFood 25 * 4 =\ntotal =\n\n12.5 % of 80 =\n100 km/h in m/s\nsin(30°) + sqrt(2) =\nx² − 5x + 6 = 0\n2x + 3 > 7\n\na = 12\nb = 3a + 4\nb / 8 =\n\nx + y = 10\nx − y = 4\n\nd/dx sin(x²)\n∫ x·e^x dx\nWhat is 15% of 240?\n"));
        shot(w.get(), "m1");
        MathCard* c = answered(p->math()->openCard(9));
        QVERIFY(c);
        c->showSteps(true);
        QTest::qWait(60);
        shot(w.get(), "m2");
        CLOSING(c->close());
        QTest::qWait(60);
        MathCard::remember(false);
        c = answered(p->math()->openCard(20));
        QVERIFY(c);
        c->showSteps(true);
        shot(w.get(), "m3");
        CLOSING(c->close());
        c = answered(p->math()->openCard(17));
        QVERIFY(c);
        shot(w.get(), "m4");
        CLOSING(c->close());
        w->openPalette("= x^2 = 2");
        QTest::qWait(120);
        shot(w.get(), "m5");
        CLOSING(QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Escape));
        {
            SettingsDialog d(w.get(), "Notes");
            d.show();
            QTest::qWait(200);
            for (auto* s : d.findChildren<QScrollArea*>())
                if (s->isVisible()) s->verticalScrollBar()->setValue(int(s->verticalScrollBar()->maximum() * .7));
            QTest::qWait(60);
            shot(&d, "m6");
        }
        MathCard::remember(false);
        write(p, QStringLiteral("Homework@x² − 5x + 6 = 0@d/dx sin(x²)@∫ x·e^x dx@2x + 3 > 7@@Trip@Hotel 4 * 89.50 =@Train 2 * 34.20 =@Food 25 * 4 =@total =@@Other things@12.5 % of 80 =@100 km/h in m/s@sin(30°) + sqrt(2) =@5 ft 3 in in cm@@a = 12@b = 3a + 4@b / 8 =@@x + y = 10@x − y = 4@").replace('@', QChar(10)));
        c = answered(p->math()->openCard(1));
        c->move(w->mapToGlobal(QPoint(590, 78)));
        QTest::qWait(60);
        shot(w.get(), "math");
        CLOSING(c->close());
        for (const QString id : {"light", "contrast", "contrast_light"}) {
            if (id == "light") theme::set("light", "orange");
            else theme::setOverride(id);
            QTest::qWait(60);
            c = answered(p->math()->openCard(1));
            c->showSteps(true);
            c->move(w->mapToGlobal(QPoint(590, 78)));
            QTest::qWait(60);
            shot(w.get(), "math_" + id);
            CLOSING(c->close());
        }
        theme::setOverride({});
        theme::set("dark", "orange");
        QTest::qWait(60);
        w->resize(400, 420);
        QTest::qWait(100);
        shot(w.get(), "math_small");
        w->resize(1100, 720);
        finished(p);
        w->newBoard();
        auto* b = qobject_cast<BoardPage*>(w->currentPage());
        Canvas* k = b->canvas();
        QTest::qWait(60);
        k->setTool(Tool::Text);
        QTest::mouseClick(k, Qt::LeftButton, {}, QPoint(300, 200));
        QTest::keyClicks(k, "x^2 - 5x + 6 = 0");
        QVERIFY(QTest::qWaitFor([&] { return !b->math()->working(); }, 4000));
        shot(w.get(), "m7");
        MathCard* bc = answered(b->math()->openCard());
        QVERIFY(bc);
        shot(w.get(), "m8");
        CLOSING(moreAction(bc, "Put the graph on the board")->trigger());
        QTest::qWait(100);
        shot(w.get(), "m9");
        k->finishText();
        k->board()->setSaved();
        // by hand
        w->newBoard();
        b = qobject_cast<BoardPage*>(w->currentPage());
        k = b->canvas();
        QTest::qWait(60);
        k->setTool(Tool::Pen);
        Canvas::opt.smoothing = 0;
        Canvas::opt.penSize = 5;
        drawOn(k, written("x^2-5x+6=0", {130, 190}, 62));
        QVERIFY(QTest::qWaitFor([&] { return !b->math()->working(); }, 6000));
        shot(w.get(), "ink");
        MathCard* ic = answered(b->math()->openCard());
        QVERIFY(ic);
        shot(w.get(), "ink_card");
        CLOSING(ic->close());
        k->board()->setSaved();
        // the screen
        QPixmap page(1100, 720);
        page.fill(QColor("#f6f7f9"));
        {
            QPainter q(&page);
            q.fillRect(0, 0, 1100, 64, QColor("#ffffff"));
            QFont f("Segoe UI");
            f.setPixelSize(22);
            q.setFont(f);
            q.setPen(QColor("#222222"));
            q.drawText(40, 42, "Exercises 4 to 6");
            f.setPixelSize(17);
            q.setFont(f);
            q.drawText(40, 130, "4.  Work out the zeros of the function and sketch it:");
            Engine en;
            q.drawImage(80, 150, MathCard::picture(en.answer("x^3 - 6x^2 + 11x - 6 = 0").problem, 30, QColor("#222222"), 1, false));
            q.drawText(40, 260, "5.  Find the value of the integral.");
            q.drawImage(80, 285, MathCard::picture(en.answer("∫_0^2 x^2 dx").problem, 30, QColor("#222222"), 1, false));
            q.drawText(40, 420, "6.  How far does it get in two and a half hours at 60 miles an hour?");
        }
        const auto real = ScreenBox::shots;
        const QPoint corner = w->mapToGlobal(QPoint(0, 0));
        ScreenBox::shots = [=] { return QVector<ScreenBox::Shot>{{QRect(corner, page.size()), page}}; };
        ScreenBox::start(w.get(), false);
        ScreenBox* sb = ScreenBox::boxes().first();
        QTest::qWait(250);
        shot(sb, "screen_before");
        sb->choose(QRectF(70, 145, 330, 50));
        MathCard* sc = answered(sb->card());
        QVERIFY(sc);
        sc->move(sb->mapToGlobal(QPoint(560, 70)));
        QTest::qWait(60);
        QPixmap both = sb->grab();
        {
            QPainter q(&both);
            q.drawPixmap(560, 70, sc->grab());
        }
        both.save(qEnvironmentVariable("FREEPAD_SHOTS") + "/screen.png");
        CLOSING(sc->close());
        ScreenBox::shots = real;
        QTest::qWait(60);
    }
};

int main(int argc, char** argv) {
    AddVectoredExceptionHandler(1, sayWhere);
    QApplication app(argc, argv);
    app.setWindowIcon(QIcon(QStringLiteral(FREEPAD_SOURCE_DIR "/assets/freepad.png")));
    motion::force(0);
    theme::apply(app);
    freshData();
    Stay stay;
    app.installEventFilter(&stay);
    MathTests t;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&t, argc, argv);
}

#include "maths.moc"
