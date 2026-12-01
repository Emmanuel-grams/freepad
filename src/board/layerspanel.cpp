#include "layerspanel.h"

#include <QAccessible>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include "../access.h"
#include "../i18n.h"
#include "../theme.h"
#include "../widgets.h"
#include "canvas.h"
#include "effectsdialog.h"
#include "params.h"

using theme::t;

namespace {
constexpr int ROW = 46, THUMB_W = 42, THUMB_H = 32, INDENT = 14;

const Node* siblingList(const Board* b, int id, int* index, int* count) {
    const int p = b->parentOf(id);
    const QVector<Node>& list = p ? b->node(p)->children : b->root();
    for (int i = 0; i < list.size(); ++i)
        if (list[i].id == id) {
            *index = i;
            *count = int(list.size());
            return &list[i];
        }
    return nullptr;
}
}  // namespace

// ---------------------------------------------------------------- list
LayerList::LayerList(Board* board, QWidget* parent) : QAbstractScrollArea(parent), board_(board) {
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::TabFocus);
    setAccessibleName(tx("Layers"));
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
    verticalScrollBar()->setSingleStep(ROW / 2);
    setMinimumHeight(60);
    edit_ = new QLineEdit(viewport());
    edit_->hide();
    edit_->installEventFilter(this);
    connect(edit_, &QLineEdit::editingFinished, this, [this] {
        if (!editId_) return;
        const int id = editId_;
        editId_ = 0;
        const QString name = edit_->text().trimmed();
        edit_->hide();
        Node* n = board_->edit(id);
        if (n && !name.isEmpty() && n->name != name) {
            n->name = name;
            board_->commit("Rename layer");
        }
    });
    thumbTimer_.setSingleShot(true);
    thumbTimer_.setInterval(140);
    connect(&thumbTimer_, &QTimer::timeout, this, &LayerList::updateThumbs);
    connect(board_, &Board::changed, this, &LayerList::rebuild);
    connect(theme::notifier(), &theme::Notifier::changed, this, [this] { viewport()->update(); });
    rebuild();
}

void LayerList::rebuild() {
    rows_.clear();
    std::function<void(const QVector<Node>&, int)> go = [&](const QVector<Node>& v, int depth) {
        for (auto n = v.crbegin(); n != v.crend(); ++n) {  // top first
            rows_.append({n->id, depth});
            if (n->group && n->expanded) go(n->children, depth + 1);
        }
    };
    go(board_->root(), 0);
    verticalScrollBar()->setRange(0, qMax(0, int(rows_.size()) * ROW + 6 - viewport()->height()));
    verticalScrollBar()->setPageStep(viewport()->height());
    if (!thumbTimer_.isActive()) thumbTimer_.start();
    viewport()->update();
}

void LayerList::resizeEvent(QResizeEvent*) { rebuild(); }

void LayerList::updateThumbs() {
    const double d = devicePixelRatioF();
    QSet<int> alive;
    for (auto& r : std::as_const(rows_)) {
        const Node* n = board_->node(r.id);
        if (!n) continue;
        Thumb& t = thumbs_[r.id];
        if (n->hasMask && (t.maskPm.isNull() || t.hides != n->maskHides || t.mask != n->mask)) {
            t.mask = n->mask;
            t.hides = n->maskHides;
            QPixmap pm(QSize(THUMB_W, THUMB_H) * d);
            pm.fill(n->maskHides ? Qt::black : Qt::white);
            QRectF b;
            for (auto& it : n->items) b |= it->bounds();
            if (n->group || n->adjust || b.isEmpty()) b = board_->contentBounds();
            if (!b.isEmpty()) {
                QPainter p(&pm);
                p.setRenderHints(QPainter::Antialiasing);
                const double k = qMin((pm.width() - 4) / b.width(), (pm.height() - 4) / b.height());
                p.translate(pm.width() / 2.0, pm.height() / 2.0);
                p.scale(k, k);
                p.translate(-b.center());
                for (auto& it : n->mask) it->render(p);
            }
            pm.setDevicePixelRatio(d);
            t.maskPm = pm;
        }
        if (n->group || n->adjust) continue;
        alive.insert(r.id);
        if (!t.pm.isNull() && t.paper == board_->state().background && t.items.constData() == n->items.constData() && t.items.size() == n->items.size()) continue;
        t.items = n->items;
        t.paper = board_->state().background;
        QPixmap pm(QSize(THUMB_W, THUMB_H) * d);
        pm.fill(board_->state().background);
        QRectF b;
        for (auto& it : n->items) b |= it->bounds();
        if (!b.isEmpty()) {
            QPainter p(&pm);
            p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
            const double k = qMin((pm.width() - 4) / b.width(), (pm.height() - 4) / b.height());
            p.translate(pm.width() / 2.0, pm.height() / 2.0);
            p.scale(k, k);
            p.translate(-b.center());
            // a very full layer: its thumbnail doesn't need every stroke
            const qsizetype step = qMax<qsizetype>(1, n->items.size() / 600);
            for (qsizetype i = 0; i < n->items.size(); i += step) n->items[i]->render(p);
        }
        pm.setDevicePixelRatio(d);
        t.pm = pm;
    }
    viewport()->update();
}

int LayerList::rowAt(int y) const {
    const int r = (y + verticalScrollBar()->value()) / ROW;
    return y + verticalScrollBar()->value() >= 0 && r < rows_.size() ? r : -1;
}

QRect LayerList::rowRect(int row) const {
    return QRect(0, row * ROW - verticalScrollBar()->value(), viewport()->width(), ROW);
}

LayerList::Columns LayerList::columns(int row) const {
    const QRect r = rowRect(row);
    const Node* n = board_->node(rows_[row].id);
    Columns c;
    c.eye = QRect(r.left() + 8, r.top(), 28, ROW);
    int x = c.eye.right() + 4 + rows_[row].depth * INDENT;
    if (n->clip) {
        c.clip = QRect(x, r.top(), 14, ROW);
        x += 14;
    }
    if (n->group) {
        c.arrow = QRect(x, r.top(), 16, ROW);
        x += 16;
        c.thumb = QRect(x, r.top() + (ROW - 22) / 2, 22, 22);
    } else {
        c.thumb = QRect(x, r.top() + (ROW - THUMB_H) / 2, THUMB_W, THUMB_H);
    }
    c.lock = QRect(r.right() - 34, r.top(), 26, ROW);
    x = c.thumb.right() + 11;
    if (n->hasMask) {
        const int mw = r.width() < 230 ? 26 : 34;
        c.mask = QRect(c.thumb.right() + 6, r.top() + (ROW - THUMB_H) / 2, mw, THUMB_H);
        x = c.mask.right() + 9;
    }
    if (n->fx.any()) c.fx = QRect(c.lock.left() - 24, r.top(), 24, ROW);
    c.name = QRect(x, r.top(), qMax(20, (n->fx.any() ? c.fx.left() : c.lock.left()) - x), ROW);
    return c;
}

void LayerList::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(viewport()->rect(), t().panel);
    for (int i = 0; i < rows_.size(); ++i) {
        const QRect r = rowRect(i);
        if (r.bottom() < 0 || r.top() > viewport()->height()) continue;
        const Node* n = board_->node(rows_[i].id);
        if (!n) continue;
        const Columns c = columns(i);
        const bool active = n->id == board_->active();
        if (active) {
            p.setPen(Qt::NoPen);
            p.setBrush(t().accentSoft);
            p.drawRoundedRect(QRectF(r).adjusted(6, 1, -6, -1), 7, 7);
            if (hasFocus()) {
                p.setPen(QPen(t().accent, access::opt().strongFocus ? 3 : 1));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(QRectF(r).adjusted(7, 2, -7, -2), 6, 6);
            }
        } else if (i == hover_ && !dragId_) {
            p.setPen(Qt::NoPen);
            p.setBrush(t().hover);
            p.drawRoundedRect(QRectF(r).adjusted(6, 1, -6, -1), 7, 7);
        }

        const bool shown = board_->isShown(n->id);
        theme::paintIcon(&p, QRectF(c.eye.center().x() - 7, c.eye.center().y() - 7, 15, 15), n->visible ? "eye" : "eye_off",
                         n->visible ? shown ? t().text : t().text2 : t().text3);
        if (n->clip) theme::paintIcon(&p, QRectF(c.clip.x(), c.clip.center().y() - 6, 12, 12), "clip_mask", t().text2);
        if (n->group) {
            theme::paintIcon(&p, QRectF(c.arrow.center().x() - 4, c.arrow.center().y() - 4, 9, 9), n->expanded ? "down" : "right", t().text2);
            theme::paintIcon(&p, QRectF(c.thumb).adjusted(2, 2, -2, -2), n->expanded ? "folder_open" : "folder", active ? t().accentText : t().text);
        } else if (n->adjust) {
            p.setPen(QPen(active && maskEdit_ != n->id ? t().accent : t().border, active ? 1.4 : 1));
            p.setBrush(t().raised);
            p.drawRoundedRect(QRectF(c.thumb).adjusted(.5, .5, -.5, -.5), 5, 5);
            theme::paintIcon(&p, QRectF(c.thumb.center().x() - 8, c.thumb.center().y() - 7.5, 16, 16), "adjust", shown ? t().text : t().text3);
        } else {
            p.setOpacity(shown ? 1 : .4);
            const auto th = thumbs_.constFind(n->id);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(c.thumb), 5, 5);
            p.save();
            p.setClipPath(clip);
            if (th != thumbs_.constEnd()) p.drawPixmap(c.thumb, th->pm);
            else p.fillRect(c.thumb, board_->state().background);
            p.restore();
            p.setPen(QPen(active && maskEdit_ != n->id ? t().accent : t().border, active ? 1.4 : 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(c.thumb).adjusted(.5, .5, -.5, -.5), 5, 5);
            p.setOpacity(1);
        }
        if (n->hasMask) {
            const auto th = thumbs_.constFind(n->id);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(c.mask), 5, 5);
            p.save();
            p.setClipPath(clip);
            p.setOpacity(n->maskOn ? 1 : .35);
            if (th != thumbs_.constEnd() && !th->maskPm.isNull()) p.drawPixmap(c.mask, th->maskPm, QRectF((THUMB_W - c.mask.width()) / 2.0 * th->maskPm.devicePixelRatio(), 0, c.mask.width() * th->maskPm.devicePixelRatio(), THUMB_H * th->maskPm.devicePixelRatio()).toRect());
            else p.fillRect(c.mask, n->maskHides ? Qt::black : Qt::white);
            p.restore();
            const bool painting = maskEdit_ == n->id;
            p.setPen(QPen(painting ? t().accent : t().border, painting ? 2 : 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(c.mask).adjusted(.5, .5, -.5, -.5), 5, 5);
            if (!n->maskOn) {
                p.setPen(QPen(t().bad, 1.6));
                p.drawLine(c.mask.topLeft() + QPoint(4, 4), c.mask.bottomRight() - QPoint(4, 4));
            }
        }
        if (n->fx.any()) theme::paintIcon(&p, QRectF(c.fx.center().x() - 7, c.fx.center().y() - 7, 15, 15), "fx", active ? t().accentText : t().text2);
        // name, and below it what is special about the layer
        QStringList notes;
        if (n->blend != Blend::Normal && n->blend != Blend::PassThrough) notes << tx(blendInfo(n->blend).name);
        if (n->alphaLock) notes << tx("Transparency locked");
        if (n->opacity < .9999) notes << QString("%1%").arg(qRound(n->opacity * 100));
        p.setFont(theme::font(active ? theme::Type::Strong : theme::Type::Body));
        p.setPen(shown ? t().text : t().text2);
        const QRect nameRect = notes.isEmpty() ? c.name : c.name.adjusted(0, 6, 0, -ROW / 2 + 2);
        if (editId_ != n->id)
            p.drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(n->name, Qt::ElideRight, c.name.width()));
        if (!notes.isEmpty()) {
            p.setFont(theme::font(theme::Type::Caption));
            p.setPen(t().text2);
            p.drawText(c.name.adjusted(0, ROW / 2 - 1, 0, -5), Qt::AlignVCenter | Qt::AlignLeft,
                       p.fontMetrics().elidedText(notes.join("  ·  "), Qt::ElideRight, c.name.width()));
        }
        if (n->locked || (i == hover_ && !dragId_)) {
            theme::paintIcon(&p, QRectF(c.lock.center().x() - 6, c.lock.center().y() - 6, 13, 13), n->locked ? "lock" : "unlock", n->locked ? t().accentText : t().text3);
        }
        if (n->id == dragId_) {
            QColor veil = t().panel;
            veil.setAlpha(150);
            p.fillRect(r, veil);
        }
    }
    if (dragId_ && drop_.valid) {
        if (drop_.into) {
            p.setPen(QPen(t().accent, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(6, drop_.y + 1, viewport()->width() - 12, ROW - 2), 7, 7);
        } else {
            const int x = 38 + drop_.depth * INDENT;
            p.setPen(QPen(t().accent, 2));
            p.drawLine(x, drop_.y, viewport()->width() - 4, drop_.y);
            p.setBrush(t().accent);
            p.drawEllipse(QPointF(x, drop_.y), 2.5, 2.5);
        }
    }
}

LayerList::Drop LayerList::dropAt(int y) const {
    Drop d;
    const int abs = y + verticalScrollBar()->value();
    int row = abs / ROW;
    if (abs < 0) row = 0;
    if (row >= rows_.size()) {  // below everything
        d.valid = true;
        d.y = int(rows_.size()) * ROW - verticalScrollBar()->value();
        return d;
    }
    const Node* n = board_->node(rows_[row].id);
    const double frac = qBound(0.0, double(abs - row * ROW) / ROW, 1.0);
    int idx = 0, count = 0;
    siblingList(board_, n->id, &idx, &count);
    const int top = rowRect(row).top();
    if (n->group && frac > .28 && (frac < .72 || n->expanded)) {
        d.into = true;
        d.parent = n->id;
        d.index = int(n->children.size());
        d.y = top;
        d.depth = rows_[row].depth + 1;
    } else {
        d.parent = board_->parentOf(n->id);
        d.depth = rows_[row].depth;
        d.index = frac < .5 ? idx + 1 : idx;
        d.y = frac < .5 ? qMax(1, top) : top + ROW;
    }
    d.valid = true;
    for (int k = d.parent; k; k = board_->parentOf(k))
        if (k == dragId_) d.valid = false;
    return d;
}

void LayerList::mousePressEvent(QMouseEvent* e) {
    const int row = rowAt(int(e->position().y()));
    if (row < 0) return;
    const int id = rows_[row].id;
    const QPoint pos = e->position().toPoint();
    const Columns c = columns(row);
    if (e->button() != Qt::LeftButton) {
        board_->setActive(id);
        return;
    }
    if (c.eye.contains(pos)) {
        if (e->modifiers() & Qt::AltModifier) return solo(id);
        Node* n = board_->edit(id);
        n->visible = !n->visible;
        sweepEyes_ = true;  // keep dragging to switch more of them
        sweepTo_ = n->visible;
        board_->commit(n->visible ? "Show layer" : "Hide layer");
        return;
    }
    if (c.arrow.contains(pos)) {
        Node* n = board_->edit(id);
        n->expanded = !n->expanded;
        board_->touch();
        return;
    }
    if (c.lock.contains(pos)) {
        Node* n = board_->edit(id);
        n->locked = !n->locked;
        board_->commit(n->locked ? "Lock layer" : "Unlock layer");
        return;
    }
    if (board_->node(id)->hasMask && c.mask.contains(pos)) {
        board_->setActive(id);
        if (e->modifiers() & Qt::ShiftModifier) {
            Node* n = board_->edit(id);
            n->maskOn = !n->maskOn;
            board_->commit(n->maskOn ? "Turn mask on" : "Turn mask off");
        } else if (e->modifiers() & Qt::AltModifier) {
            board_->invertMask(id);
        } else {
            emit maskClicked(maskEdit_ == id ? 0 : id);
        }
        return;
    }
    if (board_->node(id)->fx.any() && c.fx.contains(pos)) {
        board_->setActive(id);
        emit effectsWanted(id);
        return;
    }
    if (e->modifiers() & Qt::AltModifier) {  // Photoshop: Alt-click makes a clipping mask
        int i, cnt;
        if (siblingList(board_, id, &i, &cnt) && i > 0) {
            Node* n = board_->edit(id);
            n->clip = !n->clip;
            board_->commit("Clipping mask");
        }
        return;
    }
    if (e->modifiers() & Qt::ControlModifier && c.thumb.contains(pos)) {
        emit selectContents(id);
        return;
    }
    board_->setActive(id);
    if (maskEdit_ && c.thumb.contains(pos)) emit maskClicked(0);
    pressRow_ = row;
    press_ = pos;
}

QVector<int> LayerList::shownIds() const {
    QVector<int> l;
    for (auto& r : rows_) l << r.id;
    return l;
}

void LayerList::keyPressEvent(QKeyEvent* e) {
    int row = -1;
    for (int i = 0; i < rows_.size(); ++i)
        if (rows_[i].id == board_->active()) row = i;
    Node* n = row >= 0 ? board_->edit(rows_[row].id) : nullptr;
    auto go = [&](int to) {
        if (to < 0 || to >= rows_.size()) return;
        board_->setActive(rows_[to].id);
        const QRect r = rowRect(to);
        if (r.top() < 0 || r.bottom() > viewport()->height()) verticalScrollBar()->setValue(to * ROW - viewport()->height() / 2);
        if (auto* i = QAccessible::queryAccessibleInterface(this))
            if (auto* c = i->child(to)) access::announce(c->text(QAccessible::Name), this);
    };
    const bool ctrl = e->modifiers() & Qt::ControlModifier;
    switch (e->key()) {
    case Qt::Key_Up: return ctrl && n ? board_->shiftNode(n->id, 1) : go(row - 1);
    case Qt::Key_Down: return ctrl && n ? board_->shiftNode(n->id, -1) : go(row + 1);
    case Qt::Key_Home: return go(0);
    case Qt::Key_End: return go(int(rows_.size()) - 1);
    case Qt::Key_Space:
        if (!n) return;
        n->visible = !n->visible;
        board_->commit(n->visible ? "Show layer" : "Hide layer");
        return access::announce(n->visible ? tx("shown") : tx("hidden"), this);
    case Qt::Key_F2:
        if (n) rename(n->id);
        return;
    case Qt::Key_Delete:
        if (n) board_->removeNode(n->id);
        return;
    case Qt::Key_Left:
    case Qt::Key_Right:
        if (n && n->group) {
            n->expanded = e->key() == Qt::Key_Right;
            board_->touch();
        }
        return;
    case Qt::Key_Menu:
        if (n) emit menuRequested(n->id, viewport()->mapToGlobal(rowRect(row).center()));
        return;
    default: QAbstractScrollArea::keyPressEvent(e);
    }
}

void LayerList::setMaskEdit(int id) {
    maskEdit_ = id;
    viewport()->update();
}

QRect LayerList::partOf(int id, const QString& part) const {
    for (int i = 0; i < rows_.size(); ++i)
        if (rows_[i].id == id) {
            const Columns c = columns(i);
            return part == "eye" ? c.eye : part == "thumb" ? c.thumb : part == "mask" ? c.mask : part == "fx" ? c.fx : part == "lock" ? c.lock : part == "name" ? c.name : rowRect(i);
        }
    return {};
}

void LayerList::mouseMoveEvent(QMouseEvent* e) {
    const QPoint pos = e->position().toPoint();
    const int row = rowAt(pos.y());
    if (sweepEyes_ && row >= 0) {
        Node* n = board_->edit(rows_[row].id);
        if (n && n->visible != sweepTo_) {
            n->visible = sweepTo_;
            board_->commit("Layer visibility", "eyes");
        }
        return;
    }
    if (pressRow_ >= 0 && !dragId_ && pressRow_ < rows_.size() && (pos - press_).manhattanLength() > 7) dragId_ = rows_[pressRow_].id;
    if (dragId_) {
        drop_ = dropAt(pos.y());
        if (pos.y() < 12) verticalScrollBar()->setValue(verticalScrollBar()->value() - 8);
        if (pos.y() > viewport()->height() - 12) verticalScrollBar()->setValue(verticalScrollBar()->value() + 8);
        viewport()->setCursor(drop_.valid ? Qt::ClosedHandCursor : Qt::ForbiddenCursor);
        viewport()->update();
        return;
    }
    if (row != hover_) {
        hover_ = row;
        viewport()->update();
    }
    QString tip;
    if (row >= 0) {
        const Columns c = columns(row);
        if (c.eye.contains(pos)) tip = "Show or hide (Alt-click: only this one; drag over several)";
        else if (c.lock.contains(pos)) tip = "Lock or unlock";
        else if (c.mask.contains(pos)) tip = "Click: paint on the mask\nShift-click: turn it off and on\nAlt-click: invert it";
        else if (c.fx.contains(pos)) tip = "Layer effects";
        else if (c.thumb.contains(pos)) tip = "Ctrl-click: select everything on this layer";
        else tip = board_->node(rows_[row].id)->name + "\n" + tx("Double-click to rename, drag to move, Alt-click for a clipping mask");
    }
    tip = tx(tip);
    if (viewport()->toolTip() != tip) viewport()->setToolTip(tip);
}

void LayerList::mouseReleaseEvent(QMouseEvent*) {
    sweepEyes_ = false;
    pressRow_ = -1;
    if (dragId_) {
        const int id = dragId_;
        dragId_ = 0;
        viewport()->unsetCursor();
        if (drop_.valid) {
            if (drop_.into)
                if (Node* g = board_->edit(drop_.parent)) g->expanded = true;
            board_->moveNode(id, drop_.parent, drop_.index);
        }
        viewport()->update();
    }
}

void LayerList::mouseDoubleClickEvent(QMouseEvent* e) {
    const int row = rowAt(int(e->position().y()));
    if (row < 0) return;
    const Columns c = columns(row);
    if (c.name.contains(e->position().toPoint()) || c.thumb.contains(e->position().toPoint()))
        rename(rows_[row].id);
    else
        mousePressEvent(e);
}

void LayerList::leaveEvent(QEvent*) {
    hover_ = -1;
    viewport()->update();
}

void LayerList::contextMenuEvent(QContextMenuEvent* e) {
    const int row = rowAt(viewport()->mapFromGlobal(e->globalPos()).y());
    emit menuRequested(row >= 0 ? rows_[row].id : 0, e->globalPos());
}

void LayerList::rename(int id) {
    for (int i = 0; i < rows_.size(); ++i) {
        if (rows_[i].id != id) continue;
        const QRect r = rowRect(i);
        if (r.top() < 0 || r.bottom() > viewport()->height()) verticalScrollBar()->setValue(i * ROW - viewport()->height() / 2);
        const Columns c = columns(i);
        editId_ = id;
        edit_->setText(board_->node(id)->name);
        edit_->setGeometry(c.name.left() - 4, c.name.center().y() - 12, c.name.width() + 8, 25);
        edit_->show();
        edit_->setFocus();
        edit_->selectAll();
        return;
    }
}

bool LayerList::eventFilter(QObject* o, QEvent* e) {
    if (o == edit_ && e->type() == QEvent::ShortcutOverride) {
        e->accept();
        return true;
    }
    if (o == edit_ && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
        editId_ = 0;
        edit_->hide();
        viewport()->update();
        return true;
    }
    return QAbstractScrollArea::eventFilter(o, e);
}

void LayerList::solo(int id) {
    // the top-level node this one is in
    int root = id;
    while (board_->parentOf(root)) root = board_->parentOf(root);
    bool alone = true;
    for (auto& n : board_->root()) alone = alone && (n.id == root || !n.visible);
    const QVector<Node> all = board_->root();
    for (auto& n : all) board_->edit(n.id)->visible = alone || n.id == root;
    for (int k = id; k; k = board_->parentOf(k)) board_->edit(k)->visible = true;
    board_->commit(alone ? "Show all layers" : "Show only this layer");
}

// ---------------------------------------------------------------- panel
LayersPanel::LayersPanel(Board* board, QWidget* parent) : QWidget(parent), board_(board) {
    setObjectName("layersPanel");
    setAttribute(Qt::WA_StyledBackground);
    setMinimumWidth(190);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(1, 0, 0, 0);
    v->setSpacing(0);
    auto* more = theme::iconButton("more", "Layer menu", 14);
    auto* close = theme::iconButton("close", theme::tip("Hide layers", "F7"), 10);
    v->addWidget(panelHeader("Layers", {more, close}));

    auto* top = new QHBoxLayout;
    top->setContentsMargins(12, 0, 12, 8);
    blend_ = new QComboBox;
    blend_->setToolTip("Blend mode");
    blend_->setMaxVisibleItems(40);
    blend_->setFocusPolicy(Qt::NoFocus);
    blend_->setMinimumWidth(60);
    blend_->setMinimumHeight(30);
    top->addWidget(blend_, 1);
    v->addLayout(top);
    auto* op = new QHBoxLayout;
    op->setContentsMargins(14, 0, 12, 10);
    op->setSpacing(10);
    op->addWidget(theme::label("Opacity", theme::Type::Body, "dim"));
    opacity_ = new QSlider(Qt::Horizontal);
    opacity_->setRange(0, 100);
    opacity_->setFocusPolicy(Qt::NoFocus);
    opacity_->setMinimumWidth(30);
    percent_ = new QSpinBox;
    percent_->setRange(0, 100);
    percent_->setSuffix(" %");
    percent_->setFixedWidth(60);
    percent_->setAlignment(Qt::AlignCenter);
    percent_->setKeyboardTracking(false);
    op->addWidget(opacity_, 1);
    op->addWidget(percent_);
    v->addLayout(op);
    auto* locks = new QHBoxLayout;
    locks->setContentsMargins(14, 0, 8, 6);
    locks->setSpacing(1);
    lock_ = theme::iconButton("lock", "Lock layer", 14, true);
    alpha_ = theme::iconButton("alpha_lock", "Lock transparency: draw only where there is something already", 14, true);
    clip_ = theme::iconButton("clip_mask", "Clipping mask: show this layer only where the one below has something", 14, true);
    merge_ = theme::iconButton("merge", theme::tip("Merge down", "Ctrl+E"), 14);
    locks->addWidget(theme::label("Lock", theme::Type::Body, "dim"));
    locks->addStretch(1);
    for (auto* b : {lock_, alpha_}) locks->addWidget(b);
    locks->addWidget(theme::vline());
    for (auto* b : {clip_, merge_}) locks->addWidget(b);
    v->addLayout(locks);
    v->addWidget(hline());

    list_ = new LayerList(board);
    v->addWidget(list_, 1);
    v->addWidget(hline());
    // what an adjustment layer is set to
    params_ = new QWidget;
    auto* pv = new QVBoxLayout(params_);
    pv->setContentsMargins(14, 10, 12, 10);
    pv->setSpacing(8);
    paramsTitle_ = theme::label({}, theme::Type::Strong);
    sliders_ = new ParamSliders;
    pv->addWidget(paramsTitle_);
    pv->addWidget(sliders_);
    pv->addWidget(hline());
    v->addWidget(params_);
    params_->hide();

    auto* foot = new QHBoxLayout;
    foot->setContentsMargins(8, 5, 8, 5);
    foot->setSpacing(1);
    fx_ = theme::iconButton("fx", "Layer effects: shadow, glow, outline, colour", 15);
    mask_ = theme::iconButton("mask", "Add a mask, or paint on it", 15, true);
    adjust_ = theme::iconButton("adjust", "New adjustment layer", 15);
    auto* dup = theme::iconButton("duplicate", theme::tip("Duplicate layer", "Ctrl+J"), 14);
    auto* grp = theme::iconButton("folder_new", theme::tip("New group", "Ctrl+G"), 15);
    auto* add = theme::iconButton("add", theme::tip("New layer", "Ctrl+Shift+N"), 14);
    del_ = theme::iconButton("delete", "Delete layer", 14);
    foot->addWidget(fx_);
    foot->addWidget(mask_);
    foot->addWidget(adjust_);
    foot->addStretch(1);
    for (auto* b : {dup, grp, add, del_}) foot->addWidget(b);
    v->addLayout(foot);

    connect(close, &QToolButton::clicked, this, &LayersPanel::closeRequested);
    connect(more, &QToolButton::clicked, this, [this, more] {
        QMenu m(this);
        fillMenu(&m, board_->active());
        m.exec(more->mapToGlobal(QPoint(0, more->height())));
    });
    connect(list_, &LayerList::menuRequested, this, [this](int id, QPoint at) {
        QMenu m(this);
        fillMenu(&m, id ? id : board_->active());
        m.exec(at);
    });
    connect(list_, &LayerList::selectContents, this, &LayersPanel::selectContents);
    connect(blend_, &QComboBox::activated, this, [this] {
        if (Node* n = board_->edit(board_->active())) {
            n->blend = Blend(blend_->currentData().toInt());
            board_->commit("Blend mode", "blend");
        }
    });
    connect(opacity_, &QSlider::valueChanged, percent_, &QSpinBox::setValue);
    connect(percent_, &QSpinBox::valueChanged, opacity_, &QSlider::setValue);
    connect(opacity_, &QSlider::valueChanged, this, [this](int val) {
        Node* n = board_->edit(board_->active());
        if (!n || qRound(n->opacity * 100) == val) return;
        n->opacity = val / 100.0;
        board_->commit("Layer opacity", QString("opacity%1").arg(n->id));
    });
    connect(clip_, &QToolButton::clicked, this, [this] {
        if (Node* n = board_->edit(board_->active())) {
            n->clip = !n->clip;
            board_->commit("Clipping mask");
        }
    });
    connect(lock_, &QToolButton::clicked, this, [this] {
        if (Node* n = board_->edit(board_->active())) {
            n->locked = !n->locked;
            board_->commit(n->locked ? "Lock layer" : "Unlock layer");
        }
    });
    connect(alpha_, &QToolButton::clicked, this, [this] {
        if (Node* n = board_->edit(board_->active())) {
            n->alphaLock = !n->alphaLock;
            board_->commit(n->alphaLock ? "Lock transparency" : "Unlock transparency");
        }
    });
    connect(mask_, &QToolButton::clicked, this, [this] {
        const int id = board_->active();
        const Node* n = board_->node(id);
        if (!n) return;
        const bool painting = mask_->property("painting").toBool();
        if (!n->hasMask) board_->addMask(id, QApplication::keyboardModifiers() & Qt::AltModifier);
        emit maskEditWanted(painting ? 0 : id);
        refresh();
    });
    connect(fx_, &QToolButton::clicked, this, [this] { editEffects(board_->active()); });
    connect(adjust_, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        addAdjustmentMenu(&m);
        m.exec(adjust_->mapToGlobal(QPoint(0, -m.sizeHint().height() - 4)));
    });
    connect(list_, &LayerList::maskClicked, this, &LayersPanel::maskEditWanted);
    connect(list_, &LayerList::effectsWanted, this, &LayersPanel::editEffects);
    connect(sliders_, &ParamSliders::changed, this, [this](const adjust::Values& k) {
        Node* n = board_->edit(board_->active());
        if (!n || !n->adjust) return;
        n->adj = k;
        board_->touch();
    });
    connect(sliders_, &ParamSliders::finished, this, [this] { board_->commit("Adjustment", QString("adjust%1").arg(board_->active())); });
    connect(merge_, &QToolButton::clicked, this, [this] {
        QString why;
        if (!board_->mergeDown(board_->active(), &why) && !why.isEmpty()) emit toast(why);
    });
    connect(dup, &QToolButton::clicked, this, [this] { board_->duplicateNode(board_->active()); });
    connect(grp, &QToolButton::clicked, this, [this] { board_->addGroup(); });
    connect(add, &QToolButton::clicked, this, [this] { board_->addLayer(); });
    connect(del_, &QToolButton::clicked, this, [this] { board_->removeNode(board_->active()); });
    connect(board_, &Board::changed, this, &LayersPanel::refresh);
    refresh();
}

void LayersPanel::refresh() {
    const Node* n = board_->node(board_->active());
    if (!n) return;
    const QSignalBlocker a(blend_), b(opacity_), c(percent_);
    if (blend_->count() == 0 || blendForGroup_ != n->group) {
        blendForGroup_ = n->group;
        blend_->clear();
        for (auto& m : blendModes()) {
            if (m.mode == Blend::PassThrough && !n->group) continue;
            blend_->addItem(m.name, int(m.mode));
            if (m.endsSection) blend_->insertSeparator(blend_->count());
        }
    }
    blend_->setCurrentIndex(blend_->findData(int(n->blend)));
    opacity_->setValue(qRound(n->opacity * 100));
    percent_->setValue(qRound(n->opacity * 100));
    lock_->setChecked(n->locked);
    clip_->setChecked(n->clip);
    alpha_->setChecked(n->alphaLock);
    alpha_->setEnabled(!n->group && !n->adjust);
    fx_->setEnabled(!n->adjust);
    mask_->setChecked(mask_->property("painting").toBool());
    params_->setVisible(n->adjust != 0);
    if (n->adjust) {
        paramsTitle_->setText(tx(adjust::info(n->adjust).name));
        sliders_->setValues(n->adjust, n->adj);
    }
    int i = 0, count = 0;
    siblingList(board_, n->id, &i, &count);
    clip_->setEnabled(i > 0);
    merge_->setEnabled(n->group || i > 0);
}

void LayersPanel::setMaskEdit(int id) {
    list_->setMaskEdit(id);
    mask_->setProperty("painting", id != 0);
    mask_->setChecked(id != 0);
}

void LayersPanel::addAdjustmentMenu(QMenu* m) {
    for (auto& i : adjust::all())
        if (i.layer) m->addAction(QString::fromUtf8(i.name), this, [this, k = int(i.kind)] { board_->addAdjustment(k); });
}

void LayersPanel::editEffects(int id) {
    const Node* n = board_->node(id);
    if (!n || n->adjust) return;
    if (board_->isLocked(id)) return emit toast(tx("That layer is locked."));
    EffectsDialog d(board_, id, window());
    d.move(mapToGlobal(QPoint(-460, 60)));
    d.exec();
}

void LayersPanel::fillMenu(QMenu* m, int id) {
    const Node* n = board_->node(id);
    if (!n) return;
    const bool group = n->group;
    m->addAction("New layer", this, [this] { board_->addLayer(); });
    m->addAction("New group", this, [this] { board_->addGroup(); });
    m->addAction(group ? "Duplicate group" : "Duplicate layer", this, [this, id] { board_->duplicateNode(id); });
    m->addAction(group ? "Delete group" : "Delete layer", this, [this, id] { board_->removeNode(id); });
    m->addAction("Rename…", this, [this, id] { list_->rename(id); });
    if (group) m->addAction("Ungroup", this, [this, id] { board_->ungroup(id); });
    m->addSeparator();
    auto check = [&](const QString& text, bool on, auto f) {
        QAction* a = m->addAction(text);
        a->setCheckable(true);
        a->setChecked(on);
        connect(a, &QAction::triggered, this, f);
    };
    check("Visible", n->visible, [this, id] {
        Node* x = board_->edit(id);
        x->visible = !x->visible;
        board_->commit("Layer visibility");
    });
    check("Locked", n->locked, [this, id] {
        Node* x = board_->edit(id);
        x->locked = !x->locked;
        board_->commit("Lock layer");
    });
    check("Clipping mask", n->clip, [this, id] {
        Node* x = board_->edit(id);
        x->clip = !x->clip;
        board_->commit("Clipping mask");
    });
    if (!group && !n->adjust)
        check("Lock transparency", n->alphaLock, [this, id] {
            Node* x = board_->edit(id);
            x->alphaLock = !x->alphaLock;
            board_->commit("Lock transparency");
        });
    m->addSeparator();
    if (!n->adjust) m->addAction("Layer effects\u2026", this, [this, id] { editEffects(id); });
    addAdjustmentMenu(m->addMenu("New adjustment layer"));
    QMenu* mm = m->addMenu("Mask");
    if (!n->hasMask) {
        mm->addAction("Add, everything shown", this, [this, id] {
            board_->setActive(id);
            board_->addMask(id, false);
            emit maskEditWanted(id);
        });
        mm->addAction("Add, everything hidden", this, [this, id] {
            board_->setActive(id);
            board_->addMask(id, true);
            emit maskEditWanted(id);
        });
    } else {
        mm->addAction("Paint on it", this, [this, id] {
            board_->setActive(id);
            emit maskEditWanted(id);
        });
        mm->addAction("Invert", this, [this, id] { board_->invertMask(id); });
        mm->addAction(n->maskOn ? "Turn off" : "Turn on", this, [this, id] {
            Node* x = board_->edit(id);
            x->maskOn = !x->maskOn;
            board_->commit(x->maskOn ? "Turn mask on" : "Turn mask off");
        });
        mm->addSeparator();
        if (!group && !n->adjust) mm->addAction("Apply", this, [this, id] { board_->removeMask(id, true); });
        mm->addAction("Delete", this, [this, id] { board_->removeMask(id, false); });
    }
    m->addSeparator();
    m->addAction("Move up", this, [this, id] { board_->shiftNode(id, 1); });
    m->addAction("Move down", this, [this, id] { board_->shiftNode(id, -1); });
    m->addAction("Select everything on it", this, [this, id] { emit selectContents(id); });
    if (!group)
        m->addAction("Clear layer", this, [this, id] {
            if (board_->isLocked(id)) return emit toast("That layer is locked.");
            board_->edit(id)->items.clear();
            board_->commit("Clear layer");
        });
    m->addSeparator();
    m->addAction(group ? "Merge group" : "Merge down", this, [this, id] {
        QString why;
        if (!board_->mergeDown(id, &why) && !why.isEmpty()) emit toast(why);
    });
    m->addAction("Merge visible", this, [this] { board_->mergeVisible(); });
    m->addAction("Flatten", this, [this] { board_->flatten(); });
    m->addSeparator();
    QAction* own = m->addAction("New text boxes get their own layer");
    own->setCheckable(true);
    own->setChecked(Canvas::opt.textOnNewLayer);
    connect(own, &QAction::toggled, this, [](bool on) { Canvas::opt.textOnNewLayer = on; });
}
