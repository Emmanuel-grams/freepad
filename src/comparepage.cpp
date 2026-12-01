#include "comparepage.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QToolButton>
#include <QVBoxLayout>

#include "i18n.h"
#include "ide/editor.h"
#include "textpage.h"
#include "theme.h"

using theme::t;

ComparePage::ComparePage(const Side& a, const Side& b) : a_(a), b_(b) {
    untitled_ = a.title + " ↔ " + b.title;
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* bar = new QWidget;
    bar->setObjectName("codeBar");
    bar->setAttribute(Qt::WA_StyledBackground);
    bar->setFixedHeight(36);
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(14, 0, 8, 0);
    auto* la = theme::label({}, theme::Type::Strong);
    la->setText(a.title);
    h->addWidget(la, 1);
    count_ = theme::label({}, theme::Type::Body, "dim");
    h->addWidget(count_);
    auto* up = theme::iconButton("up", "Previous difference", 12);
    auto* down = theme::iconButton("down", "Next difference", 12);
    h->addWidget(up);
    h->addWidget(down);
    auto* lb = theme::label({}, theme::Type::Strong);
    lb->setText(b.title);
    lb->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(lb, 1);
    v->addWidget(bar);
    auto* row = new QHBoxLayout;
    row->setSpacing(0);
    left_ = new Editor;
    right_ = new Editor;
    between_ = new QWidget;
    between_->setFixedWidth(40);
    between_->installEventFilter(this);
    between_->setMouseTracking(true);
    row->addWidget(left_, 1);
    row->addWidget(between_);
    row->addWidget(right_, 1);
    v->addLayout(row, 1);
    for (auto* e : {left_, right_}) {
        e->setReadOnly(true);
        e->setWrap(false);
    }
    left_->setLanguage(a.language);
    right_->setLanguage(b.language);
    setFocusProxy(left_);
    left_->lineLabel = [this](int n) { return n < lineA_.size() && lineA_[n] >= 0 ? QString::number(lineA_[n] + 1) : QString(); };
    right_->lineLabel = [this](int n) { return n < lineB_.size() && lineB_[n] >= 0 ? QString::number(lineB_[n] + 1) : QString(); };
    auto sync = [this](Editor* from, Editor* to) {
        connect(from->verticalScrollBar(), &QScrollBar::valueChanged, this, [=, this](int x) {
            if (syncing_) return;
            syncing_ = true;
            to->verticalScrollBar()->setValue(x);
            syncing_ = false;
            between_->update();
        });
        connect(from->horizontalScrollBar(), &QScrollBar::valueChanged, this, [=, this](int x) {
            if (syncing_) return;
            syncing_ = true;
            to->horizontalScrollBar()->setValue(x);
            syncing_ = false;
        });
    };
    sync(left_, right_);
    sync(right_, left_);
    connect(up, &QToolButton::clicked, this, [this] { go(-1); });
    connect(down, &QToolButton::clicked, this, [this] { go(1); });
    timer_.setSingleShot(true);
    timer_.setInterval(250);
    connect(&timer_, &QTimer::timeout, this, &ComparePage::refresh);
    for (Side* s : {&a_, &b_})
        if (s->page) connect(s->page->editor()->document(), &QTextDocument::contentsChanged, &timer_, qOverload<>(&QTimer::start));
    connect(theme::notifier(), &theme::Notifier::changed, &timer_, qOverload<>(&QTimer::start));
    refresh();
    QTimer::singleShot(0, this, [this] {
        if (!hunks_.isEmpty()) go(1);
    });
}

QIcon ComparePage::icon() const { return theme::icon("compare", theme::Tint::Dim); }

void ComparePage::refresh() {
    if (a_.page) a_.text = a_.page->editor()->rawText();
    if (b_.page) b_.text = b_.page->editor()->rawText();
    const QStringList x = a_.text.split('\n'), y = b_.text.split('\n');
    const auto pieces = diff::lines(x, y);
    QStringList sx, sy;
    lineA_.clear();
    lineB_.clear();
    hunks_.clear();
    QList<QTextEdit::ExtraSelection> markA, markB;
    struct Mark {
        int row, start, length;
        bool left, whole;
    };
    QVector<Mark> marks;
    for (auto& p : pieces) {
        if (!p.same) hunks_.append({p, int(sx.size()), qMax(p.an, p.bn)});
        const int n = qMax(p.an, p.bn);
        for (int i = 0; i < n; ++i) {
            const int row = int(sx.size());
            sx << (i < p.an ? x[p.a + i] : QString());
            sy << (i < p.bn ? y[p.b + i] : QString());
            lineA_ << (i < p.an ? p.a + i : -1);
            lineB_ << (i < p.bn ? p.b + i : -1);
            if (p.same) continue;
            if (i < p.an) marks.append({row, 0, 0, true, true});
            if (i < p.bn) marks.append({row, 0, 0, false, true});
            if (i < p.an && i < p.bn) {
                QVector<diff::Span> ia, ib;
                diff::words(x[p.a + i], y[p.b + i], &ia, &ib);
                for (auto& s : ia) marks.append({row, s.start, s.length, true, false});
                for (auto& s : ib) marks.append({row, s.start, s.length, false, false});
            }
        }
    }
    const int keep = left_->verticalScrollBar()->value();
    syncing_ = true;
    if (left_->rawText() != sx.join('\n')) left_->loadText(sx.join('\n'));
    if (right_->rawText() != sy.join('\n')) right_->loadText(sy.join('\n'));
    left_->verticalScrollBar()->setValue(keep);
    right_->verticalScrollBar()->setValue(keep);
    syncing_ = false;
    auto tint = [](QColor c, int alpha) {
        c.setAlpha(alpha);
        return c;
    };
    for (auto& m : marks) {
        Editor* e = m.left ? left_ : right_;
        QTextEdit::ExtraSelection s;
        s.cursor = QTextCursor(e->document());
        const QTextBlock b = e->document()->findBlockByNumber(m.row);
        s.cursor.setPosition(b.position() + m.start);
        if (m.whole) {
            s.format.setBackground(tint(m.left ? t().bad : t().good, 30));
            s.format.setProperty(QTextFormat::FullWidthSelection, true);
        } else {
            s.cursor.setPosition(b.position() + m.start + m.length, QTextCursor::KeepAnchor);
            s.format.setBackground(tint(m.left ? t().bad : t().good, 75));
        }
        (m.left ? markA : markB) << s;
    }
    left_->setFindSelections(markA);
    right_->setFindSelections(markB);
    count_->setText(hunks_.isEmpty() ? tx("No differences") : hunks_.size() == 1 ? tx("1 difference") : tx("%1 differences").arg(hunks_.size()));
    between_->update();
}

void ComparePage::go(int dir) {
    if (hunks_.isEmpty()) return;
    const int now = left_->textCursor().blockNumber();
    int to = dir > 0 ? hunks_.first().row : hunks_.last().row;
    bool found = false;
    if (dir > 0) {
        for (auto& k : hunks_)
            if (!found && (k.row > now || (k.row == now && !property("went").toBool()))) {
                to = k.row;
                found = true;
            }
    } else {
        for (auto& k : hunks_)
            if (k.row < now) to = k.row;
    }
    setProperty("went", true);
    right_->goTo(to);
    left_->goTo(to);
}

int ComparePage::hunkAt(int row) const {
    for (int i = 0; i < hunks_.size(); ++i)
        if (row >= hunks_[i].row && row < hunks_[i].row + hunks_[i].rows) return i;
    return -1;
}

// The one side's lines replace the other's.
void ComparePage::take(int i, bool right) {
    if (i < 0 || i >= hunks_.size()) return;
    const diff::Piece p = hunks_[i].p;
    Side& from = right ? a_ : b_;
    Side& to = right ? b_ : a_;
    if (!to.page) return;
    const QStringList src = from.text.split('\n').mid(right ? p.a : p.b, right ? p.an : p.bn);
    const int at = right ? p.b : p.a, n = right ? p.bn : p.an;
    QTextDocument* d = to.page->editor()->document();
    QTextCursor c(d);
    c.beginEditBlock();
    if (n > 0) {
        const QTextBlock first = d->findBlockByNumber(at), last = d->findBlockByNumber(at + n - 1);
        c.setPosition(first.position());
        if (!src.isEmpty()) {
            c.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
            c.insertText(src.join('\n'));
        } else if (last.next().isValid()) {
            c.setPosition(last.next().position(), QTextCursor::KeepAnchor);
            c.removeSelectedText();
        } else {
            c.setPosition(qMax(0, first.position() - 1));
            c.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
            c.removeSelectedText();
        }
    } else if (!src.isEmpty()) {
        const QTextBlock b = d->findBlockByNumber(at);
        if (b.isValid()) {
            c.setPosition(b.position());
            c.insertText(src.join('\n') + "\n");
        } else {
            c.movePosition(QTextCursor::End);
            c.insertText("\n" + src.join('\n'));
        }
    }
    c.endEditBlock();
    refresh();
}

bool ComparePage::eventFilter(QObject* o, QEvent* e) {
    if (o != between_) return Page::eventFilter(o, e);
    if (e->type() == QEvent::Paint) {
        paintBetween(between_);
        return true;
    }
    if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseMove) {
        auto* m = static_cast<QMouseEvent*>(e);
        const QPoint at(1, int(m->position().y()) - left_->viewport()->y());
        const int row = left_->cursorForPosition(at).blockNumber();
        const int k = hunkAt(row);
        const bool first = k >= 0 && hunks_[k].row == row;
        const bool right = m->position().x() >= between_->width() / 2.0;
        const bool can = first && (right ? !b_.page.isNull() : !a_.page.isNull());
        if (e->type() == QEvent::MouseMove) {
            between_->setCursor(can ? Qt::PointingHandCursor : Qt::ArrowCursor);
            between_->setToolTip(can ? tx(right ? "Use the left one on the right" : "Use the right one on the left") : QString());
        } else if (can) take(k, right);
        return true;
    }
    if (e->type() == QEvent::Wheel) {
        QCoreApplication::sendEvent(left_->viewport(), e);
        return true;
    }
    return Page::eventFilter(o, e);
}

void ComparePage::paintBetween(QWidget* w) {
    QPainter p(w);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(w->rect(), t().panel);
    p.setPen(t().line);
    p.drawLine(0, 0, 0, w->height());
    p.drawLine(w->width() - 1, 0, w->width() - 1, w->height());
    const int lh = qMax(1, left_->cursorRect().height());
    for (auto& k : hunks_) {
        const QTextBlock b = left_->document()->findBlockByNumber(k.row);
        QTextCursor c(b);
        const int y = left_->cursorRect(c).top() + left_->viewport()->y();
        if (y > w->height() || y + k.rows * lh < 0) continue;
        QColor bg = t().accent;
        bg.setAlpha(26);
        p.fillRect(QRectF(1, y, w->width() - 2, k.rows * lh), bg);
        if (a_.page) theme::paintIcon(&p, QRectF(6, y + lh / 2.0 - 5, 10, 10), "left", t().accentText);
        if (b_.page) theme::paintIcon(&p, QRectF(24, y + lh / 2.0 - 5, 10, 10), "right", t().accentText);
    }
}
