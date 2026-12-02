#include "screendraw.h"

#include <QApplication>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QToolButton>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "access.h"
#include "board/boardpage.h"
#include "board/canvas.h"
#include "i18n.h"
#include "mainwindow.h"
#include "motionfx.h"
#include "theme.h"
#include "widgets.h"
#include "winapi.h"

using theme::t;

namespace {
QPointer<ScreenDraw> on_;
QByteArray kept_;       // what was drawn the last time, until Freepad ends
ToolOptions mine_;      // its own pen, not the whiteboards'
ToolOptions boards_;
QString lastTool_ = "pen";
bool first_ = true;

// a round button in one colour, or of one thickness
class Dot : public QToolButton {
public:
    Dot(const QColor& c, double size, const QString& tip) : c_(c), size_(size) {
        setFixedSize(28, 28);
        setFocusPolicy(Qt::NoFocus);
        setToolTip(tip);
        setAccessibleName(tip);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
    }
    QColor color() const { return c_; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF m = QRectF(rect()).center();
        if (isChecked() || underMouse()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(isChecked() ? t().accent : t().text3, 1.6));
            p.drawEllipse(m, 12, 12);
        }
        p.setPen(QPen(t().dark ? QColor(255, 255, 255, 60) : QColor(0, 0, 0, 60), 1));
        p.setBrush(c_.isValid() ? c_ : t().text2);
        p.drawEllipse(m, size_ / 2, size_ / 2);
    }

private:
    QColor c_;
    double size_;
};

// the strip with the tools: a window of its own, so it can be clicked while the mouse goes through the drawing
class Bar : public FloatingPanel {
public:
    explicit Bar(QWidget* over) : FloatingPanel(over) {
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint | Qt::WindowDoesNotAcceptFocus);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowTitle("Freepad");
    }

protected:
    void mousePressEvent(QMouseEvent* e) override { from_ = e->globalPosition().toPoint() - pos(); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) move(e->globalPosition().toPoint() - from_);
    }

private:
    QPoint from_;
};

const double SIZES[] = {3, 6, 12};
}  // namespace

ScreenDraw* ScreenDraw::current() { return on_; }

void ScreenDraw::stop() {
    if (on_) on_->close();
}

void ScreenDraw::start(MainWindow* w) {
    if (on_) return stop();
    QScreen* s = QGuiApplication::screenAt(QCursor::pos());
    on_ = new ScreenDraw(w, s ? s : QGuiApplication::primaryScreen());
    on_->show();
    on_->canvas_->setOverScreen();  // that screen may have another scaling
    on_->raise();
    on_->activateWindow();
    winapi::forceForeground(on_->winId());
    on_->bar_->show();
    on_->bar_->raise();
    on_->canvas_->setFocus();
    access::announce(tx("Drawing on the screen. Esc stops."), on_);
}

ScreenDraw::ScreenDraw(MainWindow* w, QScreen* s) : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint), window_(w) {
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_TranslucentBackground);
    setObjectName("screenDraw");
    setAccessibleName(tx("Draw on the screen"));
    setWindowTitle("Freepad");
    setGeometry(s->geometry());
    boards_ = Canvas::opt;
    if (first_) {
        first_ = false;
        mine_ = boards_;
        mine_.color = QColor("#ff3b30");
        mine_.penSize = mine_.shapeWidth = SIZES[1];
        mine_.brush = 0;
        mine_.fill = Qt::transparent;
        mine_.grad = 0;
        mine_.dashed = false;
        mine_.snap = false;
        mine_.attach = false;
        mine_.textFill = Qt::transparent;
        mine_.eraseWhole = true;
    }
    Canvas::opt = mine_;
    board_ = new Board(this);
    QString err;
    if (!kept_.isEmpty()) board_->fromBytes(kept_, &err);
    canvas_ = new Canvas(board_, this);
    canvas_->setOverScreen();
    canvas_->setGeometry(rect());
    canvas_->installEventFilter(this);
    connect(board_, &Board::historyChanged, this, &ScreenDraw::refresh);
    connect(canvas_, &Canvas::brushSizeChanged, this, &ScreenDraw::refresh);
    buildBar();
    pick(lastTool_);
}

void ScreenDraw::buildBar() {
    auto* bar = new Bar(this);
    bar_ = bar;
    auto* h = new QHBoxLayout(bar->body());
    h->setContentsMargins(8, 6, 8, 6);
    h->setSpacing(2);
    auto tool = [&](const QString& id, const QString& icon, const QString& tip) {
        auto* b = theme::iconButton(icon, tip, 16, true);
        b->setFixedSize(34, 32);
        b->setProperty("id", id);
        connect(b, &QToolButton::clicked, this, [this, id] { pick(id); });
        tools_ << b;
        h->addWidget(b);
    };
    tool("mouse", "select", theme::tip("Use what is below", "M"));
    h->addWidget(theme::vline());
    tool("pen", "pen", theme::tip("Pen", "P"));
    tool("highlighter", "highlighter", theme::tip("Highlighter", "H"));
    tool("arrow", "arrow", theme::tip("Arrow", "A"));
    tool("rect", "square", theme::tip("Rectangle", "R"));
    tool("text", "font", theme::tip("Text", "T"));
    tool("eraser", "eraser", theme::tip("Eraser", "E"));
    h->addWidget(theme::vline());
    for (const char* c : {"#ff3b30", "#ff9f0a", "#ffd60a", "#30d158", "#0a84ff", "#bf5af2", "#ffffff", "#111114"}) {
        auto* b = new Dot(QColor(c), 14, QColor(c).name());
        connect(b, &QToolButton::clicked, this, [this, b] {
            Canvas::opt.color = b->color();
            canvas_->applyColor(b->color());
            if (tool_ == "mouse" || tool_ == "eraser") pick("pen");
            refresh();
        });
        colors_ << b;
        h->addWidget(b);
    }
    h->addWidget(theme::vline());
    const char* names[] = {"Thin", "Medium", "Thick"};
    for (int i = 0; i < 3; ++i) {
        auto* b = new Dot(QColor(), 5 + 4.5 * i, tx(names[i]));
        connect(b, &QToolButton::clicked, this, [this, i] {
            Canvas::opt.penSize = Canvas::opt.shapeWidth = SIZES[i];
            Canvas::opt.highlighterSize = SIZES[i] * 4;
            Canvas::opt.eraserSize = SIZES[i] * 5;
            Canvas::opt.fontSize = 14 + SIZES[i] * 2.4;
            refresh();
        });
        sizes_ << b;
        h->addWidget(b);
    }
    h->addWidget(theme::vline());
    auto act = [&](const QString& icon, const QString& tip, auto f) {
        auto* b = theme::iconButton(icon, tip, 15);
        b->setFixedSize(32, 32);
        connect(b, &QToolButton::clicked, this, f);
        h->addWidget(b);
        return b;
    };
    undo_ = act("undo", theme::tip("Undo", "Ctrl+Z"), [this] { board_->undo(); });
    redo_ = act("redo", theme::tip("Redo", "Ctrl+Y"), [this] { board_->redo(); });
    clear_ = act("delete", theme::tip("Clear everything", "Ctrl+Del"), [this] { clear(); });
    QToolButton* keepBtn = nullptr;
    keepBtn = act("board", tx("Keep it on a whiteboard"), [] {});
    auto* m = new QMenu(keepBtn);
    m->addAction(tx("Only the drawing"), this, [this] { keep(false); });
    m->addAction(tx("With a picture of the screen"), this, [this] { keep(true); });
    keepBtn->setMenu(m);
    keepBtn->setPopupMode(QToolButton::InstantPopup);
    act("close", theme::tip("Stop", "Esc"), [this] { close(); });
    bar->adjustSize();
    const QRect area = screen()->availableGeometry();
    bar->move(area.center().x() - bar->width() / 2, area.top() + 6);
}

void ScreenDraw::pick(const QString& id) {
    canvas_->finishText();
    tool_ = id;
    if (id != "mouse") lastTool_ = id;
    if (id == "pen") canvas_->setTool(Tool::Pen);
    else if (id == "highlighter") canvas_->setTool(Tool::Highlighter);
    else if (id == "eraser") canvas_->setTool(Tool::Eraser);
    else if (id == "text") canvas_->setTool(Tool::Text);
    else if (id == "arrow" || id == "rect") {
        Canvas::opt.shape = id == "arrow" ? ShapeItem::Arrow : ShapeItem::Rect;
        canvas_->setTool(Tool::Shape);
    }
    setMouse(id == "mouse");
    refresh();
}

void ScreenDraw::setMouse(bool below) {
    const HWND h = reinterpret_cast<HWND>(winId());
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    const LONG_PTR want = below ? ex | WS_EX_TRANSPARENT : ex & ~LONG_PTR(WS_EX_TRANSPARENT);
    if (want != ex) SetWindowLongPtrW(h, GWL_EXSTYLE, want);
    if (below != mouse_ && !below && isVisible()) {
        activateWindow();
        canvas_->setFocus();
    }
    mouse_ = below;
}

void ScreenDraw::refresh() {
    for (auto* b : std::as_const(tools_)) b->setChecked(b->property("id").toString() == tool_);
    for (auto* b : std::as_const(colors_)) b->setChecked(static_cast<Dot*>(b)->color() == Canvas::opt.color);
    for (int i = 0; i < sizes_.size(); ++i) sizes_[i]->setChecked(qFuzzyCompare(Canvas::opt.penSize, SIZES[i]));
    undo_->setEnabled(board_->canUndo());
    redo_->setEnabled(board_->canRedo());
    clear_->setEnabled(board_->itemCount() > 0);
    if (bar_) bar_->update();
}

void ScreenDraw::clear() {
    canvas_->finishText();
    QVector<int> ids;
    board_->walk(board_->root(), [&](const Node& n) {
        for (auto& i : n.items) ids << i->id;
    });
    if (ids.isEmpty()) return;
    board_->removeItems(ids);
    board_->commit("Clear");
}

BoardPage* ScreenDraw::keep(bool withPicture) {
    if (!window_) return nullptr;
    canvas_->finishText();
    QVector<ItemPtr> items;
    board_->walk(board_->root(), [&](const Node& n) {
        for (auto& i : n.items) items << i;
    });
    QPixmap shot;
    const QSizeF size = this->size();
    if (withPicture) {  // without what is drawn: that stays editable
        const double was = windowOpacity();
        setWindowOpacity(0);
        if (bar_) bar_->hide();
        QEventLoop wait;
        QTimer::singleShot(180, &wait, &QEventLoop::quit);
        wait.exec(QEventLoop::ExcludeUserInputEvents);
        shot = screen()->grabWindow(0);
        setWindowOpacity(was);
    }
    MainWindow* w = window_;
    close();
    kept_.clear();
    w->bringToFront();
    BoardPage* p = w->newBoard();
    if (!shot.isNull()) {
        p->canvas()->insertPicture(shot.toImage(), size, QPointF(0, 0), "Screen");
        p->canvas()->select({});
        if (!items.isEmpty()) p->board()->addLayer(tx("Drawing"));
    }
    for (auto& i : items) p->board()->addItem(p->board()->active(), i->clone());
    p->board()->commit("Keep the drawing");
    QTimer::singleShot(0, p, [p] { p->canvas()->fitContent(); });
    return p;
}

bool ScreenDraw::eventFilter(QObject* o, QEvent* e) {
    if (o != canvas_) return QWidget::eventFilter(o, e);
    switch (e->type()) {
    case QEvent::ContextMenu: return true;
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress: {
        auto* k = static_cast<QKeyEvent*>(e);
        const bool press = e->type() == QEvent::KeyPress;
        if (k->key() == Qt::Key_Escape) {
            if (canvas_->editingText()) break;
            if (press) close();
            return true;
        }
        if (canvas_->editingText()) break;
        if (k->matches(QKeySequence::Undo) || k->matches(QKeySequence::Redo) || (k->key() == Qt::Key_Z && k->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier))) {
            if (press) k->matches(QKeySequence::Undo) ? board_->undo() : board_->redo();
            return true;
        }
        if (k->key() == Qt::Key_Delete && k->modifiers() == Qt::ControlModifier) {
            if (press) clear();
            return true;
        }
        static const QHash<int, QString> keys{{Qt::Key_M, "mouse"}, {Qt::Key_P, "pen"}, {Qt::Key_H, "highlighter"}, {Qt::Key_A, "arrow"}, {Qt::Key_R, "rect"}, {Qt::Key_T, "text"}, {Qt::Key_E, "eraser"}};
        if (!k->modifiers() && keys.contains(k->key())) {
            if (press) pick(keys[k->key()]);
            return true;
        }
        break;
    }
    default: break;
    }
    return QWidget::eventFilter(o, e);
}

void ScreenDraw::closeEvent(QCloseEvent* e) {
    canvas_->finishText();
    mine_ = Canvas::opt;
    Canvas::opt = boards_;
    kept_ = board_->itemCount() ? board_->toBytes() : QByteArray();
    if (bar_) {
        bar_->hide();
        bar_->deleteLater();
    }
    if (on_ == this) on_ = nullptr;
    QWidget::closeEvent(e);
}
