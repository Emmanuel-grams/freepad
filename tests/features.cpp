// The newer features: floating, several windows, writing, notes, painting, debugging, accessibility.
#include "common.h"
#include "version.h"

#include "appcore.h"
#include "comparepage.h"
#include "crypto.h"
#include "history.h"
#include "notes.h"
#include "reminders.h"
#include "diff.h"
#include "markdown.h"
#include "spell.h"
#include "i18n.h"
#include "settingssearch.h"
#include "board/boardfind.h"
#include "board/effectsdialog.h"
#include "board/filterdialog.h"
#include "board/params.h"
#include "board/present.h"
#include "board/templates.h"
#include "access.h"
#include "ai.h"
#include "aipanel.h"
#include "translator.h"
#include "updates.h"
#include "ide/debugger.h"
#include <bcrypt.h>
#include <QLayout>
#include <QSlider>
#include <QScrollArea>
#include <QTcpServer>
#include <QTcpSocket>
#include "speech.h"
#include <QAccessible>
#include "ide/tasks.h"
#include "ide/testpanel.h"
#include <QCryptographicHash>
#include <QListWidget>
#include <QPushButton>
#include <QXmlStreamReader>

class Features : public QObject {
    Q_OBJECT
private slots:
    void init() { freshData(); }
    void cleanupTestCase() { delete dataDir; }

    // ------------------------------------------------------------ floating
    void clicksGoThrough() {
        auto w = window();
        const HWND h = reinterpret_cast<HWND>(w->winId());
        QVERIFY(!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT));
        w->setClickThrough(true);
        QVERIFY(w->clickThrough());
        const auto ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        QVERIFY((ex & WS_EX_TRANSPARENT) && (ex & WS_EX_LAYERED));  // both, or clicks don't reach other programs
        QVERIFY(winapi::isTopmost(w->winId()));
        QVERIFY(w->windowOpacity() < .75);
        QVERIFY(!AppCore::get()->hotkeyText("through").isEmpty());  // a way back
        // and the key turns it off
        int number = 0;
        for (auto& k : AppCore::get()->hotkeys())
            if (k.id == "through") number = k.number;
        PostThreadMessageW(GetCurrentThreadId(), WM_HOTKEY, WPARAM(number), 0);
        QTRY_VERIFY(!w->clickThrough());
        QVERIFY(!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT));
        QVERIFY(!winapi::isTopmost(w->winId()));
        QVERIFY(AppCore::get()->hotkeyText("through").isEmpty());  // given back to other programs
        QTRY_VERIFY(w->windowOpacity() > .98);
    }

    void hotkeys() {
        auto w = window();
        AppCore* c = AppCore::get();
        c->setHotkey("note", QKeySequence("Ctrl+Alt+Shift+F10"), true);
        if (c->hotkeyText("note").isEmpty()) QSKIP("another program has that key");
        const int before = int(w->pages().size());
        w->showMinimized();
        QTest::qWait(60);
        for (auto& k : c->hotkeys())
            if (k.id == "note") PostThreadMessageW(GetCurrentThreadId(), WM_HOTKEY, WPARAM(k.number), 0);
        QTRY_COMPARE(int(w->pages().size()), before + 1);
        QTRY_VERIFY(!w->isMinimized());
        c->setHotkey("note", QKeySequence("Q"), true);  // a bare letter would be lost to every other program
        QVERIFY(c->hotkeyText("note").isEmpty());
        c->setHotkey("note", QKeySequence(), false);
    }

    void savesByItself() {
        auto w = window();
        const QString f = dataDir->filePath("a.txt");
        QString err;
        QVERIFY(textio::writeFile(f, "one", &err));
        w->openFiles({f});
        w->setAutosave("delay");
        note(*w)->editor()->insertPlainText("new ");
        QVERIFY(w->currentPage()->isModified());
        QTRY_VERIFY_WITH_TIMEOUT(!w->currentPage()->isModified(), 5000);
        QByteArray raw;
        QVERIFY(textio::readFile(f, &raw, &err));
        QCOMPARE(raw, QByteArray("new one"));
        // not over somebody else's change
        SayNo no;
        note(*w)->editor()->insertPlainText("x");
        QTest::qSleep(20);
        QVERIFY(textio::writeFile(f, "theirs", &err));
        QTest::qWait(2500);
        QVERIFY(textio::readFile(f, &raw, &err));
        QCOMPARE(raw, QByteArray("theirs"));
        note(*w)->editor()->document()->setModified(false);
        w->setAutosave("off");
    }

    void ownShortcuts() {
        auto w = window();
        QAction* a = w->command("Always on top");
        QVERIFY(a);
        QCOMPARE(a->shortcut(), QKeySequence("Ctrl+Alt+T"));
        AppCore::get()->setKeys("Always on top", {QKeySequence("Ctrl+Alt+P")}, {QKeySequence("Ctrl+Alt+T")});
        QCOMPARE(a->shortcut(), QKeySequence("Ctrl+Alt+P"));
        // remembered, and in new windows too
        MainWindow* x = AppCore::get()->newWindow();
        QCOMPARE(x->command("Always on top")->shortcut(), QKeySequence("Ctrl+Alt+P"));
        delete x;
        AppCore::get()->setKeys("Always on top", {}, {QKeySequence("Ctrl+Alt+T")});  // none at all
        QVERIFY(a->shortcuts().isEmpty());
        AppCore::get()->setKeys("Always on top", {QKeySequence("Ctrl+Alt+T")}, {QKeySequence("Ctrl+Alt+T")});
        QCOMPARE(a->shortcut(), QKeySequence("Ctrl+Alt+T"));
        // no two commands that apply in the same place may share a key
        QStringList clashes;
        const auto& all = w->commands();
        for (int i = 0; i < all.size(); ++i)
            for (int k = i + 1; k < all.size(); ++k)
                if (w->modesOf(all[i].action) & w->modesOf(all[k].action))
                    for (auto& q : all[i].def)
                        if (all[k].def.contains(q)) clashes << q.toString() + ": " + all[i].id + " / " + all[k].id;
        QVERIFY2(clashes.isEmpty(), qPrintable(clashes.join(", ")));
        // and each name is one command
        QSet<QString> names;
        for (auto& c : all) {
            if (names.contains(c.id) && !c.def.isEmpty()) clashes << c.id;
            names << c.id;
        }
        QVERIFY2(clashes.isEmpty(), qPrintable(clashes.join(", ")));
    }

    // ------------------------------------------------------------ windows
    void severalWindows() {
        {
            auto w = window();
            note(*w)->editor()->insertPlainText("first");
            TextPage* second = w->newNote();
            second->editor()->insertPlainText("second");
            MainWindow* x = w->moveToNewWindow(second);
            QVERIFY(x);
            QCOMPARE(w->pages().size(), 1);
            QCOMPARE(x->pages().size(), 1);
            QCOMPARE(qobject_cast<TextPage*>(x->pages()[0])->editor()->toPlainText(), QString("second"));
            QTest::qWait(1200);  // what it left behind is gone
            qobject_cast<TextPage*>(x->pages()[0])->editor()->insertPlainText(" more");
            QCOMPARE(AppCore::get()->windows().size(), 2);
            QVERIFY(w->saveSession());
            AppCore::get()->quit();
        }
        QTest::qWait(20);
        startWith("tabs");
        auto w = window();
        QTRY_COMPARE(AppCore::get()->windows().size(), 2);
        QCOMPARE(note(*w)->editor()->toPlainText(), QString("first"));
        MainWindow* x = AppCore::get()->windows()[1];
        QCOMPARE(qobject_cast<TextPage*>(x->pages()[0])->editor()->toPlainText(), QString("second more"));
        delete x;
    }

    void sideBySide() {
        auto w = window();
        TextPage* p = w->newNote("Python");
        p->editor()->setPlainText("a = 1\nb = 2\n");
        w->splitPage();
        QVERIFY(w->isSplit());
        auto* t = qobject_cast<TextPage*>(w->currentPage());
        QVERIFY(t && t != p && t->twinOf() == p);
        QVERIFY(p->isVisible() && t->isVisible());
        QVERIFY(t->mapTo(w.get(), QPoint(0, 0)).x() > p->mapTo(w.get(), QPoint(0, 0)).x() + 100);
        // both show the same, whichever is edited
        t->editor()->goTo(1, 0);
        t->editor()->insertPlainText("zz\n");
        QCOMPARE(p->editor()->toPlainText(), QString("a = 1\nzz\nb = 2\n"));
        p->editor()->moveCursor(QTextCursor::End);
        p->editor()->insertPlainText("end");
        QCOMPARE(t->editor()->toPlainText(), QString("a = 1\nzz\nb = 2\nend"));
        p->editor()->moveCursor(QTextCursor::Start);
        p->editor()->insertPlainText("top\n");
        QCOMPARE(t->editor()->toPlainText(), p->editor()->toPlainText());
        t->undo();
        t->undo();
        QCOMPARE(p->editor()->toPlainText(), QString("a = 1\nzz\nb = 2\n"));
        QCOMPARE(t->editor()->toPlainText(), p->editor()->toPlainText());
        t->redo();
        QCOMPARE(t->editor()->toPlainText(), p->editor()->toPlainText());
        p->editor()->selectAll();
        p->editor()->insertPlainText("x");
        QCOMPARE(t->editor()->toPlainText(), QString("x"));
        p->editor()->document()->clear();
        QCOMPARE(t->editor()->toPlainText(), QString());
        QRandomGenerator rnd(5);
        for (int i = 0; i < 300; ++i) {  // at random, in either
            Editor* e = rnd.bounded(2) ? p->editor() : t->editor();
            QTextCursor c(e->document());
            const int n = e->document()->characterCount() - 1;
            c.setPosition(rnd.bounded(n + 1));
            if (rnd.bounded(3) == 0) c.setPosition(rnd.bounded(n + 1), QTextCursor::KeepAnchor);
            switch (rnd.bounded(4)) {
            case 0: c.insertText("ab\ncd"); break;
            case 1: c.insertText("\n"); break;
            case 2: c.removeSelectedText(); break;
            default: c.deletePreviousChar(); break;
            }
            QCOMPARE(t->editor()->toPlainText(), p->editor()->toPlainText());
        }
        p->editor()->document()->setModified(false);
        // another tab on the left stays next to it
        BoardPage* b = w->newBoard();
        QVERIFY(b->isVisible() && t->isVisible() && !p->isVisible());
        w->moveToOtherSide(b);
        QVERIFY(w->onRight(b));
        QVERIFY(b->isVisible());
        w->closeSplit();
        QVERIFY(!w->isSplit());
        QVERIFY(!w->pages().contains(t));  // second views go
        QVERIFY(w->pages().contains(b) && w->pages().contains(p));
        // closing a page takes its second view along
        w->splitPage();
        QVERIFY(w->isSplit());
        QVERIFY(w->closePage(b));
        QVERIFY(!w->isSplit());
    }

    void boardTwice() {
        auto w = window();
        BoardPage* p = w->newBoard();
        QTest::qWait(60);
        w->splitPage();
        auto* t = qobject_cast<BoardPage*>(w->currentPage());
        QVERIFY(t && t->board() == p->board());
        QTest::qWait(60);
        t->canvas()->setTool(Tool::Pen);
        drag(t->canvas(), {{140, 140}, {260, 220}});
        QCOMPARE(p->board()->itemCount(), 1);
        w->closeSplit();
        QCOMPARE(p->board()->itemCount(), 1);
        p->board()->setSaved();
    }

    // ------------------------------------------------------------ writing
    void spelling() {
        if (!spell::available()) QSKIP("Windows has no dictionary here");
        const auto m = spell::check("This sentense has a mistake, see https://exampel.com and fooBar or x_y2.");
        QCOMPARE(m.size(), 1);
        QCOMPARE(QString("This sentense has a mistake").mid(m[0].start, m[0].length), QString("sentense"));
        QVERIFY(spell::suggest("sentense").contains("sentence"));
        QVERIFY(spell::check("A perfectly good sentence.").isEmpty());
        spell::ignore("Blorptest");
        QVERIFY(spell::check("Blorptest is fine").isEmpty());
        auto w = window();
        Editor* e = note(*w)->editor();
        e->setFocus();
        e->setPlainText("A sentense here.\nhttps://example.org/a?b=c, and [[Other note]] or me@example.org.");
        e->moveCursor(QTextCursor::End);
        e->refreshMarks();
        int waves = 0, links = 0;
        for (auto& s : e->extraSelections()) {
            waves += s.format.underlineStyle() == QTextCharFormat::WaveUnderline;
            links += s.format.fontUnderline();
        }
        QCOMPARE(waves, 1);
        QCOMPARE(links, 3);
        QCOMPARE(e->linkAt(20), QString("https://example.org/a?b=c"));
        // code isn't prose
        Editor* c = w->newNote("Python")->editor();
        c->setPlainText("sentense = 1");
        c->refreshMarks();
        for (auto& s : c->extraSelections()) QVERIFY(s.format.underlineStyle() != QTextCharFormat::WaveUnderline);
    }

    void listsGoOn() {
        auto w = window();
        Editor* e = note(*w)->editor();
        e->setFocus();
        QTest::keyClicks(e, "- milk");
        QTest::keyClick(e, Qt::Key_Return);
        QTest::keyClicks(e, "eggs");
        QTest::keyClick(e, Qt::Key_Return);
        QTest::keyClick(e, Qt::Key_Return);  // an empty point ends it
        QCOMPARE(e->toPlainText(), QString("- milk\n- eggs\n"));
        QTest::keyClicks(e, "9. nine");
        QTest::keyClick(e, Qt::Key_Return);
        QCOMPARE(e->textCursor().block().text(), QString("10. "));
        e->setPlainText("- [ ] call");
        e->moveCursor(QTextCursor::End);
        QTest::keyClick(e, Qt::Key_Return);
        QCOMPARE(e->textCursor().block().text(), QString("- [ ] "));
        e->goTo(0);
        QTest::keyClick(e, Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(e->toPlainText().startsWith("- [x] call"));
        // by mouse
        QTextCursor c(e->document());
        c.setPosition(3);
        const QPoint at = e->cursorRect(c).center() + QPoint(3, 0);
        QTest::mouseClick(e->viewport(), Qt::LeftButton, {}, at);
        QVERIFY(e->toPlainText().startsWith("- [ ] call"));
    }

    void markdownFormatting() {
        auto w = window();
        TextPage* p = note(*w);
        Editor* e = p->editor();
        e->setPlainText("one two");
        e->selectAll();
        p->format("bold");
        QCOMPARE(e->toPlainText(), QString("**one two**"));
        QVERIFY(p->isMarkdown());  // it became Markdown
        p->format("bold");
        QCOMPARE(e->toPlainText(), QString("one two"));
        p->format("h2");
        QCOMPARE(e->toPlainText(), QString("## one two"));
        p->format("h0");
        e->setPlainText("a\nb\nc");
        e->selectAll();
        p->format("numbers");
        QCOMPARE(e->toPlainText(), QString("1. a\n2. b\n3. c"));
        e->selectAll();
        p->format("check");
        QCOMPARE(e->toPlainText(), QString("- [ ] a\n- [ ] b\n- [ ] c"));
        e->selectAll();
        p->format("check");
        QCOMPARE(e->toPlainText(), QString("a\nb\nc"));
        e->setPlainText("");
        p->format("table");
        QVERIFY(e->toPlainText().startsWith("| Column 1 | Column 2 | Column 3 |\n| --"));
        e->setFocus();
        QTest::keyClicks(e, "A much longer heading");
        QTest::keyClick(e, Qt::Key_Tab);
        QCOMPARE(e->textCursor().selectedText(), QString("Column 2"));
        QVERIFY(e->document()->firstBlock().text().startsWith("| A much longer heading | Column 2"));
        QVERIFY(e->document()->findBlockByNumber(1).text().startsWith("| ---------------------"));
        for (int i = 0; i < 8; ++i) QTest::keyClick(e, Qt::Key_Tab);  // past the end: a new row
        QCOMPARE(e->document()->findBlockByNumber(4).text().count('|'), 4);
        // the page
        e->setPlainText("# Title\n\nText with **bold** and a [link](https://example.org).\n\n- [ ] one\n- [x] two\n\n| a | b |\n|---|---|\n| 1 | 2 |\n\n```python\ndef f():\n    return 1\n```\n\n> wise\n\n[[Other]]\n");
        p->setPreview(true);
        QTest::qWait(400);
        QVERIFY(p->preview()->isVisible());
        const QString page = p->preview()->toPlainText();
        QVERIFY(page.contains("Title") && !page.contains("#") && !page.contains("**"));
        QVERIFY(!p->preview()->document()->rootFrame()->childFrames().isEmpty());  // a real table
        shot(w.get(), "markdown");
        emit p->preview()->checkToggled(0);
        QVERIFY(e->toPlainText().contains("- [x] one"));
        e->document()->setModified(false);
    }

    void columns() {
        auto w = window();
        Editor* e = w->newNote("Python")->editor();
        Editor::look.complete = false;
        e->setPlainText("abcdef\nghijkl\nmn\nopqrst");
        e->setFocus();
        e->selectColumns(0, 2, 3, 4);
        QCOMPARE(e->cursorCount(), 3);  // the short line is left out
        QTest::keyClicks(e, "X");
        QCOMPARE(e->toPlainText(), QString("abXef\nghXkl\nmn\nopXst"));
        e->clearExtraCursors();
        e->setPlainText("aa\nbb\ncc");
        e->goTo(0, 0);
        QTest::keyClick(e, Qt::Key_Down, Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier);
        QTest::keyClick(e, Qt::Key_Down, Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier);
        QTest::keyClick(e, Qt::Key_Right, Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier);
        QCOMPARE(e->cursorCount(), 3);
        QTest::keyClick(e, Qt::Key_Delete);
        QCOMPARE(e->toPlainText(), QString("a\nb\nc"));
        // with the mouse
        e->clearExtraCursors();
        e->setPlainText("12345\n12345\n12345");
        QTextCursor a(e->document()), b(e->document());
        a.setPosition(1);
        b.setPosition(e->positionOf(2, 4));
        const QPoint from = e->cursorRect(a).center(), to = e->cursorRect(b).center();
        QTest::mousePress(e->viewport(), Qt::LeftButton, Qt::AltModifier, from);
        for (int i = 1; i <= 5; ++i) {
            const QPointF at = from + (to - from) * i / 5.0;
            QMouseEvent mv(QEvent::MouseMove, at, e->viewport()->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, Qt::AltModifier);
            QApplication::sendEvent(e->viewport(), &mv);
        }
        QTest::mouseRelease(e->viewport(), Qt::LeftButton, Qt::AltModifier, to);
        QCOMPARE(e->cursorCount(), 3);
        QTest::keyClick(e, Qt::Key_Backspace);
        QCOMPARE(e->toPlainText(), QString("15\n15\n15"));
        e->document()->setModified(false);
        Editor::look.complete = true;
    }

    void bookmarks() {
        auto w = window();
        Editor* e = note(*w)->editor();
        e->setPlainText(QString("line\n").repeated(40));
        e->goTo(5);
        e->toggleBookmark();
        e->goTo(20);
        e->toggleBookmark();
        e->goTo(0);
        e->insertPlainText("new\nnew\n");  // they stay with their lines
        QCOMPARE(e->bookmarks(), QList<int>({7, 22}));
        e->goBookmark(1);
        QCOMPARE(e->textCursor().blockNumber(), 7);
        e->goBookmark(1);
        e->goBookmark(1);
        QCOMPARE(e->textCursor().blockNumber(), 7);  // round and round
        e->goBookmark(-1);
        QCOMPARE(e->textCursor().blockNumber(), 22);
        e->toggleBookmark();
        QCOMPARE(e->bookmarks(), QList<int>({7}));
        // and come back with the tab
        w->close();
        w.reset();
        startWith("tabs");
        w = window();
        QCOMPARE(note(*w)->editor()->bookmarks(), QList<int>({7}));
    }

    void macros() {
        auto w = window();
        Editor* e = note(*w)->editor();
        e->setPlainText("a\nb\nc\nd\n");
        e->goTo(0);
        w->activateWindow();
        e->setFocus();
        QTRY_VERIFY(QApplication::focusWidget() == e || !w->isActiveWindow());
        if (QApplication::focusWidget() != e) QSKIP("another window is in front");
        w->startMacro();
        QTest::keyClick(e, Qt::Key_Home);
        QTest::keyClicks(e, "> ");
        QTest::keyClick(e, Qt::Key_End);
        QTest::keyClicks(e, ";");
        QTest::keyClick(e, Qt::Key_Down);
        w->stopMacro();
        QCOMPARE(e->toPlainText(), QString("> a;\nb\nc\nd\n"));
        w->playMacro();
        QCOMPARE(e->toPlainText(), QString("> a;\n> b;\nc\nd\n"));
        w->playMacro(2);
        QCOMPARE(e->toPlainText(), QString("> a;\n> b;\n> c;\n> d;\n"));
        e->document()->setModified(false);
    }

    void compares() {
        QVector<diff::Span> ia, ib;
        const auto p = diff::lines({"a", "b", "c", "d"}, {"a", "x", "c", "d", "e"});
        QCOMPARE(p.size(), 4);
        QVERIFY(p[0].same && !p[1].same && p[2].same && !p[3].same);
        QCOMPARE(p[3].bn, 1);
        diff::words("the quick fox", "the slow fox", &ia, &ib);
        QCOMPARE(ia.size(), 1);
        QCOMPARE(ia[0].start, 4);
        QCOMPARE(ib[0].length, 4);
        QRandomGenerator rnd(9);
        for (int n = 0; n < 60; ++n) {  // whatever it finds, it must turn the one into the other
            QStringList a, b;
            for (int i = 0; i < int(rnd.bounded(60)); ++i) a << QString(QChar('a' + int(rnd.bounded(6))));
            for (int i = 0; i < int(rnd.bounded(60)); ++i) b << QString(QChar('a' + int(rnd.bounded(6))));
            QStringList r;
            int at = 0;
            for (auto& q : diff::lines(a, b)) {
                QCOMPARE(q.a, at);
                at += q.an;
                if (q.same) QCOMPARE(a.mid(q.a, q.an), b.mid(q.b, q.bn));
                r << b.mid(q.b, q.bn);
            }
            QCOMPARE(r, b);
            QCOMPARE(at, a.size());
        }
        auto w = window();
        TextPage* x = w->newNote();
        x->editor()->setPlainText("one\ntwo\nthree\nfour\nfive");
        TextPage* y = w->newNote();
        y->editor()->setPlainText("one\n2\nthree\nfive\nsix");
        ComparePage* c = w->compare(x, y);
        QTest::qWait(60);
        QCOMPARE(c->differences(), 3);
        shot(w.get(), "compare");
        c->take(0, true);
        QCOMPARE(y->editor()->toPlainText(), QString("one\ntwo\nthree\nfive\nsix"));
        c->take(0, true);
        QCOMPARE(y->editor()->toPlainText(), QString("one\ntwo\nthree\nfour\nfive\nsix"));
        c->take(0, false);
        QCOMPARE(x->editor()->toPlainText(), y->editor()->toPlainText());
        QCOMPARE(c->differences(), 0);
        for (auto* q : {x, y}) q->editor()->document()->setModified(false);
    }

    void linksAreHarmless() {
        auto w = window();
        const int before = int(w->pages().size());
        w->openLink("javascript:alert(1)");
        w->openLink("ms-settings:display");
        w->openLink("file:///C:/no/such/file.txt");
        QCOMPARE(int(w->pages().size()), before);
        QString err;
        QVERIFY(textio::writeFile(dataDir->filePath("Plan.md"), "# Plan", &err));
        QVERIFY(textio::writeFile(dataDir->filePath("a.md"), "[[Plan]]", &err));
        w->openFiles({dataDir->filePath("a.md")});
        w->openLink("[[Plan]]");
        QCOMPARE(w->currentPage()->title(), QString("Plan.md"));
        w->openLink("[[Not there yet]]");
        QCOMPARE(w->currentPage()->title(), QString("Not there yet"));
        note(*w)->editor()->document()->setModified(false);
    }

    // ------------------------------------------------------------ notes
    void encryption() {
        const QByteArray plain = QString::fromUtf8("geheim 🔐\nline").toUtf8();
        const auto k = crypto::makeKey("correct horse");
        const QByteArray a = crypto::seal(plain, k, "text"), b = crypto::seal(plain, k, "text");
        QVERIFY(crypto::isSealed(a) && a != b);  // never twice the same
        QVERIFY(!a.contains("geheim"));
        QByteArray out;
        crypto::Key k2;
        QString kind;
        QVERIFY(!crypto::open(a, "wrong horse", &out, &k2, &kind));
        QVERIFY(crypto::open(a, "correct horse", &out, &k2, &kind));
        QCOMPARE(out, plain);
        QCOMPARE(kind, QString("text"));
        QVERIFY(crypto::openWith(b, k2, &out));
        for (int i : {30, 60, int(a.size()) / 2, int(a.size()) - 3}) {  // any change is noticed
            QByteArray bad = a;
            bad[i] = char(bad[i] ^ 1);
            QVERIFY(!crypto::open(bad, "correct horse", &out, nullptr, nullptr));
        }
        QVERIFY(!crypto::open("FREEPAD LOCKED 1\ngarbage", "x", &out, nullptr, nullptr));
    }

    void protectedNotes() {
        const QString f = dataDir->filePath("secret.md");
        QString err;
        {
            auto w = window();
            TextPage* p = w->newNote();
            p->editor()->setPlainText("the hidden words #private");
            QVERIFY(p->save(f, &err));
            QVERIFY(!history::versions(f).isEmpty());
            p->protect(crypto::makeKey("open sesame"));
            history::forget(f);
            QVERIFY(p->save(f, &err));
            QByteArray raw;
            QVERIFY(textio::readFile(f, &raw, &err));
            QVERIFY(crypto::isSealed(raw) && !raw.contains("hidden"));
            p->editor()->insertPlainText("more ");
            QVERIFY(w->saveSession());  // unsaved changes are kept, but not in the clear
            for (auto& x : QDir(dataDir->filePath("session")).entryInfoList(QDir::Files)) {
                QVERIFY(textio::readFile(x.absoluteFilePath(), &raw, &err));
                QVERIFY2(!raw.contains("hidden"), qPrintable(x.fileName()));
            }
            for (auto& v : history::versions(f)) QVERIFY(!history::read(v).contains("hidden"));
            w->lockPages();
            QVERIFY(p->isLocked());
            QCOMPARE(p->editor()->toPlainText(), QString());
            QVERIFY(p->isModified());
            QVERIFY(!p->unlock("close sesame"));
            QVERIFY(p->unlock("open sesame"));
            QCOMPARE(p->editor()->toPlainText(), QString("more the hidden words #private"));
            QVERIFY(p->isModified());
            // it is nobody's business what it says
            for (auto& n : w->notesPanel()->openNotes()) QVERIFY(!n.text.contains("hidden"));
            w->lockPages();
            shot(w.get(), "locked");
            w->close();
        }
        {  // it waits on the start page, and that doesn't say what is in it
            auto w = window();
            const auto u = AppCore::get()->unsavedWaiting();
            QCOMPARE(u.size(), 1);
            QCOMPARE(u[0].note, QString("locked"));
            QVERIFY(u[0].detail.isEmpty());
            w->close();
        }
        startWith("tabs");
        auto w = window();
        TextPage* p = nullptr;
        for (auto* x : w->pages())
            if (x->path() == f || x->isLocked()) p = qobject_cast<TextPage*>(x);
        QVERIFY(p && p->isLocked());
        QVERIFY(p->unlock("open sesame"));
        QCOMPARE(p->editor()->toPlainText(), QString("more the hidden words #private"));
        QVERIFY(w->savePage(p));
        // a fresh start, from the file
        QVERIFY(w->closePage(p));
        w->openFiles({f});
        p = note(*w);
        QVERIFY(p && p->isLocked());
        QVERIFY(p->unlock("open sesame"));
        p->unprotect();
        QVERIFY(p->save(f, &err));
        QByteArray raw;
        QVERIFY(textio::readFile(f, &raw, &err));
        QVERIFY(raw.contains("hidden words"));
    }

    void protectedBoard() {
        auto w = window();
        BoardPage* b = w->newBoard();
        b->board()->addItem(b->board()->active(), rect(0, 0, 50, 50, Qt::red));
        b->board()->commit("x");
        b->protect(crypto::makeKey("pw"));
        const QString f = dataDir->filePath("b.freepad");
        QString err;
        QVERIFY(b->save(f, &err));
        w->lockPages();
        QVERIFY(b->isLocked());
        QCOMPARE(b->board()->itemCount(), 0);
        QVERIFY(b->unlock("pw"));
        QCOMPARE(b->board()->itemCount(), 1);
        QVERIFY(!b->isModified());
    }

    void earlierVersions() {
        const QString f = dataDir->filePath("h.txt");
        QString err;
        QVERIFY(textio::writeFile(f, "before Freepad", &err));
        auto w = window();
        w->openFiles({f});
        TextPage* p = note(*w);
        for (const char* s : {"first", "second", "third"}) {
            p->editor()->setPlainText(s);
            QVERIFY(p->save(f, &err));
            QTest::qSleep(3);
        }
        auto v = history::versions(f);
        QCOMPARE(v.size(), 4);
        QCOMPARE(history::read(v[0]), QByteArray("third"));
        QCOMPARE(history::read(v[3]), QByteArray("before Freepad"));
        QVERIFY(p->save(f, &err));  // the same again isn't a new one
        QCOMPARE(history::versions(f).size(), 4);
        ComparePage* c = w->compareTexts("old", QString::fromUtf8(history::read(v[2])), p->title(), p);
        c->take(0, true);
        QCOMPARE(p->editor()->toPlainText(), QString("first"));
        p->editor()->document()->setModified(false);
    }

    void allNotes() {
        const QString dir = dataDir->filePath("notes");
        QDir().mkpath(dir + "/work");
        QString err;
        for (auto& [f, s] : std::initializer_list<std::pair<const char*, const char*>>{{"Plan.md", "# Plan\nbuy paint #home\nsee [[Colours]]"}, {"Colours.md", "red and blue #home #art"}, {"work/Meeting.txt", "talk about the budget #work"}})
            QVERIFY(textio::writeFile(dir + "/" + f, s, &err));
        Board b;
        auto ti = std::make_shared<TextItem>();
        auto d = ti->copyDoc();
        d->setPlainText("sketch of the kitchen");
        ti->setDoc(d);
        ti->layout();
        b.addItem(b.active(), ti);
        b.commit("x");
        QVERIFY(textio::writeFile(dir + "/House.freepad", b.toBytes(), &err));
        auto w = window();
        NoteIndex* n = AppCore::get()->notes();
        n->setFolder(dir);
        QTRY_COMPARE(n->all().size(), 4);
        QCOMPARE(n->tags().value("home"), 2);
        w->showNotes();
        QTRY_COMPARE(w->notesPanel()->shown(), 4);
        auto* field = w->notesPanel()->findChild<SearchField*>();
        field->setText("budget");
        QTRY_COMPARE(w->notesPanel()->shown(), 1);
        field->setText("kitchen");  // on the whiteboard
        QTRY_COMPARE(w->notesPanel()->shown(), 1);
        field->setText("#home");
        QTRY_COMPARE(w->notesPanel()->shown(), 2);
        field->setText("#home blue");
        QTRY_COMPARE(w->notesPanel()->shown(), 1);
        field->clear();
        w->openFiles({dir + "/Colours.md"});
        QTRY_COMPARE(w->notesPanel()->shown(), 5);  // and what links here
        shot(w.get(), "notes");
        w->openLink("[[meeting]]");
        QCOMPARE(w->currentPage()->title(), QString("Meeting.txt"));
        QVERIFY(textio::writeFile(dir + "/New one.md", "fresh", &err));
        QTRY_COMPARE_WITH_TIMEOUT(n->all().size(), 5, 5000);  // it keeps up with the folder
        w->showSide("");
        QVERIFY(!w->sidebar()->isVisible());
    }

    void reminders() {
        auto w = window();
        Reminders* r = AppCore::get()->reminders();
        Reminder a;
        a.text = "call";
        a.when = QDateTime::currentDateTime().addDays(1);
        r->add(a);
        Reminder b;
        b.text = "now";
        b.when = QDateTime::currentDateTime().addSecs(-5);
        b.repeat = "day";
        r->add(b);
        QCOMPARE(r->all().size(), 2);
        QCOMPARE(r->all().first().text, QString("now"));
        r->check();
        ReminderPopup* pop = nullptr;
        for (auto* x : QApplication::topLevelWidgets())
            if (auto* q = qobject_cast<ReminderPopup*>(x)) pop = q;
        QVERIFY(pop && pop->isVisible());
        shot(pop, "reminder");
        r->check();  // once is enough
        int n = 0;
        for (auto* x : QApplication::topLevelWidgets()) n += qobject_cast<ReminderPopup*>(x) && x->isVisible();
        QCOMPARE(n, 1);
        const QString id = pop->id();
        pop->close();
        r->done(id);  // it repeats
        QCOMPARE(r->all().size(), 2);
        QVERIFY(r->all().first().when > QDateTime::currentDateTime().addSecs(86000));
        r->snooze(id, 5);
        QVERIFY(qAbs(r->all().first().when.secsTo(QDateTime::currentDateTime()) + 300) < 3);
        r->remove(id);
        QCOMPARE(r->all().size(), 1);
        // a Friday's next weekday is Monday
        const QDateTime fri(QDate(2031, 1, 3), QTime(9, 0));
        QCOMPARE(Reminders::next(fri, "weekday").date(), QDate(2031, 1, 6));
        w.reset();
        w = window();
        QCOMPARE(AppCore::get()->reminders()->all().size(), 1);
    }

private:
    // ------------------------------------------------------------ boards
    BoardPage* freshBoard(MainWindow& w) {
        BoardPage* b = w.newBoard();
        QTest::qWait(50);
        b->canvas()->setView(1, QPointF(0, 0));
        Canvas::opt.snap = false;
        return b;
    }
    ItemPtr only(BoardPage* b, int i = 0) { return b->board()->node(b->board()->active())->items.value(i); }
    static std::shared_ptr<const ShapeItem> shapeOf(const ItemPtr& i) { return std::static_pointer_cast<const ShapeItem>(i); }

private slots:
    void arrowsStayAttached() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        auto r1 = rect(-200, -40, 80, 80, Qt::red), r2 = rect(100, -40, 80, 80, Qt::blue);
        m.addItem(m.active(), r1);
        m.addItem(m.active(), r2);
        m.commit("x");
        Canvas::opt.shape = ShapeItem::Arrow;
        c->setTool(Tool::Shape);
        auto at = [&](double x, double y) { return c->toWidget(QPointF(x, y)).toPoint(); };
        drag(c, {at(-160, 0), at(-50, 10), at(140, 5)});
        auto l = shapeOf(only(b, 2));
        QVERIFY(l);
        QCOMPARE(l->fromId, r1->id);
        QCOMPARE(l->toId, r2->id);
        // its ends are on the edges, not in the middles
        QVERIFY(qAbs(l->worldA().x() + 120) < 8);
        QVERIFY(qAbs(l->worldB().x() - 100) < 8);
        // moving one takes the end along
        c->setTool(Tool::Select);
        drag(c, {at(140, 20), at(140, 100), at(140, 220)});
        QCOMPARE(m.find(r2->id).item->c, QPointF(140, 200));
        l = shapeOf(m.find(l->id).item);
        const QPointF e = l->worldB();
        const QRectF box(100, 160, 80, 80);
        QVERIFY2(box.adjusted(-8, -8, 8, 8).contains(e) && !box.adjusted(6, 6, -6, -6).contains(e), qPrintable(QString("%1, %2").arg(e.x()).arg(e.y())));
        m.undo();
        QVERIFY(qAbs(shapeOf(m.find(l->id).item)->worldB().x() - 100) < 8);
        // written and read again, it is still attached to the same things
        Board n;
        QString err;
        QVERIFY2(n.fromBytes(m.toBytes(), &err), qPrintable(err));
        const auto& items = n.root()[0].items;
        QCOMPARE(items.size(), 3);
        QCOMPARE(shapeOf(items[2])->fromId, items[0]->id);
        QCOMPARE(shapeOf(items[2])->toId, items[1]->id);
        // and copies of all three belong to each other
        c->selectAll();
        c->duplicateSelection();
        const auto copies = c->selectedItems();
        QCOMPARE(copies.size(), 3);
        QCOMPARE(shapeOf(copies[2])->fromId, copies[0]->id);
        // deleting what it's attached to leaves the line
        m.removeItems({r1->id});
        m.commit("x");
        m.updateConnectors();
        QVERIFY(m.find(l->id));
        // routes
        c->select({l->id});
        for (int route : {1, 2, 0}) {
            c->applyRoute(route);
            QCOMPARE(shapeOf(m.find(l->id).item)->route, route);
            m.render(m.root(), QRectF(-300, -200, 700, 500), 1, Qt::black);
        }
        c->applyHeads(ShapeItem::Dot, ShapeItem::DiamondHead);
        QCOMPARE(shapeOf(m.find(l->id).item)->headA, int(ShapeItem::Dot));
    }

    void snapsIntoPlace() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        Canvas::opt.snap = true;
        auto a = rect(-200, -50, 100, 100, Qt::red), d = rect(50, 60, 100, 100, Qt::blue);
        m.addItem(m.active(), a);
        m.addItem(m.active(), d);
        m.commit("x");
        c->setTool(Tool::Select);
        auto at = [&](double x, double y) { return c->toWidget(QPointF(x, y)).toPoint(); };
        drag(c, {at(100, 110), at(100, 60), at(101, 4)});  // 106 up: 4 away from level with the other
        QCOMPARE(m.find(d->id).item->c.y(), 0.0);
        m.undo();
        drag(c, {at(100, 110), at(100, 60), at(101, 4)}, Qt::ControlModifier);  // not with Ctrl
        QVERIFY(m.find(d->id).item->c.y() != 0.0);
        m.undo();
        Canvas::opt.snap = false;
        Canvas::opt.snapGrid = true;
        drag(c, {at(100, 110), at(120, 110), at(133, 113)});
        QCOMPARE(std::fmod(m.find(d->id).item->c.x() - 50, 24), 0.0);
    }

    void groupsAndAlignment() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        auto r1 = rect(-200, -100, 50, 50, Qt::red), r2 = rect(-100, -60, 80, 50, Qt::blue), r3 = rect(100, 20, 30, 50, Qt::green);
        for (auto& r : {r1, r2, r3}) m.addItem(m.active(), r);
        m.commit("x");
        auto x = [&](const ItemPtr& i) { return m.find(i->id).item->outline().boundingRect(); };
        c->select({r1->id, r2->id, r3->id});
        c->alignSelection(0);
        QCOMPARE(x(r2).left(), -200.0);
        QCOMPARE(x(r3).left(), -200.0);
        m.undo();
        c->select({r1->id, r2->id, r3->id});
        c->alignSelection(5);
        QCOMPARE(qRound(x(r1).bottom()), 70);
        m.undo();
        c->select({r1->id, r2->id, r3->id});
        c->distributeSelection(true);
        QCOMPARE(qRound(x(r2).left() - x(r1).right()), qRound(x(r3).left() - x(r2).right()));
        m.undo();
        // a group is picked together and moves together
        c->select({r1->id, r2->id});
        c->groupSelection();
        c->select({});
        c->setTool(Tool::Select);
        QTest::mouseClick(c, Qt::LeftButton, {}, c->toWidget(QPointF(-175, -75)).toPoint());
        QCOMPARE(c->selection().size(), 2);
        QVERIFY(c->canUngroup());
        c->alignSelection(0);  // a single unit: nothing to line up
        QCOMPARE(x(r2).left(), -100.0);
        c->ungroupSelection();
        c->select({});
        QTest::mouseClick(c, Qt::LeftButton, {}, c->toWidget(QPointF(-175, -75)).toPoint());
        QCOMPARE(c->selection().size(), 1);
        // flipping swaps sides
        c->select({r1->id, r3->id});
        c->flipSelection(true);
        QVERIFY(x(r1).left() > x(r3).left());
        // lasso
        c->select({});
        c->setTool(Tool::Lasso);
        auto at = [&](double px, double py) { return c->toWidget(QPointF(px, py)).toPoint(); };
        const QRectF t = x(r2);
        drag(c, {at(t.left() - 15, t.top() - 15), at(t.right() + 15, t.top() - 15), at(t.right() + 15, t.bottom() + 15), at(t.left() - 15, t.bottom() + 15), at(t.left() - 15, t.top() - 10)});
        QCOMPARE(c->selection(), QVector<int>{r2->id});
    }

    void drawnShapesBecomeNeat() {
        auto ring = [](double rx, double ry) {
            QPolygonF p;
            for (int i = 0; i <= 60; ++i) {
                const double a = i / 60.0 * 2 * M_PI, k = 1 + .03 * std::sin(a * 5);
                p << QPointF(rx * k * std::cos(a), ry * k * std::sin(a));
            }
            return p;
        };
        auto corners = [](QPolygonF c, bool closed) {
            QPolygonF p;
            if (closed) c << c.first();
            for (int i = 1; i < c.size(); ++i)
                for (int k = 0; k < 20; ++k) p << c[i - 1] + (c[i] - c[i - 1]) * k / 20.0 + QPointF(std::sin(k * 2.1) * 1.5, std::cos(k * 1.7) * 1.5);
            p << c.last();
            return p;
        };
        auto type = [](const QPolygonF& p) {
            const auto i = Canvas::recognise(p);
            return i ? int(std::static_pointer_cast<ShapeItem>(i)->type) : -1;
        };
        QCOMPARE(type(ring(80, 78)), int(ShapeItem::Ellipse));
        QCOMPARE(type(ring(120, 60)), int(ShapeItem::Ellipse));
        QCOMPARE(type(corners({{0, 0}, {160, 4}, {157, 100}, {-3, 98}}, true)), int(ShapeItem::Rect));
        QCOMPARE(type(corners({{80, 0}, {160, 120}, {0, 124}}, true)), int(ShapeItem::Triangle));
        QCOMPARE(type(corners({{80, 0}, {160, 60}, {82, 122}, {0, 61}}, true)), int(ShapeItem::Diamond));
        QCOMPARE(type(corners({{0, 0}, {200, 6}}, false)), int(ShapeItem::Line));
        QCOMPARE(type(corners({{0, 0}, {60, 90}, {120, 0}, {180, 90}, {240, 10}}, false)), -1);  // writing stays writing
        // circles are round
        const auto c = std::static_pointer_cast<ShapeItem>(Canvas::recognise(ring(80, 78)));
        QCOMPARE(c->w, c->h);

        auto w = window();
        BoardPage* b = freshBoard(*w);
        Canvas::opt.tidy = true;
        Canvas::opt.smoothing = 0;
        b->canvas()->setTool(Tool::Pen);
        QList<QPoint> path;
        for (int i = 0; i <= 40; ++i) path << b->canvas()->toWidget(QPointF(100 * std::cos(i / 40.0 * 2 * M_PI), 100 * std::sin(i / 40.0 * 2 * M_PI))).toPoint();
        drag(b->canvas(), path);
        QCOMPARE(only(b)->kind(), Item::Shape);
        QCOMPARE(shapeOf(only(b))->type, ShapeItem::Ellipse);
        b->undo();
        QVERIFY(!only(b));
    }

    void fillsClosedAreas() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Canvas* c = b->canvas();
        Canvas::opt.smoothing = 0;
        Canvas::opt.color = QColor("#f4f4f6");
        c->setTool(Tool::Pen);
        QList<QPoint> path;
        for (int i = 0; i <= 40; ++i) path << c->toWidget(QPointF(100 * std::cos(i / 40.0 * 2 * M_PI), 100 * std::sin(i / 40.0 * 2 * M_PI))).toPoint();
        path << path[1];
        drag(c, path);
        QCOMPARE(only(b)->kind(), Item::Stroke);
        Canvas::opt.color = QColor("#ff0000");
        c->setTool(Tool::Fill);
        QTest::mouseClick(c, Qt::LeftButton, {}, c->toWidget(QPointF(10, 10)).toPoint());
        QCOMPARE(b->board()->itemCount(), 2);
        QCOMPARE(only(b, 0)->kind(), Item::Image);  // under the line
        const QImage img = whole(*b->board(), QRectF(-150, -150, 300, 300));
        QCOMPARE(img.pixelColor(150, 150), QColor("#ff0000"));
        QCOMPARE(img.pixelColor(150, 70), QColor("#ff0000"));
        QCOMPARE(img.pixelColor(10, 10), b->board()->state().background);
        QCOMPARE(img.pixelColor(150, 50), QColor("#f4f4f6"));  // the line itself
        // outside isn't closed
        QTest::mouseClick(c, Qt::LeftButton, {}, c->toWidget(QPointF(150, 150)).toPoint());
        QCOMPARE(b->board()->itemCount(), 2);
        // shapes are filled themselves
        auto r = rect(-40, 120, 60, 60, Qt::transparent);
        b->board()->addItem(b->board()->active(), r);
        b->board()->commit("x");
        QTest::mouseClick(c, Qt::LeftButton, {}, c->toWidget(QPointF(-10, 150)).toPoint());
        QCOMPARE(shapeOf(b->board()->find(r->id).item)->fill, QColor("#ff0000"));
    }

    void framesMoveWhatIsInThem() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        auto in = rect(-50, -30, 40, 40, Qt::red), outside = rect(250, 0, 40, 40, Qt::blue);
        m.addItem(m.active(), in);
        m.addItem(m.active(), outside);
        m.commit("x");
        c->setTool(Tool::Frame);
        auto at = [&](double x, double y) { return c->toWidget(QPointF(x, y)).toPoint(); };
        drag(c, {at(-150, -100), at(0, 0), at(150, 100)});
        QCOMPARE(m.frames().size(), 1);
        const int f = m.frames().first()->id;
        QCOMPARE(m.inFrame(f), QVector<int>{in->id});
        c->setTool(Tool::Select);
        c->select({});
        drag(c, {at(-150, 0), at(-150, 30), at(-150, 60)});  // by its edge
        QCOMPARE(m.find(in->id).item->c, QPointF(-30, 50));
        QCOMPARE(m.find(outside->id).item->c, QPointF(270, 20));
        // presenting
        auto f2 = std::make_shared<FrameItem>();
        f2->c = QPointF(400, 100);
        f2->w = 160;
        f2->h = 90;
        f2->title = "Second";
        m.addItem(m.active(), f2);
        m.commit("x");
        auto* p = new Presenter(&m, 0, nullptr);
        p->resize(640, 360);
        p->show();
        QCOMPARE(p->pages(), 2);
        QTest::keyClick(p, Qt::Key_Right);
        QCOMPARE(p->page(), 1);
        QTest::keyClick(p, Qt::Key_Right);  // the last one stays
        QCOMPARE(p->page(), 1);
        QTest::keyClick(p, Qt::Key_Home);
        QCOMPARE(p->page(), 0);
        shot(p, "present");
        QSignalSpy gone(p, &QObject::destroyed);
        QTest::keyClick(p, Qt::Key_Escape);
        QTRY_COMPARE(gone.count(), 1);
        // a PDF with a page for each
        const QString pdf = dataDir->path() + "/pages.pdf";
        QCOMPARE(b->exportPages(pdf), QString());
        QFile file(pdf);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().count("/Type /Page\n"), 2);
    }

    void boardsAsSvg() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        for (auto& t : templates::all()) {
            auto items = templates::make(t.id, m.state().background);
            QVERIFY2(!items.isEmpty(), qPrintable(t.id));
            templates::place(items, QPointF(0, 0));
            m.clear();
            for (auto& i : items) m.addItem(m.active(), i);
            m.touch();
            const QRectF box = m.contentBounds();
            QVERIFY2(qAbs(box.center().x()) < 160 && qAbs(box.center().y()) < 160, qPrintable(t.id));
            const QString svg = m.toSvg(box, m.state().background);
            QXmlStreamReader x(svg);
            int shapes = 0;
            while (!x.atEnd()) {
                x.readNext();
                if (x.isStartElement()) ++shapes;
            }
            QVERIFY2(!x.hasError(), qPrintable(t.id + ": " + x.errorString()));
            QVERIFY2(shapes > items.size() / 2, qPrintable(t.id));
        }
        QTemporaryDir d;
        QCOMPARE(b->exportTo(d.path() + "/a.svg", true), QString());
        QVERIFY(QFileInfo(d.path() + "/a.svg").size() > 400);
    }

    void findsWordsOnBoards() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        auto items = templates::make("swot", b->board()->state().background);
        b->canvas()->insertItems(items, "Template");
        trigger(*w, "Find on the board…");
        auto* f = b->canvas()->findChild<BoardFind*>();
        QVERIFY(f && f->isVisible());
        f->field()->setText("streng");
        QCOMPARE(f->hits(), 1);
        QCOMPARE(b->canvas()->selection().size(), 1);
        f->field()->setText("nothing like that");
        QCOMPARE(f->hits(), 0);
        QTest::keyClick(f->field(), Qt::Key_Escape);
        QVERIFY(!f->isVisible());
    }

    void picturesCropAndFilter() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        QImage img(200, 100, QImage::Format_ARGB32);
        img.fill(QColor("#204060"));
        QPainter(&img).fillRect(100, 0, 100, 100, QColor("#c08040"));
        c->insertImage(img, QPointF(0, 0));
        const int id = only(b)->id;
        const QRectF was = only(b)->outline().boundingRect();
        c->startCrop(id);
        QVERIFY(c->cropping());
        const QPoint left = c->toWidget(QPointF(was.left(), was.center().y())).toPoint();
        drag(c, {left, left + QPoint(30, 0), c->toWidget(QPointF(was.center().x(), 0)).toPoint()});
        c->finishCrop(true);
        auto im = std::static_pointer_cast<const ImageItem>(m.find(id).item);
        QVERIFY(qAbs(im->crop.x() - .5) < .02 && qAbs(im->crop.width() - .5) < .02);
        QVERIFY(qAbs(im->outline().boundingRect().left() - was.center().x()) < 2);  // what is left stayed where it was
        QCOMPARE(whole(m, QRectF(-200, -100, 400, 200)).pixelColor(int(200 + was.width() / 4), 100), QColor("#c08040"));
        b->undo();
        QCOMPARE(std::static_pointer_cast<const ImageItem>(m.find(id).item)->crop, QRectF(0, 0, 1, 1));
        // filters: a preview that can be taken back
        c->select({id});
        c->filterSelection(adjust::Invert, {}, false);
        QVERIFY(std::static_pointer_cast<const ImageItem>(m.find(id).item)->img.pixelColor(10, 10) != QColor("#204060"));
        c->cancelFilter();
        QCOMPARE(std::static_pointer_cast<const ImageItem>(m.find(id).item)->img.pixelColor(10, 10), QColor("#204060"));
        c->filterSelection(adjust::Invert, {}, true);
        QCOMPARE(std::static_pointer_cast<const ImageItem>(m.find(id).item)->img.pixelColor(10, 10), QColor("#dfbf9f"));
        b->undo();
        QCOMPARE(std::static_pointer_cast<const ImageItem>(m.find(id).item)->img.pixelColor(10, 10), QColor("#204060"));
        for (auto& i : adjust::all()) {
            c->select({id});
            c->filterSelection(i.kind, adjust::defaults(i.kind), true);
            QCOMPARE(std::static_pointer_cast<const ImageItem>(m.find(id).item)->img.size(), QSize(200, 100));
        }
    }

    // what others made comes with its licence
    void licences() {
        const QString dir = QStringLiteral(FREEPAD_SOURCE_DIR);
        auto read = [](const QString& f) {
            QFile x(f);
            return x.open(QIODevice::ReadOnly) ? QString::fromUtf8(x.readAll()) : QString();
        };
        const QString notice = read(dir + "/THIRD-PARTY.txt");
        static const QRegularExpression named("licenses/([\\w.+\\-/]+\\.txt)");
        int n = 0;
        auto it = named.globalMatch(notice);
        while (it.hasNext()) {
            const QString f = it.next().captured(1);
            QVERIFY2(QFileInfo(dir + "/licenses/" + f).size() > 500, qPrintable(f));
            ++n;
        }
        QVERIFY(n >= 5);
        QVERIFY(read(dir + "/licenses/LGPL-3.0.txt").contains("GNU LESSER GENERAL PUBLIC LICENSE"));
        QVERIFY(read(dir + "/licenses/GPL-3.0.txt").contains("GNU GENERAL PUBLIC LICENSE"));
        // the Qt that is used is the one whose contents are listed
        QVERIFY2(read(dir + "/licenses/Qt-contains.txt").startsWith(QString("Software of others inside Qt %1's").arg(qVersion())), qVersion());
        QVERIFY(notice.contains(QString("Qt %1 ").arg(qVersion())));
        QVERIFY(read(dir + "/build.ps1").contains("Copy-Item -Recurse licenses"));
        // its own
        QVERIFY(read(dir + "/LICENSE").trimmed().startsWith("GNU GENERAL PUBLIC LICENSE"));
        QVERIFY(read(dir + "/build.ps1").contains("Copy-Item LICENSE"));
        QVERIFY(read(dir + "/src/syntax/LICENSE").contains("Permission is hereby granted"));
        // each language inside KSyntaxHighlighting, with a text for its licence
        static const QRegularExpression entry("^\\S.*\\([\\w.+\\-]+\\.xml\\)    [^(\n]+(?:\\(([\\w.\\-]+\\.txt)\\))?$", QRegularExpression::MultilineOption);
        int languages = 0;
        for (auto i = entry.globalMatch(read(dir + "/licenses/KSyntaxHighlighting/contents.txt")); i.hasNext(); ++languages)
            if (const QString f = i.next().captured(1); !f.isEmpty())
                QVERIFY2(QFileInfo::exists(dir + "/licenses/KSyntaxHighlighting/" + f) || QFileInfo::exists(dir + "/licenses/" + f), qPrintable(f));
        QVERIFY2(languages > 400, qPrintable(QString::number(languages)));
        // About opens both, where they are next to the program
        auto buttons = [](SettingsDialog& s) {
            QList<QPushButton*> l;
            for (auto* x : s.findChildren<QPushButton*>())
                if (x->text() == "Show") l << x;
            return l;
        };
        const QString here = QCoreApplication::applicationDirPath() + "/";
        const QStringList files{"LICENSE.txt", "THIRD-PARTY.txt"}, from{"/LICENSE", "/THIRD-PARTY.txt"};
        QStringList copied;
        auto tidy = qScopeGuard([&] {
            for (auto& f : copied) QFile::remove(f);
        });
        auto w = window();
        for (int k = 0; k < 2; ++k) {
            SettingsDialog d(w.get(), "About");
            QCOMPARE(buttons(d).size(), 2);
            QCOMPARE(buttons(d)[k]->isEnabled(), QFileInfo::exists(here + files[k]));
            if (!QFileInfo::exists(here + files[k])) {
                copied << here + files[k];
                QVERIFY(QFile::copy(dir + from[k], here + files[k]));
            }
        }
        for (int k = 0; k < 2; ++k) {
            SettingsDialog d(w.get(), "About");
            d.show();
            if (!k && qEnvironmentVariableIsSet("FREEPAD_SHOTS")) {
                QTest::qWait(600);
                d.grab().save(qEnvironmentVariable("FREEPAD_SHOTS") + "/licences.png");
            }
            QVERIFY(buttons(d)[k]->isEnabled());
            buttons(d)[k]->click();
            QTRY_VERIFY(!d.isVisible());
            QCOMPARE(w->currentPage()->title(), files[k]);
        }
    }

    void fingers() {
        auto w = window();
        // touches only arrive on a screen, and with QT_SCALE_FACTOR a new window may be beside it
        w->move(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(8, 8));
        BoardPage* b = freshBoard(*w);
        Canvas* c = b->canvas();
        auto* dev = QTest::createTouchDevice();
        c->setTool(Tool::Pen);
        const QPoint m = c->rect().center();
        // one finger draws
        QTest::touchEvent(c, dev).press(0, m, c);
        for (int i = 1; i < 8; ++i) QTest::touchEvent(c, dev).move(0, m + QPoint(i * 10, i * 4), c);
        QTest::touchEvent(c, dev).release(0, m + QPoint(80, 30), c);
        QCOMPARE(b->board()->itemCount(), 1);
        // two zoom
        const double z = c->zoom();
        QTest::touchEvent(c, dev).press(0, m - QPoint(40, 0), c).press(1, m + QPoint(40, 0), c);
        for (int i = 1; i <= 8; ++i) QTest::touchEvent(c, dev).move(0, m - QPoint(40 + i * 5, 0), c).move(1, m + QPoint(40 + i * 5, 0), c);
        QTest::touchEvent(c, dev).release(0, m - QPoint(80, 0), c).release(1, m + QPoint(80, 0), c);
        QCOMPARE(b->board()->itemCount(), 1);  // nothing drawn by that
        QVERIFY2(c->zoom() > z * 1.7 && c->zoom() < z * 2.3, qPrintable(QString::number(c->zoom() / z)));
    }

    void boardPictures() {
        if (qEnvironmentVariableIsEmpty("FREEPAD_SHOTS")) QSKIP("set FREEPAD_SHOTS to a folder");
        auto w = window();
        w->resize(1280, 820);
        BoardPage* b = freshBoard(*w);
        Canvas* c = b->canvas();
        c->insertItems(templates::make("flow", b->board()->state().background), "Template");
        QTest::qWait(60);
        c->select({});
        QTest::qWait(60);
        shot(w.get(), "board_flow");
        QVector<int> ids;
        for (auto& i : b->board()->node(b->board()->active())->items)
            if (i->kind() == Item::Shape && shapeOf(i)->isLine()) ids << i->id;
        c->select({ids.first()});
        QTest::qWait(60);
        shot(w.get(), "board_line");
        c->select({});
        c->setTool(Tool::Pen);
        QTest::qWait(60);
        for (auto* x : b->findChildren<QToolButton*>())
            if (x->toolTip() == "Pen" && x->width() == 76) x->click();
        QTest::qWait(60);
        shot(w.get(), "board_brushes");
        for (auto* p : QApplication::topLevelWidgets())
            if (p->windowType() == Qt::Popup) p->close();
        c->setTool(Tool::Shape);
        QTest::qWait(60);
        shot(w.get(), "board_shape");
        TemplatesDialog d(b->board()->state().background, w.get());
        d.show();
        QTest::qWait(150);
        shot(&d, "board_templates");
        d.close();
        b->board()->clear();
        c->setView(1, {0, 0});
        // all brushes
        for (int i = 0; i < 8; ++i) {
            Canvas::opt.brush = i;
            Canvas::opt.penSize = 18;
            Canvas::opt.smoothing = 20;
            Canvas::opt.color = QColor::fromHsv(i * 44, 190, 250);
            c->setTool(Tool::Pen);
            QList<QPoint> path;
            for (int k = 0; k <= 60; ++k) path << c->toWidget(QPointF(-380 + k * 12 + (i / 4) * 0, -250 + i * 68 + 24 * std::sin(k / 6.0))).toPoint();
            drag(c, path);
        }
        QTest::qWait(100);
        shot(w.get(), "board_allbrushes");
        Canvas::opt.brush = 0;
        // gradients and shapes
        b->board()->clear();
        double x = -420, y = -220;
        for (int k = 0; k < 12; ++k) {
            if (k == ShapeItem::Line || k == ShapeItem::Arrow) continue;
            auto s = std::make_shared<ShapeItem>();
            s->type = ShapeItem::Type(k);
            s->c = QPointF(x + 80, y + 60);
            s->w = 150;
            s->h = 110;
            s->stroke = QColor("#f4f4f6");
            s->fill = QColor::fromHsv(k * 30, 180, 240);
            s->fill2 = QColor::fromHsv((k * 30 + 70) % 360, 200, 150);
            s->grad = 1 + k % 2;
            b->board()->addItem(b->board()->active(), s);
            x += 180;
            if (x > 400) {
                x = -420;
                y += 160;
            }
        }
        b->board()->commit("x");
        QTest::qWait(60);
        shot(w.get(), "board_shapes");
    }

    // ------------------------------------------------------------ painting
private:
    static QImage redrawn(Canvas* c) {  // from scratch
        const QSize s = c->size();
        c->resize(s.width() - 1, s.height());
        c->resize(s);
        return c->grabVisible().copy();
    }
    static QColor seen(Canvas* c, QPointF world) { return c->grabVisible().pixelColor((c->toWidget(world) * c->devicePixelRatioF()).toPoint()); }

private slots:
    void layerMasks() {
        auto w = window();
        w->resize(1100, 760);
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        m.addItem(m.active(), rect(-150, -100, 300, 200, QColor("#ff0000")));
        m.commit("x");
        const int id = m.active();
        const QColor paper = m.state().background;
        m.setBackground(paper, 0);
        m.addMask(id, false);
        QCOMPARE(seen(c, {0, 0}), QColor("#ff0000"));
        c->setMaskEdit(id);
        QCOMPARE(c->maskEdit(), id);
        Canvas::opt.penSize = 60;
        Canvas::opt.smoothing = 0;
        Canvas::opt.color = QColor("#00ff00");  // whatever the colour: the pen hides
        auto at = [&](double x, double y) { return c->toWidget(QPointF(x, y)).toPoint(); };
        drag(c, {at(-100, 0), at(0, 0), at(100, 0)});
        QCOMPARE(seen(c, {0, 0}), paper);
        QCOMPARE(seen(c, {0, 60}), QColor("#ff0000"));
        QCOMPARE(m.itemCount(), 1);  // the strokes belong to the mask
        QCOMPARE(m.node(id)->mask.size(), 1);
        const QImage pieced = c->grabVisible().copy();
        QVERIFY2(unlike(pieced, redrawn(c)) <= 2, qPrintable(QString::number(unlike(pieced, redrawn(c)))));
        // the eraser shows again
        c->setTool(Tool::Eraser);
        QCOMPARE(c->maskEdit(), id);
        Canvas::opt.eraserSize = 70;
        drag(c, {at(0, 40), at(0, 0), at(0, -40)});
        QCOMPARE(seen(c, {0, 0}), QColor("#ff0000"));
        QCOMPARE(seen(c, {80, 0}), paper);
        b->undo();
        QCOMPARE(seen(c, {0, 0}), paper);
        // the same in a picture of the board, and after saving
        QCOMPARE(whole(m, QRectF(-200, -150, 400, 300)).pixelColor(200, 150), paper);
        Board n;
        QString err;
        QVERIFY(n.fromBytes(m.toBytes(), &err));
        QCOMPARE(n.root()[0].mask.size(), 1);
        QCOMPARE(whole(n, QRectF(-200, -150, 400, 300)).pixelColor(200, 150), paper);
        // the panel: click on its picture to stop painting, Shift to switch it off
        LayerList* l = b->layers()->list();
        const QPoint mask = l->partOf(id, "mask").center();
        QVERIFY(!mask.isNull());
        QTest::mouseClick(l->viewport(), Qt::LeftButton, Qt::ShiftModifier, mask);
        QCOMPARE(seen(c, {0, 0}), QColor("#ff0000"));
        b->undo();
        QTest::mouseClick(l->viewport(), Qt::LeftButton, {}, mask);
        QCOMPARE(c->maskEdit(), 0);
        QTest::mouseClick(l->viewport(), Qt::LeftButton, Qt::AltModifier, mask);  // inverted
        QCOMPARE(seen(c, {0, 0}), QColor("#ff0000"));
        QCOMPARE(seen(c, {0, 80}), paper);
        b->undo();
        // applying it changes nothing to see
        const QImage before = redrawn(c);
        m.removeMask(id, true);
        QVERIFY(!m.node(id)->hasMask);
        QVERIFY2(unlike(before, redrawn(c)) < 60, "applied mask");  // half-covered edge pixels differ a little
        QCOMPARE(seen(c, {0, 0}), paper);
        b->undo();
        QVERIFY(m.node(id)->hasMask);
        // hidden until shown
        m.removeMask(id, false);
        m.addMask(id, true);
        QCOMPARE(seen(c, {0, 0}), paper);
        c->setMaskEdit(id);
        c->setTool(Tool::Eraser);
        drag(c, {at(-60, 0), at(0, 0), at(60, 0)});
        QCOMPARE(seen(c, {0, 0}), QColor("#ff0000"));
        QCOMPARE(seen(c, {0, 80}), paper);
        // another tool: no longer the mask
        c->setTool(Tool::Shape);
        QCOMPARE(c->maskEdit(), 0);
    }

    void adjustmentLayers() {
        auto w = window();
        w->resize(1100, 760);
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        m.addItem(m.active(), rect(-150, -100, 300, 200, QColor("#ff0000")));
        m.commit("x");
        const int base = m.active();
        const int adj = m.addAdjustment(adjust::Invert);
        QCOMPARE(m.active(), adj);
        QCOMPARE(seen(c, {0, 0}), QColor("#00ffff"));
        // what is above it isn't changed
        m.addLayer();
        m.addItem(m.active(), rect(0, 0, 50, 50, QColor("#ff0000")));
        m.commit("x");
        QCOMPARE(seen(c, {25, 25}), QColor("#ff0000"));
        QCOMPARE(seen(c, {-25, 25}), QColor("#00ffff"));
        // half of it
        m.edit(adj)->opacity = .5;
        m.commit("x");
        const QColor half = seen(c, {-25, 25});
        QVERIFY2(qAbs(half.red() - 128) < 3 && qAbs(half.green() - 128) < 3, qPrintable(half.name()));
        b->undo();
        // masked
        m.setActive(adj);
        m.addMask(adj, true);
        QCOMPARE(seen(c, {-25, 25}), QColor("#ff0000"));
        b->undo();
        // drawing on one makes a layer above it
        m.setActive(adj);
        c->setTool(Tool::Pen);
        Canvas::opt.color = QColor("#ffffff");
        Canvas::opt.penSize = 20;
        const int layers = m.layerCount();
        drag(c, {c->toWidget(QPointF(-120, -60)).toPoint(), c->toWidget(QPointF(-60, -60)).toPoint()});
        QCOMPARE(m.layerCount(), layers + 1);
        QCOMPARE(seen(c, {-90, -60}), QColor("#ffffff"));
        b->undo();
        // every kind, on screen as in pictures; and changing what is below updates the neighbourhood too
        for (auto& i : adjust::all()) {
            if (!i.layer) continue;
            Node* n = m.edit(adj);
            n->adjust = i.kind;
            n->adj = adjust::defaults(i.kind);
            if (i.kind == adjust::Blur) n->adj[0] = 14;
            m.commit("x");
            auto r2 = rect(-60 + i.kind * 3, 70, 30, 30, QColor("#3366ff"));
            m.addItem(base, r2);
            m.commit("x");
            const QImage pieced = c->grabVisible().copy();
            const int d = unlike(pieced, redrawn(c));
            QVERIFY2(d <= 2, qPrintable(QString("%1: %2").arg(i.name).arg(d)));
        }
        // the sliders
        m.setActive(adj);
        Node* n = m.edit(adj);
        n->adjust = adjust::Brightness;
        n->adj = adjust::defaults(adjust::Brightness);
        m.commit("x");
        auto* s = b->layers()->findChild<ParamSliders*>();
        QVERIFY(s && s->isVisible());
        auto* one = s->findChildren<QSlider*>().first();
        one->setValue(800);
        QVERIFY(m.node(adj)->adj[0] > 0);
        const double changed = m.node(adj)->adj[0];
        b->undo();
        QCOMPARE(m.node(adj)->adj[0], adjust::defaults(adjust::Brightness)[0]);
        b->redo();
        QCOMPARE(m.node(adj)->adj[0], changed);
        Board copy;
        QString err;
        QVERIFY(copy.fromBytes(m.toBytes(), &err));
        bool found = false;
        copy.walk(copy.root(), [&](const Node& x) { found = found || (x.adjust == adjust::Brightness && qAbs(x.adj[0] - changed) < .01); });
        QVERIFY(found);
        m.flatten();
        QCOMPARE(m.layerCount(), 1);
    }

    void layerEffects() {
        auto w = window();
        w->resize(1100, 760);
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        const QColor paper("#ffffff");
        m.setBackground(paper, 0);
        m.addItem(m.active(), rect(-50, -50, 100, 100, QColor("#ff0000")));
        m.commit("x");
        const int id = m.active();
        EffectsDialog d(&m, id, w.get());
        d.effects().shadow = true;
        d.effects().shadowColor = QColor(0, 0, 0, 255);
        d.effects().shadowX = 20;
        d.effects().shadowY = 20;
        d.effects().shadowBlur = 0;
        d.apply();
        QCOMPARE(seen(c, {0, 0}), QColor("#ff0000"));
        QVERIFY(seen(c, {60, 60}).lightness() < 20);
        QCOMPARE(seen(c, {-60, -60}), paper);
        d.reject();  // as if nothing had been
        QVERIFY(!m.node(id)->fx.any());
        QCOMPARE(seen(c, {60, 60}), paper);
        LayerFx fx;
        fx.stroke = true;
        fx.strokeColor = QColor("#0000ff");
        fx.strokeWidth = 8;
        fx.overlay = true;
        fx.overlayColor = QColor("#00ff00");
        m.edit(id)->fx = fx;
        m.commit("x");
        QCOMPARE(seen(c, {0, 0}), QColor("#00ff00"));
        QCOMPARE(seen(c, {54, 0}), QColor("#0000ff"));
        QCOMPARE(seen(c, {62, 0}), paper);
        fx = {};
        fx.glow = true;
        fx.glowColor = QColor("#ff00ff");
        fx.glowSize = 30;
        fx.shadow = true;
        m.edit(id)->fx = fx;
        m.commit("x");
        const QColor close = seen(c, {-56, 0}), away = seen(c, {-100, 0});
        QVERIFY(close.green() < 225 && close.red() > 240);
        QCOMPARE(away, paper);
        // moving it, piece by piece, leaves nothing behind
        auto it = only(b)->clone();
        it->c += QPointF(70, 30);
        m.replace(it);
        m.commit("x");
        const QImage pieced = c->grabVisible().copy();
        QVERIFY(unlike(pieced, redrawn(c)) <= 2);
        Board n;
        QString err;
        QVERIFY(n.fromBytes(m.toBytes(), &err));
        QVERIFY(n.root()[0].fx == m.node(id)->fx);
        // its edges reach outside the layer's things in a picture too
        QVERIFY(whole(m, QRectF(-200, -200, 400, 400)).pixelColor(200 + 70 - 56, 230) != paper);
    }

    void lockedTransparency() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        m.addItem(m.active(), rect(-50, -50, 100, 100, QColor("#ff0000")));
        m.edit(m.active())->alphaLock = true;
        m.commit("x");
        c->setTool(Tool::Pen);
        Canvas::opt.color = QColor("#0000ff");
        Canvas::opt.penSize = 20;
        Canvas::opt.smoothing = 0;
        drag(c, {c->toWidget(QPointF(-120, 0)).toPoint(), c->toWidget(QPointF(120, 0)).toPoint()});
        QCOMPARE(seen(c, {0, 0}), QColor("#0000ff"));
        QCOMPARE(seen(c, {90, 0}), m.state().background);
        QCOMPARE(whole(m, QRectF(-200, -200, 400, 400)).pixelColor(290, 200), m.state().background);
        const QImage pieced = c->grabVisible().copy();
        QVERIFY(unlike(pieced, redrawn(c)) <= 2);
    }

    void brushesRedrawTheSame() {
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Canvas* c = b->canvas();
        Canvas::opt.penSize = 22;
        Canvas::opt.smoothing = 30;
        for (int brush = 0; brush < 8; ++brush) {
            b->board()->clear();
            Canvas::opt.brush = brush;
            c->setTool(Tool::Pen);
            QList<QPoint> path;
            for (int k = 0; k <= 20; ++k) path << c->toWidget(QPointF(-150 + k * 15, 40 * std::sin(k / 3.0))).toPoint();
            drag(c, path);
            QCOMPARE(std::static_pointer_cast<const StrokeItem>(only(b))->brush, brush);
            const QImage pieced = c->grabVisible().copy();
            QVERIFY2(unlike(pieced, redrawn(c)) <= 3, qPrintable(QString("brush %1: %2").arg(brush).arg(unlike(pieced, redrawn(c)))));
            // something is to be seen of it
            QVERIFY2(unlike(pieced, QImage(pieced.size(), pieced.format())) > 0, qPrintable(QString::number(brush)));
            Board n;
            QString err;
            QVERIFY(n.fromBytes(b->board()->toBytes(), &err));
            QCOMPARE(std::static_pointer_cast<const StrokeItem>(n.root()[0].items[0])->brush, brush);
        }
        // many long strokes of the slowest one still draw quickly
        Canvas::opt.brush = StrokeItem::Watercolor;
        b->board()->clear();
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 6; ++i) {
            QList<QPoint> path;
            for (int k = 0; k <= 40; ++k) path << c->toWidget(QPointF(-250 + k * 12, -100 + i * 30 + 30 * std::sin(k / 3.0))).toPoint();
            drag(c, path);
        }
        qInfo("6 long watercolour strokes: %lld ms", t.elapsed());
    }

    void paintingPictures() {
        if (qEnvironmentVariableIsEmpty("FREEPAD_SHOTS")) QSKIP("set FREEPAD_SHOTS to a folder");
        auto w = window();
        w->resize(1280, 820);
        BoardPage* b = freshBoard(*w);
        Board& m = *b->board();
        Canvas* c = b->canvas();
        m.addItem(m.active(), rect(-250, -120, 220, 160, QColor("#ff7a3d")));
        m.addItem(m.active(), rect(40, -60, 220, 160, QColor("#3d8bff")));
        LayerFx fx;
        fx.shadow = fx.stroke = true;
        m.edit(m.active())->fx = fx;
        m.commit("x");
        m.addMask(m.active(), false);
        c->setMaskEdit(m.active());
        Canvas::opt.penSize = 50;
        Canvas::opt.brush = 0;
        drag(c, {c->toWidget(QPointF(-150, -80)).toPoint(), c->toWidget(QPointF(150, 40)).toPoint()});
        QTest::qWait(300);
        shot(w.get(), "paint_mask");
        m.addAdjustment(adjust::HueSat);
        m.edit(m.active())->adj[0] = 60;
        m.commit("x");
        QTest::qWait(300);
        shot(w.get(), "paint_adjust");
        EffectsDialog d(&m, m.root()[0].id, w.get());
        d.show();
        QTest::qWait(150);
        shot(&d, "paint_effects");
        d.close();
        QImage img(300, 200, QImage::Format_ARGB32);
        {
            QPainter p(&img);
            QLinearGradient g(0, 0, 300, 200);
            g.setColorAt(0, QColor("#204060"));
            g.setColorAt(1, QColor("#f0c080"));
            p.fillRect(img.rect(), g);
        }
        c->insertImage(img, QPointF(0, 170));
        FilterDialog f(c, adjust::Blur, w.get());
        f.show();
        QTest::qWait(150);
        shot(&f, "paint_filter");
        f.close();
        c->startCrop(c->selection().first());
        QTest::qWait(80);
        shot(w.get(), "paint_crop");
    }

    // ------------------------------------------------------------ code
    void smartHelp() {
        if (tools::serverFor("C++").program.isEmpty()) QSKIP("no clangd here");
        const QString f = dataDir->filePath("m.cpp");
        QString err;
        QVERIFY(textio::writeFile(f, "int twice(int value) { return 2 * value; }\n\nint main() {\n    const int y = twice(4)\n    return y;\n}\n", &err));
        auto w = window();
        w->openFiles({f});
        TextPage* p = note(*w);
        Editor* e = p->editor();
        QTRY_VERIFY_WITH_TIMEOUT(p->service()->server() && p->service()->server()->ready(), 25000);
        QTRY_VERIFY_WITH_TIMEOUT(!e->diagnostics().isEmpty(), 25000);
        // a quick fix for the missing semicolon
        p->setProperty("testing", true);
        e->goTo(e->diagnostics().first().line, e->diagnostics().first().col);
        p->quickFix({});
        QTRY_VERIFY_WITH_TIMEOUT(e->toPlainText().contains("twice(4);"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(e->diagnostics().isEmpty(), 10000);
        // the parameter's name is shown where it is called
        QTRY_VERIFY_WITH_TIMEOUT(e->inlays().contains(3), 10000);
        bool named = false;
        for (auto& i : e->inlays()[3]) named = named || i.text.startsWith("value");
        QVERIFY(named);
        // y is a constant: coloured as one
        auto colorAt = [&](int line, int col) {
            for (auto& r : e->document()->findBlockByNumber(line).layout()->formats())
                if (col >= r.start && col < r.start + r.length) return r.format.foreground().color();
            return QColor();
        };
        QTRY_VERIFY_WITH_TIMEOUT(colorAt(0, 4).isValid() && colorAt(0, 4) == colorAt(3, 18), 8000);  // twice: the same where it is called
        // formatting as it is saved
        Editor::look.formatOnSave = true;
        e->goTo(0, 0);
        e->insertAtCursor("int   ugly( int a ){return a ;}\n");
        e->goTo(4, 4);
        QVERIFY(w->savePage(p));
        QVERIFY2(e->toPlainText().startsWith("int ugly(int a) { return a; }"), qPrintable(e->toPlainText().left(60)));
        QCOMPARE(e->textCursor().blockNumber(), 4);  // the cursor stayed with its line
        QFile file(f);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().startsWith("int ugly(int a)"));
        // the project's symbols
        QVector<ProjectSymbol> got;
        lsp::workspaceSymbols("twice", [&](const QVector<ProjectSymbol>& l) { got = l; });
        QTRY_VERIFY_WITH_TIMEOUT(!got.isEmpty(), 8000);
        QCOMPARE(got.first().name, QString("twice"));
    }

    void projectSymbolsWithoutServer() {
        QDir d(dataDir->path());
        d.mkpath("proj/sub");
        QString err;
        textio::writeFile(d.filePath("proj/a.lua"), "function greet(name)\nend\n", &err);
        textio::writeFile(d.filePath("proj/sub/b.lua"), "function farewell(name)\nend\n", &err);
        auto w = window();
        w->openFolder(d.filePath("proj"));
        w->openFiles({d.filePath("proj/a.lua")});
        w->openPalette("#fare");
        QTRY_COMPARE_WITH_TIMEOUT(w->palettePopup()->titleAt(0), QString("farewell"), 8000);
        QTest::keyClick(w->palettePopup()->findChild<QLineEdit*>(), Qt::Key_Return);
        QTRY_COMPARE(QFileInfo(note(*w)->path()).fileName(), QString("b.lua"));
        QCOMPARE(note(*w)->editor()->textCursor().selectedText(), QString("farewell"));
    }

    void editsKeepMarks() {
        auto w = window();
        TextPage* p = w->newNote("Python");
        QString text;
        for (int i = 0; i < 60; ++i) text += QString("value_%1 = %1\n").arg(i);
        p->editor()->setPlainText(text);
        p->editor()->goTo(40, 3);
        p->editor()->toggleBookmark();
        QString changed = text;
        changed.replace("value_10 = 10\n", "value_10 = 10\nvalue_10b = 11\n").replace("value_50 = 50\n", "");
        const QJsonObject range{{"start", QJsonObject{{"line", 0}, {"character", 0}}}, {"end", QJsonObject{{"line", 60}, {"character", 0}}}};
        w->applyWorkspaceEdit(QJsonObject{{"changes", QJsonObject{{lsp::toUri(p->servicePath()), QJsonArray{QJsonObject{{"range", range}, {"newText", changed}}}}}}});
        QCOMPARE(p->editor()->toPlainText(), changed);
        QCOMPARE(p->editor()->bookmarks(), QList<int>{41});
        QCOMPARE(p->editor()->textCursor().blockNumber(), 41);
        QCOMPARE(p->editor()->textCursor().positionInBlock(), 3);
        // the last lines, with and without a line break at the end
        for (QString now : {QString("a = 1\nb = 2"), QString("a = 1\n"), QString("z\n") + changed, changed.left(changed.size() - 1)}) {
            p->editor()->setPlainText(changed);
            w->applyWorkspaceEdit(QJsonObject{{"changes", QJsonObject{{lsp::toUri(p->servicePath()), QJsonArray{QJsonObject{{"range", range}, {"newText", now}}}}}}});
            QCOMPARE(p->editor()->toPlainText(), now);
        }
        p->editor()->document()->setModified(false);
    }

    // ------------------------------------------------------------ source control
private:
    QString gitOut(const QString& dir, QStringList a, bool* ok = nullptr) {
        QProcess p;
        p.setWorkingDirectory(dir);
        QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
        e.insert("GIT_EDITOR", "true");
        p.setProcessEnvironment(e);
        p.start(tools::find("git"), QStringList{"-c", "user.name=T", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false"} + a);
        const bool fine = p.waitForFinished(20000) && p.exitCode() == 0;
        if (ok) *ok = fine;
        return QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError());
    }
    void put(const QString& file, const QByteArray& text) {
        QFile f(file);
        if (f.open(QIODevice::WriteOnly)) f.write(text);
    }
    QTreeWidgetItem* row(QTreeWidget* t, const QString& text) {
        const auto l = t->findItems(text, Qt::MatchExactly | Qt::MatchRecursive);
        return l.isEmpty() ? nullptr : l.first();
    }

private slots:
    void gitBranchesAndServer() {
        if (tools::find("git").isEmpty()) QSKIP("no git here");
        const QString root = dataDir->path();
        QDir(root).mkpath("server");
        bool ok = false;
        gitOut(root + "/server", {"init", "--bare", "-b", "main"}, &ok);
        QVERIFY(ok);
        QDir(root).mkpath("work");
        const QString dir = root + "/work";
        auto w = window();
        w->openFolder(dir);
        w->showSide("git");
        GitPanel* g = w->gitPanel();
        Git* git = w->git();
        QStringList said;
        connect(g, &GitPanel::said, this, [&](const QString& s, bool) { said << s; });
        g->init();
        QTRY_VERIFY_WITH_TIMEOUT(!git->top().isEmpty(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(git->branch(), QString("main"), 10000);
        gitOut(dir, {"config", "user.name", "T"});
        gitOut(dir, {"config", "user.email", "t@example.invalid"});
        gitOut(dir, {"config", "commit.gpgsign", "false"});
        put(dir + "/a.txt", "one\ntwo\nthree\n");
        git->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(row(g->tree(), "a.txt"), 10000);
        g->message()->setPlainText("First");

        for (auto* b : g->findChildren<QPushButton*>())
            if (b->text() == "Commit") b->click();
        QTRY_VERIFY_WITH_TIMEOUT(git->changes().isEmpty() && said.contains("Committed."), 10000);
        // publish
        gitOut(dir, {"remote", "add", "origin", root + "/server"});
        g->push();
        QTRY_COMPARE_WITH_TIMEOUT(git->upstream(), QString("origin/main"), 15000);
        // a branch, a change on it, and back
        gitOut(dir, {"switch", "-c", "idea"}, &ok);
        QVERIFY(ok);
        put(dir + "/a.txt", "one\nTWO on idea\nthree\n");
        gitOut(dir, {"commit", "-am", "Idea"}, &ok);
        QVERIFY(ok);
        git->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(git->branch(), QString("idea"), 10000);
        QList<Git::Branch> list;
        git->branches([&](const QList<Git::Branch>& l) { list = l; });
        QTRY_VERIFY_WITH_TIMEOUT(list.size() >= 3, 10000);
        QMenu m;
        g->fillBranchMenu(&m, list);
        QVERIFY(m.actions().size() > 4);
        g->switchTo("main", false);
        QTRY_COMPARE_WITH_TIMEOUT(git->branch(), QString("main"), 10000);
        // the same line changed here: a conflict
        put(dir + "/a.txt", "one\ntwo on main\nthree\n");
        gitOut(dir, {"commit", "-am", "Main"}, &ok);
        QVERIFY(ok);
        g->merge("idea");
        QTRY_COMPARE_WITH_TIMEOUT(git->state(), QString("merge"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(git->conflicts(), 1, 10000);
        QVERIFY(row(g->tree(), "To solve"));
        // solved in the editor, by clicking
        w->openFiles({dir + "/a.txt"});
        Editor* e = note(*w)->editor();
        QVERIFY(e->toPlainText().contains("<<<<<<< "));
        QTest::qWait(250);
        shot(w.get(), "git_conflict");
        int line = -1, which = -1;
        const int y = e->cursorRect(QTextCursor(e->document()->findBlockByNumber(1))).center().y();
        QPoint at;
        for (int x = 0; x < e->viewport()->width() && which < 1; x += 4) {
            which = e->conflictAt(QPoint(x, y), &line);
            at = QPoint(x + 4, y);
        }
        QCOMPARE(which, 1);
        QTest::mouseClick(e->viewport(), Qt::LeftButton, {}, at);
        QCOMPARE(e->toPlainText(), QString("one\nTWO on idea\nthree\n"));
        QVERIFY(w->savePage(note(*w)));
        gitOut(dir, {"add", "a.txt"});
        git->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(git->conflicts(), 0, 10000);
        g->continueState();
        QTRY_VERIFY_WITH_TIMEOUT(git->state().isEmpty(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(git->ahead(), 3, 10000);
        g->push();
        QTRY_COMPARE_WITH_TIMEOUT(git->ahead(), 0, 15000);
        // somebody else pushes: pulled
        gitOut(root, {"clone", root + "/server", "other"}, &ok);
        QVERIFY(ok);
        put(root + "/other/b.txt", "new\n");
        gitOut(root + "/other", {"add", "."});
        gitOut(root + "/other", {"commit", "-m", "Theirs"}, &ok);
        QVERIFY(ok);
        gitOut(root + "/other", {"push"}, &ok);
        QVERIFY(ok);
        g->sync();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(dir + "/b.txt"), 15000);
        // the open tab stayed what it was; put aside and back
        put(dir + "/a.txt", "changed\n");
        git->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(row(g->tree(), "a.txt"), 10000);
        g->stash(false);
        QTRY_VERIFY_WITH_TIMEOUT(git->changes().isEmpty(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(row(g->tree(), "Put aside"), 10000);
        QFile f(dir + "/a.txt");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().startsWith("one"));
        f.close();
        // history
        auto* h = row(g->tree(), "History");
        QVERIFY(h);
        h->setExpanded(true);
        QTRY_VERIFY_WITH_TIMEOUT(row(g->tree(), "Theirs"), 10000);
        QSignalSpy diff(g, &GitPanel::openDiff);
        emit g->tree()->itemClicked(row(g->tree(), "Theirs"), 0);
        QTRY_COMPARE_WITH_TIMEOUT(diff.count(), 1, 10000);
        QVERIFY(diff[0][1].toString().contains("+new"));
        shot(w.get(), "git_panel");
        // who wrote it
        QHash<int, QString> blame;
        git->blame(dir + "/a.txt", [&](const QHash<int, QString>& b) { blame = b; });
        QTRY_VERIFY_WITH_TIMEOUT(blame.size() == 3, 10000);
        QVERIFY2(blame[1].startsWith("T, ") && blame[1].contains("Idea"), qPrintable(blame[1]));
        // the last commit taken back: its change is there, staged
        put(dir + "/c.txt", "c\n");
        gitOut(dir, {"add", "."});
        gitOut(dir, {"commit", "-m", "C"}, &ok);
        git->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(git->ahead(), 1, 10000);
        g->undoCommit();
        QTRY_VERIFY_WITH_TIMEOUT(git->changes().size() == 1 && git->changes()[0].staged == 'A', 10000);
        QTRY_COMPARE(g->message()->toPlainText(), QString("C"));
        for (auto* p : w->pages())
            if (auto* x = qobject_cast<TextPage*>(p)) x->editor()->document()->setModified(false);
    }

    void conflictPieces() {
        auto w = window();
        TextPage* p = w->newNote("Python");
        Editor* e = p->editor();
        const QString c = "a\n<<<<<<< HEAD\nmine\n||||||| base\nwas\n=======\ntheirs\n>>>>>>> x\nb";
        const QString want[] = {"a\nmine\nb", "a\ntheirs\nb", "a\nmine\ntheirs\nb"};
        for (int i = 0; i < 3; ++i) {
            e->setPlainText(c);
            QVERIFY(e->resolveConflict(1, i));
            QCOMPARE(e->toPlainText(), want[i]);
        }
        e->setPlainText("<<<<<<< HEAD\n=======\n>>>>>>> x");  // nothing on either side, at the very end
        QVERIFY(e->resolveConflict(0, 2));
        QCOMPARE(e->toPlainText(), QString());
        e->setPlainText("<<<<<<< HEAD\nunfinished\n");
        QVERIFY(!e->resolveConflict(0, 0));
        e->document()->setModified(false);
    }

    // ------------------------------------------------------------ tasks, tests, terminals
    void projectTasks() {
        const QString d = dataDir->path() + "/proj";
        QDir().mkpath(d + "/.vscode");
        QDir().mkpath(d + "/.freepad");
        put(d + "/.freepad/tasks.json", "// mine\n{ \"tasks\": [ { \"name\": \"Hi\", \"command\": \"echo %WORD%\", \"env\": {\"WORD\": \"hel\" /* lo */}, \"build\": true }, ] }");
        put(d + "/.vscode/tasks.json", "{ \"tasks\": [ {\"label\": \"vs\", \"type\": \"shell\", \"command\": \"echo\", \"args\": [\"a b\", \"${workspaceFolder}\"], \"group\": {\"kind\": \"build\"}} ] }");
        put(d + "/package.json", "{\"scripts\": {\"dev\": \"x\", \"build\": \"y\"}}");
        put(d + "/Makefile", "all: a.o\n\tcc\n.PHONY: x\nclean:\n\trm\nX := 1\n");
        put(d + "/Cargo.toml", "[package]\n");
        const auto l = tasks::find(d);
        auto of = [&](const QString& source, const QString& name) {
            for (auto& t : l)
                if (t.source == source && t.name == name) return t;
            return Task();
        };
        QCOMPARE(of(".freepad", "Hi").env["WORD"], QString("hel"));
        QCOMPARE(of(".vscode", "vs").command, "echo \"a b\" " + QDir::toNativeSeparators(d));
        QVERIFY(of(".vscode", "vs").build);
        QCOMPARE(of("package.json", "dev").command, QString("npm run dev"));
        QVERIFY(of("Makefile", "clean").command.endsWith("make clean"));
        QVERIFY(of("Makefile", "X").name.isEmpty());
        QCOMPARE(of("Cargo", "build").command, QString("cargo build"));
        QCOMPARE(tasks::plainJson("{\"a\": \"// no\", /* x */ \"b\": [1,2,], // y\n}"), QByteArray("{\"a\": \"// no\",  \"b\": [1,2] \n}"));
        auto w = window();
        w->openFolder(d);
        w->build();  // the first one for building
        QTRY_VERIFY_WITH_TIMEOUT(w->bottom()->currentTerminal() && !w->bottom()->currentTerminal()->running(), 15000);
        QTRY_VERIFY2(w->bottom()->currentTerminal()->screenText().contains("hel"), qPrintable(w->bottom()->currentTerminal()->screenText()));
        QCOMPARE(w->bottom()->terminals().size(), 1);
        w->lastTask();
        QCOMPARE(w->bottom()->terminals().size(), 1);  // in the same place
        QTRY_VERIFY_WITH_TIMEOUT(!w->bottom()->currentTerminal()->running(), 15000);
        QString err;
        QDir().mkpath(d + "/empty");
        QVERIFY(tasks::makeFile(d + "/empty", &err));
        QCOMPARE(tasks::find(d + "/empty").size(), 1);
    }

    void runsWithArguments() {
        if (tools::find("py").isEmpty() && tools::find("python").isEmpty()) QSKIP("no Python here");
        const QString f = dataDir->path() + "/args.py";
        put(f, "import sys, os\nprint(sys.argv[1:], os.environ.get('FREE_TEST'), os.getcwd())\n");
        RunSetup s;
        s.args = "--name \"a b\" 3";
        s.env["FREE_TEST"] = "yes=1";
        const RunSetup back = RunSetup::fromText(s.toText());
        QCOMPARE(back.args, s.args);
        QCOMPARE(back.env, s.env);
        RunDialog d("x", s, nullptr);
        QCOMPARE(d.setup().env["FREE_TEST"], QString("yes=1"));
        QSettings(dataDir->path() + "/settings.ini", QSettings::IniFormat).setValue("runfile/" + QString::fromLatin1(QCryptographicHash::hash(QFileInfo(f).absoluteFilePath().toLower().toUtf8(), QCryptographicHash::Md5).toHex()), s.toText());
        auto w = window();
        w->openFiles({f});
        w->runCurrent();
        QTRY_VERIFY_WITH_TIMEOUT(w->bottom()->runTerminal() && !w->bottom()->runTerminal()->running(), 15000);
        QTRY_VERIFY2(w->bottom()->runTerminal()->screenText().contains("['--name', 'a b', '3'] yes=1"), qPrintable(w->bottom()->runTerminal()->screenText()));
    }

    void terminalsSideBySide() {
        auto w = window();
        w->newCode();
        w->toggleBottom();
        BottomPanel* b = w->bottom();
        QCOMPARE(b->terminals().size(), 1);
        Terminal* one = b->currentTerminal();
        Terminal* two = b->splitTerminal();
        QVERIFY(two && two != one);
        QVERIFY(one->isVisible() && two->isVisible());
        QCOMPARE(b->currentTerminal(), two);
        one->setFocus();
        emit one->focused();
        QCOMPARE(b->currentTerminal(), one);
        Terminal* three = b->newTerminal(dataDir->path());
        QVERIFY(!one->isVisible() && three->isVisible());
        auto close = [&] {
            for (auto* x : b->findChildren<QToolButton*>())
                if (x->toolTip() == "Close this terminal") x->click();
        };
        close();
        QCOMPARE(b->terminals().size(), 2);
        QVERIFY(two->isVisible());
        close();
        QCOMPARE(b->terminals().size(), 1);
        close();
        QCOMPARE(b->terminals().size(), 0);
    }

    void pythonTests_data() {
        QTest::addColumn<bool>("pytest");
        QTest::newRow("unittest") << false;
        QTest::newRow("pytest") << true;
    }
    void pythonTests() {
        QFETCH(bool, pytest);
        const QString py = "D:/EGBuildTools/lsp/Scripts/python.exe";
        if (pytest && !QFileInfo::exists("D:/EGBuildTools/lsp/Lib/site-packages/pytest")) QSKIP("no pytest here");
        if (tools::find("py").isEmpty() && tools::find("python").isEmpty()) QSKIP("no Python here");
        const QString d = dataDir->path() + "/proj";
        QDir().mkpath(d + "/tests");
        if (pytest) {
            put(d + "/tests/test_a.py", "import pytest\n\ndef test_good():\n    assert 1 + 1 == 2\n\nclass TestThings:\n    def test_bad(self):\n        print('seen')\n        assert 'a' == 'b'\n\n@pytest.mark.parametrize('n', [1, 2])\ndef test_many(n):\n    assert n\n\n@pytest.mark.skip\ndef test_later():\n    pass\n");
        } else {
            put(d + "/test_b.py", "import unittest\n\nclass Sums(unittest.TestCase):\n    def test_good(self):\n        self.assertEqual(1 + 1, 2)\n    def test_bad(self):\n        self.assertEqual('a', 'b')\n    @unittest.skip('later')\n    def test_later(self):\n        pass\n");
        }
        auto w = window();
        w->openFolder(d);
        w->openFiles({pytest ? d + "/tests/test_a.py" : d + "/test_b.py"});
        w->showSide("tests");
        TestRunner* r = w->testPanel()->runner();
        if (pytest) {  // the one that has it
            QDir().mkpath(d + "/.venv/Scripts");
            put(d + "/.venv/Scripts/python.exe", "");
            QFile::remove(d + "/.venv/Scripts/python.exe");
            qputenv("PATH", "D:\\EGBuildTools\\lsp\\Scripts;" + qgetenv("PATH"));
        }
        if (pytest && !tools::find("py").isEmpty()) {
            // py would be found before it: ask it whether it has pytest
            QProcess p;
            p.start(tools::find("py"), {"-c", "import pytest"});
            p.waitForFinished(20000);
            if (p.exitCode() != 0) {
                r->discover();
                QTRY_VERIFY_WITH_TIMEOUT(!r->busy(), 20000);
                // a virtual environment in the project comes first: a small stand-in that calls the one with pytest
                QProcess v;
                v.start(py, {"-m", "venv", "--system-site-packages", "--without-pip", d + "/.venv"});
                QVERIFY(v.waitForFinished(60000) && v.exitCode() == 0);
                put(d + "/.venv/Lib/site-packages/more.pth", "D:/EGBuildTools/lsp/Lib/site-packages\n");
            }
        }
        r->discover();
        QTRY_VERIFY_WITH_TIMEOUT(!r->busy() && !r->tests().isEmpty(), 40000);
        QCOMPARE(r->kindName(), QString(pytest ? "pytest" : "unittest"));
        QCOMPARE(r->tests().size(), pytest ? 5 : 3);
        QSignalSpy done(r, &TestRunner::finished);
        w->testPanel()->runAll();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 40000);
        QCOMPARE(r->count(TestCase::Passed), pytest ? 3 : 1);
        QCOMPARE(r->count(TestCase::Failed), 1);
        QCOMPARE(r->count(TestCase::Skipped), 1);
        QString bad, text;
        for (auto& x : r->tests())
            if (x.state == TestCase::Failed) {
                bad = x.id;
                text = x.output;
            }
        QVERIFY(bad.endsWith("test_bad"));
        QVERIFY2(text.contains("'a'") && text.contains("'b'"), qPrintable(text));
        QTest::qWait(150);
        shot(w.get(), pytest ? "tests_pytest" : "tests_unittest");
        // only the one that failed, after it was mended
        const QString file = pytest ? d + "/tests/test_a.py" : d + "/test_b.py";
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QByteArray s = f.readAll();
        f.close();
        s.replace("'a' == 'b'", "'b' == 'b'").replace("'a', 'b'", "'b', 'b'");
        put(file, s);
        done.clear();
        w->testPanel()->runFailed();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 40000);
        QCOMPARE(r->count(TestCase::Failed), 0);
        // and to its source
        emit w->testPanel()->openTest(file, "test_bad");
        QTRY_VERIFY(note(*w) && note(*w)->editor()->textCursor().block().text().contains("def test_bad"));
    }

    // ------------------------------------------------------------ debugging
private:
    bool pythonWithDebugger(const QString& dir) {  // a virtual environment that sees the tests' debugpy
        const QString py = "D:/EGBuildTools/lsp/Scripts/python.exe";
        if (!QFileInfo::exists("D:/EGBuildTools/lsp/Lib/site-packages/debugpy")) return false;
        QProcess v;
        v.start(py, {"-m", "venv", "--without-pip", dir + "/.venv"});
        if (!v.waitForFinished(60000) || v.exitCode() != 0) return false;
        put(dir + "/.venv/Lib/site-packages/more.pth", "D:/EGBuildTools/lsp/Lib/site-packages\n");
        return true;
    }
    static QString valueOf(QTreeWidget* t, const QString& name) {
        const auto l = t->findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
        return l.isEmpty() ? QString() : l.first()->data(0, Qt::UserRole + 45).toString();
    }

private slots:
    void debugsPython() {
        const QString d = dataDir->path() + "/proj";
        QDir().mkpath(d);
        if (!pythonWithDebugger(d)) QSKIP("no debugpy here");
        const QString f = d + "/a.py";
        put(f, "import sys\n"
               "\n"
               "def add(a, b):\n"
               "    total = a + b\n"
               "    return total\n"
               "\n"
               "things = {'x': [1, 2, 3], 'y': 'text'}\n"
               "for i in range(4):\n"
               "    result = add(i, 10)\n"
               "print('done', result)\n");
        auto w = window();
        w->openFolder(d);
        w->openFiles({f});
        Editor* e = note(*w)->editor();
        Debugger* g = w->debugger();
        QVERIFY(e->takesBreakpoints);
        // a breakpoint by clicking beside the line number
        e->goTo(3, 0);
        w->toggleBreakpoint();
        QCOMPARE(e->breakpoints().keys(), QList<int>{3});
        // lines above it move it along
        e->goTo(0, 0);
        e->insertAtCursor("# a comment\n");
        QCOMPARE(e->breakpoints().keys(), QList<int>{4});
        QCOMPARE(g->breakpointsOf(f)[0].line, 4);
        e->document()->undo();
        QCOMPARE(g->breakpointsOf(f)[0].line, 3);
        w->debugCurrent();
        QTRY_COMPARE_WITH_TIMEOUT(int(g->state()), int(Debugger::Stopped), 40000);
        QTRY_VERIFY_WITH_TIMEOUT(!g->frames().isEmpty(), 10000);
        QCOMPARE(g->frames()[0].name, QString("add"));
        QCOMPARE(g->frames()[0].line, 3);
        QTRY_COMPARE_WITH_TIMEOUT(valueOf(w->debugPanel()->variables(), "a"), QString("0"), 10000);
        QCOMPARE(e->textCursor().blockNumber(), 3);
        QTest::qWait(300);
        shot(w.get(), "debug");
        // stepping
        g->step("next");
        QTRY_VERIFY_WITH_TIMEOUT(g->state() == Debugger::Stopped && !g->frames().isEmpty() && g->frames()[0].line == 4, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(valueOf(w->debugPanel()->variables(), "total"), QString("10"), 10000);
        // changing a value
        bool changed = false;
        QTreeWidget* vars = w->debugPanel()->variables();
        const auto items = vars->findItems("total", Qt::MatchExactly | Qt::MatchRecursive);
        g->setVariable(items.first()->data(0, Qt::UserRole + 43).toInt(), "total", "77", [&](bool ok, const QString& s) { changed = ok && s == "77"; });
        QTRY_VERIFY_WITH_TIMEOUT(changed, 8000);
        // the console
        QString got;
        g->evaluate("a + b", "repl", [&](bool, const QString& s, int, const QString&) { got = s; });
        QTRY_COMPARE_WITH_TIMEOUT(got, QString("10"), 8000);
        w->debugPanel()->addWatch("things['x']");
        g->step("stepOut");
        QTRY_VERIFY_WITH_TIMEOUT(g->state() == Debugger::Stopped && !g->frames().isEmpty() && g->frames()[0].name == "<module>", 10000);
        // the caller's variables by picking its frame: here there is only one left
        QCOMPARE(g->frames().size(), 1);
        // a condition
        Breakpoint b = g->breakpointsOf(f)[0];
        b.condition = "a == 3";
        g->change(f, b);
        QCOMPARE(e->breakpoints()[3], 2);
        g->resume();
        QTRY_VERIFY_WITH_TIMEOUT(g->state() == Debugger::Stopped && !g->frames().isEmpty() && g->frames()[0].name == "add", 10000);
        got.clear();
        g->evaluate("a", "watch", [&](bool, const QString& s, int, const QString&) { got = s; });
        QTRY_COMPARE_WITH_TIMEOUT(got, QString("3"), 8000);
        // the frame above: the loop
        QCOMPARE(g->frames().size(), 2);
        g->pickFrame(1);
        QTRY_COMPARE_WITH_TIMEOUT(e->textCursor().blockNumber(), 8, 5000);
        got.clear();
        g->evaluate("i", "watch", [&](bool, const QString& s, int, const QString&) { got = s; });
        QTRY_COMPARE_WITH_TIMEOUT(got, QString("3"), 8000);
        // to a line
        g->runTo(f, 9);
        QTRY_VERIFY_WITH_TIMEOUT(g->state() == Debugger::Stopped && !g->frames().isEmpty() && g->frames()[0].line == 9, 10000);
        g->resume();
        QTRY_COMPARE_WITH_TIMEOUT(int(g->state()), int(Debugger::Idle), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(w->bottom()->runTerminal() && w->bottom()->runTerminal()->screenText().contains("done"), 8000);  // it ran where one can type
        // an error stops it where it happens
        put(f, "def broken():\n    x = 5\n    return x / 0\n\nbroken()\n");
        g->removeAll();
        w->openFiles({f});
        QTest::qWait(200);
        if (auto* p = note(*w)) p->load(f, &got);
        w->debugCurrent();
        QTRY_VERIFY_WITH_TIMEOUT(g->state() == Debugger::Stopped && !g->frames().isEmpty(), 40000);
        QCOMPARE(g->frames()[0].line, 2);
        QVERIFY2(g->reason().contains("division"), qPrintable(g->reason()));
        g->stop();
        QTRY_COMPARE_WITH_TIMEOUT(int(g->state()), int(Debugger::Idle), 10000);
        // started again, and stopped while it runs
        put(f, "import time\nwhile True:\n    time.sleep(.05)\n");
        if (auto* p = note(*w)) p->load(f, &got);
        w->debugCurrent();
        QTRY_COMPARE_WITH_TIMEOUT(int(g->state()), int(Debugger::Running), 40000);
        QTest::qWait(1500);
        g->pause();
        QTRY_VERIFY_WITH_TIMEOUT(g->state() == Debugger::Stopped && !g->frames().isEmpty(), 10000);
        g->restart();
        QTRY_COMPARE_WITH_TIMEOUT(int(g->state()), int(Debugger::Running), 40000);
        g->stop();
        QTRY_COMPARE_WITH_TIMEOUT(int(g->state()), int(Debugger::Idle), 10000);
        e->document()->setModified(false);
    }

    void breakpointsAreKept() {
        const QString f = dataDir->path() + "/a.py";
        put(f, "a = 1\nb = 2\nc = 3\n");
        {
            auto w = window({f});
            w->debugger()->toggle(f, 1);
            Breakpoint b;
            b.line = 2;
            b.condition = "a > 1";
            w->debugger()->change(f, b);
        }
        auto w = window({f});
        QCOMPARE(w->debugger()->breakpointsOf(f).size(), 2);
        QCOMPARE(w->debugger()->breakpointsOf(f)[1].condition, QString("a > 1"));
        QCOMPARE(note(*w)->editor()->breakpoints().value(2), 2);
    }

    void debugConfigurations() {
        const QString d = dataDir->path() + "/proj";
        QDir().mkpath(d + "/.vscode");
        QDir().mkpath(d + "/.freepad");
        put(d + "/.vscode/launch.json", "{ // x\n \"configurations\": [ {\"name\": \"Main\", \"type\": \"debugpy\", \"request\": \"launch\", \"program\": \"${workspaceFolder}/main.py\", \"args\": [\"${fileBasename}\"]}, {\"name\": \"odd\", \"type\": \"unheard-of\"}, ] }");
        put(d + "/.freepad/debug.json", "{ \"configurations\": [ {\"name\": \"Own\", \"adapter\": {\"command\": \"my-adapter\", \"args\": [\"--port\", \"{port}\"], \"tcp\": true}, \"program\": \"x\"} ] }");
        const auto l = Debugger::configurations(d, d + "/b.py", "Python");
        QCOMPARE(l.size(), tools::find("py").isEmpty() && tools::find("python").isEmpty() ? 2 : 2);
        QCOMPARE(l[0].first, QString("Own"));
        QVERIFY(l[0].second.tcp && l[0].second.program == "my-adapter" && !l[0].second.launch.contains("adapter"));
        if (l[1].second.error.isEmpty()) {
            QCOMPARE(l[1].second.launch["program"].toString(), QDir::toNativeSeparators(d) + "/main.py");
            QCOMPARE(l[1].second.launch["args"].toArray()[0].toString(), QString("b.py"));
        }
        // what is missing is said, not tried
        Debugger g;
        QSignalSpy missing(&g, &Debugger::toolMissing);
        DebugPlan p;
        p.error = "x";
        p.tool = "y";
        g.start(p);
        QCOMPARE(missing.count(), 1);
        QVERIFY(!g.active());
        DebugPlan bad;
        bad.adapter = "none";
        bad.program = dataDir->path() + "/isn't there.exe";
        QSignalSpy said(&g, &Debugger::said);
        g.start(bad);
        QTRY_COMPARE_WITH_TIMEOUT(int(g.state()), int(Debugger::Idle), 8000);
        QVERIFY(said.count() >= 1);
    }

    // ------------------------------------------------------------ accessibility
private:
    struct AccessDefaults {
        ~AccessDefaults() {
            access::opt() = access::Options();
            access::opt().contrast = "off";
            access::apply();
        }
    };
    static double ratio(const QColor& a, const QColor& b) {
        auto lum = [](const QColor& c) {
            auto f = [](double v) { return v <= .03928 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
            return .2126 * f(c.redF()) + .7152 * f(c.greenF()) + .0722 * f(c.blueF());
        };
        const double x = lum(a) + .05, y = lum(b) + .05;
        return qMax(x, y) / qMin(x, y);
    }

private slots:
    void contrastThemes() {
        AccessDefaults back;
        auto w = window();
        for (const char* id : {"contrast", "contrast_light"}) {
            access::opt().contrast = "on";
            access::opt().contrastTheme = id;
            access::apply();
            QVERIFY(theme::highContrast());
            const auto& k = theme::t();
            for (const QColor& c : {k.text, k.text2, k.text3, k.accentText, k.good, k.bad, k.warn, k.info, k.border})
                QVERIFY2(ratio(c, k.editor) >= 7, qPrintable(QString("%1 %2: %3").arg(id, c.name()).arg(ratio(c, k.editor))));
            QVERIFY(ratio(k.onAccent, k.accent) >= 4.5);
            QVERIFY(ratio(k.text, k.accentSoft) >= 4.5);
        }
        access::opt().contrast = "off";
        access::apply();
        QVERIFY(!theme::highContrast());
        // the everyday themes: text can be read in them
        for (auto& i : theme::themes()) {
            if (i.id.startsWith("contrast")) continue;
            theme::set(i.id, theme::accentId());
            QVERIFY2(ratio(theme::t().text, theme::t().editor) >= 7, qPrintable(i.id));
            QVERIFY2(ratio(theme::t().text2, theme::t().panel) >= 4.5, qPrintable(i.id));
        }
        theme::set("dark", "orange");
        // signs that differ for those who don't see green and red
        for (const char* c : {"redgreen", "blueyellow"}) {
            access::opt().colors = c;
            access::apply();
            QVERIFY(qAbs(theme::t().good.blue() - theme::t().bad.blue()) > 60 || qAbs(theme::t().good.red() - theme::t().bad.red()) > 120);
        }
    }

    void roomierText() {
        AccessDefaults back;
        auto w = window();
        TextPage* p = note(*w);
        Editor* e = p->editor();
        QString text;
        for (int i = 0; i < 80; ++i) text += QString("Line %1 of some text\n").arg(i);
        e->setPlainText(text);
        QTest::qWait(30);
        auto lineHeight = [&] { return e->cursorRect(QTextCursor(e->document()->findBlockByNumber(1))).top() - e->cursorRect(QTextCursor(e->document()->findBlockByNumber(0))).top(); };
        const int h = lineHeight();
        const double wide = QFontMetricsF(e->font()).horizontalAdvance("some text");
        access::opt().lineSpacing = 200;
        access::opt().letterSpacing = 130;
        access::opt().wordSpacing = 10;
        access::opt().caret = 6;
        w->applyLook();
        QTest::qWait(30);
        QVERIFY2(qAbs(lineHeight() - 2 * h) <= 2, qPrintable(QString("%1 %2").arg(h).arg(lineHeight())));
        QVERIFY(QFontMetricsF(e->font()).horizontalAdvance("some text") > wide * 1.2);
        QCOMPARE(e->cursorWidth(), 6);
        // the cursor goes where one clicks
        e->verticalScrollBar()->setValue(10);
        const QRect r = e->cursorRect(QTextCursor(e->document()->findBlockByNumber(14)));
        QCOMPARE(e->cursorForPosition(r.center() + QPoint(2, 0)).blockNumber(), 14);
        // typing, wrapping and deleting keep it
        e->goTo(3, 0);
        QTest::keyClicks(e, QString("word ").repeated(60));
        e->setWrap(true);
        QTest::qWait(30);
        const auto b = e->document()->findBlockByNumber(3);
        QVERIFY(b.layout()->lineCount() > 1);
        const double step = b.layout()->lineAt(1).y() - b.layout()->lineAt(0).y();
        QVERIFY2(qAbs(step - 2 * h) <= 2, qPrintable(QString::number(step)));
        e->selectAll();
        e->textCursor().removeSelectedText();
        e->setPlainText(text);
        e->moveCursor(QTextCursor::End);
        QTest::qWait(30);
        QVERIFY2(e->cursorRect().bottom() <= e->viewport()->height(), qPrintable(QString("%1 %2 line %3 max %4 at %5").arg(e->cursorRect().bottom()).arg(e->viewport()->height()).arg(lineHeight()).arg(e->verticalScrollBar()->maximum()).arg(e->verticalScrollBar()->value())));
        shot(w.get(), "access_spacing");
        access::opt().lineSpacing = 100;
        w->applyLook();
        e->verticalScrollBar()->setValue(0);
        QTest::qWait(30);
        QCOMPARE(lineHeight(), h);
        // the size stays in view while only one paragraph stands out
        access::opt().dimOthers = true;
        access::opt().mark = "strong";
        w->applyLook();
        e->goTo(5, 0);
        QTest::qWait(60);
        shot(w.get(), "access_dim");
        e->document()->setModified(false);
    }

    void keyboardOnly() {
        AccessDefaults back;
        auto w = window();
        BoardPage* b = freshBoard(*w);
        Canvas* c = b->canvas();
        Board& m = *b->board();
        auto r1 = rect(-200, -100, 60, 60, Qt::red), r2 = rect(100, -100, 60, 60, Qt::blue), r3 = rect(-200, 80, 60, 60, Qt::green);
        for (auto& r : {r3, r2, r1}) m.addItem(m.active(), r);
        m.commit("x");
        c->setTool(Tool::Select);
        c->setFocus();
        // Tab goes through the objects as one reads
        QTest::keyClick(c, Qt::Key_Tab);
        QCOMPARE(c->selection(), QVector<int>{r1->id});
        QTest::keyClick(c, Qt::Key_Tab);
        QCOMPARE(c->selection(), QVector<int>{r2->id});
        QTest::keyClick(c, Qt::Key_Tab);
        QCOMPARE(c->selection(), QVector<int>{r3->id});
        QTest::keyClick(c, Qt::Key_Backtab);
        QCOMPARE(c->selection(), QVector<int>{r2->id});
        QTest::keyClick(c, Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(m.find(r2->id).item->c.x(), 140.0);
        QTest::keyClick(c, Qt::Key_Tab);
        QTest::keyClick(c, Qt::Key_Tab);  // after the last one: on to the next control, no trap
        QVERIFY(c->selection().isEmpty());
        // what a screen reader is told
        QAccessibleInterface* i = QAccessible::queryAccessibleInterface(c);
        QVERIFY(i);
        QCOMPARE(i->role(), QAccessible::Canvas);
        QCOMPARE(i->childCount(), 3);
        QCOMPARE(i->child(0)->text(QAccessible::Name), QString("Rectangle"));
        QVERIFY2(i->child(0)->text(QAccessible::Description).contains("60 by 60"), qPrintable(i->child(0)->text(QAccessible::Description)));
        QVERIFY(i->text(QAccessible::Name).contains("3"));
        c->select({r2->id});
        QVERIFY(i->child(1)->state().selected);
        QCOMPARE(i->indexOfChild(i->child(2)), 2);
        const QRect where = i->child(0)->rect();
        QCOMPARE(i->childAt(where.center().x(), where.center().y()), i->child(0));
        // layers, by keyboard
        LayerList* l = b->layers()->list();
        m.addLayer("Second");
        QAccessibleInterface* li = QAccessible::queryAccessibleInterface(l);
        QCOMPARE(li->role(), QAccessible::List);
        QCOMPARE(li->childCount(), 2);
        QVERIFY(li->child(0)->text(QAccessible::Name).startsWith("Second"));
        QTest::keyClick(l, Qt::Key_Down);
        QVERIFY(li->child(1)->state().selected);
        QTest::keyClick(l, Qt::Key_Space);
        QVERIFY(li->child(1)->text(QAccessible::Name).contains("hidden"));
        QTest::keyClick(l, Qt::Key_Space);
        // from area to area
        w->nextArea(1);
        w->nextArea(1);
        w->nextArea(-1);
        // every button says what it is
        QStringList silent;
        w->newCode();
        w->showSide("git");
        for (auto* x : w->findChildren<QToolButton*>()) {
            if (!x->isVisible() || x->objectName().startsWith("qt_") || x->parentWidget()->inherits("QTabBar")) continue;
            QAccessibleInterface* a = QAccessible::queryAccessibleInterface(x);
            if (a->text(QAccessible::Name).trimmed().isEmpty()) silent << x->objectName() + "/" + x->toolTip() + "/" + x->parentWidget()->metaObject()->className();
        }
        QVERIFY2(silent.isEmpty(), qPrintable(silent.join("; ")));
        // the terminal's text can be read
        Terminal t;
        QAccessibleInterface* ti = QAccessible::queryAccessibleInterface(&t);
        QVERIFY(ti && ti->textInterface());
        ToggleSwitch sw;
        sw.setChecked(true);
        QVERIFY(QAccessible::queryAccessibleInterface(&sw)->state().checked);
        // buttons can be reached, and needn't be
        QCOMPARE(b->findChildren<QToolButton*>().first()->focusPolicy() & Qt::TabFocus, Qt::TabFocus);
        access::opt().tabButtons = false;
        access::apply();
        int reached = 0;
        for (auto* x : b->findChildren<QToolButton*>()) reached += x->focusPolicy() != Qt::NoFocus;
        QCOMPARE(reached, 0);
    }

    void readsAloud() {
        AccessDefaults back;
        Speech s;
        if (!s.available() || s.voices().isEmpty()) QSKIP("no voice here");
        access::opt().volume = 0;  // quietly
        access::opt().rate = 10;
        auto w = window();
        note(*w)->editor()->setPlainText("First words here. Then some more.");
        note(*w)->editor()->goTo(0, 0);
        QSignalSpy word(AppCore::get()->speech(), &Speech::word);
        w->readAloud();
        if (!AppCore::get()->speech()->speaking()) QSKIP("no sound device here");
        QTRY_VERIFY_WITH_TIMEOUT(word.count() >= 2 || !AppCore::get()->speech()->speaking(), 15000);
        w->readAloud();  // again: stops
        QTRY_VERIFY_WITH_TIMEOUT(!AppCore::get()->speech()->speaking(), 5000);
        note(*w)->editor()->document()->setModified(false);
    }

    void accessSettingsAreKept() {
        AccessDefaults back;
        QSettings q(dataDir->path() + "/a.ini", QSettings::IniFormat);
        access::opt() = access::Options();
        access::opt().lineSpacing = 150;
        access::opt().colors = "redgreen";
        access::opt().messages = 3;
        access::save(&q);
        QCOMPARE(q.childGroups(), QStringList{"access"});
        access::load(&q);
        QCOMPARE(access::opt().lineSpacing, 150);
        QCOMPARE(access::opt().colors, QString("redgreen"));
        QCOMPARE(access::toastTime(3800), 0);
        q.setValue("access/lineSpacing", 9999);  // nonsense is put right
        q.setValue("access/colors", "pink");
        access::load(&q);
        QCOMPARE(access::opt().lineSpacing, 250);
        QCOMPARE(access::opt().colors, QString());
        QSettings(dataDir->path() + "/settings.ini", QSettings::IniFormat).setValue("access/scale", 150);
        QCOMPARE(access::scaleAtStart(), 150);
        // less motion
        access::opt().reduceMotion = true;
        QVERIFY(!theme::motion());
    }

    void accessPictures() {
        if (qEnvironmentVariableIsEmpty("FREEPAD_SHOTS")) QSKIP("set FREEPAD_SHOTS to a folder");
        AccessDefaults back;
        auto w = window();
        w->resize(1280, 820);
        SettingsDialog d(w.get(), "Accessibility");
        d.resize(860, 760);
        d.show();
        QTest::qWait(200);
        shot(&d, "access_settings");
        auto* sc = d.findChildren<QScrollArea*>().last();
        for (auto* x : d.findChildren<QScrollArea*>())
            if (x->isVisible()) sc = x;
        sc->verticalScrollBar()->setValue(560);
        QTest::qWait(80);
        shot(&d, "access_settings2");
        sc->verticalScrollBar()->setValue(99999);
        QTest::qWait(80);
        shot(&d, "access_settings3");
        d.close();
        note(*w)->editor()->setPlainText("High contrast\n\n- [ ] one\n- [x] two");
        for (const char* id : {"contrast", "contrast_light"}) {
            access::opt().contrast = "on";
            access::opt().contrastTheme = id;
            access::opt().strongFocus = true;
            access::apply();
            QTest::qWait(150);
            shot(w.get(), QString("access_%1").arg(id));
        }
        BoardPage* b = freshBoard(*w);
        b->canvas()->insertItems(templates::make("kanban", b->board()->state().background), "Template");
        QTest::qWait(200);
        shot(w.get(), "access_contrast_board");
        access::opt().contrast = "off";
        access::opt().bigTargets = true;
        access::apply();
        TextPage* c = w->newNote("Python");
        c->editor()->setPlainText("def f(x):\n    return x\n");
        w->showSide("git");
        QTest::qWait(150);
        shot(w.get(), "access_big");
        c->editor()->document()->setModified(false);
        note(*w)->editor()->document()->setModified(false);
    }

    void startsWithBigTargets() {
        AccessDefaults back;
        QSettings q(dataDir->path() + "/settings.ini", QSettings::IniFormat);
        q.setValue("access/bigTargets", true);
        if (access::readingFonts().contains("Verdana")) {
            q.setValue("access/readingFont", "Verdana");
            q.setValue("access/uiFont", true);
        }
        q.sync();
        auto w = window();
        access::load(AppCore::get()->settings());
        access::apply();
        auto v = window();
        SettingsDialog d(v.get(), "Notes");
        d.show();
        QTest::qWait(200);
        auto* nav = d.findChild<QListWidget*>("navList");
        QVERIFY2(nav->visualItemRect(nav->item(1)).top() - nav->visualItemRect(nav->item(0)).top() >= 34, qPrintable(QString::number(nav->visualItemRect(nav->item(1)).top() - nav->visualItemRect(nav->item(0)).top())));
        shot(&d, "big_settings");
        d.close();
        v->openPalette(">");
        QTest::qWait(100);
        shot(v.get(), "big_palette");
    }

    // ------------------------------------------------------------ finding a setting
private:
    static void order(QLayout* l, QStringList* out) {  // what is where, all the way down
        for (int i = 0; i < l->count(); ++i) {
            if (QWidget* w = l->itemAt(i)->widget()) {
                *out << QString::number(quintptr(w), 16) + (w->isHidden() && w->testAttribute(Qt::WA_WState_ExplicitShowHide) ? "-" : "+");
                if (w->layout()) order(w->layout(), out);
            } else if (QLayout* in = l->itemAt(i)->layout()) {
                order(in, out);
            } else {
                *out << "space";
            }
        }
    }
    static QStringList everything(SettingsDialog& d) {
        QStringList out;
        auto* stack = d.findChild<QStackedWidget*>();
        for (int i = 0; i < stack->count() - 1; ++i)
            if (auto* a = qobject_cast<QScrollArea*>(stack->widget(i)))
                if (a->widget() && a->widget()->layout()) order(a->widget()->layout(), &out);
        QStringList text;
        for (auto* l : stack->findChildren<QLabel*>()) text << l->text();
        text.sort();
        return out + text;
    }

private slots:
    void settingsWords() {
        using namespace settingssearch;
        QCOMPARE(plain(QString::fromUtf8("Größe Áccent GREY Colours")), QString("grosse accent gray colors"));
        QCOMPARE(words("  Ctrl+F, the  the font "), QStringList({"ctrl+f", "the", "font"}));
        Words w;
        w.title = plain("Opacity");
        w.also = plain("transparency, see-through");
        w.text = plain("Ctrl+Alt+= and Ctrl+Alt+-");
        QVERIFY(score(w, words("opacity"), All) > score(w, words("opac"), All) || score(w, words("opac"), All) > 100);
        QVERIFY(score(w, words("transpar"), All) > 0);
        QVERIFY(!score(w, words("opactiy"), All));
        QVERIFY(score(w, words("opactiy"), Typos) > 0);
        QVERIFY(!score(w, words("window opacity"), All));
        QVERIFY(score(w, words("window opacity"), Any) > 0);
        QVERIFY(!score(w, words("qqqq"), Typos));
        // marked where it is, whatever the spelling
        QCOMPARE(marked(QString::fromUtf8("Accént <colour> grey"), words("color accent"), "x"), QString::fromUtf8("<span style=\"x\">Accént</span> &lt;<span style=\"x\">colour</span>&gt; grey"));
        QCOMPARE(marked("Opacity", words("font"), "x"), QString());
        // every word people may use belongs to a setting there is
    }

    void settingsSearch() {
        AccessDefaults back;
        auto w = window();
        w->setTheme("dark", "orange");
        SettingsDialog d(w.get());
        d.show();
        QVERIFY(QTest::qWaitForWindowExposed(&d));
        auto* field = d.findChild<SearchField*>();
        auto* nav = d.findChild<QListWidget*>("navList");
        auto* stack = d.findChild<QStackedWidget*>();
        auto* area = d.findChild<QScrollArea*>("found");
        QVERIFY(field && nav && stack && area);
        QTRY_COMPARE(d.focusWidget(), field);  // just type
        for (const char* p : {"Notes", "Code", "Whiteboard", "Window", "Keyboard", "Accessibility", "Assistant", "About", "Appearance"}) d.showPage(p);
        const QStringList before = everything(d);

        // what people would type, and what they mean
        const std::pair<const char*, const char*> wanted[] = {
            {"opacity", "Opacity"}, {"transparency", "Opacity"}, {"dark mode", "Theme"}, {"font size", "Font"}, {"autosave", "Save files by itself"}, {"spell check", "Check spelling"}, {"dyslexia", "Easier letters"},
            {"color blind", "Colours for good and bad"}, {"colour blind", "Colours for good and bad"}, {"tray", "Icon next to the clock"}, {"startup", "Start with Windows"}, {"on top", "Always on top"},
            {"api key", "Key"}, {"text to speech", "Voice"}, {"narrator", "Tell screen readers what happens"}, {"zoom", "Size of everything"}, {"line spacing", "Room between lines"}, {"update", "Look once a day"},
            {"minimap", "Minimap"}, {"sticky scroll", "Keep headers in view"}, {"git blame", "Who changed the line"}, {"inlay", "Hints between words"}, {"pressure", "Pen pressure"}, {"animations", "Less motion"},
            {"powershell", "Shell"}, {"spanish", "Language"}, {"version history", "Keep earlier versions"}, {"password", "Lock protected notes when unused"}, {"opactiy", "Opacity"}, {"how do I change the opacity", "Opacity"}, {"accesibility motion", "Less motion"}};
        for (auto& [typed, title] : wanted) {
            field->setText(typed);
            const QStringList f = d.found();
            QVERIFY2(f.mid(0, 6).contains(title), qPrintable(QString("%1: %2").arg(typed, f.mid(0, 10).join(" | "))));
        }
        field->setText("opacity");
        QCOMPARE(d.found().first(), QString("Opacity"));
        QVERIFY(d.searching());
        QCOMPARE(stack->currentWidget(), area);
        QCOMPARE(nav->currentRow(), -1);

        // it is the setting itself, not a picture of it
        QSlider* opacity = nullptr;
        for (auto* s : area->findChildren<QSlider*>())
            if (s->accessibleName() == "Opacity") opacity = s;
        QVERIFY(opacity && opacity->isVisible());
        opacity->setValue(63);
        QCOMPARE(w->opacityPercent(), 63);
        opacity->setValue(100);
        bool marked = false;
        for (auto* l : area->findChildren<QLabel*>()) marked = marked || l->text().contains("<span");
        QVERIFY(marked);
        // how many there are on each page
        int window = -1, notes = -1;
        for (int i = 0; i < nav->count(); ++i) {
            if (nav->item(i)->data(Qt::UserRole).toString() == "Window") window = nav->item(i)->data(Qt::UserRole + 1).toInt();
            if (nav->item(i)->data(Qt::UserRole).toString() == "Notes") notes = nav->item(i)->data(Qt::UserRole + 1).toInt();
        }
        QVERIFY(window >= 3);
        QCOMPARE(notes, 0);

        // Esc brings the page back, and everything to its place
        QTest::keyClick(field, Qt::Key_Escape);
        QVERIFY(d.isVisible());
        QVERIFY(!d.searching());
        QVERIFY(field->text().isEmpty());
        QCOMPARE(nav->currentItem()->data(Qt::UserRole).toString(), QString("Appearance"));
        QTest::qWait(30);
        const QStringList after = everything(d);
        QCOMPARE(after.size(), before.size());
        for (int i = 0; i < after.size(); ++i) QVERIFY2(after[i] == before[i], qPrintable(QString("%1: %2, was %3").arg(i).arg(after[i], before[i])));
        for (auto& [typed, title] : wanted) {
            Q_UNUSED(title);
            field->setText(typed);
            QTest::qWait(1);
        }
        field->clear();
        QTest::qWait(30);
        QCOMPARE(everything(d), before);

        // a switch among the results
        field->setText("hover");
        ToggleSwitch* hover = nullptr;
        for (auto* s : area->findChildren<ToggleSwitch*>())
            if (s->accessibleName() == "Information on hover") hover = s;
        QVERIFY(hover);
        const bool was = Editor::look.hover;
        QTest::mouseClick(hover, Qt::LeftButton);
        QCOMPARE(Editor::look.hover, !was);
        QTest::mouseClick(hover, Qt::LeftButton);
        // the theme changes among the results; the marks with it
        field->setText("theme");
        w->setTheme("light", "orange");
        QVERIFY(d.searching());
        w->setTheme("dark", "orange");

        // nothing
        field->setText("xyzzyplugh");
        QVERIFY(d.found().isEmpty());
        QVERIFY(area->findChild<EmptyState*>());
        // keys
        field->setText("ctrl+alt+t");
        QVERIFY2(d.found().size() && d.found().first().contains("Always on top"), qPrintable(d.found().mid(0, 4).join(" | ")));
        field->setText("ctrl+shift+p");
        QVERIFY(d.found().size() >= 1);

        // a page while searching: shows the first one there
        field->setText("blinks");
        QCOMPARE(d.found().first(), QString("The text cursor blinks"));
        for (int i = 0; i < nav->count(); ++i)
            if (nav->item(i)->data(Qt::UserRole).toString() == "Accessibility") nav->setCurrentRow(i);
        QVERIFY(!d.searching());
        QVERIFY(field->text().isEmpty());
        QVERIFY(stack->currentWidget() != area);
        QTRY_VERIFY(d.findChild<QWidget*>("flash"));
        ToggleSwitch* blink = nullptr;
        for (auto* s : d.findChildren<ToggleSwitch*>())
            if (s->accessibleName() == "The text cursor blinks") blink = s;
        QVERIFY(blink && blink->isVisible());
        QVERIFY(qobject_cast<QScrollArea*>(stack->currentWidget())->viewport()->rect().contains(blink->mapTo(qobject_cast<QScrollArea*>(stack->currentWidget())->viewport(), blink->rect().center())));
        QTRY_VERIFY_WITH_TIMEOUT(!d.findChild<QWidget*>("flash"), 4000);

        // the heading above a result goes to its page
        field->setText("loudness");
        QPushButton* head = nullptr;
        for (auto* b : area->findChildren<QPushButton*>())
            if (b->property("kind").toString() == "heading") head = head ? head : b;
        QVERIFY(head);
        QVERIFY(head->text().contains("Accessibility") && head->text().contains("Listening"));
        QTest::mouseClick(head, Qt::LeftButton);
        QCOMPARE(nav->currentItem()->data(Qt::UserRole).toString(), QString("Accessibility"));
        QTest::qWait(30);

        // programming languages
        field->setText("python");
        QStringList said;
        for (auto* l : area->findChildren<QLabel*>()) said << l->text();
        QVERIFY(said.contains("Python"));
        QPushButton* open = nullptr;
        for (auto* b : area->findChildren<QPushButton*>())
            if (b->accessibleName().endsWith(": Python")) open = b;
        QVERIFY(open);
        QTest::mouseClick(open, Qt::LeftButton);
        QCOMPARE(nav->currentItem()->data(Qt::UserRole).toString(), QString("Languages"));
        QTest::qWait(30);

        // many shortcuts: the rest is on their page
        field->setText("whiteboard");
        QPushButton* more = nullptr;
        for (auto* b : area->findChildren<QPushButton*>())
            if (b->text().endsWith("…") && b->property("kind").toString() == "link") more = b;
        QVERIFY(more);
        QTest::mouseClick(more, Qt::LeftButton);
        QCOMPARE(nav->currentItem()->data(Qt::UserRole).toString(), QString("Keyboard"));
        bool filtered = false;
        for (auto* f : d.findChildren<SearchField*>()) filtered = filtered || (f != field && f->isVisible() && f->text() == "whiteboard");
        QVERIFY(filtered);
        // those rows stay hidden after searching for something else
        const QStringList mid = everything(d);
        field->setText("whiteboard");
        field->clear();
        QTest::qWait(20);
        QCOMPARE(everything(d), mid);

        // Ctrl+F, the arrow, Tab
        d.setFocus();
        d.activateWindow();
        QTest::qWait(60);
        if (d.isActiveWindow()) QTest::keyClick(&d, Qt::Key_F, Qt::ControlModifier);
        else field->setFocus();  // somebody is using another program meanwhile
        QCOMPARE(d.focusWidget(), field);
        QTest::keyClicks(field, "contrast");
        QTest::qWait(30);
        QTest::keyClick(field, Qt::Key_Down);
        QWidget* first = d.focusWidget();
        QVERIFY(first && area->isAncestorOf(first));
        int steps = 0, lastY = -1000;
        for (; steps < 60 && area->isAncestorOf(d.focusWidget()); ++steps) {
            const int y = d.focusWidget()->mapTo(area->widget(), QPoint(0, d.focusWidget()->height() / 2)).y();
            QVERIFY2(y >= lastY - 12, qPrintable(QString("%1 after %2").arg(y).arg(lastY)));  // from top to bottom
            QVERIFY(area->viewport()->rect().intersects(QRect(d.focusWidget()->mapTo(area->viewport(), QPoint()), d.focusWidget()->size())));
            lastY = y;
            QTest::keyClick(d.focusWidget(), Qt::Key_Tab);
        }
        QVERIFY(steps >= 4 && steps < 60);
        QCOMPARE(d.focusWidget(), field);
        QTest::keyClick(d.focusWidget(), Qt::Key_Tab);
        QCOMPARE(d.focusWidget(), nav);
        QVERIFY(d.searching());  // the list of pages alone changes nothing
        // Enter in the field presses nothing
        field->setFocus();
        QTest::keyClick(field, Qt::Key_Return);
        QVERIFY(d.isVisible());
        // Esc from within the results
        QTest::keyClick(d.focusWidget(), Qt::Key_Escape);
        QVERIFY(!d.searching() && d.isVisible() && d.focusWidget() == field);
        QTest::keyClick(field, Qt::Key_Escape);
        QVERIFY(!d.isVisible());
    }

    void settingsSearchRestart() {  // a button that comes and goes with its setting
        AccessDefaults back;
        auto w = window();
        SettingsDialog d(w.get());
        d.show();
        auto* field = d.findChild<SearchField*>();
        auto* area = d.findChild<QScrollArea*>("found");
        field->setText("size of everything");
        QComboBox* scale = nullptr;
        for (auto* c : area->findChildren<QComboBox*>())
            if (c->accessibleName() == "Size of everything") scale = c;
        QVERIFY(scale);
        auto again = [&] {
            for (auto* b : area->findChildren<QPushButton*>())
                if (b->text().contains("Restart") && b->isVisible()) return true;
            return false;
        };
        QVERIFY(!again());
        scale->setCurrentIndex(scale->findData(125));
        emit scale->activated(scale->currentIndex());
        QVERIFY(again());
        field->clear();
        d.showPage("Accessibility");
        QTest::qWait(20);
        int restart = 0;
        for (auto* b : d.findChildren<QPushButton*>())
            if (b->text().contains("Restart") && b->isVisible()) ++restart;
        QCOMPARE(restart, 1);  // it is still there on the page
        scale->setCurrentIndex(0);
        emit scale->activated(0);
    }

    void settingsSearchSpeed() {
        auto w = window();
        SettingsDialog d(w.get());
        d.show();
        QTest::qWait(50);
        auto* field = d.findChild<SearchField*>();
        QElapsedTimer t;
        t.start();
        field->setText("o");
        QCoreApplication::processEvents();
        const auto first = t.elapsed();
        qint64 worst = 0, sum = 0;
        int n = 0;
        for (const QString word : {"opacity", "colour", "window", "keyboard shortcuts", "e", "the", "line numbers"})
            for (int i = 1; i <= word.size(); ++i) {
                t.restart();
                field->setText(word.left(i));
                QCoreApplication::processEvents();
                worst = qMax(worst, t.elapsed());
                sum += t.elapsed();
                ++n;
            }
        qInfo("first letter %lld ms, then %lld ms on average, %lld at worst", first, sum / n, worst);
        QVERIFY(worst < 400);
    }

    void settingsSearchPictures() {
        if (qEnvironmentVariableIsEmpty("FREEPAD_SHOTS")) QSKIP("set FREEPAD_SHOTS to a folder");
        AccessDefaults back;
        auto w = window();
        for (const char* theme : {"dark", "light"}) {
            w->setTheme(theme, "orange");
            SettingsDialog d(w.get());
            d.show();
            QTest::qWait(120);
            if (QString(theme) == "dark") shot(&d, "find_none_yet");
            for (const char* q : {"opacity", "dark mode", "line spacing", "ctrl+shift", "python", "opactiy", "xyzzy", "window"}) {
                if (QString(theme) == "light" && QString(q) != "opacity") continue;
                d.findChild<SearchField*>()->setText(q);
                QTest::qWait(60);
                shot(&d, QString("find_%1_%2").arg(theme, QString(q).remove(' ').remove('+')));
            }
        }
        w->setTheme("dark", "orange");
        access::opt().contrast = "on";
        access::opt().strongFocus = true;
        access::opt().bigTargets = true;
        access::apply();
        SettingsDialog d(w.get());
        d.show();
        d.findChild<SearchField*>()->setText("cursor");
        QTest::qWait(100);
        QTest::keyClick(d.findChild<SearchField*>(), Qt::Key_Down);
        QTest::qWait(60);
        shot(&d, "find_contrast");
        d.resize(420, 400);
        QTest::qWait(60);
        shot(&d, "find_small");
        d.resize(840, 620);
        d.findChild<SearchField*>()->setText("loudness");
        QTest::qWait(60);
        for (auto* b : d.findChild<QScrollArea*>("found")->findChildren<QPushButton*>())
            if (b->property("kind").toString() == "heading") {
                b->click();
                break;
            }
        QTest::qWait(250);
        shot(&d, "find_goto");
        access::opt() = access::Options();
        access::opt().contrast = "off";
        access::apply();
        SettingsDialog e(w.get());
        e.show();
        e.findChild<SearchField*>()->setText("loudness");
        QTest::qWait(60);
        e.findChild<QListWidget*>("navList")->setCurrentRow(1);
        QTest::qWait(250);
        shot(&e, "find_goto_dark");
    }

    // ------------------------------------------------------------ assistant, updates
private:
    struct Mock : QTcpServer {  // answers as it is told
        QList<QPair<QByteArray, QByteArray>> got;  // head, body
        std::function<QByteArray(const QByteArray& head, const QByteArray& body)> answer;
        Mock() {
            listen(QHostAddress::LocalHost, 0);
            connect(this, &QTcpServer::newConnection, this, [this] {
                while (QTcpSocket* s = nextPendingConnection()) {
                    auto buf = std::make_shared<QByteArray>();
                    connect(s, &QTcpSocket::readyRead, this, [this, s, buf] {
                        *buf += s->readAll();
                        const auto h = buf->indexOf("\r\n\r\n");
                        if (h < 0) return;
                        static const QRegularExpression re("content-length: (\\d+)", QRegularExpression::CaseInsensitiveOption);
                        const int len = re.match(QString::fromLatin1(buf->left(h))).captured(1).toInt();
                        if (buf->size() < h + 4 + len) return;
                        const QByteArray head = buf->left(h), body = buf->mid(h + 4, len);
                        got.append({head, body});
                        buf->clear();
                        s->write(answer(head, body));
                        s->disconnectFromHost();
                    });
                }
            });
        }
        QString url() const { return QString("http://127.0.0.1:%1").arg(serverPort()); }
        static QByteArray http(const QByteArray& body, int code = 200, const QByteArray& type = "application/json") {
            return "HTTP/1.1 " + QByteArray::number(code) + " X\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        }
    };
    struct AiDefaults {
        ~AiDefaults() {
            ai::opt() = ai::Options();
            ai::setKey({});
        }
    };
    struct TestKey {  // a release key of the test's own, ECDSA P-256 as tools/release-key.ps1 makes them
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_KEY_HANDLE key = nullptr;
        TestKey() {
            BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0);
            BCryptGenerateKeyPair(alg, &key, 256, 0);
            BCryptFinalizeKeyPair(key, 0);
        }
        ~TestKey() {
            BCryptDestroyKey(key);
            BCryptCloseAlgorithmProvider(alg, 0);
        }
        QByteArray pub() const {  // X and Y
            ULONG n = 0;
            BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, nullptr, 0, &n, 0);
            QByteArray b(int(n), 0);
            BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, reinterpret_cast<PUCHAR>(b.data()), n, &n, 0);
            return b.mid(sizeof(BCRYPT_ECCKEY_BLOB));
        }
        QByteArray sign(const QByteArray& text) const {  // in base64, as in a .sig
            QByteArray h = QCryptographicHash::hash(text, QCryptographicHash::Sha256);
            ULONG n = 0;
            BCryptSignHash(key, nullptr, reinterpret_cast<PUCHAR>(h.data()), ULONG(h.size()), nullptr, 0, &n, 0);
            QByteArray s(int(n), 0);
            BCryptSignHash(key, nullptr, reinterpret_cast<PUCHAR>(h.data()), ULONG(h.size()), reinterpret_cast<PUCHAR>(s.data()), n, &n, 0);
            return s.toBase64();
        }
    };
    struct KeyBack {  // the release key Freepad is built with, again
        QByteArray k = Updates::releaseKey();
        ~KeyBack() { Updates::useKey(k); }
    };

private slots:
    void assistantClaude() {
        AiDefaults back;
        Mock m;
        m.answer = [](const QByteArray&, const QByteArray&) {
            return Mock::http("event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\"}}\n\n"
                              "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"\"}}\n\n"
                              "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"signature_delta\",\"signature\":\"sig\"}}\n\n"
                              "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
                              "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"Gr\\u00fc\\u00df \"}}\n\n"
                              "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"dich\\n```python\\nprint(1)\\n```\"}}\n\n"
                              "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"}}\n\ndata: {\"type\":\"message_stop\"}\n\n",
                              200, "text/event-stream");
        };
        AiChat c;
        c.system = "Be brief.";
        QSignalSpy failed(&c, &AiChat::failed), done(&c, &AiChat::finished), text(&c, &AiChat::text);
        c.ask("hello");  // off: nothing is sent
        QCOMPARE(failed.count(), 1);
        QCOMPARE(m.got.size(), 0);
        ai::opt().on = true;
        c.ask("hello");  // no key
        QCOMPARE(failed.count(), 2);
        ai::opt().url = m.url();
        ai::setKey("test-key");
        ai::opt().effort = "low";
        c.ask("hello");
        QTRY_COMPARE(done.count(), 1);
        QCOMPARE(done[0][0].toString(), QString::fromUtf8("Grüß dich\n```python\nprint(1)\n```"));
        QCOMPARE(text.count(), 2);
        QVERIFY(m.got[0].first.startsWith("POST /v1/messages "));
        QVERIFY(m.got[0].first.toLower().contains("x-api-key: test-key"));
        QVERIFY(m.got[0].first.toLower().contains("anthropic-version: 2026-10-21"));
        QJsonObject b = QJsonDocument::fromJson(m.got[0].second).object();
        QCOMPARE(b["model"].toString(), QString("claude-opus-5-5"));
        QCOMPARE(b["stream"].toBool(), true);
        QCOMPARE(b["system"].toString(), QString("Be brief."));
        QCOMPARE(b["output_config"].toObject()["effort"].toString(), QString("low"));
        QVERIFY(!b.contains("temperature") && !b.contains("thinking"));
        // the second question carries what was said, thoughts with their signature included
        c.ask("more");
        QTRY_COMPARE(done.count(), 2);
        b = QJsonDocument::fromJson(m.got[1].second).object();
        const QJsonArray msgs = b["messages"].toArray();
        QCOMPARE(msgs.size(), 3);
        QCOMPARE(msgs[1].toObject()["content"].toArray()[0].toObject()["signature"].toString(), QString("sig"));
        QCOMPARE(msgs[2].toObject()["content"].toString(), QString("more"));
        // things that go wrong
        m.answer = [](const QByteArray&, const QByteArray&) { return Mock::http("{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}", 401); };
        c.ask("again");
        QTRY_COMPARE(failed.count(), 3);
        QVERIFY(failed[2][0].toString().contains("invalid x-api-key"));
        QCOMPARE(c.messages().size(), 4);  // it can be asked again
        m.answer = [](const QByteArray&, const QByteArray&) { return Mock::http("data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"refusal\"}}\n\n", 200, "text/event-stream"); };
        c.ask("no");
        QTRY_COMPARE(failed.count(), 4);
        m.answer = [](const QByteArray&, const QByteArray&) { return QByteArray("HTTP/1.1 302 X\r\nLocation: http://127.0.0.1:1/elsewhere\r\nContent-Length: 0\r\n\r\n"); };
        const int before = int(m.got.size());
        c.ask("where");  // a key doesn't follow a redirect
        QTRY_COMPARE(failed.count(), 5);
        QCOMPARE(m.got.size(), before + 1);
        // the list of models
        m.answer = [](const QByteArray&, const QByteArray&) { return Mock::http("{\"data\":[{\"id\":\"claude-opus-5-5\"},{\"id\":\"claude-sonnet-5-5\"}]}"); };
        QStringList l;
        ai::models(this, [&](const QStringList& x, const QString&) { l = x; });
        QTRY_COMPARE(l.size(), 2);
        // older models get no effort
        ai::opt().model = "claude-haiku-4-5";
        m.answer = [](const QByteArray&, const QByteArray&) { return Mock::http("{}"); };
        c.ask("x");
        QTRY_VERIFY(m.got.last().first.startsWith("POST /v1/messages"));
        QVERIFY(!QJsonDocument::fromJson(m.got.last().second).object().contains("output_config"));
        c.clear();
    }

    void assistantOnThisPc() {
        AiDefaults back;
        Mock m;
        m.answer = [](const QByteArray&, const QByteArray&) {
            return Mock::http("data: {\"choices\":[{\"delta\":{\"content\":\"Hi \"}}]}\n\ndata: {\"choices\":[{\"delta\":{\"content\":\"there\"},\"finish_reason\":\"length\"}]}\n\ndata: [DONE]\n\n", 200, "text/event-stream");
        };
        auto w = window();
        ai::opt().on = true;
        ai::opt().provider = "compatible";
        ai::opt().url = m.url() + "/v1";
        QString why;
        QVERIFY(!ai::ready(&why));  // no model chosen
        ai::opt().model = "llama";
        w->aiChanged();
        note(*w)->editor()->setPlainText("Some text to ask about");
        w->askAssistant("Summarise this.", true);
        QTRY_VERIFY(!m.got.isEmpty() && !w->assistant()->chat()->busy());
        QVERIFY(m.got[0].first.startsWith("POST /v1/chat/completions"));
        QVERIFY(!m.got[0].first.toLower().contains("authorization"));
        const QJsonArray msgs = QJsonDocument::fromJson(m.got[0].second).object()["messages"].toArray();
        QCOMPARE(msgs.size(), 2);
        QVERIFY(msgs[1].toObject()["content"].toString().contains("Some text to ask about"));
        QTRY_VERIFY(w->assistant()->shownText().contains("Hi there"));
        QVERIFY(w->assistant()->shownText().contains("cut off"));
        // the code in an answer goes to the cursor
        QCOMPARE(AiPanel::codeIn("a\n```py\nx = 1\n```\nb\n~~~\ny\n~~~"), (QStringList{"x = 1", "y"}));
        note(*w)->editor()->moveCursor(QTextCursor::End);
        emit w->assistant()->insertWanted("!");
        QVERIFY(note(*w)->editor()->toPlainText().endsWith("about!"));
        QTest::qWait(60);
        shot(w.get(), "assistant");
        // a protected note isn't sent
        const int n = int(m.got.size());
        note(*w)->protect(crypto::makeKey("a long password"));
        w->askAssistant("Summarise this.", true);
        QTest::qWait(150);
        QCOMPARE(m.got.size(), n);
        note(*w)->editor()->document()->setModified(false);
    }

    void suggestionsWhileTyping() {
        AiDefaults back;
        Mock m;
        m.answer = [](const QByteArray&, const QByteArray&) { return Mock::http("{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"thinking\",\"thinking\":\"\"},{\"type\":\"text\",\"text\":\"```python\\n a + b\\n    # done\\n```\"}]}"); };
        ai::opt().on = true;
        ai::opt().url = m.url();
        ai::setKey("k");
        QString got = "-";
        QNetworkReply* r = ai::complete("def add(a, b):\n    return", "\n", "Python", this, [&](const QString& s) { got = s; });
        QVERIFY(r);
        QTRY_COMPARE(got, QString(" a + b\n    # done"));
        const QJsonObject b = QJsonDocument::fromJson(m.got[0].second).object();
        QVERIFY(b["messages"].toArray()[0].toObject()["content"].toString().contains("def add"));
        QVERIFY(!b["stream"].toBool());
        auto w = window();
        TextPage* p = w->newNote("Python");
        Editor* e = p->editor();
        e->setPlainText("def add(a, b):\n    return");
        e->moveCursor(QTextCursor::End);
        e->setGhost(" a + b\n    # done");
        QTest::qWait(50);
        shot(w.get(), "ghost");
        QTest::keyClick(e, Qt::Key_Tab);
        QCOMPARE(e->toPlainText(), QString("def add(a, b):\n    return a + b\n    # done"));
        QVERIFY(e->ghost().isEmpty());
        e->setGhost("x");
        QTest::keyClick(e, Qt::Key_Escape);
        QVERIFY(e->ghost().isEmpty());
        e->setGhost("x");
        QTest::keyClick(e, Qt::Key_Left);  // moving away drops it
        QVERIFY(e->ghost().isEmpty());
        e->document()->setModified(false);
    }

    void looksForUpdates() {
        QVERIFY(Updates::newer("3.10.0", "3.9.2"));
        QVERIFY(Updates::newer("v4", "3.9"));
        QVERIFY(!Updates::newer("3.0.0", "3.0"));
        QVERIFY(!Updates::newer("nonsense", "1.0"));
        QVERIFY(!Updates::allowed("http://example.com/x"));
        QVERIFY(!Updates::allowed("file:///C:/x"));
        const Update g = Updates::parse("{\"tag_name\":\"v9.1.0\",\"body\":\"News\",\"assets\":[{\"name\":\"Freepad-Setup-9.1.0.exe.sig\",\"browser_download_url\":\"https://x/s.exe.sig\"},{\"name\":\"notes.txt\",\"browser_download_url\":\"https://x/n\"},{\"name\":\"Freepad-Setup-9.1.0.exe\",\"browser_download_url\":\"https://x/s.exe\",\"digest\":\"sha256:ABC\"}]}");
        QCOMPARE(g.version, QString("9.1.0"));
        QCOMPARE(g.url, QString("https://x/s.exe"));
        QCOMPARE(g.sha256, QString("abc"));
        QCOMPARE(g.signatureUrl, QString("https://x/s.exe.sig"));
        QVERIFY(!Updates::parse("{\"tag_name\":\"v9\",\"prerelease\":true,\"assets\":[]}").valid());
        KeyBack back;
        TestKey key;
        Updates::useKey(key.pub());
        Mock m;
        const QByteArray exe = "MZ pretend";
        const QString sum = QString::fromLatin1(QCryptographicHash::hash(exe, QCryptographicHash::Sha256).toHex());
        QString tell = sum, ver = "99.0";
        m.answer = [&](const QByteArray& head, const QByteArray&) {
            if (head.startsWith("GET /new")) return Mock::http(exe, 200, "application/octet-stream");
            const QByteArray sig = key.sign(Updates::statement(ver, exe.size(), sum));
            return Mock::http(("{\"version\":\"" + ver + "\",\"notes\":\"n\",\"url\":\"" + m.url() + "/new.exe\",\"sha256\":\"" + tell + "\",\"signature\":\"" + QString::fromLatin1(sig) + "\"}").toUtf8());
        };
        QSettings q(dataDir->path() + "/u.ini", QSettings::IniFormat);
        Updates u(&q);
        QSignalSpy said(&u, &Updates::said), found(&u, &Updates::found), ready(&u, &Updates::ready), progress(&u, &Updates::progress);
        QCOMPARE(u.address(), QString(FREEPAD_UPDATE_URL));
        u.setAddress("  ");  // emptied: the one it was built with
        QCOMPARE(u.address(), QString(FREEPAD_UPDATE_URL));
        if (*FREEPAD_UPDATE_URL) QSKIP("built with an address, which isn't asked by a test");
        u.check(false);  // no address: says so, asks nobody
        QCOMPARE(said.count(), 1);
        QCOMPARE(m.got.size(), 0);
        u.checkDaily();
        QCOMPARE(m.got.size(), 0);
        u.setAddress("http://example.com/feed");
        u.check(false);
        QCOMPARE(said.count(), 2);
        u.setAddress(m.url() + "/feed");
        u.check(false);
        QTRY_COMPARE(found.count(), 1);
        QCOMPARE(u.latest().version, QString("99.0"));  // what Settings offers when it is opened
        u.download(found[0][0].value<Update>());
        QVERIFY(u.downloading());
        QTRY_COMPARE(ready.count(), 1);
        QVERIFY(!u.downloading());
        QCOMPARE(progress.first().first().toInt(), 0);  // at once, then as the number changes
        QCOMPARE(progress.last().first().toInt(), 100);
        QVERIFY(progress.count() <= 101);
        QFile f(ready[0][0].toString());
        QCOMPARE(QFileInfo(f).absolutePath(), QFileInfo(Updates::folder()).absoluteFilePath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), exe);
        f.close();
        // asked again (Freepad couldn't close): the one it has, not fetched again
        int n = int(m.got.size());
        u.download(found[0][0].value<Update>());
        QTRY_COMPARE(ready.count(), 2);
        QCOMPARE(ready[1][0].toString(), f.fileName());
        QCOMPARE(m.got.size(), n);
        // unless it was changed meanwhile
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("MZ other");
        f.close();
        u.download(found[0][0].value<Update>());
        QTRY_COMPARE(ready.count(), 3);
        QCOMPARE(m.got.size(), n + 1);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), exe);
        f.close();
        // stopped
        u.download(Update{"99.1", {}, m.url() + "/new.exe", sum, key.sign(Updates::statement("99.1", exe.size(), sum)), {}});
        QVERIFY(u.downloading());
        u.stop();
        QTRY_VERIFY(!u.busy());
        QTRY_COMPARE(said.count(), 3);
        QCOMPARE(said.last().at(1).toBool(), false);
        QVERIFY(QDir(Updates::folder()).isEmpty());
        QCOMPARE(ready.count(), 3);
        // the wrong file is thrown away
        tell = QString(64, '0');
        u.check(false);
        QTRY_COMPARE(found.count(), 2);
        u.download(found[1][0].value<Update>());
        QTRY_COMPARE(said.count(), 4);
        QCOMPARE(ready.count(), 3);
        QVERIFY(QDir(Updates::folder()).isEmpty());
        // and one without a fingerprint isn't even fetched
        tell.clear();
        u.check(false);
        QTRY_COMPARE(found.count(), 3);
        n = int(m.got.size());
        u.download(found[2][0].value<Update>());
        QCOMPARE(said.count(), 5);
        QCOMPARE(m.got.size(), n);
        // looking quietly, then asked while it looks: the answer is told
        ver = "0.1";
        u.check(true);
        u.check(false);
        QTRY_COMPARE(said.count(), 6);
        QVERIFY(!u.latest().valid());
        QCOMPARE(m.got.size(), n + 1);
        // once a day
        u.setAutomatic(true);
        u.checkDaily();
        QTest::qWait(60);
        QCOMPARE(m.got.size(), n + 1);
        QVERIFY(Updates::signer(QCoreApplication::applicationFilePath()).isEmpty());
        // how the installer is told to update (installer\Freepad.iss reads it), and nothing to start
        QCOMPARE(Updates::installArguments(4321, true), QStringList({"/SILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/SP-", "/UPDATE=4321", "/RESTORE"}));
        QVERIFY(!Updates::installArguments(4321, false).contains("/RESTORE"));
        QVERIFY(!Updates::install(dataDir->path() + "/none.exe", 4321, false));
        Updates::tidy();
        QVERIFY(!QFileInfo::exists(Updates::folder()));
    }

    void signedUpdates() {
        // Freepad is built with its release key (installer\release-key.txt)
        QCOMPARE(Updates::releaseKey().size(), 64);
        KeyBack back;
        TestKey key, other;
        Updates::useKey(key.pub());
        const QByteArray exe = "MZ signed";
        const QString sum = QString::fromLatin1(QCryptographicHash::hash(exe, QCryptographicHash::Sha256).toHex());
        const QByteArray s = Updates::statement("99.0", exe.size(), sum);
        QCOMPARE(s, "Freepad update\nversion 99.0\nsize 9\nsha256 " + sum.toLatin1() + "\n");  // as tools/release-key.ps1 signs it
        QVERIFY(Updates::genuine(s, QByteArray::fromBase64(key.sign(s))));
        QVERIFY(!Updates::genuine(s, QByteArray::fromBase64(other.sign(s))));
        QVERIFY(!Updates::genuine(Updates::statement("99.1", exe.size(), sum), QByteArray::fromBase64(key.sign(s))));
        QVERIFY(!Updates::genuine(s, {}));
        // on GitHub the signature is the asset named like the installer, with .sig
        Mock m;
        QByteArray sig = key.sign(s);
        m.answer = [&](const QByteArray& head, const QByteArray&) {
            if (head.startsWith("GET /Freepad-Setup-99.0.exe.sig ")) return Mock::http(sig + "\r\n", 200, "application/octet-stream");
            if (head.startsWith("GET /Freepad-Setup-99.0.exe ")) return Mock::http(exe, 200, "application/octet-stream");
            const QString a = m.url() + "/Freepad-Setup-99.0.exe";
            return Mock::http(("{\"tag_name\":\"v99.0\",\"assets\":[{\"name\":\"Freepad-Setup-99.0.exe\",\"browser_download_url\":\"" + a + "\",\"digest\":\"sha256:" + sum +
                               "\"},{\"name\":\"Freepad-Setup-99.0.exe.sig\",\"browser_download_url\":\"" + a + ".sig\"}]}").toUtf8());
        };
        QSettings q(dataDir->path() + "/s.ini", QSettings::IniFormat);
        auto attempt = [&](const Update& up, bool expectReady) {
            Updates u(&q);
            QSignalSpy said(&u, &Updates::said), ready(&u, &Updates::ready);
            u.download(up);
            if (!QTest::qWaitFor([&] { return !u.busy() && said.count() + ready.count() > 0; }, 10000)) return false;
            if (expectReady != (ready.count() == 1)) return false;
            return expectReady || (said.last().at(1).toBool() && QDir(Updates::folder()).isEmpty());  // thrown away, and said so
        };
        Updates look(&q);
        QSignalSpy found(&look, &Updates::found);
        look.setAddress(m.url() + "/latest");
        look.check(false);
        QTRY_COMPARE(found.count(), 1);
        const Update up = found[0][0].value<Update>();
        QVERIFY(up.signature.isEmpty());
        QCOMPARE(up.signatureUrl, m.url() + "/Freepad-Setup-99.0.exe.sig");
        QVERIFY(attempt(up, true));
        // signed with another key: fetched, then thrown away
        sig = other.sign(s);
        QVERIFY(attempt(up, false));
        // signed for another version: an older release can't be passed off as a newer one
        sig = key.sign(Updates::statement("98.0", exe.size(), sum));
        QVERIFY(attempt(up, false));
        // not signed at all: the installer isn't even fetched
        Update bare = up;
        bare.signatureUrl.clear();
        const int n = int(m.got.size());
        QVERIFY(attempt(bare, false));
        QCOMPARE(m.got.size(), n);
        // built without a release key: the fingerprint alone, as up to 3.6.2
        Updates::useKey({});
        QVERIFY(attempt(bare, true));
        Updates::tidy();
    }

    void releaseKeySigns() {
        // what tools/release-key.ps1 -Sign writes checks out against the key Freepad is built with
        const QString f = qEnvironmentVariable("FREEPAD_SIGNED"), v = qEnvironmentVariable("FREEPAD_SIGNED_VERSION");
        if (f.isEmpty()) QSKIP("set FREEPAD_SIGNED to a file signed with tools/release-key.ps1, and FREEPAD_SIGNED_VERSION");
        QFile file(f), sig(f + ".sig");
        QVERIFY(file.open(QIODevice::ReadOnly) && sig.open(QIODevice::ReadOnly));
        const QByteArray data = file.readAll(), signature = QByteArray::fromBase64(sig.readAll().trimmed());
        const QString sum = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
        QVERIFY(Updates::genuine(Updates::statement(v, data.size(), sum), signature));
        QVERIFY(!Updates::genuine(Updates::statement(v + ".1", data.size(), sum), signature));
    }

    void tidiesTemp() {
        // the tests have a Temp of their own (tests/common.h), which goes when they end
        QVERIFY(QDir::tempPath().contains("freepad-testruns"));
        QVERIFY(QDir::tempPath().startsWith(QDir::fromNativeSeparators(qEnvironmentVariable("TMP")), Qt::CaseInsensitive));
        // Freepad's folder there: what no tab uses goes after a day
        const QString t = AppCore::tempFolder();
        QVERIFY(QDir().mkpath(t + "/olddir"));
        const QDateTime then = QDateTime::currentDateTime().addDays(-2);
        auto make = [&](const QString& name, bool old) {
            QFile f(t + "/" + name);
            if (!f.open(QIODevice::WriteOnly)) return false;
            f.write("x");
            return !old || f.setFileTime(then, QFileDevice::FileModificationTime);
        };
        QVERIFY(make("old.exe", true));
        QVERIFY(make("new.exe", false));
        QVERIFY(make("open.txt", true));
        QVERIFY(make("olddir/a.txt", true));
        auto w = window({t + "/open.txt"});
        AppCore::get()->tidyTemp();
        QVERIFY(!QFileInfo::exists(t + "/old.exe"));
        QVERIFY(QFileInfo::exists(t + "/new.exe"));
        QVERIFY(QFileInfo::exists(t + "/open.txt"));  // a tab has it
        QVERIFY(QFileInfo::exists(t + "/olddir"));   // something in it changed now
    }

    void assistantPictures() {
        if (qEnvironmentVariableIsEmpty("FREEPAD_SHOTS")) QSKIP("set FREEPAD_SHOTS to a folder");
        AiDefaults back;
        auto w = window();
        ai::opt().on = true;
        SettingsDialog d(w.get(), "Assistant");
        d.show();
        QTest::qWait(150);
        shot(&d, "assistant_settings");
        d.showPage("About");
        QTest::qWait(80);
        shot(&d, "about_settings");
    }

    // ------------------------------------------------------------ other languages
    void settingsSearchLanguages_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QStringList>("typed");
        // opacity, the same without accents or in English, autosave, reading aloud, line spacing
        QTest::newRow("de") << "de" << QStringList{"deckkraft", "Transparenz", "opacity", "automatisch speichern", "vorlesen", "zeilenabstand"};
        QTest::newRow("es") << "es" << QStringList{"opacidad", "transparencia", "opacity", "guardado automatico", "leer en voz alta", "interlineado"};
        QTest::newRow("fr") << "fr" << QStringList{"opacite", "transparence", "opacity", "enregistrement automatique", "lire à voix haute", "interligne"};
    }
    void settingsSearchLanguages() {
        QFETCH(QString, id);
        QFETCH(QStringList, typed);
        struct Back {
            ~Back() { i18n::set("en"); }
        } back;
        auto first = window();
        i18n::set(id);
        Translator::install();
        auto w = window();
        SettingsDialog d(w.get());
        d.show();
        QTest::qWait(40);
        auto* field = d.findChild<SearchField*>();
        QCOMPARE(field->placeholderText(), tx("Find a setting"));
        QVERIFY(field->placeholderText() != "Find a setting");
        const QStringList want = {"Opacity", "Opacity", "Opacity", "Save files by itself", "Voice", "Room between lines"};
        for (int i = 0; i < typed.size(); ++i) {
            field->setText(typed[i]);
            QVERIFY2(d.found().mid(0, 5).contains(tx(want[i])), qPrintable(typed[i] + ": " + d.found().mid(0, 8).join(" | ")));
        }
        field->setText(typed.first());
        QTest::qWait(40);
        shot(&d, "find_lang_" + id);
        for (auto* l : d.findChild<QScrollArea*>("found")->findChildren<QLabel*>()) QVERIFY2(!l->text().contains("settings found"), qPrintable(l->text()));
        field->clear();
        QTest::qWait(20);
        shot(&d, "find_langnone_" + id);
    }

    void speaksOtherLanguages_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("bold");
        QTest::newRow("de") << "de" << "Datei" << "Fett";
        QTest::newRow("es") << "es" << "Archivo" << "Negrita";
        QTest::newRow("fr") << "fr" << "Fichier" << "Gras";
    }
    void speaksOtherLanguages() {
        QFETCH(QString, id);
        QFETCH(QString, file);
        QFETCH(QString, bold);
        struct Back {
            ~Back() { i18n::set("en"); }
        } back;
        auto first = window();  // the program itself
        i18n::set(id);
        QCOMPARE(tx("Bold"), bold);
        QCOMPARE(tx("No such words at all"), QString("No such words at all"));
        Translator::install();
        auto w = window();
        bool found = false;
        for (auto* m : w->findChildren<QMenu*>()) found = found || QString(m->title()).remove('&') == file;
        QVERIFY(found || tx("File") == file);
        QVERIFY(w->command("Save"));  // commands keep their names inside
        QCOMPARE(QString(w->command("Save")->text()).remove('&'), tx("Save"));
        BoardPage* b = freshBoard(*w);
        QTest::qWait(60);
        shot(w.get(), "lang_board_" + id);
        w->showStart();
        QTest::qWait(60);
        shot(w.get(), "lang_start_" + id);
        TextPage* code = w->newNote("Python");
        code->editor()->setPlainText("def f(x): return x");
        w->showSide("git");
        QTest::qWait(60);
        shot(w.get(), "lang_code_" + id);
        code->editor()->document()->setModified(false);
        SettingsDialog d(w.get(), "Accessibility");
        d.show();
        QTest::qWait(120);
        shot(&d, "lang_settings_" + id);
        d.close();
        Q_UNUSED(b);
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setWindowIcon(QIcon(QStringLiteral(FREEPAD_SOURCE_DIR "/assets/freepad.png")));
    motion::force(qEnvironmentVariableIsSet("FREEPAD_MOTION"));  // at once, unless a test is about it
    theme::apply(app);
    freshData();
    Features t;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&t, argc, argv);
}

#include "features.moc"
