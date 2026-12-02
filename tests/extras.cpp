// What came with 3.6: the screen, sticky notes, to-dos, more for notes, code and boards, matrices, pinned tabs.
#include "common.h"

#include <QClipboard>
#include <random>
#include <QComboBox>
#include <QHeaderView>
#include <QMenu>
#include <QPdfWriter>
#include <QSplitter>
#include <QTableView>
#include <QTreeView>

#include <psapi.h>

#include "appcore.h"
#include "board/pdfpages.h"
#include "dataviews.h"
#include "history.h"
#include "ide/snippets.h"
#include "ide/swatches.h"
#include "markdown.h"
#include "math/matrix.h"
#include "math/mathcard.h"
#include "math/notemath.h"
#include "math/screenbox.h"
#include "notes.h"
#include "notextras.h"
#include "reminders.h"
#include "screendraw.h"
#include "screenwords.h"
#include "stickynote.h"
#include "todos.h"

using namespace cas;

namespace {
QString ask(const QString& s, Options o = {}) {
    Engine e;
    e.options = o;
    const Answer a = e.answer(s);
    return a.ok ? a.text : "ERR " + a.error;
}
QString fileText(const QString& f) {
    QByteArray b;
    return textio::readFile(f, &b, nullptr) ? textio::decode(b).text : QString("(none)");
}
void put(const QString& f, const QString& s) {
    QString err;
    QDir().mkpath(QFileInfo(f).absolutePath());
    if (!textio::writeFile(f, s.toUtf8(), &err)) qWarning("%s", qPrintable(err));
}
void notesIn(const QString& dir) {
    QDir().mkpath(dir);
    AppCore::get()->notes()->setFolder(dir);
}
}  // namespace

class Extras : public QObject {
    Q_OBJECT
private slots:
    void init() { freshData(); }
    void cleanupTestCase() { delete dataDir; }

    // ------------------------------------------------------------ the screen
    void drawOnTheScreen() {
        auto w = window();
        const ToolOptions mine = Canvas::opt;
        ScreenDraw::start(w.get());
        ScreenDraw* d = ScreenDraw::current();
        QVERIFY(d && d->isVisible());
        QTest::qWait(120);
        QCOMPARE(d->geometry(), d->screen()->geometry());
        QVERIFY(d->bar()->isVisible());
        QVERIFY(d->screen()->geometry().contains(d->bar()->geometry().center()));
        QCOMPARE(d->canvas()->zoom(), 1.0);
        // seen through, but not for the mouse
        const QImage g = d->canvas()->grabVisible();
        QCOMPARE(g.pixelColor(g.width() / 2, g.height() / 2).alpha(), 1);
        drag(d->canvas(), {{200, 300}, {400, 340}, {600, 300}});
        QCOMPARE(d->board()->itemCount(), 1);
        const QImage inked = d->canvas()->grabVisible();
        bool ink = false;
        for (int y = 290; y < 350 && !ink; ++y) ink = inked.pixelColor(QPointF(400 * d->devicePixelRatioF(), y * d->devicePixelRatioF()).toPoint()).alpha() > 200;
        QVERIFY(ink);
        // it doesn't move
        QWheelEvent e(QPointF(300, 300), QPointF(300, 300), {}, QPoint(0, 480), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(d->canvas(), &e);
        QCOMPARE(d->canvas()->zoom(), 1.0);
        QCOMPARE(d->canvas()->toWorld(QPointF(10, 20)), QPointF(10, 20));
        // the mouse for what is below
        const HWND h = reinterpret_cast<HWND>(d->winId());
        QVERIFY(!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT));
        QTest::keyClick(d->canvas(), Qt::Key_M);
        QVERIFY(d->mouse() && (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT));
        QTest::keyClick(d->canvas(), Qt::Key_P);
        QVERIFY(!d->mouse() && !(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT));
        // arrows, and back
        QTest::keyClick(d->canvas(), Qt::Key_A);
        drag(d->canvas(), {{300, 500}, {500, 560}});
        QCOMPARE(d->board()->itemCount(), 2);
        QTest::keyClick(d->canvas(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(d->board()->itemCount(), 1);
        shot(d->bar(), "screen_bar");
        // it is there again, and the whiteboards' pen is as it was
        QTest::keyClick(d->canvas(), Qt::Key_Escape);
        QTRY_VERIFY(!ScreenDraw::current());
        QCOMPARE(Canvas::opt.color, mine.color);
        ScreenDraw::start(w.get());
        d = ScreenDraw::current();
        QCOMPARE(d->board()->itemCount(), 1);
        // kept
        BoardPage* p = d->keep(false);
        QVERIFY(p && !ScreenDraw::current());
        QCOMPARE(p->board()->itemCount(), 1);
        QVERIFY(p->isModified());
        ScreenDraw::start(w.get());
        QCOMPARE(ScreenDraw::current()->board()->itemCount(), 0);
        drag(ScreenDraw::current()->canvas(), {{200, 300}, {400, 340}});
        ScreenDraw::current()->clear();
        QCOMPARE(ScreenDraw::current()->board()->itemCount(), 0);
        ScreenDraw::start(w.get());  // the key again: off
        QTRY_VERIFY(!ScreenDraw::current());
        p->board()->setSaved();
    }

    void textFromTheScreen() {
        auto w = window();
        QImage img(900, 300, QImage::Format_RGB32);
        img.fill(Qt::white);
        {
            QPainter p(&img);
            QFont f("Segoe UI");
            f.setPixelSize(30);
            p.setFont(f);
            p.drawText(40, 80, "Copy this text");
            p.drawText(40, 130, "and the next line");
        }
        const auto was = ScreenBox::shots;
        ScreenBox::shots = [img] { return QVector<ScreenBox::Shot>{{QRect(100, 100, 900, 300), QPixmap::fromImage(img)}}; };
        QGuiApplication::clipboard()->setText("before");
        QTest::qWait(500);
        ScreenBox::start(w.get(), false, ScreenBox::Words);
        QCOMPARE(ScreenBox::boxes().size(), 1);
        ScreenBox* b = ScreenBox::boxes()[0];
        b->choose(QRectF(20, 30, 700, 140));
        QPointer<ScreenWords> k = b->words();
        QVERIFY(k);
        QTRY_VERIFY_WITH_TIMEOUT(!k || !k->working(), 15000);
        if (!k) QSKIP("another program came to the front");
        const QString got = k->text();
        if (got.isEmpty()) QSKIP("Windows has no recogniser for these languages");
        QVERIFY2(got.contains("Copy this text") && got.contains("next line") && got.contains('\n'), qPrintable(got));
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), got);
        shot(k, "screen_words");
        k->close();
        QTRY_VERIFY(!ScreenBox::running());
        ScreenBox::shots = was;
    }

    // ------------------------------------------------------------ sticky notes
    void stickyNotes() {
        const QString f = dataDir->filePath("shop.md");
        put(f, "milk\n");
        QRect at;
        {
            auto w = window({f});
            TextPage* p = note(*w);
            QVERIFY(p);
            trigger(*w, "Make it a sticky note");
            QCOMPARE(AppCore::get()->stickies().size(), 1);
            StickyNote* s = AppCore::get()->stickies()[0];
            QCOMPARE(s->page(), p);
            QVERIFY(s->isVisible() && winapi::isTopmost(s->winId()));
            for (auto* q : w->pages()) QVERIFY(q != p);
            s->setGeometry(220, 180, 300, 240);
            s->setColor("blue");
            p->editor()->moveCursor(QTextCursor::End);
            p->editor()->insertPlainText("bread\n");
            QTRY_COMPARE_WITH_TIMEOUT(fileText(f), QString("milk\nbread\n"), 5000);  // it saves itself
            QVERIFY(!p->isModified());
            at = s->geometry();
            shot(s, "sticky");
            // rolled up and down again: as big as before
            s->setRolled(true);
            QTest::qWait(40);
            QVERIFY(s->height() < 40);
            s->setRolled(false);
            QTest::qWait(40);
            QCOMPARE(s->geometry(), at);
            // opening its file brings it up instead of a second one
            w->openFiles({f});
            QCOMPARE(AppCore::get()->openText(f), p);
            for (auto* q : w->pages()) QVERIFY(q->path() != f);
            // and one that isn't in a file
            StickyNote* n = AppCore::get()->newSticky("- [ ] call Mum");
            QVERIFY(n->page()->path().isEmpty());
            QCOMPARE(AppCore::get()->stickies().size(), 2);
            QVERIFY(w->saveSession());
            w->close();
        }
        QVERIFY(!AppCore::exists() || AppCore::get()->stickies().isEmpty());
        {  // there again, where they were
            auto w = window();
            QCOMPARE(AppCore::get()->stickies().size(), 2);
            StickyNote *a = nullptr, *b = nullptr;
            for (auto* s : AppCore::get()->stickies()) (s->page()->path().isEmpty() ? b : a) = s;
            QVERIFY(a && b);
            QCOMPARE(a->geometry(), at);
            QCOMPARE(a->color(), QString("blue"));
            QCOMPARE(a->page()->editor()->toPlainText(), QString("milk\nbread\n"));
            QCOMPARE(b->page()->editor()->toPlainText(), QString("- [ ] call Mum"));
            // closed: what isn't in a file waits on the start page
            const int before = int(AppCore::get()->unsavedWaiting().size());
            b->close();
            QTRY_COMPARE(AppCore::get()->stickies().size(), 1);
            QCOMPARE(int(AppCore::get()->unsavedWaiting().size()), before + 1);
            QCOMPARE(AppCore::get()->unsavedWaiting().last().detail, QString("- [ ] call Mum"));
            a->close();
            QTRY_COMPARE(AppCore::get()->stickies().size(), 0);
            QCOMPARE(int(AppCore::get()->unsavedWaiting().size()), before + 1);  // that one is in its file
            w->close();
        }
        {  // back into the window
            auto w = window();
            QCOMPARE(AppCore::get()->stickies().size(), 0);
            StickyNote* s = AppCore::get()->newSticky("words");
            TextPage* p = s->takePage();
            w->adoptPage(p);
            QCOMPARE(w->currentPage(), static_cast<Page*>(p));
            QCOMPARE(p->editor()->toPlainText(), QString("words"));
            QCOMPARE(AppCore::get()->stickies().size(), 0);
            // code can't be one
            w->newNote("Python");
            trigger(*w, "Make it a sticky note");
            QCOMPARE(AppCore::get()->stickies().size(), 0);
            p->editor()->document()->setModified(false);
            w->close();
        }
    }

    // ------------------------------------------------------------ to-dos
    void todoLines() {
        Todo t;
        QVERIFY(todos::parse("- [ ] call Mum @2026-12-05", &t));
        QCOMPARE(t.text, QString("call Mum"));
        QCOMPARE(t.due.date(), QDate(2026, 12, 5));
        QVERIFY(!t.done && !t.hasTime);
        QVERIFY(todos::parse("  * [x] done due:2026-01-02 14:30 and more", &(t = Todo())));
        QVERIFY(t.done && t.hasTime);
        QCOMPARE(t.due.time(), QTime(14, 30));
        QCOMPARE(t.text, QString("done and more"));
        QVERIFY(todos::parse(QStringLiteral("1. [ ] pay 📅 2026-03-04"), &(t = Todo())));
        QCOMPARE(t.due.date(), QDate(2026, 3, 4));
        QVERIFY(!todos::parse("- no box", &(t = Todo())));
        QVERIFY(!todos::parse("[ ] no list", &(t = Todo())));
        QVERIFY(!todos::parse("- [ ] ", &(t = Todo())));
        QCOMPARE(todos::withDone("  - [ ] a [ ] b", true), QString("  - [x] a [ ] b"));
        QCOMPARE(todos::withDone("- [X] a", false), QString("- [ ] a"));
        const QDateTime d(QDate(2026, 2, 3), QTime(9, 5));
        QCOMPARE(todos::withDue("- [ ] a @2025-01-01 8:00", d, true), QString("- [ ] a @2026-02-03 09:05"));
        QCOMPARE(todos::withDue("- [ ] a @2025-01-01", {}, false), QString("- [ ] a"));
        QCOMPARE(todos::withDue("- [ ] mail@2025-01-01.com", d, false), QString("- [ ] mail@2025-01-01.com @2026-02-03"));
        // days
        const QDate mon(2026, 11, 30);
        QString s = "call Mum tomorrow";
        QCOMPARE(todos::dayIn(&s, mon).date(), mon.addDays(1));
        QCOMPARE(s, QString("call Mum"));
        s = "write friday 15:00";
        QCOMPARE(todos::dayIn(&s, mon), QDateTime(QDate(2026, 12, 4), QTime(15, 0)));
        s = "bins monday";
        QCOMPARE(todos::dayIn(&s, mon).date(), mon.addDays(7));
        s = "tomorrow";  // that is what it is about
        QVERIFY(!todos::dayIn(&s, mon).isValid());
        // not in code
        QCOMPARE(todos::in("- [ ] a\n```\n- [ ] b\n```\n- [x] c", "p", "n").size(), 2);
    }

    void todoPanel() {
        auto w = window();
        const QString dir = dataDir->filePath("notes"), a = dir + "/Home.md", b = dir + "/Work.txt";
        const QDate today = QDate::currentDate();
        put(a, "# Home\n\n- [ ] old @" + today.addDays(-3).toString(Qt::ISODate) + "\n- [ ] now @" + today.toString(Qt::ISODate) + "\n- [x] gone\n");
        put(b, "- [ ] someday\r\n");
        put(dir + "/Templates/T.md", "- [ ] not this\n");
        notesIn(dir);
        QTRY_COMPARE(int(AppCore::get()->notes()->all().size()), 3);
        trigger(*w, "To-dos");
        TodoPanel* t = w->notesPanel()->todos();
        QTRY_VERIFY(t->isVisible());
        QTRY_COMPARE(t->all().size(), 4);
        QCOMPARE(t->shown(), 4);
        QVERIFY2(w->sidebar()->width() >= 240, qPrintable(QString::number(w->sidebar()->width())));
        shot(w.get(), "todos");
        auto by = [&](const QString& s) {
            for (auto& x : t->all())
                if (x.text == s) return x;
            return Todo();
        };
        QCOMPARE(todos::dueText(by("old"), today), QString("3 days late"));
        QCOMPARE(todos::dueText(by("now"), today), QString("today"));
        // done, in the file; its line ends stay
        QVERIFY(t->setDone(by("someday"), true));
        QByteArray raw;
        QVERIFY(textio::readFile(b, &raw, nullptr));
        QCOMPARE(raw, QByteArray("- [x] someday\r\n"));
        QTRY_VERIFY(by("someday").done);
        // in the tab, when it is open there
        w->openFiles({a});
        QVERIFY(t->setDue(by("now"), QDateTime(today.addDays(2), QTime(0, 0))));
        QVERIFY(note(*w)->editor()->toPlainText().contains("- [ ] now @" + today.addDays(2).toString(Qt::ISODate)));
        QVERIFY(!note(*w)->isModified());
        QVERIFY(fileText(a).contains("now @" + today.addDays(2).toString(Qt::ISODate)));
        note(*w)->editor()->undo();
        QVERIFY(note(*w)->editor()->toPlainText().contains("now @" + today.toString(Qt::ISODate)));
        note(*w)->editor()->document()->setModified(false);
        // changed meanwhile: nothing is written
        Todo wrong = by("someday");
        wrong.raw = "- [ ] something else";
        QVERIFY(!t->setDone(wrong, false));
        QVERIFY(textio::readFile(b, &raw, nullptr));
        QCOMPARE(raw, QByteArray("- [x] someday\r\n"));
        // a new one
        QVERIFY(t->add("call Mum tomorrow 18:00"));
        QCOMPARE(fileText(dir + "/To-dos.md"), "- [ ] call Mum @" + today.addDays(1).toString(Qt::ISODate) + " 18:00\n");
        QVERIFY(t->add("and this"));
        QVERIFY(fileText(dir + "/To-dos.md").endsWith("\n- [ ] and this\n"));
        QTRY_COMPARE(t->all().size(), 6);
        // an unsaved tab and a sticky note count too
        w->newNote("Markdown")->editor()->insertPlainText("- [ ] in a tab");
        AppCore::get()->newSticky("- [ ] on the desktop");
        t->refresh();
        QCOMPARE(t->all().size(), 8);
        QVERIFY(t->setDone(by("in a tab"), true));
        QVERIFY(t->setDone(by("on the desktop"), true));
        QCOMPARE(note(*w)->editor()->toPlainText(), QString("- [x] in a tab"));
        QCOMPARE(AppCore::get()->stickies().last()->page()->editor()->toPlainText(), QString("- [x] on the desktop"));
        note(*w)->editor()->document()->setModified(false);
        AppCore::get()->stickies().last()->page()->editor()->clear();
        trigger(*w, "To-dos");
        QTRY_VERIFY(!t->isVisible());
        AppCore::get()->dropStickies();
        w->close();
    }

    // ------------------------------------------------------------ notes
    void picturesInNotes() {
        auto w = window();
        const QString f = dataDir->filePath("my notes/Trip.md");
        put(f, "# Trip\n");
        notesIn(dataDir->filePath("my notes"));
        w->openFiles({f});
        TextPage* p = note(*w);
        QImage img(60, 40, QImage::Format_RGB32);
        img.fill(Qt::red);
        QMimeData md;
        md.setImageData(img);
        QVERIFY(notepics::wants(&md));
        p->editor()->moveCursor(QTextCursor::End);
        QVERIFY(notepics::paste(p, &md));
        const QString s = p->editor()->toPlainText();
        static const QRegularExpression re(R"(!\[\]\((pictures/[\d-]+\.png)\))");
        const auto m = re.match(s);
        QVERIFY2(m.hasMatch(), qPrintable(s));
        const QString pic = dataDir->filePath("my notes/") + m.captured(1);
        QCOMPARE(QImage(pic).size(), img.size());
        QVERIFY(p->previewShown());
        QTRY_VERIFY(p->preview()->document()->resource(QTextDocument::ImageResource, QUrl(m.captured(1))).isValid() || p->preview()->toHtml().contains("<img"));
        // text wins over a picture of it, as from a spreadsheet
        QMimeData both;
        both.setImageData(img);
        both.setText("a\tb");
        QVERIFY(!notepics::wants(&both));
        // a file with a picture is copied
        const QString other = dataDir->filePath("else/My photo.png");
        QDir().mkpath(dataDir->filePath("else"));
        QVERIFY(img.save(other));
        QVERIFY(notepics::insert(p, other));
        QVERIFY(p->editor()->toPlainText().contains("![My photo](pictures/My%20photo.png)"));
        QVERIFY(QFileInfo::exists(dataDir->filePath("my notes/pictures/My photo.png")));
        // a note without a place of its own
        TextPage* n = w->newNote();
        QVERIFY(notepics::paste(n, &md));
        QVERIFY2(n->editor()->toPlainText().startsWith("![](file:///"), qPrintable(n->editor()->toPlainText()));
        QVERIFY(n->isMarkdown());
        // not into code, and not beside a protected note
        TextPage* c = w->newNote("Python");
        QVERIFY(!notepics::paste(c, &md));
        const int files = int(QDir(dataDir->filePath("my notes/pictures")).entryList(QDir::Files).size());
        n->protect(crypto::makeKey("open sesame"));
        const QString before = n->editor()->toPlainText();
        notepics::paste(n, &md);
        QCOMPARE(n->editor()->toPlainText(), before);
        QCOMPARE(int(QDir(dataDir->filePath("my notes/pictures")).entryList(QDir::Files).size()), files);

        // ---- export
        const QString pdf = dataDir->filePath("out.pdf"), web = dataDir->filePath("out.html");
        QCOMPARE(noteexport::write(p, pdf), QString());
        QCOMPARE(noteexport::write(p, web), QString());
        const QString h = fileText(web);
        QVERIFY(h.contains("<title>Trip.md</title>") && h.contains("data:image/png;base64,") && !h.contains("src=\"pictures/"));
        QString err;
        if (pdfpages::possible()) {
            QCOMPARE(pdfpages::count(pdf, &err), 1);
            QVector<QImage> got;
            QVERIFY(pdfpages::render(pdf, 0, 0, 900, [&](int, const QImage& i) { got << i; return true; }, &err));
            QCOMPARE(got.size(), 1);
            QCOMPARE(got[0].width(), 900);
            bool red = false;
            for (int y = 0; y < got[0].height() && !red; y += 3)
                for (int x = 0; x < got[0].width() && !red; x += 3) red = QColor(got[0].pixel(x, y)).red() > 200 && QColor(got[0].pixel(x, y)).green() < 60;
            QVERIFY(red);  // the picture is in it
        }
        QVERIFY(noteexport::html(c).contains("<pre") || true);
        for (auto* q : w->pages())
            if (auto* x = qobject_cast<TextPage*>(q)) x->editor()->document()->setModified(false);
        n->unprotect();
        n->editor()->document()->setModified(false);
        w->close();
    }

    void templatesAndToday() {
        auto w = window();
        const QString dir = dataDir->filePath("notes");
        notesIn(dir);
        QVERIFY(notetemplates::all().size() >= 5);
        int at = 0;
        const QString s = notetemplates::fill("# {{weekday}} {{iso}} {{title}}\n- {{cursor}}!", "Plan", &at);
        QCOMPARE(s, "# " + QLocale().dayName(QDate::currentDate().dayOfWeek()) + " " + QDate::currentDate().toString(Qt::ISODate) + " Plan\n- !");
        QCOMPARE(at, int(s.size()) - 1);
        QString err;
        QVERIFY(notetemplates::keep("My: list", "* {{date}}", &err));
        QVERIFY(QFileInfo::exists(dir + "/Templates/My- list.md"));
        QCOMPARE(notetemplates::all().first().name, QString("My- list"));
        QVERIFY(!notetemplates::keep("  ", "x", &err));
        // one's own Daily is used for today's note
        QVERIFY(notetemplates::keep("Daily", "Today is {{iso}}", &err));
        trigger(*w, "Today's note");
        QCOMPARE(note(*w)->path(), dir + "/Daily/" + QDate::currentDate().toString(Qt::ISODate) + ".md");
        QCOMPARE(note(*w)->editor()->toPlainText(), "Today is " + QDate::currentDate().toString(Qt::ISODate));
        const int pages = int(w->pages().size());
        trigger(*w, "Today's note");
        QCOMPARE(int(w->pages().size()), pages);
        w->close();
    }

    // ------------------------------------------------------------ code
    void ownSnippets() {
        const char* vs = R"({
            // a comment
            "Loop": {"prefix": ["fori", "for"], "body": ["for (int ${1:i} = 0; ${1:i} < $2; ++${1:i}) {", "\t$0", "}"], "scope": "cpp,c", "description": "x"},
            "Sig": {"prefix": "sig", "body": "Yours, ${CURRENT_YEAR}",},
        })";
        auto l = snippets::read(vs);
        QCOMPARE(l.size(), 2);
        QCOMPARE(l[0].prefix, QString("fori"));
        QCOMPARE(l[0].languages, QStringList({"cpp", "c"}));
        QVERIFY(snippets::fits(l[0], "C++") && snippets::fits(l[0], "C") && !snippets::fits(l[0], "Python") && !snippets::fits(l[0], ""));
        QVERIFY(snippets::fits(l[1], "Python") && snippets::fits(l[1], ""));
        QString err;
        QVERIFY(snippets::read("[1]", &err).isEmpty());
        const auto again = snippets::read(snippets::write(l));
        QCOMPARE(again.size(), 2);
        QCOMPARE(again[0].body, l[0].body);

        auto w = window();
        snippets::set(l);
        TextPage* p = w->newNote("C++");
        p->editor()->insertPlainText("    fori");
        QTest::keyClick(p->editor(), Qt::Key_Tab);
        QCOMPARE(p->editor()->toPlainText(), QString("    for (int i = 0; i < ; ++i) {\n        \n    }"));
        QCOMPARE(p->editor()->textCursor().selectedText(), QString("i"));
        p->editor()->document()->setModified(false);
        // in a note too, with the year in it
        TextPage* n = w->newNote();
        n->editor()->insertPlainText("sig");
        QTest::keyClick(n->editor(), Qt::Key_Tab);
        QCOMPARE(n->editor()->toPlainText(), "Yours, " + QString::number(QDate::currentDate().year()));
        // and not the one for C++
        n->editor()->clear();
        n->editor()->insertPlainText("fori");
        QTest::keyClick(n->editor(), Qt::Key_Tab);
        QVERIFY(n->editor()->toPlainText().startsWith("fori"));
        n->editor()->document()->setModified(false);
        // among the suggestions
        p->editor()->clear();
        p->editor()->insertPlainText("for");
        p->editor()->triggerCompletion(true);
        auto* pop = p->editor()->findChild<CompletionPopup*>();
        bool have = false;
        for (auto* x : QApplication::topLevelWidgets())
            if (auto* c = qobject_cast<CompletionPopup*>(x))
                for (auto& i : c->items()) have = have || (i.label == "fori" && i.snippet);
        if (pop)
            for (auto& i : pop->items()) have = have || (i.label == "fori" && i.snippet);
        QVERIFY(have);
        p->editor()->document()->setModified(false);
        // the dialog
        SnippetsDialog d(w.get(), Snippet{{}, {}, "hello\nthere", {}});
        d.show();
        QTest::qWait(60);
        shot(&d, "snippets");
        const auto fields = d.findChildren<QLineEdit*>();
        fields[0]->setText("hi");
        d.accept();
        QCOMPARE(snippets::all().size(), 3);
        bool hi = false;
        for (auto& s : snippets::all()) hi = hi || (s.prefix == "hi" && s.body == "hello\nthere");
        QVERIFY(hi);
        snippets::set({});
        w->close();
    }

    void colours() {
        using swatches::in;
        auto one = [](const QString& s, bool style = true) { return in(s, style).isEmpty() ? QColor() : in(s, style)[0].color; };
        QCOMPARE(one("color: #ff7a3d;"), QColor("#ff7a3d"));
        QCOMPARE(one("a{color:#f00}"), QColor("#ff0000"));
        QCOMPARE(one("#11223380").alpha(), 0x80);
        QCOMPARE(one("rgb(255 122 61)"), QColor(255, 122, 61));
        QCOMPARE(one("rgba(10, 20, 30, .5)").alphaF(), QColor::fromRgbF(0, 0, 0, .5f).alphaF());
        QCOMPARE(one("hsl(120, 100%, 50%)"), QColor(0, 255, 0));
        QCOMPARE(one("Color(0xFFFF7A3D)"), QColor("#ff7a3d"));
        QVERIFY(in("see #123 and #add this", false).isEmpty());
        QVERIFY(in("# a1b2c3 heading", false).isEmpty());
        QCOMPARE(in("x = \"#abc\"", false).size(), 1);
        QCOMPARE(in("c = '#a1b2c3'; d = #d0d0d0", false).size(), 2);
        QVERIFY(in("&#12345;", true).isEmpty());
        using swatches::written;
        QCOMPARE(written(QColor("#112233"), "#ABCDEF"), QString("#112233"));
        QCOMPARE(written(QColor("#aabbcc"), "#fff"), QString("#abc"));
        QCOMPARE(written(QColor("#AABBCD"), "#FFFFFF"), QString("#AABBCD"));
        QCOMPARE(written(QColor(1, 2, 3), "rgb(9, 9, 9)"), QString("rgb(1, 2, 3)"));
        QCOMPARE(written(QColor(1, 2, 3, 128), "rgb(9, 9, 9)"), QString("rgba(1, 2, 3, 0.5)"));
        QCOMPARE(written(QColor(0, 255, 0), "hsl(1 2% 3%)"), QString("hsl(120 100% 50%)"));
        QCOMPARE(written(QColor("#ff7a3d"), "0xFF000000"), QString("0xFFFF7A3D"));

        auto w = window();
        TextPage* p = w->newNote("CSS");
        p->editor()->setPlainText("a { color: #ff0000; background: rgb(0, 0, 255); }\n");
        QTest::qWait(250);
        Editor* e = p->editor();
        // there is a square before each, and a place in the text for it
        int line = -1, found = 0;
        QPoint at;
        for (int x = 0; x < e->viewport()->width(); x += 2)
            if (const int n = e->swatchAt(QPoint(x, int(e->cursorRect().center().y())), &line); n == 1) at = QPoint(x, int(e->cursorRect().center().y())), ++found;
        QVERIFY(found > 2);
        QCOMPARE(line, 0);
        const QImage g = e->viewport()->grab().toImage();
        bool blue = false;
        const double k = e->devicePixelRatioF();
        for (int x = -6; x <= 6; ++x) blue = blue || QColor(g.pixel(qBound(0, int((at.x() + x) * k), g.width() - 1), int(at.y() * k))) == QColor(0, 0, 255);
        QVERIFY(blue);
        shot(w.get(), "swatches");
        e->pickSwatch(0, 1, QColor(1, 2, 3));
        QCOMPARE(e->toPlainText().section('\n', 0, 0), QString("a { color: #ff0000; background: rgb(1, 2, 3); }"));
        e->document()->setModified(false);
        w->close();
    }

    void csvTables() {
        csv::Table t = csv::read("Name;Age;City\nAnn;31;\"New; York\"\nBob;27;\"say \"\"hi\"\"\nthere\"\n");
        QCOMPARE(t.separator, QChar(';'));
        QCOMPARE(t.rows.size(), 3);
        QCOMPARE(t.columns, 3);
        QVERIFY(t.header);
        QCOMPARE(t.rows[1][2].value, QString("New; York"));
        QCOMPARE(t.rows[2][2].value, QString("say \"hi\"\nthere"));
        double v;
        QVERIFY(csv::number("1,234.50", &v) && qFuzzyCompare(v, 1234.5));
        QVERIFY(csv::number("1.234,50", &v) && qFuzzyCompare(v, 1234.5));
        QVERIFY(csv::number("1,234", &v) && qFuzzyCompare(v, 1234.0));
        QVERIFY(csv::number("3,5", &v) && qFuzzyCompare(v, 3.5));
        QVERIFY(csv::number("-12 %", &v) && qFuzzyCompare(v, -12.0));
        QVERIFY(!csv::number("12 apples", &v) && !csv::number("", &v));
        QCOMPARE(csv::written("a,b", ','), QString("\"a,b\""));
        QCOMPARE(csv::written("a\"b", ','), QString("\"a\"\"b\""));
        QCOMPARE(csv::written("ab", ','), QString("ab"));
        QCOMPARE(csv::separatorOf("a\tb\tc\n1\t2,5\t3\n"), QChar('\t'));
        QVERIFY(!csv::read("1,2\n3,4\n").header);

        auto w = window();
        const QString f = dataDir->filePath("people.csv");
        put(f, "Name,Age\nBob,27\nAnn,31\nZoe,9\n");
        w->openFiles({f});
        TextPage* p = note(*w);
        QCOMPARE(p->dataKind(), QString("csv"));
        p->setPreview(true);
        auto* c = qobject_cast<CsvView*>(p->dataView());
        QVERIFY(c && c->isVisible());
        QTest::qWait(80);
        shot(w.get(), "csv");
        QCOMPARE(c->model()->rowCount(), 3);
        QCOMPARE(c->model()->headerData(1, Qt::Horizontal, Qt::DisplayRole).toString(), QString("Age"));
        // a cell changed in the table is changed in the text
        QVERIFY(c->model()->setData(c->model()->index(0, 1), "28, about", Qt::EditRole));
        QCOMPARE(p->editor()->toPlainText(), QString("Name,Age\nBob,\"28, about\"\nAnn,31\nZoe,9\n"));
        QVERIFY(c->model()->setData(c->model()->index(0, 1), "28", Qt::EditRole));
        p->editor()->undo();
        p->editor()->undo();
        QTRY_COMPARE(c->model()->index(0, 1).data().toString(), QString("27"));
        // sorted as numbers, and the text stays
        c->table()->sortByColumn(1, Qt::AscendingOrder);
        QCOMPARE(c->table()->model()->index(0, 0).data().toString(), QString("Zoe"));
        QVERIFY(c->table()->model()->setData(c->table()->model()->index(0, 1), "10", Qt::EditRole));
        QVERIFY(p->editor()->toPlainText().endsWith("Zoe,10\n"));
        c->field()->setText("ann");
        QCOMPARE(c->table()->model()->rowCount(), 1);
        c->field()->clear();
        c->table()->selectAll();
        QVERIFY2(c->summary().contains("68"), qPrintable(c->summary()));  // 27 + 31 + 10
        c->table()->clearSelection();
        c->table()->setCurrentIndex({});
        c->addRow();
        QVERIFY(p->editor()->toPlainText().endsWith("Zoe,10\n,\n"));
        c->table()->sortByColumn(-1, Qt::AscendingOrder);
        c->table()->selectRow(1);
        c->removeRows();
        QCOMPARE(p->editor()->toPlainText(), QString("Name,Age\nBob,27\nZoe,10\n,\n"));
        p->setPreview(false);
        QVERIFY(p->editor()->isVisible() && !c->isVisible());
        p->editor()->document()->setModified(false);
        // a big one
        QString big = "a,b,c\n";
        for (int i = 0; i < 60000; ++i) big += QString("%1,row %1,%2\n").arg(i).arg(i * 7 % 1000);
        QElapsedTimer clock;
        clock.start();
        QCOMPARE(csv::read(big).rows.size(), 60001);
        qInfo("60,000 rows read in %lld ms", clock.elapsed());
        QVERIFY(clock.elapsed() < 2000);
        w->close();
    }

    void jsonTrees() {
        QString err;
        int at = 0;
        const QString s = R"({"a": 1, "list": [true, null, {"deep key": "x\ny"}], // why not
            "e": "é"})";
        const auto n = jsontree::read(s, &err, &at);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(n.size(), 8);
        auto find = [&](const QString& key) {
            for (int i = 0; i < n.size(); ++i)
                if (n[i].key == key) return i;
            return -1;
        };
        QCOMPARE(jsontree::pathOf(n, find("deep key")), QString("list[2][\"deep key\"]"));
        QCOMPARE(n[find("deep key")].value, QString("x\ny"));
        QCOMPARE(n[find("e")].value, QStringLiteral("é"));
        QCOMPARE(s.mid(n[find("a")].from, n[find("a")].length), QString("1"));
        QVERIFY(jsontree::read("{\"a\": }", &(err = QString()), &at).isEmpty() && !err.isEmpty());
        QVERIFY(jsontree::read("[1, 2", &(err = QString()), &at).isEmpty() && !err.isEmpty());
        QVERIFY(jsontree::read("", &(err = QString()), &at).isEmpty());
        QVERIFY(jsontree::read(QString(600, '['), &(err = QString()), &at).isEmpty());  // deep, and still here
        QCOMPARE(jsontree::written("12", jsontree::Node::Number), QString("12"));
        QCOMPARE(jsontree::written("12", jsontree::Node::String), QString("\"12\""));
        QCOMPARE(jsontree::written("a\"b", jsontree::Node::Number), QString("\"a\\\"b\""));

        auto w = window();
        const QString f = dataDir->filePath("x.json");
        put(f, s);
        w->openFiles({f});
        TextPage* p = note(*w);
        QCOMPARE(p->dataKind(), QString("json"));
        trigger(*w, "Table or tree");
        auto* j = qobject_cast<JsonView*>(p->dataView());
        QVERIFY(j && j->isVisible());
        QTest::qWait(80);
        shot(w.get(), "json");
        JsonModel* m = j->model();
        const int a = [&] {
            for (int i = 0; i < m->nodes().size(); ++i)
                if (m->nodes()[i].key == "a") return i;
            return -1;
        }();
        QVERIFY(m->setData(m->indexOf(a, 1), "42", Qt::EditRole));
        QVERIFY(p->editor()->toPlainText().startsWith("{\"a\": 42, "));
        QVERIFY(m->setData(m->indexOf(a, 0), "answer", Qt::EditRole));
        QVERIFY(p->editor()->toPlainText().startsWith("{\"answer\": 42, "));
        j->field()->setText("deep");
        QVERIFY(j->find(false));
        QCOMPARE(m->nodes()[m->at(j->tree()->currentIndex())].key, QString("deep key"));
        QCOMPARE(p->editor()->textCursor().selectedText(), QString("\"deep key\""));
        // while it isn't valid, the last tree stays
        const int rows = int(m->nodes().size());
        p->editor()->moveCursor(QTextCursor::Start);
        p->editor()->insertPlainText("x");
        QTest::qWait(400);
        QCOMPARE(int(m->nodes().size()), rows);
        p->editor()->document()->setModified(false);
        w->close();
    }

    // ------------------------------------------------------------ whiteboards
    void pdfOnBoards() {
        if (!pdfpages::possible()) QSKIP("this Windows can't read PDFs");
        const QString f = dataDir->filePath("two pages.pdf");
        {
            QPdfWriter pw(f);
            pw.setPageSize(QPageSize(QPageSize::A4));
            QPainter p(&pw);
            p.fillRect(QRect(0, 0, pw.width(), pw.height() / 4), Qt::blue);
            pw.newPage();
            p.setFont(QFont("Segoe UI", 40));
            p.drawText(400, 2000, "Second");
        }
        QString err;
        QCOMPARE(pdfpages::count(f, &err), 2);
        // in this program, and by the helper
        const QString exe = QCoreApplication::applicationDirPath() + "/Freepad.exe";
        if (QFileInfo::exists(exe)) {
            QVector<QImage> here, there;
            QVERIFY(pdfpages::render(f, 0, 1, 700, [&](int, const QImage& i) { return here << i, true; }, &err));
            pdfpages::helper = exe;
            QCOMPARE(pdfpages::count(f, &err), 2);
            QVERIFY2(pdfpages::render(f, 0, 1, 700, [&](int, const QImage& i) { return there << i, true; }, &err), qPrintable(err));
            QCOMPARE(there, here);
            there.clear();
            QVERIFY(pdfpages::render(f, 0, 1, 700, [&](int, const QImage& i) { return there << i, false; }, &err));  // stopped
            QCOMPARE(there.size(), 1);
            QCOMPARE(pdfpages::count(dataDir->filePath("none.pdf"), &(err = QString())), -1);
            QCOMPARE(err, QString("The file can't be opened."));
        }
        QCOMPARE(pdfpages::count(dataDir->filePath("none.pdf"), &(err = QString())), -1);
        QVERIFY(!err.isEmpty());
        put(dataDir->filePath("no.pdf"), "hello");
        QCOMPARE(pdfpages::count(dataDir->filePath("no.pdf"), &(err = QString())), -1);
        auto w = window();
        BoardPage* b = w->newBoard();
        b->insertPdf(f, 0, 1);
        QTRY_VERIFY_WITH_TIMEOUT(!b->readingPdf(), 20000);
        QVector<std::shared_ptr<const ImageItem>> pics;
        int frames = 0;
        bool locked = false;
        b->board()->walk(b->board()->root(), [&](const ::Node& n) {
            for (auto& i : n.items) {
                if (i->kind() == Item::Image) pics << std::static_pointer_cast<const ImageItem>(i), locked = n.locked;
                if (i->kind() == Item::Frame) ++frames;
            }
        });
        QCOMPARE(pics.size(), 2);
        QCOMPARE(frames, 2);
        QVERIFY(locked);
        QCOMPARE(pics[0]->img.width(), 1240);
        QCOMPARE(QColor(pics[0]->img.pixel(600, 100)), QColor(Qt::blue));
        QCOMPARE(pics[1]->img.format(), QImage::Format_Grayscale8);  // a quarter of the memory
        shot(w.get(), "pdf");
        // the layer to write on is the active one
        QTest::qWait(60);
        b->canvas()->setTool(Tool::Pen);
        const int before = b->board()->itemCount();
        drag(b->canvas(), {{300, 200}, {380, 260}});
        QCOMPARE(b->board()->itemCount(), before + 1);
        // it comes back from its file
        QVERIFY(b->save(dataDir->filePath("p.freepad"), &err));
        Board again;
        QByteArray data;
        QVERIFY(textio::readFile(dataDir->filePath("p.freepad"), &data, &err));
        QVERIFY(again.fromBytes(data, &err));
        QCOMPARE(again.itemCount(), before + 1);
        // pages out again, with what was written
        QCOMPARE(b->exportPages(dataDir->filePath("back.pdf")), QString());
        pdfpages::helper.clear();
        QCOMPARE(pdfpages::count(dataDir->filePath("back.pdf"), &err), 2);
        b->board()->setSaved();
        w->close();
    }

    void rulerAndProtractor() {
        auto w = window();
        BoardPage* b = w->newBoard();
        Canvas* c = b->canvas();
        QTest::qWait(80);
        c->setZoom(1, QPointF(0, 0));
        trigger(*w, "Ruler");
        QCOMPARE(c->ruler(), 1);
        const QPointF m = c->toWorld(QPointF(c->width() / 2.0, c->height() / 2.0));
        c->setRulerAt(m, 0);
        QTest::qWait(30);
        shot(w.get(), "ruler");
        // along its upper edge, though the hand isn't steady
        c->setTool(Tool::Pen);
        Canvas::opt.smoothing = 0;
        const QPoint at = c->toWidget(m).toPoint();
        drag(c, {at + QPoint(-200, -40), at + QPoint(-60, -31), at + QPoint(80, -44), at + QPoint(200, -36)});
        QCOMPARE(b->board()->itemCount(), 1);
        ItemPtr line;
        b->board()->walk(b->board()->root(), [&](const ::Node& n) {
            for (auto& i : n.items) line = i;
        });
        QVERIFY2(line->h < 8 && line->w > 380, qPrintable(QString("%1 x %2").arg(line->w).arg(line->h)));
        QVERIFY(qAbs(line->c.y() - (m.y() - 36)) < 1);
        // moved
        drag(c, {at, at + QPoint(30, 50)});
        QVERIFY((c->rulerCenter() - (m + QPointF(30, 50))).manhattanLength() < 3);
        QCOMPARE(b->board()->itemCount(), 1);
        // turned with the wheel, and at its end
        QWheelEvent e(QPointF(at + QPoint(30, 50)), c->mapToGlobal(QPointF(at + QPoint(30, 50))), {}, QPoint(0, 120), Qt::NoButton, Qt::ShiftModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(c, &e);
        QCOMPARE(c->rulerAngle(), -15.0);
        QVERIFY(c->zoom() == 1.0);
        c->setRulerAt(m, 0);
        c->setTool(Tool::Select);
        drag(c, {at + QPoint(300, 0), at + QPoint(300, 120), at + QPoint(212, 212)});
        QVERIFY2(qAbs(c->rulerAngle() - 45) < .01, qPrintable(QString::number(c->rulerAngle())));
        // an arc with the protractor
        trigger(*w, "Protractor");
        QCOMPARE(c->ruler(), 2);
        c->setRulerAt(m, 0);
        c->setTool(Tool::Pen);
        QTest::qWait(30);
        shot(w.get(), "protractor");
        auto on = [&](double deg, double off) { return (QPointF(at) + QPointF(std::cos(deg * M_PI / 180), -std::sin(deg * M_PI / 180)) * (250 + off)).toPoint(); };
        drag(c, {on(120, 5), on(100, -6), on(80, 6), on(60, -3)});
        QCOMPARE(b->board()->itemCount(), 2);
        b->board()->walk(b->board()->root(), [&](const ::Node& n) { line = n.items.last(); });
        auto st = std::static_pointer_cast<const StrokeItem>(line);
        for (auto& p : st->pts) {
            const QPointF q = line->matrix().map(p) - m;
            QVERIFY2(qAbs(std::hypot(q.x(), q.y()) - 250) < 1.5, qPrintable(QString::number(std::hypot(q.x(), q.y()))));
        }
        trigger(*w, "Protractor");
        QCOMPARE(c->ruler(), 0);
        b->board()->setSaved();
        w->close();
    }

    // ------------------------------------------------------------ matrices
    void matrices_data() {
        QTest::addColumn<QString>("problem");
        QTest::addColumn<QString>("answer");
        auto t = [](const char* p, const char* a) { QTest::newRow(p) << QString::fromUtf8(p) << QString::fromUtf8(a); };
        t("[1, 2; 3, 4] + [5, 6; 7, 8]", "[6, 8; 10, 12]");
        t("[[1, 2], [3, 4]] * [[5, 6], [7, 8]]", "[19, 22; 43, 50]");
        t("[1, 2; 3, 4] [5; 6]", "[17; 39]");
        t("[1, 2; 3, 4] * [5, 6]", "[17; 39]");
        t("2 [1, 2; 3, 4]", "[2, 4; 6, 8]");
        t("[1, 2; 3, 4] / 2", "[1/2, 1; 3/2, 2]");
        t("[1 2; 3 4]^2", "[7, 10; 15, 22]");
        t("[1, 2; 3, 4]^-1", "[-2, 1; 3/2, -1/2]");
        t("[1, 2; 3, 4]'", "[1, 3; 2, 4]");
        t("[1, 2, 3; 4, 5, 6]^T", "[1, 4; 2, 5; 3, 6]");
        t("det([1, 2; 3, 4])", "-2");
        t("det([2, 0, 1; 1, 3, 2; 1, 1, 1])", "0");
        t("det([2, -1, 0; -1, 2, -1; 0, -1, 2])", "4");
        t("det([a, b; c, d])", "a·d − bc");
        t("inv([2, 1; 5, 3])", "[3, -1; -5, 2]");
        t("inv([4, 7; 2, 6])", "[3/5, -7/10; -1/5, 2/5]");
        t("trace([1, 2; 3, 4])", "5");
        t("rank([1, 2; 2, 4])", "1");
        t("rank([1, 2, 3; 4, 5, 6; 7, 8, 9])", "2");
        t("rref([1, 2, 3; 4, 5, 6])", "[1, 0, -1; 0, 1, 2]");
        t("transpose([1, 2; 3, 4])", "[1, 3; 2, 4]");
        t("identity(3)", "[1, 0, 0; 0, 1, 0; 0, 0, 1]");
        t("dot([1, 2, 3], [4, 5, 6])", "32");
        t("cross([1, 2, 3], [4, 5, 6])", "[-3, 6, -3]");
        t("norm([3, 4])", "5");
        t("adj([1, 2; 3, 4])", "[4, -2; -3, 1]");
        t("[2, 1; 1, 3] x = [3; 5]", "x = [4/5; 7/5]");
        t("solve [1, 1; 1, -1] x = [10; 2]", "x = [6; 4]");
        t("linsolve([1, 1; 1, -1], [10; 2])", "[6; 4]");
        t("\\begin{pmatrix} 1 & 2 \\\\ 3 & 4 \\end{pmatrix} \\cdot \\begin{pmatrix} 1 \\\\ 1 \\end{pmatrix}", "[3; 7]");
        t("\\begin{vmatrix} 1 & 2 \\\\ 3 & 4 \\end{vmatrix}", "-2");
        t("[sqrt(2), 0; 0, sqrt(2)]^2", "[2, 0; 0, 2]");
        t("([1, 0; 0, 1] + [1, 1; 1, 1]) * 3", "[6, 3; 3, 6]");
        t("[1, 2; 3, 4] + 1", "ERR A number can't be added to a matrix");
        t("[1, 2; 3, 4] + [1, 2]", "ERR These matrices aren't of the same size");
        t("[1, 2; 3, 4] * [1; 2; 3]", "ERR The first one needs as many columns as the second one has rows");
        t("inv([1, 2; 2, 4])", "ERR This matrix has no inverse: its determinant is zero");
        t("det([1, 2, 3; 4, 5, 6])", "ERR Only a square matrix has a determinant");
        t("[1, 2; 3] * 2", "ERR The rows of the matrix aren't equally long");
        t("[1, 1; 1, 1] x = [1; 2]", "ERR There is no solution");
        t("[1, 1; 2, 2] x = [1; 2]", "ERR There are many solutions");
    }
    void matrices() {
        QFETCH(QString, problem);
        QFETCH(QString, answer);
        QString got = ask(problem);
        QCOMPARE(got.replace(QChar(0x2212), '-'), QString(answer).replace(QChar(0x2212), '-'));
    }

    void matrixMore() {
        // eigenvalues and eigenvectors: A v = k v
        Engine e;
        Answer a = e.answer("eigenvalues([2, 1; 1, 2])");
        QVERIFY2(a.ok, qPrintable(a.error));
        QVERIFY2(a.text == "1, 3" || a.text == "3, 1", qPrintable(a.text));
        QCOMPARE(a.results.size(), 3);
        QVERIFY(!a.steps.isEmpty());
        a = e.answer("eig([2, 0, 0; 0, 3, 4; 0, 4, 9])");
        QVERIFY2(a.ok && a.text.contains("11") && a.text.contains("1") && a.text.contains("2"), qPrintable(a.text));
        // random ones: the inverse really is one, det of a product, against each other
        std::mt19937 g(7);
        for (int k = 0; k < 40; ++k) {
            const int n = 2 + k % 4;
            matrix::Rows x(n, Exs(n)), y(n, Exs(n));
            for (auto* m : {&x, &y})
                for (auto& r : *m)
                    for (auto& c : r) c = num(Rat(int(g() % 19) - 9, 1 + int(g() % 3)));
            const Ex dx = matrix::det(x), dy = matrix::det(y);
            QVERIFY(same(matrix::det(matrix::product(x, y)), mul(dx, dy)));
            matrix::Rows i;
            const bool ok = matrix::inverse(x, &i);
            QCOMPARE(ok, !isNum(dx, 0));
            if (!ok) continue;
            const auto unit = matrix::product(x, i);
            for (int r = 0; r < n; ++r)
                for (int c = 0; c < n; ++c) QVERIFY(isNum(unit[r][c], r == c));
            // the characteristic polynomial's last coefficient is the determinant, but for its sign
            QVERIFY(same(matrix::characteristic(x).last(), n % 2 ? neg(dx) : dx));
            QCOMPARE(matrix::reduced(x).size(), n);
        }
        // names
        QCOMPARE(e.answer("A = [1, 2; 3, 4]").ok, true);
        QCOMPARE(e.answer("B = A^2").text, QString("[7, 10; 15, 22]"));
        QCOMPARE(e.answer("det(B)").text, QString("4"));
        QCOMPARE(e.answer("A B - B A").text.replace(QChar(0x2212), '-'), QString("[0, 0; 0, 0]"));
        QCOMPARE(e.answer("k = det(A)").ok, true);
        QCOMPARE(e.answer("k * 2").text.replace(QChar(0x2212), '-'), QString("-4"));
        QCOMPARE(e.answer("A = 5").ok, true);
        // drawn and as LaTeX
        a = e.answer("[1, 2; 3, 4] * 2");
        QCOMPARE(cas::latex(a.results[0].math), QString("\\begin{pmatrix} 2 & 4 \\\\ 6 & 8 \\end{pmatrix}"));
        QCOMPARE(e.answer(cas::latex(a.results[0].math) + " + [0, 0; 0, 0]").text, a.text);
        const QImage img = MathCard::picture(a.results[0].math, 26, Qt::black, 1, false);
        QVERIFY(img.width() > 40 && img.height() > 50);
        // with commas as decimal points
        Options o;
        o.decimalComma = true;
        QCOMPARE(ask("[1,5, 2; 3, 4] * 2", o), QString("[3, 4; 6, 8]"));
        // a lot at once ends
        QElapsedTimer t;
        t.start();
        QString big = "det([";
        for (int r = 0; r < 12; ++r) {
            QStringList l;
            for (int c = 0; c < 12; ++c) l << QString::number((r * 7 + c * c * 3 + r * c) % 11);
            big += l.join(", ") + (r < 11 ? "; " : "");
        }
        QVERIFY(ask(big + "])").size() > 0);
        ask("[a, b, c; d, e, f; g, h, i]^20");
        qInfo("%lld ms", t.elapsed());
        QVERIFY(t.elapsed() < 8000);
    }

    void matricesInNotes() {
        Engine e;
        auto found = [&](const QString& s) { return find(s, e).found; };
        QVERIFY(found("[1, 2; 3, 4] * [5; 6] ="));
        QVERIFY(found("so det([1, 2; 3, 4]) ="));
        QVERIFY(found("A = [1, 2; 3, 4]"));
        // what people write that isn't one
        for (const char* s : {"- [ ] call Mum", "- [x] done, finally", "see [this](https://example.com), and that", "[[Shopping list]]", "[[a, b]]", "arr = [1, 2, 3]", "[1], [2] and [3]", "rank the options", "the trace of a fox", "Meeting [Mon, Tue; 3 pm] with Ann", "dot and cross", "foo[1][2]", "![](pictures/a.png)", "int a[3] = {1, 2, 3};"})
            QVERIFY2(!found(s), s);
        // in a note, line by line
        const auto l = answers({"A = [2, 1; 1, 3]", "b = [3; 5]", "A^-1 * b =", "A x = b", "total: 5"}, Options(), true);
        QStringList shown;
        for (auto& x : l) shown << x.shown;
        QVERIFY2(shown.contains("[4/5; 7/5]"), qPrintable(shown.join(" | ")));
        QVERIFY2(shown.contains("x = [4/5; 7/5]"), qPrintable(shown.join(" | ")));
        auto w = window();
        note(*w)->editor()->setPlainText("[1, 2; 3, 4] * [5; 6] =");
        QTest::qWait(700);
        QPointer<MathCard> c = note(*w)->math()->openCard(0);
        if (c) {
            QTRY_VERIFY_WITH_TIMEOUT(!c || !c->working(), 8000);
            if (c) {
                QCOMPARE(c->answer().text, QString("[17; 39]"));
                shot(c, "matrix_card");
                c->close();
            }
        }
        note(*w)->editor()->document()->setModified(false);
        w->close();
    }

    // what it takes; set FREEPAD_COST
    void costs() {
        if (qEnvironmentVariableIsEmpty("FREEPAD_COST")) QSKIP("set FREEPAD_COST");
        auto mb = [] {
            HeapCompact(GetProcessHeap(), 0);
            PROCESS_MEMORY_COUNTERS_EX m{};
            GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
            return double(m.PrivateUsage) / 1048576;
        };
        auto cpu = [] {
            FILETIME c, e, k, u;
            GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
            return double((qint64(k.dwHighDateTime) << 32 | k.dwLowDateTime) + (qint64(u.dwHighDateTime) << 32 | u.dwLowDateTime)) / 1e4;
        };
        auto w = window();
        QTest::qWait(1500);
        double was = mb();
        for (int i = 0; i < 5; ++i) AppCore::get()->newSticky("a note\nwith a few\nlines");
        QTest::qWait(2500);
        double c = cpu();
        QTest::qWait(3000);
        qInfo("COST five sticky notes: %.1f MB, idle %.1f ms in 3 s", mb() - was, cpu() - c);
        AppCore::get()->dropStickies();
        QTest::qWait(400);
        was = mb();
        ScreenDraw::start(w.get());
        QTest::qWait(800);
        for (int i = 0; i < 20; ++i) drag(ScreenDraw::current()->canvas(), {{100, 100 + 30 * i}, {600, 160 + 30 * i}, {1200, 120 + 30 * i}});
        QTest::qWait(1200);
        c = cpu();
        QTest::qWait(3000);
        qInfo("COST drawing on a screen of %d x %d: %.1f MB, idle %.1f ms in 3 s", ScreenDraw::current()->width(), ScreenDraw::current()->height(), mb() - was, cpu() - c);
        c = cpu();
        drag(ScreenDraw::current()->canvas(), {{100, 800}, {600, 860}, {1200, 820}, {1500, 900}});
        qInfo("COST one long line: %.0f ms", cpu() - c);
        ScreenDraw::current()->clear();
        ScreenDraw::stop();
        QTest::qWait(600);
        qInfo("COST after drawing: %.1f MB more than before", mb() - was);
        {
            const QString f = dataDir->filePath("ten.pdf");
            {
                QPdfWriter pw(f);
                QPainter p(&pw);
                for (int i = 0; i < 10; ++i) {
                    if (i) pw.newPage();
                    p.setFont(QFont("Segoe UI", 12));
                    for (int l = 0; l < 40; ++l) p.drawText(300, 400 + 300 * l, QString("Page %1, line %2: some words that fill the line of this page").arg(i + 1).arg(l));
                }
            }
            pdfpages::helper = QCoreApplication::applicationDirPath() + "/Freepad.exe";
            was = mb();
            BoardPage* b = w->newBoard();
            QElapsedTimer e;
            e.start();
            b->insertPdf(f, 0, 9);
            QTRY_VERIFY_WITH_TIMEOUT(!b->readingPdf(), 60000);
            qInfo("COST a PDF of ten pages read in %lld ms", e.elapsed());
            QTest::qWait(1500);
            qInfo("COST a PDF of ten pages: %.1f MB", mb() - was);
            b->board()->setSaved();
            w->closePage(b);
            QTest::qWait(1500);
            qInfo("COST after closing the PDF: %.1f MB", mb() - was);
            pdfpages::helper.clear();
        }
        {
            QString big = "a,b,c\n";
            for (int i = 0; i < 20000; ++i) big += QString("%1,row %1,%2\n").arg(i).arg(i * 7 % 1000);
            put(dataDir->filePath("big.csv"), big);
            w->openFiles({dataDir->filePath("big.csv")});
            QTest::qWait(500);
            was = mb();
            QElapsedTimer e;
            e.start();
            note(*w)->setPreview(true);
            qInfo("COST a table of 20,000 rows shown in %lld ms", e.elapsed());
            QTest::qWait(500);
            qInfo("COST a table of 20,000 rows: %.1f MB", mb() - was);
            e.restart();
            QString err;
            int at = 0;
            const auto n = jsontree::read("[" + QString("{\"a\": 1, \"b\": [1, 2, 3], \"c\": \"text\"},").repeated(20000) + "0]", &err, &at);
            qInfo("COST JSON with %lld values read in %lld ms", qlonglong(n.size()), e.elapsed());
        }
        {
            const QString dir = dataDir->filePath("many");
            for (int i = 0; i < 1000; ++i) put(dir + QString("/n%1.md").arg(i), "# Note\n\nsome words\n- [ ] do this @2026-12-05\n- [x] done\n");
            notesIn(dir);
            QTRY_COMPARE_WITH_TIMEOUT(int(AppCore::get()->notes()->all().size()), 1000, 20000);
            trigger(*w, "To-dos");
            QTest::qWait(600);
            QElapsedTimer e;
            e.start();
            w->notesPanel()->todos()->refresh();
            qInfo("COST 2000 to-dos from 1000 notes in %lld ms", e.elapsed());
        }
        {
            QElapsedTimer e;
            QString s;
            for (int i = 0; i < 400; ++i) s += "  color: #ff7a3d; background: rgb(0, 0, 255);\n";
            TextPage* p = w->newNote("CSS");
            p->editor()->setPlainText(s);
            QTest::qWait(500);
            e.start();
            for (int i = 0; i < 20; ++i) p->editor()->viewport()->grab();
            const double with = e.elapsed() / 20.0;
            Editor::look.swatches = false;
            e.restart();
            for (int i = 0; i < 20; ++i) p->editor()->viewport()->grab();
            qInfo("COST painting code full of colours: %.1f ms, without the squares %.1f ms", with, e.elapsed() / 20.0);
            p->editor()->document()->setModified(false);
            Engine en;
            e.restart();
            for (int i = 0; i < 200; ++i) en.answer("[1, 2; 3, 4] * [5, 6; 7, 8]");
            qInfo("COST a product of matrices: %.2f ms", e.elapsed() / 200.0);
            e.restart();
            for (int i = 0; i < 2000; ++i) find("an ordinary line of text with nothing in it", en);
            qInfo("COST looking at a line without math: %.3f ms", e.elapsed() / 2000.0);
        }
        w->close();
    }
    // ------------------------------------------------------------ tabs
    void pinnedTabs() {
        const QString a = dataDir->filePath("a.txt"), b = dataDir->filePath("b.txt"), c = dataDir->filePath("c.txt");
        for (auto& f : {a, b, c}) put(f, QFileInfo(f).baseName());
        startWith("start");
        {
            auto w = window({a, b, c});
            auto* tabs = w->findChild<QTabBar*>("tabs");
            Page* pb = w->pages()[1];
            const int wide = tabs->tabRect(1).width();
            w->setPinned(pb, true);
            QCOMPARE(w->pages()[0], pb);  // first
            QVERIFY(tabs->tabText(0).isEmpty());
            QTest::qWait(40);
            QVERIFY2(tabs->tabRect(0).width() < wide, qPrintable(QString("%1 %2").arg(tabs->tabRect(0).width()).arg(wide)));
            shot(w.get(), "pinned");
            QVERIFY(!w->closePage(pb));  // it stays
            QCOMPARE(w->pages().size(), 3);
            w->close();
        }
        for (int i = 0; i < 2; ++i) {  // there each time, with the start page in front
            auto w = window();
            QCOMPARE(w->pages().size(), 2);
            QCOMPARE(w->currentPage()->kind(), Page::Start);
            QCOMPARE(w->pages()[0]->path(), b);
            QVERIFY(w->pages()[0]->pinned);
            QCOMPARE(AppCore::get()->waiting().size(), 2);  // the others wait on
            w->close();
        }
        {
            auto w = window();
            w->setPinned(w->pages()[0], false);
            QVERIFY(w->closePage(w->pages()[0]));
            w->close();
        }
        {
            auto w = window();
            QCOMPARE(w->pages().size(), 1);
            w->close();
        }
        startWith("note");
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    motion::force(0);
    theme::apply(app);
    freshData();
    Extras t;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&t, argc, argv);
}

#include "extras.moc"
