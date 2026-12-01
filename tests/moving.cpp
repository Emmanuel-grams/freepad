// How things move: that they get where they should, that nothing waits for them, and that they can be turned off.
#include "common.h"
#include "crash.h"

#include <QComboBox>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QSplitter>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>

#include "access.h"
#include "appcore.h"
#include "board/templates.h"
#include "motionfx.h"

namespace {
struct Moving {  // for one test
    Moving() {
        access::opt() = access::Options();
        access::opt().contrast = "off";
        motion::force(1);
    }
    ~Moving() {
        motion::force(0);
        access::opt() = access::Options();
        access::opt().contrast = "off";
        access::apply();
    }
};
QList<QWidget*> stages() {
    QList<QWidget*> l;
    for (auto* w : QApplication::allWidgets())
        if (w->objectName() == "stage" && w->isVisible()) l << w;
    return l;
}
bool still(int ms = 3000) { return QTest::qWaitFor([] { return motion::running() == 0 && stages().isEmpty(); }, ms); }
}  // namespace

class MovingTests : public QObject {
    Q_OBJECT
private slots:
    void init() { freshData(); }
    void cleanupTestCase() { delete dataDir; }

    // ------------------------------------------------------------ numbers
    void curves() {
        using motion::Ease;
        for (Ease e : {Ease::Enter, Ease::Move, Ease::Exit, Ease::Fade}) {
            QCOMPARE(motion::eased(e, 0), 0.0);
            QCOMPARE(motion::eased(e, 1), 1.0);
            double last = 0;
            for (int i = 1; i <= 100; ++i) {
                const double v = motion::eased(e, i / 100.0);
                QVERIFY(v >= last - 1e-9 && v <= 1.0001);
                last = v;
            }
        }
        // comes in quickly and settles; leaves slowly and then quickly
        QVERIFY(motion::eased(Ease::Enter, .25) > .65);
        QVERIFY(motion::eased(Ease::Exit, .5) < .5);
        // Windows 11's own: 0,0,0,1 is 3 x^(2/3) - 2 x
        for (double x : {.1, .3, .6, .9}) QVERIFY(qAbs(motion::eased(Ease::Enter, x) - (3 * std::pow(x, 2.0 / 3) - 2 * x)) < .002);
        QCOMPARE(motion::FASTER, 83);
        QCOMPARE(motion::FAST, 167);
        QCOMPARE(motion::NORMAL, 250);
        QCOMPARE(motion::SLOW, 333);
    }

    void values() {
        Moving moving;
        QWidget w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        int calls = 0;
        auto* v = new motion::Value(&w, [&] { ++calls; });
        v->to(1);
        QVERIFY(v->running());
        QCOMPARE(v->now(), 0.0);
        QTest::qWait(60);
        const double mid = v->now();
        QVERIFY(mid > 0 && mid <= 1);
        v->to(0);  // sent back on its way: from where it is
        QVERIFY(qAbs(v->now() - mid) < .2);
        QVERIFY(still());
        QCOMPARE(v->now(), 0.0);
        QVERIFY(calls > 3);
        // off: there at once
        motion::force(0);
        v->to(5);
        QCOMPARE(v->now(), 5.0);
        QVERIFY(!v->running());
        motion::force(1);
        // nothing moves in what can't be seen
        w.hide();
        v->to(9);
        QCOMPARE(v->now(), 9.0);
        // the pace
        access::opt().pace = 60;
        QCOMPARE(motion::ms(250), 150);
        access::opt().pace = 160;
        QCOMPARE(motion::ms(250), 400);
    }

    // ------------------------------------------------------------ pages and panels
    void pagesChange() {
        Moving moving;
        auto w = window();
        QVERIFY(still());
        TextPage* a = note(*w);
        a->editor()->setPlainText("first");
        TextPage* b = w->newCode();
        QCOMPARE(w->currentPage(), static_cast<Page*>(b));  // it is there already
        QVERIFY(!stages().isEmpty());
        QVERIFY(still());
        w->showPage(a);
        QCOMPARE(w->currentPage(), static_cast<Page*>(a));
        QVERIFY(a->isVisible());
        QVERIFY(!stages().isEmpty());
        // typing doesn't wait
        QTest::qWait(60);
        a->editor()->setFocus();
        QTest::keyClick(a->editor(), Qt::Key_X);
        QVERIFY(stages().isEmpty());
        QVERIFY(a->editor()->toPlainText().contains('x'));
        // back and forth, faster than it moves
        for (int i = 0; i < 12; ++i) {
            w->showPage(i % 2 ? static_cast<Page*>(a) : b);
            QTest::qWait(15);
        }
        QVERIFY(stages().size() <= 3);
        QVERIFY(still());
        QCOMPARE(w->currentPage(), static_cast<Page*>(a));
        // closing, also several
        for (int i = 0; i < 4; ++i) w->newNote();
        while (w->pages().size() > 1) {
            Page* p = w->pages().last();
            if (auto* x = qobject_cast<TextPage*>(p)) x->editor()->document()->setModified(false);
            if (!w->closePage(p)) break;
            QTest::qWait(20);
        }
        QVERIFY(still());
        QCOMPARE(w->pages().size(), 1);
        for (auto* p : w->pages())
            if (auto* x = qobject_cast<TextPage*>(p)) x->editor()->document()->setModified(false);
    }

    void panelsSlide() {
        Moving moving;
        auto w = window();
        TextPage* c = w->newNote("Python");
        c->editor()->setPlainText("def f(x):\n    return x\n");
        w->resize(1200, 760);
        QTest::qWait(80);
        w->showSide("outline");
        QVERIFY(still());
        QVERIFY(w->sidebar()->isVisible());
        const QRect there = w->sidebar()->geometry();
        w->showSide({});
        QVERIFY(!w->sidebar()->isVisible());  // at once, the picture of it leaves
        QCOMPARE(stages().size(), 1);
        QTest::qWait(60);
        // half way out, and in again
        w->showSide("outline");
        QVERIFY(w->sidebar()->isVisible());
        QVERIFY(still());
        QCOMPARE(w->sidebar()->geometry(), there);
        w->toggleBottom();
        QVERIFY(w->bottom()->isVisible());
        QVERIFY(still(4000));
        w->toggleBottom();
        QVERIFY(!w->bottom()->isVisible());
        QVERIFY(still());
        // side by side
        w->splitPage();
        QVERIFY(w->isSplit());
        QVERIFY(still());
        w->closeSplit();
        QVERIFY(still());
        QVERIFY(!w->isSplit());
        // find
        c->editor()->setFocus();
        w->command("Find")->trigger();
        QVERIFY(c->findBar()->isVisible());
        QVERIFY(still());
        c->findBar()->closeBar();
        QVERIFY(!c->findBar()->isVisible());
        QVERIFY(still());
        // a splitter must not take the picture for one of its parts
        for (auto* s : w->findChildren<QSplitter*>())
            for (int i = 0; i < s->count(); ++i) QVERIFY(s->widget(i)->objectName() != "stage");
        c->editor()->document()->setModified(false);
    }

    void panelPictures() {
        // what a panel looks like on its way: the right part of the right picture in the right place
        Moving moving;
        auto w = window();
        TextPage* c = w->newNote("Python");
        c->editor()->setPlainText("def f(x):\n    return x\n");
        w->resize(1200, 760);
        w->showSide({});
        QTest::qWait(400);
        QVERIFY(still());
        access::opt().pace = 300;  // slowly
        w->showSide("outline");
        QWidget* s = nullptr;
        QVERIFY(QTest::qWaitFor([&] { return !stages().isEmpty() && (s = stages().first()); }, 1000));
        QTest::qWait(90);
        if (!stages().isEmpty()) {
            const QImage mid = stages().first()->grab().toImage();
            shot(w.get(), "moving_side");
            QVERIFY(!mid.isNull());
        }
        QVERIFY(still(4000));
        shot(w.get(), "moving_side_done");
        w->toggleBottom();
        QTest::qWait(150);
        shot(w.get(), "moving_bottom");
        QVERIFY(still(4000));
        w->newBoard();
        QTest::qWait(130);
        shot(w.get(), "moving_newtab");
        QVERIFY(still(4000));
        w->showPage(c);
        QTest::qWait(120);
        shot(w.get(), "moving_tab");
        QVERIFY(still(4000));
        w->setTheme("light", "blue");
        QTest::qWait(300);
        shot(w.get(), "moving_theme");
        QVERIFY(still(4000));
        w->setTheme("dark", "orange");
        QVERIFY(still(4000));
        w->showStart();
        QTest::qWait(330);
        shot(w.get(), "moving_start");
        QVERIFY(still(5000));
        shot(w.get(), "moving_start_done");
        c->editor()->document()->setModified(false);
    }

    void themeChange() {
        Moving moving;
        auto w = window();
        w->setTheme("dark", "orange");
        QVERIFY(still());
        w->setTheme("light", "orange");
        QCOMPARE(theme::themeId(), QString("light"));
        QCOMPARE(stages().size(), 1);
        QCOMPARE(stages().first()->size(), w->size());
        w->setTheme("dark", "orange");
        w->setTheme("light", "blue");
        QVERIFY(still());
        QCOMPARE(theme::themeId(), QString("light"));
        w->setTheme("dark", "orange");
        QVERIFY(still());
        // the same again: nothing
        w->setTheme("dark", "orange");
        QVERIFY(stages().isEmpty());
    }

    // ------------------------------------------------------------ controls
    void buttons() {
        Moving moving;
        QWidget w;
        w.resize(300, 120);
        auto* b = theme::iconButton("search", "Search", 16, true, &w);
        b->move(20, 20);
        auto* p = new QPushButton("Press", &w);
        p->setGeometry(80, 20, 90, 30);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(50);
        const QImage quiet = w.grab().toImage();
        QEnterEvent in(QPointF(10, 10), QPointF(10, 10), QPointF(10, 10));
        QApplication::sendEvent(b, &in);
        QVERIFY(still());
        QVERIFY(diff(quiet, w.grab().toImage()) > 6);  // it shows that it is pointed at
        QEvent out(QEvent::Leave);
        QApplication::sendEvent(b, &out);
        QVERIFY(still());
        QVERIFY(diff(quiet, w.grab().toImage()) <= 2);
        // chosen
        b->setChecked(true);
        w.grab();
        QVERIFY(still());
        const QImage on = w.grab().toImage();
        QVERIFY(diff(quiet, on) > 8);
        b->setChecked(false);
        w.grab();
        QVERIFY(still());
        // pressed: a ring from where it was pressed; the click itself doesn't wait
        int clicks = 0;
        connect(p, &QPushButton::clicked, this, [&] { ++clicks; });
        QTest::mousePress(p, Qt::LeftButton, {}, QPoint(10, 10));
        QTest::qWait(50);
        QVERIFY(diff(quiet, w.grab().toImage()) > 6);
        QTest::mouseRelease(p, Qt::LeftButton, {}, QPoint(10, 10));
        QCOMPARE(clicks, 1);
        QVERIFY(still());
        // off: as the style sheet has it
        motion::force(0);
        QTest::qWait(20);
        b->setChecked(true);
        QVERIFY(diff(quiet, w.grab().toImage()) > 8);
        motion::force(1);
    }

    void switches() {
        Moving moving;
        QWidget w;
        auto* s = new ToggleSwitch(&w);
        auto* g = new Segmented(&w);
        g->move(0, 40);
        for (const char* x : {"One", "Two", "Three"}) g->addOption(x, QString(x).toLower());
        g->resize(g->sizeHint());
        w.resize(320, 100);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(30);
        bool on = false;
        connect(s, &QAbstractButton::toggled, this, [&](bool x) { on = x; });
        QTest::mouseClick(s, Qt::LeftButton);
        QVERIFY(on);  // at once
        QVERIFY(still());
        g->grab();
        g->setCurrent("three");
        QCOMPARE(g->current(), QString("three"));
        QVERIFY(motion::running() > 0);
        g->setCurrent("one");
        QVERIFY(still());
        QCOMPARE(g->current(), QString("one"));
    }

    void marks() {
        Moving moving;
        QWidget w;
        w.resize(60, 400);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* m = new motion::SlideMark(&w, Qt::Vertical);
        m->moveTo(QRect(1, 20, 3, 20));
        QVERIFY(still());
        const QImage a = w.grab().toImage();
        QCOMPARE(a.pixelColor(int(2 * w.devicePixelRatioF()), int(30 * w.devicePixelRatioF())), theme::t().accent);
        m->moveTo(QRect(1, 220, 3, 20));
        QTest::qWait(70);
        m->moveTo(QRect(1, 120, 3, 20));
        QVERIFY(still());
        const QImage b = w.grab().toImage();
        const double k = w.devicePixelRatioF();
        QCOMPARE(b.pixelColor(int(2 * k), int(130 * k)), theme::t().accent);
        QVERIFY(b.pixelColor(int(2 * k), int(30 * k)) != theme::t().accent);
        m->moveTo({});
        QVERIFY(still());
        QVERIFY(w.grab().toImage().pixelColor(int(2 * k), int(130 * k)) != theme::t().accent);
    }

    void tabs() {
        Moving moving;
        auto w = window();
        QVERIFY(still());
        auto* bar = w->findChild<QTabBar*>("tabs");
        w->newNote();
        w->newNote();
        QVERIFY(still());
        QCOMPARE(bar->count(), 3);
        // the chosen one can be told by its background
        auto under = [&](int i) {
            const QImage img = bar->grab().toImage();
            const QRect r = bar->tabRect(i);
            return img.pixelColor(int((r.center().x()) * bar->devicePixelRatioF()), int((r.top() + 9) * bar->devicePixelRatioF()));
        };
        QVERIFY(under(2) != under(0));
        const QColor chosen = under(2), other = under(0);
        bar->setCurrentIndex(0);
        bar->grab();
        QVERIFY(still());
        QCOMPARE(under(0), chosen);
        QCOMPARE(under(2), other);
        // dragging a tab
        const QPoint from = bar->tabRect(0).center(), to = bar->tabRect(2).center();
        QTest::mousePress(bar, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 10; ++i) QTest::mouseMove(bar, from + (to - from) * i / 10, 10);
        QCOMPARE(bar->property("plain").toBool(), true);
        QTest::mouseRelease(bar, Qt::LeftButton, {}, to);
        QTRY_COMPARE(bar->property("plain").toBool(), false);
        QVERIFY(still());
        QCOMPARE(bar->currentIndex(), 2);
        QCOMPARE(under(2), chosen);
    }

    void wheelScrolls() {
        Moving moving;
        auto w = window();
        SettingsDialog d(w.get(), "Accessibility");
        d.show();
        QVERIFY(QTest::qWaitForWindowExposed(&d));
        QVERIFY(still());
        auto* area = qobject_cast<QScrollArea*>(d.findChild<QStackedWidget*>()->currentWidget());
        QVERIFY(area);
        auto* bar = area->verticalScrollBar();
        auto turn = [&](int notches) {
            const QPointF at(area->viewport()->width() - 5, 40);
            QWheelEvent e(at, area->viewport()->mapToGlobal(at), {}, QPoint(0, 120 * notches), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(area->viewport(), &e);
        };
        turn(-1);
        QVERIFY(bar->value() < 20);  // on its way
        QVERIFY(still());
        const int one = bar->value();
        QVERIFY(one >= 40);
        turn(-1);
        turn(-1);
        turn(-1);
        QVERIFY(still());
        QVERIFY(qAbs(bar->value() - 4 * one) <= 3);  // every notch counts
        turn(-1);
        QTest::qWait(30);
        turn(1);  // and back
        QVERIFY(still());
        QVERIFY(qAbs(bar->value() - 4 * one) <= 3);
        for (int i = 0; i < 80; ++i) turn(-1);
        QVERIFY(still());
        QCOMPARE(bar->value(), bar->maximum());
    }

    void menusAppear() {
        Moving moving;
        auto w = window();
        QMenu m;
        m.addAction("One");
        m.addAction("Two");
        const QPoint at = w->screen()->availableGeometry().center() - QPoint(200, 100);
        m.popup(at);
        QVERIFY(m.isVisible());
        QTRY_VERIFY(m.windowOpacity() > .99);
        QTRY_COMPARE(m.pos(), at);
        QTRY_COMPARE(m.pos(), at);
        // closed on its way and opened again
        m.hide();
        m.popup(at + QPoint(50, 0));
        QTest::qWait(20);
        m.hide();
        m.popup(at + QPoint(90, 30));
        QTest::qWait(400);
        QCOMPARE(m.pos(), at + QPoint(90, 30));
        QCOMPARE(m.windowOpacity(), 1.0);
        m.hide();
        w->openPalette(">");
        QVERIFY(w->palettePopup()->isVisible());
        QTest::qWait(400);
        QCOMPARE(w->palettePopup()->windowOpacity(), 1.0);
        auto* field = w->palettePopup()->findChild<QLineEdit*>();
        for (int i = 0; i < 5; ++i) QTest::keyClick(field, Qt::Key_Down);
        QTest::qWait(250);
        shot(w.get(), "moving_palette");
        w->palettePopup()->hide();
    }

    // ------------------------------------------------------------ text and boards
    void caretGlides() {
        Moving moving;
        auto w = window();
        w->activateWindow();
        if (!QTest::qWaitForWindowActive(w.get(), 2000)) QSKIP("another program is in front");
        Editor* e = note(*w)->editor();
        e->applyLook();
        e->setFocus();
        auto* caret = e->viewport()->findChild<QWidget*>("glideCaret");
        QVERIFY(caret);
        QTest::keyClicks(e, "hello world");
        QTRY_VERIFY(caret->isVisible());
        QCOMPARE(e->cursorWidth(), 0);  // only one of them
        QVERIFY(still());
        auto there = [&] { return caret->geometry() == QRect(e->cursorRect().topLeft(), QSize(access::opt().caret, e->cursorRect().height())); };
        QTRY_VERIFY(there());
        QTest::keyClick(e, Qt::Key_Home);
        QVERIFY(!there() || !motion::running());
        QTRY_VERIFY(there());
        QCOMPARE(caret->geometry().x(), e->cursorRect().x());
        // many lines: it stays with the text when that scrolls
        for (int i = 0; i < 120; ++i) e->insertPlainText(QString("line %1\n").arg(i));
        QTest::qWait(150);
        QTRY_VERIFY(there());
        e->verticalScrollBar()->setValue(20);
        QTRY_VERIFY(there());
        e->verticalScrollBar()->setValue(e->verticalScrollBar()->maximum());
        QTRY_VERIFY(there());
        // thicker, and switched off
        access::opt().caret = 6;
        e->applyLook();
        QTRY_VERIFY(there());
        access::opt().glide = false;
        e->applyLook();
        QVERIFY(!caret->isVisible());
        QCOMPARE(e->cursorWidth(), 6);
        access::opt().glide = true;
        e->applyLook();
        QCOMPARE(e->cursorWidth(), 0);
        motion::force(0);
        e->applyLook();
        QCOMPARE(e->cursorWidth(), 6);
        motion::force(1);
        // overwriting shows what it overwrites
        e->setOverwriteMode(true);
        e->applyLook();
        QVERIFY(e->cursorWidth() > 0);
        e->setOverwriteMode(false);
        e->document()->setModified(false);
    }

    void boardGlides() {
        Moving moving;
        auto w = window();
        BoardPage* b = w->newBoard();
        w->resize(1200, 800);
        QTest::qWait(120);
        QVERIFY(still());
        Canvas* c = b->canvas();
        c->insertItems(templates::make("kanban", b->board()->state().background), "Template");
        QVERIFY(still());
        const double before = c->zoom();
        c->zoomStep(true, true);
        QVERIFY(qAbs(c->zoom() - before) < .05);  // on its way
        c->zoomStep(true, true);                  // adds up
        QVERIFY(still());
        QVERIFY(qAbs(c->zoom() - before * 1.25 * 1.25) < .03);
        // what is under the anchor stays there, all the way
        const QPointF at(400, 300), world = c->toWorld(at);
        c->setZoom(c->zoom() * 2, at);
        for (int i = 0; i < 8; ++i) {
            QTest::qWait(18);
            const QPointF d = c->toWidget(world) - at;
            QVERIFY2(std::hypot(d.x(), d.y()) < 2.5, qPrintable(QString("%1 %2").arg(d.x()).arg(d.y())));
        }
        QVERIFY(still());
        c->fitContent();
        QTest::qWait(40);
        // somebody takes the board in hand meanwhile
        c->setTool(Tool::Hand);
        QTest::mousePress(c, Qt::LeftButton, {}, QPoint(500, 400));
        QTest::mouseMove(c, QPoint(520, 430));
        const double z = c->zoom();
        QTest::qWait(250);
        QCOMPARE(c->zoom(), z);
        QTest::mouseRelease(c, Qt::LeftButton, {}, QPoint(520, 430));
        c->fitContent();
        QVERIFY(still());
        const QImage fitted = c->grabVisible();
        c->zoomStep(false, true);
        QVERIFY(still());
        c->fitContent();
        QVERIFY(still());
        QVERIFY(diff(fitted, c->grabVisible()) < 60);  // sharp again, not the stretched picture
        c->setTool(Tool::Text);
        c->setTool(Tool::Pen);
        QVERIFY(still());
        for (Tool x : {Tool::Select, Tool::Pen, Tool::Eraser, Tool::Text, Tool::Hand, Tool::Shape}) {
            c->setTool(x);
            QTest::qWait(25);
        }
        QTest::qWait(60);
        QVERIFY(still());
        for (auto* f : b->findChildren<FloatingPanel*>()) QVERIFY(f->mask().isEmpty());  // all of every bar can be seen again
    }

    void windowGlides() {
        Moving moving;
        auto w = window();
        w->resize(900, 600);
        QTest::qWait(80);
        QVERIFY(still());
        CornerDock* d = w->dock();
        const winapi::Monitor m = winapi::monitorOf(w->winId());
        const QRect start = winapi::visibleRect(w->winId());
        d->setSizeKey("medium");
        d->dock(Corner::BottomRight);
        QCOMPARE(d->corner(), Corner::BottomRight);
        const QRect goal = d->targetRect(Corner::BottomRight, m);
        QTest::qWait(90);
        const QRect mid = winapi::visibleRect(w->winId());
        QVERIFY(mid != goal);  // on its way
        QTRY_COMPARE(winapi::visibleRect(w->winId()), goal);
        // sent elsewhere before it is there
        d->dock(Corner::TopLeft);
        QTest::qWait(60);
        d->dock(Corner::TopRight);
        QTest::qWait(60);
        d->setSizeKey("small");
        QTRY_COMPARE(winapi::visibleRect(w->winId()), d->targetRect(Corner::TopRight, m));
        QVERIFY(still());
        QCOMPARE(winapi::visibleRect(w->winId()), d->targetRect(Corner::TopRight, m));
        d->undock();
        QTRY_COMPARE(winapi::visibleRect(w->winId()), start);
        // undone while it was still going there: back to where it came from, not to somewhere in between
        d->dock(Corner::BottomLeft);
        QTest::qWait(70);
        d->undock();
        QTRY_COMPARE(winapi::visibleRect(w->winId()), start);
        d->dock(Corner::BottomLeft);
        QTest::qWait(30);
        d->undock();
        QTest::qWait(30);
        d->dock(Corner::TopLeft);
        QTest::qWait(30);
        d->undock();
        QTRY_COMPARE(winapi::visibleRect(w->winId()), start);
        QVERIFY(still());
        for (auto* p : w->pages())
            if (auto* x = qobject_cast<TextPage*>(p)) x->editor()->document()->setModified(false);
    }

    void film() {  // frames of everything, for a moving picture
        const QString dir = qEnvironmentVariable("FREEPAD_FILM");
        if (dir.isEmpty()) QSKIP("set FREEPAD_FILM to a folder");
        Moving moving;
        auto w = window();
        w->resize(960, 600);
        QTest::qWait(200);
        int n = 0;
        auto shoot = [&](int ms) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms) {
                QElapsedTimer f;
                f.start();
                QPixmap pm = w->grab();
                for (auto* x : QApplication::topLevelWidgets())
                    if (x != w.get() && x->isVisible() && (x->windowType() == Qt::Popup || x->windowType() == Qt::Tool || x->inherits("QDialog"))) {
                        QPainter p(&pm);
                        p.setOpacity(x->windowOpacity());
                        p.drawPixmap(w->mapFromGlobal(x->mapToGlobal(QPoint(0, 0))), x->grab());
                    }
                pm.save(QString("%1/f%2.png").arg(dir).arg(n++, 4, 10, QChar('0')), "PNG", 90);
                QTest::qWait(qMax(1, 25 - int(f.elapsed())));
            }
        };
        access::opt().pace = 190;  // slow enough for pictures
        w->showStart();
        shoot(1500);
        TextPage* c = w->newNote("Python");
        c->editor()->setPlainText("import math\n\n\ndef area(r):\n    return math.pi * r ** 2\n\n\nfor r in range(4):\n    print(r, area(r))\n");
        shoot(1000);
        w->showSide(w->sidebar()->isVisible() ? "" : "outline");
        shoot(800);
        w->showSide("outline");
        shoot(800);
        w->openPalette(">");
        shoot(500);
        auto* field = w->palettePopup()->findChild<QLineEdit*>();
        for (int i = 0; i < 4; ++i) {
            QTest::keyClick(field, Qt::Key_Down);
            shoot(200);
        }
        w->palettePopup()->hide();
        BoardPage* b = w->newBoard();
        shoot(800);
        b->canvas()->insertItems(templates::make("kanban", b->board()->state().background), "Template");
        shoot(900);
        b->canvas()->zoomStep(true, true);
        shoot(300);
        b->canvas()->fitContent();
        shoot(600);
        b->toggleLayers();
        shoot(600);
        b->toggleLayers();
        shoot(600);
        w->setTheme("light", "blue");
        shoot(1000);
        w->setTheme("dark", "orange");
        shoot(1000);
        c->editor()->document()->setModified(false);
    }

    // ------------------------------------------------------------ the switch
    void canBeTurnedOff() {
        Moving moving;
        auto w = window();
        motion::force(-1);
        access::opt().reduceMotion = true;
        access::apply();
        QVERIFY(!motion::on());
        QVERIFY(still());
        w->newNote();
        w->showStart();
        w->setTheme("light", "orange");
        QVERIFY(stages().isEmpty());
        QCOMPARE(motion::running(), 0);
        w->setTheme("dark", "orange");
        access::opt().reduceMotion = false;
        access::apply();
        if (!access::motion()) QSKIP("Windows' own animations are off here");
        QVERIFY(motion::on());
        // in the settings, in both places
        SettingsDialog d(w.get());
        d.show();
        QTest::qWait(400);
        Segmented* an = nullptr;
        for (auto* s : d.findChildren<Segmented*>())
            if (s->texts().contains("Relaxed")) an = s;
        QVERIFY(an);
        emit an->picked("off");
        QVERIFY(access::opt().reduceMotion);
        QVERIFY(!motion::on());
        d.showPage("Accessibility");
        ToggleSwitch* less = nullptr;
        for (auto* t : d.findChildren<ToggleSwitch*>())
            if (t->accessibleName() == "Less motion") less = t;
        QVERIFY(less && less->isChecked());
        less->click();
        QVERIFY(motion::on());
        QCOMPARE(an->current(), QString("100"));
        emit an->picked("160");
        QCOMPARE(access::opt().pace, 160);
        access::Options kept = access::opt();
        access::load(AppCore::get()->settings());
        QCOMPARE(access::opt().pace, 160);
        Q_UNUSED(kept);
    }

    void nothingMovesWhenIdle() {
        Moving moving;
        auto w = window();
        w->newCode();
        w->newBoard();
        w->showStart();
        QTest::qWait(900);
        QVERIFY(still());
        // no frames, no timers of ours
        int paints = 0;
        struct Count : QObject {
            int* n;
            bool eventFilter(QObject*, QEvent* e) override {
                *n += e->type() == QEvent::Paint;
                return false;
            }
        } count;
        count.n = &paints;
        qApp->installEventFilter(&count);
        QTest::qWait(700);
        qApp->removeEventFilter(&count);
        QVERIFY2(paints <= 4, qPrintable(QString::number(paints)));
    }

    void busyLine() {
        Moving moving;
        QWidget w;
        w.resize(300, 40);
        auto* b = new motion::BusyLine(&w);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QCOMPARE(b->geometry(), QRect(0, 38, 300, 2));
        b->setBusy(true);
        QTest::qWait(300);
        const QImage a = b->grab().toImage();
        QTest::qWait(120);
        QVERIFY(diff(a, b->grab().toImage()) > 3);
        b->setBusy(false);
        QVERIFY(still());
        w.resize(200, 60);
        QCOMPARE(b->geometry(), QRect(0, 58, 200, 2));
    }

    // ------------------------------------------------------------ quick enough
    void frames() {
        Moving moving;
        auto w = window();
        w->resize(1600, 960);
        TextPage* a = note(*w);
        QString text;
        for (int i = 0; i < 400; ++i) text += "Some words of a note, line " + QString::number(i) + "\n";
        a->editor()->setPlainText(text);
        TextPage* c = w->newNote("Python");
        QString code;
        for (int i = 0; i < 400; ++i) code += QString("def f%1(x):\n    return x * %1  # comment\n").arg(i);
        c->editor()->setPlainText(code);
        QTest::qWait(600);
        QVERIFY(still());
        struct Clock : QObject {
            QList<qint64> at;
            QElapsedTimer t;
            bool eventFilter(QObject* o, QEvent* e) override {
                if (e->type() == QEvent::Paint && o->objectName() == "stage") at << t.elapsed();
                return false;
            }
        } clock;
        clock.t.start();
        qApp->installEventFilter(&clock);
        QElapsedTimer t;
        qint64 start = 0;
        QList<qint64> gaps;
        for (int i = 0; i < 6; ++i) {
            t.restart();
            w->showPage(i % 2 ? static_cast<Page*>(c) : a);
            start = qMax(start, t.elapsed());
            clock.at.clear();
            still();
            for (int k = 1; k < clock.at.size(); ++k) gaps << clock.at[k] - clock.at[k - 1];
        }
        for (int i = 0; i < 4; ++i) {
            clock.at.clear();
            w->showSide(i % 2 ? "outline" : "");
            still();
            for (int k = 1; k < clock.at.size(); ++k) gaps << clock.at[k] - clock.at[k - 1];
        }
        qApp->removeEventFilter(&clock);
        std::sort(gaps.begin(), gaps.end());
        QVERIFY(gaps.size() > 20);
        qInfo("switching takes %lld ms at most; %d frames, %lld ms in the middle, %lld ms for 95 of 100, %lld at worst", start, int(gaps.size()), gaps[gaps.size() / 2], gaps[int(gaps.size() * .95)], gaps.last());
        QVERIFY(gaps[gaps.size() / 2] <= 45);  // other programs take their share
        QVERIFY(start < 150);
        a->editor()->document()->setModified(false);
        c->editor()->document()->setModified(false);
    }
};

int main(int argc, char** argv) {
    AddVectoredExceptionHandler(1, sayWhere);
    QApplication app(argc, argv);
    app.setWindowIcon(QIcon(QStringLiteral(FREEPAD_SOURCE_DIR "/assets/freepad.png")));
    motion::force(0);
    theme::apply(app);
    freshData();
    MovingTests t;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&t, argc, argv);
}

#include "moving.moc"
