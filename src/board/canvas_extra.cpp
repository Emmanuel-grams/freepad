// The canvas, continued: snapping, attaching, groups, aligning, cropping, filling, masks, recognising shapes, fingers.
#include <QAccessible>
#include <QApplication>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QTouchEvent>
#include <cmath>

#include "../access.h"
#include "../i18n.h"
#include "../theme.h"
#include "canvas.h"
#include "modelutil.h"

using theme::t;

// ---------------------------------------------------------------- masks
QImage Canvas::maskPiece(const Node& n, const QRect& r) {
    MaskCache& c = masks_[n.id];
    auto strokes = [&](QPainter& p) {
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        for (auto& it : n.mask) {
            p.save();
            p.setCompositionMode(std::static_pointer_cast<const StrokeItem>(it)->color.lightness() > 128 ? QPainter::CompositionMode_SourceOver : QPainter::CompositionMode_DestinationOut);
            p.setWorldTransform(view(), true);
            it->render(p);
            p.restore();
        }
    };
    if (c.img.size() != physSize() || c.items != n.mask || c.hides != n.maskHides || c.z != z_ || c.off != off_) {
        c.img = QImage(physSize(), QImage::Format_ARGB32_Premultiplied);
        c.img.fill(n.maskHides ? Qt::transparent : Qt::white);
        c.items = n.mask;
        c.hides = n.maskHides;
        c.z = z_;
        c.off = off_;
        QPainter p(&c.img);
        strokes(p);
    }
    QImage m(r.size(), QImage::Format_ARGB32_Premultiplied);
    m.fill(n.maskHides ? Qt::transparent : Qt::white);
    QPainter p(&m);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.drawImage(-r.topLeft(), c.img);
    if (maskEdit_ == n.id && liveLayer_ == n.id && !pts_.isEmpty() && !live_.isNull()) {
        p.setCompositionMode(liveErase_ ? QPainter::CompositionMode_SourceOver : QPainter::CompositionMode_DestinationOut);
        p.setOpacity(liveErase_ ? 1 : liveOpacity_);
        p.drawImage(-r.topLeft(), live_);
    }
    return m;
}

void Canvas::setMaskEdit(int layer) {
    const Node* n = board_->node(layer);
    if (!n || !n->hasMask) layer = 0;
    if (layer == maskEdit_) return;
    maskEdit_ = layer;
    if (layer && tool_ != Tool::Pen && tool_ != Tool::Eraser) setTool(Tool::Pen);
    update();
    emit maskEditChanged();
}

// ---------------------------------------------------------------- snapping
QVector<QRectF> Canvas::snapBoxes(const QVector<int>& without) const {
    QVector<QRectF> out;
    const QRectF seen(toWorld(QPointF(0, 0)), toWorld(QPointF(width(), height())));
    std::function<void(const QVector<Node>&)> go = [&](const QVector<Node>& v) {
        for (auto& n : v) {
            if (!n.visible) continue;
            if (n.group) go(n.children);
            for (auto& it : n.items) {
                if (without.contains(it->id) || it->kind() == Item::Stroke) continue;
                if (it->kind() == Item::Shape && std::static_pointer_cast<const ShapeItem>(it)->isLine()) continue;
                const QRectF b = it->outline().boundingRect();
                if (b.intersects(seen) && out.size() < 400) out << b;
            }
        }
    };
    go(board_->root());
    return out;
}

QPointF Canvas::snapMove(QRectF box, Qt::KeyboardModifiers m) {
    guides_.clear();
    if (m & Qt::ControlModifier || box.isEmpty()) return {};
    const double tol = 6 / zoom();
    QPointF add;
    if (opt.snap) {
        QVector<int> mine;
        for (auto& it : std::as_const(orig_)) mine << it->id;
        double bx = tol, by = tol;
        const auto boxes = snapBoxes(mine);
        const double xs[] = {box.left(), box.center().x(), box.right()}, ys[] = {box.top(), box.center().y(), box.bottom()};
        for (auto& b : boxes) {
            const double tx[] = {b.left(), b.center().x(), b.right()}, ty[] = {b.top(), b.center().y(), b.bottom()};
            for (double x : xs)
                for (double k : tx)
                    if (std::fabs(k - x) < std::fabs(bx)) bx = k - x;
            for (double y : ys)
                for (double k : ty)
                    if (std::fabs(k - y) < std::fabs(by)) by = k - y;
        }
        if (bx != tol) add.setX(bx);
        if (by != tol) add.setY(by);
        // the lines that show what it lines up with
        const QRectF now = box.translated(add);
        for (auto& b : boxes) {
            for (double x : {now.left(), now.center().x(), now.right()})
                for (double k : {b.left(), b.center().x(), b.right()})
                    if (bx != tol && std::fabs(k - x) < .01) guides_ << QLineF(x, qMin(now.top(), b.top()) - 8 / zoom(), x, qMax(now.bottom(), b.bottom()) + 8 / zoom());
            for (double y : {now.top(), now.center().y(), now.bottom()})
                for (double k : {b.top(), b.center().y(), b.bottom()})
                    if (by != tol && std::fabs(k - y) < .01) guides_ << QLineF(qMin(now.left(), b.left()) - 8 / zoom(), y, qMax(now.right(), b.right()) + 8 / zoom(), y);
        }
        // the same gap on both sides
        if (bx == tol) {
            const QRectF* l = nullptr;
            const QRectF* r = nullptr;
            for (auto& b : boxes) {
                if (b.bottom() < box.top() || b.top() > box.bottom()) continue;
                if (b.right() <= box.left() && (!l || b.right() > l->right())) l = &b;
                if (b.left() >= box.right() && (!r || b.left() < r->left())) r = &b;
            }
            if (l && r) {
                const double d = ((r->left() - box.right()) - (box.left() - l->right())) / 2;
                if (std::fabs(d) < tol) {
                    add.setX(d);
                    const double y = box.center().y();
                    guides_ << QLineF(l->right(), y, box.left() + d, y) << QLineF(box.right() + d, y, r->left(), y);
                }
            }
        }
    }
    if (opt.snapGrid) {
        const double g = 24;
        if (!add.x()) add.setX(std::round(box.left() / g) * g - box.left());
        if (!add.y()) add.setY(std::round(box.top() / g) * g - box.top());
    }
    return add;
}

QPointF Canvas::snapPoint(QPointF w, Qt::KeyboardModifiers m) {
    guides_.clear();
    if (m & Qt::ControlModifier) return w;
    QPointF out = w;
    const double tol = 6 / zoom();
    if (opt.snap) {
        double bx = tol, by = tol;
        QVector<int> mine = sel_;
        for (auto& b : snapBoxes(mine)) {
            for (double k : {b.left(), b.center().x(), b.right()})
                if (std::fabs(k - w.x()) < std::fabs(bx)) bx = k - w.x();
            for (double k : {b.top(), b.center().y(), b.bottom()})
                if (std::fabs(k - w.y()) < std::fabs(by)) by = k - w.y();
        }
        const QRectF seen(toWorld(QPointF(0, 0)), toWorld(QPointF(width(), height())));
        if (bx != tol) {
            out.setX(w.x() + bx);
            if (drag_ != NoDrag) guides_ << QLineF(out.x(), seen.top(), out.x(), seen.bottom());
        }
        if (by != tol) {
            out.setY(w.y() + by);
            if (drag_ != NoDrag) guides_ << QLineF(seen.left(), out.y(), seen.right(), out.y());
        }
    }
    if (opt.snapGrid) {
        const double g = 24;
        if (out.x() == w.x()) out.setX(std::round(w.x() / g) * g);
        if (out.y() == w.y()) out.setY(std::round(w.y() / g) * g);
    }
    return out;
}

// ---------------------------------------------------------------- attached lines
int Canvas::attachAt(QPointF w, int except, QPointF* at) const {
    *at = QPointF();
    const auto r = board_->connectable(w, 8 / zoom(), except);
    if (!r) return 0;
    const Item& it = *r.item;
    const QPointF p = it.matrix().inverted().map(w);
    // the middle of a side, if that is meant
    const QPointF sides[] = {{-.5, 0}, {.5, 0}, {0, -.5}, {0, .5}};
    for (auto& s : sides) {
        const QPointF d = p - QPointF(s.x() * it.w, s.y() * it.h);
        if (std::hypot(d.x(), d.y()) * zoom() < 12) {
            *at = s;
            break;
        }
    }
    return it.id;
}

void Canvas::dragBend(QPointF w) {
    if (orig_.isEmpty()) return;
    auto s = std::static_pointer_cast<ShapeItem>(orig_[0]->clone());
    const QPointF a = s->worldA(), b = s->worldB();
    const QPointF d = w - (a + b) / 2;
    if (s->route == ShapeItem::Curve) {
        s->bent = true;
        s->bend = d;
        const QPointF ab = b - a;
        const double len = std::hypot(ab.x(), ab.y());
        if (len > 1) {  // nearly straight is straight
            const double off = std::fabs(ab.x() * d.y() - ab.y() * d.x()) / len;
            if (off * zoom() < 5 && std::hypot(d.x(), d.y()) * zoom() < len * zoom() / 3) s->bend = QPointF();
        }
    } else {
        s->bend = d;
    }
    s->setEnds(a, b);
    board_->replace(s);
    board_->touch();
}

void Canvas::applyHeads(int a, int b) {
    if (a != -2) opt.headA = a;
    if (b != -2) opt.headB = b;
    bool any = false;
    for (auto& it : selectedItems())
        if (it->kind() == Item::Shape) {
            auto s = std::static_pointer_cast<ShapeItem>(it->clone());
            if (!s->isLine()) continue;
            if (a != -2) s->headA = a;
            if (b != -2) s->headB = b;
            board_->replace(s);
            any = true;
        }
    if (any) board_->commit("Arrowheads", "heads");
}

void Canvas::applyRoute(int r) {
    opt.route = r;
    bool any = false;
    for (auto& it : selectedItems())
        if (it->kind() == Item::Shape) {
            auto s = std::static_pointer_cast<ShapeItem>(it->clone());
            if (!s->isLine()) continue;
            const QPointF a = s->worldA(), b = s->worldB();
            s->route = r;
            s->bent = false;
            s->bend = QPointF();
            s->setEnds(a, b);
            board_->replace(s);
            any = true;
        }
    if (any) board_->commit("Line");
}

void Canvas::applyGradient(int kind, const QColor& second, double angle) {
    opt.grad = kind;
    opt.fill2 = second;
    opt.gradAngle = angle;
    bool any = false;
    for (auto& it : selectedItems())
        if (it->kind() == Item::Shape) {
            auto s = std::static_pointer_cast<ShapeItem>(it->clone());
            if (s->isLine()) continue;
            s->grad = kind;
            s->fill2 = second;
            s->gradAngle = angle;
            if (kind && s->fill.alpha() == 0) s->fill = opt.fill.alpha() ? opt.fill : s->stroke;
            board_->replace(s);
            any = true;
        }
    if (any) board_->commit("Gradient", "gradient");
}

// ---------------------------------------------------------------- groups and arranging
QVector<int> Canvas::withGroups(const QVector<int>& ids) const {
    QVector<int> out;
    for (int id : ids)
        for (int k : board_->groupOf(id))
            if (!out.contains(k)) out << k;
    return out;
}

void Canvas::groupSelection() {
    if (sel_.size() < 2) return emit toast(tx("Select two or more objects to group them."));
    const int g = Item::newId();
    edited([&](Item& i) { i.group = g; });
    board_->commit("Group");
}

bool Canvas::canUngroup() const {
    for (auto& it : selectedItems())
        if (it->group) return true;
    return false;
}

void Canvas::ungroupSelection() {
    if (!canUngroup()) return;
    edited([](Item& i) { i.group = 0; });
    board_->commit("Ungroup");
}

void Canvas::flipSelection(bool h) {
    const Frame f = frame();
    if (!f.valid) return;
    edited([&](Item& i) {
        if (i.kind() != Item::Text && i.kind() != Item::Frame) i.flip(h);
        else i.rot = -i.rot;  // words stay readable
        if (h) i.c.setX(2 * f.c.x() - i.c.x());
        else i.c.setY(2 * f.c.y() - i.c.y());
    });
    board_->commit("Flip");
}

void Canvas::alignSelection(int how) {
    // groups move as one
    struct Unit {
        QVector<int> ids;
        QRectF box;
    };
    QVector<Unit> units;
    QHash<int, int> byGroup;
    QRectF all;
    for (auto& it : selectedItems()) {
        int k = it->group ? byGroup.value(it->group, -1) : -1;
        if (k < 0) {
            k = int(units.size());
            units.append(Unit());
            if (it->group) byGroup.insert(it->group, k);
        }
        units[k].ids << it->id;
        units[k].box |= it->outline().boundingRect().adjusted(-.001, -.001, .001, .001);
        all |= units[k].box;
    }
    if (units.size() < 2) return emit toast(tx("Select two or more objects to line them up."));
    for (auto& u : units) {
        QPointF d;
        switch (how) {
        case 0: d.setX(all.left() - u.box.left()); break;
        case 1: d.setX(all.center().x() - u.box.center().x()); break;
        case 2: d.setX(all.right() - u.box.right()); break;
        case 3: d.setY(all.top() - u.box.top()); break;
        case 4: d.setY(all.center().y() - u.box.center().y()); break;
        case 5: d.setY(all.bottom() - u.box.bottom()); break;
        default: break;
        }
        for (int id : u.ids) {
            auto c = board_->find(id).item->clone();
            c->c += d;
            board_->replace(c);
        }
    }
    board_->commit("Align objects");
}

void Canvas::distributeSelection(bool h) {
    struct Unit {
        QVector<int> ids;
        QRectF box;
    };
    QVector<Unit> units;
    QHash<int, int> byGroup;
    for (auto& it : selectedItems()) {
        int k = it->group ? byGroup.value(it->group, -1) : -1;
        if (k < 0) {
            k = int(units.size());
            units.append(Unit());
            if (it->group) byGroup.insert(it->group, k);
        }
        units[k].ids << it->id;
        units[k].box |= it->outline().boundingRect().adjusted(-.001, -.001, .001, .001);
    }
    if (units.size() < 3) return emit toast(tx("Select three or more objects to space them evenly."));
    std::sort(units.begin(), units.end(), [h](const Unit& a, const Unit& b) { return h ? a.box.center().x() < b.box.center().x() : a.box.center().y() < b.box.center().y(); });
    double used = 0;
    for (auto& u : units) used += h ? u.box.width() : u.box.height();
    const double from = h ? units.first().box.left() : units.first().box.top(), to = h ? units.last().box.right() : units.last().box.bottom();
    const double gap = (to - from - used) / (units.size() - 1);
    double at = from;
    for (auto& u : units) {
        const double d = at - (h ? u.box.left() : u.box.top());
        for (int id : u.ids) {
            auto c = board_->find(id).item->clone();
            c->c += h ? QPointF(d, 0) : QPointF(0, d);
            board_->replace(c);
        }
        at += (h ? u.box.width() : u.box.height()) + gap;
    }
    board_->commit("Distribute");
}

void Canvas::showItem(int id) {
    const auto r = board_->find(id);
    if (!r) return;
    if (tool_ != Tool::Select) setTool(Tool::Select);
    select({id});
    const QRectF b = r.item->bounds();
    const double z = qBound(.2, qMin(zoom(), qMin(width() * .7 / b.width(), height() * .7 / b.height())), 4.0);
    setView(qMax(z, qMin(zoom(), .6)), b.center(), true);
    pulse(b);
}

void Canvas::insertItems(QVector<ItemPtr> items, const QString& label) {
    QString why;
    const int layer = board_->drawTarget(&why);
    if (!layer) return emit toast(why);
    QVector<int> ids;
    for (auto& i : items) {
        board_->addItem(layer, i);
        ids << i->id;
    }
    board_->commit(label);
    if (tool_ != Tool::Select) setTool(Tool::Select);
    select(ids);
    QRectF b;
    for (auto& i : items) b |= i->bounds();
    const double z = qMin(1.0, qMin(width() * .8 / qMax(1.0, b.width()), height() * .72 / qMax(1.0, b.height())));
    if (z < zoom()) setView(z, b.center(), true);
    pulse(b);
}

void Canvas::fillArrangeMenu(QMenu* m) {
    const bool two = sel_.size() > 1;
    m->addAction("Bring to front", this, [this] { reorder(2); });
    m->addAction("Bring forward", this, [this] { reorder(1); });
    m->addAction("Send backward", this, [this] { reorder(-1); });
    m->addAction("Send to back", this, [this] { reorder(-2); });
    m->addSeparator();
    const std::pair<const char*, const char*> align[] = {{"align_l", "Align left edges"}, {"align_hc", "Align centres"}, {"align_r", "Align right edges"},
                                                         {"align_t", "Align tops"}, {"align_vc", "Align middles"}, {"align_b", "Align bottoms"}};
    for (int i = 0; i < 6; ++i) {
        m->addAction(theme::icon(align[i].first), align[i].second, this, [this, i] { alignSelection(i); })->setEnabled(two);
        if (i == 2 || i == 5) m->addSeparator();
    }
    m->addAction(theme::icon("dist_h"), "Space evenly across", this, [this] { distributeSelection(true); })->setEnabled(sel_.size() > 2);
    m->addAction(theme::icon("dist_v"), "Space evenly down", this, [this] { distributeSelection(false); })->setEnabled(sel_.size() > 2);
    m->addSeparator();
    m->addAction(theme::icon("group"), "Group", this, &Canvas::groupSelection)->setEnabled(two);
    m->addAction("Ungroup", this, &Canvas::ungroupSelection)->setEnabled(canUngroup());
    m->addSeparator();
    m->addAction(theme::icon("flip_h"), "Flip left to right", this, [this] { flipSelection(true); });
    m->addAction(theme::icon("flip_v"), "Flip upside down", this, [this] { flipSelection(false); });
}

void Canvas::fillFilterMenu(QMenu* m) {
    for (auto& i : adjust::all()) {
        if (i.kind == adjust::None) continue;
        m->addAction(QString::fromUtf8(i.name) + (i.params.isEmpty() ? "" : "\u2026"), this, [this, k = int(i.kind)] { emit filterWanted(k); });
        if (i.kind == adjust::Threshold) m->addSeparator();
    }
}

// ---------------------------------------------------------------- pictures
bool Canvas::canFilter() const {
    for (auto& it : selectedItems())
        if (it->kind() == Item::Image) return true;
    return false;
}

void Canvas::filterSelection(int kind, const adjust::Values& v, bool finish) {
    if (filterOrig_.isEmpty())
        for (auto& it : selectedItems())
            if (it->kind() == Item::Image) filterOrig_ << it;
    for (auto& it : std::as_const(filterOrig_)) {
        auto c = std::static_pointer_cast<ImageItem>(it->clone());
        const double scale = it->w > 0 ? c->img.width() * c->crop.width() / it->w : 1;
        // a smaller picture is enough to look at
        if (!finish && qMax(c->img.width(), c->img.height()) > 1400) {
            const double k = 1400.0 / qMax(c->img.width(), c->img.height());
            c->img = adjust::filter(c->img.scaled((QSizeF(c->img.size()) * k).toSize(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation), kind, v, scale * k);
        } else {
            c->img = adjust::filter(c->img, kind, v, scale);
        }
        board_->replace(c);
    }
    if (finish) {
        filterOrig_.clear();
        board_->commit("Filter");
    } else {
        board_->touch();
    }
}

void Canvas::cancelFilter() {
    for (auto& it : std::as_const(filterOrig_)) board_->replace(it);
    filterOrig_.clear();
    board_->touch();
}

void Canvas::startCrop(int id) {
    const auto r = board_->find(id);
    if (!r || r.item->kind() != Item::Image) return;
    if (tool_ != Tool::Select) setTool(Tool::Select);
    select({id});
    cropId_ = id;
    cropStart_ = r.item;
    update();
    emit cropChanged();
}

void Canvas::finishCrop(bool keep) {
    if (!cropId_) return;
    const auto r = board_->find(cropId_);
    if (r && !keep) {
        board_->replace(cropStart_);
        board_->touch();
    } else if (r && r.item != cropStart_) {
        board_->commit("Crop");
    }
    cropId_ = 0;
    cropStart_.reset();
    update();
    emit cropChanged();
}

QRectF Canvas::cropFull() const {  // the whole picture, in the item's coordinates
    const auto r = board_->find(cropId_);
    if (!r) return {};
    const auto im = std::static_pointer_cast<const ImageItem>(r.item);
    const double fw = im->w / im->crop.width(), fh = im->h / im->crop.height();
    return QRectF(-im->w / 2 - im->crop.x() * fw, -im->h / 2 - im->crop.y() * fh, fw, fh);
}

int Canvas::cropHandleAt(QPointF p) const {
    const auto r = board_->find(cropId_);
    if (!r) return -1;
    static const int hx[] = {-1, 0, 1, 1, 1, 0, -1, -1}, hy[] = {-1, -1, -1, 0, 1, 1, 1, 0};
    for (int h : {0, 2, 4, 6, 1, 3, 5, 7}) {
        const QPointF q = toWidget(r.item->matrix().map(QPointF(hx[h] * r.item->w / 2, hy[h] * r.item->h / 2))) - p;
        if (std::hypot(q.x(), q.y()) < 12) return h;
    }
    return r.item->localRect().contains(r.item->matrix().inverted().map(toWorld(p))) ? 8 : -1;  // 8: shift the picture behind
}

void Canvas::dragCrop(QPointF w, Qt::KeyboardModifiers m) {
    if (orig_.isEmpty()) return;
    const auto was = std::static_pointer_cast<const ImageItem>(orig_[0]);
    const double fw = was->w / was->crop.width(), fh = was->h / was->crop.height();
    const QRectF full(-was->w / 2 - was->crop.x() * fw, -was->h / 2 - was->crop.y() * fh, fw, fh);
    const QPointF p = was->matrix().inverted().map(w), p0 = was->matrix().inverted().map(pressWorld_);
    QRectF r = was->localRect();
    if (handle_ == 8) {
        const QPointF d = p - p0;
        QRectF f2 = full.translated(d);
        f2.moveLeft(qBound(r.right() - fw, f2.left(), r.left()));
        f2.moveTop(qBound(r.bottom() - fh, f2.top(), r.top()));
        auto c = std::static_pointer_cast<ImageItem>(was->clone());
        c->crop = QRectF((r.left() - f2.left()) / fw, (r.top() - f2.top()) / fh, was->crop.width(), was->crop.height());
        board_->replace(c);
        return board_->touch();
    }
    static const int hx[] = {-1, 0, 1, 1, 1, 0, -1, -1}, hy[] = {-1, -1, -1, 0, 1, 1, 1, 0};
    const double least = 8 / zoom();
    if (hx[handle_] < 0) r.setLeft(qBound(full.left(), p.x(), r.right() - least));
    if (hx[handle_] > 0) r.setRight(qBound(r.left() + least, p.x(), full.right()));
    if (hy[handle_] < 0) r.setTop(qBound(full.top(), p.y(), r.bottom() - least));
    if (hy[handle_] > 0) r.setBottom(qBound(r.top() + least, p.y(), full.bottom()));
    if (m & Qt::ShiftModifier && hx[handle_] && hy[handle_]) {  // keeps its proportions
        const double k = was->w / was->h;
        const double nw = qMin(r.width(), r.height() * k), nh = nw / k;
        if (hx[handle_] < 0) r.setLeft(r.right() - nw);
        else r.setRight(r.left() + nw);
        if (hy[handle_] < 0) r.setTop(r.bottom() - nh);
        else r.setBottom(r.top() + nh);
    }
    auto c = std::static_pointer_cast<ImageItem>(was->clone());
    c->crop = QRectF((r.left() - full.left()) / fw, (r.top() - full.top()) / fh, r.width() / fw, r.height() / fh);
    c->c = was->matrix().map(r.center());
    c->w = r.width();
    c->h = r.height();
    board_->replace(c);
    board_->touch();
}

// ---------------------------------------------------------------- filling
void Canvas::fillAt(QPointF w) {
    QString why;
    // shapes are filled as they are
    const auto r = board_->connectable(w, 0, 0);
    if (r && r.item->kind() != Item::Image && !board_->isLocked(r.layer)) {
        auto c = r.item->clone();
        if (c->kind() == Item::Shape) {
            auto s = std::static_pointer_cast<ShapeItem>(c);
            if (s->shapePath().contains(s->matrix().inverted().map(w))) {
                s->fill = opt.color;
                s->grad = opt.grad;
                s->fill2 = opt.fill2;
                s->gradAngle = opt.gradAngle;
                board_->replace(s);
                return board_->commit("Fill");
            }
        } else if (c->kind() == Item::Text) {
            auto x = std::static_pointer_cast<TextItem>(c);
            const QPointF tl = x->topLeft();
            x->fill = opt.color;
            x->layout();
            x->setTopLeft(tl);
            board_->replace(x);
            return board_->commit("Fill");
        }
    }
    const int layer = board_->drawTarget(&why);
    if (!layer) return emit toast(why);
    // anything else: spread out from here to where the picture changes
    if (comp_.isNull() || stale_) return;
    const QPoint p = (toWidget(w) * devicePixelRatioF()).toPoint();
    if (!comp_.rect().contains(p)) return;
    const QImage src = comp_.convertToFormat(QImage::Format_RGB32);
    const int W = src.width(), H = src.height();
    const QRgb want = src.pixel(p);
    auto close = [&](QRgb c) {
        return qAbs(qRed(c) - qRed(want)) + qAbs(qGreen(c) - qGreen(want)) + qAbs(qBlue(c) - qBlue(want)) <= opt.fillTolerance * 3 / 2;
    };
    QVector<uchar> in(qsizetype(W) * H, 0);
    QVector<QPoint> todo{p};
    bool leaks = false;
    QRect box(p, QSize(1, 1));
    while (!todo.isEmpty()) {  // span by span
        const QPoint q = todo.takeLast();
        const auto* l = reinterpret_cast<const QRgb*>(src.constScanLine(q.y()));
        uchar* row = in.data() + qsizetype(q.y()) * W;
        if (row[q.x()] || !close(l[q.x()])) continue;
        int a = q.x(), b = q.x();
        while (a > 0 && !row[a - 1] && close(l[a - 1])) --a;
        while (b < W - 1 && !row[b + 1] && close(l[b + 1])) ++b;
        if (a == 0 || b == W - 1 || q.y() == 0 || q.y() == H - 1) leaks = true;
        for (int x = a; x <= b; ++x) row[x] = 1;
        box |= QRect(a, q.y(), b - a + 1, 1);
        for (int dy : {-1, 1}) {
            const int y = q.y() + dy;
            if (y < 0 || y >= H) continue;
            const auto* l2 = reinterpret_cast<const QRgb*>(src.constScanLine(y));
            const uchar* r2 = in.constData() + qsizetype(y) * W;
            bool run = false;
            for (int x = a; x <= b; ++x) {
                const bool ok = !r2[x] && close(l2[x]);
                if (ok && !run) todo << QPoint(x, y);
                run = ok;
            }
        }
    }
    if (leaks) return emit toast(tx("That area isn't closed, so it would fill everything. Close the gap, or zoom out until all of it is in view."));
    // a little under its border, so that no seam shows
    box = box.adjusted(-2, -2, 2, 2) & src.rect();
    QImage img(box.size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    for (int y = box.top(); y <= box.bottom(); ++y) {
        auto* o = reinterpret_cast<QRgb*>(img.scanLine(y - box.top()));
        for (int x = box.left(); x <= box.right(); ++x) {
            bool on = false;
            for (int dy = -2; dy <= 2 && !on; ++dy)
                for (int dx = -2; dx <= 2 && !on; ++dx) {
                    const int X = x + dx, Y = y + dy;
                    if (dx * dx + dy * dy <= 4 && X >= 0 && Y >= 0 && X < W && Y < H) on = in[qsizetype(Y) * W + X];
                }
            if (on) o[x - box.left()] = qPremultiply(opt.color.rgba());
        }
    }
    auto it = std::make_shared<ImageItem>();
    it->img = img;
    const double d = devicePixelRatioF();
    const QPointF tl = toWorld(QPointF(box.topLeft()) / d), br = toWorld(QPointF(box.right() + 1, box.bottom() + 1) / d);
    it->c = (tl + br) / 2;
    it->w = br.x() - tl.x();
    it->h = br.y() - tl.y();
    board_->addItem(layer, it);
    board_->reorder({it->id}, -2);  // under the lines
    board_->commit("Fill");
}

// ---------------------------------------------------------------- shapes drawn by hand
namespace {
QPolygonF simplified(const QPolygonF& p, double eps) {  // Douglas and Peucker
    if (p.size() < 3) return p;
    double worst = 0;
    int at = 0;
    for (int i = 1; i + 1 < p.size(); ++i) {
        const double d = segDist(p[i], p.first(), p.last());
        if (d > worst) {
            worst = d;
            at = i;
        }
    }
    if (worst <= eps) return {p.first(), p.last()};
    QPolygonF a = simplified(p.mid(0, at + 1), eps);
    a.removeLast();
    return a + simplified(p.mid(at), eps);
}
}  // namespace

std::shared_ptr<Item> Canvas::recognise(const QPolygonF& pts, double k) {
    if (pts.size() < 4) return nullptr;
    const QRectF b = pts.boundingRect();
    const double diag = std::hypot(b.width(), b.height());
    if (diag < 14) return nullptr;
    double len = 0;
    for (int i = 1; i < pts.size(); ++i) len += QLineF(pts[i - 1], pts[i]).length();
    const double gap = QLineF(pts.first(), pts.last()).length();
    auto shape = [&](ShapeItem::Type type) {
        auto s = std::make_shared<ShapeItem>();
        s->type = type;
        s->c = b.center();
        s->w = b.width();
        s->h = b.height();
        // nearly round is round, nearly square is square
        if (type != ShapeItem::Triangle && qAbs(b.width() - b.height()) < .12 * qMax(b.width(), b.height())) s->w = s->h = (b.width() + b.height()) / 2;
        return s;
    };
    if (gap > .22 * len) {
        if (gap / len < 1 - .06 * k) return nullptr;
        auto s = std::make_shared<ShapeItem>();
        s->type = ShapeItem::Line;
        QPointF a = pts.first(), z = pts.last();
        // nearly level is level
        if (qAbs(a.y() - z.y()) < .06 * gap) z.setY(a.y());
        else if (qAbs(a.x() - z.x()) < .06 * gap) z.setX(a.x());
        s->setEnds(a, z);
        return s;
    }
    if (b.width() < 10 || b.height() < 10) return nullptr;
    // how round is it?
    double dev = 0, worst = 0;
    for (auto& p : pts) {
        const double r = std::hypot((p.x() - b.center().x()) / (b.width() / 2), (p.y() - b.center().y()) / (b.height() / 2));
        dev += std::fabs(r - 1);
        worst = qMax(worst, std::fabs(r - 1));
    }
    dev /= pts.size();
    // corners: start at the point farthest from the middle, so that none is cut in two
    int start = 0;
    double far = 0;
    for (int i = 0; i < pts.size(); ++i) {
        const double d = QLineF(pts[i], b.center()).length();
        if (d > far) {
            far = d;
            start = i;
        }
    }
    QPolygonF loop = pts.mid(start) + pts.mid(0, start);
    loop << loop.first();
    QPolygonF c = simplified(loop, .075 * diag);
    if (c.size() > 1) c.removeLast();
    // corners next to each other are one
    for (int i = 0; i < c.size() && c.size() > 2;) {
        if (QLineF(c[i], c[(i + 1) % c.size()]).length() < .16 * diag) c.removeAt((i + 1) % c.size());
        else ++i;
    }
    if (dev < .085 * k && worst < .3) return shape(ShapeItem::Ellipse);
    if (c.size() == 3) {
        auto s = shape(ShapeItem::Triangle);
        // which way up
        int top = 0;
        for (auto& p : c) top += p.y() < b.center().y();
        s->flipY = top >= 2;
        return s;
    }
    if (c.size() == 4) {
        int upright = 0;
        for (int i = 0; i < 4; ++i) {
            const double ang = std::fmod(std::fabs(QLineF(c[i], c[(i + 1) % 4]).angle()), 90);
            upright += ang < 18 || ang > 72;
        }
        if (upright >= 3) return shape(ShapeItem::Rect);
        int mid = 0;  // corners at the middles of the box's sides
        for (auto& p : c) mid += qAbs(p.x() - b.center().x()) < .2 * b.width() || qAbs(p.y() - b.center().y()) < .2 * b.height();
        if (mid == 4) return shape(ShapeItem::Diamond);
        return nullptr;
    }
    if (dev < .13 * k && worst < .36) return shape(ShapeItem::Ellipse);
    return nullptr;
}

void Canvas::recogniseNow() {  // held still at the end of a stroke
    if (drag_ != Draw || maskEdit_ || tool_ != Tool::Pen || pts_.size() < 8) return;
    auto neat = recognise(pts_, 1.5);
    if (!neat) return;
    auto s = std::static_pointer_cast<ShapeItem>(neat);
    s->stroke = liveColor_;
    s->width = liveWidth_;
    s->opacity = liveOpacity_;
    const int layer = liveLayer_;
    pts_.clear();
    prs_.clear();
    liveLayer_ = 0;
    live_ = {};
    drag_ = NoDrag;
    board_->addItem(layer, s);
    board_->commit("Shape");
    updateCursor();
}

// ---------------------------------------------------------------- what is drawn above the board
void Canvas::paintOverlays(QPainter& p) {
    const QColor acc = t().accent;
    if (pulse_.running() && pulse_.now() > 0) {
        const double k = pulse_.now(), out = 4 + 14 * k;
        QColor c = acc;
        c.setAlphaF(float(.75 * (1 - k)));
        p.setPen(QPen(c, 2.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(toWidget(pulseAt_.topLeft()), toWidget(pulseAt_.bottomRight())).adjusted(-out, -out, out, out), 8, 8);
    }
    if (!guides_.isEmpty()) {
        p.setPen(QPen(QColor("#ff4d8d"), 1));
        for (auto& g : std::as_const(guides_)) p.drawLine(QLineF(toWidget(g.p1()), toWidget(g.p2())));
    }
    // where a line would be attached
    int target = attachTo_;
    if (!target && tool_ == Tool::Shape && (opt.shape == ShapeItem::Line || opt.shape == ShapeItem::Arrow) && opt.attach && hoverIn_ && drag_ == NoDrag) {
        QPointF at;
        target = attachAt(toWorld(hover_), 0, &at);
    }
    if (target)
        if (const auto r = board_->find(target)) {
            QPolygonF o;
            for (auto& q : r.item->outline()) o << toWidget(q);
            QColor soft = acc;
            soft.setAlpha(200);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(soft, 2));
            p.drawPolygon(o);
            p.setBrush(QColor("#f4f4f6"));
            p.setPen(QPen(acc, 1.2));
            for (auto& s : {QPointF(-.5, 0), QPointF(.5, 0), QPointF(0, -.5), QPointF(0, .5)}) p.drawEllipse(toWidget(r.item->matrix().map(QPointF(s.x() * r.item->w, s.y() * r.item->h))), 3.6, 3.6);
        }
    if (lasso_.size() > 1) {
        QPolygonF l;
        for (auto& q : std::as_const(lasso_)) l << toWidget(q);
        QColor soft = acc;
        soft.setAlpha(26);
        p.setBrush(soft);
        p.setPen(QPen(acc, 1.2, Qt::DashLine));
        p.drawPolygon(l);
    }
    if (cropId_) {
        const auto r = board_->find(cropId_);
        if (r) {
            const auto im = std::static_pointer_cast<const ImageItem>(r.item);
            const QRectF full = cropFull();
            p.save();
            // the part that is cut away, faintly
            QPolygonF in;
            for (auto& q : im->outline()) in << toWidget(q);
            QPainterPath out;
            out.addRect(rect());
            QPainterPath hole;
            hole.addPolygon(in);
            hole.closeSubpath();
            p.setClipPath(out.subtracted(hole));
            p.setOpacity(.35);
            QTransform m = im->matrix();
            p.setWorldTransform(m * QTransform::fromScale(zoom(), zoom()) * QTransform::fromTranslate(off_.x() / devicePixelRatioF(), off_.y() / devicePixelRatioF()), true);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(full, im->img);
            p.restore();
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(acc, 1.4));
            p.drawPolygon(in);
            QColor thin = acc;
            thin.setAlpha(110);
            p.setPen(QPen(thin, 1));
            for (double k : {1 / 3.0, 2 / 3.0}) {
                p.drawLine(in[0] + (in[1] - in[0]) * k, in[3] + (in[2] - in[3]) * k);
                p.drawLine(in[0] + (in[3] - in[0]) * k, in[1] + (in[2] - in[1]) * k);
            }
            p.setPen(QPen(acc, 4, Qt::SolidLine, Qt::FlatCap));
            for (int i = 0; i < 4; ++i) {
                const QPointF a = in[(i + 3) % 4] - in[i], b = in[(i + 1) % 4] - in[i];
                const double la = std::hypot(a.x(), a.y()), lb = std::hypot(b.x(), b.y());
                if (la < 1 || lb < 1) continue;
                p.drawLine(in[i], in[i] + a / la * qMin(16.0, la / 2));
                p.drawLine(in[i], in[i] + b / lb * qMin(16.0, lb / 2));
            }
        }
    }
    if (!laser_.isEmpty()) {
        const qint64 now = laserClock_.elapsed();
        for (int i = 0; i < laser_.size(); ++i) {
            const double k = qBound(0.0, 1 - (now - laser_[i].ms) / 900.0, 1.0);
            const QPointF a = toWidget(laser_[i].at);
            if (i && !laser_[i].start) {
                const QPointF b = toWidget(laser_[i - 1].at);
                p.setPen(QPen(QColor(255, 60, 60, int(70 * k)), 12 * k + 2, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(b, a);
                p.setPen(QPen(QColor(255, 90, 90, int(255 * k)), 4 * k + 1, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(b, a);
            }
        }
    }
    if (tool_ == Tool::Laser && hoverIn_) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 60, 60, 70));
        p.drawEllipse(hover_, 9, 9);
        p.setBrush(QColor(255, 80, 80));
        p.drawEllipse(hover_, 4, 4);
    }
    if (maskEdit_) {
        const Node* n = board_->node(maskEdit_);
        const QString s = tx("Painting the mask of “%1”: the pen hides, the eraser shows").arg(n ? n->name : QString());
        QFont f = theme::font(theme::Type::Strong);
        p.setFont(f);
        const int w = p.fontMetrics().horizontalAdvance(s) + 28;
        const QRectF r((width() - w) / 2.0, height() - 92, w, 28);
        p.setPen(Qt::NoPen);
        p.setBrush(acc);
        p.drawRoundedRect(r, 14, 14);
        p.setPen(t().onAccent);
        p.drawText(r, Qt::AlignCenter, s);
    }
}

// ---------------------------------------------------------------- with the keyboard
// Tab goes from object to object, and on to the next control after the last one
bool Canvas::focusNextPrevChild(bool next) {
    if (edit_.id) return false;
    QVector<int> all;
    board_->walk(board_->root(), [&](const Node& n) {
        if (board_->isShown(n.id) && !board_->isLocked(n.id))
            for (auto& i : n.items) all << i->id;
    });
    // in reading order
    std::sort(all.begin(), all.end(), [this](int a, int b) {
        const QRectF x = board_->find(a).item->bounds(), y = board_->find(b).item->bounds();
        return qAbs(x.top() - y.top()) > qMin(x.height(), y.height()) / 2 ? x.top() < y.top() : x.left() < y.left();
    });
    const int now = sel_.isEmpty() ? -1 : int(all.indexOf(next ? sel_.last() : sel_.first()));
    const int to = now < 0 ? (next ? 0 : int(all.size()) - 1) : now + (next ? 1 : -1);
    if (to < 0 || to >= all.size() || (tool_ != Tool::Select && sel_.isEmpty())) {
        if (!sel_.isEmpty()) select({});
        return QWidget::focusNextPrevChild(next);
    }
    select({all[to]});
    const QRectF b = board_->find(all[to]).item->bounds();
    if (!QRectF(rect()).contains(QRectF(toWidget(b.topLeft()), toWidget(b.bottomRight())))) setView(zoom(), b.center(), true);
    if (auto* i = QAccessible::queryAccessibleInterface(this))
        if (auto* c = i->focusChild()) access::announce(c->text(QAccessible::Name), this);
    return true;
}

// ---------------------------------------------------------------- fingers
bool Canvas::touchEvent(QTouchEvent* e) {
    const auto pts = e->points();
    if (e->type() == QEvent::TouchCancel) {
        cancelDrag();
        touchDraw_ = false;
        return true;
    }
    int down = 0;
    for (auto& p : pts) down += p.state() != QEventPoint::Released;
    if (pts.size() >= 2) {
        if (drag_ != TouchPinch) {  // a second finger: not drawing after all
            if (drag_ != NoDrag) cancelDrag();
            touchDraw_ = false;
            drag_ = TouchPinch;
            pinchDist_ = 0;
        }
        const QPointF a = pts[0].position(), b = pts[1].position(), mid = (a + b) / 2;
        const double dist = std::hypot((a - b).x(), (a - b).y());
        if (pinchDist_ > 0 && dist > 4) {
            const QPointF at = toWorld(pinchMid_);
            const double z = qBound(.05, zoom() * dist / pinchDist_, 32.0) * devicePixelRatioF();
            moveView(z, mid * devicePixelRatioF() - at * z);
        }
        pinchDist_ = dist;
        pinchMid_ = mid;
    } else if (pts.size() == 1 && drag_ != TouchPinch) {
        const QPointF at = pts[0].position();
        if (e->type() == QEvent::TouchBegin) {
            touchDraw_ = true;
            // with a pen at hand, fingers move the board
            if (penSeen_ && (tool_ == Tool::Pen || tool_ == Tool::Highlighter || tool_ == Tool::Eraser)) {
                drag_ = Pan;
                last_ = press_ = hover_ = at;
            } else this->down(at, 1, Qt::LeftButton, e->modifiers(), false);
        } else if (touchDraw_ && e->type() == QEvent::TouchUpdate) move(at, 1, e->modifiers());
    }
    if (e->type() == QEvent::TouchEnd) {
        if (drag_ == TouchPinch) drag_ = NoDrag;
        else if (touchDraw_) up(pts.isEmpty() ? hover_ : pts[0].position());
        touchDraw_ = false;
        hoverIn_ = false;
        updateCursor();
        update();
    }
    Q_UNUSED(down);
    e->accept();
    return true;
}
