#include "templates.h"

#include <QDate>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolButton>
#include <QVBoxLayout>

#include "../i18n.h"
#include "../theme.h"
#include "../widgets.h"
#include "../winapi.h"

namespace templates {
namespace {
// Puts things on a board in their own little coordinate system.
struct Maker {
    QVector<ItemPtr> out;
    QColor ink, soft, panel;
    const QColor colors[6] = {QColor("#ff7a3d"), QColor("#3d8bff"), QColor("#2fae6b"), QColor("#b57bff"), QColor("#ffb03d"), QColor("#35c4c4")};

    explicit Maker(const QColor& paper) {
        const bool dark = paper.lightness() < 128;
        ink = dark ? QColor("#f4f4f6") : QColor("#1d1d20");
        soft = dark ? QColor("#8a8a94") : QColor("#7a7a84");
        panel = dark ? QColor(255, 255, 255, 12) : QColor(0, 0, 0, 10);
    }
    int shape(ShapeItem::Type type, double x, double y, double w, double h, const QColor& fill, const QColor& stroke = Qt::transparent, double width = 2) {
        auto s = std::make_shared<ShapeItem>();
        s->type = type;
        s->c = QPointF(x + w / 2, y + h / 2);
        s->w = w;
        s->h = h;
        s->fill = fill;
        s->stroke = stroke.alpha() ? stroke : fill;
        s->width = width;
        out << s;
        return s->id;
    }
    int text(double x, double y, const QString& words, double size, const QColor& c, double boxW = 0, bool bold = false, Qt::Alignment al = Qt::AlignLeft, double boxH = 0) {
        auto t = std::make_shared<TextItem>();
        t->size = size;
        t->color = c;
        if (boxW > 0) t->boxW = qMax(10.0, boxW - 2 * t->margin());
        auto d = t->copyDoc();
        QTextCursor cur(d.get());
        QTextCharFormat f;
        if (bold) f.setFontWeight(QFont::DemiBold);
        cur.setCharFormat(f);
        cur.insertText(words);
        if (al != Qt::AlignLeft) {
            QTextBlockFormat bf;
            bf.setAlignment(al);
            cur.select(QTextCursor::Document);
            cur.mergeBlockFormat(bf);
        }
        TextItem::applyWidth(d.get(), t->boxW);
        t->setDoc(d);
        t->layout();
        t->setTopLeft(QPointF(x, y));
        if (boxH > 0) t->c.setY(y + boxH / 2);
        if (boxW > 0) t->c.setX(x + boxW / 2);
        out << t;
        return t->id;
    }
    void sticky(double x, double y, const QString& words, const QColor& c, double side = 130) {
        auto t = std::make_shared<TextItem>();
        t->sticky = true;
        t->fill = c;
        t->color = QColor("#1d1d20");
        t->size = 16;
        t->boxW = side - 2 * t->margin();
        t->minH = side;
        auto d = t->copyDoc();
        QTextCursor(d.get()).insertText(words);
        TextItem::applyWidth(d.get(), t->boxW);
        t->setDoc(d);
        t->layout();
        t->setTopLeft(QPointF(x, y));
        out << t;
    }
    // a shape with words in it, kept together
    int box(ShapeItem::Type type, double x, double y, double w, double h, const QString& words, const QColor& c, double size = 17) {
        QColor fill = c;
        fill.setAlpha(46);
        const int id = shape(type, x, y, w, h, fill, c);
        const int g = Item::newId();
        edit()->group = g;
        text(x, y, words, size, ink, w, true, Qt::AlignHCenter, h);
        edit()->group = g;
        return id;
    }
    void line(int from, int to, int route = ShapeItem::Elbow, const QColor& c = {}, int head = ShapeItem::Filled, QPointF toAt = {}) {
        auto s = std::make_shared<ShapeItem>();
        s->type = ShapeItem::Arrow;
        s->stroke = c.isValid() ? c : soft;
        s->width = 2;
        s->route = route;
        s->headB = head;
        s->fromId = from;
        s->toId = to;
        s->toAt = toAt;
        QPointF a, b;
        for (auto& i : out) {
            if (i->id == from) a = i->c;
            if (i->id == to) b = i->c;
        }
        s->setEnds(a, b);
        out << s;
    }
    void plain(QPointF a, QPointF b, const QColor& c, double width = 1.6) {
        auto s = std::make_shared<ShapeItem>();
        s->type = ShapeItem::Line;
        s->stroke = c;
        s->width = width;
        s->setEnds(a, b);
        out << s;
    }
    void frame(double x, double y, double w, double h, const QString& title) {
        auto f = std::make_shared<FrameItem>();
        f->c = QPointF(x + w / 2, y + h / 2);
        f->w = w;
        f->h = h;
        f->title = title;
        f->fill = panel;
        f->line = soft;
        out << f;
    }

private:
    Item* edit() { return const_cast<Item*>(out.last().get()); }
};

QColor tint(QColor c, int a) {
    c.setAlpha(a);
    return c;
}
}  // namespace

const QVector<Info>& all() {
    static const QVector<Info> list = {
        {"kanban", "Kanban board", "To do, doing, done"},
        {"mindmap", "Mind map", "One idea and where it leads"},
        {"flow", "Flowchart", "Steps and decisions"},
        {"week", "Weekly plan", "Seven days side by side"},
        {"month", "Month calendar", "This month's days"},
        {"retro", "Retrospective", "What went well, what didn't"},
        {"swot", "SWOT", "Strengths, weaknesses, chances, risks"},
        {"pros", "Pros and cons", "Weighing up a choice"},
        {"story", "Storyboard", "Scenes, each a page for presenting"},
        {"wire", "Wireframe", "A phone and a web page to lay out"},
        {"timeline", "Timeline", "Milestones one after the other"},
        {"matrix", "Priorities", "Urgent or important"},
    };
    return list;
}

QVector<ItemPtr> make(const QString& id, const QColor& paper) {
    Maker m(paper);
    using S = ShapeItem;
    const QColor note("#ffd27a"), green("#a8e6a1"), blue("#9ad7ff"), pink("#ffb3d9");
    if (id == "kanban") {
        const QString names[] = {tx("To do"), tx("Doing"), tx("Done")};
        const QColor c[] = {m.colors[1], m.colors[4], m.colors[2]};
        for (int i = 0; i < 3; ++i) {
            const double x = i * 330;
            m.shape(S::RoundRect, x, 0, 310, 640, tint(c[i], 26), tint(c[i], 120), 1.5);
            m.text(x + 14, 12, names[i], 24, c[i], 0, true);
        }
        m.sticky(20, 70, tx("First task"), note);
        m.sticky(160, 70, tx("Second task"), note);
        m.sticky(350, 70, tx("In the works"), blue);
        m.sticky(680, 70, tx("Finished"), green);
    } else if (id == "mindmap") {
        const int mid = m.box(S::Ellipse, -130, -55, 260, 110, tx("Main idea"), m.colors[0], 24);
        const QString words[] = {tx("Branch one"), tx("Branch two"), tx("Branch three"), tx("Branch four"), tx("Branch five"), tx("Branch six")};
        for (int i = 0; i < 6; ++i) {
            const bool right = i < 3;
            const double y = -190 + (i % 3) * 160.0;
            const int b = m.box(S::RoundRect, right ? 280 : -460, y, 180, 60, words[i], m.colors[i]);
            m.line(mid, b, S::Curve, m.colors[i], S::NoHead);
        }
    } else if (id == "flow") {
        const int a = m.box(S::RoundRect, 0, 0, 180, 64, tx("Start"), m.colors[2]);
        const int b = m.box(S::Rect, 0, 130, 180, 70, tx("A step"), m.colors[1]);
        const int c = m.box(S::Diamond, -20, 270, 220, 130, tx("A question?"), m.colors[4]);
        const int d = m.box(S::Rect, 0, 480, 180, 70, tx("If yes"), m.colors[1]);
        const int e = m.box(S::Rect, 310, 300, 180, 70, tx("If no"), m.colors[1]);
        const int f = m.box(S::RoundRect, 0, 620, 180, 64, tx("End"), m.colors[0]);
        m.line(a, b);
        m.line(b, c);
        m.line(c, d);
        m.line(c, e);
        m.line(d, f);
        m.line(e, f, S::Elbow, {}, S::Filled, QPointF(.5, 0));
        m.text(100, 412, tx("yes"), 15, m.soft);
        m.text(222, 304, tx("no"), 15, m.soft);
    } else if (id == "week") {
        const QLocale loc = i18n::locale();
        for (int i = 0; i < 7; ++i) {
            const int day = (int(loc.firstDayOfWeek()) - 1 + i) % 7 + 1;
            const double x = i * 190;
            const QColor c = day >= 6 ? m.colors[0] : m.colors[1];
            m.shape(S::RoundRect, x, 0, 180, 46, tint(c, 60), tint(c, 150), 1.4);
            m.text(x, 0, loc.dayName(day), 18, m.ink, 180, true, Qt::AlignHCenter, 46);
            m.shape(S::RoundRect, x, 54, 180, 460, m.panel, tint(m.soft, 90), 1.2);
        }
    } else if (id == "month") {
        const QLocale loc = i18n::locale();
        const QDate first(QDate::currentDate().year(), QDate::currentDate().month(), 1);
        m.text(0, -62, loc.standaloneMonthName(first.month()) + ' ' + QString::number(first.year()), 34, m.ink, 0, true);
        const int lead = (first.dayOfWeek() - int(loc.firstDayOfWeek()) + 7) % 7;
        for (int i = 0; i < 7; ++i) m.text(i * 150, 0, loc.dayName((int(loc.firstDayOfWeek()) - 1 + i) % 7 + 1, QLocale::ShortFormat), 16, m.soft, 150, true, Qt::AlignHCenter);
        for (int d = 1; d <= first.daysInMonth(); ++d) {
            const int k = lead + d - 1;
            const double x = (k % 7) * 150, y = 36 + (k / 7) * 116;
            const bool today = QDate::currentDate().day() == d;
            m.shape(S::Rect, x, y, 146, 112, today ? tint(m.colors[0], 40) : m.panel, tint(today ? m.colors[0] : m.soft, 110), 1.2);
            m.text(x + 4, y + 2, QString::number(d), 16, today ? m.colors[0] : m.ink, 0, true);
        }
    } else if (id == "retro") {
        const QString names[] = {tx("Went well"), tx("Could be better"), tx("To try next")};
        const QColor c[] = {m.colors[2], m.colors[0], m.colors[1]}, n[] = {green, pink, blue};
        for (int i = 0; i < 3; ++i) {
            const double x = i * 330;
            m.shape(S::RoundRect, x, 0, 310, 480, tint(c[i], 26), tint(c[i], 120), 1.5);
            m.text(x + 14, 12, names[i], 22, c[i], 0, true);
            m.sticky(x + 20, 68, {}, n[i]);
            m.sticky(x + 160, 68, {}, n[i]);
        }
    } else if (id == "swot") {
        const QString names[] = {tx("Strengths"), tx("Weaknesses"), tx("Opportunities"), tx("Threats")};
        const int k[] = {2, 0, 1, 3};
        for (int i = 0; i < 4; ++i) {
            const double x = (i % 2) * 420, y = (i / 2) * 300;
            m.shape(S::RoundRect, x, y, 405, 285, tint(m.colors[k[i]], 30), tint(m.colors[k[i]], 140), 1.6);
            m.text(x + 14, y + 10, names[i], 24, m.colors[k[i]], 0, true);
        }
    } else if (id == "pros") {
        m.text(0, -64, tx("What is this about?"), 30, m.ink, 0, true);
        const QString names[] = {tx("For"), tx("Against")};
        const QColor c[] = {m.colors[2], QColor("#ff4d3d")};
        for (int i = 0; i < 2; ++i) {
            m.shape(S::RoundRect, i * 400, 0, 385, 460, tint(c[i], 26), tint(c[i], 130), 1.6);
            m.text(i * 400 + 14, 10, names[i], 24, c[i], 0, true);
            m.sticky(i * 400 + 20, 66, {}, i ? pink : green);
        }
    } else if (id == "story") {
        for (int i = 0; i < 6; ++i) {
            const double x = (i % 3) * 420, y = (i / 3) * 360;
            m.frame(x, y, 400, 225, tx("Scene %1").arg(i + 1));
            m.text(x, y + 232, tx("What happens, and what is said"), 16, m.soft, 400);
        }
    } else if (id == "wire") {
        m.frame(0, 0, 300, 620, tx("Phone"));
        m.shape(S::RoundRect, 10, 10, 280, 50, tint(m.soft, 50), tint(m.soft, 150), 1.4);
        m.text(10, 10, tx("Title"), 18, m.ink, 280, true, Qt::AlignHCenter, 50);
        m.shape(S::Rect, 10, 74, 280, 160, tint(m.soft, 30), tint(m.soft, 120), 1.4);
        m.plain({10, 74}, {290, 234}, tint(m.soft, 120));
        m.plain({290, 74}, {10, 234}, tint(m.soft, 120));
        for (int i = 0; i < 3; ++i) m.shape(S::RoundRect, 10, 252 + i * 70, 280, 56, m.panel, tint(m.soft, 120), 1.4);
        m.shape(S::RoundRect, 60, 540, 180, 50, tint(m.colors[0], 160), m.colors[0], 1.4);
        m.text(60, 540, tx("Button"), 17, m.ink, 180, true, Qt::AlignHCenter, 50);
        m.frame(380, 0, 800, 620, tx("Web page"));
        m.shape(S::Rect, 380, 0, 800, 60, tint(m.soft, 50), tint(m.soft, 120), 1.4);
        m.text(396, 0, tx("Name"), 20, m.ink, 0, true, Qt::AlignLeft, 60);
        m.shape(S::Rect, 400, 80, 220, 520, m.panel, tint(m.soft, 120), 1.4);
        m.shape(S::Rect, 640, 80, 520, 240, tint(m.soft, 30), tint(m.soft, 120), 1.4);
        m.plain({640, 80}, {1160, 320}, tint(m.soft, 120));
        m.plain({1160, 80}, {640, 320}, tint(m.soft, 120));
        for (int i = 0; i < 3; ++i) m.shape(S::RoundRect, 640 + i * 178, 340, 164, 120, m.panel, tint(m.soft, 120), 1.4);
    } else if (id == "timeline") {
        m.plain({0, 0}, {1100, 0}, m.soft, 3);
        for (int i = 0; i < 5; ++i) {
            const double x = 70 + i * 240;
            m.shape(S::Ellipse, x - 14, -14, 28, 28, m.colors[i], paper, 3);
            const bool up = i % 2 == 0;
            m.plain({x, up ? -14.0 : 14.0}, {x, up ? -60.0 : 60.0}, m.soft);
            m.text(x - 90, up ? -128 : 64, tx("Milestone %1").arg(i + 1), 19, m.colors[i], 180, true, Qt::AlignHCenter);
            m.text(x - 90, up ? -100 : 92, tx("When"), 15, m.soft, 180, false, Qt::AlignHCenter);
        }
    } else if (id == "matrix") {
        const QString names[] = {tx("Do now"), tx("Plan"), tx("Hand over"), tx("Leave")};
        const int k[] = {0, 1, 4, 5};
        for (int i = 0; i < 4; ++i) {
            const double x = (i % 2) * 400, y = (i / 2) * 290;
            m.shape(S::RoundRect, x, y, 385, 275, tint(m.colors[k[i]], 32), tint(m.colors[k[i]], 140), 1.6);
            m.text(x + 14, y + 10, names[i], 23, m.colors[k[i]], 0, true);
        }
        m.text(0, -36, tx("Urgent"), 18, m.soft, 385, true, Qt::AlignHCenter);
        m.text(400, -36, tx("Not urgent"), 18, m.soft, 385, true, Qt::AlignHCenter);
        m.text(-120, 0, tx("Important"), 18, m.soft, 110, true, Qt::AlignRight, 275);
        m.text(-120, 290, tx("Less so"), 18, m.soft, 110, true, Qt::AlignRight, 275);
    }
    return m.out;
}

void place(QVector<ItemPtr>& items, QPointF middle) {
    QRectF b;
    for (auto& i : items) b |= i->outline().boundingRect();
    for (auto& i : items) const_cast<Item*>(i.get())->c += middle - b.center();
}

QPixmap picture(const QString& id, const QColor& paper, const QSize& size, double dpr) {
    Board board;
    board.setStartBackground(paper);
    for (auto& i : make(id, paper)) board.addItem(board.active(), i);
    board.touch();
    QRectF b = board.contentBounds().adjusted(-20, -20, 20, 20);
    const double s = qMin(size.width() * dpr / b.width(), size.height() * dpr / b.height());
    const QImage img = board.render(board.root(), b, s, Qt::transparent);
    QPixmap pm(size * dpr);
    pm.fill(paper);
    QPainter p(&pm);
    p.drawImage((pm.width() - img.width()) / 2, (pm.height() - img.height()) / 2, img);
    p.end();
    pm.setDevicePixelRatio(dpr);
    return pm;
}
}  // namespace templates

// ---------------------------------------------------------------- dialog
namespace {
class TemplateCard : public QToolButton {
public:
    TemplateCard(const templates::Info& i, const QColor& paper) : name_(tx(i.name)), note_(tx(i.note)) {
        setFixedSize(216, 176);
        setAccessibleName(name_);
        setAccessibleDescription(note_);
        setFocusPolicy(Qt::StrongFocus);
        pm_ = templates::picture(i.id, paper, QSize(200, 112), devicePixelRatioF());
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const auto& t = theme::t();
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        p.setPen(QPen(hasFocus() ? t.accent : underMouse() ? t.text3 : t.border, hasFocus() ? 2 : 1));
        p.setBrush(underMouse() ? t.hover : t.panel);
        p.drawRoundedRect(r, 10, 10);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(8, 8, 200, 112), 6, 6);
        p.save();
        p.setClipPath(clip);
        p.drawPixmap(8, 8, pm_);
        p.restore();
        p.setFont(theme::font(theme::Type::Strong));
        p.setPen(t.text);
        p.drawText(QRect(12, 124, 192, 22), Qt::AlignVCenter, name_);
        p.setFont(theme::font(theme::Type::Caption));
        p.setPen(t.text2);
        p.drawText(QRect(12, 146, 192, 20), Qt::AlignVCenter, p.fontMetrics().elidedText(note_, Qt::ElideRight, 192));
    }

private:
    QString name_, note_;
    QPixmap pm_;
};
}  // namespace

TemplatesDialog::TemplatesDialog(const QColor& paper, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tx("Templates"));
    resize(740, 560);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(12);
    v->addWidget(theme::label("Templates", theme::Type::Title));
    v->addWidget(theme::label("They become ordinary objects, in the middle of what you see. Change whatever you like.", theme::Type::Body, "dim"));
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* inner = new QWidget;
    auto* g = new QGridLayout(inner);
    g->setContentsMargins(0, 0, 0, 0);
    g->setSpacing(10);
    int i = 0;
    for (auto& t : templates::all()) {
        auto* c = new TemplateCard(t, paper);
        connect(c, &QToolButton::clicked, this, [this, id = t.id] {
            picked_ = id;
            accept();
        });
        g->addWidget(c, i / 3, i % 3);
        ++i;
    }
    g->setColumnStretch(3, 1);
    scroll->setWidget(inner);
    v->addWidget(scroll, 1);
    winapi::setCaptionColor(winId(), theme::t().panel);
}
