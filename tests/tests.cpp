// Drives the real window: mouse and key events go through Qt, and Windows is asked what it shows.
// Run with FREEPAD_SHOTS=<folder> to also save screenshots of the app's own window.
#include "common.h"

class Tests : public QObject {
    Q_OBJECT
private slots:
    void init() { freshData(); }
    void cleanupTestCase() { delete dataDir; }

    // ------------------------------------------------------------ files
    void encodings() {
        using namespace textio;
        const QString text = QString::fromUtf8("Grüße\nzwei\n\n漢字 🙂");
        for (auto e : {Encoding::Utf8, Encoding::Utf8Bom, Encoding::Utf16LE, Encoding::Utf16BE})
            for (auto l : {Eol::CRLF, Eol::LF, Eol::CR}) {
                const Decoded d = decode(encode(text, e, l));
                QCOMPARE(d.text, text);
                QCOMPARE(d.encoding, e);
                QCOMPARE(d.eol, l);
                QVERIFY(!d.binary);
            }
        bool lossy = false;
        encode(QString::fromUtf8("漢"), Encoding::Ansi, Eol::LF, &lossy);
        QVERIFY(lossy);
        QCOMPARE(decode(encode("café", Encoding::Ansi, Eol::LF)).text, QString("café"));
        QVERIFY(decode(QByteArray("MZ\0\0\1\0", 6)).binary);
        QCOMPARE(decode({}).text, QString());
    }

    void noteSaveAndOpen() {
        auto w = window();
        note(*w)->editor()->insertPlainText(QString("one\ntwo no break"));
        QVERIFY(w->currentPage()->isModified());
        const QString f = dataDir->filePath("a.txt");
        QString err;
        QVERIFY(w->currentPage()->save(f, &err));
        QVERIFY(!w->currentPage()->isModified());
        QByteArray raw;
        QVERIFY(textio::readFile(f, &raw, &err));
        QCOMPARE(raw, QString("one\r\ntwo no break").toUtf8());
        // Unix line endings survive an edit
        const QString g = dataDir->filePath("b.py");
        QVERIFY(textio::writeFile(g, "def f():\n    pass\n", &err));
        w->openFiles({g});
        QCOMPARE(note(*w)->editor()->language().name, QString("Python"));
        note(*w)->editor()->insertPlainText("# x\n");
        QVERIFY(w->savePage(w->currentPage()));
        QVERIFY(textio::readFile(g, &raw, &err));
        QCOMPARE(raw, QByteArray("# x\ndef f():\n    pass\n"));
    }

    // ------------------------------------------------------------ the languages
    void knowsTheLanguages() {
        QVERIFY2(syntax::count() > 500, qPrintable(QString::number(syntax::count())));
        const std::pair<const char*, const char*> files[] = {
            {"a.py", "Python"}, {"a.js", "JavaScript"}, {"a.ts", "TypeScript"}, {"a.tsx", "TypeScript React (TSX)"}, {"a.jsx", "JavaScript React (JSX)"}, {"a.c", "C"}, {"a.cpp", "C++"},
            {"a.h", "C++"}, {"a.cs", "C#"}, {"a.java", "Java"}, {"a.kt", "Kotlin"}, {"a.swift", "Swift"}, {"a.go", "Go"}, {"a.rs", "Rust"}, {"a.rb", "Ruby"},
            {"a.lua", "Lua"}, {"a.sql", "SQL"}, {"a.html", "HTML"}, {"a.css", "CSS"}, {"a.json", "JSON"}, {"a.yaml", "YAML"}, {"a.toml", "TOML"}, {"a.md", "Markdown"},
            {"a.ps1", "PowerShell"}, {"a.sh", "Bash"}, {"a.bat", "MS-DOS Batch"}, {"a.dart", "Dart"}, {"a.hs", "Haskell"}, {"a.ex", "Elixir"}, {"a.erl", "Erlang"}, {"a.clj", "Clojure"},
            {"a.scala", "Scala"}, {"a.r", "R Script"}, {"a.jl", "Julia"}, {"a.zig", "Zig"}, {"a.nim", "Nim"}, {"a.pl", "Perl"}, {"a.vb", "Visual Basic .NET"}, {"a.fs", "FSharp"},
            {"a.asm", "Intel x86 (NASM)"}, {"a.f90", "Fortran (Free Format)"}, {"a.cob", "COBOL"}, {"a.adb", "Ada"}, {"a.pas", "Pascal"}, {"a.lisp", "Common Lisp"}, {"a.scm", "Scheme"},
            {"a.vue", "Vue"}, {"a.svelte", "Svelte"}, {"a.sol", "Solidity"}, {"a.vhd", "VHDL"}, {"a.sv", "SystemVerilog"}, {"a.glsl", "GLSL"}, {"a.hlsl", "HLSL"}, {"a.gd", "Godot"},
            {"a.proto", "Protobuf"}, {"a.graphql", "GraphQL"}, {"a.tf", "Terraform"}, {"a.cr", "Crystal"}, {"a.ml", "Objective Caml"}, {"a.d", "D"}, {"a.tcl", "Tcl/Tk"}, {"a.groovy", "Groovy"},
            {"Dockerfile", "Dockerfile"}, {"Makefile", "Makefile"}, {"CMakeLists.txt", "CMake"}, {"a.diff", "Diff"}, {"a.tex", "LaTeX"}, {"a.vim", "Vim Script"}, {"a.el", "Emacs Lisp"}, {"a.pyx", "Cython"}, {"a.applescript", "AppleScript"}, {"a.au3", "AutoIt"}, {"a.xq", "XQuery"}, {"a.dpr", "Object Pascal"},
            {"a.txt", ""}, {"noextension", ""}};
        QStringList wrong;
        for (auto& [f, l] : files)
            if (syntax::forFile(f) != QLatin1String(l)) wrong << QString("%1: %2, not %3").arg(f, syntax::forFile(f), l);
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join("; ")));
        QCOMPARE(syntax::forFile("run", "#!/usr/bin/env python3"), QString("Python"));
        QCOMPARE(syntax::forFile("run", "#!/bin/bash"), QString("Bash"));
        // what the programming languages people know are called: all of them can be chosen
        QStringList none;
        for (const char* n : {"Ada", "Agda", "APL", "AppleScript", "Assembly", "AWK", "Ballerina", "BASIC", "Befunge", "Brainf", "C", "C#", "C++", "Carbon", "Chapel", "Clojure", "COBOL", "CoffeeScript", "Common Lisp",
                              "Crystal", "Cython", "D", "Dart", "Delphi", "Eiffel", "Elixir", "Elm", "Emacs Lisp", "Erlang", "F#", "Factor", "Forth", "Fortran", "GDScript", "Gleam", "Go", "Groovy", "Hack", "Haskell",
                              "Haxe", "Idris", "Io", "J", "Java", "JavaScript", "Julia", "Kotlin", "LabVIEW", "Lean", "Logo", "Lua", "Mathematica", "MATLAB", "Mojo", "Nim", "Nix", "OCaml", "Objective-C", "Octave", "Odin", "Pascal",
                              "Perl", "PHP", "Prolog", "PureScript", "Python", "R", "Racket", "Raku", "Reason", "Ruby", "Rust", "Scala", "Scheme", "Scratch", "Smalltalk", "Solidity", "SQL", "Standard ML", "Swift", "Tcl", "TypeScript",
                              "V", "Vala", "Verilog", "VHDL", "Visual Basic", "WebAssembly", "Whitespace", "Wolfram", "Zig"}) {
            bool have = false;
            const QString want = QString::fromLatin1(n);
            for (auto& x : syntax::names()) have = have || fuzzyScore(want, x) || fuzzyScore(want, syntax::title(x));
            for (auto& x : syntax::names())
                if (want.size() <= 2) have = have || x.startsWith(want);
            if (!have) none << want;
        }
        if (!none.isEmpty()) qInfo("not by name: %s", qPrintable(none.join(", ")));
        QVERIFY(none.size() <= 4);  // LabVIEW and Scratch are pictures, not text
    }

    void everyLanguageHighlights() {
        // every language, fed awkward text: nothing may hang, crash or load with errors
        const QString text = QString::fromUtf8(
            "\"unterminated\n'''three\nlines''' # c\n/* open\n still */ x = 0x1F + 1.5e-3; `tpl ${a}\nend`\n@deco $var ${x} %PATH%\n"
            "<div class=\"a\"><script>let a = 1; /* b\n*/</script><style>.a{color:#fff;}</style><!-- c\n-->\n# Head\n- [x] **b** _i_ ```\n"
            "```py\ncode\n```\n[section]\nkey = value ; c\n<# ps\n#> -eq --[[ lua\n]] 🙂 \"\\\"\n\\\nfunction f(a, b) { return a; }\nbegin end if then else fi\n");
        Editor e;
        e.resize(500, 400);
        e.show();
        QStringList slow;
        int coloured = 0;
        for (auto& l : syntax::names()) {
            QElapsedTimer t;
            t.start();
            e.setLanguage(l);
            e.loadText(text);
            QCOMPARE(e.language().name, l);
            QTest::qWait(0);
            for (QTextBlock b = e.document()->firstBlock(); b.isValid(); b = b.next())
                if (!b.layout()->formats().isEmpty()) {
                    ++coloured;
                    break;
                }
            if (t.elapsed() > 400) slow << QString("%1 %2 ms").arg(l).arg(t.elapsed());
        }
        qInfo("%d of %d languages coloured the sample%s", coloured, int(syntax::names().size()), slow.isEmpty() ? "" : qPrintable("; slow: " + slow.join(", ")));
        QVERIFY(coloured > syntax::names().size() * .93);
    }

    void highlightsPython() {
        auto w = window();
        TextPage* p = w->newNote("Python");
        p->editor()->loadText("def go(): # hi\n    s = 'x'\n");
        QTest::qWait(30);
        const auto f = p->editor()->document()->firstBlock().layout()->formats();
        QVERIFY(f.size() >= 3);
        QCOMPARE(f[0].start, 0);
        QCOMPARE(f[0].length, 3);
        // other colours in the light theme, at once
        const QColor dark = f[0].format.foreground().color();
        w->setTheme("light", "blue");
        QTest::qWait(30);
        const QColor light = p->editor()->document()->firstBlock().layout()->formats()[0].format.foreground().color();
        QVERIFY(dark != light);
        w->setTheme("dark", "orange");
    }

    void everyLanguageCanBeRun() {
        // the tables only name languages that exist
        for (const char* l : {"Python", "JavaScript", "TypeScript", "C", "C++", "C#", "Java", "Rust", "Go", "Ruby", "PHP (HTML)", "Lua", "PowerShell", "MS-DOS Batch", "Bash", "HTML", "Kotlin", "Swift", "Haskell", "R Script",
                              "Julia", "Perl", "Dart", "Zig", "Nim", "Elixir", "Scala", "Fortran (Free Format)", "Objective Caml", "Intel x86 (NASM)"})
            QVERIFY2(tools::runFor(l, "C:/x/a.txt").known, l);
        int run = 0, serve = 0;
        for (auto& l : syntax::names()) {
            run += tools::canRun(l) || tools::runFor(l, "C:/x/a.txt").known;
            const auto s = tools::serverFor(l);
            serve += !s.program.isEmpty() || !s.missing.isEmpty();
        }
        qInfo("%d languages have a run command, %d a language server", run, serve);
        QVERIFY(run > 180);
        QVERIFY(serve > 100);
        // a person's own command wins
        auto w = window();
        tools::setCustom("run", "Befunge", "echo {name} > {out}");
        QVERIFY(tools::runFor("Befunge", "C:/x/a.bf").custom);
        tools::setCustom("run", "Befunge", "");
        QVERIFY(!tools::runFor("Befunge", "C:/x/a.bf").custom);
    }

    // ------------------------------------------------------------ editor
    void codeTyping() {
        auto w = window();
        TextPage* p = w->newNote("Python");
        Editor* e = p->editor();
        Editor::look.complete = false;
        e->setFocus();
        QTest::keyClicks(e, "def f(x");
        QCOMPARE(e->toPlainText(), QString("def f(x)"));  // the bracket closes itself
        QTest::keyClicks(e, "):");
        QCOMPARE(e->toPlainText(), QString("def f(x):"));  // and is typed over
        QTest::keyClick(e, Qt::Key_Return);
        QTest::keyClicks(e, "return 'a");
        QCOMPARE(e->toPlainText(), QString("def f(x):\n    return 'a'"));
        QTest::keyClick(e, Qt::Key_End);
        QTest::keyClick(e, Qt::Key_Return);
        QCOMPARE(e->textCursor().positionInBlock(), 0);  // "return" ends the block
        QTest::keyClick(e, Qt::Key_Tab);
        QCOMPARE(e->textCursor().block().text(), QString("    "));
        QTest::keyClick(e, Qt::Key_Backspace);
        QCOMPARE(e->textCursor().block().text(), QString(""));
        e->selectAll();
        e->toggleComment();
        QCOMPARE(e->toPlainText(), QString("# def f(x):\n#     return 'a'\n"));
        e->selectAll();
        e->toggleComment();
        QCOMPARE(e->toPlainText(), QString("def f(x):\n    return 'a'\n"));
        e->setPlainText("a\nb\nc");
        e->goTo(1);
        e->moveLines(-1);
        QCOMPARE(e->toPlainText(), QString("b\na\nc"));
        e->moveLines(1);
        e->moveLines(1);
        QCOMPARE(e->toPlainText(), QString("a\nc\nb"));
        e->duplicateLines();
        QCOMPARE(e->toPlainText(), QString("a\nc\nb\nb"));
        e->deleteLines();
        QCOMPARE(e->toPlainText(), QString("a\nc\nb"));
        e->goTo(0);
        e->joinLines();
        QCOMPARE(e->toPlainText(), QString("a c\nb"));
        e->selectAll();
        e->indent(true);
        QCOMPARE(e->toPlainText(), QString("    a c\n    b"));
        e->indent(false);
        QCOMPARE(e->toPlainText(), QString("a c\nb"));
        e->undo();
        QCOMPARE(e->toPlainText(), QString("    a c\n    b"));
        Editor::look.complete = true;
    }

    void severalCursors() {
        auto w = window();
        Editor* e = w->newNote("JavaScript")->editor();
        Editor::look.complete = false;
        e->setFocus();
        e->setPlainText("foo(1);\nfoo(2);\nbar(foo);\n");
        e->goTo(0, 1);
        e->addNextOccurrence();  // the word
        QCOMPARE(e->textCursor().selectedText(), QString("foo"));
        QCOMPARE(e->cursorCount(), 1);
        e->addNextOccurrence();
        e->addNextOccurrence();
        QCOMPARE(e->cursorCount(), 3);
        QTest::keyClicks(e, "go");
        QCOMPARE(e->toPlainText(), QString("go(1);\ngo(2);\nbar(go);\n"));
        QTest::keyClick(e, Qt::Key_Backspace);
        QCOMPARE(e->toPlainText(), QString("g(1);\ng(2);\nbar(g);\n"));
        e->undo();
        e->undo();
        QTest::keyClick(e, Qt::Key_Escape);
        QCOMPARE(e->cursorCount(), 1);
        e->setPlainText("a\nb\nc");
        e->goTo(0, 0);
        e->addCursorBelow(1);
        e->addCursorBelow(1);
        QCOMPARE(e->cursorCount(), 3);
        QTest::keyClicks(e, "- ");
        QCOMPARE(e->toPlainText(), QString("- a\n- b\n- c"));
        QTest::keyClick(e, Qt::Key_End);
        QTest::keyClicks(e, ";");
        QCOMPARE(e->toPlainText(), QString("- a;\n- b;\n- c;"));
        Editor::look.complete = true;
    }

    void folding() {
        auto w = window();
        Editor* e = w->newNote("C++")->editor();
        e->loadText("int f() {\n    int a;\n    if (a) {\n        a++;\n    }\n    return a;\n}\nint g() { return 1; }\n");
        QTest::qWait(60);
        auto block = [&](int n) { return e->document()->findBlockByNumber(n); };
        QVERIFY(e->foldable(block(0)));
        QVERIFY(e->foldable(block(2)));
        QVERIFY(!e->foldable(block(1)));
        QVERIFY(!e->foldable(block(7)));
        e->toggleFold(block(2));
        QVERIFY(e->folded(block(2)));
        QVERIFY(!block(3).isVisible());
        QVERIFY(block(5).isVisible());
        e->toggleFold(block(0));
        QVERIFY(!block(1).isVisible() && !block(5).isVisible());
        QVERIFY(block(7).isVisible());
        e->reveal(e->positionOf(3, 8));
        QVERIFY(block(3).isVisible());
        e->foldAll();
        QVERIFY(!block(1).isVisible());
        e->unfoldAll();
        for (int i = 0; i < 8; ++i) QVERIFY(block(i).isVisible());
        // by indentation
        Editor* py = w->newNote("Python")->editor();
        py->loadText("def a():\n    x = 1\n    y = 2\n\ndef b():\n    pass\n");
        QTest::qWait(60);
        auto pb = [&](int n) { return py->document()->findBlockByNumber(n); };
        QVERIFY(py->foldable(pb(0)));
        py->toggleFold(pb(0));
        QVERIFY(!pb(2).isVisible());
        QVERIFY(pb(4).isVisible());
        // editing in front of a fold doesn't lose it
        py->goTo(4, 0);
        QTest::keyClick(py, Qt::Key_Return);
        QVERIFY(!pb(2).isVisible());
    }

    void indentIsFoundOut() {
        auto w = window();
        Editor* e = w->newNote("JavaScript")->editor();
        e->loadText("function a() {\n  if (x) {\n    y();\n  }\n}\n");
        QCOMPARE(e->tabWidth(), 2);
        QVERIFY(e->useSpaces());
        e->loadText("int main() {\n\tif (x) {\n\t\ty();\n\t}\n}\n");
        QVERIFY(!e->useSpaces());
        e->goTo(0, 12);
        QTest::keyClick(e, Qt::Key_Return);
        QCOMPARE(e->textCursor().block().text(), QString("\t"));
    }

    void suggests() {
        auto w = window();
        TextPage* p = w->newNote("Python");
        Editor* e = p->editor();
        e->setFocus();
        e->setPlainText("def calculate_total(items):\n    return sum(items)\n\n");
        e->goTo(2);
        QTest::keyClicks(e, "calc");
        auto* pop = e->findChild<CompletionPopup*>();
        if (!pop) pop = w->findChild<CompletionPopup*>();
        QVERIFY(pop);
        QTRY_VERIFY(pop->isVisible());
        QTest::keyClick(e, Qt::Key_Return);
        QCOMPARE(e->textCursor().block().text(), QString("calculate_total"));
        QTest::keyClick(e, Qt::Key_Return);
        QTest::keyClicks(e, "impo");
        QTRY_VERIFY(pop->isVisible());
        QTest::keyClick(e, Qt::Key_Escape);
        QVERIFY(!pop->isVisible());
        QCOMPARE(e->textCursor().block().text(), QString("impo"));
        // fuzzy matching
        QVERIFY(fuzzyScore("ct", "calculate_total") > 0);
        QVERIFY(fuzzyScore("zz", "calculate_total") == 0);
        QVERIFY(fuzzyScore("calc", "calculate") > fuzzyScore("calc", "my_calculate"));
    }

    void findAndReplace() {
        auto w = window();
        Editor* e = note(*w)->editor();
        e->setPlainText("Cat cat concat\ncat");
        FindBar* b = note(*w)->findBar();
        b->open(true);
        auto edits = b->findChildren<QLineEdit*>();
        edits[0]->setText("cat");
        edits[1]->setText("dog");
        b->replaceAll();
        QCOMPARE(e->toPlainText(), QString("dog dog condog\ndog"));
        e->undo();
        QCOMPARE(e->toPlainText(), QString("Cat cat concat\ncat"));  // one step back
        b->findNext(false);
        QCOMPARE(e->textCursor().selectedText().toLower(), QString("cat"));
    }

    // ------------------------------------------------------------ mini IDE
    void ideComesWithCode() {
        auto w = window();
        QVERIFY(!w->ideShown());  // a note is just a note
        QVERIFY(!w->sidebar()->isVisible());
        TextPage* p = w->newNote("Python");
        QTest::qWait(20);
        QVERIFY(w->ideShown());
        QVERIFY(w->sidebar()->isVisible());
        w->newBoard();
        QTest::qWait(20);
        QVERIFY(!w->ideShown());
        QVERIFY(!w->sidebar()->isVisible());
        w->newNote();
        QVERIFY(!w->ideShown());
        note(*w)->setLanguage("Rust", true);  // and a note becomes code when it gets a language
        QTest::qWait(20);
        QVERIFY(w->ideShown());
        Q_UNUSED(p);
        // small windows hide it, and show it over the code on request
        w->resize(420, 380);
        QTest::qWait(60);
        QVERIFY(w->isCompact());
        QVERIFY(!w->sidebar()->isVisible());
        w->showSide("files");
        QTest::qWait(20);
        QVERIFY(w->sidebar()->isVisible());
        QVERIFY(w->centralWidget()->rect().contains(w->sidebar()->geometry()));
        w->resize(1100, 700);
        QTest::qWait(60);
        QVERIFY(!w->isCompact());
        w->showSide("outline");
        QVERIFY(w->outline()->isVisible());
    }

    void runsCode() {
        auto w = window();
        TextPage* p = w->newNote("Python");
        p->editor()->setPlainText("import sys\nprint('answer', 6*7)\nsys.exit(3)");
        w->runCurrent();
        Terminal* r = w->bottom()->runTerminal();
        QVERIFY(r);
        QTRY_VERIFY2_WITH_TIMEOUT(r->screenText().contains("answer 42"), qPrintable(r->screenText()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!r->running(), 5000);
        QTRY_COMPARE(r->exitCode(), 3);
        // what the program asks for can be typed
        p->editor()->setPlainText("n = input('name? ')\nprint('hello ' + n.upper())");
        w->runCurrent();
        r = w->bottom()->runTerminal();
        QTRY_VERIFY2_WITH_TIMEOUT(r->screenText().contains("name?"), qPrintable(r->screenText()), 10000);
        QTest::keyClicks(r, "sam");
        QTest::keyClick(r, Qt::Key_Return);
        QTRY_VERIFY2_WITH_TIMEOUT(r->screenText().contains("hello SAM"), qPrintable(r->screenText()), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!r->running(), 5000);
        // and stopped
        p->editor()->setPlainText("import time\nprint('going', flush=True)\ntime.sleep(60)");
        w->runCurrent();
        r = w->bottom()->runTerminal();
        QTRY_VERIFY_WITH_TIMEOUT(r->screenText().contains("going"), 10000);
        r->stop();
        QTRY_VERIFY_WITH_TIMEOUT(!r->running(), 5000);
    }

    void runsOtherLanguages() {
        auto w = window();
        const std::tuple<const char*, const char*, const char*, const char*> programs[] = {
            {"MS-DOS Batch", "cmd", "@echo off\r\necho batch works\r\n", "batch works"},
            {"PowerShell", "powershell", "Write-Output \"ps $(6*7)\"", "ps 42"},
            {"JavaScript", "node", "console.log('js ' + 6*7)", "js 42"},
            {"C++", "g++", "#include <iostream>\nint main() { std::cout << \"cpp \" << 6*7; }", "cpp 42"},
            {"C", "gcc", "#include <stdio.h>\nint main() { printf(\"c %d\", 6*7); return 0; }", "c 42"},
            {"Perl", "perl", "print 'perl ', 6*7;", "perl 42"},
            {"Bash", "bash", "echo \"bash $((6*7))\"", "bash 42"}};
        for (auto& [lang, tool, code, want] : programs) {
            if (tools::find(tool).isEmpty()) {
                qInfo("%s isn't installed here", tool);
                continue;
            }
            TextPage* p = w->newNote(lang);
            p->editor()->setPlainText(QString::fromLatin1(code));
            w->runCurrent();
            Terminal* r = w->bottom()->runTerminal();
            QVERIFY(r);
            QTRY_VERIFY2_WITH_TIMEOUT(r->screenText().contains(QLatin1String(want)), qPrintable(QString(lang) + ": " + r->screenText()), 25000);
            QTRY_VERIFY_WITH_TIMEOUT(!r->running(), 5000);
            p->editor()->document()->setModified(false);
        }
    }

    void terminalWorks() {
        auto w = window();
        w->newNote("Python");
        Terminal* x = w->bottom()->newTerminal(dataDir->path());
        w->toggleBottom();
        QVERIFY(x->running());
        QTRY_VERIFY2_WITH_TIMEOUT(x->screenText().contains("PS "), qPrintable(x->screenText()), 15000);
        QTest::keyClicks(x, "echo ('a' * 5)");
        QTest::keyClick(x, Qt::Key_Return);
        QTRY_VERIFY2_WITH_TIMEOUT(x->screenText().contains("aaaaa"), qPrintable(x->screenText()), 8000);
        QTest::keyClicks(x, "exit");
        QTest::keyClick(x, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(w->bottom()->terminals().isEmpty() || !x->running(), 8000);
    }

    void searchesAllFiles() {
        QDir(dataDir->path()).mkpath("proj/src");
        QDir(dataDir->path()).mkpath("proj/node_modules/x");
        QString err;
        for (auto& [f, s] : std::initializer_list<std::pair<const char*, const char*>>{
                 {"proj/a.py", "needle = 1\nprint(needle)\n"}, {"proj/src/b.js", "// Needle here\r\nlet x;\r\n"}, {"proj/c.txt", "nothing"}, {"proj/node_modules/x/i.js", "needle"}, {"proj/bin.dat", "ne\0edle"}})
            QVERIFY(textio::writeFile(dataDir->filePath(f), s, &err));
        auto w = window();
        w->openFolder(dataDir->filePath("proj"));
        w->openFiles({dataDir->filePath("proj/a.py")});
        SearchPanel* s = w->searchPanel();
        w->showSide("search");
        auto* field = s->findChildren<QLineEdit*>().value(0);
        field->setText("needle");
        QTRY_VERIFY(!s->busy() && s->results() == 3);
        QTest::qWait(300);
        QCOMPARE(s->results(), 3);
        // quick open knows the folder
        w->openPalette("");
        QTest::qWait(40);
        auto* pf = w->palettePopup()->findChild<QLineEdit*>();
        pf->setText("bjs");
        QCOMPARE(w->palettePopup()->titleAt(0), QString("b.js"));
        QTest::keyClick(pf, Qt::Key_Return);
        QTRY_COMPARE(w->currentPage()->title(), QString("b.js"));
        QCOMPARE(note(*w)->editor()->language().name, QString("JavaScript"));
        Location l;
        l.path = dataDir->filePath("proj/a.py");
        l.line = 1;
        l.col = 6;
        l.endLine = 1;
        l.endCol = 12;
        w->openLocation(l);
        QCOMPARE(note(*w)->editor()->textCursor().selectedText(), QString("needle"));
        // a rename from a language server: open files and others
        auto edit = [](int line, int a, int b, const QString& s) {
            auto pos = [](int l, int c) { return QJsonObject{{"line", l}, {"character", c}}; };
            return QJsonObject{{"range", QJsonObject{{"start", pos(line, a)}, {"end", pos(line, b)}}}, {"newText", s}};
        };
        QJsonObject ch;
        ch[lsp::toUri(dataDir->filePath("proj/a.py"))] = QJsonArray{edit(0, 0, 6, "pin"), edit(1, 6, 12, "pin")};
        ch[lsp::toUri(dataDir->filePath("proj/c.txt"))] = QJsonArray{edit(0, 0, 7, "some")};
        w->applyWorkspaceEdit({{"changes", ch}});
        QCOMPARE(note(*w)->editor()->toPlainText(), QString("pin = 1\nprint(pin)\n"));
        QByteArray raw;
        QVERIFY(textio::readFile(dataDir->filePath("proj/c.txt"), &raw, &err));
        QCOMPARE(raw, QByteArray("some"));
        note(*w)->editor()->undo();
        QCOMPARE(note(*w)->editor()->toPlainText(), QString("needle = 1\nprint(needle)\n"));
    }

    void commandPalette() {
        auto w = window();
        w->openPalette(">");
        QTest::qWait(40);
        auto* f = w->palettePopup()->findChild<QLineEdit*>();
        QVERIFY(w->palettePopup()->shownCount() > 30);
        f->setText(">always on");
        QCOMPARE(w->palettePopup()->titleAt(0), QString("Always on top"));
        QTest::keyClick(f, Qt::Key_Return);
        QTRY_VERIFY(w->onTop());
        w->setOnTop(false);
        TextPage* p = w->newNote("Python");
        p->editor()->setPlainText("class A:\n    def go(self):\n        pass\n\ndef stop():\n    pass\n");
        QTRY_VERIFY(p->symbols().size() >= 3);
        w->openPalette("@");
        QTest::qWait(40);
        f->setText("@sto");
        QCOMPARE(w->palettePopup()->titleAt(0), QString("stop"));
        QTest::keyClick(f, Qt::Key_Return);
        QTRY_COMPARE(p->editor()->textCursor().blockNumber(), 4);
        w->openPalette(":2");
        QTest::keyClick(f, Qt::Key_Return);
        QTRY_COMPARE(p->editor()->textCursor().blockNumber(), 1);
        w->pickLanguage();
        QTest::qWait(40);
        f->setText("rust");
        QCOMPARE(w->palettePopup()->titleAt(0), QString("Rust"));
        QTest::keyClick(f, Qt::Key_Return);
        QTRY_COMPARE(p->editor()->language().name, QString("Rust"));
        p->editor()->document()->setModified(false);
    }

    void sourceControl() {
        if (tools::find("git").isEmpty()) QSKIP("no git here");
        const QString dir = dataDir->filePath("repo");
        QDir().mkpath(dir);
        auto git = [&](QStringList a) {
            QProcess p;
            p.setWorkingDirectory(dir);
            p.start(tools::find("git"), QStringList{"-c", "user.name=T", "-c", "user.email=t@example.invalid"} + a);
            p.waitForFinished(15000);
            return p.exitCode() == 0;
        };
        QString err;
        QVERIFY(git({"init", "-b", "main"}));
        QVERIFY(textio::writeFile(dir + "/a.py", "one\ntwo\nthree\n", &err));
        QVERIFY(git({"add", "."}));
        QVERIFY(git({"commit", "-m", "x"}));
        QVERIFY(textio::writeFile(dir + "/a.py", "one\n2\nthree\nfour\n", &err));
        QVERIFY(textio::writeFile(dir + "/new.js", "let a;\n", &err));
        Git g;
        g.setFolder(dir);
        QTRY_COMPARE_WITH_TIMEOUT(g.branch(), QString("main"), 8000);
        QTRY_COMPARE_WITH_TIMEOUT(g.changes().size(), 2, 8000);
        QCOMPARE(g.statusOf(dir + "/a.py"), 'M');
        QMap<int, char> lines;
        bool got = false;
        g.lineChanges(dir + "/a.py", [&](const QMap<int, char>& m) {
            lines = m;
            got = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(got, 8000);
        QCOMPARE(lines.value(1), 'm');
        QCOMPARE(lines.value(3), 'a');
        QVERIFY(!lines.contains(0));
        // in the window: the branch in the status bar, the panel with the changes
        auto w = window();
        w->openFolder(dir);
        w->openFiles({dir + "/a.py"});
        w->showSide("git");
        QTest::qWait(1200);
        shot(w.get(), "git");
    }

    void languageServer() {
        // only where one is installed; the tests are run with one on PATH
        const auto s = tools::serverFor("Python");
        if (s.program.isEmpty()) QSKIP("no Python language server here");
        const QString f = dataDir->filePath("m.py");
        QString err;
        QVERIFY(textio::writeFile(f, "import math\n\n\ndef area(radius):\n    return math.pi * radius ** 2\n\n\nprint(area(2))\nprint(undefined_name)\n", &err));
        auto w = window();
        w->openFiles({f});
        TextPage* p = note(*w);
        Editor* e = p->editor();
        QVERIFY(p->service());
        QTRY_VERIFY2_WITH_TIMEOUT(p->service()->server() && p->service()->server()->ready(), qPrintable(p->service()->status()), 25000);
        qInfo("server: %s", qPrintable(p->service()->server()->name()));
        QTRY_VERIFY_WITH_TIMEOUT(!e->diagnostics().isEmpty(), 25000);
        bool found = false;
        for (auto& d : e->diagnostics()) found = found || (d.line == 8 && d.message.contains("undefined_name"));
        QVERIFY(found);
        QVERIFY(w->bottom()->errors() + w->bottom()->warnings() > 0);
        p->service()->definition(7, 7);
        QTRY_COMPARE_WITH_TIMEOUT(e->textCursor().blockNumber(), 3, 10000);
        bool sym = false;
        p->service()->requestSymbols([&](const QVector<Symbol>& v) {
            for (auto& x : v) sym = sym || x.name == "area";
        });
        QTRY_VERIFY_WITH_TIMEOUT(sym, 10000);
        e->goTo(8);
        e->moveCursor(QTextCursor::End);
        // suggestions go away when another program comes to the front
        w->activateWindow();
        if (!QTest::qWaitForWindowActive(w.get(), 2000)) QSKIP("another program is in front");
        e->setFocus();
        QTest::keyClicks(e, "math.sq");
        auto* pop = e->findChild<CompletionPopup*>();
        if (!pop) pop = w->findChild<CompletionPopup*>();
        QTRY_VERIFY_WITH_TIMEOUT(pop->isVisible() || !w->isActiveWindow(), 8000);
        QTest::qWait(1500);
        if (!w->isActiveWindow()) QSKIP("another program came to the front");
        shot(w.get(), "lsp");
        QTest::keyClick(e, Qt::Key_Return);
        QVERIFY2(e->textCursor().block().text().startsWith("math.sqrt"), qPrintable(e->textCursor().block().text()));
        e->document()->setModified(false);
    }

    void languageServerCpp() {
        if (tools::serverFor("C++").program.isEmpty()) QSKIP("no clangd here");
        const QString f = dataDir->filePath("m.cpp");
        QString err;
        QVERIFY(textio::writeFile(f, "int twice(int x) { return 2 * x; }\n\nint main() {\n    int y = twice(4)\n    return y;\n}\n", &err));
        auto w = window();
        w->openFiles({f});
        Editor* e = note(*w)->editor();
        QTRY_VERIFY_WITH_TIMEOUT(note(*w)->service()->server() && note(*w)->service()->server()->ready(), 25000);
        qInfo("server: %s", qPrintable(note(*w)->service()->server()->name()));
        QTRY_VERIFY_WITH_TIMEOUT(!e->diagnostics().isEmpty(), 25000);  // the missing semicolon
        QVERIFY(e->diagnostics().first().message.contains("';'"));
        e->goTo(3, 20);
        QTest::keyClicks(e, ";");
        QTRY_VERIFY_WITH_TIMEOUT(e->diagnostics().isEmpty(), 10000);
        note(*w)->service()->rename(0, 5, "doubled");
        QTRY_VERIFY_WITH_TIMEOUT(e->toPlainText().contains("int y = doubled(4);"), 10000);
        QVERIFY(e->toPlainText().startsWith("int doubled(int x)"));
        e->document()->setModified(false);
    }

    void builtInChecks() {
        auto w = window();
        TextPage* p = w->newNote("JSON");
        p->editor()->setPlainText("{\n  \"a\": 1,\n  \"b\": oops\n}");
        QTRY_VERIFY_WITH_TIMEOUT(!p->editor()->diagnostics().isEmpty(), 4000);
        QCOMPARE(p->editor()->diagnostics().first().line, 2);
        p->editor()->setPlainText("{\"a\": 1}");
        QTRY_VERIFY_WITH_TIMEOUT(p->editor()->diagnostics().isEmpty(), 4000);
        p->editor()->document()->setModified(false);
        TextPage* x = w->newNote("XML");
        x->editor()->setPlainText("<a><b></a>");
        QTRY_VERIFY_WITH_TIMEOUT(!x->editor()->diagnostics().isEmpty(), 4000);
        x->editor()->document()->setModified(false);
    }

    void bigFilesStayQuick() {
        QString text;
        for (int i = 0; i < 60000; ++i) text += QString("def function_%1(a, b):\n    return a + b * %1  # note\n").arg(i);
        const QString f = dataDir->filePath("big.py");
        QString err;
        QVERIFY(textio::writeFile(f, text.toUtf8(), &err));
        auto w = window();
        QElapsedTimer t;
        t.start();
        w->openFiles({f});
        QTest::qWait(1);
        const auto open = t.restart();
        Editor* e = note(*w)->editor();
        e->setFocus();
        double worst = 0;
        for (int i = 0; i < 30; ++i) {
            t.restart();
            QTest::keyClicks(e, "x");
            worst = qMax(worst, t.nsecsElapsed() / 1e6);
        }
        t.restart();
        e->goTo(119000);
        QTest::qWait(1);
        qInfo("120000 lines of Python: open %lld ms, a key press at most %.1f ms, jump to the end %lld ms", open, worst, t.elapsed());
        e->document()->setModified(false);
        QVERIFY(open < 5000);
        QVERIFY(worst < 250);
    }

    void oldDataComesAlong() {
        // a session as version 1.0 wrote it: language ids instead of names
        startWith("tabs");
        QDir().mkpath(dataDir->filePath("session"));
        QString err;
        QVERIFY(textio::writeFile(dataDir->filePath("session/u1.txt"), "print(1)", &err));
        QVERIFY(textio::writeFile(dataDir->filePath("session/session.json"), R"({"tabs":[{"kind":"text","uid":"u1","name":"Code","buffer":"u1.txt","lang":"python","userLang":true,"current":true}]})", &err));
        auto w = window();
        QVERIFY(note(*w));
        QCOMPARE(note(*w)->editor()->toPlainText(), QString("print(1)"));
        QCOMPARE(note(*w)->editor()->language().name, QString("Python"));
        QCOMPARE(syntax::fromOldId("cpp"), QString("C++"));
        // a board from version 1.0
        Board b;
        b.addItem(b.active(), rect(0, 0, 20, 20, Qt::red));
        b.commit("x");
        QByteArray bytes = b.toBytes();
        Board c;
        QVERIFY2(c.fromBytes(bytes, &err), qPrintable(err));
        // version 1.0 wrote its own name into the file
        QCborValue v = QCborValue::fromCbor(bytes);
        QCborMap m = v.isTag() ? v.taggedValue().toMap() : v.toMap();
        for (const char* name : {"EG Notepad board", "EG Freepad board"}) {
            m[QLatin1String("app")] = QString::fromLatin1(name);
            QVERIFY2(c.fromBytes(QCborValue(m).toCbor(), &err), qPrintable(err));
            QCOMPARE(c.itemCount(), 1);
            // and had another file type
            const QString old = dataDir->filePath("old.egboard");
            QVERIFY(textio::writeFile(old, QCborValue(m).toCbor(), &err));
        }
        w->openFiles({dataDir->filePath("old.egboard")});
        auto* page = qobject_cast<BoardPage*>(w->currentPage());
        QVERIFY(page);
        QCOMPARE(page->board()->itemCount(), 1);
        QCOMPARE(page->defaultSuffix(), QString("freepad"));
    }

    void hasOneName() {
        // the app is called Freepad, and nothing else, wherever somebody can read it
        auto w = window();
        w->newNote("Python");
        w->newBoard();
        w->showStart();
        SettingsDialog d(w.get());
        QStringList seen;
        auto look = [&](const QString& s) {
            static const QRegularExpression old("\\bEG\\b|EGFreepad|EG ?Notepad|egboard");
            if (old.match(s).hasMatch()) seen << s;
        };
        auto widgets = w->findChildren<QWidget*>() + d.findChildren<QWidget*>();
        widgets << w.get() << &d;
        for (auto* x : widgets) {
            look(x->windowTitle());
            look(x->toolTip());
            look(x->accessibleName());
            if (auto* l = qobject_cast<QLabel*>(x)) look(l->text());
            if (auto* b = qobject_cast<QAbstractButton*>(x)) look(b->text());
            if (auto* e = qobject_cast<QLineEdit*>(x)) look(e->placeholderText());
        }
        for (auto* a : w->findChildren<QAction*>()) look(a->text());
        for (auto& t : theme::themes()) look(t.name);
        for (auto& a : theme::accents()) look(a.name);
        for (auto* p : w->pages()) look(p->saveFilter() + p->defaultSuffix());
        QVERIFY2(seen.isEmpty(), qPrintable(seen.join("; ")));
        QCOMPARE(w->windowTitle(), QString("Freepad"));
    }

    void titleBar() {
        auto w = window();
        for (auto* x : QApplication::topLevelWidgets()) QVERIFY2(x == w.get() || !x->isVisible(), x->metaObject()->className());  // nothing else pops up
        w->resize(900, 600);
        QTest::qWait(40);
        const HWND h = reinterpret_cast<HWND>(w->winId());
        // Windows' own frame is still there (for the shadow, snapping and corner fitting), its caption isn't
        QVERIFY(GetWindowLongW(h, GWL_STYLE) & WS_THICKFRAME);
        RECT wr, cr;
        GetWindowRect(h, &wr);
        GetClientRect(h, &cr);
        POINT o{0, 0};
        ClientToScreen(h, &o);
        QVERIFY2(o.y - wr.top <= 2, qPrintable(QString::number(o.y - wr.top)));
        QVERIFY(o.x - wr.left > 2);
        for (auto* c : w->findChildren<QWidget*>()) QVERIFY2(!c->internalWinId() || c->isWindow(), c->metaObject()->className());  // one native window
        // where it is pressed decides what Windows does
        auto hit = [&](QPoint local) {
            POINT n{qRound(local.x() * w->devicePixelRatioF()), qRound(local.y() * w->devicePixelRatioF())};
            ClientToScreen(h, &n);
            return int(SendMessageW(h, WM_NCHITTEST, 0, MAKELPARAM(n.x, n.y)));
        };
        QWidget* tb = w->titleBar();
        auto* tabs = w->findChild<QTabBar*>("tabs");
        const QPoint empty(tabs->mapTo(w.get(), QPoint(tabs->width(), 0)).x() + 120, tb->height() / 2);
        QCOMPARE(hit(empty), int(HTCAPTION));
        QCOMPARE(hit(tabs->mapTo(w.get(), tabs->tabRect(0).center())), int(HTCLIENT));
        QCOMPARE(hit(QPoint(w->width() / 2, 1)), int(HTTOP));
        QWidget* max = nullptr;
        for (auto* b : w->findChildren<QToolButton*>("caption"))
            if (b->x() > (max ? max->x() : -1)) max = b;
        QCOMPARE(hit(max->mapTo(w.get(), max->rect().center())), int(HTMAXBUTTON));
        QCOMPARE(hit(w->rect().center()), int(HTCLIENT));
        // maximised: nothing of the bar lies beyond the screen
        w->showMaximized();
        QTest::qWait(400);
        const winapi::Monitor m = winapi::monitorOf(w->winId());
        QVERIFY(tb->mapToGlobal(QPoint(0, 0)).y() >= m.work.top() / w->devicePixelRatioF() - 1);
        shot(w.get(), "maximised");
        w->showNormal();
        QTest::qWait(300);
    }

    void startPageAndSettings() {
        qputenv("FREEPAD_DATA", dataDir->path().toUtf8());
        QSettings(dataDir->filePath("settings.ini"), QSettings::IniFormat).setValue("startWith", "start");
        auto w = window();
        QCOMPARE(w->currentPage()->kind(), Page::Start);
        w->newNote();
        QCOMPARE(w->pages().size(), 1);  // it makes room
        trigger(*w, "Close tab");
        QTest::qWait(5);
        QCOMPARE(w->currentPage()->kind(), Page::Start);
        SettingsDialog d(w.get());
        d.show();
        for (const char* page : {"Appearance", "Notes", "Code", "Languages", "Whiteboard", "Window", "Keyboard", "About"}) {
            d.showPage(page);
            QTest::qWait(10);
            auto* s = d.findChild<QStackedWidget*>();
            QVERIFY(s->currentWidget() && s->currentWidget()->isVisible());
        }
    }

    // ------------------------------------------------------------ blending and layers
    void blendMath() {
        auto one = [](QColor below, QColor above, Blend m, double op = 1) {
            QImage d(1, 1, QImage::Format_ARGB32_Premultiplied), s = d;
            d.setPixelColor(0, 0, below);
            s.setPixelColor(0, 0, above);
            composite(d, {0, 0}, s, s.rect(), m, op);
            return d.pixelColor(0, 0);
        };
        auto isNear = [](QColor a, int r, int g, int b) {
            return qAbs(a.red() - r) <= 1 && qAbs(a.green() - g) <= 1 && qAbs(a.blue() - b) <= 1;
        };
        const QColor A(200, 100, 50), B(100, 200, 25);
        QVERIFY(isNear(one(A, B, Blend::Normal), 100, 200, 25));
        QVERIFY(isNear(one(A, B, Blend::Multiply), 78, 78, 5));
        QVERIFY(isNear(one(A, B, Blend::Screen), 222, 222, 70));
        QVERIFY(isNear(one(A, B, Blend::Darken), 100, 100, 25));
        QVERIFY(isNear(one(A, B, Blend::Lighten), 200, 200, 50));
        QVERIFY(isNear(one(A, B, Blend::Difference), 100, 100, 25));
        QVERIFY(isNear(one(A, B, Blend::LinearDodge), 255, 255, 75));
        QVERIFY(isNear(one(A, B, Blend::Subtract), 100, 0, 25));
        QVERIFY(isNear(one(A, B, Blend::Multiply, .5), 139, 89, 28));
        // grey has no hue to give, so Color keeps only the lightness of what is below
        const QColor grey = one(A, QColor(128, 128, 128), Blend::Color);
        QVERIFY(qAbs(grey.red() - grey.green()) <= 1 && qAbs(grey.green() - grey.blue()) <= 1);
        // onto nothing, every mode just draws
        QVERIFY(isNear(one(Qt::transparent, B, Blend::Multiply), 100, 200, 25));
        // big areas take the multi-threaded path; it must give the same
        QImage big(900, 700, QImage::Format_ARGB32_Premultiplied), src = big;
        big.fill(A);
        src.fill(B);
        composite(big, {0, 0}, src, src.rect(), Blend::Multiply, 1);
        QVERIFY(isNear(big.pixelColor(0, 0), 78, 78, 5));
        QVERIFY(isNear(big.pixelColor(899, 699), 78, 78, 5));
        QVERIFY(isNear(big.pixelColor(450, 350), 78, 78, 5));
        QCOMPARE(blendModes().size(), 28);
    }

    void layersCompose() {
        Board b;
        b.setBackground(QColor(200, 100, 50), 0);
        const int l1 = b.active();
        b.addItem(l1, rect(0, 0, 100, 100, QColor(100, 200, 25)));
        b.commit("x");
        b.edit(l1)->blend = Blend::Multiply;
        b.commit("x");
        auto at = [&](int x, int y) { return whole(b).pixelColor(x + 20, y + 20); };
        QCOMPARE(at(50, 50).red(), 78);
        b.edit(l1)->visible = false;
        b.commit("x");
        QCOMPARE(at(50, 50), QColor(200, 100, 50));
        b.edit(l1)->visible = true;
        b.edit(l1)->blend = Blend::Normal;
        b.edit(l1)->opacity = .5;
        b.commit("x");
        QCOMPARE(at(50, 50).red(), 150);
        // clipping: the upper layer shows only where the lower one has something
        b.edit(l1)->opacity = 1;
        const int l2 = b.addLayer();
        b.addItem(l2, rect(50, 50, 100, 100, QColor(0, 0, 255)));
        b.edit(l2)->clip = true;
        b.commit("x");
        QCOMPARE(at(75, 75), QColor(0, 0, 255));
        QCOMPARE(at(120, 120), QColor(200, 100, 50));
        b.edit(l2)->clip = false;
        b.commit("x");
        QCOMPARE(at(120, 120), QColor(0, 0, 255));
        // a group hides and fades everything in it
        b.setActive(l2);
        const int g = b.addGroup();
        QCOMPARE(b.parentOf(l2), g);
        b.edit(g)->opacity = .5;
        b.commit("x");
        QVERIFY(qAbs(at(120, 120).blue() - 152) <= 1);
        b.edit(g)->visible = false;
        b.commit("x");
        QCOMPARE(at(120, 120), QColor(200, 100, 50));
        QVERIFY(!b.isShown(l2));
        b.edit(g)->visible = true;
        b.edit(g)->locked = true;
        QVERIFY(b.isLocked(l2));
        QString why;
        b.setActive(l2);
        QCOMPARE(b.drawTarget(&why), 0);
        QVERIFY(why.contains("locked"));
    }

    void layerOrder() {
        Board b;
        const int a = b.active(), c = b.addLayer(), d = b.addLayer();
        auto order = [&] {
            QVector<int> v;
            for (auto& n : b.root()) v << n.id;
            return v;
        };
        QCOMPARE(order(), (QVector<int>{a, c, d}));
        b.moveNode(a, 0, 3);  // to the top
        QCOMPARE(order(), (QVector<int>{c, d, a}));
        b.moveNode(a, 0, 0);  // to the bottom
        QCOMPARE(order(), (QVector<int>{a, c, d}));
        b.shiftNode(a, 1);
        QCOMPARE(order(), (QVector<int>{c, a, d}));
        b.shiftNode(d, -1);
        QCOMPARE(order(), (QVector<int>{c, d, a}));
        b.setActive(d);
        const int g = b.addGroup();
        QCOMPARE(b.parentOf(d), g);
        b.moveNode(c, g, 1);
        QCOMPARE(b.parentOf(c), g);
        b.moveNode(g, g, 0);  // into itself: refused
        QCOMPARE(b.parentOf(g), 0);
        b.shiftNode(c, 1);  // at the top of the group: out of it
        QCOMPARE(b.parentOf(c), 0);
        b.ungroup(g);
        QVERIFY(!b.node(g));
        QCOMPARE(b.parentOf(d), 0);
        for (int i = 0; i < 8; ++i) b.undo();
        QCOMPARE(b.root().size() > 0, true);
        while (b.canUndo()) b.undo();
        QCOMPARE(order(), (QVector<int>{a}));
        while (b.canRedo()) b.redo();
        QVERIFY(!b.node(g));
        for (int id : {a, c, d}) b.removeNode(id);
        QCOMPARE(b.layerCount(), 1);  // there is always one
    }

    void mergeKeepsTheLook() {
        Board b;
        b.setBackground(QColor("#335577"), 0);
        const int l1 = b.active();
        b.addItem(l1, rect(0, 0, 120, 120, QColor(230, 120, 40)));
        b.commit("x");
        const int l2 = b.addLayer();
        b.addItem(l2, rect(40, 40, 60, 60, QColor(20, 200, 120)));
        b.commit("x");
        QImage before = whole(b);
        QString why;
        QVERIFY(b.mergeDown(l2, &why));
        QCOMPARE(b.layerCount(), 1);
        QCOMPARE(b.itemCount(), 2);  // still separate, editable objects
        QVERIFY(diff(before, whole(b)) <= 1);
        // with a blend mode and opacity it becomes a picture that looks the same
        b.undo();
        b.edit(l2)->blend = Blend::Multiply;
        b.edit(l2)->opacity = .7;
        b.commit("x");
        before = whole(b);
        QVERIFY(b.mergeDown(l2, &why));
        QCOMPARE(b.itemCount(), 1);
        // inside the shapes; the resampled edge pixels may differ
        const QImage after = whole(b);
        for (QPoint p : {QPoint(30, 30), QPoint(90, 90), QPoint(200, 200), QPoint(75, 100)})
            QVERIFY2(qAbs(qRed(before.pixel(p)) - qRed(after.pixel(p))) <= 2 && qAbs(qBlue(before.pixel(p)) - qBlue(after.pixel(p))) <= 2,
                     qPrintable(QString("%1,%2").arg(p.x()).arg(p.y())));
        b.flatten();
        QCOMPARE(b.layerCount(), 1);
    }

    void pressureStrokesHaveNoHoles() {
        Board b;
        b.setBackground(Qt::black, 0);
        QPolygonF pts;
        QVector<float> pr;
        for (int i = 0; i <= 60; ++i) {
            pts << QPointF(20 + i * 4, 100 + 40 * std::sin(i / 6.0));
            pr << float(.1 + .9 * std::pow(std::sin(i / 60.0 * M_PI), 2));
        }
        b.addItem(b.active(), StrokeItem::make(pts, pr, Qt::white, 24));
        b.commit("x");
        const QImage img = whole(b);
        for (int i = 1; i < 60; ++i) {  // the middle of the line is solid everywhere
            const QPointF at = (pts[i] * 2 + pts[i - 1] + pts[i + 1]) / 4 + QPointF(20, 20);
            QVERIFY2(qRed(img.pixel(at.toPoint())) > 110, qPrintable(QString("hole at point %1").arg(i)));
        }
    }

    void boardFileRoundTrip() {
        Board b;
        b.setBackground(QColor("#fbf7ee"), 2);
        auto s = StrokeItem::make({{10, 10}, {60, 40}, {120, 20}}, {.2f, 1.f, .5f}, INK, 9);
        s->opacity = .8;
        s->addErase({{50, 0}, {50, 60}}, 8);
        b.addItem(b.active(), s);
        const int g = b.addGroup();
        Q_UNUSED(g);
        const int l = b.addLayer("Näme 🙂");
        b.edit(l)->blend = Blend::SoftLight;
        b.edit(l)->opacity = .6;
        b.edit(l)->clip = true;
        auto t = std::make_shared<TextItem>();
        auto d = t->copyDoc();
        d->setPlainText("Hello\nworld");
        t->setDoc(d);
        t->rot = 12;
        t->layout();
        t->c = QPointF(150, 120);
        b.addItem(l, t);
        auto arrow = std::make_shared<ShapeItem>();
        arrow->type = ShapeItem::Arrow;
        arrow->stroke = Qt::red;
        arrow->setEnds({20, 200}, {180, 180});
        b.addItem(l, arrow);
        auto im = std::make_shared<ImageItem>();
        im->img = QImage(8, 8, QImage::Format_ARGB32_Premultiplied);
        im->img.fill(QColor(0, 128, 255, 128));
        im->c = QPointF(250, 50);
        im->w = im->h = 60;
        b.addItem(l, im);
        b.commit("x");
        Board c;
        QString err;
        QVERIFY2(c.fromBytes(b.toBytes(), &err), qPrintable(err));
        QCOMPARE(c.itemCount(), 4);
        QCOMPARE(c.layerCount(), b.layerCount());
        QCOMPARE(c.node(c.active())->name, QString("Näme 🙂"));
        QCOMPARE(c.node(c.active())->blend, Blend::SoftLight);
        QCOMPARE(c.state().grid, 2);
        QVERIFY(diff(whole(b), whole(c)) <= 3);
        QVERIFY(!c.isModified());
        QVERIFY(!c.fromBytes("garbage", &err));
        QVERIFY(!c.fromBytes(b.toBytes().left(200), &err));
        QCOMPARE(c.itemCount(), 4);  // a bad file leaves the board alone
    }

    // ------------------------------------------------------------ whiteboard, by hand
    void drawEraseUndo() {
        auto w = window();
        BoardPage* p = w->newBoard();
        QTest::qWait(80);
        Canvas* c = p->canvas();
        c->setTool(Tool::Pen);
        Canvas::opt.penSize = 10;
        drag(c, {{60, 200}, {300, 200}});
        QCOMPARE(p->board()->itemCount(), 1);
        const QPoint mid = (QPointF(180, 200) * c->devicePixelRatioF()).toPoint();
        QCOMPARE(c->grabVisible().pixelColor(mid), INK);
        // pixel eraser: a hole, the rest stays
        c->setTool(Tool::Eraser);
        Canvas::opt.eraserSize = 30;
        drag(c, {{180, 150}, {180, 250}});
        QCOMPARE(p->board()->itemCount(), 1);
        QVERIFY(c->grabVisible().pixelColor(mid) != INK);
        QCOMPARE(c->grabVisible().pixelColor((QPointF(100, 200) * c->devicePixelRatioF()).toPoint()), INK);
        p->undo();
        QCOMPARE(c->grabVisible().pixelColor(mid), INK);
        p->redo();
        // the hole moves along with the stroke
        c->setTool(Tool::Select);
        drag(c, {{100, 200}, {100, 260}});
        QCOMPARE(c->grabVisible().pixelColor((QPointF(100, 260) * c->devicePixelRatioF()).toPoint()), INK);
        QVERIFY(c->grabVisible().pixelColor((QPointF(180, 260) * c->devicePixelRatioF()).toPoint()) != INK);
        // erasing all of it removes the object
        c->setTool(Tool::Eraser);
        Canvas::opt.eraserSize = 60;
        drag(c, {{30, 260}, {340, 260}});
        QCOMPARE(p->board()->itemCount(), 0);
        while (p->board()->canUndo()) p->undo();
        QCOMPARE(p->board()->itemCount(), 0);
        // whole objects
        c->setTool(Tool::Pen);
        drag(c, {{60, 200}, {300, 200}});
        drag(c, {{60, 300}, {300, 300}});
        Canvas::opt.eraseWhole = true;
        c->setTool(Tool::Eraser);
        drag(c, {{150, 180}, {150, 220}});
        QCOMPARE(p->board()->itemCount(), 1);
    }

    void textAnywhere() {
        auto w = window();
        BoardPage* p = w->newBoard();
        QTest::qWait(60);
        Canvas* c = p->canvas();
        c->setTool(Tool::Text);
        QTest::mouseClick(c, Qt::LeftButton, {}, {120, 90});
        QVERIFY(c->editingText());
        QTest::keyClicks(c, "Hello board V B E");  // tool letters are just letters now
        QTest::keyClick(c, Qt::Key_Return);
        QTest::keyClicks(c, "second");
        QTest::keyClick(c, Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClicks(c, "line two");
        QTest::keyClick(c, Qt::Key_Escape);
        QVERIFY(!c->editingText());
        QCOMPARE(p->board()->itemCount(), 1);
        const int id = p->board()->root()[0].items[0]->id;
        auto text = [&] { return std::static_pointer_cast<const TextItem>(p->board()->find(id).item); };
        QVERIFY(text()->doc()->toPlainText().startsWith("Hello board V B E"));
        QVERIFY(text()->doc()->toPlainText().contains("line two"));
        // near the click
        QVERIFY(QLineF(c->toWidget(text()->topLeft()), QPointF(120, 80)).length() < 40);
        // a second one, by double-clicking an empty spot
        QTest::mouseDClick(c, Qt::LeftButton, {}, {400, 350});
        QVERIFY(c->editingText());
        QTest::keyClicks(c, "B");
        QTest::keyClick(c, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(c, Qt::Key_B, Qt::ControlModifier);
        QTest::keyClick(c, Qt::Key_Escape);
        QCOMPARE(p->board()->itemCount(), 2);
        // an empty one leaves nothing behind
        c->setTool(Tool::Text);
        QTest::mouseClick(c, Qt::LeftButton, {}, {300, 250});
        QTest::keyClick(c, Qt::Key_Escape);
        QCOMPARE(p->board()->itemCount(), 2);
        // drag makes a box of that width
        c->setTool(Tool::Text);
        drag(c, {{420, 60}, {600, 120}});
        QVERIFY(c->editingText());
        QTest::keyClicks(c, "this text wraps inside the box it was given");
        QTest::keyClick(c, Qt::Key_Escape);
        QCOMPARE(p->board()->itemCount(), 3);
        const auto box = std::static_pointer_cast<const TextItem>(p->board()->root()[0].items.last());
        QVERIFY(qAbs(box->w - 180) < 4);
        QVERIFY(box->doc()->firstBlock().layout()->lineCount() > 1);
        // editing again
        c->setTool(Tool::Select);
        QTest::mouseDClick(c, Qt::LeftButton, {}, c->toWidget(box->c).toPoint());
        QVERIFY(c->editingText());
        QTest::keyClick(c, Qt::Key_End, Qt::ControlModifier);
        QTest::keyClicks(c, "!!");
        QTest::mouseClick(c, Qt::LeftButton, {}, {30, 400});
        QVERIFY(!c->editingText());
        QVERIFY(std::static_pointer_cast<const TextItem>(p->board()->root()[0].items.last())->doc()->toPlainText().endsWith("!!"));
        shot(w.get(), "text");
    }

    void selectMoveResizeRotate() {
        auto w = window();
        BoardPage* p = w->newBoard();
        QTest::qWait(60);
        Canvas* c = p->canvas();
        c->setView(1, QPointF(c->width() / 2.0, c->height() / 2.0));
        Canvas::opt.fill = QColor("#3d8bff");
        Canvas::opt.shape = ShapeItem::Rect;
        c->setTool(Tool::Shape);
        drag(c, {{100, 100}, {200, 160}});
        QCOMPARE(p->board()->itemCount(), 1);
        const int id = p->board()->root()[0].items[0]->id;
        auto it = [&] { return p->board()->find(id).item; };
        QVERIFY(qAbs(it()->w - 100) < 1 && qAbs(it()->h - 60) < 1);
        c->setTool(Tool::Select);
        drag(c, {{150, 130}, {250, 180}});
        QVERIFY(QLineF(it()->c, QPointF(250, 180)).length() < 2);
        // bottom right handle; the top left corner stays
        const QPointF tl = it()->outline()[0];
        const QPointF br = it()->outline()[2] + QPointF(5, 5);
        drag(c, {c->toWidget(br).toPoint(), c->toWidget(br + QPointF(50, 40)).toPoint()});
        QVERIFY2(qAbs(it()->w - 150) < 2 && qAbs(it()->h - 100) < 2, qPrintable(QString("%1 %2").arg(it()->w).arg(it()->h)));
        QVERIFY(QLineF(it()->outline()[0], tl).length() < 1);
        // rotate a quarter turn
        const QPointF top(it()->c.x(), it()->c.y() - it()->h / 2 - 29);
        drag(c, {c->toWidget(top).toPoint(), c->toWidget(it()->c + QPointF(150, 0)).toPoint()}, Qt::ShiftModifier);
        QCOMPARE(qRound(it()->rot), 90);
        // Alt-drag copies
        const QPoint at = c->toWidget(it()->c).toPoint();
        drag(c, {at, at + QPoint(150, 120)}, Qt::AltModifier);
        QCOMPARE(p->board()->itemCount(), 2);
        // marquee over both, delete, undo
        drag(c, {{5, 5}, {c->width() - 10, c->height() - 10}});
        QCOMPARE(c->selection().size(), 2);
        QTest::keyClick(c, Qt::Key_Delete);
        QCOMPARE(p->board()->itemCount(), 0);
        p->undo();
        QCOMPARE(p->board()->itemCount(), 2);
        // copy and paste
        c->selectAll();
        std::unique_ptr<QMimeData> copied(c->selectionMime());
        QVERIFY(copied && copied->hasImage());
        c->pasteMime(copied.get());
        QCOMPARE(p->board()->itemCount(), 4);
        c->reorder(-2);
        c->nudge({5, 0});
        c->duplicateSelection();
        QCOMPARE(p->board()->itemCount(), 6);
    }

    void pasteTextAndImage() {
        auto w = window();
        BoardPage* p = w->newBoard();
        QTest::qWait(40);
        QMimeData t;  // not the real clipboard: that is the user's
        t.setText("from elsewhere");
        p->canvas()->pasteMime(&t);
        QCOMPARE(p->board()->itemCount(), 1);
        QImage img(300, 200, QImage::Format_RGB32);
        img.fill(Qt::green);
        QMimeData m;
        m.setImageData(img);
        p->canvas()->pasteMime(&m);
        QCOMPARE(p->board()->itemCount(), 2);
        QCOMPARE(p->board()->root()[0].items.last()->kind(), Item::Image);
    }

    void incrementalEqualsFull() {
        // whatever is edited, the picture pieced together from dirty areas must equal one drawn from scratch
        auto w = window();
        BoardPage* p = w->newBoard();
        QTest::qWait(60);
        Canvas* c = p->canvas();
        Board* b = p->board();
        QRandomGenerator rnd(7);
        auto r = [&](int n) { return double(rnd.bounded(n)); };
        QVector<int> layers{b->active()};
        for (int step = 0; step < 160; ++step) {
            switch (rnd.bounded(9)) {
            case 0:
            case 1: {
                QPolygonF pts;
                for (int i = 0; i < 12; ++i) pts << QPointF(r(700), r(400));
                auto s = StrokeItem::make(pts, {}, QColor::fromHsv(rnd.bounded(360), 200, 230), 2 + r(12));
                s->opacity = .4 + r(60) / 100;
                b->addItem(layers[rnd.bounded(layers.size())], s);
                b->commit("d");
                break;
            }
            case 2:
                b->addItem(layers[rnd.bounded(layers.size())], rect(r(600), r(350), 20 + r(150), 20 + r(90), QColor::fromHsv(rnd.bounded(360), 180, 220, 180)));
                b->commit("d");
                break;
            case 3: {
                c->selectAll();
                const auto all = c->selectedItems();
                if (all.isEmpty()) break;
                auto it = all[rnd.bounded(all.size())]->clone();
                it->c += QPointF(r(60) - 30, r(60) - 30);
                it->rot += r(40);
                b->replace(it);
                b->commit("m");
                break;
            }
            case 4:
                if (layers.size() < 5) layers << b->addLayer();
                break;
            case 5: {
                Node* n = b->edit(layers[rnd.bounded(layers.size())]);
                n->blend = blendModes()[1 + rnd.bounded(27)].mode;
                n->opacity = .3 + r(70) / 100;
                b->commit("b");
                break;
            }
            case 6: {
                c->selectAll();
                const auto all = c->selectedItems();
                if (all.isEmpty()) break;
                auto it = all[rnd.bounded(all.size())]->clone();
                it->addErase({{r(700), r(400)}, {r(700), r(400)}}, 10 + r(30));
                b->replace(it);
                b->commit("e");
                break;
            }
            case 7:
                c->setView(c->zoom(), c->center() + QPointF(r(80) - 40, r(60) - 30));  // pan
                break;
            case 8:
                if (rnd.bounded(2)) p->undo();
                else if (b->canRedo()) p->redo();
                break;
            }
            for (int i = int(layers.size()) - 1; i >= 0; --i)
                if (!b->node(layers[i])) layers.removeAt(i);
            if (layers.isEmpty()) layers << b->active();
        }
        c->select({});
        const QImage pieced = c->grabVisible().copy();
        const QSize s = c->size();
        c->resize(s.width() - 1, s.height());  // forces a redraw from scratch
        c->resize(s);
        const int d = diff(pieced, c->grabVisible());
        QVERIFY2(d <= 4, qPrintable(QString("difference %1").arg(d)));
    }

    void layersPanelByMouse() {
        auto w = window();
        BoardPage* p = w->newBoard();
        QTest::qWait(60);
        Board* b = p->board();
        const int l1 = b->active();
        b->addItem(l1, rect(10, 10, 80, 60, Qt::red));
        b->commit("x");
        const int l2 = b->addLayer("Top");
        LayerList* list = p->layers()->list();
        QWidget* v = list->viewport();
        QCOMPARE(b->active(), l2);
        QTest::mouseClick(v, Qt::LeftButton, {}, {90, 42 + 20});
        QCOMPARE(b->active(), l1);
        QTest::mouseClick(v, Qt::LeftButton, {}, {14, 42 + 20});  // the eye
        QVERIFY(!b->node(l1)->visible);
        QTest::mouseClick(v, Qt::LeftButton, {}, {14, 42 + 20});
        QVERIFY(b->node(l1)->visible);
        QTest::mouseClick(v, Qt::LeftButton, {}, {v->width() - 14, 20});  // the lock
        QVERIFY(b->node(l2)->locked);
        // drag the bottom one above the top one
        QTest::mousePress(v, Qt::LeftButton, {}, {100, 42 + 21});
        for (int y = 60; y >= 3; y -= 4) {
            QMouseEvent e(QEvent::MouseMove, QPointF(100, y), v->mapToGlobal(QPointF(100, y)), Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(v, &e);
        }
        QTest::mouseRelease(v, Qt::LeftButton, {}, {100, 3});
        QCOMPARE(b->root().last().id, l1);
        // rename
        QTest::mouseDClick(v, Qt::LeftButton, {}, {110, 20});
        auto* ed = v->findChild<QLineEdit*>();
        QVERIFY(ed && ed->isVisible());
        ed->selectAll();
        QTest::keyClicks(ed, "Sketch B");
        QTest::keyClick(ed, Qt::Key_Return);
        QCOMPARE(b->node(l1)->name, QString("Sketch B"));
        // Alt-click an eye: only that layer
        QTest::mouseClick(v, Qt::LeftButton, Qt::AltModifier, {14, 20});
        QVERIFY(b->node(l1)->visible && !b->node(l2)->visible);
        QTest::mouseClick(v, Qt::LeftButton, Qt::AltModifier, {14, 20});
        QVERIFY(b->node(l2)->visible);
        // locked layers refuse drawing
        b->setActive(l2);
        p->canvas()->setTool(Tool::Pen);
        const int before = b->itemCount();
        drag(p->canvas(), {{50, 50}, {120, 90}});
        QCOMPARE(b->itemCount(), before);
    }

    // ------------------------------------------------------------ window
    void alwaysOnTop() {
        auto w = window();
        QVERIFY(!winapi::isTopmost(w->winId()));
        w->setOnTop(true);
        QVERIFY(winapi::isTopmost(w->winId()));
        for (int i = 0; i < 3; ++i) {
            w->showFullScreen();
            QTest::qWait(500);
            QVERIFY(winapi::isTopmost(w->winId()));
            w->showNormal();
            QTest::qWait(500);
            QVERIFY(winapi::isTopmost(w->winId()));
            w->showMaximized();
            QTest::qWait(500);
            QVERIFY(winapi::isTopmost(w->winId()));
            w->showNormal();
            QTest::qWait(100);
        }
        w->setOnTop(false);
        QVERIFY(!winapi::isTopmost(w->winId()));
    }

    void opacity() {
        auto w = window();
        w->setOpacityPercent(40);
        BYTE alpha = 0;
        DWORD flags = 0;
        QVERIFY(GetLayeredWindowAttributes(reinterpret_cast<HWND>(w->winId()), nullptr, &alpha, &flags));
        QVERIFY(qAbs(int(alpha) - 102) <= 1);
        w->setOpacityPercent(1);  // never invisible
        QCOMPARE(w->opacityPercent(), 10);
        w->setOpacityPercent(100);
        QVERIFY(qAbs(w->windowOpacity() - 1) < .01);
    }

    void cornersExact() {
        auto w = window();
        CornerDock* d = w->dock();
        const QRect start = winapi::visibleRect(w->winId());
        d->setGap(false);
        for (auto& m : winapi::monitors())
            for (auto& pre : CornerDock::presets()) {
                if (pre.key == "keep" || pre.key == "fit") continue;
                d->setSizeKey(pre.key);
                for (Corner c : {Corner::TopLeft, Corner::TopRight, Corner::BottomRight, Corner::BottomLeft}) {
                    d->dock(c, m);
                    QTest::qWait(5);
                    const QRect v = winapi::visibleRect(w->winId()), t = d->targetRect(c, m);
                    QVERIFY2(v == t, qPrintable(QString("%1 %2: %3,%4 %5x%6 instead of %7,%8 %9x%10").arg(pre.key).arg(int(c))
                        .arg(v.x()).arg(v.y()).arg(v.width()).arg(v.height()).arg(t.x()).arg(t.y()).arg(t.width()).arg(t.height())));
                    // flush with the two edges of that corner, taskbar excluded
                    const bool left = c == Corner::TopLeft || c == Corner::BottomLeft, top = c == Corner::TopLeft || c == Corner::TopRight;
                    QCOMPARE(left ? v.left() : v.right(), left ? m.work.left() : m.work.right());
                    QCOMPARE(top ? v.top() : v.bottom(), top ? m.work.top() : m.work.bottom());
                }
            }
        d->setGap(true);
        const QRect g = winapi::visibleRect(w->winId());
        QVERIFY(g.left() > winapi::monitorOf(w->winId()).work.left());
        d->undock();
        QTest::qWait(30);
        QCOMPARE(winapi::visibleRect(w->winId()), start);
    }

    void cornerMagnet() {
        auto w = window();
        CornerDock* d = w->dock();
        const HWND h = reinterpret_cast<HWND>(w->winId());
        w->resize(700, 480);  // on a small screen, its usual size may not leave room to be dragged
        QTest::qWait(30);
        const winapi::Monitor m = winapi::monitorOf(w->winId());
        // what Windows sends while the window is dragged by its title bar, ending close to the bottom right corner
        POINT old;
        GetCursorPos(&old);
        SendMessageW(h, WM_ENTERSIZEMOVE, 0, 0);
        const QRect full = winapi::windowRect(w->winId());
        const QRect to(QPoint(m.work.right() - full.width() - 4, m.work.bottom() - full.height() - 4), full.size());
        SetCursorPos(to.center().x(), to.top() + 12);
        RECT rc{to.left(), to.top(), to.left() + to.width(), to.top() + to.height()};
        SendMessageW(h, WM_MOVING, 0, reinterpret_cast<LPARAM>(&rc));
        SetWindowPos(h, nullptr, rc.left, rc.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(h, WM_EXITSIZEMOVE, 0, 0);
        SetCursorPos(old.x, old.y);
        QCOMPARE(d->corner(), Corner::BottomRight);
        QCOMPARE(winapi::visibleRect(w->winId()), d->targetRect(Corner::BottomRight, m));
        // resized by hand while docked: stays in its corner with the new size
        SendMessageW(h, WM_ENTERSIZEMOVE, 0, 0);
        const QRect v = winapi::windowRect(w->winId());
        SetWindowPos(h, nullptr, v.x() + 90, v.y() + 60, v.width() - 90, v.height() - 60, SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(h, WM_EXITSIZEMOVE, 0, 0);
        QCOMPARE(d->sizeKey(), QString("custom"));
        QCOMPARE(winapi::visibleRect(w->winId()).bottomRight(), d->targetRect(Corner::BottomRight, m).bottomRight());
        // dragged away: no longer docked
        SendMessageW(h, WM_ENTERSIZEMOVE, 0, 0);
        SetWindowPos(h, nullptr, m.work.left() + 300, m.work.top() + 250, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(h, WM_EXITSIZEMOVE, 0, 0);
        QCOMPARE(d->corner(), Corner::None);
    }

    void fitsTheSmallestCorner() {
        auto w = window();
        BoardPage* p = w->newBoard();
        QTest::qWait(40);
        p->board()->addItem(p->board()->active(), rect(0, 0, 90, 60, INK));
        p->board()->commit("x");
        w->resize(1100, 720);
        QTest::qWait(40);
        QVERIFY(!w->isCompact());
        shot(w.get(), "board-wide");
        w->dock()->setSizeKey("mini");
        w->dock()->dock(Corner::BottomRight);
        QTest::qWait(60);
        QVERIFY(w->isCompact());
        QVERIFY(p->canvas()->width() > 150 && p->canvas()->height() > 80);
        shot(w.get(), "board-mini");
        p->toggleLayers();
        QTest::qWait(30);
        QVERIFY(p->layers()->isVisible());
        QVERIFY(p->rect().contains(p->layers()->geometry()));
        shot(w.get(), "board-mini-layers");
        w->newNote()->editor()->setPlainText("small");
        QTest::qWait(30);
        shot(w.get(), "note-mini");
        QCOMPARE(winapi::visibleRect(w->winId()), w->dock()->targetRect(Corner::BottomRight, winapi::monitorOf(w->winId())));
        w->dock()->undock();
        QTest::qWait(60);
        QVERIFY(!w->isCompact());
        // fit to contents follows what is on the page
        w->dock()->setSizeKey("fit");
        w->dock()->dock(Corner::TopRight);
        QTest::qWait(30);
        const int small = w->height();
        note(*w)->editor()->setPlainText(QString("line\n").repeated(30));
        QTRY_VERIFY(w->height() > small);  // by itself
    }

    // ------------------------------------------------------------ session
    static QStringList buffers() {
        return QDir(dataDir->filePath("session")).entryList({"*.txt", "*.freepad", "*.locked"}, QDir::Files);
    }

    // the next time it begins with the start page, and nothing is lost
    void startsOnTheStartPage() {
        QString err;
        const QString plan = dataDir->filePath("Plan.md"), other = dataDir->filePath("other.txt");
        QVERIFY(textio::writeFile(plan, "the plan", &err) && textio::writeFile(other, "other", &err));
        startWith("start");
        {
            auto w = window({plan, other});
            note(*w)->editor()->selectAll();
            note(*w)->editor()->insertPlainText("other, changed");
            w->newNote()->editor()->insertPlainText("\n  unsaved   words\nmore");
            BoardPage* b = w->newBoard();
            QTest::qWait(40);
            b->canvas()->setTool(Tool::Pen);
            drag(b->canvas(), {{40, 40}, {200, 120}});
            QCOMPARE(w->pages().size(), 4);
            w->close();
        }
        QCOMPARE(buffers().size(), 3);
        // started and closed, with nothing done in between: it all waits on
        for (int i = 0; i < 3; ++i) {
            auto w = window();
            QCOMPARE(w->pages().size(), 1);
            QCOMPARE(w->currentPage()->kind(), Page::Start);
            QCOMPARE(AppCore::get()->waiting().size(), 4);
            const auto u = AppCore::get()->unsavedWaiting();
            QCOMPARE(u.size(), 3);
            QCOMPARE(u[0].title, QString("other.txt"));
            QCOMPARE(u[0].note, QString("changes not saved"));
            QCOMPARE(u[1].detail, QString("unsaved words"));
            QCOMPARE(u[1].note, QString("not saved yet"));
            QVERIFY(w->saveSession());
            QCOMPARE(buffers().size(), 3);
            w->close();
            QCOMPARE(buffers().size(), 3);
        }
        {  // one of them, from the start page
            auto w = window();
            auto rows = w->currentPage()->findChildren<QAbstractButton*>();
            QAbstractButton *one = nullptr, *all = nullptr;
            for (auto* b : rows) {
                if (b->isVisible() && b->accessibleName().startsWith("Untitled,")) one = b;
                if (b->isVisible() && b->accessibleName().startsWith("Bring back all 4")) all = b;
            }
            QVERIFY(one && all);
            shot(w.get(), "start_waiting");
            one->click();
            QTRY_COMPARE(w->currentPage()->kind(), Page::Text);
            QCOMPARE(note(*w)->editor()->toPlainText(), QString("\n  unsaved   words\nmore"));
            QVERIFY(note(*w)->isModified());
            QCOMPARE(w->pages().size(), 1);  // the start page made room
            QCOMPARE(AppCore::get()->waiting().size(), 3);
            // a new note isn't called like one that waits
            QCOMPARE(w->newNote()->title(), QString("Untitled 2"));
            w->closePage(w->currentPage());
            QCOMPARE(buffers().size(), 3);
            w->close();
        }
        QCOMPARE(buffers().size(), 3);
        {  // a file with changes that wait: those, and not what it was before
            auto w = window({other});
            QCOMPARE(w->pages().size(), 1);
            QCOMPARE(note(*w)->editor()->toPlainText(), QString("other, changed"));
            QVERIFY(note(*w)->isModified());
            QCOMPARE(note(*w)->path(), other);
            QVERIFY(w->savePage(note(*w)));
            QVERIFY(w->saveSession());
            QCOMPARE(buffers().size(), 2);
            // Plan.md was only open; something else was open since
            QCOMPARE(AppCore::get()->waiting().size(), 2);
            w->close();
        }
        {  // all of them
            auto w = window();
            QCOMPARE(w->currentPage()->kind(), Page::Start);
            QCOMPARE(AppCore::get()->waiting().size(), 3);
            trigger(*w, "Bring back the tabs from last time");
            QCOMPARE(w->pages().size(), 3);
            QVERIFY(AppCore::get()->waiting().isEmpty());
            int boards = 0, words = 0, files = 0;
            for (auto* p : w->pages()) {
                if (auto* b = qobject_cast<BoardPage*>(p); b && b->board()->itemCount() == 1 && b->isModified()) ++boards;
                if (auto* t = qobject_cast<TextPage*>(p)) {
                    if (t->editor()->toPlainText().contains("unsaved   words") && t->isModified()) ++words;
                    if (t->path() == other && !t->isModified()) ++files;
                }
            }
            QCOMPARE(boards, 1);
            QCOMPARE(words, 1);
            QCOMPARE(files, 1);
            QCOMPARE(buffers().size(), 2);
            w->close();
        }
        {  // with "Keep what isn't saved" switched off meanwhile, what waits is still there
            QSettings qs(dataDir->filePath("settings.ini"), QSettings::IniFormat);
            qs.setValue("restore", false);
            qs.sync();
            auto w = window();
            QCOMPARE(AppCore::get()->unsavedWaiting().size(), 2);
            w->close();
            QCOMPARE(buffers().size(), 2);
            qs.setValue("restore", true);
            qs.sync();
        }
        {  // a restart in the middle of something brings everything back by itself
            auto w = window({"--restore"});
            QCOMPARE(w->currentPage()->kind(), Page::Start);  // nothing was open, so it waits on
            QCOMPARE(AppCore::get()->waiting().size(), 3);
            w->bringBackAll();
            w->close();
        }
        {
            auto w = window({"--restore"});
            QCOMPARE(w->pages().size(), 3);
            QVERIFY(AppCore::get()->waiting().isEmpty());
            w->close();
        }
        startWith("tabs");
        {
            auto w = window();
            QCOMPARE(w->pages().size(), 3);
            QVERIFY(AppCore::get()->waiting().isEmpty());
            w->close();
        }
        startWith("note");
        {
            auto w = window();
            QCOMPARE(w->pages().size(), 1);
            QVERIFY(note(*w) && note(*w)->isBlank());
            QCOMPARE(AppCore::get()->waiting().size(), 3);
            w->close();
        }
        startWith("tabs");
        {  // "Last tabs" brings what waited, too
            auto w = window();
            QCOMPARE(w->pages().size(), 3);
            const auto all = w->pages();
            for (auto* p : all) {
                if (auto* t = qobject_cast<TextPage*>(p)) t->editor()->document()->setModified(false);
                if (auto* b = qobject_cast<BoardPage*>(p)) b->board()->setSaved();
            }
            for (auto* p : all) w->closePage(p);
            QCOMPARE(w->currentPage()->kind(), Page::Start);
            QCOMPARE(buffers().size(), 0);  // thrown away: gone
            w->close();
        }
        startWith("start");
        auto w = window();
        QCOMPARE(AppCore::get()->waiting().size(), 0);
        for (auto* b : w->currentPage()->findChildren<QAbstractButton*>()) QVERIFY(!b->isVisible() || !b->accessibleName().startsWith("Bring back"));
        // the tabs of several windows wait together; files that are gone don't
        auto tab = [](const QString& path) { return QJsonArray{QJsonObject{{"kind", "text"}, {"path", path}}}; };
        AppCore::get()->loadWaiting({{"tabs", tab(plan)}, {"more", QJsonArray{QJsonObject{{"tabs", tab(other)}}, QJsonObject{{"tabs", tab(dataDir->filePath("gone.txt"))}}}}});
        QCOMPARE(AppCore::get()->waitingNames(), QStringList({"Plan.md", "other.txt"}));
        // one of them open already, with changes: both stay
        w->openFiles({plan});
        note(*w)->editor()->insertPlainText("mine ");
        w->bringBackAll();
        QCOMPARE(w->pages().size(), 2);
        QCOMPARE(qobject_cast<TextPage*>(w->pages()[0])->editor()->toPlainText(), QString("mine the plan"));
        qobject_cast<TextPage*>(w->pages()[0])->editor()->document()->setModified(false);
        w->close();
        startWith("note");
    }

    // closed with the cross while it stays next to the clock: the start page the next time it is shown, with the tabs next to it
    void startPageFromTheTray() {
        startWith("start");
        auto w = window();
        w->newNote()->editor()->insertPlainText("words");
        AppCore* core = AppCore::get();
        core->setTray(true);
        core->setKeepsRunning(true);
        if (core->trayUsable()) {
            w->close();
            QVERIFY(!w->isVisible());
            QCOMPARE(w->currentPage()->kind(), Page::Start);
            QCOMPARE(w->pages().size(), 2);
            w->bringToFront();
            QCOMPARE(w->currentPage()->kind(), Page::Start);
        }
        core->setKeepsRunning(false);
        core->setTray(false);
        for (auto* p : w->pages())
            if (auto* t = qobject_cast<TextPage*>(p)) t->editor()->document()->setModified(false);
        w->close();
        startWith("note");
    }

    void sessionComesBack() {
        {
            auto w = window();
            note(*w)->editor()->insertPlainText("unsaved words");
            BoardPage* p = w->newBoard();
            QTest::qWait(40);
            p->canvas()->setTool(Tool::Pen);
            drag(p->canvas(), {{40, 40}, {200, 120}});
            p->board()->addLayer("Second");
            w->setOpacityPercent(80);
            w->setOnTop(true);
            w->close();
        }
        startWith("tabs");
        auto w = window();
        QCOMPARE(w->pages().size(), 2);
        auto* t = qobject_cast<TextPage*>(w->pages()[0]);
        auto* b = qobject_cast<BoardPage*>(w->pages()[1]);
        QVERIFY(t && b);
        QCOMPARE(t->editor()->toPlainText(), QString("unsaved words"));
        QVERIFY(t->isModified());
        QCOMPARE(b->board()->itemCount(), 1);
        QCOMPARE(b->board()->layerCount(), 2);
        QVERIFY(b->isModified());
        QCOMPARE(w->currentPage(), static_cast<Page*>(b));
        QCOMPARE(w->opacityPercent(), 80);
        QVERIFY(w->onTop() && winapi::isTopmost(w->winId()));
        w->setOpacityPercent(100);
    }

    void exportsPictures() {
        auto w = window();
        BoardPage* p = w->newBoard();
        QTest::qWait(20);
        p->board()->addItem(p->board()->active(), rect(0, 0, 100, 50, Qt::red));
        p->board()->commit("x");
        for (QString f : {"a.png", "b.jpg", "c.pdf"}) QCOMPARE(p->exportTo(dataDir->filePath(f), false), QString());
        QImage png(dataDir->filePath("a.png"));
        QCOMPARE(png.size(), QSize(284, 184));
        QCOMPARE(png.pixelColor(142, 92), QColor(Qt::red));
        QCOMPARE(png.pixelColor(2, 2), QColor("#17171a"));
        QCOMPARE(p->exportTo(dataDir->filePath("t.png"), true), QString());
        QCOMPARE(QImage(dataDir->filePath("t.png")).pixelColor(2, 2).alpha(), 0);
        QVERIFY(QFileInfo(dataDir->filePath("c.pdf")).size() > 500);
        QVERIFY(!p->exportTo(dataDir->filePath("no/such/folder/x.png"), false).isEmpty());
        // a picture opened as a file becomes a board
        w->openFiles({dataDir->filePath("a.png")});
        auto* b = qobject_cast<BoardPage*>(w->currentPage());
        QVERIFY(b && b != p);
        QCOMPARE(b->board()->itemCount(), 1);
    }

    void opensQuickly() {
        auto w = window();
        QElapsedTimer t;
        t.start();
        w->newBoard();
        QTest::qWait(1);
        qInfo("first whiteboard after %lld ms", t.restart());
        w->newBoard();
        QTest::qWait(1);
        qInfo("second after %lld ms", t.elapsed());
    }

    void tabsCloseCleanly() {
        auto w = window();
        for (int i = 0; i < 4; ++i) {
            w->newNote();
            w->newBoard();
            QTest::qWait(5);
        }
        QCOMPARE(w->pages().size(), 9);
        for (auto* pg : w->pages())
            if (auto* t = qobject_cast<TextPage*>(pg)) QVERIFY(!t->editor()->document()->isModified() && !t->editor()->document()->isUndoAvailable());
        auto* tabs = w->findChild<QTabBar*>("tabs");
        tabs->moveTab(0, 5);
        tabs->setCurrentIndex(3);
        QCOMPARE(w->currentPage(), w->pages()[3]);
        for (int i = 0; i < 9; ++i) {
            QVERIFY(!w->currentPage()->isModified());  // or a message box would come up
            trigger(*w, "Close tab");
            QTest::qWait(3);
        }
        QCOMPARE(w->pages().size(), 1);  // never without a tab
    }

    // ------------------------------------------------------------ what it looks like
    void screenshots() {
        if (!qEnvironmentVariableIsSet("FREEPAD_SHOTS")) QSKIP("set FREEPAD_SHOTS to a folder");
        auto w = window();
        w->resize(1240, 760);
        BoardPage* p = w->newBoard();
        QTest::qWait(60);
        Canvas* c = p->canvas();
        Board* b = p->board();
        auto text = [&](const QString& t, QPointF at, double size, const QColor& col, const QColor& fill = Qt::transparent, bool sticky = false, double side = 0, double rot = 0) {
            auto i = std::make_shared<TextItem>();
            i->size = size;
            i->color = col;
            i->fill = fill;
            i->sticky = sticky;
            if (side > 0) {
                i->boxW = side - 2 * i->margin();
                i->minH = sticky ? side * .8 : 0;
            }
            auto d = i->copyDoc();
            d->setHtml(t);
            TextItem::applyWidth(d.get(), i->boxW);
            i->setDoc(d);
            i->layout();
            i->setTopLeft(at);
            i->rot = rot;
            b->addItem(b->active(), i);
        };
        auto shape = [&](ShapeItem::Type t, QRectF r, const QColor& col, const QColor& fill = Qt::transparent, bool dash = false) {
            auto i = std::make_shared<ShapeItem>();
            i->type = t;
            i->stroke = col;
            i->fill = fill;
            i->dashed = dash;
            if (i->isLine()) i->setEnds(r.topLeft(), r.bottomRight());
            else {
                i->c = r.center();
                i->w = r.width();
                i->h = r.height();
            }
            b->addItem(b->active(), i);
        };
        auto wave = [&](QPointF at, double len, double amp, const QColor& col, double width, double op = 1, bool pressure = false) {
            QPolygonF pts;
            QVector<float> pr;
            for (int i = 0; i <= 60; ++i) {
                pts << at + QPointF(len * i / 60, amp * std::sin(i / 6.0));
                pr << float(.15 + .85 * std::pow(std::sin(i / 60.0 * M_PI), 2));
            }
            auto st = StrokeItem::make(pts, pressure ? pr : QVector<float>(), col, width);
            st->opacity = op;
            b->addItem(b->active(), st);
        };
        b->edit(b->active())->name = "Sketch";
        shape(ShapeItem::RoundRect, {60, 110, 170, 90}, QColor("#ff7a3d"), QColor(255, 122, 61, 40));
        shape(ShapeItem::RoundRect, {340, 110, 170, 90}, QColor("#3d8bff"), QColor(61, 139, 255, 40));
        shape(ShapeItem::Diamond, {350, 280, 150, 110}, QColor("#7bd88f"), QColor(123, 216, 143, 36));
        shape(ShapeItem::Arrow, {240, 155, 92, 0}, QColor("#f4f4f6"));
        shape(ShapeItem::Arrow, {425, 208, 0, 66}, QColor("#f4f4f6"));
        shape(ShapeItem::Ellipse, {70, 285, 150, 100}, QColor("#b57bff"), Qt::transparent, true);
        wave({560, 130}, 250, 26, QColor("#ffe066"), 12, 1, true);
        b->addLayer("Text");
        text("<p style='font-size:30px; font-weight:700;'>Launch plan</p>", {56, 36}, 30, QColor("#f4f4f6"));
        text("Idea", {118, 138}, 24, QColor("#f4f4f6"));
        text("Prototype", {366, 138}, 24, QColor("#f4f4f6"));
        text("Ready?", {384, 318}, 22, QColor("#f4f4f6"));
        text("Type anywhere", {84, 318}, 19, QColor("#b57bff"));
        b->addLayer("Highlights");
        b->edit(b->active())->blend = Blend::Screen;
        wave({60, 72}, 190, 1, QColor("#ff7a3d"), 22, .45);
        b->commit("x");
        b->addLayer("Notes");
        text("<b>To do</b><br>• sketch the layout<br>• pick colours<br>• ask Sam", {560, 220}, 17, QColor("#1d1d20"), QColor("#ffd27a"), true, 170, -3);
        text("Rotated, resized,<br>re-ordered…", {660, 400}, 17, QColor("#1d1d20"), QColor("#9ad7ff"), true, 150, 5);
        const int notes = b->active();
        const int g = b->addGroup();
        b->edit(g)->name = "Stickies";
        b->edit(b->root()[0].id)->locked = true;
        b->edit(notes)->opacity = .92;
        b->setActive(notes);
        b->commit("x");
        c->setView(1, {410, 270});
        c->setTool(Tool::Select);
        c->select({b->node(notes)->items[0]->id});
        QTest::qWait(250);
        shot(w.get(), "board");
        c->setTool(Tool::Pen);
        QTest::qWait(60);
        shot(w.get(), "board-pen");
        c->setTool(Tool::Text);
        QTest::mouseClick(c, Qt::LeftButton, {}, {560, 480});
        QTest::keyClicks(c, "Writing here");
        QTest::keyClick(c, Qt::Key_A, Qt::ControlModifier);
        QTest::qWait(60);
        shot(w.get(), "board-text");
        c->finishText();
        c->setTool(Tool::Shape);
        QTest::qWait(60);
        shot(w.get(), "board-shape");
        c->setTool(Tool::Select);
        w->setTheme("light", "blue");
        QTest::qWait(200);
        shot(w.get(), "board-light");
        w->setTheme("dark", "orange");
        w->dock()->setSizeKey("small");
        w->dock()->dock(Corner::BottomRight);
        QTest::qWait(150);
        c->fitContent();
        QTest::qWait(150);
        shot(w.get(), "board-corner");
        for (auto* t : w->findChildren<QToolButton*>())
            if (t->toolTip().startsWith("Fitted to a corner") || t->toolTip().startsWith("Window opacity")) {
                t->click();
                QTest::qWait(120);
                if (QWidget* pop = QApplication::activePopupWidget()) {
                    shot(pop, t->toolTip().startsWith("Fitted") ? "popup-corner" : "popup-opacity");
                    pop->close();
                }
            }
        w->dock()->undock();
        w->resize(1240, 760);
        QTest::qWait(60);

        // a small project
        const QString pr = dataDir->filePath("weather");
        QDir().mkpath(pr + "/src");
        QDir().mkpath(pr + "/web");
        QString err;
        auto put = [&](const QString& f, const QString& t) { textio::writeFile(pr + "/" + f, t.toUtf8(), &err); };
        put("src/main.py", "import json\nimport sys\nfrom dataclasses import dataclass\n\nfrom forecast import fetch\n\n\n@dataclass\nclass Day:\n    \"\"\"One day of the forecast.\"\"\"\n    name: str\n    high: float\n    low: float\n\n    def mean(self) -> float:\n        return (self.high + self.low) / 2\n\n    def label(self) -> str:\n        # e.g. \"Mon  21.5°\"\n        return f\"{self.name:<5}{self.mean():.1f}°\"\n\n\ndef load(path: str) -> list[Day]:\n    with open(path, encoding=\"utf-8\") as f:\n        return [Day(**d) for d in json.load(f)]\n\n\ndef main(argv: list[str]) -> int:\n    days = load(argv[1]) if len(argv) > 1 else fetch(7)\n    if not days:\n        print(\"Nothing to show\", file=sys.stderr)\n        return 1\n    for day in days:\n        print(day.label())\n    return 0\n\n\nif __name__ == \"__main__\":\n    sys.exit(main(sys.argv))\n");
        put("src/forecast.py", "def fetch(n):\n    return []\n");
        put("web/index.html", "<!doctype html>\n<title>Weather</title>\n");
        put("web/app.ts", "export const days: string[] = [];\n");
        put("web/style.css", "body { margin: 0; }\n");
        put("README.md", "# Weather\n");
        put("Cargo.toml", "[package]\nname = \"weather\"\n");
        put("days.json", "[{\"name\": \"Mon\", \"high\": 24, \"low\": 19}]");
        w->openFolder(pr);
        w->openFiles({pr + "/README.md", pr + "/web/app.ts", pr + "/src/main.py"});
        QTest::qWait(700);
        Editor* ed = note(*w)->editor();
        ed->goTo(15, 20);
        QTest::qWait(900);
        shot(w.get(), "code");
        w->runCurrent();
        QTest::qWait(2500);
        shot(w.get(), "code-run");
        w->bottom()->showProblems();
        QVector<Diagnostic> dd(2);
        dd[0].line = 15;
        dd[0].col = 16;
        dd[0].endLine = 15;
        dd[0].endCol = 25;
        dd[0].message = "Name “high” is not defined";
        dd[0].source = "pyflakes";
        dd[1].severity = 2;
        dd[1].line = 1;
        dd[1].col = 7;
        dd[1].endLine = 1;
        dd[1].endCol = 10;
        dd[1].message = "“sys” is imported but unused";
        ed->setDiagnostics(dd);
        w->bottom()->setProblems(pr + "/src/main.py", dd);
        w->showSide("outline");
        QTest::qWait(200);
        shot(w.get(), "code-problems");
        w->toggleBottom();
        ed->setFocus();
        ed->goTo(34, 0);
        QTest::keyClick(ed, Qt::Key_Up);
        QTest::keyClick(ed, Qt::Key_End);
        QTest::keyClick(ed, Qt::Key_Return);
        QTest::keyClicks(ed, "da");
        QTest::qWait(500);
        shot(w.get(), "code-complete");
        for (auto* pop : QApplication::topLevelWidgets())
            if (qobject_cast<CompletionPopup*>(pop) && pop->isVisible()) shot(pop, "complete-popup");
        QTest::keyClick(ed, Qt::Key_Escape);
        ed->undo();
        ed->undo();
        w->showSide("search");
        w->searchPanel()->findChildren<QLineEdit*>().value(0)->setText("day");
        QTest::qWait(700);
        note(*w)->findBar()->open(true);
        note(*w)->findBar()->findChildren<QLineEdit*>()[0]->setText("self");
        QTest::qWait(200);
        shot(w.get(), "code-search");
        note(*w)->findBar()->closeBar();
        w->showSide("files");
        w->openPalette("");
        QTest::qWait(200);
        shot(w.get(), "palette");
        w->openPalette(">");
        QTest::qWait(200);
        shot(w.get(), "palette-commands");
        w->palettePopup()->hide();
        for (const char* th : {"light", "midnight", "graphite"}) {
            w->setTheme(th, QString(th) == "light" ? "orange" : "orange");
            QTest::qWait(250);
            shot(w.get(), QString("code-") + th);
        }
        w->setTheme("light", "orange");
        {
            SettingsDialog d(w.get(), "Appearance");
            d.show();
            QTest::qWait(200);
            shot(&d, "settings-light");
        }
        w->setTheme("dark", "orange");
        {
            SettingsDialog d(w.get());
            d.show();
            for (const char* page : {"Appearance", "Notes", "Code", "Languages", "Whiteboard", "Window", "Keyboard", "About"}) {
                d.showPage(page);
                QTest::qWait(200);
                shot(&d, QString("settings-") + page);
            }
        }
        TextPage* n = w->newNote();
        n->editor()->setPlainText("Shopping\n\n- milk\n- coffee beans\n- a present for Sam\n\nCall the bank on Monday. Ask about the fee and whether the card can be\nreplaced before the trip.\n");
        n->editor()->moveCursor(QTextCursor::End);
        QTest::qWait(200);
        shot(w.get(), "note");
        w->setTheme("light", "orange");
        QTest::qWait(200);
        shot(w.get(), "note-light");
        w->setTheme("dark", "orange");
        for (auto* m : w->findChildren<QMenu*>())
            if (m->actions().size() > 6 && (m->title() == "&File" || m->title() == "&Window" || m->title() == "&Code")) {
                m->popup(w->mapToGlobal(QPoint(40, 60)));
                QTest::qWait(150);
                shot(m, "menu-" + QString(m->title()).remove('&'));
                m->close();
            }
        w->showStart();
        QTest::qWait(200);
        shot(w.get(), "start");
        w->setTheme("light", "orange");
        QTest::qWait(200);
        shot(w.get(), "start-light");
        w->setTheme("dark", "orange");
        w->openFiles({pr + "/src/main.py"});
        w->dock()->setSizeKey("small");
        w->dock()->dock(Corner::BottomRight);
        QTest::qWait(200);
        shot(w.get(), "code-corner");
        w->showSide("files");
        QTest::qWait(150);
        shot(w.get(), "code-corner-files");
        w->showSide("");
        w->showStart();
        QTest::qWait(200);
        shot(w.get(), "start-corner");
        w->dock()->setSizeKey("mini");
        w->dock()->dock(Corner::BottomRight);
        w->openFiles({pr + "/src/main.py"});
        QTest::qWait(200);
        shot(w.get(), "code-mini");
        for (auto* pg : w->pages())
            if (auto* tp = qobject_cast<TextPage*>(pg)) tp->editor()->document()->setModified(false);
    }

    void speed() {
        auto w = window();
        BoardPage* p = w->newBoard();
        w->resize(1600, 900);
        QTest::qWait(60);
        Canvas* c = p->canvas();
        Board* b = p->board();
        QRandomGenerator rnd(3);
        for (int l = 0; l < 6; ++l) {
            for (int i = 0; i < 250; ++i) {
                QPolygonF pts;
                QPointF at(rnd.bounded(1500), rnd.bounded(850));
                for (int k = 0; k < 40; ++k) {
                    at += QPointF(rnd.bounded(20) - 10, rnd.bounded(20) - 10);
                    pts << at;
                }
                b->addItem(b->active(), StrokeItem::make(pts, {}, QColor::fromHsv(rnd.bounded(360), 200, 230), 4));
            }
            b->addLayer();
        }
        b->edit(b->root()[2].id)->blend = Blend::Overlay;
        b->commit("x");
        QElapsedTimer t;
        t.start();
        c->setZoom(c->zoom() * 1.1, {100, 100});
        QTest::qWait(1);
        if (t.elapsed() < 5) QTest::qWait(150);  // it waits for the wheel to rest
        t.restart();
        c->resize(c->width() - 1, c->height());
        const qint64 full = t.elapsed();
        const int before = b->itemCount();
        c->setTool(Tool::Pen);
        QTest::mousePress(c, Qt::LeftButton, {}, {100, 100});
        t.restart();
        const int n = 300;
        for (int i = 0; i < n; ++i) {
            const QPointF at(100 + i * 3, 300 + 200 * std::sin(i / 20.0));
            QMouseEvent e(QEvent::MouseMove, at, c->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(c, &e);
        }
        const double per = t.nsecsElapsed() / 1e6 / n;
        QTest::mouseRelease(c, Qt::LeftButton, {}, {900, 300});
        QCOMPARE(b->itemCount(), before + 1);
        QVERIFY(std::static_pointer_cast<const StrokeItem>(b->node(b->active())->items.last())->pts.size() > 200);
        t.restart();
        for (int i = 0; i < 20; ++i) c->setView(c->zoom(), c->center() + QPointF(10, 5));
        const double pan = t.nsecsElapsed() / 1e6 / 20;
        qInfo("1500 strokes on 7 layers: whole redraw %lld ms, drawing %.2f ms per move, panning %.1f ms per step", full, per, pan);
        QVERIFY(per < 8);
        QVERIFY(pan < 60);
        QVERIFY(full < 600);
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setWindowIcon(QIcon(QStringLiteral(FREEPAD_SOURCE_DIR "/assets/freepad.png")));
    motion::force(qEnvironmentVariableIsSet("FREEPAD_MOTION"));  // at once, unless a test is about it
    theme::apply(app);
    freshData();
    Tests t;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&t, argc, argv);
}

#include "tests.moc"
