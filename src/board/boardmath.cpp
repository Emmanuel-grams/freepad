#include "boardmath.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QMenu>
#include <QPainter>
#include <QTextBlock>
#include <QTextCursor>
#include <QThreadPool>
#include <algorithm>

#include "../access.h"
#include "../i18n.h"
#include "../ide/editor.h"
#include "../math/mathcard.h"
#include "../math/notemath.h"
#include "../theme.h"
#include "canvas.h"

using theme::t;

// ---------------------------------------------------------------- the label
MathChip::MathChip(QWidget* parent) : QAbstractButton(parent), hover_(this, [this] { update(); }) {
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setToolTip(tx("Click to see how it is worked out"));
    hide();
}

void MathChip::setAnswer(const QString& s) {
    if (text() == s) return;
    setText(s);
    setAccessibleName(tx("Answer: %1").arg(s));
    resize(sizeHint());
    update();
}

QSize MathChip::sizeHint() const {
    const QFontMetrics fm(theme::font(theme::Type::Body));
    return {qMin(420, fm.horizontalAdvance(text()) + 42), 30};
}

void MathChip::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    p.setPen(QPen(t().border, 1));
    p.setBrush(t().raised);
    p.drawRoundedRect(r, 8, 8);
    p.setPen(Qt::NoPen);
    p.setBrush(t().accentSoft);
    p.drawRoundedRect(r, 8, 8);
    if (hover_.now() > 0) {
        QColor h = t().accent;
        h.setAlphaF(float(.18 * hover_.now()));
        p.setBrush(h);
        p.drawRoundedRect(r, 8, 8);
    }
    theme::paintIcon(&p, QRectF(10, (height() - 14) / 2.0, 14, 14), "math", t().accentText);
    p.setFont(theme::font(theme::Type::Body));
    p.setPen(theme::highContrast() ? t().text : t().dark ? t().accentText : t().accentText.darker(112));
    p.drawText(rect().adjusted(31, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(text(), Qt::ElideRight, width() - 41));
}

// ---------------------------------------------------------------- finding it
BoardMath::BoardMath(Canvas* c) : QObject(c), canvas_(c), chip_(new MathChip(c)), generation_(std::make_shared<std::atomic<int>>(0)) {
    timer_.setSingleShot(true);
    timer_.setInterval(90);
    ink_.timer.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &BoardMath::start);
    connect(&ink_.timer, &QTimer::timeout, this, [this] {
        if (ink_.asked) readInk(chosenInk(), true);
        else readInk(writtenInk(ink_.last), false);
    });
    connect(c, &Canvas::selectionChanged, this, &BoardMath::look);
    connect(c, &Canvas::formatChanged, this, &BoardMath::look);
    connect(c, &Canvas::viewChanged, this, &BoardMath::place);
    connect(c, &Canvas::toolChanged, this, &BoardMath::look);
    connect(c->board(), &Board::changed, this, &BoardMath::look);
    connect(c, &Canvas::strokeStarted, this, [this] {
        ink_.timer.stop();
        if (!ink_.ids.isEmpty() && !ink_.asked) chip_->hide();
    });
    connect(c, &Canvas::strokeDrawn, this, &BoardMath::inkDrawn);
    connect(chip_, &QAbstractButton::clicked, this, &BoardMath::openCard);
    c->tabWanted = [this] { return take(); };
    c->mathWanted = [this] { solve(); };
    c->mathMenu = [this](QMenu* m) {
        if (!canRead()) return;
        m->addAction(theme::icon("math"), "Solve math", this, [this] { solve(); });
        if (!chosenInk().isEmpty()) m->addAction("Turn the handwriting into text", this, [this] { intoText(); });
    };
}

BoardMath::~BoardMath() { ++*generation_; }

void BoardMath::refresh() {
    ++*generation_;
    busy_ = false;
    text_.clear();
    id_ = 0;
    answers_.clear();
    shown_ = {};
    chip_->hide();
    dropInk();
    look();
}

void BoardMath::look() {
    const auto item = Editor::look.math > 0 ? canvas_->currentText() : nullptr;
    const QString s = item ? item->doc()->toPlainText() : QString();
    const int id = item ? item->id : 0;
    if (!id || s.size() > 4000) {
        if (id_) {
            ++*generation_;
            busy_ = false;
            answers_.clear();
            shown_ = {};
            chip_->hide();
        }
        id_ = 0;
        text_.clear();
        timer_.stop();
        // handwriting that is selected
        const auto chosen = Editor::look.handwriting > 0 && Editor::look.math > 0 && !canvas_->editingText() ? chosenInk() : QVector<int>();
        if (!chosen.isEmpty()) {
            if (!ink_.asked || ink_.ids != chosen) {
                ink_.asked = true;
                ink_.timer.start(160);
            } else {
                place();
            }
            return;
        }
        if (ink_.asked || canvas_->tool() == Tool::Eraser || canvas_->editingText()) return dropInk();
        if (!ink_.ids.isEmpty()) {
            // is it all still there?
            for (int k : std::as_const(ink_.ids))
                if (!canvas_->board()->find(k)) return dropInk();
            place();
        }
        return;
    }
    dropInk();
    if (id != id_) {
        answers_.clear();
        shown_ = {};
        chip_->hide();
    }
    if (id != id_ || s != text_) {
        id_ = id;
        text_ = s;
        timer_.start();
    } else {
        choose();  // the cursor may be in another line
    }
}

void BoardMath::start() {
    if (!id_) return;
    const int g = ++*generation_;
    busy_ = true;
    QPointer<BoardMath> self(this);
    QThreadPool::globalInstance()->start([self, g, gen = generation_, l = text_.split('\n'), everything = Editor::look.math > 1, o = NoteMath::options()] {
        const auto r = cas::answers(l, o, everything, [&] { return gen->load() != g; });
        if (gen->load() != g) return;
        QMetaObject::invokeMethod(qApp, [self, r, g, gen] {
            if (!self || gen->load() != g) return;
            self->busy_ = false;
            self->answers_ = r;
            self->choose();
            emit self->done();
        });
    });
}

void BoardMath::choose() {
    const QString before = chip_->isVisible() ? chip_->text() : QString();
    shown_ = {};
    if (!answers_.isEmpty()) {
        shown_ = answers_.last();
        const int at = canvas_->textLine();  // where the cursor is
        for (auto& a : std::as_const(answers_))
            if (a.line == at) shown_ = a;
    }
    if (!shown_.answer.ok) {
        chip_->hide();
        return;
    }
    QString s = shown_.shown;
    const QString& k = shown_.answer.kind;
    if ((k == "value" || k == "convert") && !s.contains(QStringLiteral("≈"))) s = (shown_.answer.exact ? QStringLiteral("= ") : QStringLiteral("≈ ")) + s;
    if (!id_ && !ink_.ids.isEmpty()) {  // with what was read, so that one sees when that is wrong
        const QString p = shown_.answer.kind == "system" ? QString() : shown_.found.problem;
        if (!p.isEmpty()) s = p + (s.startsWith('=') || s.startsWith(QStringLiteral("≈")) ? " " : shown_.found.asks ? " = " : QStringLiteral("  →  ")) + s;
    }
    chip_->setAnswer(s);
    place();
    if (s != before && (canvas_->editingText() || !ink_.ids.isEmpty())) access::announce(tx("Answer: %1").arg(s.left(200)), canvas_);
}

void BoardMath::place() {
    if (!shown_.answer.ok) return;
    const auto item = canvas_->currentText();
    if (!item && ink_.ids.isEmpty()) return chip_->hide();
    const QRectF w = item ? item->bounds() : ink_.where;
    const QPointF a = canvas_->toWidget(w.topLeft()), b = canvas_->toWidget(w.bottomRight());
    const QRectF in = QRectF(canvas_->rect()).marginsRemoved(QMarginsF(canvas_->insets));
    if (!in.intersects(QRectF(a, b).adjusted(0, 0, 1, 1))) return chip_->hide();
    chip_->resize(chip_->sizeHint());
    double x, y;
    if (!item && !ink_.asked) {
        // out of the way of the pen: above the end of the line
        x = b.x() - chip_->width() + 20;
        y = a.y() - chip_->height() - 14;
        if (y < in.top() + 2) y = b.y() + 14;
    } else {
        // below it, or above when there is no room
        x = a.x();
        y = b.y() + 12;
        if (y + chip_->height() > in.bottom() - 4) y = a.y() - chip_->height() - 40;
        if (y < in.top()) y = qBound(in.top() + 4, b.y() - chip_->height() - 6, qMax(in.top() + 4, in.bottom() - chip_->height() - 4));
    }
    x = qBound(in.left() + 4, x, qMax(in.left() + 4, in.right() - chip_->width() - 4));
    chip_->move(QPointF(x, y).toPoint());
    if (chip_->isHidden()) chip_->show();
    chip_->raise();
    // below the floating bars
    for (QObject* o : canvas_->parentWidget() ? canvas_->children() : QObjectList())
        if (auto* f = qobject_cast<QWidget*>(o); f && f != chip_ && f->inherits("FloatingPanel")) chip_->stackUnder(f);
}

bool BoardMath::take() {
    if (!id_ || !shown_.answer.ok || !shown_.found.asks || shown_.answer.fill.isEmpty() || !canvas_->editingText() || canvas_->textLine() != shown_.line || timer_.isActive() || busy_) return false;
    if (!canvas_->atLineEnd()) return false;
    const QString line = text_.split('\n').value(shown_.line);
    canvas_->addToText(id_, shown_.line, (line.endsWith(' ') ? "" : " ") + cas::withCurrency(shown_.answer.fill, shown_.found, NoteMath::options()));
    return true;
}

// ---------------------------------------------------------------- by hand
static std::shared_ptr<const StrokeItem> strokeOf(Canvas* c, int id) {
    const auto r = c->board()->find(id);
    if (!r || r.item->kind() != Item::Stroke) return nullptr;
    auto s = std::static_pointer_cast<const StrokeItem>(r.item);
    return s->highlighter ? nullptr : s;
}

// all that is selected, if it is nothing but writing
QVector<int> BoardMath::chosenInk() const {
    const auto& sel = canvas_->selection();
    if (sel.isEmpty() || sel.size() > 250 || canvas_->tool() != Tool::Select) return {};
    for (int id : sel)
        if (!strokeOf(canvas_, id)) return {};
    QVector<int> l = sel;
    std::sort(l.begin(), l.end());
    return l;
}

// the strokes of the same line, and of the lines close to it
QVector<int> BoardMath::writtenInk(int last) const {
    const auto first = strokeOf(canvas_, last);
    if (!first) return {};
    struct Candidate {
        int id;
        QRectF r;
    };
    QVector<Candidate> all;
    std::function<void(const QVector<Node>&)> go = [&](const QVector<Node>& v) {
        for (auto& n : v) {
            if (!n.visible) continue;
            go(n.children);
            for (auto& i : n.items)
                if (i->kind() == Item::Stroke && !static_cast<const StrokeItem&>(*i).highlighter) all.append({i->id, i->matrix().map(static_cast<const StrokeItem&>(*i).pts).boundingRect()});
        }
    };
    go(canvas_->board()->root());
    QVector<Candidate> got;
    QRectF R;
    for (int i = 0; i < all.size(); ++i)
        if (all[i].id == last) {
            got << all[i];
            R = all[i].r;
            all.removeAt(i);
            break;
        }
    for (bool more = true; more && got.size() < 200;) {
        more = false;
        // how tall its signs are
        QVector<double> h;
        double top = 0;
        for (auto& c : std::as_const(got)) top = qMax(top, qMax(c.r.height(), c.r.width() * .6));
        for (auto& c : std::as_const(got))
            if (const double k = qMax(c.r.height(), c.r.width() * .6); k > .35 * top) h << k;
        std::sort(h.begin(), h.end());
        const double T = qMax(h.isEmpty() ? 0.0 : h[h.size() / 2], 26 / canvas_->zoom());
        const QRectF near_ = R.adjusted(-1.3 * T, -.5 * T, 1.3 * T, .5 * T);
        for (int i = 0; i < all.size(); ++i) {
            const QRectF r = all[i].r.adjusted(0, 0, .01, .01);
            if (!near_.intersects(r) || r.height() > 9 * T) continue;
            got << all[i];
            R = R.united(r);
            all.removeAt(i);
            more = true;
            break;
        }
    }
    QVector<int> ids;
    for (auto& c : std::as_const(got)) ids << c.id;
    std::sort(ids.begin(), ids.end());
    return ids;
}

QVector<QPolygonF> BoardMath::polygons(const QVector<int>& ids, QRectF* where) const {
    QVector<QPolygonF> out;
    for (int id : ids)
        if (const auto s = strokeOf(canvas_, id)) {
            const QPolygonF p = s->matrix().map(s->pts);
            if (where) *where = where->isNull() ? p.boundingRect().adjusted(0, 0, .01, .01) : where->united(p.boundingRect());
            out << p;
        }
    return out;
}

void BoardMath::inkDrawn(int id) {
    if (Editor::look.math == 0 || Editor::look.handwriting < 2 || !strokeOf(canvas_, id)) return;
    ink_.last = id;
    ink_.asked = false;
    ink_.timer.start(650);  // when the pen rests
}

void BoardMath::dropInk() {
    ink_.timer.stop();
    if (ink_.ids.isEmpty() && !ink_.asked) return;
    ++*generation_;
    busy_ = false;
    ink_.ids.clear();
    ink_.key.clear();
    ink_.reading = {};
    ink_.asked = false;
    answers_.clear();
    shown_ = {};
    chip_->hide();
}

void BoardMath::readInk(const QVector<int>& ids, bool asked) {
    QRectF where;
    const auto strokes = polygons(ids, &where);
    if (strokes.isEmpty() || (!asked && (strokes.size() < 2 || strokes.size() > 160))) return;
    // what has been read once isn't read again
    QByteArray b;
    QDataStream d(&b, QIODevice::WriteOnly);
    d << strokes;
    const QByteArray key = QCryptographicHash::hash(b, QCryptographicHash::Sha1);
    ink_.asked = asked;
    ink_.where = where;
    if (key == ink_.key && !ink_.reading.text.isEmpty()) {
        ink_.ids = ids;
        return choose();
    }
    QVector<double> h;
    for (auto& s : strokes) h << s.boundingRect().height();
    std::sort(h.begin(), h.end());
    ink_.size = qMax(6.0, h[h.size() * 2 / 3]);
    if (const auto s = strokeOf(canvas_, ids.last())) ink_.color = s->color;
    const int g = ++*generation_;
    busy_ = true;
    QPointer<BoardMath> self(this);
    QThreadPool::globalInstance()->start([self, g, gen = generation_, strokes, ids, key, asked, o = NoteMath::options()] {
        const auto stop = [&] { return gen->load() != g; };
        const reader::Reading r = reader::strokes(strokes, o, stop);
        if (stop()) return;
        QVector<cas::LineAnswer> a;
        if (reader::looksLikeMath(r, asked ? .45 : .6)) a = cas::answers(r.text.split('\n'), o, true, stop);
        if (stop()) return;
        QMetaObject::invokeMethod(qApp, [self, r, a, g, gen, ids, key] {
            if (!self || gen->load() != g) return;
            self->busy_ = false;
            self->ink_.ids = ids;
            self->ink_.key = key;
            self->ink_.reading = r;
            self->answers_ = a;
            self->choose();
            emit self->done();
        });
    });
}

void BoardMath::addTextAt(const QString& s, QPointF at, double size, const QColor& c, const QVector<int>& instead) {
    auto item = std::make_shared<TextItem>();
    item->family = Canvas::opt.font;
    item->size = qBound(8.0, size, 400.0);
    item->color = c;
    auto d = item->copyDoc();
    QTextCursor cur(d.get());
    QTextCharFormat f;
    f.setForeground(c);
    f.setFontFamilies({item->family});
    f.setProperty(QTextFormat::FontPixelSize, qRound(item->size));
    cur.insertText(s, f);
    item->setDoc(d);
    item->layout();
    item->setTopLeft(at);
    QString why;
    const int layer = canvas_->board()->drawTarget(&why);
    if (!layer) return emit canvas_->toast(why);
    if (!instead.isEmpty()) {
        canvas_->select({});
        canvas_->board()->removeItems(instead);
    }
    canvas_->board()->addItem(layer, item);
    if (canvas_->tool() != Tool::Select && !instead.isEmpty()) canvas_->setTool(Tool::Select);
    canvas_->board()->commit(instead.isEmpty() ? "Answer" : "Handwriting into text");
    if (!instead.isEmpty()) canvas_->select({item->id});
    canvas_->pulse(item->bounds());
}

bool BoardMath::intoText() {
    const auto ids = chosenInk();
    if (ids.isEmpty()) return false;
    QRectF where;
    const auto strokes = polygons(ids, &where);
    QPointer<BoardMath> self(this);
    const auto put = [self, where](const reader::Reading& r, const QVector<int>& ids, double size, const QColor& c) {
        if (!self) return;
        if (!r.ok()) return emit self->canvas_->toast(tx("Nothing could be read here"));
        for (int k : ids)
            if (!self->canvas_->board()->find(k)) return;
        self->addTextAt(r.text, where.topLeft(), size * 1.25, c, ids);
    };
    const auto s = strokeOf(canvas_, ids.last());
    const QColor c = s ? s->color : Canvas::opt.color;
    QVector<double> h;
    for (auto& p : strokes) h << p.boundingRect().height();
    std::sort(h.begin(), h.end());
    const double size = qMax(8.0, h[h.size() * 2 / 3]);
    if (ink_.ids == ids && ink_.reading.ok()) {
        put(ink_.reading, ids, size, c);
        return true;
    }
    QThreadPool::globalInstance()->start([put, strokes, ids, size, c, o = NoteMath::options()] {
        const auto r = reader::strokes(strokes, o);
        QMetaObject::invokeMethod(qApp, [put, r, ids, size, c] { put(r, ids, size, c); });
    });
    return true;
}

MathCard* BoardMath::inkCard() {
    auto* c = new MathCard(canvas_->window());
    MathCard::Ask a;
    a.options = NoteMath::options();
    a.ink = ink_.color;
    if (shown_.answer.ok && !busy_) {
        a.problem = shown_.found.problem;
        a.answer = shown_.answer;
        a.shown = shown_.shown;
        a.latex = ink_.reading.latex;
    } else {
        QRectF where;
        const auto strokes = polygons(ink_.asked || ink_.ids.isEmpty() ? chosenInk() : ink_.ids, &where);
        a.readIt = [strokes, o = a.options](const reader::Cancelled& stop) { return reader::strokes(strokes, o, stop); };
    }
    QRectF where = ink_.where;
    if (where.isNull()) polygons(chosenInk(), &where);
    QPointer<Canvas> canvas = canvas_;
    QPointer<BoardMath> self(this);
    const bool asks = shown_.found.asks;
    const double size = ink_.size;
    const QColor color = ink_.color.isValid() ? ink_.color : Canvas::opt.color;
    a.insertText = tx("Write it down");
    a.insert = [self, canvas, where, asks, size, color](const cas::Answer& r, const QString& p, bool changed) {
        if (!self || !canvas) return;
        const bool value = r.kind == "value" || r.kind == "convert" || r.kind == "list";
        if (asks && !changed) self->addTextAt(r.fill, QPointF(where.right() + size * .5, where.center().y() - size * .95), size * 1.3, color);
        else self->addTextAt(changed ? (value ? p + " = " + r.fill : p + "\n" + r.text) : value ? "= " + r.fill : r.text, QPointF(where.left(), where.bottom() + size * .5), size * 1.2, color);
        canvas->setFocus();
    };
    const QVector<int> ids = ink_.ids;
    a.more = {{tx("Turn the handwriting into text"), [self, ids, where, size, color](const cas::Answer&, const QString& p) {
                   if (!self) return;
                   for (int k : ids)
                       if (!self->canvas_->board()->find(k)) return;
                   self->addTextAt(p, where.topLeft(), size * 1.25, color, ids);
               }}};
    a.place = [canvas, where, size](const QImage& img, const QString&) {
        if (!canvas) return;
        const double k = qMax(.4, size / 20);
        canvas->insertPicture(img, QSizeF(img.size()) / 2 * k, QPointF(where.left(), where.bottom() + size * .8), tx("Math"));
        canvas->setFocus();
    };
    QRect anchor = QRectF(canvas_->toWidget(where.topLeft()), canvas_->toWidget(where.bottomRight())).toAlignedRect();
    anchor.moveTopLeft(canvas_->mapToGlobal(anchor.topLeft()));
    if (chip_->isVisible() && ink_.asked) anchor = QRect(chip_->mapToGlobal(QPoint(0, 0)), chip_->size());
    c->open(a, anchor);
    return c;
}

MathCard* BoardMath::pictureCard(int id) {
    const auto r = canvas_->board()->find(id);
    if (!r || r.item->kind() != Item::Image) return nullptr;
    const auto item = std::static_pointer_cast<const ImageItem>(r.item);
    QImage img = item->img;
    if (item->crop != QRectF(0, 0, 1, 1)) img = img.copy(QRectF(item->crop.x() * img.width(), item->crop.y() * img.height(), item->crop.width() * img.width(), item->crop.height() * img.height()).toAlignedRect());
    if (img.hasAlphaChannel()) {  // what is behind it, as one sees it
        QImage on(img.size(), QImage::Format_RGB32);
        on.fill(canvas_->board()->state().background);
        QPainter p(&on);
        p.drawImage(0, 0, img);
        p.end();
        img = on;
    }
    auto* c = new MathCard(canvas_->window());
    MathCard::Ask a;
    a.options = NoteMath::options();
    a.seen = img;
    a.readIt = [img, o = a.options](const reader::Cancelled& stop) { return reader::picture(img, o, stop); };
    const QRectF where = item->bounds();
    QPointer<Canvas> canvas = canvas_;
    QPointer<BoardMath> self(this);
    a.ink = Canvas::opt.color;
    a.insertText = tx("Write it down");
    a.insert = [self, where](const cas::Answer& r, const QString& p, bool) {
        if (self) self->addTextAt(p + QStringLiteral("  →  ") + r.text, where.bottomLeft() + QPointF(0, 12), 24, Canvas::opt.color);
    };
    a.place = [canvas, where](const QImage& img, const QString&) {
        if (canvas) canvas->insertPicture(img, QSizeF(img.size()) / 2, where.bottomLeft() + QPointF(0, 20), tx("Math"));
    };
    QRect anchor = QRectF(canvas_->toWidget(where.topLeft()), canvas_->toWidget(where.bottomRight())).toAlignedRect();
    anchor.moveTopLeft(canvas_->mapToGlobal(anchor.topLeft()));
    c->open(a, anchor);
    return c;
}

// ---------------------------------------------------------------- the card
MathCard* BoardMath::card(const QString& problem, const cas::LineAnswer* known, int line) {
    const auto item = canvas_->currentText();
    if (!item) return nullptr;
    auto* c = new MathCard(canvas_->window());
    MathCard::Ask a;
    a.problem = problem;
    a.options = NoteMath::options();
    if (known) {
        a.answer = known->answer;
        a.shown = known->shown;
        if (a.problem.isEmpty() && a.answer.problem) a.problem = cas::plain(a.answer.problem, a.options);
    }
    a.names = [l = text_.split('\n').mid(0, line), o = a.options] {
        cas::Names n;
        if (!l.isEmpty()) cas::answers(l, o, false, {}, &n);
        return n;
    };
    a.ink = item->sticky ? Canvas::opt.color : item->color;
    QPointer<Canvas> canvas = canvas_;
    const int id = item->id;
    const bool asks = known && known->found.asks;
    const cas::Found f = known ? known->found : cas::Found();
    a.insertText = tx("Write it down");
    a.insert = [canvas, id, line, asks, f, o = a.options, lines = text_.split('\n')](const cas::Answer& r, const QString& p, bool changed) {
        if (!canvas) return;
        const bool value = r.kind == "value" || r.kind == "convert" || r.kind == "list";
        const QString space = lines.value(line).endsWith(' ') ? QString() : QStringLiteral(" ");
        QString s;
        if (changed) s = "\n" + (value ? p + " = " + r.fill : p + QStringLiteral("  →  ") + r.text);
        else if (asks) s = space + cas::withCurrency(r.fill, f, o);
        else if (value) s = space + "= " + cas::withCurrency(r.fill, f, o);
        else s = "\n" + r.text;
        canvas->addToText(id, line, s);
        canvas->setFocus();
    };
    a.place = [canvas, id](const QImage& img, const QString&) {
        if (!canvas) return;
        const auto hit = canvas->board()->find(id);
        const QRectF at = hit ? hit.item->bounds() : QRectF(canvas->center(), QSizeF(0, 0));
        const double k = hit && hit.item->kind() == Item::Text ? qMax(.4, std::static_pointer_cast<const TextItem>(hit.item)->size * std::static_pointer_cast<const TextItem>(hit.item)->scale / 24) : 1;
        canvas->insertPicture(img, QSizeF(img.size()) / 2 * k, QPointF(at.left(), at.bottom() + 24 * k), tx("Math"));
        canvas->setFocus();
    };
    QRect anchor(chip_->mapToGlobal(QPoint(0, 0)), chip_->size());
    if (!chip_->isVisible()) {
        const QRectF w = item->bounds();
        anchor = QRectF(canvas_->toWidget(w.topLeft()), canvas_->toWidget(w.bottomRight())).toAlignedRect();
        anchor.moveTopLeft(canvas_->mapToGlobal(anchor.topLeft()));
    }
    c->open(a, anchor);
    return c;
}

MathCard* BoardMath::openCard() {
    if (!shown_.answer.ok) return nullptr;
    if (!canvas_->currentText()) return ink_.ids.isEmpty() ? nullptr : inkCard();
    return card(shown_.found.problem, &shown_, shown_.line);
}

bool BoardMath::canRead() const {
    if (canvas_->currentText() || !chosenInk().isEmpty()) return true;
    const auto items = canvas_->selectedItems();
    return items.size() == 1 && items.first()->kind() == Item::Image;
}

MathCard* BoardMath::solve() {
    const auto item = canvas_->currentText();
    if (!item) {
        if (const auto ids = chosenInk(); !ids.isEmpty()) {
            if (ink_.ids != ids) {  // not read yet
                ink_.ids = ids;
                ink_.asked = true;
                ink_.reading = {};
                ink_.key.clear();
                ink_.where = {};
                polygons(ids, &ink_.where);
                shown_ = {};
            }
            return inkCard();
        }
        const auto items = canvas_->selectedItems();
        if (items.size() == 1 && items.first()->kind() == Item::Image) return pictureCard(items.first()->id);
        if (!ink_.ids.isEmpty() && shown_.answer.ok) return inkCard();
        return nullptr;
    }
    if (shown_.answer.ok && !busy_ && !timer_.isActive()) return openCard();
    text_ = item->doc()->toPlainText();
    const int at = qMax(0, canvas_->textLine());
    const QString s = canvas_->editingText() ? text_.split('\n').value(at) : text_;
    if (s.trimmed().isEmpty()) return nullptr;
    return card(s.trimmed(), nullptr, at);
}
