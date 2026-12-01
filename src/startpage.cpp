#include "startpage.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QTimer>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include "ide/syntax.h"
#include "i18n.h"
#include "motion.h"
#include "theme.h"
#include "widgets.h"

using theme::t;

namespace {
// A big button with an icon, a title, a line of text and its shortcut.
class BigCard : public QAbstractButton {
public:
    BigCard(const QString& icon, const QString& title, const QString& text, const QString& keys, const QColor& tint)
        : icon_(icon), title_(title), textLine_(text), keys_(keys), tint_(tint), press_(this, [this] { update(); }) {
        setMouseTracking(true);
        connect(this, &QAbstractButton::pressed, this, [this] { press_.to(1, motion::FASTER); });
        connect(this, &QAbstractButton::released, this, [this] { press_.to(0, motion::NORMAL); });
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(132);
        setMinimumWidth(150);
        setFocusPolicy(Qt::TabFocus);
        setAccessibleName(title);
        anim_ = new QVariantAnimation(this);
        anim_->setEasingCurve(QEasingCurve::OutCubic);
        connect(anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            h_ = v.toDouble();
            update();
        });
    }

protected:
    void run(double to) {
        anim_->stop();
        anim_->setStartValue(h_);
        anim_->setEndValue(to);
        anim_->setDuration(theme::motion() ? motion::ms(motion::FAST) : 1);
        anim_->start();
    }
    void enterEvent(QEnterEvent* e) override {
        at_ = e->position();
        run(1);
    }
    void leaveEvent(QEvent*) override { run(0); }
    void mouseMoveEvent(QMouseEvent* e) override {
        at_ = e->position();
        if (motion::on()) update();
        QAbstractButton::mouseMoveEvent(e);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (press_.now() > 0) {  // it gives way a little
            p.translate(width() / 2.0, height() / 2.0);
            p.scale(1 - .02 * press_.now(), 1 - .02 * press_.now());
            p.translate(-width() / 2.0, -height() / 2.0);
        }
        const QRectF r = QRectF(rect()).adjusted(.5, .5 + (1 - h_) * 3, -.5, -.5 - h_ * 3);
        QPainterPath path;
        path.addRoundedRect(r, 12, 12);
        p.fillPath(path, t().panel);
        // a little of the card's own colour, more when pointed at
        QLinearGradient g(r.topLeft(), r.bottomRight());
        QColor a = tint_, b = tint_;
        a.setAlphaF(float(.10 + .10 * h_));
        b.setAlphaF(0);
        g.setColorAt(0, a);
        g.setColorAt(.75, b);
        p.fillPath(path, g);
        if (h_ > 0 && motion::on()) {  // a light where the mouse is
            QRadialGradient light(at_, qMax(r.width(), r.height()) * .62);
            QColor in = tint_;
            in.setAlphaF(float(.17 * h_));
            QColor out = tint_;
            out.setAlphaF(0);
            light.setColorAt(0, in);
            light.setColorAt(1, out);
            p.fillPath(path, light);
        }
        QColor line = t().line;
        if (h_ > 0) line = QColor(int(line.red() + (tint_.red() - line.red()) * h_ * .6), int(line.green() + (tint_.green() - line.green()) * h_ * .6), int(line.blue() + (tint_.blue() - line.blue()) * h_ * .6));
        p.setPen(QPen(hasFocus() ? t().accent : line, hasFocus() ? 1.6 : 1));
        p.drawPath(path);
        const double grow = motion::on() ? 2 * h_ : 0;
        const QRectF badge = QRectF(r.left() + 16, r.top() + 16, 36, 36).adjusted(-grow, -grow, grow, grow);
        QColor bg = tint_;
        bg.setAlphaF(.18f);
        p.setPen(Qt::NoPen);
        p.setBrush(bg);
        p.drawRoundedRect(badge, 9, 9);
        theme::paintIcon(&p, badge.adjusted(9, 9, -9, -9), icon_, t().dark ? tint_.lighter(112) : tint_.darker(120));
        const bool low = height() < 110;  // the words beside the badge instead of below it
        const double tx = low ? badge.right() + 14 : r.left() + 16, ty = low ? r.center().y() - 22 : r.bottom() - 60;
        if (!keys_.isEmpty() && width() > 190) KeyCaps::paint(&p, QRect(0, int(badge.top()), int(r.right()) - 14, 34), keys_);
        p.setFont(theme::font(theme::Type::Subtitle));
        p.setPen(t().text);
        p.drawText(QRectF(tx, ty, r.right() - tx - 12, 24), Qt::AlignVCenter, title_);
        p.setFont(theme::font(theme::Type::Body));
        p.setPen(t().text2);
        p.drawText(QRectF(tx, ty + 23, r.right() - tx - 12, 22), Qt::AlignVCenter, p.fontMetrics().elidedText(textLine_, Qt::ElideRight, int(r.right() - tx - 12)));
    }

private:
    QString icon_, title_, textLine_, keys_;
    QColor tint_;
    QVariantAnimation* anim_;
    double h_ = 0;
    QPointF at_;
    motion::Value press_;
};

class RecentRow : public QAbstractButton {
public:
    RecentRow(const QIcon& icon, const QString& title, const QString& detail, const QString& when) : icon_(icon), title_(title), detail_(detail), when_(when), hover_(this, [this] { update(); }) {
        setFixedHeight(40);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
        setToolTip(detail);
        setAccessibleName(title);
    }

protected:
    void enterEvent(QEnterEvent*) override { hover_.to(1, motion::FASTER, motion::Ease::Fade); }
    void leaveEvent(QEvent*) override { hover_.to(0, motion::FAST, motion::Ease::Fade); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const double k = hasFocus() ? 1 : hover_.now();
        if (k > 0) {
            p.setPen(hasFocus() ? QPen(t().accent, 1) : Qt::NoPen);
            QColor c = t().hover;
            c.setAlphaF(float(c.alphaF() * k));
            p.setBrush(c);
            p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 8, 8);
        }
        if (motion::on()) p.translate(3 * hover_.now(), 0);
        icon_.paint(&p, QRect(12, 12, 16, 16));
        p.setFont(theme::font(theme::Type::Body));
        p.setPen(t().text);
        const int x = 40;
        const QString title = p.fontMetrics().elidedText(title_, Qt::ElideRight, qMax(60, width() / 2));
        p.drawText(QRect(x, 0, width() / 2, height()), Qt::AlignVCenter, title);
        const int used = x + p.fontMetrics().horizontalAdvance(title) + 12;
        p.setFont(theme::font(theme::Type::Caption));
        p.setPen(t().text3);
        const int wr = p.fontMetrics().horizontalAdvance(when_);
        p.drawText(QRect(0, 0, width() - 12, height()), Qt::AlignVCenter | Qt::AlignRight, when_);
        if (width() - used - wr - 30 > 40) p.drawText(QRect(used, 0, width() - used - wr - 30, height()), Qt::AlignVCenter, p.fontMetrics().elidedText(detail_, Qt::ElideMiddle, width() - used - wr - 30));
    }

private:
    QIcon icon_;
    QString title_, detail_, when_;
    motion::Value hover_;
};

QString ago(const QDateTime& d) {
    if (!d.isValid()) return {};
    const qint64 s = d.secsTo(QDateTime::currentDateTime());
    if (s < 60) return "just now";
    if (s < 3600) return QString("%1 min ago").arg(s / 60);
    if (s < 86400) return QString("%1 h ago").arg(s / 3600);
    if (s < 86400 * 14) return QString("%1 %2 ago").arg(s / 86400).arg(s / 86400 == 1 ? "day" : "days");
    return QLocale().toString(d.date(), QLocale::ShortFormat);
}
}  // namespace

WelcomePage::WelcomePage(QWidget* parent) : Page(parent) {
    untitled_ = tx("Start");
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* page = new QWidget;
    scroll->setWidget(page);
    auto* h = new QHBoxLayout(page);
    h->setContentsMargins(24, 0, 24, 24);
    h->addStretch(1);
    column_ = new QWidget;
    column_->setMaximumWidth(820);
    auto* v = new QVBoxLayout(column_);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    h->addWidget(column_, 20);
    h->addStretch(1);

    v->addStretch(2);
    v->addSpacing(28);
    head_ = new QWidget;
    auto* head = new QHBoxLayout(head_);
    head->setContentsMargins(0, 0, 0, 0);
    head->setSpacing(16);
    auto* logo = new QLabel;
    logo->setPixmap(QApplication::windowIcon().pixmap(52, 52));
    logo->setFixedSize(52, 52);
    logo->setScaledContents(true);
    head->addWidget(logo);
    auto* words = new QVBoxLayout;
    words->setSpacing(0);
    words->addWidget(theme::label("Freepad", theme::Type::Display));
    words->addWidget(theme::label("Notes, code and whiteboards in one small window", theme::Type::Body, "dim"));
    head->addLayout(words, 1);
    v->addWidget(head_);
    v->addSpacing(28);

    cards_ = new QWidget;
    auto* g = new QHBoxLayout(cards_);
    g->setContentsMargins(0, 0, 0, 0);
    g->setSpacing(12);
    auto* note = new BigCard("note", tx("Note"), tx("Just write"), "Ctrl+N", QColor("#ff7a3d"));
    auto* code = new BigCard("code", tx("Code"), tx("A small IDE, any language"), "Ctrl+Alt+N", QColor("#5b9dff"));
    auto* board = new BigCard("board", tx("Whiteboard"), tx("Draw and type anywhere"), "Ctrl+Shift+B", QColor("#a383ff"));
    for (auto* c : {note, code, board}) g->addWidget(c, 1);
    v->addWidget(cards_);
    v->addSpacing(14);
    connect(note, &QAbstractButton::clicked, this, &WelcomePage::newNote);
    connect(code, &QAbstractButton::clicked, this, &WelcomePage::newCode);
    connect(board, &QAbstractButton::clicked, this, &WelcomePage::newBoard);

    quick_ = new QWidget;
    auto* open = new QHBoxLayout(quick_);
    open->setContentsMargins(0, 0, 0, 0);
    open->setSpacing(8);
    auto quick = [&](const QString& icon, const QString& text, auto signal) {
        auto* b = new QPushButton(" " + text);
        b->setProperty("kind", "ghost");
        b->setIcon(theme::icon(icon));
        b->setIconSize(QSize(15, 15));
        connect(b, &QPushButton::clicked, this, signal);
        open->addWidget(b);
    };
    quick("open", "Open file", &WelcomePage::openFile);
    quick("folder_open", "Open folder", &WelcomePage::openFolder);
    quick("settings", "Settings", &WelcomePage::settings);
    open->addStretch(1);
    v->addWidget(quick_);
    v->addSpacing(24);

    waitBox_ = new QWidget;
    auto* wb = new QVBoxLayout(waitBox_);
    wb->setContentsMargins(0, 0, 0, 18);
    wb->setSpacing(0);
    auto* wl = theme::label("From last time", theme::Type::Strong, "dim");
    wl->setContentsMargins(12, 0, 0, 6);
    wb->addWidget(wl);
    wait_ = new QVBoxLayout;
    wait_->setSpacing(0);
    wb->addLayout(wait_);
    v->addWidget(waitBox_);
    waitBox_->hide();

    recentBox_ = new QWidget;
    auto* rb = new QVBoxLayout(recentBox_);
    rb->setContentsMargins(0, 0, 0, 0);
    rb->setSpacing(0);
    auto* rl = theme::label("Recent", theme::Type::Strong, "dim");
    rl->setContentsMargins(12, 0, 0, 6);
    rb->addWidget(rl);
    recent_ = new QVBoxLayout;
    recent_->setSpacing(0);
    rb->addLayout(recent_);
    v->addWidget(recentBox_);

    tips_ = new QWidget;
    auto* th = new QHBoxLayout(tips_);
    th->setContentsMargins(12, 22, 0, 0);
    th->setSpacing(10);
    auto* tip = theme::label("Find any command, file or language with", theme::Type::Body, "hint");
    th->addWidget(tip);
    th->addWidget(new KeyCaps("Ctrl+Shift+P"));
    th->addStretch(1);
    v->addWidget(tips_);
    v->addStretch(3);
}

QIcon WelcomePage::icon() const { return theme::icon("home", theme::Tint::Dim); }

void WelcomePage::setWaiting(const QList<AppCore::Waiting>& unsaved, const QStringList& all) {
    while (QLayoutItem* it = wait_->takeAt(0)) {
        if (it->widget()) {
            it->widget()->hide();
            it->widget()->deleteLater();
        }
        delete it;
    }
    for (auto& u : unsaved) {
        auto* r = new RecentRow(u.icon, u.title, u.detail, u.note);
        r->setAccessibleName(u.title + ", " + u.note);
        connect(r, &QAbstractButton::clicked, this, [this, id = u.uid] { emit bringBack(id); });
        wait_->addWidget(r);
    }
    // all of them at once, unless that is the same
    if (all.size() > unsaved.size() || all.size() > 1) {
        const QString s = all.size() == 1 ? tx("Bring back the tab") : tx("Bring back all %1 tabs").arg(all.size());
        auto* r = new RecentRow(theme::icon("history", theme::Tint::Dim), s, all.mid(0, 12).join(",  "), {});
        connect(r, &QAbstractButton::clicked, this, &WelcomePage::bringBackAll);
        wait_->addWidget(r);
    }
    waitBox_->setVisible(!all.isEmpty());
}

void WelcomePage::setRecent(const QStringList& files, const QStringList& folders) {
    while (QLayoutItem* it = recent_->takeAt(0)) {
        if (it->widget()) it->widget()->deleteLater();
        delete it;
    }
    int n = 0;
    auto add = [&](const QString& path, bool dir) {
        const QFileInfo fi(path);
        if (!fi.exists() || n >= 8) return;
        ++n;
        auto* r = new RecentRow(theme::fileIcon(path, dir), fi.fileName().isEmpty() ? QDir::toNativeSeparators(path) : fi.fileName(), QDir::toNativeSeparators(dir ? path : fi.absolutePath()), dir ? QString("folder") : ago(fi.lastModified()));
        connect(r, &QAbstractButton::clicked, this, [this, path] { emit openRecent(path); });
        recent_->addWidget(r);
    };
    for (int i = 0; i < qMin<qsizetype>(2, folders.size()); ++i) add(folders[i], true);
    for (auto& f : files) add(f, false);
    recentBox_->setVisible(n > 0);
}

QList<QWidget*> WelcomePage::parts() const {
    QList<QWidget*> l{head_};
    for (auto* c : cards_->findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly)) l << c;
    l << quick_;
    for (auto* box : {waitBox_, recentBox_})
        for (auto* w : box->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (!w->isHidden()) l << w;
    l << tips_;
    return l;
}

void WelcomePage::showEvent(QShowEvent* e) {
    Page::showEvent(e);
    if (entered_) return;
    entered_ = true;
    QTimer::singleShot(0, this, [this] {  // the first thing to be seen
        if (!window()->findChild<motion::Stage*>()) motion::cascade(this, parts());
    });
}

void WelcomePage::resizeEvent(QResizeEvent* e) {
    Page::resizeEvent(e);
    // in a small window the cards stack up instead of getting too narrow
    auto* box = static_cast<QHBoxLayout*>(cards_->layout());
    box->setDirection(width() < 560 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    for (auto* c : cards_->findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly)) c->setFixedHeight(width() < 560 ? 68 : 132);
    tips_->setVisible(height() > 420);
    box->setSpacing(width() < 560 ? 8 : 12);
}
