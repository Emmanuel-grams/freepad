#include "boardfind.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QToolButton>

#include "../i18n.h"
#include "../theme.h"
#include "canvas.h"

BoardFind::BoardFind(Board* board, Canvas* canvas, QWidget* parent) : FloatingPanel(parent), board_(board), canvas_(canvas) {
    auto* h = new QHBoxLayout(body());
    h->setContentsMargins(8, 6, 8, 6);
    h->setSpacing(2);
    what_ = new QLineEdit;
    what_->setPlaceholderText(tx("Find on this board"));
    what_->setAccessibleName(tx("Find on this board"));
    what_->setMinimumWidth(170);
    what_->setFixedHeight(28);
    h->addWidget(what_, 1);
    info_ = theme::label({}, theme::Type::Caption, "dim");
    info_->setMinimumWidth(70);
    info_->setAlignment(Qt::AlignCenter);
    h->addWidget(info_);
    auto* prev = theme::iconButton("up", theme::tip("Previous", "Shift+F3"), 11);
    auto* next = theme::iconButton("down", theme::tip("Next", "F3"), 11);
    auto* close = theme::iconButton("close", theme::tip("Close", "Esc"), 10);
    for (auto* b : {prev, next, close}) {
        b->setFixedSize(26, 26);
        h->addWidget(b);
    }
    connect(prev, &QToolButton::clicked, this, [this] { step(-1); });
    connect(next, &QToolButton::clicked, this, [this] { step(1); });
    connect(close, &QToolButton::clicked, this, [this] {
        hide();
        canvas_->setFocus();
    });
    connect(what_, &QLineEdit::textChanged, this, &BoardFind::search);
    what_->installEventFilter(this);
    canvas->installEventFilter(this);
    hide();
}

void BoardFind::search() {
    ids_.clear();
    at_ = -1;
    for (auto& r : board_->search(what_->text()))
        if (board_->isShown(r.layer)) ids_ << r.item->id;
    if (ids_.isEmpty()) info_->setText(what_->text().isEmpty() ? QString() : tx("Nothing found"));
    else step(1);
}

void BoardFind::step(int by) {
    if (ids_.isEmpty()) {
        if (!board_->search(what_->text()).isEmpty()) search();
        return;
    }
    const int n = int(ids_.size());
    at_ = ((at_ < 0 && by < 0 ? 0 : at_) + by + n) % n;
    if (!board_->find(ids_[at_])) return search();
    info_->setText(tx("%1 of %2").arg(at_ + 1).arg(n));
    canvas_->showItem(ids_[at_]);
}

void BoardFind::open() {
    show();
    place();
    what_->setFocus();
    what_->selectAll();
    if (!what_->text().isEmpty()) search();
}

void BoardFind::place() {
    if (!isVisible()) return;
    const int room = parentWidget()->width();
    const int w = qMin(400 + 2 * SHADOW, room - 4);
    resize(w, sizeHint().height());
    move(qMax(2, room - w + SHADOW - 12), 50);
    raise();
}

bool BoardFind::eventFilter(QObject* o, QEvent* e) {
    if (o == canvas_ && e->type() == QEvent::Resize) place();
    if (o == what_ && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Escape) {
            hide();
            canvas_->setFocus();
            return true;
        }
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter || k->key() == Qt::Key_F3) {
            step(k->modifiers() & Qt::ShiftModifier ? -1 : 1);
            return true;
        }
    }
    return FloatingPanel::eventFilter(o, e);
}
