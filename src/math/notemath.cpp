#include "notemath.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QLocale>
#include <QScrollBar>
#include <QTextBlock>
#include <QThreadPool>

#include "../access.h"
#include "../i18n.h"
#include "../ide/editor.h"
#include "mathcard.h"

static cas::Found findIn(const QString& line, const cas::Names& names, const cas::Options& o) {
    cas::Engine e;
    e.options = o;
    e.names = names;
    cas::Budget b(400'000);
    try {
        return cas::find(line, e);
    } catch (const cas::Stop&) {
    } catch (const cas::Error&) {
    }
    return {};
}

NoteMath::NoteMath(Editor* ed) : QObject(ed), ed_(ed), generation_(std::make_shared<std::atomic<int>>(0)) {
    timer_.setSingleShot(true);
    timer_.setInterval(90);
    connect(&timer_, &QTimer::timeout, this, &NoteMath::start);
    connect(ed->document(), &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        if ((removed || added) && wanted()) timer_.start();
    });
    connect(ed, &Editor::languageChanged, this, &NoteMath::refresh);
    connect(ed, &Editor::mathClicked, this, &NoteMath::openCard);
    ed->installEventFilter(this);
}

NoteMath::~NoteMath() { ++*generation_; }

cas::Options NoteMath::options() {
    cas::Options o;
    o.degrees = Editor::look.mathDegrees;
    o.digits = Editor::look.mathDigits;
    o.decimalComma = QLocale::system().decimalPoint() == ",";
    return o;
}

bool NoteMath::wanted() const { return ed_ && Editor::look.math > 0 && !ed_->codeMode() && !ed_->isReadOnly(); }

void NoteMath::refresh() {
    if (wanted()) {
        timer_.start();
        return;
    }
    ++*generation_;
    busy_ = pending_ = false;
    timer_.stop();
    answers_.clear();
    names_ = {};
    if (ed_) ed_->setMath({});
}

bool NoteMath::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::Show && pending_ && o == ed_) timer_.start();
    if (e->type() == QEvent::ReadOnlyChange) refresh();
    return QObject::eventFilter(o, e);
}

QStringList NoteMath::lines(const Editor* ed) {
    QStringList l;
    l.reserve(ed->blockCount());
    const bool markdown = ed->language().name.compare("Markdown", Qt::CaseInsensitive) == 0;
    QString fence;
    for (QTextBlock b = ed->document()->begin(); b.isValid(); b = b.next()) {
        QString s = b.text();
        if (markdown) {  // code says what it says
            const QString x = s.trimmed();
            if (fence.isEmpty() && (x.startsWith("```") || x.startsWith("~~~"))) {
                fence = x.left(3);
                s.clear();
            } else if (!fence.isEmpty()) {
                if (x.startsWith(fence)) fence.clear();
                s.clear();
            }
        }
        l << (s.size() > 400 ? QString() : s);
    }
    return l;
}

void NoteMath::start() {
    if (!wanted()) return refresh();
    if (ed_->document()->isEmpty()) {  // closed, or locked: nothing of it is kept
        ++*generation_;
        busy_ = pending_ = false;
        answers_.clear();
        names_ = {};
        return ed_->setMath({});
    }
    if (!ed_->isVisible()) {
        pending_ = true;
        return;
    }
    pending_ = false;
    if (ed_->document()->characterCount() > 3'000'000 || ed_->blockCount() > 60'000) {
        answers_.clear();
        ed_->setMath({});
        return;
    }
    const QStringList l = lines(ed_);
    const bool everything = Editor::look.math > 1 && l.size() <= 8000;
    const int g = ++*generation_;
    busy_ = true;
    QPointer<NoteMath> self(this);
    QThreadPool::globalInstance()->start([self, l, everything, g, gen = generation_, o = options()] {
        QElapsedTimer clock;
        clock.start();
        cas::Names names;
        const auto r = cas::answers(l, o, everything, [&] { return gen->load() != g; }, &names);
        if (gen->load() != g) return;
        const int took = int(clock.elapsed());
        QMetaObject::invokeMethod(qApp, [self, r, l, names, g, took, gen] {
            if (!self || gen->load() != g || !self->ed_) return;
            self->busy_ = false;
            self->names_ = names;
            self->timer_.setInterval(qBound(90, took, 1500));
            self->answers_.clear();
            QHash<int, Editor::MathMark> marks;
            for (auto& a : r) {
                self->answers_.insert(a.line, a);
                Editor::MathMark m;
                m.line = l[a.line];
                m.asks = a.found.asks;
                m.start = a.found.start;
                m.length = a.found.length;
                m.fill = m.asks ? cas::withCurrency(a.answer.fill, a.found, NoteMath::options()) : QString();
                QString s = a.shown;
                // what a name stands for, or what a term comes to
                if (!m.asks && (a.answer.kind == "value" || a.answer.kind == "convert") && !s.startsWith(QChar('=')) && !s.contains(QStringLiteral("≈"))) s = (a.answer.exact ? QStringLiteral("= ") : QStringLiteral("≈ ")) + s;
                m.text = s;
                marks.insert(a.line, m);
            }
            const int here = self->ed_->textCursor().blockNumber();
            const QString before = self->ed_->math().value(here).text;
            self->ed_->setMath(marks);
            if (self->ed_->hasFocus() && marks.contains(here) && marks[here].text != before) access::announce(tx("Answer: %1").arg(marks[here].text.left(200)), self->ed_);
            emit self->done();
        });
    });
}

// ---------------------------------------------------------------- the card
MathCard* NoteMath::card(const QString& problem, const cas::LineAnswer* known, int line, const QRect& anchor) {
    auto* c = new MathCard(ed_->window());
    MathCard::Ask a;
    a.problem = problem;
    a.options = options();
    if (known) {
        a.answer = known->answer;
        a.shown = known->shown;
        if (a.problem.isEmpty() && a.answer.problem) a.problem = cas::plain(a.answer.problem, a.options);
    }
    // names as they are at this place of the note
    a.names = [l = lines(ed_).mid(0, line), o = a.options] {
        cas::Names n;
        if (!l.isEmpty()) cas::answers(l, o, false, {}, &n);
        return n;
    };
    if (!ed_->isReadOnly()) {
        const bool asks = known && known->found.asks;
        const cas::Found f = known ? known->found : cas::Found();
        const QTextCursor selection = ed_->textCursor();
        const bool selected = !known && selection.hasSelection();
        a.insertText = tx("Write it down");
        a.insert = [ed = ed_, f, asks, line, selection, selected, o = a.options](const cas::Answer& r, const QString& p, bool changed) {
            if (!ed) return;
            const bool value = r.kind == "value" || r.kind == "convert" || r.kind == "list";
            QTextCursor c(ed->document());
            c.beginEditBlock();
            if (selected && !changed) {
                c.setPosition(selection.selectionEnd());
                const bool multi = ed->document()->findBlock(selection.selectionStart()) != ed->document()->findBlock(selection.selectionEnd());
                if (value && !multi) {
                    const bool has = selection.selectedText().trimmed().endsWith('=');
                    c.insertText((has ? " " : " = ") + r.fill);
                } else {
                    c.movePosition(QTextCursor::EndOfBlock);
                    c.insertText("\n" + r.text);
                }
            } else {
                const QTextBlock b = ed->document()->findBlockByNumber(qBound(0, line, ed->blockCount() - 1));
                c.setPosition(b.position() + b.length() - 1);
                const bool space = b.text().endsWith(' ');
                if (changed) c.insertText((b.text().isEmpty() ? "" : "\n") + (value ? p + " = " + r.fill : p + QStringLiteral("  →  ") + r.text));
                else if (asks) c.insertText((space ? "" : " ") + cas::withCurrency(r.fill, f, o));
                else if (value) c.insertText((space ? "= " : " = ") + cas::withCurrency(r.fill, f, o));
                else c.insertText("\n" + r.text);
            }
            c.endEditBlock();
            ed->setTextCursor(c);
            ed->ensureCursorVisible();
            ed->setFocus();
        };
    }
    c->open(a, anchor);
    return c;
}

MathCard* NoteMath::openCard(int line) {
    if (!ed_ || !ed_->math().contains(line)) return nullptr;
    const auto mark = ed_->math().value(line);
    const auto it = answers_.constFind(line);
    if (it == answers_.constEnd() || mark.line != ed_->document()->findBlockByNumber(line).text()) return nullptr;  // it is being worked out again
    const QRect r = ed_->mathRect(line).toAlignedRect();
    return card(it->found.problem, &*it, line, QRect(ed_->viewport()->mapToGlobal(r.topLeft()), r.size()));
}

MathCard* NoteMath::solve() {
    if (!ed_) return nullptr;
    const QTextCursor c = ed_->textCursor();
    const QRect at = ed_->cursorRect();
    const QRect anchor(ed_->viewport()->mapToGlobal(at.topLeft()), at.size());
    if (c.hasSelection()) {
        QString s = c.selectedText();
        s.replace(QChar::ParagraphSeparator, '\n').replace(QChar::LineSeparator, '\n');
        if (s.trimmed().isEmpty()) return nullptr;
        s = s.left(2000);
        // what is selected may be a line that says more than its problem
        if (!s.contains('\n'))
            if (const auto f = findIn(s, names_, options()); f.found && !f.total) s = f.problem;
        return card(s, nullptr, ed_->document()->findBlock(c.selectionStart()).blockNumber(), anchor);
    }
    const int line = c.blockNumber();
    if (auto* k = openCard(line)) return k;
    const QString s = c.block().text().trimmed();
    if (s.isEmpty()) return nullptr;
    const auto f = findIn(s, names_, options());
    return card(f.found && !f.total ? f.problem : s, nullptr, line, anchor);
}
