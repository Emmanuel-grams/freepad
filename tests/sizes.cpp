// Whatever opens, expands or gets bigger goes back to the size and place it had.
#include "common.h"

#include <QComboBox>
#include <QSplitter>

#include "board/boardfind.h"
#include "board/effectsdialog.h"
#include "math/mathcard.h"
#include "math/notemath.h"
#include "pdf/pdfpage.h"
#include "pdf/pdfpanels.h"

namespace {
// what is seen of a window: each visible part, where it is
using Places = QMap<QString, QRect>;

Places places(QWidget* top) {
    Places l;
    QMap<QString, int> count;
    std::function<void(QWidget*, const QString&)> walk = [&](QWidget* w, const QString& path) {
        for (QObject* o : w->children()) {
            auto* c = qobject_cast<QWidget*>(o);
            if (!c || c->isWindow() || !c->isVisible()) continue;
            const QString cls = c->metaObject()->className();
            // these come and go, or move, on their own
            if (cls == "Toast" || cls == "GlideCaret" || cls == "SlideMark" || cls == "motion::SlideMark" || cls == "motion::Stage" || cls == "BusyLine" || cls == "QScrollBar" || cls.contains("Flash")) continue;
            QString p = path + "/" + cls + (c->objectName().isEmpty() ? QString() : "#" + c->objectName());
            p += QString(":%1").arg(count[p]++);
            l[p] = c->geometry();
            if (cls != "QStatusBar" && cls != "QTabBar") walk(c, p);  // what it says is as long as it is; the tabs may be scrolled
        }
    };
    l["window"] = top->geometry();
    walk(top, {});
    return l;
}

QString differs(const Places& a, const Places& b) {
    QStringList l;
    for (auto i = a.begin(); i != a.end(); ++i) {
        if (!b.contains(i.key())) l << "gone: " + i.key();
        else if (b[i.key()] != i.value())
            l << QString("%1: %2,%3 %4x%5 -> %6,%7 %8x%9").arg(i.key()).arg(i->x()).arg(i->y()).arg(i->width()).arg(i->height()).arg(b[i.key()].x()).arg(b[i.key()].y()).arg(b[i.key()].width()).arg(b[i.key()].height());
    }
    for (auto i = b.begin(); i != b.end(); ++i)
        if (!a.contains(i.key())) l << "new: " + i.key();
    if (l.size() > 6) l = l.mid(0, 6) << QString("and %1 more").arg(l.size() - 6);
    return l.join("\n    ");
}

void settle(int ms = 120) {
    QTest::qWait(ms);
    QApplication::sendPostedEvents();
    QTest::qWait(30);
}

}  // namespace

class SizesTests : public QObject {
    Q_OBJECT
    QStringList wrong_;

    // there and back again
    void trip(QWidget* top, const QString& name, const std::function<void()>& there, const std::function<void()>& back, int ms = 120, bool mustChange = true) {
        settle(ms);
        const Places a = places(top);
        there();
        settle(ms);
        const Places m = places(top);
        back();
        settle(ms);
        const Places b = places(top);
        if (mustChange && a == m) wrong_ << name + ": nothing happened";
        if (a != b) wrong_ << name + ":\n    " + differs(a, b);
    }

    void verdict() {
        const QStringList l = wrong_;
        wrong_.clear();
        QVERIFY2(l.isEmpty(), qPrintable("\n  " + l.join("\n  ")));
    }

    std::unique_ptr<MainWindow> ide(const QSize& size) {
        auto w = window();
        auto* p = w->newNote("Python");
        p->editor()->setPlainText("def a():\n    return 1\n\ndef b():\n    return a() + 1\n\nprint(b())\n");
        p->editor()->document()->setModified(false);
        w->move(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(30, 30));
        w->resize(size);
        w->showSide({});
        settle(900);  // the outline and the language's helper take a moment
        return w;
    }

private slots:
    void init() {
        freshData();
        wrong_.clear();
    }

    // the box for finding, with and without its second line
    void findBox_data() {
        QTest::addColumn<QSize>("size");
        QTest::newRow("big") << QSize(1100, 700);
        QTest::newRow("middle") << QSize(720, 520);
        QTest::newRow("small") << QSize(430, 380);
    }
    void findBox() {
        QFETCH(QSize, size);
        auto w = ide(size);
        auto* p = note(*w);
        auto* f = p->findBar();
        auto* more = f->findChild<QToolButton*>();  // the first one shows the second line
        trip(w.get(), "find", [&] { f->open(false); }, [&] { f->closeBar(); });
        f->open(false);
        settle();
        const QRect one = f->geometry();
        {  // and it doesn't keep on laying itself out
            struct Count : QObject {
                int n = 0;
                bool eventFilter(QObject*, QEvent* e) override { return n += e->type() == QEvent::LayoutRequest, false; }
            } count;
            f->body()->installEventFilter(&count);
            f->installEventFilter(&count);
            more->setChecked(true);
            more->setChecked(false);
            settle(400);
            QVERIFY2(count.n < 20, qPrintable(QString::number(count.n)));
        }
        for (int k = 0; k < 3; ++k) {
            more->setChecked(true);
            settle();
            QVERIFY(f->height() > one.height() + 20);
            QCOMPARE(f->width(), one.width());
            more->setChecked(false);
            QCOMPARE(f->geometry(), one);  // at once, not only when something else happens
            settle();
            QCOMPARE(f->geometry(), one);
        }
        trip(w.get(), "replace by its key, then collapsed", [&] { f->open(true); }, [&] { more->setChecked(false); });
        // and the window around it
        trip(w.get(), "maximized with find", [&] { w->showMaximized(); }, [&] { w->showNormal(); }, 400);
        more->setChecked(true);
        trip(w.get(), "maximized with replace", [&] { w->showMaximized(); }, [&] { w->showNormal(); }, 400);
        trip(w.get(), "full screen with replace", [&] { trigger(*w, "Full screen"); }, [&] { trigger(*w, "Full screen"); }, 500);
        trip(w.get(), "wider with replace", [&] { w->resize(size + QSize(160, 90)); }, [&] { w->resize(size); });
        more->setChecked(false);
        settle();
        QCOMPARE(f->geometry(), one);
        // collapsed while the window is bigger
        more->setChecked(true);
        w->showMaximized();
        settle(400);
        more->setChecked(false);
        settle();
        w->showNormal();
        settle(400);
        QCOMPARE(f->geometry(), one);
        // closed while it is expanded: as big the next time as when it was left
        more->setChecked(true);
        settle();
        const QRect two = f->geometry();
        f->closeBar();
        settle();
        f->open(false);
        settle();
        QCOMPARE(f->geometry(), two);
        more->setChecked(false);
        QCOMPARE(f->geometry(), one);
        verdict();
    }

    void panels_data() { findBox_data(); }
    void panels() {
        QFETCH(QSize, size);
        auto w = ide(size);
        for (const char* n : {"Files", "Outline", "Source control", "Debug panel", "Tests", "Assistant", "All notes", "Terminal and problems", "Side panel", "Word wrap", "Menu bar", "Status bar"})
            trip(w.get(), n, [&] { trigger(*w, n); }, [&] { trigger(*w, n); }, 160, false);
        trip(w.get(), "Split right", [&] { trigger(*w, "Split right"); }, [&] { trigger(*w, "Close split"); }, 200);
        trip(w.get(), "Split down", [&] { trigger(*w, "Split down"); }, [&] { trigger(*w, "Close split"); }, 200);
        trip(w.get(), "Full screen", [&] { trigger(*w, "Full screen"); }, [&] { trigger(*w, "Full screen"); }, 500);
        trip(w.get(), "maximized", [&] { w->showMaximized(); }, [&] { w->showNormal(); }, 400);
        trip(w.get(), "small and back", [&] { w->resize(360, 300); }, [&] { w->resize(size); }, 200, size.width() > 400);
        trip(w.get(), "zoom", [&] { w->currentPage()->zoomIn(); w->currentPage()->zoomIn(); }, [&] { w->currentPage()->zoomReset(); }, 120, false);
        // the same with everything open, as wide as somebody made it
        trigger(*w, "Files");
        trigger(*w, "Terminal and problems");
        settle(300);
        if (size.width() > 1000) {
            QSplitter* h = nullptr;
            for (auto* s : w->findChildren<QSplitter*>())
                if (s->indexOf(w->sidebar()) == 0) h = s;
            QVERIFY(h);
            h->setSizes({310, h->width() - 310});
            emit h->splitterMoved(310, 1);
            settle();
            QVERIFY(qAbs(w->sidebar()->width() - 310) < 3);
        }
        trip(w.get(), "all open: full screen", [&] { trigger(*w, "Full screen"); }, [&] { trigger(*w, "Full screen"); }, 500);
        trip(w.get(), "all open: maximized", [&] { w->showMaximized(); }, [&] { w->showNormal(); }, 400);
        trip(w.get(), "all open: bigger", [&] { w->resize(size + QSize(300, 200)); }, [&] { w->resize(size); }, 200);
        trip(w.get(), "all open: small and back", [&] { w->resize(360, 300); }, [&] { w->resize(size); }, 200, size.width() > 400);
        trip(w.get(), "all open: small corner", [&] { w->dock()->setSizeKey("mini"); w->dock()->dock(Corner::TopRight); }, [&] { w->dock()->undock(); }, 400);
        trip(w.get(), "all open: side panel", [&] { trigger(*w, "Side panel"); }, [&] { trigger(*w, "Side panel"); }, 200, false);
        trip(w.get(), "all open: bottom", [&] { trigger(*w, "Terminal and problems"); }, [&] { trigger(*w, "Terminal and problems"); }, 200, false);
        trip(w.get(), "all open: find", [&] { note(*w)->findBar()->open(true); }, [&] { note(*w)->findBar()->closeBar(); });
        trip(w.get(), "all open: another tab", [&] { w->newNote(); }, [&] { w->closePage(w->currentPage()); }, 200, false);
        verdict();
    }

    void searchPanel() {
        auto w = ide({1100, 700});
        trigger(*w, "Find in all files…");
        settle(200);
        auto* s = w->searchPanel();
        QVERIFY(s->isVisible());
        for (auto* b : s->findChildren<QToolButton*>()) {
            if (!b->isCheckable() || !b->isVisible()) continue;
            trip(w.get(), "search: " + b->toolTip(), [&] { b->setChecked(!b->isChecked()); }, [&] { b->setChecked(!b->isChecked()); }, 120, false);
        }
        verdict();
    }

    // closed and opened again
    void nextTime() {
        for (int how = 0; how < 4; ++how) {
            QRect normal, now;
            {
                auto w = ide({870, 590});
                normal = w->geometry();
                if (how == 1) w->showMaximized();
                if (how == 2) {
                    w->dock()->setSizeKey("small");
                    w->dock()->dock(Corner::BottomLeft);
                }
                if (how == 3) trigger(*w, "Full screen");
                settle(500);
                now = w->geometry();
                w->close();
            }
            auto w = window();
            settle(500);
            QVERIFY2(w->geometry() == now, qPrintable(QString("%1: %2x%3, was %4x%5").arg(how).arg(w->width()).arg(w->height()).arg(now.width()).arg(now.height())));
            if (how == 1) w->showNormal();
            if (how == 2) w->dock()->undock();
            if (how == 3) trigger(*w, "Full screen");
            settle(500);
            QVERIFY2(w->size() == normal.size() && (w->pos() - normal.topLeft()).manhattanLength() < 4, qPrintable(QString("%1, normal again: %2x%3, was %4x%5").arg(how).arg(w->width()).arg(w->height()).arg(normal.width()).arg(normal.height())));
            w->close();
        }
    }

    void otherMonitor() {
        if (winapi::monitors().size() < 2) QSKIP("one monitor");
        auto w = ide({870, 590});
        trip(w.get(), "other monitor", [&] { w->dock()->nextMonitor(); }, [&] { w->dock()->nextMonitor(); }, 600);
        w->showMaximized();
        settle(400);
        trip(w.get(), "other monitor, maximized", [&] { w->dock()->nextMonitor(); }, [&] { w->dock()->nextMonitor(); }, 700);
        QVERIFY(w->isMaximized());
        verdict();
    }

    // minimized, and brought back by something else than the taskbar
    void minimized() {
        auto w = ide({870, 590});
        trip(w.get(), "minimized", [&] { w->showMinimized(); }, [&] { w->bringToFront(); }, 500, false);
        w->showMaximized();
        settle(400);
        trip(w.get(), "minimized when maximized", [&] { w->showMinimized(); }, [&] { w->bringToFront(); }, 500, false);
        QVERIFY(w->isMaximized());
        verdict();
    }

    // pulled out of a corner
    void pulledOut() {
        auto w = ide({870, 590});
        const QRect normal = w->geometry();
        w->dock()->setSizeKey("small");
        w->dock()->dock(Corner::BottomRight);
        settle(400);
        QVERIFY(w->width() < normal.width());
        const HWND h = reinterpret_cast<HWND>(w->winId());
        const winapi::Monitor m = winapi::monitorOf(w->winId());
        SendMessageW(h, WM_ENTERSIZEMOVE, 0, 0);
        SetWindowPos(h, nullptr, m.work.left() + 120, m.work.top() + 110, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(h, WM_EXITSIZEMOVE, 0, 0);
        settle(400);
        QCOMPARE(w->dock()->corner(), Corner::None);
        QCOMPARE(w->size(), normal.size());
        QVERIFY(m.work.contains(winapi::visibleRect(w->winId())));
    }

    // a window that was maximized before, or in a corner
    void fromMaximized() {
        auto w = ide({900, 600});
        const QRect normal = w->geometry();
        w->showMaximized();
        settle(400);
        const QRect big = w->geometry();
        trigger(*w, "Full screen");
        settle(500);
        QVERIFY(w->isFullScreen());
        trigger(*w, "Full screen");
        settle(500);
        QVERIFY(w->isMaximized());
        QCOMPARE(w->geometry(), big);
        // into a corner and out of it
        w->dock()->setSizeKey("small");
        w->dock()->dock(Corner::BottomRight);
        settle(400);
        QVERIFY(!w->isMaximized());
        QVERIFY(w->width() < big.width() / 2);
        w->dock()->undock();
        settle(500);
        QVERIFY(w->isMaximized());
        QCOMPARE(w->geometry(), big);
        w->showNormal();
        settle(400);
        QCOMPARE(w->geometry(), normal);
    }

    void corners() {
        auto w = ide({900, 600});
        note(*w)->findBar()->open(false);
        for (const char* key : {"mini", "small", "medium", "quarter", "tall", "wide", "fit", "keep"}) {
            w->dock()->setSizeKey(key);
            trip(w.get(), QString("corner, ") + key, [&] { w->dock()->dock(Corner::TopRight); }, [&] { w->dock()->undock(); }, 350);
        }
        w->dock()->setSizeKey("small");
        w->dock()->dock(Corner::TopLeft);
        settle(300);
        trip(w.get(), "in a corner: maximized", [&] { w->showMaximized(); }, [&] { w->showNormal(); }, 450);
        trip(w.get(), "in a corner: full screen", [&] { trigger(*w, "Full screen"); }, [&] { trigger(*w, "Full screen"); }, 550);
        trip(w.get(), "in a corner: minimized", [&] { w->showMinimized(); }, [&] { w->showNormal(); }, 500, false);
        trip(w.get(), "in a corner: another size", [&] { w->dock()->setSizeKey("quarter"); }, [&] { w->dock()->setSizeKey("small"); }, 350);
        trip(w.get(), "in a corner: another corner", [&] { w->dock()->dock(Corner::BottomRight); }, [&] { w->dock()->dock(Corner::TopLeft); }, 350);
        verdict();
    }

    // "fit to contents" gets smaller again with them
    void fitToContents() {
        auto w = window();
        w->move(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(30, 30));
        w->dock()->setSizeKey("fit");
        w->dock()->dock(Corner::TopLeft);
        note(*w)->editor()->setPlainText("one\ntwo\nthree");
        settle(900);
        const QRect before = w->geometry();
        QString more;
        for (int i = 0; i < 26; ++i) more += QString("line %1, longer than those that were there before\n").arg(i);
        note(*w)->editor()->setPlainText(more);
        settle(900);
        QVERIFY(w->height() > before.height());
        note(*w)->editor()->setPlainText("one\ntwo\nthree");
        settle(900);
        QCOMPARE(w->geometry(), before);
    }

    void notes() {
        auto w = window();
        w->move(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(30, 30));
        w->resize(900, 600);
        auto* p = w->newNote("Markdown");
        settle(200);
        p->editor()->setPlainText("# One\n\ntwo *three*\n");
        for (const char* n : {"Preview", "All notes", "Assistant", "Word wrap", "Check spelling"})
            trip(w.get(), n, [&] { trigger(*w, n); }, [&] { trigger(*w, n); }, 200, false);
        trip(w.get(), "find", [&] { p->findBar()->open(true); }, [&] { p->findBar()->closeBar(); });
        trip(w.get(), "start page", [&] { w->showStart(); }, [&] { w->closePage(w->currentPage()); }, 200, false);
        // the preview next to it, as wide as somebody made it
        if (!p->previewShown()) trigger(*w, "Preview");
        settle(200);
        QSplitter* v = nullptr;
        for (auto* s : p->findChildren<QSplitter*>())
            if (s->indexOf(p->editor()) == 0) v = s;
        QVERIFY(v);
        v->setSizes({260, v->width() - 260});
        emit v->splitterMoved(260, 1);
        settle();
        trip(w.get(), "with the preview: small and back", [&] { w->resize(360, 300); }, [&] { w->resize(900, 600); }, 250);
        trip(w.get(), "with the preview: maximized", [&] { w->showMaximized(); }, [&] { w->showNormal(); }, 450);
        trip(w.get(), "with the preview: gone and back", [&] { trigger(*w, "Preview"); }, [&] { trigger(*w, "Preview"); }, 250);
        trigger(*w, "Preview");
        trip(w.get(), "board", [&] { w->newBoard(); }, [&] { w->closePage(w->currentPage()); }, 250, false);
        verdict();
    }

    void boards_data() { findBox_data(); }
    void boards() {
        QFETCH(QSize, size);
        auto w = window();
        w->move(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(30, 30));
        w->resize(size);
        auto* b = w->newBoard();
        auto* c = b->canvas();
        settle(300);
        trip(w.get(), "layers", [&] { trigger(*w, "Layers panel"); }, [&] { trigger(*w, "Layers panel"); }, 250, false);
        trip(w.get(), "find", [&] { b->find(); }, [&] { if (auto* f = b->findChild<BoardFind*>()) f->hide(); }, 150, false);
        trip(w.get(), "Full screen", [&] { trigger(*w, "Full screen"); }, [&] { trigger(*w, "Full screen"); }, 550);
        trip(w.get(), "maximized", [&] { w->showMaximized(); }, [&] { w->showNormal(); }, 450);
        trip(w.get(), "small and back", [&] { w->resize(360, 300); }, [&] { w->resize(size); }, 250, size.width() > 400);
        trip(w.get(), "zoom", [&] { b->zoomIn(); b->zoomIn(); b->zoomIn(); }, [&] { b->zoomReset(); }, 150, false);
        c->setTool(Tool::Select);
        settle(200);
        for (Tool t : {Tool::Pen, Tool::Highlighter, Tool::Eraser, Tool::Shape, Tool::Text, Tool::Sticky, Tool::Fill, Tool::Lasso, Tool::Hand, Tool::Frame, Tool::Laser})
            trip(w.get(), QString("tool %1").arg(int(t)), [&] { c->setTool(t); }, [&] { c->setTool(Tool::Select); }, 200, false);
        verdict();
    }

    void pdfs_data() { findBox_data(); }
    void pdfs() {
        QFETCH(QSize, size);
        auto w = window();
        w->move(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(30, 30));
        w->resize(size);
        auto* p = w->newPdf();
        QVERIFY(p);
        auto* v = p->view();
        settle(600);
        trip(w.get(), "pdf panel", [&] { p->togglePanel(); }, [&] { p->togglePanel(); }, 250, false);
        const bool shown = p->panelShown();
        trip(w.get(), "pdf find", [&] { p->find(); }, [&] {
            p->panel()->showTab("pages");
            if (!shown) p->togglePanel();  // it was opened for finding
            v->setFocus();
        }, 200, false);
        trip(w.get(), "pdf maximized", [&] { w->showMaximized(); }, [&] { w->showNormal(); }, 450);
        trip(w.get(), "pdf small and back", [&] { w->resize(360, 300); }, [&] { w->resize(size); }, 300, size.width() > 400);
        trip(w.get(), "pdf two pages", [&] { v->setTwoUp(true); }, [&] { v->setTwoUp(false); }, 200, false);
        for (pdf::Tool t : {pdf::Tool::Pen, pdf::Tool::Highlight, pdf::Tool::Text, pdf::Tool::Rect, pdf::Tool::Note, pdf::Tool::Eraser, pdf::Tool::Crop})
            trip(w.get(), QString("pdf tool %1").arg(int(t)), [&] { v->setTool(t); }, [&] { v->setTool(pdf::Tool::Select); }, 200, false);
        v->setSaved();
        verdict();
    }

    // dialogs that show more when something is switched on
    void dialogs() {
        auto w = window();
        const auto all = [&](QDialog& d, const QString& name) {
            d.move(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(60, 60));
            d.show();
            settle(200);
            for (auto* x : d.findChildren<QAbstractButton*>()) {
                if (!x->isCheckable() || !x->isVisible() || x->group() || x->autoExclusive()) continue;
                trip(&d, name + ": " + (x->accessibleName().isEmpty() ? x->text() : x->accessibleName()), [&] { x->click(); }, [&] { x->click(); }, 150, false);
            }
            d.close();
        };
        {
            auto* b = w->newBoard();
            EffectsDialog d(b->board(), b->board()->active(), w.get());
            all(d, "effects");
        }
        {
            SettingsDialog d(w.get(), "Appearance");
            d.show();
            settle(300);
            auto* s = d.findChild<SearchField*>();
            QVERIFY(s);
            trip(&d, "settings search", [&] { s->setText("font"); }, [&] { s->clear(); }, 350);
            trip(&d, "settings search, nothing found", [&] { s->setText("qqqqq"); }, [&] { s->clear(); }, 350);
            d.close();
        }
        verdict();
    }

    // what it looks like, there and back
    void looks() {
        auto w = ide({1000, 640});
        note(*w)->findBar()->open(true);
        for (const char* n : {"light", "graphite", "midnight"}) {
            const QString was = theme::themeId();
            trip(w.get(), QString("theme ") + n, [&] { w->setTheme(n, theme::accentId()); }, [&] { w->setTheme(was, theme::accentId()); }, 300, false);
        }
        trip(w.get(), "High contrast", [&] { trigger(*w, "High contrast"); }, [&] { trigger(*w, "High contrast"); }, 300, false);
        trip(w.get(), "compact mode", [&] { w->setCompactMode(1); }, [&] { w->setCompactMode(0); }, 250);
        trigger(*w, "Files");
        settle(200);
        trip(w.get(), "compact mode with the files", [&] { w->setCompactMode(1); }, [&] { w->setCompactMode(0); }, 250);
        verdict();
    }

    void cards() {
        auto w = window();
        auto* p = note(*w);
        p->editor()->setPlainText("x^2 - 5x + 6 = 0");
        p->editor()->document()->setModified(false);
        settle(700);
        QPointer<MathCard> c = p->math()->solve();
        QVERIFY(c);
        QTRY_VERIFY_WITH_TIMEOUT(!c || !c->working(), 8000);
        if (!c || !c->isVisible()) QSKIP("another program came to the front");
        c->showSteps(false);
        settle();
        if (!c) QSKIP("another program came to the front");
        const QRect was = c->geometry();
        for (int i = 0; i < 3 && c; ++i) {
            c->showSteps(true);
            QVERIFY(c->height() > was.height());
            c->showSteps(false);
            QCOMPARE(c->geometry(), was);
            settle();
            if (c) QCOMPARE(c->geometry(), was);
        }
        if (c) c->close();
    }

    // pop-ups that are used again for something shorter
    void usedAgain() {
        auto w = window();
        CompletionPopup c(w.get());
        CompletionItem a, b;
        a.label = "alpha";
        b.label = "beta";
        b.doc = "A longer description of what this one does, which takes more than a single line in the list, and then some more.";
        c.setItems({a, b}, {});
        c.popAt(w->mapToGlobal(QPoint(80, 80)), 20);
        settle();
        const bool first = c.current().label == "alpha";
        if (!first) c.step(1);
        settle();
        const QRect small = c.geometry();
        c.step(1);
        settle();
        QVERIFY(c.height() > small.height());
        c.step(-1);
        settle();
        QCOMPARE(c.geometry(), small);
        c.hide();

        InfoPopup i(w.get());
        const QPoint at = w->mapToGlobal(QPoint(80, 80));
        i.showHtml("short", at, false);
        settle();
        const QSize s = i.size();
        i.showHtml(QString("long ").repeated(120), at, false);
        settle();
        QVERIFY(i.height() > s.height());
        i.showHtml("short", at, false);
        settle();
        QCOMPARE(i.size(), s);
        i.hide();

        Toast t(w.get());
        t.say("Saved");
        settle();
        const QSize one = t.size();
        t.say("Something that takes a lot more words to say than that, and even offers to do something about it", "warning", "Do something");
        settle();
        QVERIFY(t.width() > one.width());
        t.say("Saved");
        settle();
        QCOMPARE(t.size(), one);
    }

    void popups() {
        auto w = ide({900, 600});
        // the palette gets as tall as what it finds
        trigger(*w, "Find anything…");
        settle(250);
        auto* pal = w->palettePopup();
        auto* field = pal->findChild<QLineEdit*>();
        QVERIFY(pal->isVisible() && field);
        const QString was = field->text();
        trip(pal, "palette, one hit", [&] { field->setText(">Word wrap"); }, [&] { field->setText(was); }, 200);
        trip(pal, "palette, nothing found", [&] { field->setText(">qqqqqqq"); }, [&] { field->setText(was); }, 200);
        pal->hide();
        // the pop-up of the corners, with its own percentages
        auto* btn = [&]() -> QToolButton* {
            for (auto* b : w->findChildren<QToolButton*>())
                if (b->toolTip().startsWith("Fit to a corner") || b->accessibleName().startsWith("Fit to a corner")) return b;
            return nullptr;
        }();
        if (btn) {
            btn->click();
            settle(250);
            Popup* p = nullptr;
            for (auto* x : QApplication::topLevelWidgets())
                if (auto* q = qobject_cast<Popup*>(x); q && q->isVisible()) p = q;
            if (p) {
                auto* box = p->findChild<QComboBox*>();
                QVERIFY(box && box->findData("custom") >= 0);
                const int was = box->currentIndex();
                trip(p, "corner pop-up, own percentages", [&] { box->setCurrentIndex(box->findData("custom")); emit box->activated(box->currentIndex()); }, [&] { box->setCurrentIndex(was); emit box->activated(was); }, 250);
                p->close();
            }
        }
        verdict();
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    motion::force(0);
    theme::apply(app);
    freshData();
    SizesTests t;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&t, argc, argv);
}

#include "sizes.moc"
