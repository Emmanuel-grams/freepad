#include "pdfview.h"

#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <algorithm>
#include <cmath>

#include "../i18n.h"
#include "../theme.h"

using theme::t;

namespace pdf {
namespace {
constexpr double PT = 96. / 72;  // pixels a point has at 100 %
constexpr double MARGIN = 18, GAP = 14;
constexpr double MOST = 5.5e6;   // pixels of a page's picture; more than that only of what is seen
constexpr int THUMB = 1, DETAIL = 2, BASE = 0;
}  // namespace

QString View::author;

View::View(QWidget* parent) : QAbstractScrollArea(parent) {
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setAcceptDrops(true);
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_AcceptTouchEvents);
    viewport()->setAcceptDrops(true);
    viewport()->setAutoFillBackground(false);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    shotTimer_.setSingleShot(true);
    shotTimer_.setInterval(25);
    connect(&shotTimer_, &QTimer::timeout, this, &View::requestShots);
    scrollTimer_.setInterval(30);
    connect(&scrollTimer_, &QTimer::timeout, this, &View::autoScroll);
    connect(&reader_, &TextReader::ready, this, &View::gotText);
    connect(&render_, &Renderer::done, this, [this](quint64 id, const QImage& raw) {
        if (!jobs_.contains(id)) return;
        const auto [page, what] = jobs_.take(id);
        const int i = state_.indexOf(page);
        if (i < 0) return;
        const QImage img = turned(state_.pages[i], raw);
        if (what == THUMB) {
            thumbs_.insert(page, img);
            thumbWant_.remove(page);
            emit thumbReady(page);
            return;
        }
        Shot& s = shots_[page];
        if (what == DETAIL) {
            if (s.detailJob != id) return;
            s.detailJob = 0;
            s.detail = img;
            s.detailPart = s.detailWant;
        } else {
            if (s.job != id) return;
            s.job = 0;
            s.base = img;
            s.stale = s.failed = false;
        }
        viewport()->update(pageRect(i).toAlignedRect().adjusted(-2, -2, 2, 2));
        shotTimer_.start();
    });
    connect(&render_, &Renderer::failed, this, [this](quint64 id) {
        if (!jobs_.contains(id)) return;
        const auto [page, what] = jobs_.take(id);
        if (what == THUMB) {
            thumbWant_.remove(page);
            return;
        }
        Shot& s = shots_[page];
        if (what == DETAIL) {
            s.detailJob = 0;
        } else {
            s.job = 0;
            s.failed = true;
            s.stale = false;
        }
        viewport()->update();
    });
    connect(theme::notifier(), &theme::Notifier::changed, this, [this] { viewport()->update(); });
}

View::~View() { finishEditing(); }

Style& View::styleOf(Tool t) {
    static QHash<int, Style> all = [] {
        QHash<int, Style> h;
        auto& hl = h[int(Tool::Highlight)];
        hl.color = QColor(255, 224, 77);
        hl.width = 14;
        h[int(Tool::Underline)].color = QColor(46, 160, 67);
        h[int(Tool::Strike)].color = QColor(220, 40, 40);
        h[int(Tool::Squiggly)].color = QColor(220, 40, 40);
        h[int(Tool::Pen)].color = QColor(28, 80, 200);
        auto& m = h[int(Tool::Marker)];
        m.color = QColor(255, 224, 77);
        m.width = 14;
        auto& x = h[int(Tool::Text)];
        x.color = QColor(20, 20, 20);
        x.width = 1;
        h[int(Tool::Note)].color = QColor(255, 209, 71);
        h[int(Tool::Cover)].fill = QColor();
        return h;
    }();
    // the ones for lines share theirs with none
    return all[int(t)];
}

// ---------------------------------------------------------------- the document
void View::setDoc(std::shared_ptr<Doc> d, bool modified) {
    finishEditing();
    doc_ = std::move(d);
    state_ = doc_ ? doc_->first : State();
    undo_.clear();
    redo_.clear();
    version_ = ++lastVersion_;
    saved_ = modified ? -1 : version_;
    shots_.clear();
    jobs_.clear();
    thumbs_.clear();
    thumbWant_.clear();
    texts_.clear();
    wordTexts_.clear();
    textOrder_.clear();
    others_.clear();
    links_.clear();
    looks_.clear();
    fieldLooks_.clear();
    places_.clear();
    hits_.clear();
    sel_.clear();
    searchWaits_.clear();
    searchLeft_ = 0;
    anchor_ = head_ = {};
    crop_ = {};
    cropPage_ = -1;
    current_ = 0;
    if (doc_) {
        reader_.setSources(doc_->sources);
        const bool change = doc_->may(4), comment = change || doc_->may(6);
        mayComment = comment;
        mayFill = comment || doc_->may(9);
        mayPages = change || doc_->may(11);
        mayCopy = doc_->may(5);
        readOnly = !comment;
        tellFiles();
    }
    updateFit();
    layoutPages();
    verticalScrollBar()->setValue(0);
    emit changed();
    emit pagesChanged();
    emit selectionChanged();
    emit viewChanged();
    viewport()->update();
}

void View::push() {
    undo_ << Snap{state_, version_};
    if (undo_.size() > 200) undo_.removeFirst();
    redo_.clear();
    version_ = ++lastVersion_;
}

void View::change(const std::function<void(State&)>& f) {
    const State was = state_;
    push();
    f(state_);
    after(was);
}

void View::undo() {
    finishEditing();
    if (undo_.isEmpty()) return;
    const State was = state_;
    redo_ << Snap{state_, version_};
    const Snap s = undo_.takeLast();
    state_ = s.s;
    version_ = s.version;
    lastInk_ = 0;
    after(was);
}

void View::redo() {
    finishEditing();
    if (redo_.isEmpty()) return;
    const State was = state_;
    undo_ << Snap{state_, version_};
    const Snap s = redo_.takeLast();
    state_ = s.s;
    version_ = s.version;
    after(was);
}

// what was changed is seen
void View::after(const State& was) {
    bool pages = was.pages.size() != state_.pages.size();
    QHash<quint64, int> before;
    for (int i = 0; i < was.pages.size(); ++i) before.insert(was.pages[i].id, i);
    for (int i = 0; i < state_.pages.size(); ++i) {
        const PageState& p = state_.pages[i];
        const int k = before.value(p.id, -1);
        if (k != i) pages = true;
        if (k < 0) continue;
        const PageState& q = was.pages[k];
        if (q.rotate != p.rotate || q.crop != p.crop || !q.sameBase(p)) {
            pages = true;
            thumbs_.remove(p.id);
            if (q.crop == p.crop && q.sameBase(p) && shots_.contains(p.id)) {
                Shot& s = shots_[p.id];
                s.base = s.base.transformed(QTransform().rotate(p.rotate - q.rotate));
                s.detail = {};
                s.stale = true;
                s.job = s.detailJob = 0;
            } else {
                shots_.remove(p.id);
            }
        }
        if (q.words.size() != p.words.size()) wordTexts_.remove(p.id);
    }
    // what isn't there any more isn't chosen
    const auto gone = sel_.removeIf([this](quint64 id) { return !mark(id); });
    if (doc_ && state_.pages.size() != was.pages.size()) reader_.setSources(doc_->sources);
    tellFiles();
    if (pages) {
        clearTextSelection();
        const QPointF at = viewPlace();
        updateFit();
        layoutPages();
        if (at.x() >= state_.pages.size()) goTo(int(state_.pages.size()) - 1, -1, false);
        emit pagesChanged();
    }
    if (gone) emit selectionChanged();
    placeEditors();
    updateCurrent();
    viewport()->update();
    shotTimer_.start();
    emit changed();
}

// which files the pictures come from: without what is painted here
void View::tellFiles() {
    if (!doc_) return;
    for (int k = 0; k < doc_->sources.size(); ++k) {
        auto& s = doc_->sources[k];
        const QString now = s->shown ? s->shown->path : QString();
        const QString file = doc_->shownFile(k, state_);
        render_.setFile(k, file, s->shownPassword);
        if (!now.isNull() && now != file) {
            for (auto& p : state_.pages)
                if (p.src == k && shots_.contains(p.id)) {
                    shots_[p.id].stale = true;
                    shots_[p.id].detailZoom = 0;
                    thumbs_.remove(p.id);
                }
        } else if (now.isNull() && s->shown) {
            for (auto& p : state_.pages)
                if (p.src == k && shots_.contains(p.id)) {
                    shots_[p.id].stale = true;
                    shots_[p.id].detailZoom = 0;
                }
        }
    }
    shotTimer_.start();
}

// ---------------------------------------------------------------- layout
void View::updateFit() {
    if (fit_ == Fit::None || state_.pages.isEmpty()) return;
    double w = 1, h = 1;
    if (fit_ == Fit::Width) {
        for (int i = 0; i < state_.pages.size(); i += twoUp_ ? 2 : 1) {
            double x = state_.pages[i].shown().width();
            if (twoUp_ && i + 1 < state_.pages.size()) x += state_.pages[i + 1].shown().width();
            w = qMax(w, x);
        }
    } else {
        const int i = qBound(0, twoUp_ ? current_ / 2 * 2 : current_, int(state_.pages.size()) - 1);
        w = state_.pages[i].shown().width();
        h = state_.pages[i].shown().height();
        if (twoUp_ && i + 1 < state_.pages.size()) {
            w += state_.pages[i + 1].shown().width();
            h = qMax(h, state_.pages[i + 1].shown().height());
        }
    }
    const double room = viewport()->width() - 2 * MARGIN - (twoUp_ ? GAP : 0);
    double z = room / (w * PT);
    if (fit_ == Fit::Page) z = qMin(z, (viewport()->height() - 2 * MARGIN - above_) / (h * PT));
    zoom_ = qBound(.08, z, 8.);
}

void View::layoutPages() {
    rects_.clear();
    const double k = zoom_ * PT;
    double y = MARGIN + above_, widest = 0;
    const int n = int(state_.pages.size());
    rects_.reserve(n);
    // how wide it gets
    for (int i = 0; i < n; i += twoUp_ ? 2 : 1) {
        double x = state_.pages[i].shown().width() * k;
        if (twoUp_ && i + 1 < n) x += GAP + state_.pages[i + 1].shown().width() * k;
        widest = qMax(widest, x);
    }
    size_.setWidth(qMax<double>(widest + 2 * MARGIN, viewport()->width()));
    for (int i = 0; i < n; i += twoUp_ ? 2 : 1) {
        const QSizeF a = state_.pages[i].shown() * k;
        if (twoUp_ && i + 1 < n) {
            const QSizeF b = state_.pages[i + 1].shown() * k;
            const double h = qMax(a.height(), b.height()), x = (size_.width() - a.width() - b.width() - GAP) / 2;
            rects_ << QRectF(QPointF(x, y + (h - a.height()) / 2), a) << QRectF(QPointF(x + a.width() + GAP, y + (h - b.height()) / 2), b);
            y += h + GAP;
        } else {
            rects_ << QRectF(QPointF((size_.width() - a.width()) / 2, y), a);
            y += a.height() + GAP;
        }
    }
    size_.setHeight(y - GAP + MARGIN);
    if (size_.height() < viewport()->height()) {
        const double d = (viewport()->height() - size_.height()) / 2;
        for (QRectF& r : rects_) r.translate(0, d);
        size_.setHeight(viewport()->height());
    }
    auto* v = verticalScrollBar();
    auto* h = horizontalScrollBar();
    v->setPageStep(viewport()->height());
    v->setSingleStep(48);
    v->setRange(0, qMax(0, int(std::ceil(size_.height())) - viewport()->height()));
    h->setPageStep(viewport()->width());
    h->setSingleStep(48);
    h->setRange(0, qMax(0, int(std::ceil(size_.width() - .5)) - viewport()->width()));
    shotTimer_.start();
}

QRectF View::pageRect(int i) const {
    if (i < 0 || i >= rects_.size()) return {};
    return rects_[i].translated(-horizontalScrollBar()->value(), -verticalScrollBar()->value());
}

QTransform View::localTransform(const PageState& p) const {
    const QRectF s = p.seen();
    const QTransform to = QTransform::fromTranslate(-s.left(), -s.top());
    switch (p.rotate) {
    case 90: return to * QTransform(0, 1, -1, 0, s.height(), 0);
    case 180: return to * QTransform(-1, 0, 0, -1, s.width(), s.height());
    case 270: return to * QTransform(0, -1, 1, 0, 0, s.width());
    default: return to;
    }
}

QTransform View::pageTransform(int i) const {
    if (i < 0 || i >= rects_.size()) return {};
    const QRectF r = pageRect(i);
    const double k = zoom_ * PT;
    return localTransform(state_.pages[i]) * QTransform::fromScale(k, k) * QTransform::fromTranslate(r.left(), r.top());
}

QPointF View::toPage(int i, QPointF v) const { return pageTransform(i).inverted().map(v); }

int View::pageAt(QPointF v, bool nearest) const {
    const double y = v.y() + verticalScrollBar()->value();
    // the first that ends below it
    auto it = std::lower_bound(rects_.begin(), rects_.end(), y, [](const QRectF& r, double at) { return r.bottom() < at; });
    int i = int(it - rects_.begin());
    if (twoUp_) i = qMax(0, i / 2 * 2 - 2);
    int best = -1;
    double least = 1e18;
    for (int k = i; k < rects_.size() && k < i + 5; ++k) {
        const QRectF r = pageRect(k);
        if (r.contains(v)) return k;
        const double dx = qMax(0., qMax(r.left() - v.x(), v.x() - r.right())), dy = qMax(0., qMax(r.top() - v.y(), v.y() - r.bottom()));
        if (dx + dy < least) {
            least = dx + dy;
            best = k;
        }
    }
    if (nearest && best < 0 && !rects_.isEmpty()) best = int(rects_.size()) - 1;
    return nearest ? best : -1;
}

void View::updateCurrent() {
    const int was = current_;
    const QPointF mid(viewport()->width() / 2., viewport()->height() / 3.);
    const int i = pageAt(mid, true);
    if (i >= 0) current_ = i;
    if (verticalScrollBar()->value() >= verticalScrollBar()->maximum() && verticalScrollBar()->maximum() > 0 && !rects_.isEmpty()) current_ = qMax(current_, pageAt(QPointF(mid.x(), viewport()->height() - 4), true));
    if (current_ != was) emit viewChanged();
}

void View::setZoom(double z, QPointF around) {
    z = qBound(.08, z, 16.);
    if (around.x() < 0) around = QPointF(viewport()->width() / 2., viewport()->height() / 2.);
    // what is there stays there
    const int i = pageAt(around, true);
    QPointF part(.5, .5);
    if (i >= 0) {
        const QRectF r = pageRect(i);
        part = QPointF((around.x() - r.left()) / qMax(1., r.width()), (around.y() - r.top()) / qMax(1., r.height()));
    }
    zoom_ = z;
    layoutPages();
    if (i >= 0) {
        const QRectF r = rects_[i];
        horizontalScrollBar()->setValue(int(std::lround(r.left() + part.x() * r.width() - around.x())));
        verticalScrollBar()->setValue(int(std::lround(r.top() + part.y() * r.height() - around.y())));
    }
    placeEditors();
    updateCurrent();
    viewport()->update();
    emit viewChanged();
}

void View::setFit(Fit f) {
    fit_ = f;
    if (f == Fit::None) return;
    const QPointF at = viewPlace();
    updateFit();
    layoutPages();
    setViewPlace(f == Fit::Page ? QPointF(current_, 0) : at);
    placeEditors();
    viewport()->update();
    emit viewChanged();
}

void View::zoomStep(int by, QPointF around) {
    static const double steps[] = {.1, .15, .25, .33, .5, .67, .75, .9, 1, 1.1, 1.25, 1.5, 1.75, 2, 2.5, 3, 4, 5, 6, 8, 12, 16};
    fit_ = Fit::None;
    double z = zoom_;
    for (; by > 0; --by)
        for (double s : steps)
            if (s > z * 1.01) {
                z = s;
                break;
            }
    for (; by < 0; ++by)
        for (int i = int(std::size(steps)) - 1; i >= 0; --i)
            if (steps[i] < z / 1.01) {
                z = steps[i];
                break;
            }
    setZoom(z, around);
}

void View::setTwoUp(bool on) {
    if (twoUp_ == on) return;
    const QPointF at = viewPlace();
    twoUp_ = on;
    updateFit();
    layoutPages();
    setViewPlace(at);
    viewport()->update();
    emit viewChanged();
}

void View::setDarkPages(bool on) {
    dark_ = on;
    viewport()->update();
    emit viewChanged();
}

void View::showFields(bool on) {
    fieldsShown_ = on;
    viewport()->update();
}

void View::setRoomAbove(int px) {
    if (above_ == px) return;
    const int d = px - above_, was = verticalScrollBar()->value();
    above_ = px;
    layoutPages();
    // at the very top, the top stays to be seen
    verticalScrollBar()->setValue(was == 0 && d > 0 ? 0 : qMax(0, was + d));
    viewport()->update();
}

QSizeF View::contentsAt100() const {
    if (state_.pages.isEmpty()) return {600, 800};
    return state_.pages[0].shown() * PT + QSizeF(2 * MARGIN + 20, 2 * MARGIN);
}

QPointF View::viewPlace() const {
    if (rects_.isEmpty()) return {};
    const double y = verticalScrollBar()->value();
    for (int i = 0; i < rects_.size(); ++i)
        if (rects_[i].bottom() + GAP > y) return QPointF(i, (y - rects_[i].top()) / qMax(1., rects_[i].height()));
    return QPointF(rects_.size() - 1, 0);
}

void View::setViewPlace(QPointF p) {
    if (rects_.isEmpty()) return;
    const QRectF r = rects_[qBound(0, int(p.x()), int(rects_.size()) - 1)];
    // the top of a page is seen with what is above it, under what floats there
    verticalScrollBar()->setValue(int(std::lround(p.y() <= 0 ? r.top() - MARGIN - above_ : r.top() + p.y() * r.height())));
    updateCurrent();
}

void View::goTo(int page, double y, bool remember) {
    if (page < 0 || page >= rects_.size()) return;
    if (remember) {
        const QPointF now = viewPlace();
        if (places_.isEmpty() || places_.last() != now) places_ << now;
        if (places_.size() > 100) places_.removeFirst();
    }
    double top = rects_[page].top() - MARGIN - above_ + 4;
    if (y >= 0) {
        const PageState& p = state_.pages[page];
        const QPointF q = localTransform(p).map(QPointF(p.seen().left(), y));
        top = rects_[page].top() + q.y() * zoom_ * PT - 30 - above_;
        if (p.rotate % 180) top = rects_[page].top() - MARGIN - above_ + 4;
    }
    verticalScrollBar()->setValue(int(std::lround(top)));
    updateCurrent();
    if (current_ != page && pageRect(page).intersects(QRectF(viewport()->rect()))) {
        current_ = page;
        emit viewChanged();
    }
}

void View::goBack() {
    if (places_.isEmpty()) return;
    setViewPlace(places_.takeLast());
    emit viewChanged();
}

void View::resizeEvent(QResizeEvent* e) {
    QAbstractScrollArea::resizeEvent(e);
    const QPointF at = viewPlace();
    updateFit();
    layoutPages();
    if (fit_ != Fit::None) setViewPlace(at);
    placeEditors();
    updateCurrent();
    if (fit_ != Fit::None) emit viewChanged();
}

void View::scrollContentsBy(int, int) {
    placeEditors();
    updateCurrent();
    viewport()->update();
    shotTimer_.start();
}

// ---------------------------------------------------------------- pictures
QRectF View::filePart(const PageState& p, const QRectF& shown) const {
    const Sheet& sh = doc_->sources[p.src]->sheets[p.sheet];
    const QSizeF s = p.shown();
    const QRectF pts(shown.left() * s.width(), shown.top() * s.height(), shown.width() * s.width(), shown.height() * s.height());
    const QRectF in = localTransform(p).inverted().mapRect(pts);
    PageState file = p;
    file.crop = {};
    file.rotate = sh.rotate;
    const QSizeF fs = file.shown();
    const QRectF q = localTransform(file).mapRect(in);
    QRectF r(q.left() / fs.width(), q.top() / fs.height(), q.width() / fs.width(), q.height() / fs.height());
    r = r.intersected(QRectF(0, 0, 1, 1));
    if (r.width() > .9995 && r.height() > .9995) r = QRectF(0, 0, 1, 1);
    return r;
}

quint64 View::ask(const PageState& p, const QRectF& shown, QSize size, int urgent) {
    const int by = p.rotate - doc_->sources[p.src]->sheets[p.sheet].rotate;
    return render_.ask(p.src, p.sheet, filePart(p, shown), by % 180 ? size.transposed() : size, urgent);
}

QImage View::turned(const PageState& p, const QImage& img) const {
    if (p.src < 0) return img;
    const int by = ((p.rotate - doc_->sources[p.src]->sheets[p.sheet].rotate) % 360 + 360) % 360;
    return by ? img.transformed(QTransform().rotate(by)) : img;
}

void View::requestShots() {
    if (!doc_ || rects_.isEmpty()) return;
    const QRectF view(QPointF(0, 0), QSizeF(viewport()->size()));
    const QRectF round = view.adjusted(0, -view.height() * .7, 0, view.height() * .7);
    const double dpr = devicePixelRatioF();
    QSet<quint64> needed;
    if (isVisible())
        for (int i = 0; i < rects_.size(); ++i) {
            const QRectF r = pageRect(i);
            if (r.top() > round.bottom()) break;
            if (!r.intersects(round)) continue;
            const PageState& p = state_.pages[i];
            if (p.src < 0) continue;
            needed << p.id;
            const bool seen = r.intersects(view);
            Shot& s = shots_[p.id];
            QSizeF full = r.size() * dpr;
            const double k = qMin(1., std::sqrt(MOST / (full.width() * full.height())));
            const QSize want = (full * k).toSize().expandedTo({1, 1});
            if (s.failed) continue;
            if (s.base.size() != want || s.stale) {
                if (!s.job || s.want != want) {
                    if (s.job) {
                        render_.cancel(s.job);
                        jobs_.remove(s.job);
                    }
                    s.want = want;
                    s.stale = false;
                    s.job = ask(p, QRectF(0, 0, 1, 1), want, i == current_ ? 100 : seen ? 60 : 20);
                    jobs_.insert(s.job, {p.id, BASE});
                }
            }
            if (k < 1 && seen) {
                // what is seen of it, sharp
                const QRectF in = r.intersected(view);
                QRectF part((in.left() - r.left()) / r.width(), (in.top() - r.top()) / r.height(), in.width() / r.width(), in.height() / r.height());
                if (s.detailZoom != zoom_ || s.detailWant.isNull() || !s.detailWant.adjusted(-1e-6, -1e-6, 1e-6, 1e-6).contains(part)) {
                    part = part.adjusted(-part.width() * .08, -part.height() * .08, part.width() * .08, part.height() * .08).intersected(QRectF(0, 0, 1, 1));
                    if (s.detailJob) {
                        render_.cancel(s.detailJob);
                        jobs_.remove(s.detailJob);
                    }
                    s.detailWant = part;
                    s.detailZoom = zoom_;
                    const QSize px(qMax(1, int(part.width() * full.width())), qMax(1, int(part.height() * full.height())));
                    s.detailJob = ask(p, part, px, 40);
                    jobs_.insert(s.detailJob, {p.id, DETAIL});
                }
            } else if (!s.detail.isNull()) {
                s.detail = {};
                s.detailWant = {};
            }
        }
    // the others aren't kept
    for (auto it = shots_.begin(); it != shots_.end();) {
        if (needed.contains(it.key())) {
            ++it;
            continue;
        }
        for (quint64 j : {it->job, it->detailJob})
            if (j) {
                render_.cancel(j);
                jobs_.remove(j);
            }
        it = shots_.erase(it);
    }
    // what is written there, for choosing it
    for (int i = 0; i < rects_.size(); ++i) {
        const QRectF r = pageRect(i);
        if (r.top() > view.bottom()) break;
        if (r.intersects(view)) text(i);
    }
}

QImage View::thumb(int i, int width) {
    if (i < 0 || i >= state_.pages.size()) return {};
    const PageState& p = state_.pages[i];
    const QSizeF s = p.shown();
    const double dpr = devicePixelRatioF();
    const QSize px = (QSizeF(width, width * s.height() / qMax(1., s.width())) * dpr).toSize().boundedTo(QSize(1200, 1600)).expandedTo({1, 1});
    QImage out;
    if (p.src < 0) {
        out = QImage(px, QImage::Format_RGB32);
        out.fill(Qt::white);
        if (!p.image.isEmpty()) {
            QPainter q(&out);
            q.setRenderHint(QPainter::SmoothPixmapTransform);
            q.setTransform(QTransform::fromScale(px.width() / s.width(), px.height() / s.height()));
            q.setTransform(localTransform(p), true);
            q.drawImage(QRectF({0, 0}, p.size), pictureOf(p.image));
        }
    } else {
        out = thumbs_.value(p.id);
        if (out.size() != px && !thumbWant_.contains(p.id)) {
            if (thumbs_.size() > 400) thumbs_.clear();
            thumbWant_.insert(p.id, px.width());
            jobs_.insert(ask(p, QRectF(0, 0, 1, 1), px, 5), {p.id, THUMB});
        }
    }
    if (out.isNull()) return out;
    const bool form = p.src == 0 && !state_.fields.isEmpty();
    if (!p.marks.isEmpty() || form) {
        out = out.convertToFormat(QImage::Format_RGB32);
        QPainter q(&out);
        q.setTransform(localTransform(p) * QTransform::fromScale(out.width() / s.width(), out.height() / s.height()));
        q.setRenderHint(QPainter::Antialiasing);
        if (form) paintFields(&q, i, false);
        for (const Mark& m : p.marks) paintMark(&q, m);
    }
    out.setDevicePixelRatio(dpr);
    return out;
}

QImage View::baseOf(int i) const { return i >= 0 && i < state_.pages.size() ? shots_.value(state_.pages[i].id).base : QImage(); }

QImage View::picture(int i, QSize size, bool marks) {
    if (i < 0 || i >= state_.pages.size() || size.isEmpty()) return {};
    return pictureOfPage(PageState(state_.pages[i]), size, marks);
}

QImage View::pictureOfPage(const PageState& p, QSize size, bool marks) {
    const QSizeF s = p.shown();
    QImage out(size, QImage::Format_RGB32);
    out.fill(Qt::white);
    if (p.src >= 0) {
        const int by = p.rotate - doc_->sources[p.src]->sheets[p.sheet].rotate;
        const QImage img = render_.now(p.src, p.sheet, filePart(p, QRectF(0, 0, 1, 1)), by % 180 ? size.transposed() : size);
        if (img.isNull()) return {};
        QPainter q(&out);
        q.drawImage(QRect({0, 0}, size), turned(p, img));
    }
    QPainter q(&out);
    q.setTransform(localTransform(p) * QTransform::fromScale(size.width() / s.width(), size.height() / s.height()));
    q.setRenderHint(QPainter::SmoothPixmapTransform);
    if (p.src < 0 && !p.image.isEmpty()) q.drawImage(QRectF({0, 0}, p.size), pictureOf(p.image));
    if (marks)
        for (const Mark& m : p.marks)
            if (m.kind != Mark::Link) pdf::paint(&q, m);
    if (p.src == 0)
        for (const Field& f : doc_->fields)
            if (state_.fields.contains(f.num))
                for (const auto& w : f.widgets)
                    if (w.page == p.sheet)
                        for (const Piece& x : fieldLook(f, w, state_.fields.value(f.num), !f.value.isEmpty() && f.value != "Off")) {
                            q.setPen(x.stroke.isValid() ? QPen(x.stroke, x.width) : QPen(Qt::NoPen));
                            q.setBrush(x.fill.isValid() ? QBrush(x.fill) : QBrush(Qt::NoBrush));
                            q.setRenderHint(QPainter::Antialiasing);
                            q.drawPath(x.path);
                        }
    return out;
}

// ---------------------------------------------------------------- painting
const QVector<Piece>& View::lookOf(const Mark& m) {
    auto it = looks_.find(m.id);
    if (it != looks_.end() && it->first == m) return it->second;
    if (looks_.size() > 1200) looks_.clear();
    return looks_.insert(m.id, {m, look(m)})->second;
}

const QVector<Piece>& View::lookOf(const Field& f, const Field::Widget& w) {
    const QString v = state_.fields.value(f.num);
    auto it = fieldLooks_.find(w.num);
    if (it != fieldLooks_.end() && it->first == v) return it->second;
    if (fieldLooks_.size() > 1200) fieldLooks_.clear();
    return fieldLooks_.insert(w.num, {v, fieldLook(f, w, v, !f.value.isEmpty() && f.value != "Off")})->second;
}

void View::paintMark(QPainter* p, const Mark& m) {
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    const double all = p->opacity();
    for (const Piece& x : lookOf(m)) {
        p->setOpacity(all * m.opacity);
        p->setCompositionMode(x.multiply ? QPainter::CompositionMode_Multiply : QPainter::CompositionMode_SourceOver);
        if (!x.image.isEmpty()) {
            const QImage& i = pictureOf(x.image);
            if (i.isNull()) continue;
            p->save();
            p->setTransform(x.at, true);
            p->drawImage(QRectF(0, 0, 1, 1), i);
            p->restore();
            continue;
        }
        p->setBrush(x.fill.isValid() ? QBrush(x.fill) : QBrush(Qt::NoBrush));
        p->setPen(x.stroke.isValid() && x.width > 0 ? QPen(x.stroke, x.width, Qt::SolidLine, x.round ? Qt::RoundCap : Qt::FlatCap, x.round ? Qt::RoundJoin : Qt::MiterJoin) : QPen(Qt::NoPen));
        p->drawPath(x.path);
    }
    p->restore();
}

void View::paintFields(QPainter* p, int i, bool tint) {
    const PageState& ps = state_.pages[i];
    if (ps.src != 0 || !doc_) return;
    for (const Field& f : std::as_const(doc_->fields)) {
        if (f.kind == Field::Button) continue;
        for (const auto& w : f.widgets) {
            if (w.page != ps.sheet || w.hidden) continue;
            const QRectF r = w.box;
            if (state_.fields.contains(f.num))
                for (const Piece& x : lookOf(f, w)) {
                    p->setPen(x.stroke.isValid() ? QPen(x.stroke, x.width, Qt::SolidLine, x.round ? Qt::RoundCap : Qt::FlatCap) : QPen(Qt::NoPen));
                    p->setBrush(x.fill.isValid() ? QBrush(x.fill) : QBrush(Qt::NoBrush));
                    p->drawPath(x.path);
                }
            if (tint && fieldsShown_ && mayFill && !f.readOnly && f.kind != Field::Sign) {
                p->setCompositionMode(QPainter::CompositionMode_Multiply);
                p->fillRect(r, f.required ? QColor(255, 226, 226) : QColor(222, 235, 255));
                p->setCompositionMode(QPainter::CompositionMode_SourceOver);
            }
        }
    }
}

void View::paintPage(QPainter* p, int i, const QRect& clip) {
    const PageState& ps = state_.pages[i];
    const QRectF r = pageRect(i);
    // on a desk, with a soft shadow
    for (int k = 3; k > 0; --k) {
        QColor c = t().shadow;
        c.setAlpha(14);
        p->fillRect(r.adjusted(-k, -k + 1, k, k + 1), c);
    }
    p->save();
    p->setClipRect(r.intersected(clip));
    p->fillRect(r, Qt::white);
    const QTransform tr = pageTransform(i);
    if (ps.src >= 0) {
        const auto it = shots_.constFind(ps.id);
        if (it != shots_.constEnd()) {
            if (!it->base.isNull()) {
                const double dpr = devicePixelRatioF();
                const bool exact = it->base.width() == int(std::lround(r.width() * dpr)) || qAbs(it->base.width() - r.width() * dpr) < 1;
                p->setRenderHint(QPainter::SmoothPixmapTransform, !exact);
                p->drawImage(exact ? QRectF(QPointF(std::round(r.left() * dpr) / dpr, std::round(r.top() * dpr) / dpr), QSizeF(it->base.size()) / dpr) : r, it->base);
            }
            if (!it->detail.isNull()) {
                const QRectF d(r.left() + it->detailPart.left() * r.width(), r.top() + it->detailPart.top() * r.height(), it->detailPart.width() * r.width(), it->detailPart.height() * r.height());
                p->setRenderHint(QPainter::SmoothPixmapTransform);
                p->drawImage(d, it->detail);
            }
            if (it->failed && it->base.isNull()) {
                p->setPen(QColor(120, 120, 120));
                p->drawText(r, Qt::AlignCenter | Qt::TextWordWrap, tx("This page can't be shown."));
            }
        }
    } else if (!ps.image.isEmpty()) {
        p->save();
        p->setTransform(tr, true);
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        p->drawImage(QRectF({0, 0}, ps.size), pictureOf(ps.image));
        p->restore();
    }
    p->save();
    p->setTransform(tr, true);
    p->setRenderHint(QPainter::Antialiasing);
    paintFields(p, i, true);
    // what was found
    if (!hits_.isEmpty()) {
        std::shared_ptr<PageText> pt;
        p->setCompositionMode(QPainter::CompositionMode_Multiply);
        for (int k = 0; k < hits_.size(); ++k) {
            if (hits_[k].page != ps.id) continue;
            if (!pt) pt = text(i);
            if (!pt) break;
            p->setPen(Qt::NoPen);
            p->setBrush(k == hit_ ? QColor(255, 150, 50) : QColor(255, 236, 130));
            for (const auto& q : pt->quads(hits_[k].from, hits_[k].to)) p->drawPolygon(q);
        }
        p->setCompositionMode(QPainter::CompositionMode_SourceOver);
    }
    for (const Mark& m : ps.marks) {
        if (m.id == editing_ && editor_) {
            if (m.fill.isValid()) {
                QPainterPath b;
                b.addRect(m.box);
                p->fillPath(placed(m).map(b), m.fill);
            }
            continue;
        }
        if (m.kind == Mark::Black) {
            // what is to go can still be read until it does
            QPainterPath b;
            b.addRect(m.box);
            b = placed(m).map(b);
            p->fillPath(b, QColor(0, 0, 0, 205));
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(QColor(220, 50, 50), 1.2));
            p->drawPath(b);
            continue;
        }
        if (m.kind == Mark::Link) {
            p->setBrush(QColor(60, 120, 255, 20));
            p->setPen(QPen(QColor(60, 120, 255, 150), .8, Qt::DashLine));
            p->drawRect(m.box);
            continue;
        }
        paintMark(p, m);
        // something is said about it
        if (!m.text.isEmpty() && m.kind != Mark::Text && m.kind != Mark::Note && m.kind != Mark::Kept) {
            const QRectF b = bounds(m);
            const double k = 1 / (zoom_ * PT);
            QPainterPath dot;
            dot.addEllipse(b.topRight() + QPointF(2, -2) * k, 4 * k, 4 * k);
            p->fillPath(dot, t().accent);
        }
    }
    // what is being drawn
    if (drag_ == Drag::Stroke && strokePage_ == i) {
        Mark m = before_;
        m.lines = {stroke_};
        m.id = 0;
        pdf::paint(p, m);
    }
    if (drag_ == Drag::Shape && strokePage_ == i) {
        if (before_.kind == Mark::Link || before_.kind == Mark::Text) {
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(t().accent, 1 / zoom_, Qt::DashLine));
            p->drawRect(before_.box);
        } else {
            Mark m = before_;
            m.id = 0;
            pdf::paint(p, m);
        }
    }
    // text that is chosen
    if (hasTextSelection()) {
        const TextPos a = qMin(anchor_, head_), b = anchor_ < head_ ? head_ : anchor_;
        if (i >= a.page && i <= b.page)
            if (auto pt = text(i)) {
                const int from = i == a.page ? a.at : 0, to = i == b.page ? b.at : int(pt->text.size());
                QColor c = t().accent;
                p->setCompositionMode(QPainter::CompositionMode_Multiply);
                p->setPen(Qt::NoPen);
                p->setBrush(QColor::fromRgbF(1 - (1 - c.redF()) * .4f, 1 - (1 - c.greenF()) * .4f, 1 - (1 - c.blueF()) * .4f));
                for (const auto& q : pt->quads(from, to)) p->drawPolygon(q);
                p->setCompositionMode(QPainter::CompositionMode_SourceOver);
            }
    }
    p->restore();
    if (dark_) {
        p->setCompositionMode(QPainter::CompositionMode_Difference);
        p->fillRect(r, Qt::white);
        p->setCompositionMode(QPainter::CompositionMode_SourceOver);
        // not quite so hard
        p->fillRect(r, QColor(128, 128, 140, 34));
    }
    if (cropPage_ == i && !crop_.isNull()) {
        const QRectF c = tr.mapRect(crop_);
        QPainterPath o;
        o.addRect(r);
        o.addRect(c);
        p->fillPath(o, QColor(0, 0, 0, 120));
        p->setPen(QPen(t().accent, 1.5));
        p->setBrush(Qt::NoBrush);
        p->drawRect(c);
    }
    p->restore();
    p->setPen(QPen(t().line, 1));
    p->setBrush(Qt::NoBrush);
    p->drawRect(r.adjusted(-.5, -.5, .5, .5));
}

void View::paintHandles(QPainter* p) {
    p->setRenderHint(QPainter::Antialiasing);
    for (quint64 id : std::as_const(sel_)) {
        int page = -1;
        const Mark* m = mark(id, &page);
        if (!m || (id == editing_ && editor_)) continue;
        const QTransform tr = pageTransform(page);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(t().accent, 1.3, m->kind == Mark::Kept ? Qt::DashLine : Qt::SolidLine));
        if (m->ends()) continue;
        QPolygonF q = m->boxed() ? tr.map(placed(*m).map(QPolygonF(m->box))) : tr.map(QPolygonF(bounds(*m)));
        p->drawPolygon(q);
    }
    const auto hs = handles();
    for (const Handle& h : hs) {
        p->setPen(QPen(t().accent, 1.3));
        p->setBrush(QColor(Qt::white));
        if (h.kind == 8) {
            p->drawEllipse(h.at, 5.5, 5.5);
            QPainterPath a;
            a.arcMoveTo(QRectF(h.at.x() - 2.8, h.at.y() - 2.8, 5.6, 5.6), 40);
            a.arcTo(QRectF(h.at.x() - 2.8, h.at.y() - 2.8, 5.6, 5.6), 40, 280);
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(t().accent, 1.1));
            p->drawPath(a);
        } else if (h.kind >= 10) {
            p->drawEllipse(h.at, 5, 5);
        } else {
            p->drawRoundedRect(QRectF(h.at.x() - 4, h.at.y() - 4, 8, 8), 2, 2);
        }
    }
    if (drag_ == Drag::Band && !band_.isNull()) {
        QColor c = t().accent;
        p->setPen(QPen(c, 1));
        c.setAlpha(30);
        p->setBrush(c);
        p->drawRect(band_);
    }
    if (tool_ == Tool::Eraser && viewport()->underMouse()) {
        p->setPen(QPen(QColor(90, 90, 90), 1.2));
        p->setBrush(QColor(255, 255, 255, 90));
        p->drawEllipse(hover_, 9, 9);
    }
}

void View::paintEvent(QPaintEvent* e) {
    QPainter p(viewport());
    const QColor desk = t().dark ? t().window.darker(118) : t().window.darker(106);
    p.fillRect(e->rect(), desk);
    const double top = e->rect().top(), bottom = e->rect().bottom();
    for (int i = qMax(0, pageAt(QPointF(0, top), true) - 1); i < rects_.size(); ++i) {
        const QRectF r = pageRect(i);
        if (r.top() > bottom + 4) break;
        if (r.adjusted(-4, -4, 4, 4).intersects(QRectF(e->rect()))) paintPage(&p, i, e->rect());
    }
    paintHandles(&p);
    if (placing_.size() && viewport()->underMouse()) {
        // what is to be put there
        const int i = pageAt(hover_, true);
        if (i >= 0) {
            p.save();
            p.setOpacity(.6);
            QRectF b;
            for (const Mark& m : std::as_const(placing_)) b = b.isNull() ? bounds(m) : b.united(bounds(m));
            const QPointF at = toPage(i, hover_);
            p.setTransform(pageTransform(i), true);
            p.translate(at - b.center());
            for (const Mark& m : std::as_const(placing_)) pdf::paint(&p, m);
            p.restore();
        }
    }
}

// ---------------------------------------------------------------- text
std::shared_ptr<PageText> View::text(int i, bool wait) const {
    if (i < 0 || i >= state_.pages.size() || !doc_) return nullptr;
    const PageState& p = state_.pages[i];
    if (!p.words.isEmpty()) {
        auto& w = wordTexts_[p.id];
        if (!w) {
            w = std::make_shared<PageText>();
            w->setWords(p.words);
        }
        return w;
    }
    if (p.src < 0) return std::make_shared<PageText>();
    const QPair<int, int> key{p.src, p.sheet};
    if (const auto it = texts_.constFind(key); it != texts_.constEnd()) return *it;
    if (wait) {
        auto pt = std::make_shared<PageText>(textOfPage(doc_->sources[p.src]->file, doc_->sources[p.src]->sheets[p.sheet]));
        texts_.insert(key, pt);
        textOrder_ << key;
        return pt;
    }
    if (!textOrder_.contains({-1 - p.src, p.sheet})) {
        textOrder_ << QPair<int, int>{-1 - p.src, p.sheet};  // asked for
        reader_.want(p.src, p.sheet, true);
    }
    return nullptr;
}

bool View::pageHasText(int i) const {
    const auto pt = text(i, true);
    return pt && !pt->lines.isEmpty();
}

void View::gotText(int src, int sheet, std::shared_ptr<PageText> pt) {
    textOrder_.removeAll({-1 - src, sheet});
    const QPair<int, int> key{src, sheet};
    if (!texts_.contains(key)) {
        texts_.insert(key, pt);
        textOrder_ << key;
        // not all of them are kept
        int n = 0;
        for (const auto& k : std::as_const(textOrder_)) n += k.first >= 0;
        for (int i = 0; i < textOrder_.size() && n > 60;) {
            if (textOrder_[i].first < 0) {
                ++i;
                continue;
            }
            texts_.remove(textOrder_.takeAt(i));
            --n;
        }
    }
    if (searchWaits_.remove(key)) {
        for (const PageState& p : std::as_const(state_.pages))
            if (p.src == src && p.sheet == sheet && p.words.isEmpty()) searchStep(p.id, *pt);
        searchLeft_ = int(searchWaits_.size());
        emit hitsChanged();
    }
    for (const PageState& p : std::as_const(state_.pages))
        if (p.src == src && p.sheet == sheet) emit textReady(p.id);
    viewport()->update();
}

void View::setWords(int page, const QVector<Word>& words) {
    if (page < 0 || page >= state_.pages.size()) return;
    change([&](State& s) { s.pages[page].words = words; });
    wordTexts_.remove(state_.pages[page].id);
    emit textReady(state_.pages[page].id);
}

View::TextPos View::textAt(QPointF v, bool* inside) const {
    if (inside) *inside = false;
    const int i = pageAt(v, true);
    if (i < 0) return {};
    const auto pt = text(i);
    if (!pt || pt->lines.isEmpty()) return {i, 0};
    bool in = false;
    const int at = pt->at(toPage(i, v), &in);
    if (inside) *inside = in && pageRect(i).contains(v);
    return {i, qMax(0, at)};
}

void View::selectWord(QPointF v) {
    const TextPos p = textAt(v);
    const auto pt = p.page >= 0 ? text(p.page) : nullptr;
    if (!pt || pt->text.isEmpty()) return;
    int a, b;
    pt->word(qMin(p.at, int(pt->text.size()) - 1), &a, &b);
    anchor_ = {p.page, a};
    head_ = {p.page, b};
    viewport()->update();
}

void View::selectLine(QPointF v) {
    const TextPos p = textAt(v);
    const auto pt = p.page >= 0 ? text(p.page) : nullptr;
    if (!pt) return;
    const int k = pt->lineOf(p.at);
    if (k < 0) return;
    anchor_ = {p.page, pt->lines[k].from};
    head_ = {p.page, pt->lines[k].to};
    viewport()->update();
}

void View::clearTextSelection() {
    if (anchor_.page < 0) return;
    anchor_ = head_ = {};
    viewport()->update();
    emit textSelected();
}

void View::selectAllText() {
    const int i = current_;
    const auto pt = text(i, true);
    if (!pt || pt->text.isEmpty()) return;
    anchor_ = {i, 0};
    head_ = {i, int(pt->text.size())};
    viewport()->update();
    emit textSelected();
}

QVector<QPair<int, QPair<int, int>>> View::chosen() const {
    QVector<QPair<int, QPair<int, int>>> out;
    if (!hasTextSelection()) return out;
    const TextPos a = qMin(anchor_, head_), b = anchor_ < head_ ? head_ : anchor_;
    for (int i = a.page; i <= b.page; ++i) {
        const auto pt = text(i, true);
        if (!pt) continue;
        const int from = i == a.page ? a.at : 0, to = i == b.page ? b.at : int(pt->text.size());
        if (to > from) out.append({i, {from, to}});
    }
    return out;
}

QString View::selectedText() const {
    QStringList out;
    for (const auto& [i, part] : chosen()) out << text(i, true)->text.mid(part.first, part.second - part.first);
    return out.join('\n');
}

void View::markSelection(Mark::Kind kind) {
    if (readOnly) return;
    const auto parts = chosen();
    if (parts.isEmpty()) return;
    const Tool tl = kind == Mark::Underline ? Tool::Underline : kind == Mark::Strike ? Tool::Strike : kind == Mark::Squiggly ? Tool::Squiggly : kind == Mark::Black ? Tool::Black : Tool::Highlight;
    QVector<quint64> made;
    change([&](State& s) {
        for (const auto& [i, part] : parts) {
            const auto quads = text(i, true)->quads(part.first, part.second);
            if (quads.isEmpty()) continue;
            Mark m;
            m.kind = kind;
            m.color = styleOf(tl).color;
            m.opacity = styleOf(tl).opacity;
            m.author = author;
            m.made = QDateTime::currentDateTime();
            if (kind == Mark::Black) {
                for (const auto& q : quads) {
                    m.id = freshId();
                    m.box = q.boundingRect();
                    s.pages[i].marks << m;
                }
                continue;
            }
            m.id = freshId();
            m.lines = quads;
            s.pages[i].marks << m;
            made << m.id;
        }
    });
    clearTextSelection();
}

// the letters in a PDF stay as they are: a piece of paper goes over them, and the new ones onto that
void View::replaceSelectedText() {
    if (readOnly) return;
    const auto parts = chosen();
    if (parts.isEmpty()) return;
    const int i = parts[0].first;
    const auto pt = text(i, true);
    const auto [from, to] = parts[0].second;
    const auto quads = pt->quads(from, to);
    if (quads.isEmpty()) return;
    const int line = pt->lineOf(from);
    const PageText::Line& l = pt->lines[qMax(0, line)];
    QRectF area;
    for (const auto& q : quads) area = area.isNull() ? q.boundingRect() : area.united(q.boundingRect());
    const QColor paper = paperColor(i, area);
    Mark x;
    x.kind = Mark::Text;
    x.id = freshId();
    x.text = pt->text.mid(from, to - from);
    if (quads.size() > 1) x.text.replace('\n', ' ');
    const QString fn = l.font.toLower();
    x.font = fn.contains("times") || fn.contains("serif") || fn.contains("roman") || fn.contains("garamond") || fn.contains("georgia") || fn.contains("cambria") || fn.contains("minion") ? "Times New Roman"
             : fn.contains("cour") || fn.contains("mono") || fn.contains("consol")                                                                                                        ? "Courier New"
             : fn.contains("calibri")                                                                                                                                                     ? "Calibri"
             : fn.contains("segoe")                                                                                                                                                       ? "Segoe UI"
             : fn.contains("verdana")                                                                                                                                                     ? "Verdana"
                                                                                                                                                                                          : "Arial";
    x.bold = fn.contains("bold") || fn.contains("black");
    x.italic = fn.contains("italic") || fn.contains("oblique");
    x.size = qBound(4., l.size, 200.);
    x.color = l.color.isValid() ? l.color : QColor(Qt::black);
    x.author = author;
    x.made = QDateTime::currentDateTime();
    // where the letters were
    const QPointF c = area.center();
    const bool side = l.turn % 180;
    const QSizeF s = side ? area.size().transposed() : area.size();
    x.angle = l.turn;
    const double w = quads.size() > 1 ? s.width() + 6 : qMax(s.width() + 6, textWidth(x) + 2);
    const double h = textHeight(x, w);
    x.box = QRectF(c.x() - s.width() / 2 - 2, c.y() - h / 2 + (l.turn == 0 ? x.size * .03 : 0), w, qMax(h, s.height()));
    if (quads.size() > 1) x.box.moveTop(c.y() - s.height() / 2 - 2);
    if (side) x.box.moveCenter(c);
    change([&](State& st) {
        for (const auto& q : quads) {
            Mark m;
            m.kind = Mark::Cover;
            m.id = freshId();
            m.box = q.boundingRect().adjusted(-.6, -.4, .6, .4);
            m.fill = paper;
            m.author = author;
            m.made = x.made;
            st.pages[i].marks << m;
        }
        st.pages[i].marks << x;
    });
    clearTextSelection();
    editText(x.id);
}

// what is around a place, where nothing is printed
QColor View::paperColor(int i, const QRectF& r) const {
    const QImage img = baseOf(i);
    if (img.isNull() || i < 0) return Qt::white;
    const PageState& p = state_.pages[i];
    const QTransform to = localTransform(p) * QTransform::fromScale(img.width() / p.shown().width(), img.height() / p.shown().height());
    const QRect q = to.mapRect(r).toAlignedRect().adjusted(-2, -2, 2, 2).intersected(img.rect());
    if (q.isEmpty()) return Qt::white;
    QHash<QRgb, int> seen;
    auto look = [&](int x, int y) { ++seen[img.pixel(x, y) & 0xfff8f8f8]; };
    for (int x = q.left(); x <= q.right(); ++x) {
        look(x, q.top());
        look(x, q.bottom());
    }
    for (int y = q.top(); y <= q.bottom(); ++y) {
        look(q.left(), y);
        look(q.right(), y);
    }
    QRgb best = 0xffffffff;
    int most = 0;
    for (auto it = seen.begin(); it != seen.end(); ++it)
        if (it.value() > most) {
            most = it.value();
            best = it.key();
        }
    QColor c = QColor::fromRgb(best);
    if (c.red() >= 0xf8 && c.green() >= 0xf8 && c.blue() >= 0xf8) c = Qt::white;
    return c;
}

// ---------------------------------------------------------------- finding
void View::find(const QString& what, bool cased, bool words) {
    findWhat_ = what;
    findCased_ = cased;
    findWords_ = words;
    hits_.clear();
    hit_ = -1;
    searchWaits_.clear();
    searchLeft_ = 0;
    reader_.forget();
    for (int i = int(textOrder_.size()) - 1; i >= 0; --i)
        if (textOrder_[i].first < 0) textOrder_.removeAt(i);
    if (what.simplified().isEmpty() || !doc_) {
        viewport()->update();
        emit hitsChanged();
        return;
    }
    jumpToFirst_ = true;
    const int n = int(state_.pages.size());
    for (int k = 0; k < n; ++k) {
        const int i = (current_ + k) % n;
        const PageState& p = state_.pages[i];
        if (!p.words.isEmpty() || p.src < 0 || texts_.contains({p.src, p.sheet})) {
            if (const auto pt = text(i)) searchStep(p.id, *pt);
        } else if (!searchWaits_.contains({p.src, p.sheet})) {
            searchWaits_ << QPair<int, int>{p.src, p.sheet};
            reader_.want(p.src, p.sheet, false);
        }
    }
    searchLeft_ = int(searchWaits_.size());
    viewport()->update();
    emit hitsChanged();
}

void View::searchStep(quint64 page, const PageText& pt) {
    const auto found = pt.find(findWhat_, findCased_, findWords_);
    if (found.isEmpty() || hits_.size() > 20000) return;
    const int at = state_.indexOf(page);
    // in the order of the pages
    int k = int(hits_.size());
    QHash<quint64, int> index;
    for (int i = 0; i < state_.pages.size(); ++i) index.insert(state_.pages[i].id, i);
    while (k > 0 && index.value(hits_[k - 1].page, -1) > at) --k;
    QVector<Hit> add;
    for (const auto& f : found) {
        Hit h;
        h.page = page;
        h.from = f.first;
        h.to = f.second;
        const int a = qMax(0, f.first - 30), b = qMin(int(pt.text.size()), f.second + 50);
        h.before = pt.text.mid(a, f.first - a).replace('\n', ' ');
        h.what = pt.text.mid(f.first, f.second - f.first).replace('\n', ' ');
        h.after = pt.text.mid(f.second, b - f.second).replace('\n', ' ');
        add << h;
    }
    for (int i = 0; i < add.size(); ++i) hits_.insert(k + i, add[i]);
    if (hit_ >= k) hit_ += int(add.size());
    if (jumpToFirst_) {
        jumpToFirst_ = false;
        hit_ = k - 1;
        findNext(1);
    }
}

void View::findNext(int step) {
    if (hits_.isEmpty()) return;
    const int n = int(hits_.size());
    hit_ = ((hit_ + step) % n + n) % n;
    const Hit& h = hits_[hit_];
    const int i = state_.indexOf(h.page);
    if (i >= 0) {
        const auto pt = text(i, true);
        QRectF r;
        for (const auto& q : pt->quads(h.from, h.to)) r = r.isNull() ? q.boundingRect() : r.united(q.boundingRect());
        const QRectF v = pageTransform(i).mapRect(r);
        if (!QRectF(viewport()->rect()).adjusted(0, 20, 0, -60).contains(v)) {
            verticalScrollBar()->setValue(int(v.center().y() + verticalScrollBar()->value() - viewport()->height() / 3.));
            if (v.left() < 0 || v.right() > viewport()->width()) horizontalScrollBar()->setValue(int(v.center().x() + horizontalScrollBar()->value() - viewport()->width() / 2.));
        }
    }
    viewport()->update();
    emit hitsChanged();
}
}  // namespace pdf
