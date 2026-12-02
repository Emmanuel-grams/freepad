#include "pdfpanels.h"

#include <QApplication>
#include <QDrag>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "../i18n.h"
#include "../theme.h"
#include "../widgets.h"

using theme::t;

namespace pdf {
namespace {
constexpr int PIC = 116, HIGH = 150, CELL_W = 148, CELL_H = 188;
const char* MIME = "application/x-freepad-pdfpages";

// "... what was FOUND in it ..."
class HitRow : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {100, 54}; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        p->save();
        const QRect r = o.rect.adjusted(4, 1, -4, -1);
        if (o.state & (QStyle::State_Selected | QStyle::State_MouseOver)) {
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(Qt::NoPen);
            p->setBrush(o.state & QStyle::State_Selected ? t().accentSoft : t().hover);
            p->drawRoundedRect(r, 6, 6);
        }
        QRect in = r.adjusted(8, 4, -8, -4);
        p->setFont(theme::font(theme::Type::Caption));
        p->setPen(t().text3);
        p->drawText(in, Qt::AlignTop | Qt::AlignLeft, i.data(Qt::UserRole + 3).toString());
        in.setTop(in.top() + 17);
        const QString a = i.data(Qt::UserRole).toString(), b = i.data(Qt::UserRole + 1).toString(), c = i.data(Qt::UserRole + 2).toString();
        QFont f = theme::font(theme::Type::Body), s = theme::font(theme::Type::Strong);
        const QFontMetrics fm(f), sm(s);
        // what was found is always seen
        const int room = in.width() - sm.horizontalAdvance(b);
        const QString left = fm.elidedText(a, Qt::ElideLeft, qMax(0, qMin(room * 3 / 10, fm.horizontalAdvance(a))));
        int x = in.left();
        auto put = [&](const QString& text, const QFont& font, const QColor& color) {
            p->setFont(font);
            p->setPen(color);
            const int w = QFontMetrics(font).horizontalAdvance(text);
            p->drawText(QRect(x, in.top(), in.right() - x + 1, in.height()), Qt::AlignTop | Qt::AlignLeft, QFontMetrics(font).elidedText(text, Qt::ElideRight, in.right() - x));
            x += w;
        };
        put(left, f, t().text2);
        put(b, s, t().accentText);
        if (x < in.right()) put(c, f, t().text2);
        p->restore();
    }
};

class NoteRow : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const int w = qMax(80, (o.widget ? static_cast<const QListWidget*>(o.widget)->viewport()->width() : 200) - 52);
        const QString s = i.data(Qt::UserRole + 2).toString();
        const int h = s.isEmpty() ? 0 : QFontMetrics(theme::font(theme::Type::Body)).boundingRect(QRect(0, 0, w, 400), Qt::TextWordWrap, s).height();
        return {100, 32 + qMin(h, 100) + (h ? 4 : 0)};
    }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = o.rect.adjusted(4, 1, -4, -1);
        if (o.state & (QStyle::State_Selected | QStyle::State_MouseOver)) {
            p->setPen(Qt::NoPen);
            p->setBrush(o.state & QStyle::State_Selected ? t().accentSoft : t().hover);
            p->drawRoundedRect(r, 6, 6);
        }
        const QColor c = i.data(Qt::UserRole + 3).value<QColor>();
        p->setPen(Qt::NoPen);
        p->setBrush(c.isValid() ? c : t().text3);
        p->drawRoundedRect(QRectF(r.left() + 8, r.top() + 9, 12, 12), 3, 3);
        QRect in = r.adjusted(28, 5, -8, -4);
        p->setFont(theme::font(theme::Type::Caption));
        p->setPen(t().text3);
        p->drawText(in, Qt::AlignTop | Qt::AlignLeft, QFontMetrics(p->font()).elidedText(i.data(Qt::UserRole + 1).toString(), Qt::ElideRight, in.width()));
        in.setTop(in.top() + 20);
        p->setFont(theme::font(theme::Type::Body));
        p->setPen(t().text);
        p->drawText(in, Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, i.data(Qt::UserRole + 2).toString());
        p->restore();
    }
};

QString nameOf(Mark::Kind k) {
    switch (k) {
    case Mark::Ink: return tx("Drawing");
    case Mark::Marker:
    case Mark::Highlight: return tx("Highlight");
    case Mark::Underline: return tx("Underlined");
    case Mark::Strike: return tx("Struck out");
    case Mark::Squiggly: return tx("Wavy line");
    case Mark::Text: return tx("Text");
    case Mark::Note: return tx("Note");
    case Mark::Rect:
    case Mark::Oval: return tx("Shape");
    case Mark::Line:
    case Mark::Arrow: return tx("Line");
    case Mark::Picture: return tx("Picture");
    case Mark::Cover: return tx("Covered");
    case Mark::Black: return tx("To be blacked out");
    case Mark::Link: return tx("Link");
    case Mark::Kept: return tx("Note");
    }
    return {};
}
}  // namespace

// ---------------------------------------------------------------- pages
Thumbs::Thumbs(View* view, QWidget* parent) : QAbstractScrollArea(parent), view_(view) {
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setAutoFillBackground(false);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setAccessibleName(tx("Pages"));
    verticalScrollBar()->setSingleStep(40);
    connect(view, &View::pagesChanged, this, [this] {
        sel_.removeIf([this](quint64 id) { return view_->state().indexOf(id) < 0; });
        setRange();
        viewport()->update();
    });
    connect(view, &View::changed, viewport(), qOverload<>(&QWidget::update));
    connect(view, &View::thumbReady, this, [this](quint64 id) {
        const int i = view_->state().indexOf(id);
        if (i >= 0) viewport()->update(cell(i));
    });
    connect(view, &View::viewChanged, this, [this] { showCurrent(); });
    connect(theme::notifier(), &theme::Notifier::changed, viewport(), qOverload<>(&QWidget::update));
    scroll_.setInterval(30);
    connect(&scroll_, &QTimer::timeout, this, [this] {
        const int y = viewport()->mapFromGlobal(QCursor::pos()).y();
        const int d = y < 30 ? y - 30 : y > viewport()->height() - 30 ? y - viewport()->height() + 30 : 0;
        verticalScrollBar()->setValue(verticalScrollBar()->value() + d);
    });
}

int Thumbs::columns() const { return qMax(1, viewport()->width() / CELL_W); }

QRect Thumbs::cell(int i) const {
    const int n = columns(), left = (viewport()->width() - n * CELL_W) / 2;
    return QRect(left + i % n * CELL_W, 6 + i / n * CELL_H - verticalScrollBar()->value(), CELL_W, CELL_H);
}

int Thumbs::at(QPoint p) const {
    const int n = columns(), left = (viewport()->width() - n * CELL_W) / 2;
    if (p.x() < left || p.x() >= left + n * CELL_W) return -1;
    const int i = (p.y() + verticalScrollBar()->value() - 6) / CELL_H * n + (p.x() - left) / CELL_W;
    return p.y() + verticalScrollBar()->value() >= 6 && i >= 0 && i < view_->pageCount() ? i : -1;
}

int Thumbs::gapAt(QPoint p) const {
    const int n = columns(), left = (viewport()->width() - n * CELL_W) / 2;
    const int row = qMax(0, (p.y() + verticalScrollBar()->value() - 6)) / CELL_H;
    int i;
    if (n == 1) i = row + ((p.y() + verticalScrollBar()->value() - 6) % CELL_H > CELL_H / 2 ? 1 : 0);
    else i = row * n + qBound(0, (p.x() - left + CELL_W / 2) / CELL_W, n);
    return qBound(0, i, view_->pageCount());
}

void Thumbs::setRange() {
    const int rows = (view_->pageCount() + columns() - 1) / columns();
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, qMax(0, rows * CELL_H + 12 - viewport()->height()));
}

void Thumbs::resizeEvent(QResizeEvent* e) {
    QAbstractScrollArea::resizeEvent(e);
    setRange();
}

QVector<quint64> Thumbs::selected() const {
    if (sel_.size() < 2 && view_->pageCount()) {
        const quint64 now = view_->state().pages[qBound(0, view_->currentPage(), view_->pageCount() - 1)].id;
        if (sel_.isEmpty() || !isVisible()) return {now};
    }
    QVector<quint64> out;
    for (const PageState& p : view_->state().pages)
        if (sel_.contains(p.id)) out << p.id;
    return out;
}

void Thumbs::choose(const QVector<quint64>& ids) {
    sel_ = ids;
    viewport()->update();
}

void Thumbs::showCurrent() {
    viewport()->update();
    if (dragging_ || !isVisible() || hasFocus()) return;
    const QRect r = cell(view_->currentPage());
    if (r.top() < 0) verticalScrollBar()->setValue(verticalScrollBar()->value() + r.top() - 6);
    else if (r.bottom() > viewport()->height()) verticalScrollBar()->setValue(verticalScrollBar()->value() + r.bottom() - viewport()->height() + 6);
}

void Thumbs::paintEvent(QPaintEvent* e) {
    QPainter p(viewport());
    p.fillRect(e->rect(), t().panel);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const int n = columns(), firstRow = qMax(0, verticalScrollBar()->value() / CELL_H);
    const auto& pages = view_->state().pages;
    for (int i = firstRow * n; i < pages.size(); ++i) {
        const QRect c = cell(i);
        if (c.top() > e->rect().bottom()) break;
        if (!c.intersects(e->rect())) continue;
        const QSizeF s = pages[i].shown().scaled(QSizeF(PIC, HIGH), Qt::KeepAspectRatio);
        const QRectF r(c.center().x() - s.width() / 2, c.top() + 6 + (HIGH - s.height()) / 2, s.width(), s.height());
        const bool on = sel_.contains(pages[i].id), now = i == view_->currentPage();
        if (on) {
            p.setPen(Qt::NoPen);
            p.setBrush(t().accentSoft);
            p.drawRoundedRect(QRectF(c).adjusted(3, 1, -3, -3), 8, 8);
        }
        p.fillRect(r.adjusted(-1, 0, 1, 2), QColor(0, 0, 0, 26));
        p.fillRect(r, Qt::white);
        const QImage img = view_->thumb(i, int(s.width()));
        if (!img.isNull()) p.drawImage(r, img);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(now ? t().accent : t().border, now ? 2 : 1));
        p.drawRect(r.adjusted(-.5, -.5, .5, .5));
        p.setFont(theme::font(theme::Type::Caption));
        p.setPen(now ? t().accentText : t().text2);
        p.drawText(QRect(c.left(), c.bottom() - 26, c.width(), 18), Qt::AlignCenter, QString::number(i + 1));
        if (hasFocus() && on && pages[i].id == anchor_) {
            p.setPen(QPen(t().accent, 1.4));
            p.drawRoundedRect(QRectF(c).adjusted(3, 1, -3, -3), 8, 8);
        }
    }
    if (drop_ >= 0) {
        p.setPen(QPen(t().accent, 3, Qt::SolidLine, Qt::RoundCap));
        if (n == 1) {
            const QRect c = cell(drop_);
            p.drawLine(c.left() + 14, c.top() - 1, c.right() - 14, c.top() - 1);
        } else {
            const QRect c = cell(drop_ % n == 0 && drop_ == view_->pageCount() && drop_ ? drop_ - 1 : drop_);
            const int x = drop_ % n == 0 && drop_ == view_->pageCount() && drop_ ? c.right() : c.left();
            p.drawLine(x, c.top() + 8, x, c.bottom() - 30);
        }
    }
}

void Thumbs::mousePressEvent(QMouseEvent* e) {
    setFocus();
    const int i = at(e->pos());
    press_ = e->pos();
    deselect_ = false;
    dragging_ = false;
    if (i < 0) {
        choose({});
        return;
    }
    const quint64 id = view_->state().pages[i].id;
    if (e->modifiers() & Qt::ShiftModifier && anchor_) {
        const int a = view_->state().indexOf(anchor_);
        if (a >= 0) {
            sel_.clear();
            for (int k = qMin(a, i); k <= qMax(a, i); ++k) sel_ << view_->state().pages[k].id;
        }
    } else if (e->modifiers() & Qt::ControlModifier) {
        if (sel_.contains(id)) sel_.removeAll(id);
        else sel_ << id;
        anchor_ = id;
    } else {
        if (!sel_.contains(id)) sel_ = {id};
        else deselect_ = e->button() == Qt::LeftButton;
        anchor_ = id;
        if (e->button() == Qt::LeftButton) view_->goTo(i);
    }
    viewport()->update();
}

void Thumbs::mouseMoveEvent(QMouseEvent* e) {
    if (!(e->buttons() & Qt::LeftButton) || dragging_ || sel_.isEmpty() || !view_->mayPages) return;
    if ((e->pos() - press_).manhattanLength() < QApplication::startDragDistance() || at(press_) < 0) return;
    dragging_ = true;
    deselect_ = false;
    auto* d = new QDrag(this);
    auto* m = new QMimeData;
    m->setData(MIME, QByteArray::number(quintptr(this)));
    d->setMimeData(m);
    const int i = at(press_);
    const QImage img = view_->thumb(i, 80);
    if (!img.isNull()) {
        QPixmap pm = QPixmap::fromImage(img);
        if (sel_.size() > 1) {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(t().accent);
            p.drawEllipse(QRectF(4, 4, 24, 24));
            p.setPen(t().onAccent);
            p.drawText(QRectF(4, 4, 24, 24), Qt::AlignCenter, QString::number(sel_.size()));
        }
        d->setPixmap(pm);
    }
    scroll_.start();
    d->exec(Qt::MoveAction);
    scroll_.stop();
    dragging_ = false;
    drop_ = -1;
    viewport()->update();
}

void Thumbs::mouseReleaseEvent(QMouseEvent*) {
    if (deselect_ && anchor_) choose({anchor_});
    deselect_ = false;
}

void Thumbs::dragEnterEvent(QDragEnterEvent* e) {
    if (!view_->mayPages) return;
    if (e->mimeData()->hasFormat(MIME) && e->source() == this) return e->acceptProposedAction();
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile()) e->acceptProposedAction();
}
void Thumbs::dragMoveEvent(QDragMoveEvent* e) {
    drop_ = gapAt(e->position().toPoint());
    viewport()->update();
    e->acceptProposedAction();
}
void Thumbs::dragLeaveEvent(QDragLeaveEvent*) {
    drop_ = -1;
    viewport()->update();
}
void Thumbs::dropEvent(QDropEvent* e) {
    const int to = gapAt(e->position().toPoint());
    drop_ = -1;
    viewport()->update();
    e->acceptProposedAction();
    if (e->mimeData()->hasFormat(MIME)) return emit moved(selected(), to);
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile()) files << u.toLocalFile();
    if (!files.isEmpty()) emit filesDropped(files, to);
}

void Thumbs::keyPressEvent(QKeyEvent* e) {
    const int n = view_->pageCount();
    if (!n) return;
    int i = view_->state().indexOf(anchor_);
    if (i < 0) i = view_->currentPage();
    const int was = i;
    switch (e->key()) {
    case Qt::Key_Left: --i; break;
    case Qt::Key_Right: ++i; break;
    case Qt::Key_Up: i -= columns(); break;
    case Qt::Key_Down: i += columns(); break;
    case Qt::Key_Home: i = 0; break;
    case Qt::Key_End: i = n - 1; break;
    case Qt::Key_PageUp: i -= qMax(1, viewport()->height() / CELL_H) * columns(); break;
    case Qt::Key_PageDown: i += qMax(1, viewport()->height() / CELL_H) * columns(); break;
    case Qt::Key_Delete: return emit removeWanted();
    case Qt::Key_A:
        if (e->modifiers() & Qt::ControlModifier) {
            sel_.clear();
            for (const PageState& p : view_->state().pages) sel_ << p.id;
            return viewport()->update();
        }
        [[fallthrough]];
    default: return QAbstractScrollArea::keyPressEvent(e);
    }
    i = qBound(0, i, n - 1);
    const quint64 id = view_->state().pages[i].id;
    if (e->modifiers() & Qt::AltModifier && view_->mayPages) {  // moves them
        if (i != was) emit moved(selected(), i > was ? i + 1 : i);
        return;
    }
    if (e->modifiers() & Qt::ShiftModifier) {
        if (!sel_.contains(id)) sel_ << id;
    } else {
        sel_ = {id};
    }
    anchor_ = id;
    view_->goTo(i, -1, false);
    const QRect r = cell(i);
    if (r.top() < 0) verticalScrollBar()->setValue(verticalScrollBar()->value() + r.top() - 6);
    else if (r.bottom() > viewport()->height()) verticalScrollBar()->setValue(verticalScrollBar()->value() + r.bottom() - viewport()->height() + 6);
    viewport()->update();
}

void Thumbs::contextMenuEvent(QContextMenuEvent* e) { emit menuWanted(e->globalPos()); }

// ---------------------------------------------------------------- all of it
Panel::Panel(View* view, QWidget* parent) : QWidget(parent), view_(view) {
    setObjectName("sidePanel");
    setAttribute(Qt::WA_StyledBackground);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 6, 0, 0);
    v->setSpacing(6);
    auto* row = new QHBoxLayout;
    row->setContentsMargins(12, 0, 8, 0);
    row->setSpacing(2);
    name_ = theme::label({}, theme::Type::Strong, "panelTitle");
    row->addWidget(name_, 1);
    for (const auto& [id, icon, name] : QVector<std::tuple<QString, QString, QString>>{{"pages", "grid", tx("Pages")}, {"contents", "bullets", tx("Contents")}, {"notes", "sticky", tx("Notes")}, {"search", "search", tx("Find")}}) {
        auto* b = theme::iconButton(icon, name, 14, true);
        b->setAccessibleName(name);
        connect(b, &QToolButton::clicked, this, [this, id = id] { showTab(id); });
        tabs_.insert(id, b);
        row->addWidget(b);
    }
    v->addLayout(row);
    stack_ = new QStackedWidget;
    v->addWidget(stack_, 1);

    thumbs_ = new Thumbs(view);
    stack_->addWidget(thumbs_);

    auto note = [](const QString& text) {
        auto* l = theme::label({}, theme::Type::Body, "hint");
        l->setText(text);
        l->setWordWrap(true);
        l->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        l->setContentsMargins(18, 24, 18, 0);
        return l;
    };
    auto* c = new QWidget;
    auto* cv = new QVBoxLayout(c);
    cv->setContentsMargins(0, 0, 0, 0);
    contents_ = new QTreeWidget;
    contents_->setHeaderHidden(true);
    contents_->setFrameShape(QFrame::NoFrame);
    contents_->setIndentation(14);
    contents_->setUniformRowHeights(true);
    contents_->setContextMenuPolicy(Qt::CustomContextMenu);
    contents_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    contents_->setAccessibleName(tx("Contents"));
    contentsNone_ = note(tx("This PDF has no contents. Right-click a page to add a heading."));
    cv->addWidget(contents_, 1);
    cv->addWidget(contentsNone_, 1);
    stack_->addWidget(c);
    auto open = [this](QTreeWidgetItem* it) {
        const Heading h = view_->state().outline.value(it->data(0, Qt::UserRole).toInt());
        if (!h.to.url.isEmpty()) return emit view_->linkWanted(QUrl(h.to.url));
        const int i = view_->state().indexOf(h.target);
        if (i >= 0) view_->goTo(i, h.to.y);
    };
    connect(contents_, &QTreeWidget::itemClicked, this, open);
    connect(contents_, &QTreeWidget::itemActivated, this, open);
    connect(contents_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& p) {
        auto* it = contents_->itemAt(p);
        if (it) emit headingMenu(contents_->viewport()->mapToGlobal(p), it->data(0, Qt::UserRole).toInt());
    });

    auto* nw = new QWidget;
    auto* nv = new QVBoxLayout(nw);
    nv->setContentsMargins(0, 0, 0, 0);
    notes_ = new QListWidget;
    notes_->setFrameShape(QFrame::NoFrame);
    notes_->setItemDelegate(new NoteRow(notes_));
    notes_->setMouseTracking(true);
    notes_->setResizeMode(QListView::Adjust);
    notes_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    notes_->setAccessibleName(tx("Notes"));
    notesNone_ = note(tx("Nothing is noted in this PDF yet."));
    nv->addWidget(notes_, 1);
    nv->addWidget(notesNone_, 1);
    stack_->addWidget(nw);
    auto go = [this](QListWidgetItem* it) {
        const int i = view_->state().indexOf(it->data(Qt::UserRole).toULongLong());
        if (i < 0) return;
        const quint64 m = it->data(Qt::UserRole + 4).toULongLong();
        if (m) view_->showMark(i, m);
        else view_->goTo(i, it->data(Qt::UserRole + 5).toDouble());
    };
    connect(notes_, &QListWidget::itemClicked, this, go);
    connect(notes_, &QListWidget::itemActivated, this, [this, go](QListWidgetItem* it) {
        go(it);
        if (const quint64 m = it->data(Qt::UserRole + 4).toULongLong()) view_->editComment(m);
    });

    auto* sw = new QWidget;
    auto* sv = new QVBoxLayout(sw);
    sv->setContentsMargins(0, 0, 0, 0);
    sv->setSpacing(4);
    auto* sr = new QHBoxLayout;
    sr->setContentsMargins(8, 0, 6, 0);
    sr->setSpacing(2);
    field_ = new SearchField(tx("Find in this PDF"));
    cased_ = theme::iconButton("case", tx("Match case"), 14, true);
    words_ = theme::iconButton("word", tx("Whole words"), 14, true);
    sr->addWidget(field_, 1);
    sr->addWidget(cased_);
    sr->addWidget(words_);
    sv->addLayout(sr);
    auto* cr = new QHBoxLayout;
    cr->setContentsMargins(12, 0, 6, 0);
    count_ = theme::label({}, theme::Type::Caption, "dim");
    auto* up = theme::iconButton("up", theme::tip(tx("Previous"), "Shift+F3"), 12);
    auto* down = theme::iconButton("down", theme::tip(tx("Next"), "F3"), 12);
    cr->addWidget(count_, 1);
    cr->addWidget(up);
    cr->addWidget(down);
    sv->addLayout(cr);
    hits_ = new QListWidget;
    hits_->setFrameShape(QFrame::NoFrame);
    hits_->setItemDelegate(new HitRow(hits_));
    hits_->setMouseTracking(true);
    hits_->setUniformItemSizes(true);
    hits_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    hits_->setAccessibleName(tx("What was found"));
    sv->addWidget(hits_, 1);
    stack_->addWidget(sw);
    auto look = [this] { view_->find(field_->text(), cased_->isChecked(), words_->isChecked()); };
    findTimer_.setSingleShot(true);
    findTimer_.setInterval(220);
    connect(&findTimer_, &QTimer::timeout, this, look);
    connect(field_, &QLineEdit::textChanged, &findTimer_, qOverload<>(&QTimer::start));
    connect(cased_, &QToolButton::toggled, this, look);
    connect(words_, &QToolButton::toggled, this, look);
    connect(field_, &QLineEdit::returnPressed, this, [this] { next(QApplication::keyboardModifiers() & Qt::ShiftModifier ? -1 : 1); });
    connect(up, &QToolButton::clicked, this, [this] { next(-1); });
    connect(down, &QToolButton::clicked, this, [this] { next(1); });
    connect(hits_, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) { view_->findNext(hits_->row(it) - view_->hit()); });
    hitsTimer_.setSingleShot(true);
    hitsTimer_.setInterval(60);
    connect(&hitsTimer_, &QTimer::timeout, this, &Panel::refreshHits);
    connect(view, &View::hitsChanged, &hitsTimer_, qOverload<>(&QTimer::start));

    notesTimer_.setSingleShot(true);
    notesTimer_.setInterval(150);
    connect(&notesTimer_, &QTimer::timeout, this, [this] {
        if (current() == "notes") refreshNotes();
        if (current() == "contents") refreshContents();
    });
    connect(view, &View::changed, &notesTimer_, qOverload<>(&QTimer::start));
    connect(view, &View::pagesChanged, &notesTimer_, qOverload<>(&QTimer::start));
    connect(view, &View::viewChanged, this, &Panel::markContents);
    connect(view, &View::selectionChanged, this, [this] {
        if (current() != "notes" || view_->selection().size() != 1) return;
        for (int i = 0; i < notes_->count(); ++i)
            if (notes_->item(i)->data(Qt::UserRole + 4).toULongLong() == view_->selection()[0]) notes_->setCurrentRow(i);
    });
    showTab("pages");
}

QString Panel::current() const { return now_; }

void Panel::paintEvent(QPaintEvent*) { QPainter(this).fillRect(rect(), t().panel); }

void Panel::showTab(const QString& tab) {
    static const QStringList all{"pages", "contents", "notes", "search"};
    const int i = int(all.indexOf(tab));
    if (i < 0) return;
    now_ = tab;
    for (auto it = tabs_.begin(); it != tabs_.end(); ++it) it.value()->setChecked(it.key() == tab);
    name_->setText(tabs_.value(tab)->accessibleName());
    stack_->setCurrentIndex(i);
    if (tab == "contents") refreshContents();
    if (tab == "notes") refreshNotes();
    if (tab == "pages") thumbs_->showCurrent();
}

void Panel::focusSearch() {
    showTab("search");
    if (view_->hasTextSelection()) {
        const QString s = view_->selectedText();
        if (!s.contains('\n') && s.size() < 80) field_->setText(s);
    }
    field_->setFocus();
    field_->selectAll();
}

void Panel::next(int step) {
    if (findTimer_.isActive()) {
        findTimer_.stop();
        view_->find(field_->text(), cased_->isChecked(), words_->isChecked());
        return;
    }
    if (view_->hits().isEmpty()) {
        showTab("search");
        if (!field_->text().isEmpty()) view_->find(field_->text(), cased_->isChecked(), words_->isChecked());
        return;
    }
    view_->findNext(step);
}

void Panel::refreshContents() {
    const auto& o = view_->state().outline;
    contents_->setVisible(!o.isEmpty());
    contentsNone_->setVisible(o.isEmpty());
    QString key;
    for (const Heading& h : o) key += h.title + QChar(1) + QString::number(h.depth) + QChar(2);
    if (key == shownFor_) return markContents();
    shownFor_ = key;
    contents_->clear();
    QVector<QTreeWidgetItem*> at;
    for (int i = 0; i < o.size(); ++i) {
        const int d = qMin(o[i].depth, int(at.size()));
        auto* it = d > 0 ? new QTreeWidgetItem(at[d - 1]) : new QTreeWidgetItem(contents_);
        it->setText(0, o[i].title);
        it->setToolTip(0, o[i].title);
        it->setData(0, Qt::UserRole, i);
        at.resize(d);
        at << it;
    }
    if (o.size() < 40) contents_->expandAll();
    else contents_->expandToDepth(0);
    markContents();
}

// where one is
void Panel::markContents() {
    if (current() != "contents" || contents_->hasFocus()) return;
    const auto& st = view_->state();
    int best = -1;
    QHash<quint64, int> index;
    for (int i = 0; i < st.pages.size(); ++i) index.insert(st.pages[i].id, i);
    for (int i = 0; i < st.outline.size(); ++i) {
        const int p = index.value(st.outline[i].target, -1);
        if (p >= 0 && p <= view_->currentPage() && (best < 0 || p >= index.value(st.outline[best].target, -1))) best = i;
    }
    if (best < 0) return;
    QTreeWidgetItemIterator it(contents_);
    for (; *it; ++it)
        if ((*it)->data(0, Qt::UserRole).toInt() == best) {
            QTreeWidgetItem* x = *it;
            while (x->parent() && !x->parent()->isExpanded()) x = x->parent();
            contents_->setCurrentItem(x);
            break;
        }
}

void Panel::refreshNotes() {
    const int at = notes_->verticalScrollBar()->value();
    notes_->clear();
    const auto& pages = view_->state().pages;
    int n = 0;
    auto add = [&](const PageState& p, int i, const Mark& m, quint64 id, const QString& more) {
        if (++n > 3000) return;
        auto* it = new QListWidgetItem;
        QString head = tx("Page %1").arg(i + 1) + "  ·  " + nameOf(m.kind);
        if (!m.author.isEmpty()) head += "  ·  " + m.author;
        QString said = m.kind == Mark::Link && m.text.startsWith('#') ? tx("To page %1").arg(view_->state().indexOf(m.text.mid(1).toULongLong()) + 1) : m.text;
        if (!more.isEmpty()) said += (said.isEmpty() ? "" : "\n") + more;
        it->setData(Qt::UserRole, p.id);
        it->setData(Qt::UserRole + 1, head);
        it->setData(Qt::UserRole + 2, said.left(400));
        it->setData(Qt::UserRole + 3, m.kind == Mark::Cover ? m.fill : m.color);
        it->setData(Qt::UserRole + 4, id);
        it->setData(Qt::UserRole + 5, bounds(m).top());
        it->setData(Qt::AccessibleTextRole, head + ": " + said);
        notes_->addItem(it);
    };
    for (int i = 0; i < pages.size(); ++i) {
        QVector<Mark> ms = pages[i].marks;
        std::stable_sort(ms.begin(), ms.end(), [](const Mark& a, const Mark& b) { return bounds(a).top() < bounds(b).top(); });
        for (const Mark& m : std::as_const(ms)) {
            // strokes without a word say nothing here
            if (m.text.isEmpty() && (m.kind == Mark::Cover || m.kind == Mark::Picture || m.strokes())) continue;
            add(pages[i], i, m, m.id, {});
        }
        if (pages[i].src >= 0)
            for (const Other& o : view_->doc()->others(pages[i].src, pages[i].sheet)) {
                QStringList r;
                for (const Reply& x : o.replies) r << (x.author.isEmpty() ? QString() : x.author + ": ") + x.text;
                add(pages[i], i, o.mark, 0, r.join('\n'));
            }
    }
    notes_->setVisible(n > 0);
    notesNone_->setVisible(n == 0);
    notes_->verticalScrollBar()->setValue(at);
}

void Panel::refreshHits() {
    const auto& h = view_->hits();
    const QString what = field_->text().trimmed();
    if (what.isEmpty()) count_->clear();
    else if (view_->searching()) count_->setText(h.isEmpty() ? tx("Looking…") : tx("%1 found, looking on…").arg(h.size()));
    else if (h.isEmpty()) count_->setText(tx("Nothing found"));
    else count_->setText(tx("%1 of %2").arg(view_->hit() + 1).arg(h.size()));
    const int most = qMin<int>(2000, int(h.size()));
    const QSignalBlocker b(hits_);
    if (shownHits_ != most || (most && hits_->count() && (hits_->item(0)->data(Qt::UserRole + 1).toString() != h[0].what || hits_->item(most - 1)->data(Qt::UserRole + 4).toULongLong() != h[most - 1].page)) || view_->searching()) {
        hits_->clear();
        QHash<quint64, int> index;
        for (int i = 0; i < view_->state().pages.size(); ++i) index.insert(view_->state().pages[i].id, i);
        for (int i = 0; i < most; ++i) {
            auto* it = new QListWidgetItem;
            it->setData(Qt::UserRole, h[i].before);
            it->setData(Qt::UserRole + 1, h[i].what);
            it->setData(Qt::UserRole + 2, h[i].after);
            const QString page = tx("Page %1").arg(index.value(h[i].page) + 1);
            it->setData(Qt::UserRole + 3, page);
            it->setData(Qt::UserRole + 4, h[i].page);
            it->setData(Qt::AccessibleTextRole, page + ": " + h[i].before + h[i].what + h[i].after);
            hits_->addItem(it);
        }
        shownHits_ = most;
    }
    if (view_->hit() >= 0 && view_->hit() < hits_->count()) hits_->setCurrentRow(view_->hit());
}
}  // namespace pdf
