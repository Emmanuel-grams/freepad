#include "pdfpage.h"

#include <QApplication>
#include <QButtonGroup>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QThreadPool>
#include <QVBoxLayout>
#include <cmath>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../board/boardpage.h"
#include "../history.h"
#include "../i18n.h"
#include "../math/winwords.h"
#include "../textio.h"
#include "../theme.h"
#include "../widgets.h"
#include "pdfdialogs.h"
#include "pdfpanels.h"

using theme::t;
using namespace pdf;
using PdfTool = pdf::Tool;  // the whiteboard has one of its own

namespace {
const char* QUICK[] = {"#dc2828", "#1c50c8", "#2ea043", "#141414", "#ffe04d", "#ff9d2e"};

QString said(File::Error e) {
    switch (e) {
    case File::Unreadable: return tx("The file can't be opened.");
    case File::NotPdf: return tx("That isn't a PDF.");
    case File::NeedsPassword: return tx("It needs its password.");
    case File::Unknown: return tx("It is protected in a way Freepad doesn't know.");
    default: return tx("It is damaged, and its pages can't be read.");
    }
}

class Dot : public QToolButton {
public:
    explicit Dot(const QColor& c) : c_(c) {
        setFixedSize(26, 28);
        setFocusPolicy(Qt::NoFocus);
        setAccessibleName(c.name());
    }
    QColor c_;

protected:
    void paintEvent(QPaintEvent* e) override {
        QToolButton::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(t().border, 1));
        p.setBrush(c_);
        p.drawEllipse(QRectF(width() / 2. - 8, height() / 2. - 8, 16, 16));
    }
};

Mark::Kind kindFor(PdfTool x) {
    switch (x) {
    case PdfTool::Highlight: return Mark::Highlight;
    case PdfTool::Underline: return Mark::Underline;
    case PdfTool::Strike: return Mark::Strike;
    case PdfTool::Squiggly: return Mark::Squiggly;
    case PdfTool::Pen: return Mark::Ink;
    case PdfTool::Marker: return Mark::Marker;
    case PdfTool::Text: return Mark::Text;
    case PdfTool::Note: return Mark::Note;
    case PdfTool::Rect: return Mark::Rect;
    case PdfTool::Oval: return Mark::Oval;
    case PdfTool::Line: return Mark::Line;
    case PdfTool::Arrow: return Mark::Arrow;
    case PdfTool::Cover: return Mark::Cover;
    case PdfTool::Black: return Mark::Black;
    default: return Mark::Kept;
    }
}
PdfTool toolFor(Mark::Kind k) {
    for (PdfTool x : {PdfTool::Highlight, PdfTool::Underline, PdfTool::Strike, PdfTool::Squiggly, PdfTool::Pen, PdfTool::Marker, PdfTool::Text, PdfTool::Note, PdfTool::Rect, PdfTool::Oval, PdfTool::Line, PdfTool::Arrow, PdfTool::Cover})
        if (kindFor(x) == k) return x;
    return PdfTool::Select;
}
}  // namespace

PdfPage::PdfPage(QWidget* parent) : Page(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    view_ = new View;
    panel_ = new Panel(view_);
    setFocusProxy(view_);
    buildBar();
    v->addWidget(bar_);
    split_ = new QSplitter(Qt::Horizontal);
    split_->addWidget(panel_);
    split_->addWidget(view_);
    split_->setStretchFactor(0, 0);
    split_->setStretchFactor(1, 1);
    split_->setCollapsible(0, false);
    split_->setCollapsible(1, false);
    panel_->setMinimumWidth(170);
    split_->setSizes({panelWidth_, 800});
    connect(split_, &QSplitter::splitterMoved, this, [this] {
        if (!compact_ && panel_->isVisible()) panelWidth_ = panel_->width();
    });
    v->addWidget(split_, 1);

    view_->setAccessibleName("PDF");
    // room for the bar that floats above the pages, always: else they would jump when it comes and goes
    view_->setRoomAbove(46);
    // what the tool, or what is chosen, looks like
    optionsPanel_ = new FloatingPanel(view_);
    auto* ol = new QHBoxLayout(optionsPanel_->body());
    ol->setContentsMargins(8, 4, 8, 4);
    options_ = new Strip(Qt::Horizontal);
    ol->addWidget(options_);
    buildOptions();

    // where one is, at the bottom right
    viewPanel_ = new FloatingPanel(view_);
    auto* vl = new QHBoxLayout(viewPanel_->body());
    vl->setContentsMargins(4, 3, 4, 3);
    vl->setSpacing(0);
    auto* up = theme::iconButton("up", tx("Previous page"), 12);
    auto* down = theme::iconButton("down", tx("Next page"), 12);
    pageField_ = new QLineEdit;
    pageField_->setFixedSize(38, 26);
    pageField_->setAlignment(Qt::AlignCenter);
    pageField_->setValidator(new QIntValidator(1, 99999, pageField_));
    pageField_->setAccessibleName(tx("Page"));
    pageOf_ = theme::label({}, theme::Type::Body, "dim");
    auto* out = theme::iconButton("minus", theme::tip(tx("Zoom out"), "Ctrl+-"), 13);
    auto* in = theme::iconButton("add", theme::tip(tx("Zoom in"), "Ctrl+="), 13);
    zoomBtn_ = new QToolButton;
    zoomBtn_->setFixedSize(52, 29);
    zoomBtn_->setFocusPolicy(Qt::NoFocus);
    zoomBtn_->setToolTip(tx("Zoom"));
    zoomBtn_->setPopupMode(QToolButton::InstantPopup);
    fitBtn_ = theme::iconButton("fit", tx("Whole page, or as wide as the window"), 15);
    for (QWidget* w : std::initializer_list<QWidget*>{up, pageField_, pageOf_, down, theme::vline(), out, zoomBtn_, in, fitBtn_}) vl->addWidget(w);
    for (auto* w : {out, in}) w->setProperty("wide", true);
    auto zoomMenu = [this](QToolButton* b) {
        auto* m = new QMenu(b);
        m->addAction(tx("As wide as the window"), this, [this] { view_->setFit(View::Fit::Width); });
        m->addAction(tx("Whole page"), this, [this] { view_->setFit(View::Fit::Page); });
        m->addSeparator();
        for (int p : {50, 75, 100, 125, 150, 200, 300, 400})
            m->addAction(QString("%1%").arg(p), this, [this, p] {
                view_->setFit(View::Fit::None);
                view_->setZoom(p / 100.);
            });
        b->setMenu(m);
    };
    zoomMenu(zoomBtn_);
    connect(up, &QToolButton::clicked, this, [this] { view_->goTo(view_->currentPage() - (view_->twoUp() ? 2 : 1), -1, false); });
    connect(down, &QToolButton::clicked, this, [this] { view_->goTo(view_->currentPage() + (view_->twoUp() ? 2 : 1), -1, false); });
    connect(out, &QToolButton::clicked, this, [this] { view_->zoomStep(-1); });
    connect(in, &QToolButton::clicked, this, [this] { view_->zoomStep(1); });
    connect(fitBtn_, &QToolButton::clicked, this, [this] { view_->setFit(view_->fit() == View::Fit::Width ? View::Fit::Page : View::Fit::Width); });
    connect(pageField_, &QLineEdit::returnPressed, this, [this] {
        view_->goTo(qBound(1, pageField_->text().toInt(), view_->pageCount()) - 1);
        view_->setFocus();
    });

    // something to know, or to decide
    notice_ = new FloatingPanel(view_);
    auto* nl = new QHBoxLayout(notice_->body());
    nl->setContentsMargins(14, 5, 6, 5);
    nl->setSpacing(8);
    noticeText_ = theme::label({}, theme::Type::Body);
    noticeA_ = new QPushButton;
    noticeB_ = new QPushButton;
    noticeA_->setProperty("accent", true);
    noticeClose_ = theme::iconButton("close", tx("Close"), 10);
    nl->addWidget(noticeText_);
    nl->addWidget(noticeA_);
    nl->addWidget(noticeB_);
    nl->addWidget(noticeClose_);
    notice_->hide();
    connect(noticeA_, &QPushButton::clicked, this, [this] {
        if (const auto f = noticeDoA_) f();
    });
    connect(noticeB_, &QPushButton::clicked, this, [this] {
        if (const auto f = noticeDoB_) f();
    });
    connect(noticeClose_, &QToolButton::clicked, this, [this] {
        noticesSeen_ << noticeKind_;
        refreshNotice();
    });

    stPage_ = statusButton(tx("Page"));
    stZoom_ = statusButton(tx("Zoom"));
    stMarks_ = statusButton(tx("Notes in this PDF"));
    zoomMenu(stZoom_);
    connect(stPage_, &QToolButton::clicked, this, [this] {
        bool ok = false;
        const int n = QInputDialog::getInt(window(), tx("Go to page"), tx("Page:"), view_->currentPage() + 1, 1, qMax(1, view_->pageCount()), 1, &ok);
        if (ok) view_->goTo(n - 1);
    });
    connect(stMarks_, &QToolButton::clicked, this, [this] {
        if (!panelShown()) togglePanel();
        panel_->showTab("notes");
    });

    connect(view_, &View::changed, this, [this] {
        ++revision;
        undo_->setEnabled(view_->canUndo());
        redo_->setEnabled(view_->canRedo());
        refreshStatus();
        refreshNotice();
        emit titleChanged();
        emit statusChanged();
    });
    connect(view_, &View::pagesChanged, this, &PdfPage::refreshStatus);
    connect(view_, &View::viewChanged, this, &PdfPage::refreshStatus);
    connect(view_, &View::toolChanged, this, [this] {
        refreshTools();
        refreshOptions();
    });
    connect(view_, &View::selectionChanged, this, &PdfPage::refreshOptions);
    connect(view_, &View::textSelected, this, &PdfPage::refreshOptions);
    connect(view_, &View::cropChanged, this, &PdfPage::refreshNotice);
    connect(view_, &View::textReady, this, [this] { refreshNotice(); });
    connect(view_, &View::message, this, &Page::message);
    connect(view_, &View::linkWanted, this, &PdfPage::openLink);
    connect(view_, &View::menuWanted, this, &PdfPage::contextMenu);
    connect(view_, &View::filesDropped, this, &PdfPage::insertFiles);
    connect(view_, &View::linkDrawn, this, [this](int page, const QRectF& box) {
        QString to;
        if (!dialogs::askLink(window(), view_->pageCount(), &to)) return;
        Mark m;
        m.kind = Mark::Link;
        m.box = box;
        m.text = to.startsWith('#') ? "#" + QString::number(view_->state().pages[to.mid(1).toInt()].id) : to;
        view_->addMark(page, m, false);
    });
    auto* th = panel_->thumbs();
    connect(th, &Thumbs::menuWanted, this, [this](const QPoint& at) {
        QMenu m(this);
        pagesMenu(&m);
        m.exec(at);
    });
    connect(th, &Thumbs::moved, this, &PdfPage::movePages);
    connect(th, &Thumbs::removeWanted, this, &PdfPage::deletePages);
    connect(th, &Thumbs::filesDropped, this, &PdfPage::insertFiles);
    connect(panel_, &Panel::headingMenu, this, [this](const QPoint& at, int i) {
        if (!mayPages()) return;
        QMenu m(this);
        m.addAction(theme::icon("rename"), tx("Rename…"), this, [this, i] {
            bool ok = false;
            const QString s = QInputDialog::getText(window(), tx("Heading"), tx("Name:"), QLineEdit::Normal, view_->state().outline.value(i).title, &ok).trimmed();
            if (!ok || s.isEmpty()) return;
            view_->change([&](State& st) {
                st.outline[i].title = s;
                st.outlineChanged = true;
            });
        });
        m.addAction(tx("One level in"), this, [this, i] {
            view_->change([&](State& st) {
                if (i > 0 && st.outline[i].depth <= st.outline[i - 1].depth) ++st.outline[i].depth;
                st.outlineChanged = true;
            });
        });
        m.addAction(tx("One level out"), this, [this, i] {
            view_->change([&](State& st) {
                st.outline[i].depth = qMax(0, st.outline[i].depth - 1);
                st.outlineChanged = true;
            });
        });
        m.addSeparator();
        m.addAction(theme::icon("delete"), tx("Delete"), this, [this, i] {
            view_->change([&](State& st) {
                const int d = st.outline[i].depth;
                for (int k = i + 1; k < st.outline.size() && st.outline[k].depth > d; ++k) --st.outline[k].depth;
                st.outline.removeAt(i);
                st.outlineChanged = true;
            });
        });
        m.exec(at);
    });
    placeTimer_.setSingleShot(true);
    placeTimer_.setInterval(0);
    connect(&placeTimer_, &QTimer::timeout, this, &PdfPage::place);
    view_->installEventFilter(this);
    undo_->setEnabled(false);
    redo_->setEnabled(false);
    panelBtn_->setChecked(true);
    refreshTools();
    refreshOptions();
    refreshStatus();
}

PdfPage::~PdfPage() {
    closing_ = true;
    if (job_) job_->stop = true;
    view_->disconnect(this);
    panel_->disconnect(this);
}

// ---------------------------------------------------------------- the bar
QToolButton* PdfPage::toolButton(const QString& icon, const QString& tip, PdfTool x) {
    auto* b = theme::iconButton(icon, tip, 16, true);
    connect(b, &QToolButton::clicked, this, [this, x] { chooseTool(x); });
    toolButtons_.append({x, b});
    return b;
}

void PdfPage::chooseTool(PdfTool x) {
    if (view_->readOnly && x != PdfTool::Hand && x != PdfTool::Select) {
        say(tx("This PDF doesn't allow changes."));
        x = PdfTool::Select;
    }
    view_->setTool(x);
    refreshTools();
    refreshOptions();
    view_->setFocus();
}

void PdfPage::buildBar() {
    bar_ = new QWidget;
    bar_->setObjectName("codeBar");
    bar_->setAttribute(Qt::WA_StyledBackground);
    bar_->setFixedHeight(40);
    auto* h = new QHBoxLayout(bar_);
    h->setContentsMargins(6, 0, 6, 0);
    h->setSpacing(2);
    panelBtn_ = theme::iconButton("panel_left", theme::tip(tx("Pages, contents, notes"), "F7"), 16, true);
    connect(panelBtn_, &QToolButton::clicked, this, &PdfPage::togglePanel);
    h->addWidget(panelBtn_);
    h->addWidget(theme::vline());
    tools_ = new Strip(Qt::Horizontal);
    auto* row = new QHBoxLayout(tools_->body());
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(2);
    row->addWidget(toolButton("select", theme::tip(tx("Select text and what is on the pages"), "V"), PdfTool::Select));
    row->addWidget(toolButton("hand", theme::tip(tx("Move around"), "H"), PdfTool::Hand));
    row->addWidget(theme::vline());
    row->addWidget(toolButton("highlighter", theme::tip(tx("Highlight"), "M"), PdfTool::Highlight));
    // underline, strike out, a wavy line: one button, with the rest behind it
    auto more = [this](QToolButton* b, const QVector<std::tuple<QString, QString, PdfTool>>& list, PdfTool* now) {
        auto* m = new QMenu(b);
        for (const auto& [icon, name, x] : list)
            m->addAction(theme::icon(icon), name, this, [this, b, now, x = x, icon = icon, name = name] {
                *now = x;
                theme::setButtonIcon(b, icon);
                b->setToolTip(name);
                chooseTool(x);
            });
        auto* d = theme::iconButton("down", tx("More"), 8);
        d->setFixedWidth(14);
        connect(d, &QToolButton::clicked, this, [b, m] { m->exec(b->mapToGlobal(QPoint(0, b->height() + 4))); });
        return d;
    };
    markBtn_ = theme::iconButton("underline", theme::tip(tx("Underline"), "U"), 16, true);
    connect(markBtn_, &QToolButton::clicked, this, [this] { chooseTool(markTool_); });
    row->addWidget(markBtn_);
    row->addWidget(more(markBtn_, {{"underline", tx("Underline"), PdfTool::Underline}, {"strike", tx("Strike out"), PdfTool::Strike}, {"squiggly", tx("Wavy line"), PdfTool::Squiggly}}, &markTool_));
    row->addWidget(theme::vline());
    row->addWidget(toolButton("pen", theme::tip(tx("Pen"), "B"), PdfTool::Pen));
    row->addWidget(toolButton("brush2", tx("Marker, drawn freely"), PdfTool::Marker));
    row->addWidget(toolButton("eraser", theme::tip(tx("Eraser, for what was drawn"), "E"), PdfTool::Eraser));
    row->addWidget(theme::vline());
    row->addWidget(toolButton("type", theme::tip(tx("Text"), "T"), PdfTool::Text));
    row->addWidget(toolButton("sticky", theme::tip(tx("Note"), "N"), PdfTool::Note));
    shapeBtn_ = theme::iconButton("square", theme::tip(tx("Shape"), "R, O, L, A"), 16, true);
    connect(shapeBtn_, &QToolButton::clicked, this, [this] { chooseTool(shapeTool_); });
    row->addWidget(shapeBtn_);
    row->addWidget(more(shapeBtn_, {{"square", tx("Rectangle"), PdfTool::Rect}, {"oval", tx("Ellipse"), PdfTool::Oval}, {"line", tx("Line"), PdfTool::Line}, {"arrow", tx("Arrow"), PdfTool::Arrow}}, &shapeTool_));
    auto* img = theme::iconButton("image", tx("Picture"), 16);
    connect(img, &QToolButton::clicked, this, &PdfPage::insertPicture);
    row->addWidget(img);
    auto* sig = theme::iconButton("signature", tx("Signature"), 16);
    connect(sig, &QToolButton::clicked, this, &PdfPage::sign);
    row->addWidget(sig);
    auto* st = theme::iconButton("stamp", tx("Stamp"), 16);
    auto* sm = new QMenu(st);
    connect(sm, &QMenu::aboutToShow, this, [this, sm] {
        sm->clear();
        fillStamps(sm);
    });
    connect(st, &QToolButton::clicked, this, [st, sm] { sm->exec(st->mapToGlobal(QPoint(0, st->height() + 4))); });
    row->addWidget(st);
    row->addWidget(theme::vline());
    coverBtn_ = theme::iconButton("cover", tx("Cover something"), 16, true);
    connect(coverBtn_, &QToolButton::clicked, this, [this] { chooseTool(coverTool_); });
    row->addWidget(coverBtn_);
    row->addWidget(more(coverBtn_, {{"cover", tx("Cover something"), PdfTool::Cover}, {"blackout", tx("Black out"), PdfTool::Black}}, &coverTool_));
    row->addWidget(toolButton("link", tx("Link"), PdfTool::Link));
    row->addWidget(toolButton("crop", tx("Crop the page"), PdfTool::Crop));
    row->addStretch(1);
    h->addWidget(tools_, 1);
    h->addWidget(theme::vline());
    undo_ = theme::iconButton("undo", theme::tip(tx("Undo"), "Ctrl+Z"), 15);
    redo_ = theme::iconButton("redo", theme::tip(tx("Redo"), "Ctrl+Y"), 15);
    connect(undo_, &QToolButton::clicked, this, &PdfPage::undo);
    connect(redo_, &QToolButton::clicked, this, &PdfPage::redo);
    findBtn_ = theme::iconButton("search", theme::tip(tx("Find in this PDF"), "Ctrl+F"), 15);
    connect(findBtn_, &QToolButton::clicked, this, [this] { find(); });
    moreBtn_ = theme::iconButton("more", tx("Everything else"), 16);
    connect(moreBtn_, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        fillMenu(&m);
        m.exec(moreBtn_->mapToGlobal(QPoint(moreBtn_->width() - m.sizeHint().width(), moreBtn_->height() + 4)));
    });
    for (auto* b : {undo_, redo_, findBtn_, moreBtn_}) h->addWidget(b);
}

QWidget* PdfPage::group(std::initializer_list<QWidget*> widgets) {
    auto* w = new QWidget;
    w->setObjectName("stripBody");
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(3, 0, 6, 0);
    h->setSpacing(4);
    for (auto* x : widgets) h->addWidget(x, 0, Qt::AlignVCenter);
    options_->body()->layout()->addWidget(w);
    return w;
}

void PdfPage::buildOptions() {
    auto* row = new QHBoxLayout(options_->body());
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(2);
    auto number = [](double lo, double hi, double step, const QString& suffix, int w) {
        auto* s = new QDoubleSpinBox;
        s->setRange(lo, hi);
        s->setDecimals(1);
        s->setSingleStep(step);
        s->setSuffix(suffix);
        s->setKeyboardTracking(false);
        s->setFixedSize(w, 28);
        s->setAlignment(Qt::AlignCenter);
        return s;
    };
    // colour
    color_ = new ColorButton(tx("Colour"), false);
    auto* sw = new QWidget;
    sw->setObjectName("stripBody");
    auto* sh = new QHBoxLayout(sw);
    sh->setContentsMargins(0, 0, 0, 0);
    sh->setSpacing(0);
    auto setColor = [this](const QColor& c) {
        setStyle([c](Style& s) { s.color = c; }, [c](Mark& m) { m.color = c; });
        color_->setColor(c);
        view_->setFocus();
    };
    for (const char* c : QUICK) {
        auto* d = new Dot(QColor(c));
        connect(d, &QToolButton::clicked, this, [setColor, d] { setColor(d->c_); });
        sh->addWidget(d);
        swatches_ << d;
    }
    connect(color_, &ColorButton::picked, this, setColor);
    gColor_ = group({color_, sw});
    // fill
    fill_ = new ColorButton(tx("Filling"), true);
    connect(fill_, &ColorButton::picked, this, [this](const QColor& c) {
        const QColor f = c.alpha() ? c : QColor();
        setStyle([f](Style& s) { s.fill = f; }, [f](Mark& m) { m.fill = f; });
        view_->setFocus();
    });
    auto* fl = theme::label(tx("Filling"), theme::Type::Body, "dim");
    gFill_ = group({fl, fill_});
    // width
    width_ = number(0, 60, .5, " " + tx("pt"), 74);
    width_->setToolTip(tx("Width of the line"));
    width_->setAccessibleName(tx("Width of the line"));
    connect(width_, &QDoubleSpinBox::valueChanged, this, [this](double v) { setStyle([v](Style& s) { s.width = v; }, [v](Mark& m) { m.width = v; }, true); });
    gWidth_ = group({width_});
    // opacity
    opacity_ = new QSlider(Qt::Horizontal);
    opacity_->setRange(5, 100);
    opacity_->setFixedWidth(76);
    opacity_->setFocusPolicy(Qt::NoFocus);
    opacity_->setToolTip(tx("Opacity"));
    opacity_->setAccessibleName(tx("Opacity"));
    connect(opacity_, &QSlider::valueChanged, this, [this](int v) { setStyle([v](Style& s) { s.opacity = v / 100.; }, [v](Mark& m) { m.opacity = v / 100.; }, true); });
    auto* oi = new QLabel;
    oi->setPixmap(theme::pixmap("opacity", 14, t().text2, devicePixelRatioF()));
    gOpacity_ = group({oi, opacity_});
    // text
    font_ = new FontBox;
    font_->setFixedWidth(128);
    font_->setToolTip(tx("Font"));
    connect(font_, &FontBox::picked, this, [this](const QString& f) {
        setStyle([f](Style& s) { s.font = f; }, [f](Mark& m) { m.font = f; });
        view_->setFocus();
    });
    size_ = number(4, 400, 1, " " + tx("pt"), 78);
    size_->setToolTip(tx("Size"));
    size_->setAccessibleName(tx("Size"));
    connect(size_, &QDoubleSpinBox::valueChanged, this, [this](double v) { setStyle([v](Style& s) { s.size = v; }, [v](Mark& m) { m.size = v; }, true); });
    bold_ = theme::iconButton("bold", tx("Bold"), 14, true);
    italic_ = theme::iconButton("italic", tx("Italic"), 14, true);
    connect(bold_, &QToolButton::clicked, this, [this](bool on) { setStyle([on](Style& s) { s.bold = on; }, [on](Mark& m) { m.bold = on; }); });
    connect(italic_, &QToolButton::clicked, this, [this](bool on) { setStyle([on](Style& s) { s.italic = on; }, [on](Mark& m) { m.italic = on; }); });
    alignL_ = theme::iconButton("align_left", tx("Align left"), 14, true);
    alignM_ = theme::iconButton("align_center", tx("Centre"), 14, true);
    alignR_ = theme::iconButton("align_right", tx("Align right"), 14, true);
    int k = 0;
    for (auto* b : {alignL_, alignM_, alignR_}) {
        connect(b, &QToolButton::clicked, this, [this, k] {
            setStyle([k](Style& s) { s.align = k; }, [k](Mark& m) { m.align = k; });
            refreshOptions();
        });
        ++k;
    }
    frame_ = theme::iconButton("square", tx("Frame around it"), 14, true);
    connect(frame_, &QToolButton::clicked, this, [this](bool on) {
        setStyle([on](Style& s) { s.frame = on; }, [on](Mark& m) {
            m.frame = on;
            if (on && m.width <= 0) m.width = 1;
        });
        refreshOptions();
    });
    gText_ = group({font_, size_, bold_, italic_, theme::vline(), alignL_, alignM_, alignR_, frame_});
    // the mark itself
    comment_ = theme::iconButton("note", theme::tip(tx("Comment"), "Enter"), 14);
    front_ = theme::iconButton("layers", tx("To the front or back"), 14);
    dup_ = theme::iconButton("duplicate", theme::tip(tx("Duplicate"), "Ctrl+D"), 14);
    del_ = theme::iconButton("delete", theme::tip(tx("Delete"), "Del"), 14);
    connect(comment_, &QToolButton::clicked, this, [this] {
        if (!view_->selection().isEmpty()) view_->editComment(view_->selection().first());
    });
    connect(front_, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        m.addAction(tx("To the front"), this, [this] { view_->toFront(true); });
        m.addAction(tx("To the back"), this, [this] { view_->toFront(false); });
        m.exec(front_->mapToGlobal(QPoint(0, front_->height() + 4)));
    });
    connect(dup_, &QToolButton::clicked, view_, &View::duplicateSelection);
    connect(del_, &QToolButton::clicked, view_, &View::deleteSelection);
    gMark_ = group({comment_, front_, dup_, del_});
    row->addStretch(1);
    optionsPanel_->hide();
}

Style* PdfPage::style() {
    if (!view_->selection().isEmpty()) {
        const Mark* m = view_->mark(view_->selection().first());
        if (!m) return nullptr;
        const PdfTool x = toolFor(m->kind);
        return x == PdfTool::Select ? nullptr : &View::styleOf(x);
    }
    const PdfTool x = view_->tool();
    if (x == PdfTool::Select || x == PdfTool::Hand || x == PdfTool::Eraser || x == PdfTool::Crop || x == PdfTool::Place || x == PdfTool::Link || x == PdfTool::Black) return nullptr;
    return &View::styleOf(x);
}

void PdfPage::setStyle(const std::function<void(Style&)>& s, const std::function<void(Mark&)>& m, bool joined) {
    if (filling_) return;
    if (Style* x = style()) s(*x);
    if (!view_->selection().isEmpty()) {
        const bool again = joined && styleTime_.isValid() && styleTime_.elapsed() < 700;
        view_->changeSelected(m, again);
        styleTime_.start();
    }
}

void PdfPage::refreshTools() {
    const PdfTool x = view_->tool();
    for (const auto& [tl, b] : std::as_const(toolButtons_)) b->setChecked(tl == x);
    markBtn_->setChecked(x == PdfTool::Underline || x == PdfTool::Strike || x == PdfTool::Squiggly);
    shapeBtn_->setChecked(x == PdfTool::Rect || x == PdfTool::Oval || x == PdfTool::Line || x == PdfTool::Arrow);
    coverBtn_->setChecked(x == PdfTool::Cover || x == PdfTool::Black);
    auto show = [&](QToolButton* b, PdfTool* now, const QHash<int, QString>& icons) {
        if (!icons.contains(int(x))) return;
        *now = x;
        theme::setButtonIcon(b, icons.value(int(x)));
    };
    show(markBtn_, &markTool_, {{int(PdfTool::Underline), "underline"}, {int(PdfTool::Strike), "strike"}, {int(PdfTool::Squiggly), "squiggly"}});
    show(shapeBtn_, &shapeTool_, {{int(PdfTool::Rect), "square"}, {int(PdfTool::Oval), "oval"}, {int(PdfTool::Line), "line"}, {int(PdfTool::Arrow), "arrow"}});
    show(coverBtn_, &coverTool_, {{int(PdfTool::Cover), "cover"}, {int(PdfTool::Black), "blackout"}});
}

void PdfPage::refreshOptions() {
    const auto sel = view_->selection();
    const Mark* m = sel.isEmpty() ? nullptr : view_->mark(sel.first());
    const PdfTool x = view_->tool();
    const Style* st = style();
    const Mark::Kind k = m ? m->kind : kindFor(x);
    const bool some = !view_->readOnly && (m || (st && k != Mark::Kept));
    filling_ = true;
    auto is = [&](std::initializer_list<Mark::Kind> l) { return std::find(l.begin(), l.end(), k) != l.end(); };
    gColor_->setVisible(some && !is({Mark::Cover, Mark::Black, Mark::Picture, Mark::Link, Mark::Kept}));
    gFill_->setVisible(some && is({Mark::Rect, Mark::Oval, Mark::Text, Mark::Cover}));
    const bool framed = m ? m->frame : st && st->frame;
    gWidth_->setVisible(some && (is({Mark::Ink, Mark::Marker, Mark::Rect, Mark::Oval, Mark::Line, Mark::Arrow}) || (k == Mark::Text && framed)));
    gOpacity_->setVisible(some && is({Mark::Ink, Mark::Marker, Mark::Highlight, Mark::Rect, Mark::Oval, Mark::Line, Mark::Arrow, Mark::Text, Mark::Picture}));
    gText_->setVisible(some && k == Mark::Text);
    gMark_->setVisible(m && !view_->readOnly);
    comment_->setVisible(m && k != Mark::Text && k != Mark::Link && sel.size() == 1);
    front_->setVisible(m && k != Mark::Kept);
    dup_->setVisible(m && k != Mark::Kept);
    if (some) {
        color_->setColor(m ? m->color : st->color);
        const QColor f = m ? m->fill : st->fill;
        fill_->setColor(f.isValid() ? f : QColor(Qt::transparent));
        width_->setValue(m ? m->width : st->width);
        opacity_->setValue(int(std::lround((m ? m->opacity : st->opacity) * 100)));
        font_->setCurrentText(m ? m->font : st->font);
        size_->setValue(m ? m->size : st->size);
        bold_->setChecked(m ? m->bold : st->bold);
        italic_->setChecked(m ? m->italic : st->italic);
        const int a = m ? m->align : st->align;
        alignL_->setChecked(a == 0);
        alignM_->setChecked(a == 1);
        alignR_->setChecked(a == 2);
        frame_->setChecked(framed);
    }
    filling_ = false;
    const bool show = some || (m && !view_->readOnly);
    optionsPanel_->setVisible(show);
    placeTimer_.start();
    emit statusChanged();
}

void PdfPage::refreshStatus() {
    const int n = view_->pageCount();
    if (!pageField_->hasFocus()) pageField_->setText(n ? QString::number(view_->currentPage() + 1) : QString());
    pageOf_->setText(QString(" / %1 ").arg(n));
    view_->setAccessibleName(tx("Page %1 of %2").arg(n ? view_->currentPage() + 1 : 0).arg(n));
    stPage_->setText(tx("Page %1 of %2").arg(n ? view_->currentPage() + 1 : 0).arg(n));
    const QString z = QString("%1%").arg(qRound(view_->zoom() * 100));
    zoomBtn_->setText(z);
    stZoom_->setText(z);
    theme::setButtonIcon(fitBtn_, view_->fit() == View::Fit::Width ? "fit" : "fit_width");
    int marks = 0;
    for (const PageState& p : view_->state().pages)
        for (const Mark& m : p.marks) marks += m.kind != Mark::Kept;
    stMarks_->setText(marks == 1 ? tx("1 note") : tx("%1 notes").arg(marks));
    stMarks_->setVisible(marks > 0 && stMarks_->parentWidget());
    placeTimer_.start();
    refreshNotice();
}

// ---------------------------------------------------------------- what there is to know
void PdfPage::refreshNotice() {
    QString kind, text, a, b;
    std::function<void()> fa, fb;
    const bool closes = true;
    const auto& d = view_->doc();
    if (view_->cropPage() >= 0 && !view_->cropArea().isNull()) {
        kind = "crop";
        text = tx("Crop to this?");
        a = tx("This page");
        fa = [this] {
            view_->applyCrop(false);
            chooseTool(PdfTool::Select);
        };
        b = view_->pageCount() > 1 ? tx("All pages") : QString();
        fb = [this] {
            view_->applyCrop(true);
            chooseTool(PdfTool::Select);
        };
    } else if (reading_) {
        kind = "reading";
        text = noticeText_->text().isEmpty() || noticeKind_ != "reading" ? tx("Reading…") : noticeText_->text();
        b = tx("Stop");
        fb = [this] {
            if (job_) job_->stop = true;
        };
    } else if (d && view_->blackouts() > 0 && !noticesSeen_.contains("black")) {
        kind = "black";
        const int n = view_->blackouts();
        text = n == 1 ? tx("1 place is to be blacked out.") : tx("%1 places are to be blacked out.").arg(n);
        a = tx("Black out for good");
        fa = [this] { blackOut(); };
    } else if (d && d->xfa && d->fields.isEmpty() && !noticesSeen_.contains("xfa")) {
        kind = "xfa";
        text = tx("This form was made for Adobe's reader alone (XFA) and can't be shown here.");
    } else if (d && view_->readOnly && !noticesSeen_.contains("locked")) {
        kind = "locked";
        text = tx("Its author doesn't allow changes to this PDF.");
        a = tx("Enter the owner's password…");
        fa = [this] {
            bool ok = false;
            const QString pw = dialogs::askPassword(window(), tx("The password that allows everything"), false, &ok);
            if (!ok || pw.isEmpty()) return;
            File::Error e;
            auto n = Doc::openBytes(view_->doc()->sources[0]->bytes, pw, &e);
            if (!n || !n->file().owner()) return say(tx("That isn't the password."));
            took(n, false);
        };
    } else if (d && d->isSigned && view_->isModified() && !noticesSeen_.contains("signed")) {
        kind = "signed";
        text = tx("This PDF is digitally signed. Readers will say that it was changed after that.");
    } else if (d && view_->hasForm() && view_->mayFill && !noticesSeen_.contains("form")) {
        bool any = false;
        for (const Field& f : d->fields) any = any || (!f.readOnly && f.kind != Field::Button && f.kind != Field::Sign);
        if (any) {
            kind = "form";
            text = d->scripts ? tx("This PDF is a form: click into it, Tab goes on. What it would work out by itself isn't.") : tx("This PDF is a form: click into it, Tab goes on.");
        }
    }
    if (kind.isEmpty() && d && view_->pageCount() && !noticesSeen_.contains("scan") && view_->mayCopy && !view_->readOnly && winwords::possible()) {
        // a picture of a page
        const int i = view_->currentPage();
        const PageState& p = view_->state().pages[i];
        if (p.words.isEmpty()) {
            const auto pt = p.src >= 0 ? view_->text(i) : nullptr;
            const bool scan = p.src < 0 ? !p.image.isEmpty() : pt && pt->lines.isEmpty() && [&] {
                for (const QRectF& r : pt->pictures)
                    if (r.width() * r.height() > p.size.width() * p.size.height() * .4) return true;
                return false;
            }();
            if (scan) {
                kind = "scan";
                text = tx("These pages are pictures. Read what is written on them?");
                a = tx("Read it");
                fa = [this] {
                    QVector<int> all;
                    for (int k = 0; k < view_->pageCount(); ++k) all << k;
                    readPictures(all);
                };
            }
        }
    }
    noticeKind_ = kind;
    noticeDoA_ = fa;
    noticeDoB_ = fb;
    if (noticeText_->text() != text) noticeText_->setText(text);
    noticeA_->setText(a);
    noticeB_->setText(b);
    noticeA_->setVisible(!a.isEmpty());
    noticeB_->setVisible(!b.isEmpty());
    noticeClose_->setVisible(closes && kind != "crop" && kind != "reading");
    const bool show = !kind.isEmpty();
    if (notice_->isHidden() == show) notice_->setVisible(show);
    if (show) placeTimer_.start();
}

// ---------------------------------------------------------------- where things are
void PdfPage::place() {
    const int S = FloatingPanel::SHADOW, gap = compact_ ? 6 : 12;
    const int vw = view_->viewport()->width(), vh = view_->viewport()->height();
    if (compact_ && panel_->parentWidget() == this) {
        const int w = qMin(230, width() - 50);
        panel_->setGeometry(0, bar_->height(), w, height() - bar_->height());
        panel_->raise();
    }
    auto put = [&](FloatingPanel* f, int x, int y, int w, int h) {
        f->setGeometry(x - S, y - (S - 4), w + 2 * S, h + 2 * S);
        f->raise();
    };
    if (!optionsPanel_->isHidden()) {
        options_->body()->layout()->activate();
        const int w = qMin(options_->body()->sizeHint().width() + 18, vw - 2 * gap);
        put(optionsPanel_, (vw - w) / 2, gap, qMax(50, w), 40);
    }
    const int w = viewPanel_->body()->sizeHint().width();
    put(viewPanel_, qMax(gap, vw - gap - w), vh - gap - 36, w, 36);
    if (!notice_->isHidden()) {
        noticeText_->setWordWrap(false);
        int nw = notice_->body()->sizeHint().width();
        int nh = 40;
        if (nw > vw - 2 * gap) {
            noticeText_->setWordWrap(true);
            nw = vw - 2 * gap;
            notice_->body()->layout()->activate();
            nh = qMax(40, notice_->body()->layout()->hasHeightForWidth() ? notice_->body()->layout()->heightForWidth(nw) : notice_->body()->sizeHint().height());
        }
        put(notice_, (vw - nw) / 2, vh - gap - 36 - 46 - nh, qMax(60, nw), nh);  // a short message has room below it
    }
    if (empty_) empty_->setGeometry(view_->rect());
}

void PdfPage::resizeEvent(QResizeEvent* e) {
    Page::resizeEvent(e);
    placeTimer_.start();
}
void PdfPage::showEvent(QShowEvent* e) {
    Page::showEvent(e);
    placeTimer_.start();
    QTimer::singleShot(0, this, &PdfPage::refreshStatus);
}
bool PdfPage::eventFilter(QObject* o, QEvent* e) {
    if (o == view_ && e->type() == QEvent::Resize) placeTimer_.start();
    return Page::eventFilter(o, e);
}

void PdfPage::togglePanel() {
    if (compact_) {
        overlayShown_ = !overlayShown_;
        panel_->setVisible(overlayShown_);
    } else {
        showPanel_ = !showPanel_;
        panel_->setVisible(showPanel_);
    }
    panelBtn_->setChecked(panelShown());
    placeTimer_.start();
    emit statusChanged();
}
bool PdfPage::panelShown() const { return compact_ ? overlayShown_ : showPanel_; }

void PdfPage::setCompact(bool on) {
    for (auto* b : viewPanel_->findChildren<QToolButton*>())
        if (b->property("wide").toBool()) b->setVisible(!on);
    if (on != compact_) {
        compact_ = on;
        if (on) {  // small window: it floats above the pages
            panel_->setParent(this);
            panel_->setVisible(overlayShown_);
        } else {
            split_->insertWidget(0, panel_);
            split_->setCollapsible(0, false);
            split_->setStretchFactor(0, 0);
            split_->setStretchFactor(1, 1);
            split_->setSizes({panelWidth_, qMax(100, split_->width() - panelWidth_)});
            panel_->setVisible(showPanel_);
        }
        panelBtn_->setChecked(panelShown());
    }
    placeTimer_.start();
}

QIcon PdfPage::icon() const { return theme::icon("pdf", theme::Tint::Dim); }
QList<QWidget*> PdfPage::statusWidgets() { return {stMarks_, stPage_, stZoom_}; }
QSize PdfPage::contentSize() const { return (view_->contentsAt100() + QSizeF(panelShown() && !compact_ ? panelWidth_ : 0, 40)).toSize(); }

// ---------------------------------------------------------------- opening and saving
bool PdfPage::openDoc(const std::function<std::shared_ptr<Doc>(const QString&, File::Error*)>& f, const QString& name, bool modified, QString* err, bool ask) {
    File::Error e = File::Fine;
    auto d = f({}, &e);
    bool wrong = false;
    while (!d && e == File::NeedsPassword && ask) {
        bool ok = false;
        const QString pw = dialogs::askPassword(window(), name, wrong, &ok);
        if (!ok) break;
        d = f(pw, &e);
        wrong = true;
    }
    if (!d) {
        if (err) *err = said(e);
        return false;
    }
    took(d, modified);
    return true;
}

void PdfPage::took(std::shared_ptr<Doc> d, bool modified) {
    const QPointF at = view_->viewPlace();
    const bool again = view_->doc() != nullptr;
    if (empty_) {
        empty_->deleteLater();
        empty_ = nullptr;
    }
    waiting_ = {};
    stateVersion_ = -1;
    stateBase_.clear();
    view_->setDoc(std::move(d), modified);
    if (again) view_->setViewPlace(at);
    bar_->setEnabled(true);
    viewPanel_->show();
    refreshTools();
    refreshOptions();
    refreshStatus();
}

bool PdfPage::load(const QString& path, QString* err) {
    if (!openDoc([&](const QString& pw, File::Error* e) { return Doc::open(path, pw, e); }, QFileInfo(path).fileName(), false, err)) return false;
    noticesSeen_.clear();
    setPath(path);
    ++revision;
    refreshNotice();
    return true;
}

void PdfPage::startEmpty(QSizeF size) {
    took(Doc::empty(size), true);
    emit titleChanged();
}

bool PdfPage::startFromPictures(const QStringList& files) {
    QVector<PageState> pages;
    for (const QString& f : files) {
        QImageReader r(f);
        r.setAutoTransform(true);
        const QImage img = r.read();
        if (img.isNull()) continue;
        PageState p;
        p.id = freshId();
        p.src = -1;
        // as big as it would be printed with 150 dots an inch, at most A4's height
        QSizeF s = QSizeF(img.size()) * 72 / 150;
        if (s.width() > 842 || s.height() > 842) s.scale(842, 842, Qt::KeepAspectRatio);
        p.size = s;
        QFile raw(f);
        const bool plain = r.transformation() == QImageIOHandler::TransformationNone && r.format() == "jpeg" && raw.open(QIODevice::ReadOnly) && raw.size() < 20'000'000;
        p.image = plain ? raw.readAll() : Doc::pngOrJpeg(img);
        pages << p;
    }
    if (pages.isEmpty()) return false;
    auto d = Doc::empty(pages[0].size);
    if (!d) return false;
    d->first.pages = pages;
    took(d, true);
    emit titleChanged();
    return true;
}

bool PdfPage::isModified() const { return ready() && (view_->isModified() || view_->editing()); }

QString PdfPage::writeTo(const QString& file, const Options& o) {
    if (!ready()) return tx("It isn't open.");
    view_->finishEditing();
    const State& s = view_->state();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QString e = [&]() -> QString {
        QString err;
        const QString draft = Doc::tempFile();
        auto gone = qScopeGuard([&] { QFile::remove(draft); });
        {
            QFile f(draft);
            if (!f.open(QIODevice::WriteOnly) || !view_->doc()->write(s, &f, o, &err)) return err.isEmpty() ? f.errorString() : err;
            if (!f.flush()) return f.errorString();
        }
        // it has to be one that can be read again, before it takes the other one's place
        {
            File::Error why = File::Fine;
            const QString pw = s.protect == State::Locked ? s.userPassword : s.protect == State::Open ? QString() : view_->doc()->sources[0]->password;
            auto back = Doc::openBytes(Bytes::file(draft, false), pw, &why);
            const qsizetype want = o.pages.isEmpty() ? s.pages.size() : o.pages.size();
            if (!back || back->file().repaired() || back->first.pages.size() != want) return tx("What was written can't be read again, so nothing was replaced.");
        }
        QFile from(draft);
        QSaveFile to(file);
        if (!from.open(QIODevice::ReadOnly) || !to.open(QIODevice::WriteOnly)) return to.errorString();
        while (!from.atEnd()) {
            const QByteArray part = from.read(4 * 1024 * 1024);
            if (part.isEmpty() || to.write(part) != part.size()) return to.errorString();
        }
        return to.commit() ? QString() : to.errorString();
    }();
    QApplication::restoreOverrideCursor();
    return e;
}

bool PdfPage::save(const QString& path, QString* err) {
    if (!ready()) {
        if (err) *err = tx("It isn't open.");
        return false;
    }
    view_->finishEditing();
    if (view_->blackouts() > 0 && !property("quiet").toBool()) {
        QMessageBox box(QMessageBox::NoIcon, "Freepad", tx("Places are marked to be blacked out. As it is, they would only be covered, and what is below could still be read by others.\n\nBlack them out for good? Those pages become pictures."), QMessageBox::NoButton, window());
        auto* yes = box.addButton(tx("Black out for good"), QMessageBox::AcceptRole);
        yes->setProperty("accent", true);
        auto* only = box.addButton(tx("Only cover"), QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(yes);
        box.exec();
        if (box.clickedButton() == yes) {
            blackOut();
        } else if (box.clickedButton() != only) {
            if (err) *err = tx("Nothing was saved.");
            return false;
        }
    }
    if (QFileInfo(path).size() < 24'000'000) history::keepOld(path);
    const QString e = writeTo(path, {});
    if (!e.isEmpty()) {
        if (err) *err = e;
        return false;
    }
    setPath(path);
    view_->setSaved();
    ++revision;
    emit titleChanged();
    emit statusChanged();
    return true;
}

// the session: the file as it was, and what was added to it since
QJsonObject PdfPage::state(const QString& dir) const {
    if (!ready()) return waiting_;
    const QPointF at = view_->viewPlace();
    QJsonObject o{{"kind", "pdf"}, {"path", path_}, {"zoom", view_->zoom()}, {"fit", view_->fit() == View::Fit::Width ? "width" : view_->fit() == View::Fit::Page ? "page" : "none"}, {"page", at.x()}, {"part", at.y()},
                  {"panel", showPanel_}, {"tab", panel_->current()}, {"two", view_->twoUp()}};
    if (!view_->isModified()) return o;
    const QString file = uid_ + ".pdf", base = uid_ + "-base.pdf";
    const auto& d = view_->doc();
    bool ok = stateVersion_ == view_->version() && QFileInfo::exists(dir + "/" + file);
    if (!ok) {
        QDir().mkpath(dir);
        const bool whole = d->needsWhole(view_->state()) || d->sources[0]->bytes->path.isEmpty();
        QSaveFile f(dir + "/" + file);
        if (f.open(QIODevice::WriteOnly)) {
            if (whole) {
                QString err;
                ok = d->write(view_->state(), &f, {}, &err);
                stateBase_.clear();
            } else {
                const QByteArray add = d->update(view_->state());
                ok = f.write(add) == add.size();
                if (stateBase_.isEmpty() || !QFileInfo::exists(dir + "/" + base)) {
                    QFile::remove(dir + "/" + base);
                    const QString from = QDir::toNativeSeparators(d->sources[0]->bytes->path), to = QDir::toNativeSeparators(dir + "/" + base);
                    // the same bytes under another name cost nothing
                    if (!CreateHardLinkW(reinterpret_cast<LPCWSTR>(to.utf16()), reinterpret_cast<LPCWSTR>(from.utf16()), nullptr)) ok = ok && QFile::copy(from, to);
                }
                stateBase_ = base;
            }
            ok = ok && f.commit();
        }
        if (ok) stateVersion_ = view_->version();
    }
    if (!ok) {
        o["failed"] = true;
        return o;
    }
    o["buffer"] = file;
    if (!stateBase_.isEmpty()) o["base"] = stateBase_;
    o["modified"] = true;
    o["disk"] = diskTime_.toMSecsSinceEpoch();
    return o;
}

void PdfPage::restore(const QJsonObject& o, const QString& dir) {
    const QString path = o["path"].toString(), buffer = o["buffer"].toString(), base = o["base"].toString();
    std::shared_ptr<Bytes> bytes;
    if (!buffer.isEmpty()) {
        const QString copy = Doc::tempFile();
        bool ok = false;
        if (base.isEmpty()) {
            ok = QFile::copy(dir + "/" + buffer, copy);
        } else {
            QFile a(dir + "/" + buffer);
            ok = QFile::copy(dir + "/" + base, copy) && a.open(QIODevice::ReadOnly);
            QFile to(copy);
            QFile::setPermissions(copy, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser);
            ok = ok && to.open(QIODevice::Append) && to.write(a.readAll()) == a.size();
        }
        if (ok) bytes = Bytes::file(copy, true);
        else QFile::remove(copy);
    }
    const bool modified = bytes != nullptr;
    auto open = [bytes, path](const QString& pw, File::Error* e) { return bytes ? Doc::openBytes(bytes, pw, e) : Doc::open(path, pw, e); };
    QString err;
    if (!path.isEmpty()) setPath(path);
    if (o.contains("disk") && !path.isEmpty()) diskTime_ = QDateTime::fromMSecsSinceEpoch(o["disk"].toInteger());
    showPanel_ = o["panel"].toBool(true);
    if (!compact_) panel_->setVisible(showPanel_);
    panelBtn_->setChecked(panelShown());
    panel_->showTab(o["tab"].toString("pages"));
    File::Error e = File::Fine;
    auto d = open({}, &e);
    auto place = [this, o] {
        view_->setTwoUp(o["two"].toBool());
        const QString fit = o["fit"].toString("width");
        if (fit == "none") {
            view_->setFit(View::Fit::None);
            view_->setZoom(o["zoom"].toDouble(1));
        } else {
            view_->setFit(fit == "page" ? View::Fit::Page : View::Fit::Width);
        }
        view_->setViewPlace(QPointF(o["page"].toDouble(), o["part"].toDouble()));
    };
    if (d) {
        took(d, modified);
        QTimer::singleShot(0, this, place);
        return;
    }
    if (e != File::NeedsPassword) {
        emit message(QString("%1: %2").arg(path.isEmpty() ? untitled_ : QFileInfo(path).fileName(), said(e)));
        bar_->setEnabled(false);
        viewPanel_->hide();
        return;
    }
    // asked for when somebody is there
    waiting_ = o;
    bar_->setEnabled(false);
    viewPanel_->hide();
    empty_ = new EmptyState("key", tx("This PDF has a password"), tx("It is needed to show it again."), tx("Enter the password…"), view_);
    empty_->show();
    connect(empty_, &EmptyState::clicked, this, [this, open, modified, path, place] {
        QString er;
        if (openDoc(open, path.isEmpty() ? untitled_ : QFileInfo(path).fileName(), modified, &er)) place();
    });
    placeTimer_.start();
}

// ---------------------------------------------------------------- editing
QWidget* PdfPage::focusField() const {
    QWidget* w = QApplication::focusWidget();
    return w && w != view_ && isAncestorOf(w) && (qobject_cast<QLineEdit*>(w) || qobject_cast<QPlainTextEdit*>(w)) ? w : nullptr;
}
#define TO_FIELD(what)                                                   \
    if (QWidget* w = focusField()) {                                     \
        if (auto* l = qobject_cast<QLineEdit*>(w)) return l->what();     \
        if (auto* p = qobject_cast<QPlainTextEdit*>(w)) return p->what(); \
    }
void PdfPage::undo() {
    TO_FIELD(undo)
    view_->undo();
}
void PdfPage::redo() {
    TO_FIELD(redo)
    view_->redo();
}
void PdfPage::cut() {
    TO_FIELD(cut)
    view_->copy(true);
}
void PdfPage::copy() {
    TO_FIELD(copy)
    view_->copy();
}
void PdfPage::paste() {
    TO_FIELD(paste)
    view_->paste();
}
void PdfPage::selectAll() {
    TO_FIELD(selectAll)
    if (panel_->thumbs()->hasFocus()) {
        QVector<quint64> ids;
        for (const PageState& p : view_->state().pages) ids << p.id;
        return panel_->thumbs()->choose(ids);
    }
    view_->selectAll();
}
void PdfPage::remove() {
    if (focusField()) return;
    if (panel_->thumbs()->hasFocus()) return deletePages();
    view_->deleteSelection();
}
void PdfPage::zoomIn() { view_->zoomStep(1); }
void PdfPage::zoomOut() { view_->zoomStep(-1); }
void PdfPage::zoomReset() {
    view_->setFit(View::Fit::None);
    view_->setZoom(1);
}

void PdfPage::find(int step) {
    if (!ready()) return;
    if (step) return panel_->next(step);
    if (!panelShown()) togglePanel();
    panel_->focusSearch();
}

void PdfPage::openLink(const QUrl& u) {
    const QString s = u.scheme().toLower();
    if (s != "http" && s != "https" && s != "mailto") return say(tx("That link isn't opened: %1").arg(u.toString().left(120)));
    if (QMessageBox::question(window(), "Freepad", tx("Open this address?\n\n%1").arg(u.toString().left(600))) == QMessageBox::Yes) QDesktopServices::openUrl(u);
}

void PdfPage::insertPicture() {
    if (view_->readOnly) return say(tx("This PDF doesn't allow changes."));
    const QString f = QFileDialog::getOpenFileName(window(), tx("Picture"), {}, "Pictures (*.png *.jpg *.jpeg *.bmp *.webp *.gif)");
    if (f.isEmpty()) return;
    QImageReader r(f);
    r.setAutoTransform(true);
    const QImage img = r.read();
    if (img.isNull()) return say(tx("That picture can't be read."));
    view_->pasteImage(img);
}

void PdfPage::sign() {
    if (view_->readOnly) return say(tx("This PDF doesn't allow changes."));
    const auto kept = dialogs::keptSignature();
    QVector<Mark> m;
    if (!kept.isEmpty()) {
        QMenu menu(this);
        QAction* use = menu.addAction(theme::icon("signature"), tx("My signature"));
        QAction* other = menu.addAction(tx("Another one…"));
        menu.addSeparator();
        QAction* forget = menu.addAction(theme::icon("delete"), tx("Forget it"));
        QAction* got = menu.exec(QCursor::pos());
        if (!got) return;
        if (got == forget) return dialogs::forgetSignature();
        if (got == use) m = kept;
        Q_UNUSED(other);
    }
    if (m.isEmpty() && !dialogs::askSignature(window(), &m)) return;
    view_->place(m);
    say(tx("Click where it should stand"));
    view_->setFocus();
}

void PdfPage::stamp(const QString& text, const QColor& c) {
    Mark m;
    m.kind = Mark::Text;
    m.text = text;
    m.font = "Arial";
    m.bold = true;
    m.size = 20;
    m.color = c;
    m.frame = true;
    m.width = 2;
    m.align = 1;
    const double w = textWidth(m) + 10;
    m.box = QRectF(0, 0, w, textHeight(m, w));
    view_->place({m});
    say(tx("Click where it should stand"));
    view_->setFocus();
}

void PdfPage::fillStamps(QMenu* m) {
    const QColor red(200, 40, 40), green(30, 140, 60), blue(30, 80, 190);
    const QVector<QPair<QString, QColor>> list{{tx("APPROVED"), green}, {tx("REJECTED"), red}, {tx("DRAFT"), blue}, {tx("FINAL"), green}, {tx("CONFIDENTIAL"), red}, {tx("PAID"), green}, {tx("RECEIVED"), blue}, {tx("COPY"), blue}, {tx("SIGN HERE"), red}};
    for (const auto& [text, c] : list) m->addAction(text, this, [this, text = text, c = c] { stamp(text, c); });
    m->addSeparator();
    m->addAction(tx("Today's date"), this, [this, blue] { stamp(QLocale().toString(QDate::currentDate(), QLocale::ShortFormat), blue); });
    m->addAction(tx("Received, with the date"), this, [this, blue] { stamp(tx("RECEIVED") + "\n" + QLocale().toString(QDate::currentDate(), QLocale::ShortFormat), blue); });
    m->addAction(tx("Tick"), this, [this, green] {
        Mark k;
        k.kind = Mark::Ink;
        k.color = green;
        k.width = 2.4;
        k.lines = {QPolygonF{{0, 8}, {5, 13}, {15, 0}}};
        view_->place({k});
    });
    m->addAction(tx("Cross"), this, [this, red] {
        Mark k;
        k.kind = Mark::Ink;
        k.color = red;
        k.width = 2.4;
        k.lines = {QPolygonF{{0, 0}, {12, 12}}, QPolygonF{{12, 0}, {0, 12}}};
        view_->place({k});
    });
    m->addSeparator();
    m->addAction(tx("Own words…"), this, [this, red] {
        bool ok = false;
        const QString s = QInputDialog::getText(window(), tx("Stamp"), tx("Text:"), QLineEdit::Normal, {}, &ok).trimmed();
        if (ok && !s.isEmpty()) stamp(s, red);
    });
}

// ---------------------------------------------------------------- pages
bool PdfPage::mayPages() {
    if (ready() && view_->mayPages) return true;
    say(tx("This PDF doesn't allow its pages to be changed."));
    return false;
}

QVector<quint64> PdfPage::chosenPages() const { return panel_->thumbs()->selected(); }

void PdfPage::rotatePages(int by) {
    if (!mayPages()) return;
    const auto ids = chosenPages();
    view_->change([&](State& s) {
        for (PageState& p : s.pages)
            if (ids.contains(p.id)) p.rotate = ((p.rotate + by) % 360 + 360) % 360;
    });
}

void PdfPage::deletePages() {
    if (!mayPages()) return;
    const auto ids = chosenPages();
    if (ids.size() >= view_->pageCount()) return say(tx("A PDF needs at least one page."));
    view_->change([&](State& s) { s.pages.removeIf([&](const PageState& p) { return ids.contains(p.id); }); });
    say(ids.size() == 1 ? tx("1 page deleted") : tx("%1 pages deleted").arg(ids.size()));
}

void PdfPage::duplicatePages() {
    if (!mayPages()) return;
    const auto ids = chosenPages();
    QVector<quint64> made;
    view_->change([&](State& s) {
        int last = -1;
        QVector<PageState> add;
        for (int i = 0; i < s.pages.size(); ++i)
            if (ids.contains(s.pages[i].id)) {
                PageState p = s.pages[i];
                p.id = freshId();
                p.marks.removeIf([](const Mark& m) { return m.kind == Mark::Kept; });
                for (Mark& m : p.marks) m.id = freshId();
                made << p.id;
                add << p;
                last = i;
            }
        for (int k = 0; k < add.size(); ++k) s.pages.insert(last + 1 + k, add[k]);
    });
    panel_->thumbs()->choose(made);
}

void PdfPage::movePages(const QVector<quint64>& ids, int before) {
    if (!mayPages() || ids.isEmpty()) return;
    QVector<PageState> now = view_->state().pages, some, rest;
    int at = before;
    for (int i = 0; i < now.size(); ++i) {
        if (ids.contains(now[i].id)) {
            some << now[i];
            if (i < before) --at;
        } else {
            rest << now[i];
        }
    }
    QVector<PageState> then = rest;
    for (int k = 0; k < some.size(); ++k) then.insert(qBound(0, at, int(rest.size())) + k, some[k]);
    bool same = true;
    for (int i = 0; i < now.size(); ++i) same = same && now[i].id == then[i].id;
    if (same) return;
    view_->change([&](State& s) { s.pages = then; });
}

void PdfPage::insertBlank(int before) {
    if (!mayPages()) return;
    const auto& pages = view_->state().pages;
    const PageState& like = pages[qBound(0, before - 1, int(pages.size()) - 1)];
    PageState p;
    p.id = freshId();
    p.src = -1;
    p.size = like.shown();
    view_->change([&](State& s) { s.pages.insert(qBound(0, before, int(s.pages.size())), p); });
    view_->goTo(before, -1, false);
}

bool PdfPage::insertFile(const QString& file, int before, const QVector<int>& which, bool ask) {
    if (!mayPages()) return false;
    QVector<PageState> add;
    if (file.endsWith(".pdf", Qt::CaseInsensitive)) {
        File::Error e = File::Fine;
        const auto& d = view_->doc();
        int src = d->addSource(file, {}, &e);
        bool wrong = false;
        while (src < 0 && e == File::NeedsPassword && ask) {
            bool ok = false;
            const QString pw = dialogs::askPassword(window(), QFileInfo(file).fileName(), wrong, &ok);
            if (!ok) return false;
            src = d->addSource(file, pw, &e);
            wrong = true;
        }
        if (src < 0) {
            say(QString("%1: %2").arg(QFileInfo(file).fileName(), said(e)));
            return false;
        }
        if (const int perms = d->sources[src]->file.permissions(); !(perms >> 4 & 1) && !(perms >> 3 & 1)) {
            say(tx("Its author doesn't allow pages to be taken from that PDF."));
            return false;
        }
        const int n = int(d->sources[src]->sheets.size());
        QVector<int> list = which;
        if (list.isEmpty()) {
            if (ask && n > 1) {
                if (!dialogs::askPages(window(), tx("Insert pages"), tx("Which pages of %1?").arg(QFileInfo(file).fileName()), n, {}, &list)) return false;
            } else {
                for (int i = 0; i < n; ++i) list << i;
            }
        }
        for (int i : std::as_const(list))
            if (i >= 0 && i < n) add << d->pageFrom(src, i);
    } else {
        QImageReader r(file);
        r.setAutoTransform(true);
        const QImage img = r.read();
        if (img.isNull()) {
            say(tx("That picture can't be read."));
            return false;
        }
        PageState p;
        p.id = freshId();
        p.src = -1;
        QSizeF s = QSizeF(img.size()) * 72 / 150;
        if (s.width() > 842 || s.height() > 842) s.scale(842, 842, Qt::KeepAspectRatio);
        p.size = s;
        p.image = Doc::pngOrJpeg(img);
        add << p;
    }
    if (add.isEmpty()) return false;
    before = qBound(0, before, view_->pageCount());
    QVector<quint64> made;
    for (const PageState& p : std::as_const(add)) made << p.id;
    view_->change([&](State& s) {
        for (int k = 0; k < add.size(); ++k) s.pages.insert(before + k, add[k]);
    });
    panel_->thumbs()->choose(made);
    view_->goTo(before, -1, false);
    return true;
}

void PdfPage::insertFiles(const QStringList& files, int before) {
    for (const QString& f : files) {
        const int was = view_->pageCount();
        if (insertFile(f, before)) before += view_->pageCount() - was;
    }
}

QString PdfPage::extractTo(const QString& file, const QVector<int>& pages) {
    Options o;
    for (int i : pages)
        if (i >= 0 && i < view_->pageCount()) o.pages << view_->state().pages[i].id;
    if (o.pages.isEmpty()) return tx("No pages were chosen.");
    return writeTo(file, o);
}

void PdfPage::numberPages(int place, const QString& form, int start, bool skipFirst, double size) {
    const int n = view_->pageCount();
    view_->change([&](State& s) {
        for (int i = skipFirst ? 1 : 0; i < n; ++i) {
            PageState& p = s.pages[i];
            const QSizeF sh = p.shown();
            Mark m;
            m.kind = Mark::Text;
            m.id = freshId();
            m.font = "Arial";
            m.size = size;
            m.color = QColor(60, 60, 60);
            m.text = QString(form).replace("%1", QString::number(start + i - (skipFirst ? 1 : 0))).replace("%2", QString::number(n));
            m.align = place % 3;
            const double w = textWidth(m) + 4, h = textHeight(m, w);
            const double x = place % 3 == 0 ? 36 : place % 3 == 1 ? (sh.width() - w) / 2 : sh.width() - 36 - w;
            const double y = place < 3 ? 24 : sh.height() - 24 - h;
            // as the page is turned
            const QPointF c = view_->localOf(p).inverted().map(QPointF(x + w / 2, y + h / 2));
            m.box = QRectF(c.x() - w / 2, c.y() - h / 2, w, h);
            m.angle = -p.rotate;
            m.made = QDateTime::currentDateTime();
            p.marks << m;
        }
    });
}

void PdfPage::watermark(const QString& text, const QColor& c, double opacity, bool slanted, const QVector<int>& pages) {
    view_->change([&](State& s) {
        for (int i : pages) {
            if (i < 0 || i >= s.pages.size()) continue;
            PageState& p = s.pages[i];
            const QSizeF sh = p.shown();
            Mark m;
            m.kind = Mark::Text;
            m.id = freshId();
            m.font = "Arial";
            m.bold = true;
            m.size = 100;
            m.color = c;
            m.opacity = opacity;
            m.text = text;
            m.align = 1;
            const double a = slanted ? std::atan2(sh.height(), sh.width()) * 180 / M_PI : 0;
            const double room = (slanted ? std::hypot(sh.width(), sh.height()) : sh.width()) * .74;
            m.size = qBound(8., 100 * room / qMax(1., textWidth(m)), 220.);
            const double w = textWidth(m) + 4, h = textHeight(m, w);
            const QPointF at = view_->localOf(p).inverted().map(QPointF(sh.width() / 2, sh.height() / 2));
            m.box = QRectF(at.x() - w / 2, at.y() - h / 2, w, h);
            m.angle = -a - p.rotate;
            m.made = QDateTime::currentDateTime();
            p.marks << m;
        }
    });
}

void PdfPage::addHeading(const QString& title, int page, double y) {
    if (page < 0 || page >= view_->pageCount()) return;
    Heading h;
    h.title = title;
    h.target = view_->state().pages[page].id;
    h.to.y = y;
    view_->change([&](State& s) {
        QHash<quint64, int> index;
        for (int i = 0; i < s.pages.size(); ++i) index.insert(s.pages[i].id, i);
        // where it belongs
        int at = int(s.outline.size());
        for (int i = 0; i < s.outline.size(); ++i) {
            const int p = index.value(s.outline[i].target, -1);
            if (p > page || (p == page && s.outline[i].to.y > y)) {
                at = i;
                break;
            }
        }
        h.depth = at > 0 ? s.outline[at - 1].depth : 0;
        if (at < s.outline.size() && s.outline[at].depth > h.depth) h.depth = s.outline[at].depth;
        s.outline.insert(at, h);
        s.outlineChanged = true;
    });
}

QString PdfPage::exportPictures(const QString& folder, const QString& format, int dpi, const QVector<int>& pages) {
    const QString base = QFileInfo(title()).completeBaseName();
    QDir().mkpath(folder);
    const int digits = int(QString::number(view_->pageCount()).size());
    for (int i : pages) {
        if (i < 0 || i >= view_->pageCount()) continue;
        QSizeF s = view_->state().pages[i].shown() * dpi / 72.;
        const double most = 7900;
        if (s.width() > most || s.height() > most) s.scale(most, most, Qt::KeepAspectRatio);
        QImage img = view_->picture(i, s.toSize().expandedTo({1, 1}));
        if (img.isNull()) return tx("Page %1 can't be read.").arg(i + 1);
        img.setDotsPerMeterX(int(dpi / .0254));
        img.setDotsPerMeterY(int(dpi / .0254));
        const QString f = QString("%1/%2 %3.%4").arg(folder, base).arg(i + 1, digits, 10, QChar('0')).arg(format);
        if (!img.save(f, format == "jpg" ? "JPEG" : "PNG", format == "jpg" ? 90 : -1)) return tx("%1 can't be written.").arg(QDir::toNativeSeparators(f));
    }
    return {};
}

// the page becomes a picture of itself with the places in black: what was below is nowhere any more
int PdfPage::blackOut() {
    view_->finishEditing();
    QHash<quint64, QByteArray> made;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    for (const PageState& p : QVector<PageState>(view_->state().pages)) {
        QVector<Mark> black;
        for (const Mark& m : p.marks)
            if (m.kind == Mark::Black) black << m;
        if (black.isEmpty()) continue;
        PageState up = p;  // as it lies, all of it
        up.rotate = 0;
        up.crop = {};
        QSizeF s = p.size * (200. / 72);
        if (s.width() > 5000 || s.height() > 5000) s.scale(5000, 5000, Qt::KeepAspectRatio);
        QImage img = view_->pictureOfPage(up, s.toSize().expandedTo({1, 1}), false);
        if (img.isNull()) {
            QApplication::restoreOverrideCursor();
            say(tx("Page %1 can't be read.").arg(view_->state().indexOf(p.id) + 1));
            return 0;
        }
        QPainter q(&img);
        q.setTransform(QTransform::fromScale(img.width() / p.size.width(), img.height() / p.size.height()));
        for (const Mark& m : std::as_const(black)) q.fillPath([&] { QPainterPath b; b.addRect(m.box); return placed(m).map(b); }(), Qt::black);
        q.end();
        made.insert(p.id, Doc::pngOrJpeg(img));
    }
    QApplication::restoreOverrideCursor();
    if (made.isEmpty()) return 0;
    view_->change([&](State& s) {
        for (PageState& p : s.pages) {
            if (!made.contains(p.id)) continue;
            p.src = -1;
            p.sheet = 0;
            p.image = made.value(p.id);
            p.words.clear();
            p.marks.removeIf([](const Mark& m) { return m.kind == Mark::Black || m.kind == Mark::Kept; });
        }
    });
    say(made.size() == 1 ? tx("Blacked out. The page is a picture now; what was below is gone when you save.") : tx("Blacked out. %1 pages are pictures now; what was below is gone when you save.").arg(made.size()));
    return int(made.size());
}

// Windows' own recogniser, page after page
void PdfPage::readPictures(const QVector<int>& pages) {
    if (reading_ || !ready()) return;
    if (!winwords::possible()) return say(tx("This Windows can't read text in pictures. Add a language with text recognition in its settings."));
    auto job = std::make_shared<Job>();
    for (int i : pages) {
        if (i < 0 || i >= view_->pageCount()) continue;
        const PageState& p = view_->state().pages[i];
        if (!p.words.isEmpty() || view_->pageHasText(i)) continue;
        job->todo << p.id;
    }
    if (job->todo.isEmpty()) return say(tx("There is nothing to read: these pages have their text."));
    job_ = job;
    reading_ = true;
    refreshNotice();
    readNext();
}

void PdfPage::readNext() {
    const auto job = job_;
    if (!job) return;
    // pages that are gone by now are left out
    while (job->at < job->todo.size() && view_->state().indexOf(job->todo[job->at]) < 0) ++job->at;
    if (job->stop || job->at >= job->todo.size()) {
        job_.reset();
        reading_ = false;
        int n = 0;
        for (const auto& w : std::as_const(job->found)) n += int(w.size());
        if (n) {
            view_->change([&](State& s) {
                for (PageState& p : s.pages)
                    if (job->found.contains(p.id)) p.words = job->found.value(p.id);
            });
            say(tx("%1 words read. They can be found and copied now, and are saved with the PDF.").arg(n));
        } else {
            if (!job->stop) say(tx("No text was found."));
            noticesSeen_ << "scan";
        }
        return refreshNotice();
    }
    const quint64 id = job->todo[job->at];
    noticeText_->setText(tx("Reading page %1 of %2…").arg(job->at + 1).arg(job->todo.size()));
    placeTimer_.start();
    const PageState p = view_->state().pages[view_->state().indexOf(id)];
    QSizeF s = p.shown() * (300. / 72);
    if (s.width() > 2500 || s.height() > 2500) s.scale(2500, 2500, Qt::KeepAspectRatio);
    QPointer<PdfPage> self(this);
    const QImage img = view_->pictureOfPage(p, s.toSize().expandedTo({1, 1}), false);
    if (!self || job_ != job) return;
    const QTransform back = QTransform::fromScale(p.shown().width() / qMax(1, img.width()), p.shown().height() / qMax(1, img.height())) * view_->localOf(p).inverted();
    QThreadPool::globalInstance()->start([self, job, img, back, id, turn = p.rotate] {
        QVector<Word> words;
        if (!img.isNull())
            for (const auto& l : winwords::read(img, 1))
                for (const auto& w : l.words) {
                    Word x;
                    x.text = w.text;
                    x.box = back.mapRect(w.where);
                    x.turn = turn;
                    words << x;
                }
        QMetaObject::invokeMethod(qApp, [self, job, words, id] {
            if (!self || self->job_ != job) return;
            if (!words.isEmpty()) job->found.insert(id, words);
            ++job->at;
            self->readNext();
        });
    });
}

QString PdfPage::allText(const QVector<int>& pages) const {
    QStringList out;
    for (int i : pages)
        if (const auto pt = view_->text(i, true)) out << pt->text.trimmed();
    return out.join("\n\n");
}

// ---------------------------------------------------------------- menus
QString PdfPage::suggestName(const QString& more) const {
    const QString dir = path_.isEmpty() ? QDir::homePath() : QFileInfo(path_).absolutePath();
    return dir + "/" + QFileInfo(title()).completeBaseName() + (more.isEmpty() ? "" : " " + more) + ".pdf";
}
QString PdfPage::askFile(const QString& title, const QString& name) const { return QFileDialog::getSaveFileName(window(), title, name, "PDF (*.pdf)"); }

void PdfPage::pagesMenu(QMenu* m) {
    const auto ids = chosenPages();
    const int n = int(ids.size());
    QVector<int> idx;
    for (quint64 id : ids) idx << view_->state().indexOf(id);
    const int last = idx.isEmpty() ? view_->pageCount() : idx.last() + 1;
    auto act = [&](const QString& icon, const QString& text, std::function<void()> f) {
        auto* a = icon.isEmpty() ? m->addAction(text) : m->addAction(theme::icon(icon), text);
        connect(a, &QAction::triggered, this, f);
        a->setEnabled(view_->mayPages);
        return a;
    };
    act("rotate_left", tx("Turn left"), [this] { rotatePages(-90); });
    act("rotate_right", tx("Turn right"), [this] { rotatePages(90); });
    m->addSeparator();
    act("add", tx("Insert a blank page"), [this, last] { insertBlank(last); });
    act("pdf", tx("Insert pages from a PDF…"), [this, last] {
        const QString f = QFileDialog::getOpenFileName(window(), tx("Insert pages from a PDF…"), path_.isEmpty() ? QString() : QFileInfo(path_).absolutePath(), "PDF (*.pdf)");
        if (!f.isEmpty()) insertFile(f, last);
    });
    act("image", tx("Insert pictures as pages…"), [this, last] {
        const auto l = QFileDialog::getOpenFileNames(window(), tx("Insert pictures as pages…"), {}, "Pictures (*.png *.jpg *.jpeg *.bmp *.webp *.gif)");
        insertFiles(l, last);
    });
    act("duplicate", tx("Duplicate"), [this] { duplicatePages(); });
    m->addSeparator();
    auto* ex = m->addAction(theme::icon("save"), n == 1 ? tx("Save this page as a PDF…") : tx("Save these %1 pages as a PDF…").arg(n));
    connect(ex, &QAction::triggered, this, [this, idx] {
        const QString f = askFile(tx("Save pages"), suggestName(dialogs::pagesText(idx)));
        if (f.isEmpty()) return;
        const QString e = extractTo(f, idx);
        say(e.isEmpty() ? tx("Saved") : e);
    });
    ex->setEnabled(view_->mayCopy);
    auto* pic = m->addAction(theme::icon("image"), tx("Save as pictures…"));
    connect(pic, &QAction::triggered, this, [this, idx] {
        dialogs::Pictures p;
        if (!dialogs::askPictures(window(), view_->pageCount(), dialogs::pagesText(idx), &p)) return;
        const QString dir = QFileDialog::getExistingDirectory(window(), tx("Save as pictures…"), path_.isEmpty() ? QDir::homePath() : QFileInfo(path_).absolutePath());
        if (dir.isEmpty()) return;
        const QString e = exportPictures(dir, p.format, p.dpi, p.pages);
        say(e.isEmpty() ? tx("Saved") : e);
    });
    pic->setEnabled(view_->mayCopy);
    m->addSeparator();
    auto* h = act("bookmark", tx("Add a heading for this page…"), [this, idx] {
        bool ok = false;
        const QString s = QInputDialog::getText(window(), tx("Heading"), tx("Name:"), QLineEdit::Normal, tx("Page %1").arg(idx.value(0) + 1), &ok).trimmed();
        if (ok && !s.isEmpty()) addHeading(s, idx.value(0), 0);
    });
    h->setEnabled(n == 1 && view_->mayPages);
    bool cropped = false;
    for (int i : std::as_const(idx)) cropped = cropped || !view_->state().pages.value(i).crop.isNull();
    if (cropped)
        act("crop", tx("Undo the cropping"), [this, ids] {
            view_->change([&](State& s) {
                for (PageState& p : s.pages)
                    if (ids.contains(p.id)) p.crop = {};
            });
        });
    m->addSeparator();
    act("delete", n == 1 ? tx("Delete this page") : tx("Delete these %1 pages").arg(n), [this] { deletePages(); })->setEnabled(view_->mayPages && n < view_->pageCount());
}

void PdfPage::fillMenu(QMenu* m) {
    if (!ready()) {
        m->addAction(tx("Nothing yet"))->setEnabled(false);
        return;
    }
    const bool may = !view_->readOnly, change = view_->doc()->may(4);
    QVector<int> all;
    for (int i = 0; i < view_->pageCount(); ++i) all << i;
    auto act = [&](QMenu* to, const QString& icon, const QString& text, bool on, std::function<void()> f) {
        auto* a = icon.isEmpty() ? to->addAction(text) : to->addAction(theme::icon(icon), text);
        connect(a, &QAction::triggered, this, f);
        a->setEnabled(on);
        return a;
    };
    auto* pages = m->addMenu(theme::icon("files"), tx("Pages"));
    connect(pages, &QMenu::aboutToShow, this, [this, pages] {
        pages->clear();
        pagesMenu(pages);
    });
    act(m, "split", tx("Split into several PDFs…"), view_->mayCopy && view_->pageCount() > 1, [this] {
        QVector<QVector<int>> parts;
        bool heads = false;
        bool any = false;
        for (const Heading& h : view_->state().outline) any = any || (h.depth == 0 && h.target);
        if (!dialogs::askSplit(window(), view_->pageCount(), any, &parts, &heads)) return;
        QStringList names;
        if (heads) {
            parts.clear();
            QVector<int> starts;
            for (const Heading& h : view_->state().outline) {
                const int i = view_->state().indexOf(h.target);
                if (h.depth || i < 0 || starts.contains(i) || (!starts.isEmpty() && i < starts.last())) continue;
                starts << i;
                names << h.title;
            }
            if (!starts.isEmpty() && starts.first() > 0) {
                starts.prepend(0);
                names.prepend({});
            }
            for (int k = 0; k < starts.size(); ++k) {
                QVector<int> one;
                for (int i = starts[k]; i < (k + 1 < starts.size() ? starts[k + 1] : view_->pageCount()); ++i) one << i;
                parts << one;
            }
        }
        const QString dir = QFileDialog::getExistingDirectory(window(), tx("Split into several PDFs…"), path_.isEmpty() ? QDir::homePath() : QFileInfo(path_).absolutePath());
        if (dir.isEmpty()) return;
        const QString base = QFileInfo(title()).completeBaseName();
        for (int k = 0; k < parts.size(); ++k) {
            QString name = base + " " + QString::number(k + 1).rightJustified(int(QString::number(parts.size()).size()), '0');
            if (k < names.size() && !names[k].isEmpty()) name += " " + QString(names[k]).replace(QRegularExpression("[\\\\/:*?\"<>|]+"), " ").simplified().left(60);
            QString f = dir + "/" + name + ".pdf";
            for (int i = 2; QFileInfo::exists(f); ++i) f = dir + "/" + name + QString(" (%1).pdf").arg(i);
            const QString e = extractTo(f, parts[k]);
            if (!e.isEmpty()) return say(e);
        }
        say(tx("%1 files saved").arg(parts.size()));
    });
    m->addSeparator();
    auto* ins = m->addMenu(theme::icon("add"), tx("Put onto pages"));
    act(ins, "image", tx("Picture…"), may, [this] { insertPicture(); });
    act(ins, "signature", tx("Signature…"), may, [this] { sign(); });
    auto* st = ins->addMenu(theme::icon("stamp"), tx("Stamp"));
    fillStamps(st);
    st->setEnabled(may);
    act(ins, "numbered", tx("Page numbers…"), may, [this] {
        dialogs::Numbers n;
        if (dialogs::askNumbers(window(), view_->pageCount(), &n)) numberPages(n.place, n.form, n.start, n.skipFirst, n.size);
    });
    act(ins, "opacity", tx("Watermark…"), may, [this] {
        dialogs::Water w;
        if (dialogs::askWatermark(window(), view_->pageCount(), &w)) watermark(w.text, w.color, w.opacity, w.slanted, w.pages);
    });
    act(m, "type", tx("Read the text of scanned pages"), may && view_->mayCopy && !reading_, [this, all] { readPictures(all); });
    act(m, "note", tx("Open its text as a note"), view_->mayCopy, [this, all] { emit noteWanted(QFileInfo(title()).completeBaseName(), allText(all)); });
    act(m, "blackout", tx("Black out for good"), view_->blackouts() > 0 && change, [this] { blackOut(); });
    m->addSeparator();
    auto* copy = m->addMenu(theme::icon("save"), tx("Save a copy"));
    act(copy, {}, tx("Smaller…"), true, [this] {
        const int dpi = dialogs::askSmaller(window());
        if (!dpi) return;
        const QString f = askFile(tx("A smaller copy"), suggestName(tx("small")));
        if (f.isEmpty()) return;
        Options o;
        o.whole = true;
        o.picturesTo = qMax(0, dpi);
        const QString e = writeTo(f, o);
        say(e.isEmpty() ? tx("Saved: %1").arg(QLocale().formattedDataSize(QFileInfo(f).size())) : e);
    });
    act(copy, {}, tx("With everything fixed in it…"), change, [this] {
        const QString f = askFile(tx("With everything fixed in it…"), suggestName(tx("fixed")));
        if (f.isEmpty()) return;
        Options o;
        o.flatten = true;
        const QString e = writeTo(f, o);
        say(e.isEmpty() ? tx("Saved") : e);
    });
    act(copy, {}, tx("Without notes and drawings…"), true, [this] {
        const QString f = askFile(tx("Without notes and drawings…"), suggestName(tx("without notes")));
        if (f.isEmpty()) return;
        Options o;
        o.noMarks = true;
        const QString e = writeTo(f, o);
        say(e.isEmpty() ? tx("Saved") : e);
    });
    act(copy, {}, tx("Pages as pictures…"), view_->mayCopy, [this] {
        dialogs::Pictures p;
        if (!dialogs::askPictures(window(), view_->pageCount(), {}, &p)) return;
        const QString dir = QFileDialog::getExistingDirectory(window(), tx("Save as pictures…"), path_.isEmpty() ? QDir::homePath() : QFileInfo(path_).absolutePath());
        if (dir.isEmpty()) return;
        const QString e = exportPictures(dir, p.format, p.dpi, p.pages);
        say(e.isEmpty() ? tx("Saved") : e);
    });
    const bool locked = view_->state().protect == State::Locked || (view_->state().protect == State::Keep && view_->doc()->file().encrypted());
    act(m, "lock", locked ? tx("Change the password…") : tx("Protect with a password…"), change, [this] {
        dialogs::Protect p;
        if (!dialogs::askProtect(window(), &p)) return;
        view_->change([&](State& s) {
            s.protect = State::Locked;
            s.userPassword = p.user;
            s.ownerPassword = p.owner;
            s.permissions = p.permissions;
        });
        say(tx("It is protected when you save it."));
    });
    if (locked)
        act(m, "unlock", tx("Remove the password"), change, [this] {
            view_->change([&](State& s) { s.protect = State::Open; });
            say(tx("The password is gone when you save it."));
        });
    act(m, "info", tx("Properties…"), true, [this] {
        QMap<QByteArray, QString> info;
        bool remove = false;
        if (!dialogs::askProperties(window(), *view_->doc(), view_->state(), path_, &info, &remove)) return;
        view_->change([&](State& s) {
            if (remove) {
                s.noInfo = true;
                s.info.clear();
                return;
            }
            for (auto it = info.begin(); it != info.end(); ++it) s.info.insert(it.key(), it.value());
            s.infoChanged = true;
            s.noInfo = false;
        });
    });
    auto* att = m->addMenu(theme::icon("link"), tx("Attached files"));
    att->menuAction()->setVisible(false);
    if (const auto list = view_->doc()->attachments(); !list.isEmpty()) {
        att->menuAction()->setVisible(true);
        for (const auto& x : list)
            act(att, {}, QString(x.name).replace('&', "&&"), view_->mayCopy, [this, x] {
                const QString f = QFileDialog::getSaveFileName(window(), tx("Save the attached file"), (path_.isEmpty() ? QDir::homePath() : QFileInfo(path_).absolutePath()) + "/" + x.name);
                if (f.isEmpty()) return;
                QString err;
                say(textio::writeFile(f, view_->doc()->file().decoded(x.stream), &err) ? tx("Saved") : err);
            });
    }
    m->addSeparator();
    auto* two = act(m, {}, tx("Two pages side by side"), true, [this] { view_->setTwoUp(!view_->twoUp()); });
    two->setCheckable(true);
    two->setChecked(view_->twoUp());
    auto* dark = act(m, "moon", tx("Dark pages"), true, [this] { view_->setDarkPages(!view_->darkPages()); });
    dark->setCheckable(true);
    dark->setChecked(view_->darkPages());
    if (view_->hasForm()) {
        auto* tint = act(m, {}, tx("Show where to fill in"), view_->mayFill, [this] { view_->showFields(!view_->fieldsShown()); });
        tint->setCheckable(true);
        tint->setChecked(view_->fieldsShown());
        act(m, {}, tx("Empty the form"), view_->mayFill, [this] {
            view_->change([&](State& s) {
                for (const Field& f : view_->doc()->fields)
                    if (!f.readOnly && f.kind != Field::Button && f.kind != Field::Sign) s.fields.insert(f.num, f.kind == Field::Check || f.kind == Field::Radio ? "Off" : "");
            });
        });
    }
    act(m, {}, tx("Back to where I was"), view_->canGoBack(), [this] { view_->goBack(); });
    act(m, {}, View::author.isEmpty() ? tx("My name for notes…") : tx("My name for notes: %1…").arg(View::author), may, [this] {
        bool ok = false;
        const QString s = QInputDialog::getText(window(), tx("My name for notes"), tx("It is saved in the PDF with each note. Empty: no name."), QLineEdit::Normal, View::author, &ok).trimmed();
        if (ok) View::author = s;
    });
}

void PdfPage::contextMenu(const QPoint& at) {
    QMenu m(this);
    const bool may = !view_->readOnly;
    auto act = [&](const QString& icon, const QString& text, bool on, std::function<void()> f) {
        auto* a = icon.isEmpty() ? m.addAction(text) : m.addAction(theme::icon(icon), text);
        connect(a, &QAction::triggered, this, f);
        a->setEnabled(on);
        return a;
    };
    if (view_->hasTextSelection()) {
        act("copy", tx("Copy"), view_->mayCopy, [this] { view_->copy(); });
        m.addSeparator();
        act("highlighter", tx("Highlight"), may, [this] { view_->markSelection(Mark::Highlight); });
        act("underline", tx("Underline"), may, [this] { view_->markSelection(Mark::Underline); });
        act("strike", tx("Strike out"), may, [this] { view_->markSelection(Mark::Strike); });
        act("squiggly", tx("Wavy line"), may, [this] { view_->markSelection(Mark::Squiggly); });
        act("note", tx("Comment on it"), may, [this] {
            view_->markSelection(Mark::Highlight);
            const auto& p = view_->state().pages;
            quint64 newest = 0;
            for (const PageState& x : p)
                for (const Mark& k : x.marks) newest = qMax(newest, k.id);
            if (newest) view_->editComment(newest);
        });
        m.addSeparator();
        act("edit", tx("Write something else there…"), may, [this] { view_->replaceSelectedText(); });
        act("blackout", tx("Mark to black out"), may, [this] { view_->markSelection(Mark::Black); });
        m.addSeparator();
        act("search", tx("Find it in this PDF"), true, [this] { find(); });
    } else if (!view_->selection().isEmpty()) {
        const auto sel = view_->selection();
        const Mark* k = view_->mark(sel.first());
        if (k && k->kind == Mark::Text) act("edit", tx("Edit the text"), may, [this, sel] { view_->editText(sel.first()); });
        if (k && k->kind != Mark::Text && k->kind != Mark::Link) act("note", tx("Comment"), true, [this, sel] { view_->editComment(sel.first()); });
        if (k && k->kind == Mark::Link)
            act("edit", tx("Where it goes…"), may, [this, sel] {
                const Mark* x = view_->mark(sel.first());
                if (!x) return;
                QString to = x->text.startsWith('#') ? "#" + QString::number(view_->state().indexOf(x->text.mid(1).toULongLong())) : x->text;
                if (!dialogs::askLink(window(), view_->pageCount(), &to)) return;
                const QString then = to.startsWith('#') ? "#" + QString::number(view_->state().pages[to.mid(1).toInt()].id) : to;
                view_->changeSelected([then](Mark& y) { y.text = then; });
            });
        if (k && k->kind != Mark::Kept) {
            act("cut", tx("Cut"), may, [this] { view_->copy(true); });
            act("copy", tx("Copy"), true, [this] { view_->copy(); });
            act("duplicate", tx("Duplicate"), may, [this] { view_->duplicateSelection(); });
            m.addSeparator();
            act({}, tx("To the front"), may, [this] { view_->toFront(true); });
            act({}, tx("To the back"), may, [this] { view_->toFront(false); });
            if (view_->pageCount() > 1)
                act({}, tx("Put onto every page"), may, [this, sel] {
                    int page = -1;
                    view_->mark(sel.first(), &page);
                    QVector<Mark> some;
                    for (const Mark& x : view_->state().pages[page].marks)
                        if (sel.contains(x.id) && x.kind != Mark::Kept) some << x;
                    view_->change([&](State& s) {
                        for (int i = 0; i < s.pages.size(); ++i)
                            if (i != page)
                                for (Mark x : some) {
                                    x.id = freshId();
                                    s.pages[i].marks << x;
                                }
                    });
                });
        }
        m.addSeparator();
        act("delete", tx("Delete"), may, [this] { view_->deleteSelection(); });
    } else {
        act("paste", tx("Paste"), may, [this] { view_->paste(); });
        act("select", tx("Select all"), true, [this] { view_->selectAll(); });
        m.addSeparator();
        auto* pages = m.addMenu(theme::icon("files"), tx("This page"));
        panel_->thumbs()->choose({view_->state().pages.value(view_->currentPage()).id});
        pagesMenu(pages);
        act("bookmark", tx("Add a heading here…"), view_->mayPages, [this, at] {
            bool ok = false;
            const QString s = QInputDialog::getText(window(), tx("Heading"), tx("Name:"), QLineEdit::Normal, {}, &ok).trimmed();
            if (!ok || s.isEmpty()) return;
            const QPointF v = view_->viewport()->mapFromGlobal(at);
            const int i = view_->pageAt(v, true);
            addHeading(s, i, qMax(0., view_->toPage(i, v).y() - 10));
        });
        act({}, tx("Back to where I was"), view_->canGoBack(), [this] { view_->goBack(); });
    }
    m.exec(at);
}

// ---------------------------------------------------------------- printing
void PdfPage::print() {
    if (!ready()) return;
    if (!view_->doc()->may(3)) return say(tx("Its author doesn't allow this PDF to be printed."));
    view_->finishEditing();
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(title());
    printer.setFromTo(1, view_->pageCount());
    if (view_->pageCount()) {
        const QSizeF s = view_->state().pages[0].shown();
        printer.setPageOrientation(s.width() > s.height() ? QPageLayout::Landscape : QPageLayout::Portrait);
    }
    QPrintDialog dlg(&printer, window());
    dlg.setOption(QAbstractPrintDialog::PrintPageRange);
    dlg.setOption(QAbstractPrintDialog::PrintCurrentPage);
    dlg.setMinMax(1, qMax(1, view_->pageCount()));
    if (dlg.exec() != QDialog::Accepted) return;
    int from = 0, to = view_->pageCount() - 1;
    if (dlg.printRange() == QAbstractPrintDialog::PageRange && printer.fromPage() > 0) from = printer.fromPage() - 1, to = qMin(to, printer.toPage() - 1);
    if (dlg.printRange() == QAbstractPrintDialog::CurrentPage) from = to = view_->currentPage();
    QPainter p;
    bool began = false;
    for (int i = from; i <= to; ++i) {
        emit message(tx("Printing page %1 of %2").arg(i - from + 1).arg(to - from + 1));
        const QSizeF s = view_->state().pages[i].shown();
        printer.setPageOrientation(s.width() > s.height() ? QPageLayout::Landscape : QPageLayout::Portrait);
        if (!began) {
            if (!p.begin(&printer)) return say(tx("It can't be printed."));
            began = true;
        } else {
            printer.newPage();
        }
        const QRectF page(QPointF(0, 0), QSizeF(printer.pageLayout().paintRectPixels(printer.resolution()).size()));
        const QSizeF on = s.scaled(page.size(), Qt::KeepAspectRatio);
        const double dpi = qMin(300., double(printer.resolution()));
        const QSize px = (on * dpi / printer.resolution()).toSize().boundedTo(QSize(6000, 6000)).expandedTo({1, 1});
        const QImage img = view_->picture(i, px);
        if (img.isNull()) continue;
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(QRectF(QPointF((page.width() - on.width()) / 2, (page.height() - on.height()) / 2), on), img);
    }
}

// ---------------------------------------------------------------- settings
void PdfPage::loadOptions(QSettings& qs) {
    View::author = qs.value("pdf/author").toString();
    for (PdfTool x : {PdfTool::Highlight, PdfTool::Underline, PdfTool::Strike, PdfTool::Squiggly, PdfTool::Pen, PdfTool::Marker, PdfTool::Text, PdfTool::Note, PdfTool::Rect, PdfTool::Oval, PdfTool::Line, PdfTool::Arrow, PdfTool::Cover}) {
        const QString k = QString("pdf/tool%1/").arg(int(x));
        Style& s = View::styleOf(x);
        if (!qs.contains(k + "color")) continue;
        s.color = QColor(qs.value(k + "color").toString());
        const QString f = qs.value(k + "fill").toString();
        s.fill = f.isEmpty() ? QColor() : QColor(f);
        s.width = qBound(0., qs.value(k + "width", s.width).toDouble(), 60.);
        s.opacity = qBound(.05, qs.value(k + "opacity", s.opacity).toDouble(), 1.);
        s.size = qBound(4., qs.value(k + "size", s.size).toDouble(), 400.);
        s.font = qs.value(k + "font", s.font).toString();
        s.bold = qs.value(k + "bold").toBool();
        s.italic = qs.value(k + "italic").toBool();
        s.frame = qs.value(k + "frame").toBool();
        s.align = qBound(0, qs.value(k + "align").toInt(), 2);
    }
}

void PdfPage::saveOptions(QSettings& qs) {
    qs.setValue("pdf/author", View::author);
    for (PdfTool x : {PdfTool::Highlight, PdfTool::Underline, PdfTool::Strike, PdfTool::Squiggly, PdfTool::Pen, PdfTool::Marker, PdfTool::Text, PdfTool::Note, PdfTool::Rect, PdfTool::Oval, PdfTool::Line, PdfTool::Arrow, PdfTool::Cover}) {
        const QString k = QString("pdf/tool%1/").arg(int(x));
        const Style& s = View::styleOf(x);
        qs.setValue(k + "color", s.color.name());
        qs.setValue(k + "fill", s.fill.isValid() ? s.fill.name() : QString());
        qs.setValue(k + "width", s.width);
        qs.setValue(k + "opacity", s.opacity);
        qs.setValue(k + "size", s.size);
        qs.setValue(k + "font", s.font);
        qs.setValue(k + "bold", s.bold);
        qs.setValue(k + "italic", s.italic);
        qs.setValue(k + "frame", s.frame);
        qs.setValue(k + "align", s.align);
    }
}
