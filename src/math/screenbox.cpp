#include "screenbox.h"

#include <QApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTextBlock>
#include <QTimer>

#include "../access.h"
#include "../appcore.h"
#include "../i18n.h"
#include "../ide/editor.h"
#include "../mainwindow.h"
#include "../textpage.h"
#include "../theme.h"
#include "mathcard.h"
#include "notemath.h"

using theme::t;

namespace {
QVector<QPointer<ScreenBox>> open_;
bool starting_ = false;
}  // namespace

std::function<QVector<ScreenBox::Shot>()> ScreenBox::shots = [] {
    QVector<Shot> l;
    for (auto* s : QGuiApplication::screens())
        if (const QPixmap p = s->grabWindow(0); !p.isNull()) l.append({s->geometry(), p});
    return l;
};

bool ScreenBox::running() { return starting_ || !boxes().isEmpty(); }

QVector<ScreenBox*> ScreenBox::boxes() {
    QVector<ScreenBox*> l;
    for (auto& b : std::as_const(open_))
        if (b && b->isVisible()) l << b.data();
    return l;
}

void ScreenBox::cancel() {
    const auto l = open_;
    open_.clear();
    for (auto& b : l)
        if (b) {
            if (b->card_) b->card_->close();
            if (b->words_) b->words_->close();
            b->close();
        }
}

void ScreenBox::start(MainWindow* w, bool aside, What what) {
    if (running()) return cancel();
    if (!aside) return show(w, what);
    // what one wants to read is probably behind it
    starting_ = true;
    QVector<QPair<QPointer<MainWindow>, double>> was;
    for (auto* x : AppCore::get()->windows())
        if (x->isVisible()) {
            was.append({x, x->windowOpacity()});
            x->setWindowOpacity(0);
        }
    QTimer::singleShot(160, qApp, [w = QPointer<MainWindow>(w), was, what] {
        starting_ = false;
        show(w, what);
        for (auto& [x, o] : was)
            if (x) x->setWindowOpacity(o);
    });
}

void ScreenBox::show(MainWindow* w, What what) {
    open_.clear();
    ScreenBox* here = nullptr;
    const auto all = shots();
    for (auto& s : all) {
        auto* b = new ScreenBox(w, s, what);
        open_ << b;
        b->QWidget::show();
        b->raise();
        if (s.where.contains(QCursor::pos())) here = b;
    }
    if (!here && !open_.isEmpty()) here = open_.first();
    if (here) {
        here->activateWindow();
        here->setFocus();
        access::announce(here->hint(), here);
    }
}

QString ScreenBox::hint() const { return what_ == Words ? tx("Drag a box around the text. Esc cancels.") : tx("Drag a box around the math. Esc cancels."); }

ScreenBox::ScreenBox(MainWindow* w, const Shot& shot, What what) : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint), window_(w), shot_(shot.picture), what_(what), in_(this, [this] { update(); }) {
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setObjectName("screenBox");
    setAccessibleName(what == Words ? tx("Copy text from the screen") : tx("Read math on the screen"));
    setGeometry(shot.where);
    setCursor(Qt::CrossCursor);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    in_.to(1, motion::FAST, motion::Ease::Fade);
}

QImage ScreenBox::picture(const QRectF& r) const {
    const double k = shot_.width() / double(qMax(1, width()));
    QImage img = shot_.copy(QRectF(r.topLeft() * k, r.size() * k).toAlignedRect() & shot_.rect()).toImage();
    img.setDevicePixelRatio(1);
    return img;
}

void ScreenBox::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.drawPixmap(rect(), shot_);
    QColor veil(0, 0, 0, int(110 * in_.now()));
    QPainterPath all;
    all.addRect(rect());
    if (!box_.isEmpty()) {
        QPainterPath hole;
        hole.addRect(box_);
        all = all.subtracted(hole);
    }
    p.fillPath(all, veil);
    if (!box_.isEmpty()) {
        p.setPen(QPen(t().accent, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box_.adjusted(-1, -1, 1, 1));
    }
    if (chosen_ || dragging_) return;
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(theme::font(theme::Type::Strong));
    const QString s = hint();
    const double w = p.fontMetrics().horizontalAdvance(s) + 56;
    const QRectF r((width() - w) / 2, 40, w, 40);
    p.setOpacity(in_.now());
    p.setPen(QPen(t().border, 1));
    p.setBrush(t().raised);
    p.drawRoundedRect(r, 10, 10);
    theme::paintIcon(&p, QRectF(r.left() + 15, r.center().y() - 8, 16, 16), what_ == Words ? "font" : "math", t().accentText);
    p.setPen(t().text);
    p.drawText(r.adjusted(39, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, s);
}

void ScreenBox::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::RightButton) return cancel();
    if (e->button() != Qt::LeftButton || chosen_) return;
    dragging_ = true;
    from_ = at_ = e->position();
    box_ = {};
    update();
}

void ScreenBox::mouseMoveEvent(QMouseEvent* e) {
    if (!dragging_) return;
    at_ = e->position();
    box_ = QRectF(from_, at_).normalized() & QRectF(rect());
    update();
}

void ScreenBox::mouseReleaseEvent(QMouseEvent* e) {
    if (!dragging_ || e->button() != Qt::LeftButton) return;
    dragging_ = false;
    if (box_.width() < 8 || box_.height() < 6) {  // only a click
        box_ = {};
        update();
        return;
    }
    choose(box_);
}

void ScreenBox::choose(const QRectF& r) {
    box_ = r & QRectF(rect());
    chosen_ = true;
    setCursor(Qt::ArrowCursor);
    update();
    // the others go
    for (auto& b : std::as_const(open_))
        if (b && b != this) b->close();
    const QImage img = picture(box_);
    const QRect where(mapToGlobal(box_.toAlignedRect().topLeft()), box_.toAlignedRect().size());
    if (what_ == Words) {
        words_ = new ScreenWords(window_, this);
        connect(words_, &QObject::destroyed, this, [] { QTimer::singleShot(0, qApp, [] { cancel(); }); });
        words_->read(img, where);
        return;
    }
    card_ = new MathCard(this);
    MathCard::Ask a;
    a.options = NoteMath::options();
    a.seen = img;
    a.seen.setDevicePixelRatio(devicePixelRatioF());
    a.readIt = [img, o = a.options](const reader::Cancelled& stop) { return reader::picture(img, o, stop); };
    if (window_) {
        a.insertText = tx("Write it in a note");
        a.insert = [w = window_](const cas::Answer& r, const QString& problem, bool) {
            if (!w) return;
            w->bringToFront();
            auto* p = qobject_cast<TextPage*>(w->currentPage());
            if (!p || p->isCode() || p->editor()->isReadOnly()) {
                w->newNote();
                p = qobject_cast<TextPage*>(w->currentPage());
            }
            if (!p) return;
            const bool value = r.kind == "value" || r.kind == "convert" || r.kind == "list";
            QTextCursor c = p->editor()->textCursor();
            c.beginEditBlock();
            c.insertText((c.block().text().trimmed().isEmpty() ? QString() : QStringLiteral("\n")) + (value ? problem + " = " + r.fill : problem + QStringLiteral("  →  ") + r.text) + "\n");
            c.endEditBlock();
            p->editor()->setTextCursor(c);
            p->editor()->setFocus();
        };
    }
    connect(card_, &QObject::destroyed, this, [] { QTimer::singleShot(0, qApp, [] { cancel(); }); });
    card_->open(a, where);
}

void ScreenBox::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) return cancel();
    QWidget::keyPressEvent(e);
}

void ScreenBox::closeEvent(QCloseEvent* e) {
    open_.removeIf([this](const QPointer<ScreenBox>& b) { return !b || b == this; });
    QWidget::closeEvent(e);
    // the picture isn't kept
    shot_ = {};
}
