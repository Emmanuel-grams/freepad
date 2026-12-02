#include "boardpage.h"

#include "pdfpages.h"
#include "../motion.h"

#include "../history.h"

#include <QThreadPool>
#include <QPointer>
#include <QDialogButtonBox>
#include <QAbstractItemView>
#include <QActionGroup>
#include <QColorDialog>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QImageWriter>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPdfWriter>
#include <QPrintDialog>
#include <QPrinter>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

#include "../i18n.h"
#include "../popups.h"
#include "../textio.h"
#include "../theme.h"
#include "../widgets.h"
#include "boardfind.h"
#include "boardmath.h"
#include "filterdialog.h"
#include "layerspanel.h"
#include "present.h"
#include "templates.h"

using theme::t;

namespace {
const char* PALETTE[] = {"#f4f4f6", "#b9b9c2", "#6e6e78", "#1d1d20", "#ff7a3d", "#ff4d3d", "#ffb03d", "#ffe066",
                         "#7bd88f", "#2fae6b", "#35c4c4", "#3d8bff", "#6c5ce7", "#b57bff", "#ff7ac6", "#8a5a3c"};
const char* NOTES[] = {"#ffd27a", "#ff9f7a", "#a8e6a1", "#9ad7ff", "#d9b8ff", "#ffb3d9", "#f4f4f6", "#3a3a40"};
const char* QUICK[] = {"#f4f4f6", "#1d1d20", "#ff7a3d", "#ff4d3d", "#ffe066", "#7bd88f", "#3d8bff", "#b57bff"};

QColor hex(const char* s) { return QColor(QLatin1String(s)); }

void drawSwatch(QPainter& p, const QRectF& r, const QColor& c) {
    p.setPen(Qt::NoPen);
    if (c.alpha() == 0) {  // none
        p.setBrush(QColor("#f4f4f6"));
        p.drawEllipse(r);
        p.setPen(QPen(QColor("#ff4d3d"), 1.8));
        const double k = r.width() * .146;
        p.drawLine(r.bottomLeft() + QPointF(k, -k), r.topRight() + QPointF(-k, k));
    } else {
        p.setBrush(c);
        p.drawEllipse(r);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(t().dark ? QColor(255, 255, 255, 60) : QColor(0, 0, 0, 50), 1));
    p.drawEllipse(r);
}

class Swatch : public QToolButton {
public:
    explicit Swatch(const QColor& c, int size = 22) : c_(c) {
        setFixedSize(size, size);
        setFocusPolicy(Qt::NoFocus);
        setToolTip(c.alpha() ? c.name() : "None");
        setCursor(Qt::PointingHandCursor);
    }
    QColor color() const { return c_; }
    bool current = false;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        drawSwatch(p, QRectF(rect()).adjusted(4, 4, -4, -4), c_);
        if (current || underMouse()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(current ? t().accent : t().text3, 1.6));
            p.drawEllipse(QRectF(rect()).adjusted(1.2, 1.2, -1.2, -1.2));
        }
    }

private:
    QColor c_;
};

class FontRows : public QStyledItemDelegate {  // every font in its own letters
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override { return QSize(QStyledItemDelegate::sizeHint(o, i).width(), 28); }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const QString fam = i.data().toString();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (o.state & QStyle::State_Selected) {
            p->setPen(Qt::NoPen);
            p->setBrush(t().accentSoft);
            p->drawRoundedRect(o.rect.adjusted(2, 1, -2, -1), 5, 5);
        }
        QFont f(fam);
        f.setPixelSize(15);
        if (QFontDatabase::isFixedPitch(fam) || !QFontDatabase::writingSystems(fam).contains(QFontDatabase::Symbol)) p->setFont(f);
        p->setPen(t().text);
        p->drawText(o.rect.adjusted(10, 0, -4, 0), Qt::AlignVCenter, fam);
        p->restore();
    }
};

QSlider* slider(int lo, int hi, int width) {
    auto* s = new QSlider(Qt::Horizontal);
    s->setRange(lo, hi);
    s->setFixedWidth(width);
    s->setFocusPolicy(Qt::NoFocus);
    return s;
}

QLabel* dim(const QString& s) { return theme::label(s, theme::Type::Body, "dim"); }

QSpinBox* number(int lo, int hi, const QString& suffix, int width) {
    auto* s = new QSpinBox;
    s->setRange(lo, hi);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    s->setFixedWidth(width);
    s->setFixedHeight(28);
    s->setAlignment(Qt::AlignCenter);
    return s;
}

const char* BRUSHES[] = {"Pen", "Pencil", "Marker", "Airbrush", "Chalk", "Watercolour", "Calligraphy", "Spray"};

// a stroke as the brush makes it
QPixmap brushSample(int brush, const QSize& size, const QColor& c, double dpr, double width) {
    QPixmap pm(size * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPolygonF pts;
    QVector<float> pr;
    const int n = 48;
    for (int i = 0; i <= n; ++i) {
        const double k = i / double(n);
        pts << QPointF(10 + k * (size.width() - 20), size.height() / 2.0 - std::sin(k * 2 * M_PI) * size.height() * .2);
        pr << float(.35 + .65 * std::sin(k * M_PI));
    }
    if (brush == StrokeItem::Round) {
        auto s = StrokeItem::make(pts, pr, c, width);
        s->render(p);
    } else {
        double along = 0;
        StrokeItem::stamp(p, brush, pts, pr, width, c, 0, &along);
    }
    return pm;
}

class BrushRow : public QToolButton {
public:
    BrushRow(int brush, const QString& name, bool current, const QColor& c) : brush_(brush), name_(name), current_(current), c_(c) {
        setFixedSize(236, 44);
        setAccessibleName(name);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (current_ || underMouse()) {
            p.setPen(Qt::NoPen);
            p.setBrush(current_ ? t().accentSoft : t().hover);
            p.drawRoundedRect(rect(), 7, 7);
        }
        p.setPen(t().text);
        p.drawText(QRect(12, 0, 90, height()), Qt::AlignVCenter, name_);
        p.drawPixmap(96, 2, brushSample(brush_, QSize(134, 40), c_, devicePixelRatioF(), 9));
    }

private:
    int brush_;
    QString name_;
    bool current_;
    QColor c_;
};

// one end of a line: how it looks
QPixmap headPicture(int head, bool end, const QColor& c, double dpr, const QSize& size = QSize(34, 16)) {
    QPixmap pm(size * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    ShapeItem s;
    s.type = ShapeItem::Line;
    s.stroke = c;
    s.width = 1.8;
    const double m = size.height() / 2.0;
    s.headA = end ? ShapeItem::NoHead : head;
    s.headB = end ? head : ShapeItem::NoHead;
    s.setEnds(QPointF(4, m), QPointF(size.width() - 4, m));
    s.render(p);
    return pm;
}

const char* HEADS[] = {"None", "Arrow", "Open arrow", "Dot", "Bar", "Diamond"};

// sizes feel even on a slider when they grow faster at the top
double sizeFromSlider(int v) { return qMax(1.0, std::round(std::pow(v / 100.0, 2.2) * 300)); }
int sliderFromSize(double s) { return qBound(0, qRound(std::pow(s / 300, 1 / 2.2) * 100), 100); }
}  // namespace

// ---------------------------------------------------------------- colour button
QList<QColor> ColorButton::recent;

void ColorButton::remember(const QColor& c) {
    if (c.alpha() == 0) return;
    for (const char* p : PALETTE)
        if (hex(p) == c) return;
    recent.removeAll(c);
    recent.prepend(c);
    while (recent.size() > 8) recent.removeLast();
}

ColorButton::ColorButton(const QString& tip, bool none, QWidget* parent) : QToolButton(parent), none_(none) {
    setFixedSize(32, 30);
    setToolTip(tip);
    setFocusPolicy(Qt::NoFocus);
    connect(this, &QToolButton::clicked, this, &ColorButton::open);
}

void ColorButton::setColor(const QColor& c) {
    color_ = c;
    update();
}

void ColorButton::paintEvent(QPaintEvent* e) {
    QToolButton::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    drawSwatch(p, QRectF(6, 5, 20, 20), color_);
}

void ColorButton::open() {
    auto* pop = new Popup(window());
    pop->setAttribute(Qt::WA_DeleteOnClose);
    auto* v = new QVBoxLayout(pop);
    v->setContentsMargins(12, 12, 12, 10);
    v->setSpacing(8);
    auto* g = new QGridLayout;
    g->setSpacing(2);
    auto pick = [this, pop](const QColor& c) {
        setColor(c);
        emit picked(c);
        pop->close();
    };
    int i = 0;
    auto add = [&](const QColor& c) {
        auto* s = new Swatch(c, 28);
        s->current = c == color_;
        connect(s, &QToolButton::clicked, pop, [pick, c] { pick(c); });
        g->addWidget(s, i / 8, i % 8);
        ++i;
    };
    for (const char* c : PALETTE) add(hex(c));
    for (auto& c : std::as_const(recent)) add(c);
    v->addLayout(g);
    auto* row = new QHBoxLayout;
    if (none_) {
        auto* n = textButton("None");
        connect(n, &QToolButton::clicked, pop, [pick] { pick(Qt::transparent); });
        row->addWidget(n);
    }
    row->addStretch(1);
    auto* more = textButton("More colours…");
    connect(more, &QToolButton::clicked, this, [this, pop] {
        pop->close();
        const QColor c = QColorDialog::getColor(color_.alpha() ? color_ : t().accent, window(), "Colour", QColorDialog::ShowAlphaChannel);
        if (!c.isValid()) return;
        remember(c);
        setColor(c);
        emit picked(c);
    });
    row->addWidget(more);
    v->addLayout(row);
    pop->openBelow(this);
}

// ---------------------------------------------------------------- font box
FontBox::FontBox(QWidget* parent) : QComboBox(parent) {
    setEditable(true);
    setInsertPolicy(NoInsert);
    setMaxVisibleItems(18);
    setItemDelegate(new FontRows(this));
    setFixedHeight(28);
    connect(this, &QComboBox::textActivated, this, &FontBox::picked);
    connect(lineEdit(), &QLineEdit::returnPressed, this, [this] { emit picked(currentText().trimmed()); });
}

void FontBox::showPopup() {
    if (count() == 0) {
        const QString now = currentText();
        const QSignalBlocker b(this);
        for (const QString& f : QFontDatabase::families())
            if (!f.startsWith('@') && !QFontDatabase::isPrivateFamily(f)) addItem(f);
        const int i = findText(now);
        if (i >= 0) setCurrentIndex(i);
        else setCurrentText(now);
        view()->setMinimumWidth(260);
    }
    QComboBox::showPopup();
}

// ---------------------------------------------------------------- strip
Strip::Strip(Qt::Orientation o, QWidget* parent) : QScrollArea(parent), o_(o) {
    setObjectName("strip");
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::NoFocus);
    viewport()->setAutoFillBackground(false);
    body_ = new QWidget;
    body_->setObjectName("stripBody");
    setWidget(body_);
    body_->installEventFilter(this);
    const bool h = o == Qt::Horizontal;
    if (h) setFixedHeight(32);
    // little arrows over the ends, while there is more in that direction
    less_ = new QToolButton(this);
    more_ = new QToolButton(this);
    for (auto* b : {less_, more_}) {
        b->setObjectName("stripMore");
        b->setFocusPolicy(Qt::NoFocus);
        b->setAutoRepeat(true);
        b->setIconSize(QSize(10, 10));
        b->hide();
    }
    less_->setIcon(theme::icon(h ? "left" : "up", theme::Tint::Accent));
    more_->setIcon(theme::icon(h ? "right" : "down", theme::Tint::Accent));
    connect(less_, &QToolButton::clicked, this, [this] { bar()->setValue(bar()->value() - 60); });
    connect(more_, &QToolButton::clicked, this, [this] { bar()->setValue(bar()->value() + 60); });
    connect(bar(), &QScrollBar::valueChanged, this, &Strip::placeArrows);
    connect(bar(), &QScrollBar::rangeChanged, this, &Strip::placeArrows);
    setSizePolicy(h ? QSizePolicy::Expanding : QSizePolicy::Fixed, h ? QSizePolicy::Fixed : QSizePolicy::Expanding);
}

QSize Strip::sizeHint() const { return body_->sizeHint(); }

QSize Strip::minimumSizeHint() const {
    const QSize s = body_->minimumSizeHint();
    return o_ == Qt::Horizontal ? QSize(40, s.height()) : QSize(s.width(), 40);
}

bool Strip::eventFilter(QObject* o, QEvent* e) {
    if (o == body_ && e->type() == QEvent::LayoutRequest) updateGeometry();
    return QScrollArea::eventFilter(o, e);
}

QScrollBar* Strip::bar() const { return o_ == Qt::Horizontal ? horizontalScrollBar() : verticalScrollBar(); }

void Strip::placeArrows() {
    less_->setVisible(bar()->value() > 0);
    more_->setVisible(bar()->value() < bar()->maximum());
    if (o_ == Qt::Horizontal) {
        less_->setGeometry(0, 0, 18, height());
        more_->setGeometry(width() - 18, 0, 18, height());
    } else {
        less_->setGeometry(0, 0, width(), 16);
        more_->setGeometry(0, height() - 16, width(), 16);
    }
    less_->raise();
    more_->raise();
}

void Strip::resizeEvent(QResizeEvent* e) {
    QScrollArea::resizeEvent(e);
    placeArrows();
}

void Strip::wheelEvent(QWheelEvent* e) {
    const int d = e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x();
    bar()->setValue(bar()->value() - d / 2);
    e->accept();
}

// ---------------------------------------------------------------- page
BoardPage::BoardPage(BoardPage* of) : BoardPage(nullptr, of->board()) {
    twin_ = of;
    untitled_ = of->untitledName();
    path_ = of->path();
    connect(of, &Page::titleChanged, this, [this, of] {
        untitled_ = of->untitledName();
        path_ = of->path();
        emit titleChanged();
    });
    canvas_->setView(of->canvas()->zoom(), of->canvas()->center());
}

BoardPage::BoardPage(QWidget* parent, class Board* shared) : Page(parent) {
    board_ = shared ? shared : new class Board(this);
    canvas_ = new Canvas(board_);
    layers_ = new LayersPanel(board_);
    setFocusProxy(canvas_);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    split_ = new QSplitter(Qt::Horizontal);
    split_->addWidget(canvas_);
    split_->addWidget(layers_);
    split_->setStretchFactor(0, 1);
    split_->setStretchFactor(1, 0);
    split_->setCollapsible(0, false);
    split_->setCollapsible(1, false);
    split_->setSizes({900, 248});
    connect(canvas_, &Canvas::pdfDropped, this, [this](const QString& f) { insertPdf(f); });
    connect(split_, &QSplitter::splitterMoved, this, [this] {
        if (!compact_ && layers_->isVisible()) layersWidth_ = layers_->width();
    });
    v->addWidget(split_, 1);

    // tools, floating at the left
    toolsPanel_ = new FloatingPanel(canvas_);
    auto* tl = new QVBoxLayout(toolsPanel_->body());
    tl->setContentsMargins(5, 5, 5, 5);
    tools_ = new Strip(Qt::Vertical);
    tl->addWidget(tools_);
    auto* tv = new QVBoxLayout(tools_->body());
    tv->setContentsMargins(0, 0, 0, 0);
    tv->setSpacing(2);
    auto divide = [&] {
        auto* l = hline();
        l->setContentsMargins(0, 0, 0, 0);
        tv->addSpacing(3);
        tv->addWidget(l);
        tv->addSpacing(3);
    };
    tv->addWidget(toolButton("select", theme::tip("Select and move", "V"), Tool::Select));
    tv->addWidget(toolButton("lasso", theme::tip("Lasso: draw around what to select", "Q"), Tool::Lasso));
    tv->addWidget(toolButton("hand", theme::tip("Move around", "H, or hold Space"), Tool::Hand));
    divide();
    tv->addWidget(toolButton("pen", theme::tip("Pen", "B"), Tool::Pen));
    tv->addWidget(toolButton("highlighter", theme::tip("Highlighter", "M"), Tool::Highlighter));
    tv->addWidget(toolButton("eraser", theme::tip("Eraser", "E"), Tool::Eraser));
    tv->addWidget(toolButton("bucket", theme::tip("Fill a closed area or a shape", "G"), Tool::Fill));
    divide();
    shapeBtn_ = toolButton("square", theme::tip("Shapes", "U; R, O, L, A"), Tool::Shape);
    tv->addWidget(shapeBtn_);
    tv->addWidget(toolButton("type", theme::tip("Text", "T; or double-click anywhere"), Tool::Text));
    tv->addWidget(toolButton("sticky", theme::tip("Sticky note", "N"), Tool::Sticky));
    auto* img = theme::iconButton("image", "Insert image", 17);
    img->setFixedSize(36, 36);
    connect(img, &QToolButton::clicked, this, &BoardPage::insertImage);
    tv->addWidget(img);
    tv->addWidget(toolButton("frame", theme::tip("Frame: a named area, and a page when presenting", "F"), Tool::Frame));
    divide();
    tv->addWidget(toolButton("eyedropper", theme::tip("Pick a colour from the board", "I"), Tool::Eyedropper));
    tv->addWidget(toolButton("laser", theme::tip("Laser pointer", "K"), Tool::Laser));
    auto* templ = theme::iconButton("template", "Templates", 17);
    templ->setFixedSize(36, 36);
    connect(templ, &QToolButton::clicked, this, &BoardPage::templatesDialog);
    tv->addWidget(templ);

    // what the tool can do, at the top
    optionsPanel_ = new FloatingPanel(canvas_);
    auto* ol = new QHBoxLayout(optionsPanel_->body());
    ol->setContentsMargins(8, 4, 8, 4);
    options_ = new Strip(Qt::Horizontal);
    ol->addWidget(options_);

    // undo and redo at the bottom left
    historyPanel_ = new FloatingPanel(canvas_);
    auto* hl = new QHBoxLayout(historyPanel_->body());
    hl->setContentsMargins(4, 3, 4, 3);
    hl->setSpacing(0);
    undo_ = theme::iconButton("undo", theme::tip("Undo", "Ctrl+Z"), 15);
    redo_ = theme::iconButton("redo", theme::tip("Redo", "Ctrl+Y"), 15);
    hl->addWidget(undo_);
    hl->addWidget(redo_);

    // the view at the bottom right
    viewPanel_ = new FloatingPanel(canvas_);
    auto* vl = new QHBoxLayout(viewPanel_->body());
    vl->setContentsMargins(4, 3, 4, 3);
    vl->setSpacing(0);
    auto* out = theme::iconButton("minus", theme::tip("Zoom out", "Ctrl+-"), 13);
    auto* in = theme::iconButton("add", theme::tip("Zoom in", "Ctrl+="), 13);
    zoomBtn_ = new QToolButton;
    zoomBtn_->setText("100%");
    zoomBtn_->setToolTip("Zoom");
    zoomBtn_->setFixedSize(52, 29);
    zoomBtn_->setFocusPolicy(Qt::NoFocus);
    zoomBtn_->setPopupMode(QToolButton::InstantPopup);
    auto* fit = theme::iconButton("fit", theme::tip("Fit everything", "Ctrl+1"), 15);
    auto* bg = theme::iconButton("grid", "Background and grid", 14);
    auto* show = theme::iconButton("present", theme::tip("Present the frames, full screen", "Shift+F5"), 15);
    layersBtn_ = theme::iconButton("layers", theme::tip("Layers", "F7"), 16, true);
    for (QWidget* w : std::initializer_list<QWidget*>{out, zoomBtn_, in, fit, theme::vline(), bg, show, layersBtn_}) vl->addWidget(w);
    show->setProperty("wide", true);
    connect(show, &QToolButton::clicked, this, &BoardPage::present);
    out->setProperty("wide", true);
    in->setProperty("wide", true);
    fit->setProperty("wide", true);

    auto zoomMenu = [this](QToolButton* b) {
        auto* zm = new QMenu(b);
        zm->addAction("Fit everything", canvas_, &Canvas::fitContent);
        zm->addSeparator();
        for (int p : {25, 50, 75, 100, 150, 200, 400}) zm->addAction(QString("%1%").arg(p), this, [this, p] { canvas_->setZoom(p / 100.0, canvas_->rect().center()); });
        b->setMenu(zm);
    };
    zoomMenu(zoomBtn_);
    stPos_ = statusButton("Position on the board");
    stPos_->setText("0, 0");
    stLayer_ = statusButton("Active layer");
    stCount_ = statusButton("Objects on the board");
    stZoom_ = statusButton("Zoom");
    connect(stLayer_, &QToolButton::clicked, this, &BoardPage::toggleLayers);
    zoomMenu(stZoom_);

    buildOptions();

    connect(undo_, &QToolButton::clicked, this, &BoardPage::undo);
    connect(redo_, &QToolButton::clicked, this, &BoardPage::redo);
    connect(out, &QToolButton::clicked, this, [this] { canvas_->zoomStep(false, true); });
    connect(in, &QToolButton::clicked, this, [this] { canvas_->zoomStep(true, true); });
    connect(fit, &QToolButton::clicked, canvas_, &Canvas::fitContent);
    connect(layersBtn_, &QToolButton::clicked, this, &BoardPage::toggleLayers);
    connect(bg, &QToolButton::clicked, this, [this, bg] {
        QMenu m(this);
        fillBoardMenu(&m);
        m.exec(bg->mapToGlobal(QPoint(0, -m.sizeHint().height() - 8)));
    });
    connect(canvas_, &Canvas::toast, this, &BoardPage::toast);
    connect(layers_, &LayersPanel::toast, this, &BoardPage::toast);
    connect(layers_, &LayersPanel::closeRequested, this, &BoardPage::toggleLayers);
    connect(layers_, &LayersPanel::selectContents, this, [this](int id) {
        QVector<int> ids;
        std::function<void(const Node&)> go = [&](const Node& n) {
            for (auto& it : n.items) ids << it->id;
            for (auto& c : n.children) go(c);
        };
        if (const Node* n = board_->node(id)) go(*n);
        if (board_->isLocked(id)) return toast("That layer is locked.");
        canvas_->setTool(Tool::Select);
        canvas_->select(ids);
        canvas_->setFocus();
    });
    connect(canvas_, &Canvas::toolChanged, this, &BoardPage::refreshOptions);
    connect(canvas_, &Canvas::selectionChanged, this, &BoardPage::refreshOptions);
    connect(canvas_, &Canvas::formatChanged, this, &BoardPage::refreshOptions);
    connect(canvas_, &Canvas::brushSizeChanged, this, &BoardPage::refreshOptions);
    connect(canvas_, &Canvas::maskEditChanged, this, [this] {
        layers_->setMaskEdit(canvas_->maskEdit());
        refreshOptions();
    });
    connect(layers_, &LayersPanel::maskEditWanted, this, [this](int id) {
        canvas_->setMaskEdit(id);
        canvas_->setFocus();
    });
    connect(canvas_, &Canvas::cropChanged, this, &BoardPage::refreshOptions);
    connect(canvas_, &Canvas::filterWanted, this, &BoardPage::filter);
    connect(canvas_, &Canvas::viewChanged, this, &BoardPage::refreshStatus);
    connect(canvas_, &Canvas::hovered, this, [this](QPointF w) { stPos_->setText(QString("%1, %2").arg(qRound(w.x())).arg(qRound(w.y()))); });
    connect(canvas_, &Canvas::colorPicked, this, [this](const QColor& c) {
        Canvas::opt.color = c;
        refreshOptions();
    });
    connect(board_, &Board::changed, this, &BoardPage::refreshStatus);
    connect(board_, &Board::historyChanged, this, [this] {
        ++revision;
        undo_->setEnabled(board_->canUndo());
        redo_->setEnabled(board_->canRedo());
        emit titleChanged();
        emit statusChanged();
    });
    placeTimer_.setSingleShot(true);
    placeTimer_.setInterval(0);
    connect(&placeTimer_, &QTimer::timeout, this, &BoardPage::placeOverlays);
    canvas_->installEventFilter(this);
    math_ = new BoardMath(canvas_);
    undo_->setEnabled(false);
    redo_->setEnabled(false);
    layersBtn_->setChecked(true);
    refreshOptions();
    refreshStatus();
}

void BoardPage::startWith(const QColor& background) {
    board_->setStartBackground(background);
    // ink that can be seen on it
    const QColor light("#f4f4f6"), dark("#1d1d20");
    QColor& ink = Canvas::opt.color;
    if (background.lightness() > 128 && ink == light) ink = dark;
    else if (background.lightness() <= 128 && ink == dark) ink = light;
    refreshOptions();
    canvas_->update();
}

QIcon BoardPage::icon() const {
    if (isProtected()) return theme::icon("key", isLocked() ? theme::Tint::Accent : theme::Tint::Dim);
    return theme::icon("board", theme::Tint::Dim);
}

QToolButton* BoardPage::toolButton(const QString& icon, const QString& tip, Tool tool) {
    auto* b = theme::iconButton(icon, tip, 17, true);
    b->setFixedSize(36, 36);
    b->setStyleSheet(QString("QToolButton { border-radius: 8px; }"));
    connect(b, &QToolButton::clicked, this, [this, tool] {
        canvas_->setTool(tool);
        refreshOptions();
        canvas_->setFocus();
    });
    toolButtons_.append({tool, b});
    return b;
}

QWidget* BoardPage::group(std::initializer_list<QWidget*> widgets) {
    auto* w = new QWidget;
    w->setObjectName("stripBody");
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(4, 0, 8, 0);
    h->setSpacing(6);
    QString name;
    for (auto* x : widgets) {
        h->addWidget(x, 0, Qt::AlignVCenter);
        // a control is called what stands before it
        if (auto* l = qobject_cast<QLabel*>(x)) name = l->text();
        else if (x->accessibleName().isEmpty() && !name.isEmpty()) x->setAccessibleName(name);
    }
    options_->body()->layout()->addWidget(w);
    return w;
}

void BoardPage::buildOptions() {
    auto* row = new QHBoxLayout(options_->body());
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(2);
    ToolOptions& o = Canvas::opt;

    // colour
    color_ = new ColorButton("Colour", false);
    auto* sw = new QWidget;
    sw->setObjectName("stripBody");
    auto* sh = new QHBoxLayout(sw);
    sh->setContentsMargins(0, 0, 0, 0);
    sh->setSpacing(0);
    auto setColor = [this](const QColor& c) {
        Canvas::opt.color = c;
        canvas_->applyColor(c);
        refreshOptions();
        canvas_->setFocus();
    };
    for (const char* c : QUICK) {
        auto* s = new Swatch(hex(c));
        connect(s, &QToolButton::clicked, this, [setColor, s] { setColor(s->color()); });
        sh->addWidget(s);
        swatches_ << s;
    }
    connect(color_, &ColorButton::picked, this, setColor);
    quick_ = sw;
    gColor_ = group({color_, sw});

    // shapes
    auto* shapes = new QWidget;
    shapes->setObjectName("stripBody");
    auto* hh = new QHBoxLayout(shapes);
    hh->setContentsMargins(0, 0, 0, 0);
    hh->setSpacing(0);
    const std::tuple<const char*, const char*, ShapeItem::Type> types[] = {
        {"square", "Rectangle (R)", ShapeItem::Rect}, {"rrect", "Rounded rectangle", ShapeItem::RoundRect}, {"oval", "Ellipse (O)", ShapeItem::Ellipse},
        {"triangle", "Triangle", ShapeItem::Triangle}, {"diamond", "Diamond", ShapeItem::Diamond}, {"line", "Line (L)", ShapeItem::Line}, {"arrow", "Arrow (A)", ShapeItem::Arrow}};
    for (auto& [icon, tip, type] : types) {
        auto* b = theme::iconButton(icon, tip, 15, true);
        b->setProperty("shape", int(type));
        connect(b, &QToolButton::clicked, this, [this, k = type] { setShape(k); });
        hh->addWidget(b);
        shapeButtons_ << b;
    }
    moreShapes_ = theme::iconButton("down", "More shapes", 10, true);
    hh->addWidget(moreShapes_);
    connect(moreShapes_, &QToolButton::clicked, this, [this] {
        const std::tuple<const char*, const char*, ShapeItem::Type> more[] = {{"star", "Star", ShapeItem::Star}, {"hexagon", "Hexagon", ShapeItem::Hexagon}, {"parallelogram", "Parallelogram", ShapeItem::Parallelogram},
                                                                             {"bubble", "Speech bubble", ShapeItem::Bubble}, {"cylinder", "Cylinder", ShapeItem::Cylinder}};
        QMenu m(this);
        for (auto& [icon, name, type] : more) m.addAction(theme::icon(icon), name, this, [this, k = type] { setShape(k); });
        m.exec(moreShapes_->mapToGlobal(QPoint(0, moreShapes_->height() + 6)));
        refreshOptions();
    });
    gShape_ = group({shapes});

    // lines: their ends, and the way they take
    headA_ = new QToolButton;
    headB_ = new QToolButton;
    for (auto* b : {headA_, headB_}) {
        b->setIconSize(QSize(34, 16));
        b->setFixedSize(44, 29);
        b->setFocusPolicy(Qt::NoFocus);
        const bool end = b == headB_;
        b->setToolTip(end ? tx("Its end") : tx("Its start"));
        connect(b, &QToolButton::clicked, this, [this, b, end] { headMenu(b, end); });
    }
    auto* routes = new QWidget;
    routes->setObjectName("stripBody");
    auto* rh = new QHBoxLayout(routes);
    rh->setContentsMargins(0, 0, 0, 0);
    rh->setSpacing(0);
    const std::pair<const char*, const char*> ways[] = {{"line", "Straight"}, {"curve", "Curved"}, {"elbow", "With right angles"}};
    for (int i = 0; i < 3; ++i) {
        auto* b = theme::iconButton(ways[i].first, ways[i].second, 15, true);
        connect(b, &QToolButton::clicked, this, [this, i] {
            canvas_->applyRoute(i);
            refreshOptions();
            canvas_->setFocus();
        });
        rh->addWidget(b);
        routes_ << b;
    }
    attach_ = theme::iconButton("link", "Attach to what it touches, and follow when that moves", 15, true);
    attach_->setChecked(o.attach);
    connect(attach_, &QToolButton::toggled, this, [this](bool on) {
        Canvas::opt.attach = on;
        canvas_->setFocus();
    });
    rh->addWidget(theme::vline());
    rh->addWidget(attach_);
    gLine_ = group({headA_, headB_, routes});

    // fill
    fill_ = new ColorButton("Fill", true);
    connect(fill_, &ColorButton::picked, this, [this](const QColor& c) {
        Canvas::opt.fill = c;
        canvas_->applyFill(c);
        canvas_->setFocus();
    });
    gradient_ = theme::iconButton("gradient", "Gradient", 15, true);
    connect(gradient_, &QToolButton::clicked, this, &BoardPage::gradientPopup);
    gFill_ = group({dim("Fill"), fill_, gradient_});

    // size
    size_ = slider(0, 100, 96);
    sizeSpin_ = number(1, 400, {}, 48);
    sizeLabel_ = dim("Size");
    connect(size_, &QSlider::valueChanged, this, [this](int v2) { sizeChanged(int(sizeFromSlider(v2))); });
    connect(sizeSpin_, &QSpinBox::valueChanged, this, &BoardPage::sizeChanged);
    gSize_ = group({sizeLabel_, size_, sizeSpin_});

    // opacity
    opacity_ = slider(5, 100, 76);
    opacitySpin_ = number(5, 100, "%", 54);
    connect(opacity_, &QSlider::valueChanged, opacitySpin_, &QSpinBox::setValue);
    connect(opacitySpin_, &QSpinBox::valueChanged, opacity_, &QSlider::setValue);
    connect(opacity_, &QSlider::valueChanged, this, [this](int p) {
        if (busy_) return;
        (canvas_->tool() == Tool::Highlighter ? Canvas::opt.highlighterOpacity : Canvas::opt.penOpacity) = p;
    });
    gOpacity_ = group({dim("Opacity"), opacity_, opacitySpin_});

    // brushes
    brush_ = new QToolButton;
    brush_->setIconSize(QSize(64, 24));
    brush_->setFixedSize(76, 29);
    brush_->setFocusPolicy(Qt::NoFocus);
    brush_->setToolTip(tx("Brush"));
    connect(brush_, &QToolButton::clicked, this, &BoardPage::brushPopup);
    gBrush_ = group({brush_});

    // smoothing and pen pressure
    stroke_ = theme::iconButton("adjust", "Smoothing, pen pressure, tidy shapes", 15);
    connect(stroke_, &QToolButton::clicked, this, &BoardPage::strokePopup);
    gSmooth_ = group({stroke_});

    // eraser
    whole_ = textButton("Whole objects", "Erase everything touched at once, instead of only the pixels under the eraser", true);
    whole_->setChecked(o.eraseWhole);
    connect(whole_, &QToolButton::toggled, this, [](bool on) { Canvas::opt.eraseWhole = on; });
    gEraser_ = group({whole_});

    dash_ = theme::iconButton("dashed", "Dashed", 15, true);
    connect(dash_, &QToolButton::clicked, this, [this](bool on) {
        Canvas::opt.dashed = on;
        canvas_->applyDash(on);
    });
    gDash_ = group({dash_});

    // text
    font_ = new FontBox;
    font_->setFixedWidth(136);
    font_->setFocusPolicy(Qt::ClickFocus);
    fontSize_ = number(4, 400, {}, 48);
    fontSize_->setToolTip("Text size");
    bold_ = theme::iconButton("bold", theme::tip("Bold", "Ctrl+B"), 14, true);
    italic_ = theme::iconButton("italic", theme::tip("Italic", "Ctrl+I"), 14, true);
    under_ = theme::iconButton("underline", theme::tip("Underline", "Ctrl+U"), 14, true);
    strike_ = theme::iconButton("strike", "Strikethrough", 15, true);
    bullets_ = theme::iconButton("bullets", "Bullets", 14, true);
    bullets_->setCheckable(false);
    connect(font_, &FontBox::picked, this, [this](const QString& f) {
        if (busy_ || f.isEmpty()) return;
        Canvas::opt.font = f;
        QTextCharFormat cf;
        cf.setFontFamilies({f});
        canvas_->applyFormat(cf);
        canvas_->setFocus();
    });
    connect(fontSize_, &QSpinBox::valueChanged, this, [this](int px) {
        if (busy_) return;
        Canvas::opt.fontSize = px;
        QTextCharFormat cf;
        cf.setProperty(QTextFormat::FontPixelSize, px);
        canvas_->applyFormat(cf);
    });
    auto toggle = [this](QToolButton* b, auto set) {
        connect(b, &QToolButton::clicked, this, [this, set](bool on) {
            QTextCharFormat f;
            set(f, on);
            canvas_->applyFormat(f);
            canvas_->setFocus();
        });
    };
    toggle(bold_, [](QTextCharFormat& f, bool on) { f.setFontWeight(on ? QFont::Bold : QFont::Normal); });
    toggle(italic_, [](QTextCharFormat& f, bool on) { f.setFontItalic(on); });
    toggle(under_, [](QTextCharFormat& f, bool on) { f.setFontUnderline(on); });
    toggle(strike_, [](QTextCharFormat& f, bool on) { f.setFontStrikeOut(on); });
    connect(bullets_, &QToolButton::clicked, this, [this] {
        canvas_->toggleBullets();
        canvas_->setFocus();
    });
    const std::tuple<const char*, const char*, Qt::Alignment> aligns[] = {{"align_left", "Align left", Qt::AlignLeft}, {"align_center", "Centre", Qt::AlignHCenter}, {"align_right", "Align right", Qt::AlignRight}};
    for (auto& [icon, tip, a] : aligns) {
        auto* b = theme::iconButton(icon, tip, 14, true);
        b->setProperty("align", int(a));
        connect(b, &QToolButton::clicked, this, [this, al = a] {
            canvas_->applyAlignment(al);
            refreshOptions();
            canvas_->setFocus();
        });
        alignButtons_ << b;
    }
    auto* styles = new QWidget;
    styles->setObjectName("stripBody");
    auto* st = new QHBoxLayout(styles);
    st->setContentsMargins(0, 0, 0, 0);
    st->setSpacing(0);
    for (QWidget* w : std::initializer_list<QWidget*>{bold_, italic_, under_, strike_, theme::vline(), alignButtons_[0], alignButtons_[1], alignButtons_[2], bullets_}) st->addWidget(w);
    gText_ = group({font_, fontSize_, styles});
    textFill_ = new ColorButton("Box background", true);
    connect(textFill_, &ColorButton::picked, this, [this](const QColor& c) {
        Canvas::opt.textFill = c;
        canvas_->applyFill(c);
        canvas_->setFocus();
    });
    gTextFill_ = group({dim("Box"), textFill_});

    auto* notes = new QWidget;
    notes->setObjectName("stripBody");
    auto* nh = new QHBoxLayout(notes);
    nh->setContentsMargins(0, 0, 0, 0);
    nh->setSpacing(0);
    for (const char* c : NOTES) {
        auto* s = new Swatch(hex(c));
        connect(s, &QToolButton::clicked, this, [this, s] {
            Canvas::opt.stickyColor = s->color();
            if (canvas_->editingText() || !canvas_->selection().isEmpty()) canvas_->applyFill(s->color());
            refreshOptions();
            canvas_->setFocus();
        });
        s->setProperty("note", true);
        nh->addWidget(s);
        swatches_ << s;
    }
    sticky_ = new ColorButton("Note colour", false);
    connect(sticky_, &ColorButton::picked, this, [this](const QColor& c) {
        Canvas::opt.stickyColor = c;
        canvas_->applyFill(c);
        refreshOptions();
    });
    gSticky_ = group({sticky_, notes});

    // filling
    tolerance_ = slider(0, 200, 96);
    tolerance_->setValue(o.fillTolerance);
    tolerance_->setToolTip(tx("How different the colours may be that are filled together"));
    connect(tolerance_, &QSlider::valueChanged, this, [](int p) { Canvas::opt.fillTolerance = p; });
    gFillTool_ = group({dim("Tolerance"), tolerance_});

    // frames
    frameName_ = new QLineEdit;
    frameName_->setPlaceholderText(tx("Name"));
    frameName_->setAccessibleName(tx("The frame's name"));
    frameName_->setFixedSize(150, 28);
    frameName_->setFocusPolicy(Qt::ClickFocus);
    frameFill_ = new ColorButton("Frame background", true);
    frameLine_ = new ColorButton("Frame line", false);
    auto frames = [this](const QString& what, auto change) {
        bool any = false;
        for (auto& it : canvas_->selectedItems())
            if (it->kind() == Item::Frame) {
                auto f = std::static_pointer_cast<FrameItem>(it->clone());
                change(*f);
                board_->replace(f);
                any = true;
            }
        if (any) board_->commit(what, "frame");
    };
    connect(frameName_, &QLineEdit::textEdited, this, [frames](const QString& n) { frames("Rename", [&](FrameItem& f) { f.title = n; }); });
    connect(frameName_, &QLineEdit::returnPressed, this, [this] { canvas_->setFocus(); });
    connect(frameFill_, &ColorButton::picked, this, [frames](const QColor& c) { frames("Fill", [&](FrameItem& f) { f.fill = c; }); });
    connect(frameLine_, &ColorButton::picked, this, [frames](const QColor& c) { frames("Colour", [&](FrameItem& f) { f.line = c; }); });
    auto* showIt = textButton("Present");
    connect(showIt, &QToolButton::clicked, this, &BoardPage::present);
    gFrame_ = group({frameName_, frameLine_, frameFill_, showIt});

    // cropping, and painting a mask
    auto* cropOk = textButton("Crop");
    auto* cropNo = textButton("Cancel");
    connect(cropOk, &QToolButton::clicked, this, [this] { canvas_->finishCrop(true); });
    connect(cropNo, &QToolButton::clicked, this, [this] { canvas_->finishCrop(false); });
    gCrop_ = group({dim("Drag the corners; drag inside to move the picture. Shift keeps the proportions."), cropOk, cropNo});
    auto* maskOk = textButton("Done with the mask");
    connect(maskOk, &QToolButton::clicked, this, [this] { canvas_->setMaskEdit(0); });
    gMask_ = group({maskOk});

    // selection
    auto* dup = theme::iconButton("duplicate", theme::tip("Duplicate", "Ctrl+D, or Alt-drag"), 14);
    auto* del = theme::iconButton("delete", theme::tip("Delete", "Del"), 14);
    connect(dup, &QToolButton::clicked, canvas_, &Canvas::duplicateSelection);
    connect(del, &QToolButton::clicked, canvas_, &Canvas::deleteSelection);
    gArrange_ = group({dup, del});
    autoSelect_ = new ToggleSwitch;
    autoSelect_->setToolTip("Click an object on any layer to select it. Off: only objects on the active layer.");
    autoSelect_->setChecked(o.autoSelect);
    autoSelect_->setFocusPolicy(Qt::NoFocus);
    connect(autoSelect_, &QAbstractButton::toggled, this, [](bool on) { Canvas::opt.autoSelect = on; });
    gSelect_ = group({autoSelect_, dim("Select from any layer")});
    // pictures
    auto* crop = theme::iconButton("crop", "Crop", 15);
    auto* filt = theme::iconButton("adjust", "Filters", 15);
    connect(crop, &QToolButton::clicked, this, [this] {
        for (auto& it : canvas_->selectedItems())
            if (it->kind() == Item::Image) return canvas_->startCrop(it->id);
    });
    connect(filt, &QToolButton::clicked, this, [this, filt] {
        QMenu m(this);
        canvas_->fillFilterMenu(&m);
        m.exec(filt->mapToGlobal(QPoint(0, filt->height() + 6)));
    });
    gPicture_ = group({crop, filt});
    // several objects
    alignBtn_ = theme::iconButton("align_hc", "Order, align, space evenly, flip", 15);
    groupBtn_ = theme::iconButton("group", theme::tip("Group", "Ctrl+Alt+G"), 15, true);
    connect(alignBtn_, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        canvas_->fillArrangeMenu(&m);
        m.exec(alignBtn_->mapToGlobal(QPoint(0, alignBtn_->height() + 6)));
    });
    connect(groupBtn_, &QToolButton::clicked, this, [this] {
        if (canvas_->canUngroup()) canvas_->ungroupSelection();
        else canvas_->groupSelection();
        refreshOptions();
        canvas_->setFocus();
    });
    gAlign_ = group({alignBtn_, groupBtn_});
    // snapping
    snap_ = theme::iconButton("snap", "Snap to other objects (hold Ctrl to place freely)", 15, true);
    snapGrid_ = theme::iconButton("grid", "Snap to the grid", 14, true);
    snap_->setChecked(o.snap);
    snapGrid_->setChecked(o.snapGrid);
    connect(snap_, &QToolButton::toggled, this, [](bool on) { Canvas::opt.snap = on; });
    connect(snapGrid_, &QToolButton::toggled, this, [](bool on) { Canvas::opt.snapGrid = on; });
    gSnap_ = group({snap_, snapGrid_});
}

void BoardPage::brushPopup() {
    auto* pop = new Popup(window());
    pop->setAttribute(Qt::WA_DeleteOnClose);
    auto* v = new QVBoxLayout(pop);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(1);
    for (int i = 0; i < 8; ++i) {
        auto* b = new BrushRow(i, tx(BRUSHES[i]), Canvas::opt.brush == i, t().text);
        connect(b, &QToolButton::clicked, pop, [this, pop, i] {
            Canvas::opt.brush = i;
            // a few pixels of chalk or spray show nothing of it
            if (i == StrokeItem::Round) Canvas::opt.penSize = qMin(Canvas::opt.penSize, 12.0);
            else if (Canvas::opt.penSize < 10 && i != StrokeItem::Pencil) Canvas::opt.penSize = i == StrokeItem::Calligraphy ? 14 : 24;
            pop->close();
            refreshOptions();
            canvas_->setFocus();
        });
        v->addWidget(b);
    }
    pop->openBelow(brush_);
}

void BoardPage::strokePopup() {
    auto* pop = new Popup(window());
    pop->setAttribute(Qt::WA_DeleteOnClose);
    auto* g = new QGridLayout(pop);
    g->setContentsMargins(16, 14, 16, 14);
    g->setHorizontalSpacing(16);
    g->setVerticalSpacing(12);
    g->setColumnStretch(1, 1);
    auto* smooth = slider(0, 100, 150);
    smooth->setValue(Canvas::opt.smoothing);
    smooth->setToolTip(tx("Steadies the line"));
    smooth->setAccessibleName(tx("Smoothing"));
    connect(smooth, &QSlider::valueChanged, pop, [](int p) { Canvas::opt.smoothing = p; });
    g->addWidget(dim("Smoothing"), 0, 0);
    g->addWidget(smooth, 0, 1);
    auto row = [&](int at, const char* name, const char* note, bool* value) {
        auto* box = new QVBoxLayout;
        box->setSpacing(1);
        box->addWidget(theme::label(QString::fromUtf8(name)));
        auto* n = theme::label(QString::fromUtf8(note), theme::Type::Caption, "hint");
        n->setWordWrap(true);
        n->setFixedWidth(220);
        box->addWidget(n);
        g->addLayout(box, at, 0, 1, 2);
        auto* sw = new ToggleSwitch;
        sw->setChecked(*value);
        sw->setAccessibleName(tx(name));
        connect(sw, &QAbstractButton::toggled, pop, [value](bool on) { *value = on; });
        g->addWidget(sw, at, 2);
    };
    if (canvas_->tool() == Tool::Pen) {
        row(1, "Pen pressure", "With a pen tablet: press harder for a thicker line.", &Canvas::opt.pressure);
        row(2, "Tidy shapes", "Circles, boxes, triangles and lines drawn by hand become neat. Without it: hold still at the end of a stroke.", &Canvas::opt.tidy);
    }
    pop->openBelow(stroke_);
}

void BoardPage::gradientPopup() {
    refreshOptions();  // the button shows the state, not the click
    ToolOptions& o = Canvas::opt;
    int kind = o.grad;
    QColor second = o.fill2;
    double angle = o.gradAngle;
    for (auto& it : canvas_->selectedItems())
        if (it->kind() == Item::Shape) {
            const auto s = std::static_pointer_cast<const ShapeItem>(it);
            if (s->isLine()) continue;
            kind = s->grad;
            if (s->fill2.alpha()) second = s->fill2;
            angle = s->gradAngle;
        }
    auto* pop = new Popup(window());
    pop->setAttribute(Qt::WA_DeleteOnClose);
    auto* v = new QVBoxLayout(pop);
    v->setContentsMargins(14, 12, 14, 12);
    v->setSpacing(10);
    auto* kinds = new Segmented;
    kinds->addOption(tx("One colour"), "0");
    kinds->addOption(tx("Linear"), "1");
    kinds->addOption(tx("Radial"), "2");
    kinds->setCurrent(QString::number(kind));
    v->addWidget(kinds);
    auto* row = new QHBoxLayout;
    auto* c2 = new ColorButton("Second colour", true);
    c2->setColor(second);
    auto* dial = slider(0, 360, 120);
    dial->setValue(int(angle));
    auto* deg = dim(QString("%1\u00b0").arg(int(angle)));
    deg->setMinimumWidth(36);
    row->addWidget(dim("to"));
    row->addWidget(c2);
    row->addSpacing(8);
    row->addWidget(dim("Angle"));
    row->addWidget(dial);
    row->addWidget(deg);
    v->addLayout(row);
    auto apply = [this, kinds, c2, dial, deg] {
        deg->setText(QString("%1\u00b0").arg(dial->value()));
        dial->setEnabled(kinds->current() == "1");
        c2->setEnabled(kinds->current() != "0");
        canvas_->applyGradient(kinds->current().toInt(), c2->color(), dial->value());
        refreshOptions();
    };
    dial->setEnabled(kind == 1);
    c2->setEnabled(kind != 0);
    connect(kinds, &Segmented::picked, pop, apply);
    connect(c2, &ColorButton::picked, pop, apply);
    connect(dial, &QSlider::valueChanged, pop, apply);
    pop->openBelow(gradient_);
}

void BoardPage::headMenu(QToolButton* b, bool end) {
    QMenu m(this);
    for (int i = 0; i < 6; ++i)
        m.addAction(QIcon(headPicture(i, end, t().text, devicePixelRatioF())), HEADS[i], this, [this, i, end] {
            canvas_->applyHeads(end ? -2 : i, end ? i : -2);
            refreshOptions();
            canvas_->setFocus();
        });
    m.exec(b->mapToGlobal(QPoint(0, b->height() + 6)));
}

bool BoardPage::lineActive() const {
    const auto l = [](ShapeItem::Type k) { return k == ShapeItem::Line || k == ShapeItem::Arrow; };
    if (canvas_->tool() == Tool::Shape) return l(Canvas::opt.shape);
    for (auto& it : canvas_->selectedItems())
        if (it->kind() == Item::Shape && l(std::static_pointer_cast<const ShapeItem>(it)->type)) return true;
    return false;
}

void BoardPage::find(int step) {
    if (!find_) {
        find_ = new BoardFind(board_, canvas_, canvas_);
        find_->setAccessibleName(tx("Find on this board"));
    }
    if (step && find_->isVisible()) find_->step(step);
    else find_->open();
}

void BoardPage::templatesDialog() {
    TemplatesDialog d(board_->state().background, window());
    if (d.exec() != QDialog::Accepted) return;
    auto items = templates::make(d.picked(), board_->state().background);
    templates::place(items, canvas_->center());
    canvas_->insertItems(items, "Template");
    canvas_->setFocus();
}

void BoardPage::present() {
    canvas_->finishText();
    if (presenting_) return presenting_->activateWindow();
    if (board_->itemCount() == 0) return toast(tx("There is nothing to show yet."));
    int start = 0;
    for (auto& it : canvas_->selectedItems())
        if (it->kind() == Item::Frame) start = it->id;
    canvas_->select({});
    presenting_ = new Presenter(board_, start, window());
    connect(presenting_, &QObject::destroyed, this, [this] { presenting_ = nullptr; });
    connect(presenting_, &Presenter::closed, this, [this] { canvas_->setFocus(); });
    presenting_->setGeometry(window()->screen()->geometry());
    presenting_->showFullScreen();
    presenting_->setFocus();
    if (board_->frames().isEmpty()) toast(tx("Draw frames (F) around parts of the board: each becomes a page."));
}

void BoardPage::filter(int kind) {
    if (!canvas_->canFilter()) return toast(tx("Select a picture first."));
    if (adjust::info(kind).params.isEmpty()) return canvas_->filterSelection(kind, {}, true);
    FilterDialog d(canvas_, kind, window());
    d.move(window()->geometry().right() - 400, window()->geometry().top() + 120);
    d.exec();
    canvas_->setFocus();
}

bool BoardPage::textActive() const {
    if (canvas_->editingText() || canvas_->tool() == Tool::Text) return true;
    for (auto& it : canvas_->selectedItems())
        if (it->kind() == Item::Text) return true;
    return false;
}

bool BoardPage::shapeActive() const {
    if (canvas_->tool() == Tool::Shape) return true;
    for (auto& it : canvas_->selectedItems())
        if (it->kind() == Item::Shape) return true;
    return false;
}

void BoardPage::setShape(ShapeItem::Type k) {
    Canvas::opt.shape = k;
    canvas_->setTool(Tool::Shape);
    refreshOptions();
    canvas_->setFocus();
}

void BoardPage::sizeChanged(int v) {
    if (busy_) return;
    ToolOptions& o = Canvas::opt;
    switch (canvas_->tool()) {
    case Tool::Eraser: o.eraserSize = v; break;
    case Tool::Highlighter: o.highlighterSize = v; break;
    case Tool::Shape: o.shapeWidth = v; break;
    case Tool::Select: canvas_->applyWidth(v); break;
    default: o.penSize = v; break;
    }
    busy_ = true;
    size_->setValue(sliderFromSize(v));
    sizeSpin_->setValue(v);
    busy_ = false;
    canvas_->update();
}

void BoardPage::refreshOptions() {
    busy_ = true;
    const ToolOptions& o = Canvas::opt;
    const Tool tool = canvas_->tool();
    for (auto& [k, b] : std::as_const(toolButtons_)) b->setChecked(k == tool);
    static const char* shapeIcons[] = {"square", "rrect", "oval", "triangle", "diamond", "line", "arrow", "star", "hexagon", "parallelogram", "bubble", "cylinder"};
    theme::setButtonIcon(shapeBtn_, shapeIcons[o.shape]);

    const auto items = canvas_->selectedItems();
    bool strokes = false, shapes = false, texts = false, stickies = false, closed = false, lines = false, images = false, frames = false;
    int headA = o.headA, headB = o.headB >= 0 ? o.headB : o.shape == ShapeItem::Arrow ? ShapeItem::Filled : ShapeItem::NoHead, route = o.route, grad = o.grad;
    QColor selColor, selFill;
    double selWidth = 0;
    bool selDash = false;
    for (auto& it : items) {
        if (it->kind() == Item::Stroke) {
            const auto s = std::static_pointer_cast<const StrokeItem>(it);
            strokes = true;
            selColor = s->color;
            selWidth = s->width;
        } else if (it->kind() == Item::Shape) {
            const auto s = std::static_pointer_cast<const ShapeItem>(it);
            shapes = true;
            closed = closed || !s->isLine();
            if (s->isLine()) {
                lines = true;
                headA = s->headAt(false);
                headB = s->headAt(true);
                route = s->route;
            } else {
                grad = s->grad;
            }
            selColor = s->stroke;
            selFill = s->fill;
            selWidth = s->width;
            selDash = s->dashed;
        } else if (it->kind() == Item::Text) {
            const auto s = std::static_pointer_cast<const TextItem>(it);
            texts = true;
            stickies = stickies || s->sticky;
            selColor = s->color;
            selFill = s->fill;
        } else if (it->kind() == Item::Image) {
            images = true;
        } else if (it->kind() == Item::Frame) {
            const auto s = std::static_pointer_cast<const FrameItem>(it);
            if (!frames && !frameName_->hasFocus()) frameName_->setText(s->title);
            frames = true;
            frameFill_->setColor(s->fill);
            frameLine_->setColor(s->line);
        }
    }
    const bool sel = tool == Tool::Select;
    const bool text = textActive(), shape = shapeActive(), crop = canvas_->cropping();
    const bool isLine = o.shape == ShapeItem::Line || o.shape == ShapeItem::Arrow;
    gColor_->setVisible(tool == Tool::Pen || tool == Tool::Highlighter || tool == Tool::Shape || tool == Tool::Text || tool == Tool::Eyedropper || tool == Tool::Fill || (sel && (strokes || shapes || texts)));
    quick_->setVisible(!(sel && (stickies || texts)));  // there the text's options need the room
    gShape_->setVisible(tool == Tool::Shape);
    gFill_->setVisible((tool == Tool::Shape && !isLine) || (sel && closed));
    gSize_->setVisible(tool == Tool::Pen || tool == Tool::Highlighter || tool == Tool::Eraser || tool == Tool::Shape || (sel && (strokes || shapes)));
    gOpacity_->setVisible(tool == Tool::Pen || tool == Tool::Highlighter);
    gSmooth_->setVisible(tool == Tool::Pen || tool == Tool::Highlighter);
    gEraser_->setVisible(tool == Tool::Eraser);
    gDash_->setVisible(shape && (tool == Tool::Shape || sel));
    gText_->setVisible(text || tool == Tool::Sticky);
    gTextFill_->setVisible(tool == Tool::Text || (sel && texts && !stickies));
    gSticky_->setVisible(tool == Tool::Sticky || (sel && stickies));
    gArrange_->setVisible(sel && !items.isEmpty() && !canvas_->editingText());
    gSelect_->setVisible((sel || tool == Tool::Lasso) && items.isEmpty() && !crop);
    gSnap_->setVisible((sel && items.isEmpty() && !crop) || tool == Tool::Shape || tool == Tool::Frame);
    gBrush_->setVisible(tool == Tool::Pen);
    gLine_->setVisible(lineActive() && (tool == Tool::Shape || sel));
    gAlign_->setVisible(sel && !items.isEmpty() && !canvas_->editingText() && !crop);
    groupBtn_->setVisible(items.size() > 1);
    groupBtn_->setChecked(canvas_->canUngroup());
    gFillTool_->setVisible(tool == Tool::Fill);
    gFrame_->setVisible(sel && frames);
    gCrop_->setVisible(crop);
    gMask_->setVisible(canvas_->maskEdit() != 0);
    gPicture_->setVisible(sel && images && !crop);
    if (crop) gArrange_->hide();
    brush_->setIcon(QIcon(brushSample(o.brush, QSize(64, 24), t().text, devicePixelRatioF(), o.brush == StrokeItem::Round ? 5 : 8)));
    brush_->setToolTip(tx(BRUSHES[qBound(0, o.brush, 7)]));
    headA_->setIcon(QIcon(headPicture(headA, false, t().text, devicePixelRatioF())));
    headB_->setIcon(QIcon(headPicture(headB, true, t().text, devicePixelRatioF())));
    for (int i = 0; i < routes_.size(); ++i) routes_[i]->setChecked(i == route);
    gradient_->setChecked(grad != 0);
    moreShapes_->setChecked(o.shape > ShapeItem::Arrow);
    theme::setButtonIcon(moreShapes_, o.shape > ShapeItem::Arrow ? shapeIcons[o.shape] : "down");
    optionsPanel_->setVisible(tool != Tool::Hand && tool != Tool::Laser);

    QColor c = o.color;
    const QTextCharFormat cf = canvas_->currentFormat();
    if (sel && !items.isEmpty()) {
        if (texts && cf.foreground().style() != Qt::NoBrush) c = cf.foreground().color();
        else if (selColor.isValid()) c = selColor;
    }
    color_->setColor(c);
    for (auto* b : std::as_const(swatches_)) {
        auto* s = static_cast<Swatch*>(b);
        const bool note = s->property("note").toBool();
        const bool cur = note ? s->color() == (sel && stickies ? selFill : o.stickyColor) : s->color() == c;
        if (cur != s->current) {
            s->current = cur;
            s->update();
        }
    }
    fill_->setColor(sel && closed ? selFill : o.fill);
    textFill_->setColor(sel && texts ? selFill : o.textFill);
    sticky_->setColor(sel && stickies ? selFill : o.stickyColor);
    dash_->setChecked(sel && shapes ? selDash : o.dashed);
    for (auto* b : std::as_const(shapeButtons_)) b->setChecked(b->property("shape").toInt() == o.shape);

    const double size = tool == Tool::Eraser ? o.eraserSize : tool == Tool::Highlighter ? o.highlighterSize : tool == Tool::Shape ? o.shapeWidth : sel && selWidth > 0 ? selWidth : o.penSize;
    sizeLabel_->setText(tx(tool == Tool::Shape || (sel && shapes && !strokes) ? "Line" : "Size"));
    Q_UNUSED(lines);
    size_->setValue(sliderFromSize(size));
    sizeSpin_->setValue(qRound(size));
    const int op = tool == Tool::Highlighter ? o.highlighterOpacity : o.penOpacity;
    opacity_->setValue(op);
    opacitySpin_->setValue(op);
    autoSelect_->setChecked(o.autoSelect);

    const bool have = text && (canvas_->editingText() || texts);
    // what the text itself doesn't say comes from its box
    QString family = o.font;
    int px = qRound(o.fontSize);
    for (auto& it : items)
        if (have && it->kind() == Item::Text) {
            const auto s = std::static_pointer_cast<const TextItem>(it);
            family = s->family;
            px = qRound(s->size);
            break;
        }
    const QStringList fams = cf.fontFamilies().toStringList();
    if (have && !fams.isEmpty()) family = fams.first();
    if (have && cf.intProperty(QTextFormat::FontPixelSize) > 0) px = cf.intProperty(QTextFormat::FontPixelSize);
    font_->setCurrentText(family);
    font_->lineEdit()->setCursorPosition(0);
    fontSize_->setValue(px);
    bold_->setChecked(have && cf.fontWeight() >= QFont::Bold);
    italic_->setChecked(have && cf.fontItalic());
    under_->setChecked(have && cf.fontUnderline());
    strike_->setChecked(have && cf.fontStrikeOut());
    const Qt::Alignment al = canvas_->currentAlignment() & Qt::AlignHorizontal_Mask;
    for (auto* b : std::as_const(alignButtons_)) {
        const auto a = Qt::Alignment(b->property("align").toInt());
        b->setChecked(have && (a & al || (a == Qt::AlignLeft && !al)));
    }
    busy_ = false;
    if (isVisible() && optionsTo_.isValid()) {  // at once: for a moment it would be too small for what is in it now
        options_->body()->layout()->activate();
        placeOverlays();
    }
    placeTimer_.start();
}

void BoardPage::refreshStatus() {
    const Node* n = board_->node(board_->active());
    stLayer_->setText(n ? n->name : QString());
    const int c = board_->itemCount(), l = board_->layerCount();
    stCount_->setText(c == 1 && l == 1 ? tx("1 object on 1 layer") : l == 1 ? tx("%1 objects on 1 layer").arg(c) : c == 1 ? tx("1 object on %1 layers").arg(l) : tx("%1 objects on %2 layers").arg(c).arg(l));
    const QString z = QString("%1%").arg(qRound(canvas_->zoom() * 100));
    stZoom_->setText(z);
    zoomBtn_->setText(z);
}

QList<QWidget*> BoardPage::statusWidgets() { return {stPos_, stLayer_, stCount_, stZoom_}; }

// ---------------------------------------------------------------- files
bool BoardPage::isModified() const { return isLocked() ? sealedModified_ : !twin_ && (board_->isModified() || canvas_->editingText()); }

bool BoardPage::isBlank() const { return !twin_ && !isLocked() && path_.isEmpty() && board_->itemCount() == 0 && !board_->canUndo(); }

bool BoardPage::load(const QString& path, QString* err) {
    if (twin_) return twin_->load(path, err);
    QByteArray data;
    if (!textio::readFile(path, &data, err)) return false;
    if (crypto::isSealed(data)) {
        QByteArray plain;
        if (!key_.isValid() || !crypto::openWith(data, key_, &plain)) {
            setPath(path);
            setSealed(data, false);
            return true;
        }
        data = plain;
    } else key_.wipe();
    if (!board_->fromBytes(data, err)) return false;
    setPath(path);
    QTimer::singleShot(0, canvas_, [this] { canvas_->fit(false); });
    return true;
}

bool BoardPage::save(const QString& path, QString* err) {
    if (twin_) return twin_->save(path, err);
    if (isLocked()) {
        if (!textio::writeFile(path, sealed_, err)) return false;
        sealedModified_ = false;
        setPath(path);
        return true;
    }
    if (!property("quiet").toBool()) canvas_->finishText();
    const QByteArray out = key_.isValid() ? crypto::seal(board_->toBytes(), key_, "board") : board_->toBytes();
    if (!key_.isValid()) history::keepOld(path);
    if (!textio::writeFile(path, out, err)) return false;
    history::keep(path, out, property("quiet").toBool());
    board_->setSaved();
    setPath(path);
    return true;
}

QByteArray BoardPage::contents() {
    canvas_->finishText();
    return board_->toBytes();
}

bool BoardPage::setContents(const QByteArray& b) {
    QString err;
    if (!board_->fromBytes(b, &err)) return false;
    QTimer::singleShot(0, canvas_, [this] { canvas_->fit(false); });
    return true;
}

void BoardPage::emptyOut() {
    canvas_->finishText();
    board_->clear();
    canvas_->update();
}

void BoardPage::setDirty(bool on) {
    if (on) board_->setUnsaved();
    else board_->setSaved();
}

QJsonObject BoardPage::state(const QString& dir) const {
    if (twin_) return {};
    const QPointF c = canvas_->center();
    QJsonObject o{{"kind", "board"}, {"path", path_}, {"zoom", canvas_->zoom()}, {"cx", c.x()}, {"cy", c.y()}, {"layers", showLayers_}};
    if (isModified() || (path_.isEmpty() && !isBlank())) {
        const QString file = uid_ + (isProtected() ? ".locked" : ".freepad");
        QString err;
        if (textio::writeFile(dir + "/" + file, isLocked() ? sealed_ : key_.isValid() ? crypto::seal(board_->toBytes(), key_, "board") : board_->toBytes(), &err)) {
            o["buffer"] = file;
            o["modified"] = isModified();
            o["disk"] = diskTime_.toMSecsSinceEpoch();
        } else {
            o["failed"] = true;
        }
    }
    return o;
}

void BoardPage::restore(const QJsonObject& o, const QString& dir) {
    const QString path = o["path"].toString(), buffer = o["buffer"].toString();
    QByteArray data;
    QString err;
    if (!buffer.isEmpty() && textio::readFile(dir + "/" + buffer, &data, nullptr) && crypto::isSealed(data)) {
        setPath(path);
        if (o.contains("disk") && !path.isEmpty()) diskTime_ = QDateTime::fromMSecsSinceEpoch(o["disk"].toInteger());
        setSealed(data, o["modified"].toBool(true));
    } else if (!buffer.isEmpty() && textio::readFile(dir + "/" + buffer, &data, nullptr) && board_->fromBytes(data, &err)) {
        setPath(path);
        if (o.contains("disk") && !path.isEmpty()) diskTime_ = QDateTime::fromMSecsSinceEpoch(o["disk"].toInteger());
        if (o["modified"].toBool(true)) board_->setUnsaved();
    } else if (!path.isEmpty()) {
        if (textio::readFile(path, &data, &err) && crypto::isSealed(data)) {
            setPath(path);
            setSealed(data, false);
        } else if (data.isEmpty() || !board_->fromBytes(data, &err)) emit message(QString("%1: %2").arg(QFileInfo(path).fileName(), err));
        else setPath(path);
    }
    showLayers_ = o["layers"].toBool(true);
    if (!compact_) {
        layers_->setVisible(showLayers_);
        layersBtn_->setChecked(showLayers_);
    }
    if (o.contains("zoom")) {
        const double z = o["zoom"].toDouble(1);
        const QPointF c(o["cx"].toDouble(), o["cy"].toDouble());
        QTimer::singleShot(0, canvas_, [this, z, c] { canvas_->setView(z, c); });
    }
}

QSize BoardPage::contentSize() const {
    const QRectF b = board_->contentBounds();
    const QSize chrome(64 + (layers_->isVisible() && !compact_ ? layers_->width() : 0), 110);
    if (b.isEmpty()) return QSize(420, 340);
    return (b.size() * canvas_->zoom()).toSize().expandedTo(QSize(240, 200)) + chrome + QSize(40, 20);
}

void BoardPage::undo() {
    if (canvas_->editingText()) canvas_->textUndo(false);
    else board_->undo();
}

void BoardPage::redo() {
    if (canvas_->editingText()) canvas_->textUndo(true);
    else board_->redo();
}

void BoardPage::cut() { canvas_->copySelection(true); }
void BoardPage::copy() { canvas_->copySelection(false); }
void BoardPage::paste() { canvas_->paste(); }
void BoardPage::remove() { canvas_->deleteSelection(); }
void BoardPage::selectAll() { canvas_->selectAll(); }
void BoardPage::zoomIn() { canvas_->zoomStep(true); }
void BoardPage::zoomOut() { canvas_->zoomStep(false); }
void BoardPage::zoomReset() { canvas_->zoomReset(); }

void BoardPage::print() {
    canvas_->finishText();
    const QRectF b = board_->contentBounds().adjusted(-20, -20, 20, 20);
    if (board_->itemCount() == 0) return toast("There is nothing to print yet.");
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(title());
    printer.setPageOrientation(b.width() > b.height() ? QPageLayout::Landscape : QPageLayout::Portrait);
    QPrintDialog dlg(&printer, this);
    if (dlg.exec() != QDialog::Accepted) return;
    const QImage img = board_->render(board_->root(), b, qMin(3.0, 8000 / qMax(b.width(), b.height())), board_->state().background);
    QPainter p(&printer);
    const QRectF page = QRectF(QPointF(0, 0), printer.pageLayout().paintRectPixels(printer.resolution()).size());
    const QSizeF s = QSizeF(img.size()).scaled(page.size(), Qt::KeepAspectRatio);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(QPointF((page.width() - s.width()) / 2, (page.height() - s.height()) / 2), s), img);
}

void BoardPage::exportImage() {
    canvas_->finishText();
    if (board_->itemCount() == 0) return toast("There is nothing to export yet.");
    const QString dir = path_.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) : QFileInfo(path_).absolutePath();
    const QString name = path_.isEmpty() ? untitled_ : QFileInfo(path_).completeBaseName();
    const QString f1 = "PNG image (*.png)", f2 = "PNG image, transparent background (*.png)", f3 = "JPEG image (*.jpg)", f4 = "PDF document (*.pdf)", f5 = "PDF document, a page per frame (*.pdf)", f6 = "SVG drawing (*.svg)";
    QString chosen;
    const QString file = QFileDialog::getSaveFileName(this, "Export as picture", dir + "/" + name + ".png", QStringList{f1, f2, f3, f6, f4, f5}.join(";;"), &chosen);
    if (file.isEmpty()) return;
    const QString err = chosen == f5 ? exportPages(file) : exportTo(file, chosen == f2);
    toast(err.isEmpty() ? "Saved " + QFileInfo(file).fileName() : "Couldn't export: " + err);
}

QString BoardPage::exportPages(const QString& file) {
    canvas_->finishText();
    const auto frames = board_->frames();
    if (frames.isEmpty()) return tx("there are no frames. Draw some around parts of the board first (F)");
    QPdfWriter pdf(file);
    pdf.setResolution(144);
    pdf.setPageMargins(QMarginsF(0, 0, 0, 0));
    QPainter p;
    for (int i = 0; i < frames.size(); ++i) {
        const QRectF a = frames[i]->outline().boundingRect();
        pdf.setPageSize(QPageSize(a.size() * .75, QPageSize::Point, QString(), QPageSize::ExactMatch));
        if (i == 0 ? !p.begin(&pdf) : !pdf.newPage()) return tx("the file couldn't be written");
        p.drawImage(QRectF(0, 0, pdf.width(), pdf.height()), board_->render(board_->root(), a, qMin(3.0, 6000 / qMax(a.width(), a.height())), board_->state().background));
    }
    return {};
}

QString BoardPage::exportTo(const QString& file, bool transparent) {
    canvas_->finishText();
    const QRectF b = board_->contentBounds().adjusted(-20, -20, 20, 20);
    const bool pdfFile = file.endsWith(".pdf", Qt::CaseInsensitive);
    if (file.endsWith(".svg", Qt::CaseInsensitive)) {
        QString bad;
        textio::writeFile(file, board_->toSvg(b, transparent ? QColor(Qt::transparent) : board_->state().background).toUtf8(), &bad);
        return bad;
    }
    const double scale = qMin(pdfFile ? 3.0 : 2.0, 12000 / qMax(b.width(), b.height()));
    QImage img = board_->render(board_->root(), b, scale, transparent ? QColor(Qt::transparent) : board_->state().background);
    QString err;
    if (pdfFile) {
        QPdfWriter pdf(file);
        pdf.setResolution(144);
        pdf.setPageMargins(QMarginsF(0, 0, 0, 0));
        pdf.setPageSize(QPageSize(b.size() * .75, QPageSize::Point, QString(), QPageSize::ExactMatch));
        QPainter p;
        if (!p.begin(&pdf)) err = "the file couldn't be written";
        else p.drawImage(QRectF(0, 0, pdf.width(), pdf.height()), img);
    } else {
        if (file.endsWith(".jpg", Qt::CaseInsensitive) || file.endsWith(".jpeg", Qt::CaseInsensitive)) img = img.convertToFormat(QImage::Format_RGB32);
        QImageWriter w(file);
        w.setQuality(95);
        if (!w.write(img)) err = w.errorString();
    }
    return err;
}

void BoardPage::insertImage() {
    QStringList ext;
    for (auto& f : QImageReader::supportedImageFormats()) ext << "*." + QString::fromLatin1(f);
    const QStringList files = QFileDialog::getOpenFileNames(this, "Insert image", QStandardPaths::writableLocation(QStandardPaths::PicturesLocation), "Images (" + ext.join(' ') + ")");
    QPointF d;
    for (auto& f : files) {
        canvas_->insertImageFile(f, canvas_->center() + d);
        d += QPointF(24, 24);
    }
    canvas_->setFocus();
}

void BoardPage::layerOrCopy() {
    if (canvas_->selection().isEmpty()) {
        board_->duplicateNode(board_->active());
        return;
    }
    // Photoshop's "layer via copy"
    QVector<ItemPtr> copies;
    for (auto& it : canvas_->selectedItems()) {
        auto c = it->clone();
        c->id = Item::newId();
        copies << c;
    }
    const int id = board_->addLayer();
    QVector<int> ids;
    for (auto& c : copies) {
        board_->addItem(id, c);
        ids << c->id;
    }
    board_->commit("Layer via copy", "via-copy");
    canvas_->select(ids);
}

void BoardPage::mergeDown() {
    QString why;
    if (!board_->mergeDown(board_->active(), &why) && !why.isEmpty()) toast(why);
}

void BoardPage::insertPdf(const QString& file, int from, int to) {
    if (pdfStop_) return emit message(tx("A PDF is being read already."));
    auto stop = pdfStop_ = std::make_shared<std::atomic_bool>(false);
    emit message(tx("Reading %1…").arg(QFileInfo(file).fileName()));
    QPointer<BoardPage> self(this);
    auto failed = [self](const QString& err) {
        QMetaObject::invokeMethod(qApp, [self, err] {
            if (!self) return;
            self->pdfStop_ = nullptr;
            emit self->message(err.isEmpty() ? tx("That isn't a PDF, or it has a password.") : err);
        });
    };
    auto render = [self, file, stop, failed](int a, int b) {
        QThreadPool::globalInstance()->start([=] {
            QString err;
            auto pages = std::make_shared<QVector<QPair<int, QImage>>>();
            const bool ok = pdfpages::render(file, a, b, 1240, [&](int i, const QImage& img) {
                pages->append({i, img});
                if (b - a > 4)
                    QMetaObject::invokeMethod(qApp, [self, i, a, b] {
                        if (self) emit self->message(tx("Page %1 of %2").arg(i - a + 1).arg(b - a + 1));
                    });
                return !*stop;
            }, &err);
            if (!ok) return failed(err);
            QMetaObject::invokeMethod(qApp, [self, pages, file] {
                if (self) self->addPdf(*pages, QFileInfo(file).completeBaseName());
            });
        });
    };
    if (from >= 0) return render(from, to);
    QThreadPool::globalInstance()->start([=] {
        QString err;
        const int n = pdfpages::count(file, &err);
        if (n < 1) return failed(err);
        QMetaObject::invokeMethod(qApp, [self, n, render] {
            if (!self) return;
            if (n == 1) return render(0, 0);
            QDialog d(self->window());
            d.setWindowTitle(tx("Pages"));
            auto* v = new QVBoxLayout(&d);
            v->setContentsMargins(18, 16, 18, 16);
            v->setSpacing(12);
            v->addWidget(theme::label(tx("The PDF has %1 pages. Which ones?").arg(n), theme::Type::Body));
            auto* h = new QHBoxLayout;
            auto* a = new QSpinBox;
            auto* b = new QSpinBox;
            for (auto* s : {a, b}) {
                s->setRange(1, n);
                s->setMinimumHeight(30);
            }
            b->setValue(qMin(n, 20));
            h->addWidget(theme::label("From", theme::Type::Body, "dim"));
            h->addWidget(a, 1);
            h->addWidget(theme::label("to", theme::Type::Body, "dim"));
            h->addWidget(b, 1);
            v->addLayout(h);
            auto* hint = theme::label({}, theme::Type::Caption, "dim");
            auto say = [=] { hint->setText(tx("Up to about %1 MB of memory").arg(qMax(1, (b->value() - a->value() + 1)) * 7)); };
            connect(a, &QSpinBox::valueChanged, hint, say);
            connect(b, &QSpinBox::valueChanged, hint, say);
            say();
            v->addWidget(hint);
            auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
            connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
            v->addWidget(box);
            if (d.exec() != QDialog::Accepted) {
                self->pdfStop_ = nullptr;
                return;
            }
            render(qMin(a->value(), b->value()) - 1, qMax(a->value(), b->value()) - 1);
        });
    });
}

// each page a picture in a frame, on a locked layer, with a layer to write on above
void BoardPage::addPdf(const QVector<QPair<int, QImage>>& pages, const QString& name) {
    pdfStop_ = nullptr;
    if (pages.isEmpty()) return;
    const QRectF there = board_->contentBounds();
    double y = there.isEmpty() ? 0 : there.bottom() + 60;
    const double x = there.isEmpty() ? 0 : there.left(), W = 794;  // A4 at 96 dots to the inch
    const bool blank = board_->itemCount() == 0;
    const int layer = board_->addLayer(name);
    QRectF first;
    for (auto& p : pages) {
        const double h = W * p.second.height() / p.second.width();
        auto it = std::make_shared<ImageItem>();
        it->img = p.second;
        it->w = W;
        it->h = h;
        it->c = QPointF(x + W / 2, y + h / 2);
        board_->addItem(layer, it);
        auto f = std::make_shared<FrameItem>();
        f->title = tx("Page %1").arg(p.first + 1);
        f->w = W;
        f->h = h;
        f->c = it->c;
        board_->addItem(layer, f);
        if (first.isEmpty()) first = QRectF(x, y, W, h);
        y += h + 60;
    }
    if (Node* n = board_->edit(layer)) n->locked = true;
    board_->addLayer(tx("Notes"));
    board_->commit("PDF");
    Q_UNUSED(blank);
    const double z = qMin(1.0, qMin((canvas_->width() - 120) / first.width(), (canvas_->height() - 130) / first.height()));
    canvas_->setView(qMax(.2, z), first.center(), true);
    emit message(tx(pages.size() == 1 ? "%1 page. Write on it; its layer is locked." : "%1 pages. Write on them; their layer is locked.").arg(pages.size()));
}

void BoardPage::fillBoardMenu(QMenu* m) {
    const BoardState& s = board_->state();
    const char* grids[] = {"No grid", "Dots", "Squares", "Ruled lines"};
    auto* g = new QActionGroup(m);
    for (int i = 0; i < 4; ++i) {
        QAction* a = m->addAction(grids[i], this, [this, i] { board_->setBackground(board_->state().background, i); });
        a->setCheckable(true);
        a->setChecked(s.grid == i);
        g->addAction(a);
    }
    m->addSeparator();
    const std::pair<const char*, const char*> bgs[] = {{"Dark", "#17171a"}, {"Black", "#000000"}, {"Slate", "#22303c"}, {"Chalkboard", "#1f3a2e"}, {"Paper", "#fbf7ee"}, {"White", "#ffffff"}};
    for (auto& [name, c] : bgs) {
        const QColor col = hex(c);
        QPixmap pm(32, 32);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        drawSwatch(p, QRectF(3, 3, 26, 26), col);
        p.end();
        QAction* a = m->addAction(QIcon(pm), name, this, [this, col] { setBackgroundColor(col); });
        a->setCheckable(true);
        a->setChecked(s.background == col);
    }
    m->addAction("Other colour…", this, [this] {
        const QColor c = QColorDialog::getColor(board_->state().background, this, "Background");
        if (c.isValid()) setBackgroundColor(c);
    });
}

void BoardPage::setBackgroundColor(const QColor& c) {
    board_->setBackground(c, board_->state().grid);
    // white ink on white paper helps nobody
    const double lum = .3 * c.redF() + .59 * c.greenF() + .11 * c.blueF();
    const QColor light("#f4f4f6"), dark("#1d1d20");
    if (lum > .6 && Canvas::opt.color == light) Canvas::opt.color = dark;
    else if (lum < .4 && Canvas::opt.color == dark) Canvas::opt.color = light;
    refreshOptions();
}

// ---------------------------------------------------------------- layout
void BoardPage::toggleLayers() {
    motion::Change change(compact_ ? static_cast<QWidget*>(this) : split_);
    const QRect was = layers_->geometry();
    if (compact_) {
        overlayShown_ = !overlayShown_;
        layers_->setVisible(overlayShown_);
        layersBtn_->setChecked(overlayShown_);
    } else {
        showLayers_ = !showLayers_;
        layers_->setVisible(showLayers_);
        layersBtn_->setChecked(showLayers_);
    }
    const bool in = layersShown();
    if (change.wanted()) change.panel(Qt::RightEdge, in ? std::function<QRect()>([this] { return layers_->geometry(); }) : [was] { return was; }, in);
    placeTimer_.start();
    emit statusChanged();
}

bool BoardPage::layersShown() const { return compact_ ? overlayShown_ : showLayers_; }

void BoardPage::setCompact(bool on) {
    for (auto* b : viewPanel_->findChildren<QToolButton*>())
        if (b->property("wide").toBool()) b->setVisible(!on);
    historyPanel_->setVisible(!on);
    if (on != compact_) {
        compact_ = on;
        if (on) {  // small window: the layers float above the canvas instead of taking its space
            layers_->setParent(this);
            layers_->setVisible(overlayShown_);
            layersBtn_->setChecked(overlayShown_);
        } else {
            split_->addWidget(layers_);
            split_->setCollapsible(1, false);
            split_->setStretchFactor(1, 0);
            split_->setSizes({qMax(100, split_->width() - layersWidth_), layersWidth_});
            layers_->setVisible(showLayers_);
            layersBtn_->setChecked(showLayers_);
        }
    }
    placeTimer_.start();
}

// It has its size at once, so nothing in it is squeezed; what it gained is uncovered from where it was.
void BoardPage::optionsStep() {
    const double k = optionsWay_.now();
    if (k <= 0) return;
    if (k >= 1 || optionsFrom_.width() >= optionsTo_.width()) return optionsPanel_->clearMask();
    const double l = optionsFrom_.left() + (optionsTo_.left() - optionsFrom_.left()) * k, r = optionsFrom_.right() + (optionsTo_.right() - optionsFrom_.right()) * k;
    optionsPanel_->setMask(QRegion(QRectF(l - optionsTo_.left(), 0, r - l + 1, optionsTo_.height()).toAlignedRect()));
}

void BoardPage::placeOverlays() {
    const int S = FloatingPanel::SHADOW, gap = compact_ ? 6 : 12;
    const int cw = canvas_->width(), ch = canvas_->height();
    if (compact_) {
        const int w = qMin(250, width() - 50);
        layers_->setGeometry(width() - w, 0, w, height());
        layers_->raise();
    }
    auto put = [&](FloatingPanel* f, int x, int y, int w, int h) {  // x, y, w, h of what you see, without the shadow
        f->setGeometry(x - S, y - (S - 4), w + 2 * S, h + 2 * S);
        f->raise();
    };
    // tools: as tall as they need, or as the window allows
    const int toolW = 36 + 10;
    const int want = tools_->body()->sizeHint().height() + 10;
    const int room = ch - 2 * gap - (compact_ ? 0 : 50);
    const int toolH = qMin(want, qMax(60, room));
    const int toolY = compact_ ? gap : qMax(gap, (ch - toolH) / 2 - 4);
    put(toolsPanel_, gap, toolY, toolW, toolH);
    // options: centred above the canvas, clear of the tools
    const int left = compact_ || toolY < 70 ? gap + toolW + gap : gap;
    const int most = cw - left - gap;
    const int optW = qMin(options_->body()->sizeHint().width() + 16, most);
    const int optX = qBound(left, (cw - optW) / 2, qMax(left, cw - gap - optW));
    {  // the bar for the tool gets as wide as that needs
        const QRect to(optX - S, gap - (S - 4), qMax(60, optW) + 2 * S, 40 + 2 * S);
        optionsPanel_->raise();
        if (to != optionsTo_) {
            const bool moves = optionsTo_.isValid() && optionsPanel_->isVisible() && optionsTo_.y() == to.y() && placedAt_ == canvas_->size();
            optionsFrom_ = optionsPanel_->geometry();
            optionsTo_ = to;
            optionsWay_.set(0);
            optionsPanel_->setGeometry(to);
            if (moves && motion::on() && optionsFrom_.width() < to.width()) {
                const QRect was(optionsFrom_.left() - to.left(), 0, optionsFrom_.width(), to.height());
                optionsPanel_->setMask(QRegion(was));
                optionsWay_.to(1, motion::FAST, motion::Ease::Enter);
            } else {
                optionsWay_.set(1);
                optionsPanel_->clearMask();
            }
        } else {
            optionsPanel_->setGeometry(to);
        }
        placedAt_ = canvas_->size();
    }
    const int hist = historyPanel_->body()->sizeHint().width();
    put(historyPanel_, gap, ch - gap - 36, hist, 36);
    const int vw = viewPanel_->body()->sizeHint().width();
    put(viewPanel_, cw - gap - vw, ch - gap - 36, vw, 36);
    canvas_->insets = QMargins(gap + toolW, optionsPanel_->isHidden() ? 0 : gap + 40, 0, gap + 36);
    // two panels at the bottom need room between them
    historyPanel_->setVisible(!compact_ && cw > hist + vw + 3 * gap);
}

void BoardPage::resizeEvent(QResizeEvent* e) {
    Page::resizeEvent(e);
    placeTimer_.start();
}

bool BoardPage::eventFilter(QObject* o, QEvent* e) {
    if (o == canvas_ && e->type() == QEvent::Resize) placeTimer_.start();
    return Page::eventFilter(o, e);
}

void BoardPage::showEvent(QShowEvent* e) {
    Page::showEvent(e);
    connect(split_, &QSplitter::splitterMoved, &placeTimer_, qOverload<>(&QTimer::start), Qt::UniqueConnection);
    placeTimer_.start();
}

// ---------------------------------------------------------------- settings
void BoardPage::loadOptions(QSettings& qs) {
    ToolOptions& o = Canvas::opt;
    auto color = [&](const char* k, QColor& c) {
        const QVariant v = qs.value(QLatin1String(k));
        if (v.isValid()) c = QColor::fromRgba(v.toUInt());
    };
    color("board/color", o.color);
    color("board/fill", o.fill);
    color("board/textFill", o.textFill);
    color("board/sticky", o.stickyColor);
    o.penSize = qBound(1.0, qs.value("board/pen", o.penSize).toDouble(), 400.0);
    o.highlighterSize = qBound(1.0, qs.value("board/highlighter", o.highlighterSize).toDouble(), 400.0);
    o.eraserSize = qBound(1.0, qs.value("board/eraser", o.eraserSize).toDouble(), 400.0);
    o.penOpacity = qBound(5, qs.value("board/penOpacity", o.penOpacity).toInt(), 100);
    o.highlighterOpacity = qBound(5, qs.value("board/hlOpacity", o.highlighterOpacity).toInt(), 100);
    o.smoothing = qBound(0, qs.value("board/smoothing", o.smoothing).toInt(), 100);
    o.pressure = qs.value("board/pressure", o.pressure).toBool();
    o.eraseWhole = qs.value("board/whole", o.eraseWhole).toBool();
    o.shape = ShapeItem::Type(qBound(0, qs.value("board/shape", int(o.shape)).toInt(), int(ShapeItem::Cylinder)));
    o.shapeWidth = qBound(1.0, qs.value("board/line", o.shapeWidth).toDouble(), 400.0);
    o.dashed = qs.value("board/dashed", o.dashed).toBool();
    o.font = qs.value("board/font", o.font).toString();
    o.fontSize = qBound(4.0, qs.value("board/fontSize", o.fontSize).toDouble(), 400.0);
    o.autoSelect = qs.value("board/autoSelect", o.autoSelect).toBool();
    o.textOnNewLayer = qs.value("board/textLayer", o.textOnNewLayer).toBool();
    color("board/fill2", o.fill2);
    o.brush = qBound(0, qs.value("board/brush", o.brush).toInt(), 7);
    o.tidy = qs.value("board/tidy", o.tidy).toBool();
    o.snap = qs.value("board/snap", o.snap).toBool();
    o.snapGrid = qs.value("board/snapGrid", o.snapGrid).toBool();
    o.attach = qs.value("board/attach", o.attach).toBool();
    o.headA = qBound(0, qs.value("board/headA", o.headA).toInt(), 5);
    o.headB = qBound(-1, qs.value("board/headB", o.headB).toInt(), 5);
    o.route = qBound(0, qs.value("board/route", o.route).toInt(), 2);
    o.grad = qBound(0, qs.value("board/grad", o.grad).toInt(), 2);
    o.gradAngle = qBound(0.0, qs.value("board/gradAngle", o.gradAngle).toDouble(), 360.0);
    o.fillTolerance = qBound(0, qs.value("board/tolerance", o.fillTolerance).toInt(), 200);
    ColorButton::recent.clear();
    for (auto& v : qs.value("board/recent").toStringList()) ColorButton::recent << QColor::fromString(v);
}

void BoardPage::saveOptions(QSettings& qs) {
    const ToolOptions& o = Canvas::opt;
    qs.setValue("board/color", o.color.rgba());
    qs.setValue("board/fill", o.fill.rgba());
    qs.setValue("board/textFill", o.textFill.rgba());
    qs.setValue("board/sticky", o.stickyColor.rgba());
    qs.setValue("board/pen", o.penSize);
    qs.setValue("board/highlighter", o.highlighterSize);
    qs.setValue("board/eraser", o.eraserSize);
    qs.setValue("board/penOpacity", o.penOpacity);
    qs.setValue("board/hlOpacity", o.highlighterOpacity);
    qs.setValue("board/smoothing", o.smoothing);
    qs.setValue("board/pressure", o.pressure);
    qs.setValue("board/whole", o.eraseWhole);
    qs.setValue("board/shape", int(o.shape));
    qs.setValue("board/line", o.shapeWidth);
    qs.setValue("board/dashed", o.dashed);
    qs.setValue("board/font", o.font);
    qs.setValue("board/fontSize", o.fontSize);
    qs.setValue("board/autoSelect", o.autoSelect);
    qs.setValue("board/textLayer", o.textOnNewLayer);
    qs.setValue("board/fill2", o.fill2.rgba());
    qs.setValue("board/brush", o.brush);
    qs.setValue("board/tidy", o.tidy);
    qs.setValue("board/snap", o.snap);
    qs.setValue("board/snapGrid", o.snapGrid);
    qs.setValue("board/attach", o.attach);
    qs.setValue("board/headA", o.headA);
    qs.setValue("board/headB", o.headB);
    qs.setValue("board/route", o.route);
    qs.setValue("board/grad", o.grad);
    qs.setValue("board/gradAngle", o.gradAngle);
    qs.setValue("board/tolerance", o.fillTolerance);
    QStringList rec;
    for (auto& c : std::as_const(ColorButton::recent)) rec << c.name(QColor::HexArgb);
    qs.setValue("board/recent", rec);
}
