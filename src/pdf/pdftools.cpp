// What is done on the pages: choosing, drawing, writing, filling in.
#include "pdfview.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextDocument>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <cmath>

#include "../i18n.h"
#include "../theme.h"

using theme::t;

namespace pdf {
namespace {
QVector<Mark> clipboard;  // what was copied here last
const char* MIME = "application/x-freepad-pdf";

const QHash<int, Mark::Kind>& kindOf() {
    static const QHash<int, Mark::Kind> k = {{int(Tool::Highlight), Mark::Highlight}, {int(Tool::Underline), Mark::Underline}, {int(Tool::Strike), Mark::Strike}, {int(Tool::Squiggly), Mark::Squiggly},
                                             {int(Tool::Pen), Mark::Ink}, {int(Tool::Marker), Mark::Marker}, {int(Tool::Text), Mark::Text}, {int(Tool::Note), Mark::Note}, {int(Tool::Rect), Mark::Rect},
                                             {int(Tool::Oval), Mark::Oval}, {int(Tool::Line), Mark::Line}, {int(Tool::Arrow), Mark::Arrow}, {int(Tool::Cover), Mark::Cover}, {int(Tool::Black), Mark::Black}, {int(Tool::Link), Mark::Link}};
    return k;
}
bool marksText(Tool t) { return t == Tool::Highlight || t == Tool::Underline || t == Tool::Strike || t == Tool::Squiggly; }
constexpr double PT = 96. / 72;
}  // namespace

// ---------------------------------------------------------------- marks
const Mark* View::mark(quint64 id, int* page) const {
    for (int i = 0; i < state_.pages.size(); ++i)
        for (const Mark& m : state_.pages[i].marks)
            if (m.id == id) {
                if (page) *page = i;
                return &m;
            }
    return nullptr;
}

Mark* View::markRef(quint64 id, int* page) {
    int i = -1;
    if (!mark(id, &i)) return nullptr;
    if (page) *page = i;
    for (Mark& m : state_.pages[i].marks)
        if (m.id == id) return &m;
    return nullptr;
}

quint64 View::markAt(int page, QPointF at, bool onText) {
    if (page < 0) return 0;
    const double reach = 5 / (zoom_ * PT);
    const auto& marks = state_.pages[page].marks;
    for (int i = int(marks.size()) - 1; i >= 0; --i) {
        if (marks[i].onText() && !onText) continue;
        if (touches(marks[i], at, marks[i].onText() || marks[i].boxed() ? reach * .4 : reach)) return marks[i].id;
    }
    return 0;
}

const QVector<Other>& View::othersOf(int page) {
    static const QVector<Other> none;
    const PageState& p = state_.pages[page];
    if (p.src < 0) return none;
    const QPair<int, int> k{p.src, p.sheet};
    auto it = others_.find(k);
    if (it == others_.end()) {
        if (others_.size() > 500) others_.clear();
        it = others_.insert(k, doc_->others(p.src, p.sheet));
    }
    return *it;
}

const QVector<PageLink>& View::linksOf(int page) {
    static const QVector<PageLink> none;
    const PageState& p = state_.pages[page];
    if (p.src < 0) return none;
    const QPair<int, int> k{p.src, p.sheet};
    auto it = links_.find(k);
    if (it == links_.end()) {
        if (links_.size() > 500) links_.clear();
        it = links_.insert(k, doc_->links(p.src, p.sheet));
    }
    return *it;
}

const PageLink* View::linkAt(int page, QPointF at) {
    if (page < 0) return nullptr;
    for (const PageLink& l : linksOf(page))
        if (l.box.contains(at)) return &l;
    return nullptr;
}

// what another program has put there becomes a mark like ours, in all that can be undone too: it was there before
bool View::adoptAt(int page, QPointF at, quint64* id) {
    if (page < 0 || readOnly) return false;
    const auto list = othersOf(page);
    const double reach = 4 / (zoom_ * PT);
    for (int i = int(list.size()) - 1; i >= 0; --i) {
        Mark probe = list[i].mark;
        if (!list[i].editable) probe.fill = Qt::white;  // anywhere on it
        if (!touches(probe, at, reach)) continue;
        const int src = state_.pages[page].src, sheet = state_.pages[page].sheet;
        const Mark m = doc_->adopt(src, list[i]);
        const quint64 here = state_.pages[page].id;
        auto put = [&](State& s) {
            for (PageState& p : s.pages) {
                if (p.src != src || p.sheet != sheet) continue;
                Mark x = m;
                if (p.id != here) {
                    if (m.kind == Mark::Kept) continue;
                    x.id = freshId();
                }
                p.marks.prepend(x);
            }
        };
        put(state_);
        for (Snap& s : undo_) put(s.s);
        for (Snap& s : redo_) put(s.s);
        put(doc_->first);
        others_.remove({src, sheet});
        tellFiles();
        viewport()->update();
        *id = m.id;
        return true;
    }
    return false;
}

void View::select(const QVector<quint64>& ids) {
    if (sel_ == ids) return;
    sel_ = ids;
    viewport()->update();
    emit selectionChanged();
}

void View::addMark(int page, Mark m, bool choose) {
    if (page < 0 || page >= state_.pages.size()) return;
    if (!m.id) m.id = freshId();
    if (m.author.isEmpty()) m.author = author;
    if (!m.made.isValid()) m.made = QDateTime::currentDateTime();
    change([&](State& s) { s.pages[page].marks << m; });
    if (choose) select({m.id});
}

void View::changeSelected(const std::function<void(Mark&)>& f, bool joined) {
    if (readOnly || sel_.isEmpty()) return;
    const State was = state_;
    if (!joined) push();
    else version_ = ++lastVersion_;
    for (PageState& p : state_.pages)
        for (Mark& m : p.marks)
            if (sel_.contains(m.id) && m.kind != Mark::Kept) {
                const bool text = m.kind == Mark::Text, fitted = text && qAbs(m.box.width() - textWidth(m)) < 2, tight = text && qAbs(m.box.height() - textHeight(m, m.box.width())) < 2;
                const QPointF corner = placed(m).map(m.box.topLeft());
                f(m);
                if (!text) continue;
                // what was as big as its text stays so
                if (fitted) m.box.setWidth(qBound(10., textWidth(m), qMax(40., (m.angle == 0 ? p.size.width() - m.box.left() : p.size.height()) - 8)));
                const double h = textHeight(m, m.box.width());
                m.box.setHeight(tight ? h : qMax(m.box.height(), h));
                m.box.translate(corner - placed(m).map(m.box.topLeft()));
            }
    after(was);
    emit selectionChanged();
}

void View::deleteSelection() {
    if (readOnly || sel_.isEmpty()) return;
    const auto gone = sel_;
    sel_.clear();
    change([&](State& s) {
        for (PageState& p : s.pages) p.marks.removeIf([&](const Mark& m) { return gone.contains(m.id); });
    });
    emit selectionChanged();
}

void View::duplicateSelection() {
    if (readOnly || sel_.isEmpty()) return;
    QVector<quint64> made;
    change([&](State& s) {
        for (PageState& p : s.pages) {
            QVector<Mark> add;
            for (const Mark& m : p.marks)
                if (sel_.contains(m.id) && m.kind != Mark::Kept) {
                    Mark x = m;
                    x.id = freshId();
                    moveBy(&x, {12, 12});
                    made << x.id;
                    add << x;
                }
            p.marks += add;
        }
    });
    select(made);
}

void View::toFront(bool front) {
    if (readOnly || sel_.isEmpty()) return;
    change([&](State& s) {
        for (PageState& p : s.pages) {
            QVector<Mark> some, rest;
            for (const Mark& m : p.marks) (sel_.contains(m.id) ? some : rest) << m;
            p.marks = front ? rest + some : some + rest;
        }
    });
}

int View::blackouts() const {
    int n = 0;
    for (const PageState& p : state_.pages)
        for (const Mark& m : p.marks) n += m.kind == Mark::Black;
    return n;
}

void View::showMark(int page, quint64 id) {
    const Mark* m = mark(id);
    if (!m) return;
    const QRectF v = pageTransform(page).mapRect(bounds(*m));
    if (!QRectF(viewport()->rect()).adjusted(10, 10, -10, -60).intersects(v) || v.top() < 10) verticalScrollBar()->setValue(int(v.top() + verticalScrollBar()->value() - viewport()->height() / 3.));
    select({id});
}

QRectF View::selectionBounds(int page) const {
    QRectF r;
    for (const Mark& m : state_.pages[page].marks)
        if (sel_.contains(m.id)) r = r.isNull() ? bounds(m) : r.united(bounds(m));
    return r;
}

// ---------------------------------------------------------------- handles
QVector<View::Handle> View::handles() const {
    QVector<Handle> out;
    if (sel_.size() != 1 || readOnly || editing_) return out;
    int page = -1;
    const Mark* m = mark(sel_[0], &page);
    if (!m || m->onText() || m->kind == Mark::Kept || m->kind == Mark::Note) return out;
    const QTransform tr = pageTransform(page);
    if (m->ends()) {
        if (m->lines.isEmpty() || m->lines[0].size() < 2) return out;
        out << Handle{tr.map(m->lines[0][0]), 10} << Handle{tr.map(m->lines[0][1]), 11};
        return out;
    }
    const QRectF b = m->boxed() ? m->box : bounds(*m);
    const QTransform all = (m->boxed() ? placed(*m) : QTransform()) * tr;
    const QPointF c = b.center();
    const QPointF pts[8] = {b.topLeft(), {c.x(), b.top()}, b.topRight(), {b.right(), c.y()}, b.bottomRight(), {c.x(), b.bottom()}, b.bottomLeft(), {b.left(), c.y()}};
    const QRectF v = QRectF(0, 0, b.width() * zoom_ * PT, b.height() * zoom_ * PT);
    for (int i = 0; i < 8; ++i) {
        if (m->strokes() && i % 2) continue;
        if (i % 4 == 1 && v.width() < 30) continue;
        if (i % 4 == 3 && v.height() < 30) continue;
        out << Handle{all.map(pts[i]), i};
    }
    if (m->boxed() && m->kind != Mark::Link) {
        // above it, as it stands
        const QPointF top = all.map(pts[1]), mid = all.map(c);
        QPointF up = top - mid;
        const double n = std::hypot(up.x(), up.y());
        if (n > .1) out << Handle{top + up / n * 22, 8};
    }
    return out;
}

int View::handleAt(QPointF v) const {
    int best = -1;
    double least = 9;
    for (const Handle& h : handles()) {
        const double d = std::hypot(h.at.x() - v.x(), h.at.y() - v.y());
        if (d < least) {
            least = d;
            best = h.kind;
        }
    }
    return best;
}

void View::dragHandle(QPointF v, Qt::KeyboardModifiers mods) {
    int page = -1;
    Mark* m = sel_.isEmpty() ? nullptr : markRef(sel_[0], &page);
    if (!m) return;
    const QPointF at = toPage(page, v);
    if (handle_ >= 10) {
        QPointF p = at;
        const QPointF other = before_.lines[0][handle_ == 10 ? 1 : 0];
        if (mods & Qt::ShiftModifier) {
            const QPointF d = p - other;
            const double a = std::round(std::atan2(d.y(), d.x()) / (M_PI / 12)) * (M_PI / 12), n = std::hypot(d.x(), d.y());
            p = other + QPointF(std::cos(a), std::sin(a)) * n;
        }
        m->lines[0][handle_ == 10 ? 0 : 1] = p;
        return;
    }
    if (handle_ == 8) {
        const QPointF d = at - before_.box.center();
        double a = std::atan2(d.y(), d.x()) * 180 / M_PI + 90;
        // what stands straight on the page as it is turned is easy to find
        const double snap = mods & Qt::ShiftModifier ? 15 : 90, near2 = mods & Qt::ShiftModifier ? 15 : 4;
        const double to = std::round(a / snap) * snap;
        if (qAbs(a - to) < near2) a = to;
        m->angle = std::fmod(a + 720, 360);
        if (m->angle > 180) m->angle -= 360;
        return;
    }
    const QRectF b = before_.boxed() ? before_.box : beforeBounds_;
    const QTransform turn = before_.boxed() ? placed(before_) : QTransform();
    const QPointF q = turn.inverted().map(at);
    QRectF r = b;
    const bool left = handle_ == 0 || handle_ == 6 || handle_ == 7, right = handle_ >= 2 && handle_ <= 4, top = handle_ <= 2, bottom = handle_ >= 4 && handle_ <= 6;
    const double least = 4;
    if (left) r.setLeft(qMin(q.x(), b.right() - least));
    if (right) r.setRight(qMax(q.x(), b.left() + least));
    if (top) r.setTop(qMin(q.y(), b.bottom() - least));
    if (bottom) r.setBottom(qMax(q.y(), b.top() + least));
    const bool corner = (left || right) && (top || bottom);
    const bool ratio = corner && (((before_.kind == Mark::Picture || before_.strokes()) && !(mods & Qt::ShiftModifier)) || (before_.boxed() && before_.kind != Mark::Picture && before_.kind != Mark::Text && mods & Qt::ShiftModifier));
    if (ratio && b.width() > 0 && b.height() > 0) {
        const double k = qMax(r.width() / b.width(), r.height() / b.height());
        const QSizeF s = b.size() * k;
        if (left) r.setLeft(r.right() - s.width());
        else r.setRight(r.left() + s.width());
        if (top) r.setTop(r.bottom() - s.height());
        else r.setBottom(r.top() + s.height());
    }
    if (before_.strokes()) {
        *m = before_;
        scaleTo(m, b, r);
        const double k = std::sqrt(qAbs(r.width() * r.height() / qMax(.01, b.width() * b.height())));
        m->width = qBound(.3, before_.width * k, 60.);
        return;
    }
    if (before_.kind == Mark::Text) {
        const double h = textHeight(before_, r.width());
        if (r.height() < h) {
            if (top) r.setTop(r.bottom() - h);
            else r.setBottom(r.top() + h);
        }
    }
    // the side that isn't dragged stays where it is
    const QPointF c = turn.map(r.center());
    m->box = QRectF(c.x() - r.width() / 2, c.y() - r.height() / 2, r.width(), r.height());
}

// ---------------------------------------------------------------- tools
void View::setTool(Tool tl) {
    finishEditing();
    if (readOnly && tl != Tool::Hand) tl = Tool::Select;
    if (tl != Tool::Place) placing_.clear();
    if (tl != Tool::Crop && cropPage_ >= 0) cancelCrop();
    if (tl != Tool::Select) {
        select({});
        clearTextSelection();
    }
    tool_ = tl;
    lastInk_ = 0;
    updateCursor(hover_);
    viewport()->update();
    emit toolChanged();
}

void View::place(const QVector<Mark>& marks) {
    if (readOnly || marks.isEmpty()) return;
    setTool(Tool::Place);
    placing_ = marks;
    viewport()->update();
}

void View::startStroke(int page, QPointF at) {
    const Style& s = styleOf(tool_ == Tool::Highlight ? Tool::Highlight : tool_);
    before_ = Mark();
    before_.kind = tool_ == Tool::Pen ? Mark::Ink : Mark::Marker;
    before_.color = s.color;
    before_.width = s.width;
    before_.opacity = s.opacity;
    before_.author = author;
    stroke_ = {at};
    strokePage_ = page;
    drag_ = Drag::Stroke;
}

void View::endStroke() {
    if (strokePage_ < 0 || stroke_.isEmpty()) return;
    // points that say nothing are left out
    QPolygonF thin{stroke_.first()};
    const double least = .35 / zoom_;
    for (int i = 1; i < stroke_.size(); ++i) {
        const QPointF d = stroke_[i] - thin.last();
        if (std::hypot(d.x(), d.y()) > least || i == stroke_.size() - 1) thin << stroke_[i];
    }
    const int page = strokePage_;
    strokePage_ = -1;
    drag_ = Drag::None;
    // what is written without a stop is one mark
    if (lastInk_ && inkTime_.isValid() && inkTime_.elapsed() < 1400) {
        int at = -1;
        const Mark* m = mark(lastInk_, &at);
        if (m && at == page && m->kind == before_.kind && m->color == before_.color && m->width == before_.width && bounds(*m).adjusted(-40, -40, 40, 40).intersects(thin.boundingRect().adjusted(-1, -1, 1, 1))) {
            const quint64 id = lastInk_;
            change([&](State& s) {
                for (Mark& x : s.pages[page].marks)
                    if (x.id == id) x.lines << thin;
            });
            inkTime_.restart();
            return;
        }
    }
    Mark m = before_;
    m.lines = {thin};
    m.id = freshId();
    m.made = QDateTime::currentDateTime();
    change([&](State& s) { s.pages[page].marks << m; });
    lastInk_ = m.id;
    inkTime_.start();
}

void View::eraseAt(QPointF v) {
    const int page = pageAt(v);
    if (page < 0) return;
    const double r = 9 / (zoom_ * PT);
    const QPointF at = toPage(page, v);
    quint64 id = 0;
    // of other programs too, if they are strokes
    for (const Other& o : QVector<Other>(othersOf(page)))
        if (o.editable && o.mark.strokes() && touches(o.mark, at, r)) adoptAt(page, at, &id);
    bool any = false;
    QVector<Mark> marks = state_.pages[page].marks;
    for (int i = int(marks.size()) - 1; i >= 0; --i) {
        Mark& m = marks[i];
        if (!m.strokes() || !touches(m, at, r)) continue;
        for (int k = int(m.lines.size()) - 1; k >= 0; --k) {
            Mark one = m;
            one.lines = {m.lines[k]};
            if (touches(one, at, r)) {
                m.lines.removeAt(k);
                any = true;
            }
        }
        if (m.lines.isEmpty()) marks.removeAt(i);
    }
    if (!any) return;
    const State was = state_;
    if (!pushed_) {
        push();
        pushed_ = true;
    } else {
        version_ = ++lastVersion_;
    }
    state_.pages[page].marks = marks;
    after(was);
}

// ---------------------------------------------------------------- cropping
void View::applyCrop(bool all) {
    if (cropPage_ < 0 || crop_.isNull()) return;
    const QRectF c = crop_;
    const int at = cropPage_;
    const PageState from = state_.pages[at];
    cancelCrop();
    change([&](State& s) {
        for (int i = 0; i < s.pages.size(); ++i) {
            if (!all && i != at) continue;
            PageState& p = s.pages[i];
            if (i != at && (qAbs(p.size.width() - from.size.width()) > 2 || qAbs(p.size.height() - from.size.height()) > 2)) continue;
            p.crop = c.intersected(QRectF({0, 0}, p.size));
        }
    });
}

void View::cancelCrop() {
    crop_ = {};
    cropPage_ = -1;
    viewport()->update();
    emit cropChanged();
}

// ---------------------------------------------------------------- writing
void View::editText(quint64 id) {
    finishEditing();
    int page = -1;
    const Mark* m = mark(id, &page);
    if (!m || m->kind != Mark::Text || readOnly) return;
    select({id});
    editing_ = id;
    editor_ = new QPlainTextEdit(viewport());
    editor_->setObjectName("pdfText");
    editor_->setFrameShape(QFrame::NoFrame);
    editor_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    editor_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    editor_->document()->setDocumentMargin(0);
    editor_->setPlainText(m->text);
    editor_->setProperty("page", page);
    editor_->installEventFilter(this);
    editor_->setAccessibleName(tx("Text"));
    QTextOption o = editor_->document()->defaultTextOption();
    o.setAlignment(m->align == 1 ? Qt::AlignHCenter : m->align == 2 ? Qt::AlignRight : Qt::AlignLeft);
    editor_->document()->setDefaultTextOption(o);
    connect(editor_, &QPlainTextEdit::textChanged, this, [this] { placeEditors(); });
    placeEditors();
    editor_->show();
    editor_->setFocus();
    editor_->selectAll();
    if (editNew_) editor_->moveCursor(QTextCursor::End);
    viewport()->update();
}

void View::placeEditors() {
    if (editor_ && editing_) {
        int page = -1;
        const Mark* m = mark(editing_, &page);
        if (m) {
            const double k = zoom_ * PT;
            QFont f(m->font);
            f.setPixelSize(qMax(1, int(std::lround(m->size * k))));
            f.setBold(m->bold);
            f.setItalic(m->italic);
            editor_->setFont(f);
            const QColor back = m->fill.isValid() ? m->fill : QColor(255, 255, 255, 235);
            editor_->setStyleSheet(QString("QPlainTextEdit#pdfText { background: rgba(%1,%2,%3,%4); color: %5; border: 1px solid %6; border-radius: 0; padding: 0; selection-background-color: %6; }").arg(back.red()).arg(back.green()).arg(back.blue()).arg(back.alpha()).arg(m->color.name(), t().accent.name()));
            Mark now = *m;
            now.text = editor_->toPlainText();
            const PageState& p = state_.pages[page];
            QRectF box = now.box;
            if (editNew_ && now.box.width() < 0.1) box.setWidth(60);
            if (editor_->property("grows").toBool()) {
                const double most = qMax(40., (now.angle == 0 ? p.size.width() : p.size.height()) - 10 - (now.angle == 0 ? box.left() : 0));
                box.setWidth(qBound(30., textWidth(now) + now.size * .6, most));
            }
            box.setHeight(qMax(textHeight(now, box.width()), now.size * 1.3));
            const QRectF v = pageTransform(page).mapRect(placed(now).mapRect(box));
            // it stands straight while it is written, whatever it will be like
            const QSizeF s = box.size() * k;
            const bool turned = qAbs(v.width() - s.width()) > 2 || qAbs(v.height() - s.height()) > 2;
            const QRectF at = turned ? QRectF(v.center().x() - s.width() / 2, v.center().y() - s.height() / 2, s.width(), s.height()) : v;
            editor_->setGeometry(QRectF(at.left() - 1, at.top() - 1, qMax(20., at.width() + 4), qMax(16., at.height() + 4)).toAlignedRect());
            const double pad = (m->frame ? qMax(2., m->width + 2) : 2) * k;
            if (qAbs(editor_->document()->documentMargin() - pad) > .5) editor_->document()->setDocumentMargin(pad);
        }
    }
    if (comment_ && commenting_) {
        int page = -1;
        if (const Mark* m = mark(commenting_, &page)) {
            const QRectF v = pageTransform(page).mapRect(bounds(*m));
            QPoint at(int(v.right()) + 10, int(v.top()));
            if (at.x() + comment_->width() > viewport()->width() - 8) at.setX(int(v.left()) - comment_->width() - 10);
            if (at.x() < 8) at = QPoint(qBound(8, int(v.center().x()) - comment_->width() / 2, qMax(8, viewport()->width() - comment_->width() - 8)), int(v.bottom()) + 10);
            at.setY(qBound(8, at.y(), qMax(8, viewport()->height() - comment_->height() - 8)));
            comment_->move(at);
        }
    }
    if (fieldEditor_ && fieldNum_) {
        if (Field* f = doc_->field(fieldNum_))
            for (const auto& w : f->widgets)
                if (w.num == fieldWidget_)
                    for (int i = 0; i < state_.pages.size(); ++i)
                        if (state_.pages[i].src == 0 && state_.pages[i].sheet == w.page) {
                            const QRectF v = pageTransform(i).mapRect(w.box);
                            fieldEditor_->setGeometry(v.adjusted(-1, -1, 1, 1).toAlignedRect());
                            QFont q("Arial");
                            const double size = f->size > 0 ? f->size : f->multi ? 12 : qBound(4., w.box.height() * .66, 12.);
                            q.setPixelSize(qMax(6, int(size * zoom_ * PT)));
                            fieldEditor_->setFont(q);
                            return;
                        }
    }
}

void View::finishEditing() {
    closeField(true);
    if (comment_) {
        auto* c = comment_.data();
        comment_ = nullptr;
        const quint64 id = commenting_;
        commenting_ = 0;
        const QString said = c->findChild<QPlainTextEdit*>()->toPlainText();
        c->hide();
        c->deleteLater();
        const Mark* m = mark(id);
        if (m && m->text != said)
            change([&](State& s) {
                for (PageState& p : s.pages)
                    for (Mark& x : p.marks)
                        if (x.id == id) {
                            x.text = said;
                            x.made = QDateTime::currentDateTime();
                        }
            });
    }
    if (!editor_) return;
    QPlainTextEdit* e = editor_;
    const quint64 id = editing_;
    const QString said = e->toPlainText();
    const bool grows = e->property("grows").toBool(), fresh = editNew_;
    editor_ = nullptr;
    editing_ = 0;
    editNew_ = false;
    e->removeEventFilter(this);
    e->setObjectName({});
    e->hide();
    e->deleteLater();
    int page = -1;
    const Mark* m = mark(id, &page);
    if (!m) return;
    if (said.trimmed().isEmpty()) {
        if (fresh) {  // nothing was written: it never was there
            if (!undo_.isEmpty()) {
                const State was = state_;
                const Snap s = undo_.takeLast();
                state_ = s.s;
                version_ = s.version;
                after(was);
            }
        } else {
            select({id});
            deleteSelection();
        }
        return;
    }
    if (m->text == said && !fresh) {
        viewport()->update();
        return;
    }
    auto set = [&](State& s) {
        for (Mark& x : s.pages[page].marks)
            if (x.id == id) {
                x.text = said;
                x.made = QDateTime::currentDateTime();
                const QRectF was = x.box;
                if (grows) {
                    const PageState& p = s.pages[page];
                    const double most = qMax(40., (x.angle == 0 ? p.size.width() - was.left() : p.size.height()) - 10);
                    x.box.setWidth(qBound(10., textWidth(x), most));
                }
                const double h = textHeight(x, x.box.width());
                x.box.setHeight(grows || x.angle == 0 ? h : qMax(h, was.height()));
                if (x.angle != 0) {  // its first corner stays where it was clicked
                    const QTransform a = placed([&] { Mark y = x; y.box = was; return y; }());
                    const QPointF corner = a.map(was.topLeft());
                    const QPointF now = placed(x).map(x.box.topLeft());
                    x.box.translate(corner - now);
                }
            }
    };
    if (fresh) {
        const State was = state_;
        version_ = ++lastVersion_;
        set(state_);
        after(was);
    } else {
        change(set);
    }
    emit selectionChanged();
}

void View::editComment(quint64 id) {
    finishEditing();
    int page = -1;
    const Mark* m = mark(id, &page);
    if (!m) return;
    select({id});
    commenting_ = id;
    comment_ = new QFrame(viewport());
    comment_->setObjectName("popup");
    comment_->setAttribute(Qt::WA_StyledBackground);
    comment_->setStyleSheet(QString("QFrame#popup { background: %1; border: 1px solid %2; border-radius: 10px; }").arg(t().raised.name(), t().border.name()));
    comment_->setFixedWidth(270);
    auto* v = new QVBoxLayout(comment_);
    v->setContentsMargins(12, 8, 8, 8);
    v->setSpacing(6);
    auto* head = new QHBoxLayout;
    QString who = m->author.isEmpty() ? tx("Comment") : m->author;
    if (m->made.isValid()) who += "  ·  " + QLocale().toString(m->made, QLocale::ShortFormat);
    auto* l = theme::label({}, theme::Type::Caption, "dim");
    l->setText(who);
    head->addWidget(l, 1);
    auto* del = theme::iconButton("delete", tx("Delete"), 13);
    auto* close = theme::iconButton("close", tx("Done"), 11);
    del->setVisible(!readOnly);
    head->addWidget(del);
    head->addWidget(close);
    v->addLayout(head);
    auto* e = new QPlainTextEdit;
    e->setPlainText(m->text);
    e->setPlaceholderText(tx("Write a comment…"));
    e->setReadOnly(readOnly || m->kind == Mark::Kept);
    e->setFixedHeight(92);
    e->installEventFilter(this);
    e->setAccessibleName(tx("Comment"));
    v->addWidget(e);
    connect(del, &QToolButton::clicked, this, [this, id] {
        comment_->hide();
        comment_->deleteLater();
        comment_ = nullptr;
        commenting_ = 0;
        select({id});
        deleteSelection();
        setFocus();
    });
    connect(close, &QToolButton::clicked, this, [this] {
        finishEditing();
        setFocus();
    });
    comment_->adjustSize();
    placeEditors();
    comment_->show();
    comment_->raise();
    e->setFocus();
    e->moveCursor(QTextCursor::End);
}

// ---------------------------------------------------------------- forms
Field* View::fieldAt(int page, QPointF at, const Field::Widget** out) {
    if (page < 0 || !doc_ || state_.pages[page].src != 0 || !mayFill) return nullptr;
    for (Field& f : doc_->fields) {
        if (f.kind == Field::Button || f.kind == Field::Sign || f.readOnly) continue;
        for (const auto& w : f.widgets)
            if (w.page == state_.pages[page].sheet && !w.hidden && w.box.contains(at)) {
                if (out) *out = &w;
                return &f;
            }
    }
    return nullptr;
}

QString View::fieldValue(const Field& f) const { return state_.fields.value(f.num, f.value); }

void View::setField(const Field& f, const QString& v) {
    if (fieldValue(f) == v) return;
    const int num = f.num;
    change([&](State& s) { s.fields.insert(num, v); });
}

void View::openField(Field* f, const Field::Widget* w) {
    finishEditing();
    select({});
    clearTextSelection();
    const QString v = fieldValue(*f);
    fieldNum_ = f->num;
    fieldWidget_ = w->num;
    if (f->kind == Field::Check || f->kind == Field::Radio) {
        const QString on = QString::fromLatin1(w->on.isEmpty() ? QByteArray("Yes") : w->on);
        if (v != on) setField(*f, on);
        else if (f->kind == Field::Check || !f->noOff) setField(*f, "Off");
        return;
    }
    if (f->kind == Field::Combo || f->kind == Field::List) {
        QMenu menu(this);
        QStringList now = v.split('\n', Qt::SkipEmptyParts);
        for (int i = 0; i < f->options.size() && i < 400; ++i) {
            auto* a = menu.addAction(QString(f->options[i]).replace('&', "&&"));
            a->setCheckable(true);
            a->setChecked(now.contains(f->exports[i]));
            a->setData(f->exports[i]);
        }
        QAction* other = nullptr;
        if (f->editable) {
            menu.addSeparator();
            other = menu.addAction(tx("Something else…"));
        }
        QAction* none = nullptr;
        if (!v.isEmpty()) {
            menu.addSeparator();
            none = menu.addAction(tx("Nothing"));
        }
        QPoint at = mapToGlobal(QPoint(0, 0));
        for (int i = 0; i < state_.pages.size(); ++i)
            if (state_.pages[i].src == 0 && state_.pages[i].sheet == w->page) at = viewport()->mapToGlobal(pageTransform(i).mapRect(w->box).bottomLeft().toPoint());
        QAction* got = menu.exec(at);
        if (!got) return;
        if (got == none) return setField(*f, {});
        if (got == other) {
            bool ok = false;
            const QString s = QInputDialog::getText(window(), f->label.isEmpty() ? f->name : f->label, tx("Text:"), QLineEdit::Normal, fieldShown(*f, v), &ok);
            if (ok) setField(*f, s);
            return;
        }
        const QString e = got->data().toString();
        if (f->kind == Field::List && f->several) {
            if (now.contains(e)) now.removeAll(e);
            else now << e;
            setField(*f, now.join('\n'));
        } else {
            setField(*f, e);
        }
        return;
    }
    QWidget* ed;
    if (f->multi) {
        auto* e = new QPlainTextEdit(viewport());
        e->setPlainText(v);
        e->document()->setDocumentMargin(2);
        e->setTabChangesFocus(false);
        ed = e;
    } else {
        auto* e = new QLineEdit(viewport());
        e->setText(v);
        if (f->maxLen > 0) e->setMaxLength(f->maxLen);
        if (f->password) e->setEchoMode(QLineEdit::Password);
        e->setAlignment(f->align == 1 ? Qt::AlignHCenter : f->align == 2 ? Qt::AlignRight : Qt::AlignLeft);
        e->selectAll();
        ed = e;
    }
    ed->setObjectName("pdfField");
    ed->setStyleSheet(QString("#pdfField { background: white; color: %1; border: 1px solid %2; border-radius: 0; padding: 0 1px; margin: 0; min-height: 0; selection-background-color: %2; }").arg(f->color.name(), t().accent.name()));
    ed->setAccessibleName(f->label.isEmpty() ? f->name : f->label);
    ed->setToolTip(f->label);
    ed->installEventFilter(this);
    fieldEditor_ = ed;
    placeEditors();
    ed->show();
    ed->setFocus();
}

void View::closeField(bool keep) {
    if (!fieldEditor_) return;
    QWidget* e = fieldEditor_;
    fieldEditor_ = nullptr;
    QString v;
    if (auto* l = qobject_cast<QLineEdit*>(e)) v = l->text();
    if (auto* p = qobject_cast<QPlainTextEdit*>(e)) v = p->toPlainText();
    e->removeEventFilter(this);
    e->hide();
    e->deleteLater();
    if (!keep) return;
    if (Field* f = doc_ ? doc_->field(fieldNum_) : nullptr) {
        if (f->maxLen > 0) v = v.left(f->maxLen);
        setField(*f, v);
    }
}

// as they come on the pages
void View::nextField(int step) {
    if (!doc_ || !mayFill) return;
    struct At {
        int page;
        QPointF p;
        Field* f;
        const Field::Widget* w;
    };
    QVector<At> all;
    QHash<int, int> pageOf;
    for (int i = int(state_.pages.size()) - 1; i >= 0; --i)
        if (state_.pages[i].src == 0) pageOf.insert(state_.pages[i].sheet, i);
    for (Field& f : doc_->fields) {
        if (f.readOnly || f.kind == Field::Button || f.kind == Field::Sign) continue;
        for (const auto& w : f.widgets) {
            if (w.hidden || !pageOf.contains(w.page)) continue;
            const int page = pageOf.value(w.page);
            all << At{page, localTransform(state_.pages[page]).mapRect(w.box).topLeft(), &f, &w};
        }
    }
    if (all.isEmpty()) return;
    std::stable_sort(all.begin(), all.end(), [](const At& a, const At& b) {
        if (a.page != b.page) return a.page < b.page;
        if (qAbs(a.p.y() - b.p.y()) > 5) return a.p.y() < b.p.y();
        return a.p.x() < b.p.x();
    });
    int at = -1;
    for (int i = 0; i < all.size(); ++i)
        if (all[i].f->num == fieldNum_ && all[i].w->num == fieldWidget_) at = i;
    if (at < 0) {
        for (int i = 0; i < all.size() && at < 0; ++i)
            if (all[i].page >= current_) at = step > 0 ? i - 1 : i;
    }
    // ticks are only ticked when they are clicked
    for (int n = 0; n < all.size(); ++n) {
        at = ((at + step) % int(all.size()) + int(all.size())) % int(all.size());
        if (all[at].f->kind == Field::Text) break;
    }
    const At& a = all[at];
    const QRectF v = pageTransform(a.page).mapRect(a.w->box);
    if (!QRectF(viewport()->rect()).adjusted(0, 10, 0, -50).contains(v)) verticalScrollBar()->setValue(int(v.center().y() + verticalScrollBar()->value() - viewport()->height() / 3.));
    if (a.f->kind == Field::Text) openField(a.f, a.w);
}

// ---------------------------------------------------------------- the mouse
void View::follow(const Place& p, int src) {
    if (!p.url.isEmpty()) return emit linkWanted(QUrl(p.url));
    if (p.page >= 0) {
        for (int i = 0; i < state_.pages.size(); ++i)
            if (state_.pages[i].src == src && state_.pages[i].sheet == p.page) return goTo(i, p.y);
        return emit message(tx("That page isn't there any more."));
    }
    if (p.named == "NextPage") goTo(current_ + 1);
    else if (p.named == "PrevPage") goTo(current_ - 1);
    else if (p.named == "FirstPage") goTo(0);
    else if (p.named == "LastPage") goTo(pageCount() - 1);
}

void View::press(QPointF at, Qt::MouseButton b, Qt::KeyboardModifiers m, int clicks) {
    if (!doc_) return;
    finishEditing();
    press_ = last_ = at;
    moved_ = pushed_ = false;
    pressPage_ = pageAt(at);
    drag_ = Drag::None;
    if (b == Qt::MiddleButton || (b == Qt::LeftButton && (space_ || tool_ == Tool::Hand))) {
        drag_ = Drag::Pan;
        panFrom_ = QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value());
        updateCursor(at);
        return;
    }
    if (b != Qt::LeftButton) return;
    const QPointF pt = pressPage_ >= 0 ? toPage(pressPage_, at) : QPointF();
    if (tool_ == Tool::Place) {
        const int page = pageAt(at, true);
        if (page < 0 || placing_.isEmpty()) return;
        QRectF box;
        for (const Mark& x : std::as_const(placing_)) box = box.isNull() ? bounds(x) : box.united(bounds(x));
        QVector<Mark> put = placing_;
        QVector<quint64> ids;
        const QPointF to = toPage(page, at) - box.center();
        for (Mark& x : put) {
            x.id = freshId();
            moveBy(&x, to);
            x.angle -= x.boxed() ? state_.pages[page].rotate : 0;
            if (x.author.isEmpty()) x.author = author;
            x.made = QDateTime::currentDateTime();
            ids << x.id;
        }
        setTool(Tool::Select);
        change([&](State& s) { s.pages[page].marks += put; });
        return select(ids);
    }
    if (tool_ == Tool::Select) {
        if (!readOnly) {
            handle_ = handleAt(at);
            if (handle_ >= 0) {
                before_ = *mark(sel_[0]);
                beforeBounds_ = bounds(before_);
                drag_ = handle_ == 8 ? Drag::Rotate : Drag::Handle;
                return;
            }
        }
        if (pressPage_ < 0) {
            select({});
            clearTextSelection();
            return;
        }
        const Field::Widget* w = nullptr;
        if (Field* f = fieldAt(pressPage_, pt, &w)) return openField(f, w);
        if (const quint64 id = markAt(pressPage_, pt)) {
            clearTextSelection();
            if (clicks == 2) {
                const Mark* x = mark(id);
                if (x->kind == Mark::Text && !readOnly) return editText(id);
                if (x->kind != Mark::Link) return editComment(id);
            }
            if (m & Qt::ShiftModifier || m & Qt::ControlModifier) {
                auto s = sel_;
                if (s.contains(id)) s.removeAll(id);
                else s << id;
                select(s);
            } else if (!sel_.contains(id)) {
                select({id});
            }
            drag_ = readOnly ? Drag::Press : Drag::Move;
            return;
        }
        bool inside = false;
        const TextPos p = textAt(at, &inside);
        if (inside || (clicks > 1 && text(pressPage_) && !text(pressPage_)->lines.isEmpty() && p.page == pressPage_)) {
            select({});
            if (clicks == 2) selectWord(at);
            else if (clicks >= 3) selectLine(at);
            else if (m & Qt::ShiftModifier && anchor_.page >= 0) head_ = p;
            else anchor_ = head_ = p;
            drag_ = Drag::Text;
            viewport()->update();
            if (clicks > 1) {
                moved_ = true;
                emit textSelected();
            }
            return;
        }
        if (!(m & Qt::ShiftModifier)) select({});
        clearTextSelection();
        drag_ = Drag::Band;
        band_ = QRectF(at, at);
        return;
    }
    if (pressPage_ < 0) return;
    if (marksText(tool_)) {
        const auto pt2 = text(pressPage_, true);
        bool inside = false;
        if (pt2 && !pt2->lines.isEmpty()) {
            const int k = pt2->at(pt, &inside);
            // a little beside it is meant too
            if (!inside) {
                const int l = pt2->lineOf(qMax(0, k));
                if (l >= 0) inside = pt2->lines[l].box.adjusted(-10, -5, 10, 5).contains(pt);
            }
        }
        if (inside) {
            if (clicks == 2) selectWord(at);
            else if (clicks >= 3) selectLine(at);
            else anchor_ = head_ = textAt(at);
            drag_ = Drag::Text;
            if (clicks > 1) moved_ = true;
            return;
        }
        if (tool_ == Tool::Highlight) return startStroke(pressPage_, pt);
        return emit message(tx("There are no letters here to mark."));
    }
    switch (tool_) {
    case Tool::Pen:
    case Tool::Marker: return startStroke(pressPage_, pt);
    case Tool::Eraser:
        drag_ = Drag::Erase;
        return eraseAt(at);
    case Tool::Crop:
        drag_ = Drag::Crop;
        cropPage_ = pressPage_;
        crop_ = {};
        return viewport()->update();
    case Tool::Note: {
        Mark x;
        x.kind = Mark::Note;
        x.color = styleOf(Tool::Note).color;
        x.box = QRectF(pt - QPointF(10, 10), QSizeF(20, 20));
        x.angle = -state_.pages[pressPage_].rotate;
        const int page = pressPage_;
        setTool(Tool::Select);
        addMark(page, x);
        return editComment(sel_.value(0));
    }
    case Tool::Text:
        if (const quint64 id = markAt(pressPage_, pt); id && mark(id)->kind == Mark::Text) {
            setTool(Tool::Select);
            return editText(id);
        }
        [[fallthrough]];
    default: {
        before_ = Mark();
        before_.kind = kindOf().value(int(tool_), Mark::Rect);
        const Style& s = styleOf(tool_);
        before_.color = s.color;
        before_.fill = s.fill;
        before_.width = s.width;
        before_.opacity = s.opacity;
        before_.font = s.font;
        before_.size = s.size;
        before_.bold = s.bold;
        before_.italic = s.italic;
        before_.frame = s.frame;
        before_.align = s.align;
        before_.box = QRectF(pt, pt);
        before_.author = author;
        if (before_.ends()) before_.lines = {QPolygonF{pt, pt}};
        strokePage_ = pressPage_;
        drag_ = Drag::Shape;
    }
    }
}

void View::move(QPointF at, Qt::KeyboardModifiers m) {
    hover_ = at;
    mods_ = m;
    if (drag_ == Drag::None) return updateCursor(at);
    if (!moved_ && std::hypot(at.x() - press_.x(), at.y() - press_.y()) < 3 && drag_ != Drag::Stroke && drag_ != Drag::Erase) return;
    const bool began = !moved_;
    moved_ = true;
    switch (drag_) {
    case Drag::Pan:
        horizontalScrollBar()->setValue(panFrom_.x() - int(at.x() - press_.x()));
        verticalScrollBar()->setValue(panFrom_.y() - int(at.y() - press_.y()));
        break;
    case Drag::Text:
        if (began && clicks_ > 1) break;
        head_ = textAt(at);
        viewport()->update();
        if (!scrollTimer_.isActive()) scrollTimer_.start();
        break;
    case Drag::Move: {
        if (sel_.isEmpty()) break;
        const State was = state_;
        if (!pushed_) {
            push();
            pushed_ = true;
        }
        for (int i = 0; i < state_.pages.size(); ++i) {
            bool any = false;
            for (const Mark& x : std::as_const(state_.pages[i].marks)) any = any || (sel_.contains(x.id) && x.kind != Mark::Kept);
            if (!any) continue;
            const QTransform inv = pageTransform(i).inverted();
            const QPointF d = inv.map(at) - inv.map(last_);
            for (Mark& x : state_.pages[i].marks)
                if (sel_.contains(x.id) && x.kind != Mark::Kept && !x.onText()) moveBy(&x, d);
        }
        viewport()->update();
        break;
    }
    case Drag::Handle:
    case Drag::Rotate:
        if (!pushed_) {
            push();
            pushed_ = true;
        }
        dragHandle(at, m);
        viewport()->update();
        break;
    case Drag::Stroke: {
        QPointF q = toPage(strokePage_, at);
        if (before_.kind == Mark::Marker && (m & Qt::ShiftModifier || tool_ == Tool::Highlight)) {
            // along the line that is meant
            const QPointF d = q - stroke_.first();
            const PageState& p = state_.pages[strokePage_];
            const bool across = (qAbs(d.x()) >= qAbs(d.y())) != (p.rotate % 180 != 0 && false);
            if (across) q.setY(stroke_.first().y());
            else q.setX(stroke_.first().x());
            stroke_ = {stroke_.first(), q};
        } else if (m & Qt::ShiftModifier) {
            stroke_ = {stroke_.first(), q};
        } else {
            stroke_ << q;
        }
        viewport()->update(pageRect(strokePage_).toAlignedRect());
        break;
    }
    case Drag::Erase: eraseAt(at); break;
    case Drag::Shape: {
        const QPointF a = toPage(strokePage_, press_);
        QPointF q = toPage(strokePage_, at);
        if (before_.ends()) {
            if (m & Qt::ShiftModifier) {
                const QPointF d = q - a;
                const double w = std::round(std::atan2(d.y(), d.x()) / (M_PI / 12)) * (M_PI / 12), n = std::hypot(d.x(), d.y());
                q = a + QPointF(std::cos(w), std::sin(w)) * n;
            }
            before_.lines = {QPolygonF{a, q}};
        } else {
            if (m & Qt::ShiftModifier && before_.kind != Mark::Text) {
                const double n = qMax(qAbs(q.x() - a.x()), qAbs(q.y() - a.y()));
                q = a + QPointF(q.x() < a.x() ? -n : n, q.y() < a.y() ? -n : n);
            }
            before_.box = QRectF(a, q).normalized();
        }
        viewport()->update();
        break;
    }
    case Drag::Crop: {
        const QRectF all({0, 0}, state_.pages[cropPage_].size);
        crop_ = QRectF(toPage(cropPage_, press_), toPage(cropPage_, at)).normalized().intersected(all);
        viewport()->update();
        break;
    }
    case Drag::Band:
        band_ = QRectF(press_, at).normalized();
        viewport()->update();
        break;
    default: break;
    }
    last_ = at;
}

void View::release(QPointF at, Qt::KeyboardModifiers m) {
    const Drag was = drag_;
    drag_ = Drag::None;
    scrollTimer_.stop();
    const bool click = !moved_;
    const int page = pressPage_;
    const QPointF pt = page >= 0 && page < state_.pages.size() ? toPage(page, at) : QPointF();
    switch (was) {
    case Drag::Pan:
        if (click && page >= 0 && tool_ == Tool::Hand)
            if (const PageLink* l = linkAt(page, pt)) follow(l->to, state_.pages[page].src);
        break;
    case Drag::Text:
        if (marksText(tool_)) {
            if (hasTextSelection()) markSelection(kindOf().value(int(tool_)));
            else {
                // a mark that is there can be taken away again
                clearTextSelection();
                if (const quint64 id = markAt(page, pt, true); id && click) {
                    const Tool tl = tool_;
                    setTool(Tool::Select);
                    select({id});
                    Q_UNUSED(tl);
                }
            }
        } else if (click) {
            anchor_ = head_ = {};
            quint64 id = markAt(page, pt, true);
            if (!id) adoptAt(page, pt, &id);
            if (id) select({id});
            else if (const PageLink* l = linkAt(page, pt)) follow(l->to, state_.pages[page].src);
            viewport()->update();
            emit textSelected();
        } else {
            emit textSelected();
        }
        break;
    case Drag::Band: {
        const QRectF b = band_;
        band_ = {};
        if (click) {
            quint64 id = page >= 0 ? markAt(page, pt, true) : 0;
            if (!id && page >= 0) adoptAt(page, pt, &id);
            if (id) select({id});
            else if (const PageLink* l = linkAt(page, pt)) follow(l->to, state_.pages[page].src);
        } else {
            QVector<quint64> ids = m & Qt::ShiftModifier ? sel_ : QVector<quint64>();
            for (int i = 0; i < state_.pages.size(); ++i) {
                if (!pageRect(i).intersects(b)) continue;
                const QTransform tr = pageTransform(i);
                for (const Mark& x : std::as_const(state_.pages[i].marks))
                    if (b.contains(tr.mapRect(bounds(x))) && !ids.contains(x.id)) ids << x.id;
            }
            select(ids);
        }
        viewport()->update();
        break;
    }
    case Drag::Move:
    case Drag::Handle:
    case Drag::Rotate:
        if (pushed_) {
            const State same = state_;
            after(same);
            emit selectionChanged();
        } else if (click && was == Drag::Move && sel_.size() == 1 && !(m & (Qt::ShiftModifier | Qt::ControlModifier))) {
            int i = -1;
            const Mark* x = mark(sel_[0], &i);
            if (x && x->kind == Mark::Note && clicks_ == 1) editComment(x->id);
            else if (x && x->kind == Mark::Link && clicks_ == 2) {
                const QString to = x->text;
                if (to.startsWith('#')) goTo(state_.indexOf(to.mid(1).toULongLong()));
                else emit linkWanted(QUrl(to));
            }
        }
        break;
    case Drag::Press:
        if (click && sel_.size() == 1)
            if (const Mark* x = mark(sel_[0]); x && x->kind == Mark::Note) editComment(x->id);
        break;
    case Drag::Stroke:
        if (click && before_.kind == Mark::Marker) strokePage_ = -1;
        else {
            drag_ = Drag::Stroke;
            endStroke();
        }
        viewport()->update();
        break;
    case Drag::Shape: {
        Mark x = before_;
        const int i = strokePage_;
        strokePage_ = -1;
        viewport()->update();
        const PageState& p = state_.pages[i];
        if (x.kind == Mark::Text) {
            const bool small = click || x.box.width() < 12 || x.box.height() < 6;
            const QPointF a = toPage(i, press_);
            x.angle = -p.rotate;
            x.id = freshId();
            x.made = QDateTime::currentDateTime();
            x.text = "";
            if (small) {
                const double h = textHeight(x, 100);
                x.box = QRectF(a.x(), a.y() - (x.angle == 0 ? h * .6 : 0), 60, h);
                if (x.angle != 0) {
                    const QPointF now = placed(x).map(x.box.topLeft());
                    x.box.translate(a - now);
                }
            } else if (p.rotate % 180) {
                const QPointF c = x.box.center();
                x.box = QRectF(c.x() - x.box.height() / 2, c.y() - x.box.width() / 2, x.box.height(), x.box.width());
            }
            setTool(Tool::Select);
            change([&](State& s) { s.pages[i].marks << x; });
            editNew_ = true;
            const quint64 id = x.id;
            finishEditing();
            editNew_ = true;
            editText(id);
            if (editor_) {
                editor_->setProperty("grows", small);
                placeEditors();
            }
            break;
        }
        if (click) break;
        if (x.ends() ? QLineF(x.lines[0][0], x.lines[0][1]).length() < 3 : x.box.width() < 3 && x.box.height() < 3) break;
        if (x.kind == Mark::Link) {
            emit linkDrawn(i, x.box);
            break;
        }
        if (x.kind == Mark::Cover && !x.fill.isValid()) x.fill = paperColor(i, x.box);
        if (x.kind == Mark::Cover) x.width = 0;
        addMark(i, x, false);
        // a shape can be drawn after a shape; what it is like is chosen with it
        break;
    }
    case Drag::Crop:
        if (click || crop_.width() < 10 || crop_.height() < 10) cancelCrop();
        else emit cropChanged();
        break;
    default: break;
    }
    updateCursor(at);
}

void View::autoScroll() {
    if (drag_ != Drag::Text) return scrollTimer_.stop();
    const int y = int(hover_.y()), h = viewport()->height();
    int d = 0;
    if (y < 12) d = y - 12;
    if (y > h - 12) d = y - h + 12;
    if (!d) return;
    verticalScrollBar()->setValue(verticalScrollBar()->value() + qBound(-60, d * 2, 60));
    head_ = textAt(hover_);
    viewport()->update();
}

void View::updateCursor(QPointF at) {
    if (drag_ == Drag::Pan) return viewport()->setCursor(Qt::ClosedHandCursor);
    if (space_ || tool_ == Tool::Hand) {
        const int i = pageAt(at);
        const PageLink* l = i >= 0 ? linkAt(i, toPage(i, at)) : nullptr;
        return viewport()->setCursor(l ? Qt::PointingHandCursor : Qt::OpenHandCursor);
    }
    QString what;
    Qt::CursorShape c = Qt::ArrowCursor;
    if (tool_ == Tool::Select) {
        const int h = handleAt(at);
        const int i = pageAt(at);
        if (h >= 10 || h == 8) c = Qt::CrossCursor;
        else if (h >= 0) {
            // as the handle points, however it is turned
            int page = -1;
            const Mark* m = mark(sel_[0], &page);
            const double turn = (m->boxed() ? m->angle : 0) + state_.pages[page].rotate;
            static const double of[] = {45, 90, 135, 0, 45, 90, 135, 0};
            const int d = ((int(std::lround((of[h] + turn) / 45)) % 4) + 4) % 4;
            static const Qt::CursorShape shapes[] = {Qt::SizeHorCursor, Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor};
            c = shapes[d];
        } else if (i >= 0) {
            const QPointF p = toPage(i, at);
            const Field::Widget* w = nullptr;
            if (Field* f = fieldAt(i, p, &w)) {
                c = f->kind == Field::Text ? Qt::IBeamCursor : Qt::PointingHandCursor;
                what = f->label;
            } else if (const quint64 id = markAt(i, p)) {
                c = readOnly ? Qt::ArrowCursor : Qt::SizeAllCursor;
                const Mark* m = mark(id);
                if (m->kind != Mark::Text && !m->text.startsWith('#')) what = m->text;
            } else if (const PageLink* l = linkAt(i, p)) {
                c = Qt::PointingHandCursor;
                what = l->to.url;
                if (l->to.page >= 0) {
                    for (int k = 0; k < state_.pages.size(); ++k)
                        if (state_.pages[k].src == state_.pages[i].src && state_.pages[k].sheet == l->to.page) {
                            what = tx("Page %1").arg(k + 1);
                            break;
                        }
                }
            } else {
                bool inside = false;
                textAt(at, &inside);
                if (inside) c = Qt::IBeamCursor;
                if (const quint64 hl = markAt(i, p, true)) what = mark(hl)->text;
                else
                    for (const Other& o : othersOf(i))
                        if (touches(o.mark, p, 2)) what = o.mark.text;
            }
        }
    } else if (tool_ == Tool::Eraser) c = Qt::BlankCursor;
    else if (marksText(tool_)) c = Qt::IBeamCursor;
    else if (tool_ == Tool::Text) c = Qt::IBeamCursor;
    else c = Qt::CrossCursor;
    viewport()->setCursor(c);
    what = what.left(300);
    if (viewport()->toolTip() != what) viewport()->setToolTip(what);
    emit hovered(what);
    if (tool_ == Tool::Eraser || tool_ == Tool::Place) viewport()->update();
}

void View::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) {
        const bool again = clickTime_.isValid() && clickTime_.elapsed() < QApplication::doubleClickInterval() && (e->position() - press_).manhattanLength() < 6;
        clicks_ = again ? clicks_ + 1 : 1;
        clickTime_.start();
    } else {
        clicks_ = 1;
    }
    setFocus();
    if (e->button() == Qt::BackButton) return goBack();
    press(e->position(), e->button(), e->modifiers(), clicks_);
}
void View::mouseDoubleClickEvent(QMouseEvent* e) { mousePressEvent(e); }
void View::mouseMoveEvent(QMouseEvent* e) { move(e->position(), e->modifiers()); }
void View::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::RightButton) return;
    release(e->position(), e->modifiers());
}

void View::wheelEvent(QWheelEvent* e) {
    if (e->modifiers() & Qt::ControlModifier) {
        const int d = e->angleDelta().y();
        if (e->phase() != Qt::NoScrollPhase || qAbs(d) < 100) {
            fit_ = Fit::None;
            setZoom(zoom_ * std::pow(1.0015, d), e->position());
        } else {
            zoomStep(d > 0 ? 1 : -1, e->position());
        }
        e->accept();
        return;
    }
    if (e->modifiers() & Qt::ShiftModifier) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - e->angleDelta().y());
        e->accept();
        return;
    }
    if (!e->pixelDelta().isNull()) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - e->pixelDelta().x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - e->pixelDelta().y());
    } else {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - e->angleDelta().x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - e->angleDelta().y());
    }
    e->accept();
}

bool View::touch(QTouchEvent* e) {
    const auto pts = e->points();
    if (e->type() == QEvent::TouchCancel) {
        drag_ = Drag::None;
        touching_ = pinching_ = false;
        return true;
    }
    if (pts.size() >= 2) {
        if (!pinching_) {
            drag_ = Drag::None;
            strokePage_ = -1;
            touching_ = false;
            pinching_ = true;
            pinchDist_ = 0;
        }
        const QPointF a = pts[0].position(), b = pts[1].position(), mid = (a + b) / 2;
        const double dist = std::hypot((a - b).x(), (a - b).y());
        if (pinchDist_ > 0 && dist > 4) {
            fit_ = Fit::None;
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - int(mid.x() - pinchMid_.x()));
            verticalScrollBar()->setValue(verticalScrollBar()->value() - int(mid.y() - pinchMid_.y()));
            if (qAbs(dist - pinchDist_) > .5) setZoom(zoom_ * dist / pinchDist_, mid);
        }
        pinchDist_ = dist;
        pinchMid_ = mid;
    } else if (pts.size() == 1 && !pinching_) {
        const QPointF at = pts[0].position();
        if (e->type() == QEvent::TouchBegin) {
            touching_ = true;
            setFocus();
            if (tool_ == Tool::Select || tool_ == Tool::Hand) {
                // a finger moves the pages; a tap chooses
                press_ = last_ = at;
                moved_ = false;
                pressPage_ = pageAt(at);
                drag_ = Drag::Pan;
                panFrom_ = QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value());
            } else {
                press(at, Qt::LeftButton, e->modifiers(), 1);
            }
        } else if (touching_ && e->type() == QEvent::TouchUpdate) {
            move(at, e->modifiers());
        }
    }
    if (e->type() == QEvent::TouchEnd) {
        if (!pinching_ && touching_) {
            const QPointF at = pts.isEmpty() ? hover_ : pts[0].position();
            if (drag_ == Drag::Pan && !moved_) {
                drag_ = Drag::None;
                press(at, Qt::LeftButton, e->modifiers(), 1);
            }
            release(at, e->modifiers());
        }
        touching_ = pinching_ = false;
    }
    e->accept();
    return true;
}

bool View::viewportEvent(QEvent* e) {
    switch (e->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel: return touch(static_cast<QTouchEvent*>(e));
    case QEvent::Leave:
        if (tool_ == Tool::Eraser || tool_ == Tool::Place) viewport()->update();
        emit hovered({});
        break;
    default: break;
    }
    return QAbstractScrollArea::viewportEvent(e);
}

void View::focusOutEvent(QFocusEvent* e) {
    space_ = false;
    QAbstractScrollArea::focusOutEvent(e);
}

bool View::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (o == editor_) {
            if (k->key() == Qt::Key_Escape || (k->key() == Qt::Key_Return && k->modifiers() & Qt::ControlModifier)) {
                finishEditing();
                setFocus();
                return true;
            }
        } else if (o == fieldEditor_) {
            if (k->key() == Qt::Key_Escape) {
                closeField(false);
                setFocus();
                return true;
            }
            if (k->key() == Qt::Key_Tab || k->key() == Qt::Key_Backtab) {
                closeField(true);
                nextField(k->key() == Qt::Key_Tab ? 1 : -1);
                return true;
            }
            if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && qobject_cast<QLineEdit*>(o)) {
                closeField(true);
                setFocus();
                return true;
            }
        } else if (comment_ && k->key() == Qt::Key_Escape) {
            finishEditing();
            setFocus();
            return true;
        }
    }
    if (e->type() == QEvent::ShortcutOverride && (o == editor_ || o == fieldEditor_)) {
        // keys for what is written belong there
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Tab || k->key() == Qt::Key_Escape) {
            e->accept();
            return true;
        }
    }
    if (e->type() == QEvent::FocusOut && o == fieldEditor_) {
        const auto why = static_cast<QFocusEvent*>(e)->reason();
        if (why != Qt::PopupFocusReason && why != Qt::ActiveWindowFocusReason) QMetaObject::invokeMethod(this, [this] { closeField(true); }, Qt::QueuedConnection);
    }
    return QAbstractScrollArea::eventFilter(o, e);
}

void View::keyPressEvent(QKeyEvent* e) {
    const bool plain = !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
    auto scroll = [this](int by) { verticalScrollBar()->setValue(verticalScrollBar()->value() + by); };
    switch (e->key()) {
    case Qt::Key_Escape:
        if (drag_ != Drag::None) {
            const bool undoIt = pushed_;
            drag_ = Drag::None;
            strokePage_ = -1;
            band_ = {};
            if (undoIt) undo();
            viewport()->update();
        } else if (cropPage_ >= 0) cancelCrop();
        else if (!sel_.isEmpty()) select({});
        else if (hasTextSelection()) clearTextSelection();
        else if (tool_ != Tool::Select) setTool(Tool::Select);
        else return e->ignore();
        return;
    case Qt::Key_Delete:
    case Qt::Key_Backspace: return deleteSelection();
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (cropPage_ >= 0) return applyCrop(false);
        if (sel_.size() == 1) {
            const Mark* m = mark(sel_[0]);
            if (m && m->kind == Mark::Text) return editText(m->id);
            if (m && m->kind != Mark::Link) return editComment(m->id);
        }
        return;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        if (hasForm()) return nextField(e->key() == Qt::Key_Tab ? 1 : -1);
        break;
    case Qt::Key_Space:
        if (!e->isAutoRepeat() && tool_ != Tool::Select) {
            space_ = true;
            updateCursor(hover_);
        } else if (tool_ == Tool::Select) {
            scroll((e->modifiers() & Qt::ShiftModifier ? -1 : 1) * (viewport()->height() - 60));
        }
        return;
    case Qt::Key_PageDown: return scroll(viewport()->height() - 40);
    case Qt::Key_PageUp: return scroll(-(viewport()->height() - 40));
    case Qt::Key_Home: return goTo(0);
    case Qt::Key_End: return goTo(pageCount() - 1);
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down: {
        const QPointF d(e->key() == Qt::Key_Left ? -1 : e->key() == Qt::Key_Right ? 1 : 0, e->key() == Qt::Key_Up ? -1 : e->key() == Qt::Key_Down ? 1 : 0);
        if (e->modifiers() & Qt::AltModifier && e->key() == Qt::Key_Left) return goBack();
        if (!sel_.isEmpty() && !readOnly) {
            const double by = e->modifiers() & Qt::ShiftModifier ? 10 : 1;
            const bool joined = e->isAutoRepeat();
            const State was = state_;
            if (joined) version_ = ++lastVersion_;
            else push();
            for (int i = 0; i < state_.pages.size(); ++i) {
                const QTransform inv = localTransform(state_.pages[i]).inverted();
                const QPointF v = inv.map(d * by) - inv.map(QPointF(0, 0));
                for (Mark& m : state_.pages[i].marks)
                    if (sel_.contains(m.id) && m.kind != Mark::Kept && !m.onText()) moveBy(&m, v);
            }
            return after(was);
        }
        if (d.y()) return scroll(int(d.y()) * 60);
        if (horizontalScrollBar()->maximum() > 0) return horizontalScrollBar()->setValue(horizontalScrollBar()->value() + int(d.x()) * 60);
        return goTo(current_ + int(d.x()) * (twoUp_ ? 2 : 1), -1, false);
    }
    default: break;
    }
    if (plain && !readOnly) {
        static const QHash<int, Tool> keys = {{Qt::Key_V, Tool::Select}, {Qt::Key_H, Tool::Hand}, {Qt::Key_B, Tool::Pen}, {Qt::Key_M, Tool::Highlight}, {Qt::Key_U, Tool::Underline}, {Qt::Key_S, Tool::Strike},
                                              {Qt::Key_E, Tool::Eraser}, {Qt::Key_T, Tool::Text}, {Qt::Key_N, Tool::Note}, {Qt::Key_R, Tool::Rect}, {Qt::Key_O, Tool::Oval}, {Qt::Key_L, Tool::Line}, {Qt::Key_A, Tool::Arrow}};
        if (keys.contains(e->key())) return setTool(keys.value(e->key()));
    }
    e->ignore();
}

void View::keyReleaseEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat() && space_) {
        space_ = false;
        updateCursor(hover_);
        return;
    }
    QAbstractScrollArea::keyReleaseEvent(e);
}

void View::contextMenuEvent(QContextMenuEvent* e) {
    finishEditing();
    const QPointF at = viewport()->mapFromGlobal(e->globalPos());
    const int i = pageAt(at);
    if (e->reason() == QContextMenuEvent::Mouse && i >= 0) {
        const QPointF p = toPage(i, at);
        quint64 id = markAt(i, p);
        if (!id && !hasTextSelection()) id = markAt(i, p, true);
        if (!id && !hasTextSelection()) adoptAt(i, p, &id);
        if (id) {
            if (!sel_.contains(id)) select({id});
        } else {
            select({});
        }
        current_ = i;
        emit viewChanged();
    }
    hover_ = at;
    emit menuWanted(e->globalPos());
}

// ---------------------------------------------------------------- dropping, copying
void View::dragEnterEvent(QDragEnterEvent* e) {
    const auto* m = e->mimeData();
    bool pictures = !readOnly && (m->hasImage() || m->hasUrls());
    for (const QUrl& u : m->urls()) pictures = pictures && QStringList{"png", "jpg", "jpeg", "bmp", "webp", "gif"}.contains(QFileInfo(u.toLocalFile()).suffix().toLower());
    if (pictures) e->acceptProposedAction();
    else e->ignore();
}

void View::dropEvent(QDropEvent* e) {
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile()) files << u.toLocalFile();
    const QPointF at = viewport()->mapFromGlobal(mapToGlobal(e->position().toPoint()));
    if (files.isEmpty()) {
        const QImage img = qvariant_cast<QImage>(e->mimeData()->imageData());
        if (!img.isNull()) pasteImage(img, at);
        e->acceptProposedAction();
        return;
    }
    e->acceptProposedAction();
    for (const QString& f : std::as_const(files)) {
        QImageReader r(f);
        r.setAutoTransform(true);
        pasteImage(r.read(), at);
    }
}

void View::copy(bool cut) {
    if (!sel_.isEmpty()) {
        clipboard.clear();
        QString said;
        for (const PageState& p : std::as_const(state_.pages))
            for (const Mark& m : p.marks)
                if (sel_.contains(m.id) && m.kind != Mark::Kept) {
                    clipboard << m;
                    if (m.kind == Mark::Text) said += (said.isEmpty() ? "" : "\n") + m.text;
                }
        if (clipboard.isEmpty()) return;
        auto* d = new QMimeData;
        d->setData(MIME, "1");
        if (!said.isEmpty()) d->setText(said);
        if (clipboard.size() == 1 && clipboard[0].kind == Mark::Picture) d->setImageData(pictureOf(clipboard[0].image));
        QApplication::clipboard()->setMimeData(d);
        if (cut) deleteSelection();
        return;
    }
    if (!hasTextSelection()) return;
    if (!mayCopy) return emit message(tx("This PDF doesn't allow its text to be copied."));
    QApplication::clipboard()->setText(selectedText());
}

void View::paste() {
    if (readOnly) return emit message(tx("This PDF doesn't allow changes."));
    const QMimeData* d = QApplication::clipboard()->mimeData();
    if (!d) return;
    if (d->hasFormat(MIME) && !clipboard.isEmpty()) {
        const int i = current_;
        QRectF b;
        for (const Mark& m : std::as_const(clipboard)) b = b.isNull() ? bounds(m) : b.united(bounds(m));
        // beside where it was, if that is seen; else in the middle of what is
        QPointF by(12, 12);
        const QRectF seen = pageTransform(i).inverted().mapRect(QRectF(viewport()->rect())).intersected(state_.pages[i].seen());
        if (!seen.intersects(b.translated(by))) by = seen.center() - b.center();
        QVector<quint64> ids;
        change([&](State& s) {
            for (Mark m : std::as_const(clipboard)) {
                m.id = freshId();
                moveBy(&m, by);
                ids << m.id;
                s.pages[i].marks << m;
            }
        });
        for (Mark& m : clipboard) moveBy(&m, by);
        setTool(Tool::Select);
        return select(ids);
    }
    if (d->hasImage()) return pasteImage(qvariant_cast<QImage>(d->imageData()));
    if (d->hasUrls()) {
        QStringList files;
        for (const QUrl& u : d->urls())
            if (u.isLocalFile()) files << u.toLocalFile();
        if (!files.isEmpty()) return emit filesDropped(files, current_ + 1);
    }
    const QString said = d->text().trimmed();
    if (said.isEmpty()) return;
    const int i = current_;
    const QRectF seen = pageTransform(i).inverted().mapRect(QRectF(viewport()->rect())).intersected(state_.pages[i].seen());
    Mark m;
    m.kind = Mark::Text;
    const Style& s = styleOf(Tool::Text);
    m.color = s.color;
    m.fill = s.fill;
    m.font = s.font;
    m.size = s.size;
    m.bold = s.bold;
    m.italic = s.italic;
    m.align = s.align;
    m.frame = s.frame;
    m.width = s.width;
    m.text = said.left(20000);
    m.angle = -state_.pages[i].rotate;
    const double w = qMin(textWidth(m), state_.pages[i].size.width() * .7);
    const double h = textHeight(m, w);
    m.box = QRectF(seen.center().x() - w / 2, seen.center().y() - h / 2, w, h);
    setTool(Tool::Select);
    addMark(i, m);
}

void View::pasteImage(const QImage& img, QPointF at) {
    if (readOnly || img.isNull()) return;
    int i = current_;
    QPointF c;
    if (at.x() >= 0) {
        i = qMax(0, pageAt(at, true));
        c = toPage(i, at);
    } else {
        c = pageTransform(i).inverted().mapRect(QRectF(viewport()->rect())).intersected(state_.pages[i].seen()).center();
    }
    Mark m;
    m.kind = Mark::Picture;
    m.image = Doc::pngOrJpeg(img);
    QSizeF s = QSizeF(img.size()) * (72. / 96);
    const QSizeF room = state_.pages[i].shown() * .7;
    if (s.width() > room.width() || s.height() > room.height()) s.scale(room, Qt::KeepAspectRatio);
    m.box = QRectF(c.x() - s.width() / 2, c.y() - s.height() / 2, s.width(), s.height());
    m.angle = -state_.pages[i].rotate;
    setTool(Tool::Select);
    addMark(i, m);
}

void View::selectAll() {
    if (tool_ != Tool::Select) setTool(Tool::Select);
    if (!sel_.isEmpty() || !pageHasText(current_)) {
        QVector<quint64> ids;
        for (const Mark& m : state_.pages.value(current_).marks) ids << m.id;
        return select(ids);
    }
    selectAllText();
}
}  // namespace pdf
