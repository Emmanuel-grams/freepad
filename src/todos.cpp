#include "todos.h"

#include <QCalendarWidget>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "appcore.h"
#include "history.h"
#include "i18n.h"
#include "ide/editor.h"
#include "ide/panels.h"
#include "mainwindow.h"
#include "notes.h"
#include "reminders.h"
#include "stickynote.h"
#include "textio.h"
#include "textpage.h"
#include "theme.h"
#include "widgets.h"

using theme::t;

namespace todos {
namespace {
const QRegularExpression& mark() {
    static const QRegularExpression re(R"(^(\s*(?:[-*+]|\d{1,9}[.)])\s+\[)([ xX])(\]\s+)(.*)$)");
    return re;
}
const QRegularExpression& date() {
    static const QRegularExpression re(R"((?:^|\s)(?:@|due:\s?|📅\s?)(\d{4}-\d{2}-\d{2})(?:[ T](\d{1,2}:\d{2}))?(?=\s|$))", QRegularExpression::UseUnicodePropertiesOption);
    return re;
}
}  // namespace

bool parse(const QString& line, Todo* t) {
    const auto m = mark().match(line);
    if (!m.hasMatch()) return false;
    t->raw = line;
    t->done = m.captured(2) != " ";
    QString s = m.captured(4);
    if (const auto d = date().match(s); d.hasMatch()) {
        const QDate day = QDate::fromString(d.captured(1), Qt::ISODate);
        const QTime time = QTime::fromString(d.captured(2), "H:mm");
        if (day.isValid()) {
            t->hasTime = time.isValid();
            t->due = QDateTime(day, t->hasTime ? time : QTime(0, 0));
            s.remove(d.capturedStart(), d.capturedLength());
        }
    }
    t->text = s.simplified();
    return !t->text.isEmpty();
}

QVector<Todo> in(const QString& text, const QString& path, const QString& note) {
    QVector<Todo> l;
    if (!text.contains('[')) return l;
    int n = 0;
    bool fence = false;
    for (const auto& s : QStringView(text).split('\n')) {
        Todo t;
        if (s.trimmed().startsWith(u"```")) fence = !fence;
        if (!fence && s.contains('[') && parse(s.toString(), &t)) {
            t.path = path;
            t.note = note;
            t.line = n;
            l << t;
        }
        ++n;
    }
    return l;
}

QString withDone(const QString& line, bool done) {
    const auto m = mark().match(line);
    if (!m.hasMatch()) return line;
    QString s = line;
    return s.replace(m.capturedStart(2), 1, done ? "x" : " ");
}

QString withDue(const QString& line, const QDateTime& due, bool time) {
    const auto m = mark().match(line);
    if (!m.hasMatch()) return line;
    QString s = m.captured(4);
    if (const auto d = date().match(s); d.hasMatch()) s.remove(d.capturedStart(), d.capturedLength());
    s = s.trimmed();
    if (due.isValid()) s += " @" + due.date().toString(Qt::ISODate) + (time ? due.time().toString(" HH:mm") : QString());
    return m.captured(1) + m.captured(2) + m.captured(3) + s;
}

QDateTime dayIn(QString* text, const QDate& today) {
    QHash<QString, int> words{{"today", 0}, {"tomorrow", 1}, {tx("today").toLower(), 0}, {tx("tomorrow").toLower(), 1}};
    const QLocale here, en(QLocale::English);
    for (int d = 1; d <= 7; ++d) {
        const int in = (d - today.dayOfWeek() + 7) % 7;
        for (auto& l : {here, en}) words.insert(l.dayName(d, QLocale::LongFormat).toLower(), in == 0 ? 7 : in);
    }
    static const QRegularExpression iso(R"((?:^|\s)@?(\d{4}-\d{2}-\d{2})(?:\s+(\d{1,2}:\d{2}))?\s*$)"), last(R"((?:^|\s)(\S+?)(?:\s+(\d{1,2}:\d{2}))?\s*$)");
    if (const auto m = iso.match(*text); m.hasMatch()) {
        const QDate d = QDate::fromString(m.captured(1), Qt::ISODate);
        if (d.isValid()) {
            text->truncate(m.capturedStart());
            return QDateTime(d, QTime::fromString(m.captured(2), "H:mm").isValid() ? QTime::fromString(m.captured(2), "H:mm") : QTime(0, 0));
        }
    }
    if (const auto m = last.match(*text); m.hasMatch() && words.contains(m.captured(1).toLower()) && m.capturedStart() > 0) {
        text->truncate(m.capturedStart());
        const QTime at = QTime::fromString(m.captured(2), "H:mm");
        return QDateTime(today.addDays(words[m.captured(1).toLower()]), at.isValid() ? at : QTime(0, 0));
    }
    return {};
}

QString dueText(const Todo& x, const QDate& today) {
    if (!x.due.isValid()) return {};
    const qint64 d = today.daysTo(x.due.date());
    const QString at = x.hasTime ? " " + QLocale().toString(x.due.time(), QLocale::ShortFormat) : QString();
    if (d == 0) return tx("today") + at;
    if (d == 1) return tx("tomorrow") + at;
    if (d == -1) return tx("yesterday");
    if (d < 0) return tx("%1 days late").arg(-d);
    if (d < 7) return QLocale().dayName(x.due.date().dayOfWeek(), QLocale::ShortFormat) + at;
    return QLocale().toString(x.due.date(), QLocale::ShortFormat);
}

bool change(const Todo& x, const QString& line, QString* err) {
    // where it is open
    TextPage* p = nullptr;
    if (x.path.startsWith("tab:")) {
        for (auto* w : AppCore::get()->windows())
            for (auto* q : w->pages())
                if (auto* y = qobject_cast<TextPage*>(q); y && !y->twinOf() && y->path().isEmpty() && y->title() == x.path.mid(4)) p = y;
        for (auto* s : AppCore::get()->stickies())
            if (s->page() && s->page()->path().isEmpty() && s->page()->untitledName() == x.path.mid(4)) p = s->page();
    } else {
        p = AppCore::get()->openText(x.path);
    }
    if (p) {
        if (p->isLocked()) return *err = tx("That note is locked."), false;
        const QTextBlock b = p->editor()->document()->findBlockByNumber(x.line);
        if (!b.isValid() || b.text() != x.raw) return *err = tx("The note was changed meanwhile."), false;
        const bool was = p->isModified();
        QTextCursor c(b);
        c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        c.insertText(line);
        if (!was && !p->path().isEmpty() && !p->changedOnDisk()) p->save(p->path(), err);
        return true;
    }
    if (x.path.startsWith("tab:")) return *err = tx("The note was changed meanwhile."), false;
    QByteArray data;
    if (!textio::readFile(x.path, &data, err)) return false;
    const auto d = textio::decode(data);
    QStringList l = d.text.split('\n');
    if (d.binary || x.line >= l.size() || l[x.line] != x.raw) return *err = tx("The note was changed meanwhile."), false;
    l[x.line] = line;
    history::keepOld(x.path);
    const QByteArray out = textio::encode(l.join('\n'), d.encoding, d.eol);
    if (!textio::writeFile(x.path, out, err)) return false;
    history::keep(x.path, out, true);
    return true;
}

bool addTo(const QString& file, const QString& line, QString* err) {
    if (TextPage* p = AppCore::get()->openText(file)) {
        const bool was = p->isModified();
        QTextCursor c(p->editor()->document());
        c.movePosition(QTextCursor::End);
        c.insertText((c.block().text().isEmpty() ? QString() : QStringLiteral("\n")) + line);
        return was || p->save(file, err);
    }
    QByteArray data;
    textio::Decoded d;
    if (QFileInfo::exists(file)) {
        if (!textio::readFile(file, &data, err)) return false;
        d = textio::decode(data);
        if (d.binary) return false;
        history::keepOld(file);
    } else {
        QDir().mkpath(QFileInfo(file).absolutePath());
    }
    QString s = d.text;
    if (!s.isEmpty() && !s.endsWith('\n')) s += '\n';
    return textio::writeFile(file, textio::encode(s + line + "\n", d.encoding, d.eol), err);
}
}  // namespace todos

// ---------------------------------------------------------------- the panel
namespace {
QIcon box(bool done, bool late) {
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(2);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(2, 2, 12, 12);
    if (done) {
        p.setPen(Qt::NoPen);
        p.setBrush(t().accent);
        p.drawRoundedRect(r, 3, 3);
        p.setPen(QPen(t().onAccent, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygonF({{4.8, 8.2}, {7, 10.4}, {11.2, 5.8}}));
    } else {
        p.setPen(QPen(late ? t().bad : t().text3, 1.3));
        p.drawRoundedRect(r, 3, 3);
    }
    return QIcon(pm);
}
}  // namespace

TodoPanel::TodoPanel(NoteIndex* index, QWidget* parent) : QWidget(parent), index_(index) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    auto* box = new QWidget;
    auto* bv = new QVBoxLayout(box);
    bv->setContentsMargins(10, 0, 10, 0);
    field_ = new QLineEdit;
    field_->setPlaceholderText(tx("Add: call Mum tomorrow"));
    field_->setAccessibleName(tx("Add a to-do"));
    field_->setMinimumHeight(30);
    bv->addWidget(field_);
    v->addWidget(box);
    stack_ = new QStackedWidget;
    tree_ = new QTreeWidget;
    tree_->setHeaderHidden(true);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setIndentation(10);
    tree_->setRootIsDecorated(false);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setAccessibleName(tx("To-dos"));
    useRichRows(tree_);
    stack_->addWidget(tree_);
    empty_ = new EmptyState("accept", "Nothing to do", "Every line with a box in your notes, “- [ ] …”, is listed here. Write @2026-12-05 behind it for the day it is due.");
    stack_->addWidget(empty_);
    v->addWidget(stack_, 1);
    timer_.setSingleShot(true);
    timer_.setInterval(150);
    connect(&timer_, &QTimer::timeout, this, [this] {
        if (isVisible()) refresh();  // it is made when somebody looks
    });
    connect(index_, &NoteIndex::changed, &timer_, qOverload<>(&QTimer::start));
    connect(field_, &QLineEdit::returnPressed, this, [this] {
        if (add(field_->text())) field_->clear();
    });
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& p) {
        if (const Todo* x = of(tree_->itemAt(p))) menu(*x, tree_->viewport()->mapToGlobal(p));
    });
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it) {
        if (const Todo* x = of(it)) emit openNote(x->path, x->line);
    });
    connect(tree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* it) {
        if (it->data(0, Qt::UserRole + 2).toBool()) doneOpen_ = true;
    });
    connect(tree_, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* it) {
        if (it->data(0, Qt::UserRole + 2).toBool()) doneOpen_ = false;
    });
    tree_->viewport()->installEventFilter(this);
    tree_->installEventFilter(this);
}

const Todo* TodoPanel::of(QTreeWidgetItem* it) const {
    if (!it || !it->data(0, Qt::UserRole).isValid()) return nullptr;
    const int i = it->data(0, Qt::UserRole).toInt();
    return i >= 0 && i < all_.size() ? &all_[i] : nullptr;
}

int TodoPanel::shown() const {
    int n = 0;
    for (QTreeWidgetItemIterator i(tree_); *i; ++i) n += of(*i) != nullptr;
    return n;
}

void TodoPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    timer_.start();
}

bool TodoPanel::eventFilter(QObject* o, QEvent* e) {
    if (o == tree_->viewport() && e->type() == QEvent::MouseButtonRelease) {
        auto* m = static_cast<QMouseEvent*>(e);
        QTreeWidgetItem* it = tree_->itemAt(m->position().toPoint());
        if (m->button() == Qt::LeftButton && it && it->childCount()) {
            it->setExpanded(!it->isExpanded());
        } else if (const Todo* x = of(it); x && m->button() == Qt::LeftButton) {
            const Todo copy = *x;
            if (m->position().x() < tree_->visualItemRect(it).left() + 30) setDone(copy, !copy.done);
            else emit openNote(copy.path, copy.line);
            return true;
        }
    }
    if (o == tree_ && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Space)
        if (const Todo* x = of(tree_->currentItem())) {
            const Todo copy = *x;
            setDone(copy, !copy.done);
            return true;
        }
    return QWidget::eventFilter(o, e);
}

bool TodoPanel::put(const Todo& x, const QString& line) {
    QString err;
    if (!todos::change(x, line, &err)) {
        emit said(err, "warning");
        index_->refresh();
        timer_.start();
        return false;
    }
    index_->refresh();
    timer_.start();
    return true;
}

bool TodoPanel::setDone(const Todo& x, bool done) { return put(x, todos::withDone(x.raw, done)); }
bool TodoPanel::setDue(const Todo& x, const QDateTime& due, bool time) { return put(x, todos::withDue(x.raw, due, time)); }

bool TodoPanel::add(const QString& text) {
    QString s = text.trimmed(), err;
    if (s.isEmpty()) return false;
    const QDateTime due = todos::dayIn(&s, QDate::currentDate());
    QString line = "- [ ] " + s.trimmed();
    if (due.isValid()) line = todos::withDue(line, due, due.time() != QTime(0, 0));
    if (!todos::addTo(index_->folder() + "/" + tx("To-dos") + ".md", line, &err)) {
        emit said(err, "warning");
        return false;
    }
    index_->refresh();
    timer_.start();
    return true;
}

void TodoPanel::menu(const Todo& x, const QPoint& at) {
    const Todo c = x;
    QMenu m(this);
    m.addAction(tx(c.done ? "Not done yet" : "Done"), this, [this, c] { setDone(c, !c.done); });
    m.addAction(tx("Open the note"), this, [this, c] { emit openNote(c.path, c.line); });
    m.addSeparator();
    const QDate today = QDate::currentDate();
    auto due = [&](const QString& s, const QDate& d) { m.addAction(s, this, [this, c, d] { setDue(c, QDateTime(d, c.hasTime ? c.due.time() : QTime(0, 0)), c.hasTime); }); };
    due(tx("Due today"), today);
    due(tx("Due tomorrow"), today.addDays(1));
    due(tx("Due next Monday"), today.addDays(8 - today.dayOfWeek()));
    m.addAction(tx("Due on…"), this, [this, c, today] {
        QDialog d(this);
        d.setWindowTitle(tx("Due on…"));
        auto* v = new QVBoxLayout(&d);
        auto* cal = new QCalendarWidget;
        cal->setSelectedDate(c.due.isValid() ? c.due.date() : today);
        cal->setFirstDayOfWeek(QLocale().firstDayOfWeek());
        cal->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
        v->addWidget(cal);
        auto* b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        v->addWidget(b);
        connect(b, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        connect(cal, &QCalendarWidget::activated, &d, &QDialog::accept);
        if (d.exec() == QDialog::Accepted) setDue(c, QDateTime(cal->selectedDate(), c.hasTime ? c.due.time() : QTime(0, 0)), c.hasTime);
    });
    if (c.due.isValid()) m.addAction(tx("No date"), this, [this, c] { setDue(c, {}); });
    m.addSeparator();
    m.addAction(theme::icon("history"), tx("Remind me…"), this, [this, c] {
        const QString note = c.path.startsWith("tab:") ? QString() : c.path;
        const QDateTime when = c.hasTime ? c.due : QDateTime(c.due.date(), QTime(9, 0));
        if (c.due.isValid() && when > QDateTime::currentDateTime()) {
            Reminder r;
            r.text = c.text;
            r.note = note;
            r.when = when;
            AppCore::get()->reminders()->add(r);
            emit said(tx("You will be reminded: %1").arg(Reminders::whenText(when)), "check");
        } else {
            ReminderDialog(c.text, note, window()).exec();
        }
    });
    m.exec(at);
}

void TodoPanel::refresh() {
    QVector<NoteInfo> notes = index_->all();
    if (openNotes)
        for (auto& n : openNotes()) {
            bool have = false;
            for (auto& x : notes)
                if (!n.path.isEmpty() && x.path.compare(n.path, Qt::CaseInsensitive) == 0) {
                    x = n;
                    have = true;
                }
            if (!have) notes.prepend(n);
        }
    all_.clear();
    for (auto& n : std::as_const(notes))
        if (!n.board && !n.locked && !n.path.contains("/Templates/")) all_ += todos::in(n.text, n.path.isEmpty() ? "tab:" + n.title : n.path, n.title);
    std::stable_sort(all_.begin(), all_.end(), [](const Todo& a, const Todo& b) { return a.due.isValid() != b.due.isValid() ? a.due.isValid() : a.due < b.due; });
    const int scroll = tree_->verticalScrollBar() ? tree_->verticalScrollBar()->value() : 0;
    tree_->clear();
    const QDate today = QDate::currentDate();
    struct Part {
        QString title;
        std::function<bool(const Todo&)> has;
        bool done;
    };
    const QVector<Part> parts{{tx("Overdue"), [&](const Todo& x) { return !x.done && x.due.isValid() && x.due.date() < today; }, false},
                              {tx("Today"), [&](const Todo& x) { return !x.done && x.due.date() == today; }, false},
                              {tx("Later"), [&](const Todo& x) { return !x.done && x.due.isValid() && x.due.date() > today; }, false},
                              {tx("Without a date"), [&](const Todo& x) { return !x.done && !x.due.isValid(); }, false},
                              {tx("Done"), [&](const Todo& x) { return x.done; }, true}};
    for (auto& part : parts) {
        QTreeWidgetItem* head = nullptr;
        int n = 0, heads = 0;
        for (int i = 0; i < all_.size(); ++i) {
            const Todo& x = all_[i];
            if (!part.has(x)) continue;
            if (part.done && ++n > 200) break;
            if (!head) {
                head = new QTreeWidgetItem(tree_);
                head->setText(0, part.title);
                head->setForeground(0, t().text3);
                head->setFlags(Qt::ItemIsEnabled);
                head->setData(0, Qt::UserRole + 2, part.done);
            }
            auto* it = new QTreeWidgetItem(head);
            it->setText(0, x.text);
            const bool late = !x.done && x.due.isValid() && x.due.date() < today;
            it->setIcon(0, box(x.done, late));
            ++heads;
            it->setData(0, Qt::UserRole, i);
            const QString due = todos::dueText(x, today);
            it->setData(0, Qt::UserRole + 21, due.isEmpty() ? x.note : due);
            it->setToolTip(0, x.text + "\n" + x.note + (due.isEmpty() ? QString() : "  ·  " + due));
            if (x.done) it->setForeground(0, t().text3);
        }
        if (head) head->setExpanded(!part.done || doneOpen_);
        if (head && part.done) head->setText(0, part.title + "  " + QString::number(heads));
    }
    if (tree_->verticalScrollBar()) tree_->verticalScrollBar()->setValue(scroll);
    stack_->setCurrentWidget(tree_->topLevelItemCount() ? static_cast<QWidget*>(tree_) : empty_);
}
