#include "stickynote.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QSettings>
#include <QTextBlock>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>

#include "appcore.h"
#include "i18n.h"
#include "ide/editor.h"
#include "mainwindow.h"
#include "textpage.h"
#include "theme.h"
#include "winapi.h"

using theme::t;

namespace {
const int HEAD = 30, EDGE = 6;
QColor mix(const QColor& a, const QColor& b, double k) { return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * k), float(a.greenF() + (b.greenF() - a.greenF()) * k), float(a.blueF() + (b.blueF() - a.blueF()) * k)); }
}  // namespace

const QVector<QPair<QString, QColor>>& StickyNote::colors() {
    static const QVector<QPair<QString, QColor>> v{{"yellow", QColor("#f2c94c")}, {"orange", QColor("#ff8a4c")}, {"pink", QColor("#f27aa8")}, {"purple", QColor("#a383ff")}, {"blue", QColor("#5b9dff")}, {"green", QColor("#58c27d")}, {"grey", QColor("#9a9aa6")}};
    return v;
}

StickyNote::StickyNote(TextPage* page, const QJsonObject& how) : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint), page_(page) {
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("stickyNote");
    setMinimumSize(150, HEAD);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(1, 1, 1, 1);
    v->setSpacing(0);
    head_ = new QWidget;
    head_->setFixedHeight(HEAD);
    head_->setCursor(Qt::ArrowCursor);
    auto* h = new QHBoxLayout(head_);
    h->setContentsMargins(6, 0, 4, 0);
    h->setSpacing(0);
    auto button = [&](const QString& icon, const QString& tip, auto f) {
        auto* b = theme::iconButton(icon, tip, 12);
        b->setFixedSize(24, 24);
        connect(b, &QToolButton::clicked, this, f);
        h->addWidget(b);
        return b;
    };
    button("add", "New sticky note", [] { AppCore::get()->newSticky(); });
    name_ = theme::label({}, theme::Type::Caption, "dim");
    name_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    name_->setAttribute(Qt::WA_TransparentForMouseEvents);
    h->addSpacing(4);
    h->addWidget(name_, 1);
    color_btn_ = button("palette", "Colour", [this] {
        QMenu m(this);
        for (auto& c : colors()) {
            QPixmap pm(16, 16);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(c.second);
            p.drawEllipse(2, 2, 12, 12);
            p.end();
            QString n = c.first;
            n[0] = n[0].toUpper();
            QAction* a = m.addAction(QIcon(pm), tx(n), this, [this, id = c.first] { setColor(id); });
            a->setCheckable(true);
            a->setChecked(c.first == color_);
        }
        m.exec(color_btn_->mapToGlobal(QPoint(0, color_btn_->height())));
    });
    pin_ = button("pinned", "Always on top", [this] { setOnTop(!onTop_); });
    button("open", "Open in Freepad", [this] {
        if (MainWindow* w = AppCore::get()->front()) {
            TextPage* p = takePage();
            w->bringToFront();
            w->adoptPage(p);
        }
    });
    button("close", "Close", [this] { close(); });
    v->addWidget(head_);
    page_->setParent(this);
    page_->setCompact(true);
    // what a window shows in its status bar
    auto* unseen = new QWidget(this);
    unseen->hide();
    for (auto* x : page_->statusWidgets()) x->setParent(unseen);
    v->addWidget(page_, 1);
    page_->show();
    head_->installEventFilter(this);
    timer_.setSingleShot(true);
    timer_.setInterval(1500);
    connect(&timer_, &QTimer::timeout, this, [this] {
        keep();
        emit changed();
    });
    connect(page_->editor()->document(), &QTextDocument::contentsChanged, this, [this] {
        title();
        timer_.start();
    });
    connect(page_, &Page::titleChanged, this, &StickyNote::title);
    connect(page_, &TextPage::linkActivated, this, [](const QString& link) {
        if (MainWindow* w = AppCore::get()->front()) {
            w->bringToFront();
            w->openLink(link);
        }
    });
    connect(theme::notifier(), &theme::Notifier::changed, this, &StickyNote::look);

    const QJsonObject o = how["sticky"].toObject();
    color_ = o["color"].toString(AppCore::get()->settings()->value("sticky/color", "yellow").toString());
    onTop_ = o["top"].toBool(true);
    QRect r(o["x"].toInt(), o["y"].toInt(), qMax(150, o["w"].toInt(270)), qMax(90, o["h"].toInt(230)));
    bool seen = false;
    for (auto* s : QGuiApplication::screens()) seen = seen || s->availableGeometry().intersects(QRect(r.topLeft(), QSize(r.width(), HEAD)).adjusted(30, 4, -30, -4));
    if (!o.contains("x") || !seen) {  // new, or its monitor is gone
        const QRect a = QGuiApplication::primaryScreen()->availableGeometry();
        const int n = int(AppCore::get()->stickies().size()) % 8;
        r.moveTopLeft(QPoint(a.right() - r.width() - 40 - 26 * n, a.top() + 60 + 34 * n));
    }
    setGeometry(r);
    height_ = r.height();
    look();
    title();
    if (o["rolled"].toBool()) setRolled(true);
    if (!onTop_) setOnTop(false);
}

StickyNote::~StickyNote() { gone_ = true; }

TextPage* StickyNote::takePage() {
    TextPage* p = page_;
    page_ = nullptr;
    gone_ = true;
    timer_.stop();
    p->disconnect(this);
    p->editor()->document()->disconnect(this);
    p->editor()->setStyleSheet({});
    layout()->removeWidget(p);
    p->setParent(nullptr);
    p->setCompact(false);
    AppCore::get()->forgetSticky(this);
    close();
    return p;
}

QJsonObject StickyNote::state(const QString& dir) const {
    if (!page_) return {};
    QJsonObject o = page_->state(dir);
    if (o.isEmpty()) return o;
    o["uid"] = page_->uid();
    o["name"] = page_->untitledName();
    o["sticky"] = QJsonObject{{"x", x()}, {"y", y()}, {"w", width()}, {"h", rolled_ ? height_ : height()}, {"color", color_}, {"top", onTop_}, {"rolled", rolled_}};
    return o;
}

void StickyNote::bringUp() {
    setRolled(false);
    show();
    raise();
    activateWindow();
    winapi::forceForeground(winId());
    if (page_) page_->setFocus();
}

void StickyNote::setColor(const QString& id) {
    color_ = id;
    AppCore::get()->settings()->setValue("sticky/color", id);
    look();
    timer_.start();
}

void StickyNote::setOnTop(bool on) {
    onTop_ = on;
    winapi::setTopmost(winId(), on);
    theme::setButtonIcon(pin_, on ? "pinned" : "pin");
    timer_.start();
}

void StickyNote::setRolled(bool on) {
    if (on == rolled_ || !page_) return;
    if (on) height_ = height();
    rolled_ = on;
    page_->setVisible(!on);
    if (on) setFixedHeight(HEAD + 2);
    else {
        setMinimumHeight(HEAD);
        setMaximumHeight(QWIDGETSIZE_MAX);
        resize(width(), qMax(90, height_));
    }
    timer_.start();
}

bool StickyNote::keep() {
    if (!page_ || page_->path().isEmpty() || !page_->isModified()) return true;
    if (page_->changedOnDisk()) return false;  // somebody else changed it too
    QString err;
    page_->setProperty("quiet", true);
    const bool ok = page_->save(page_->path(), &err);
    page_->setProperty("quiet", false);
    return ok;
}

void StickyNote::removeNote() {
    if (!page_) return;
    if (!page_->isBlank()) {
        QMessageBox q(QMessageBox::NoIcon, "Freepad", page_->path().isEmpty() ? tx("Throw this note away? This can't be undone.") : tx("Take this note off the desktop? Its file stays."), QMessageBox::Yes | QMessageBox::Cancel, this);
        if (q.exec() != QMessageBox::Yes) return;
    }
    keep();
    gone_ = true;
    close();
}

QColor StickyNote::tint() const {
    for (auto& c : colors())
        if (c.first == color_) return c.second;
    return colors().first().second;
}

void StickyNote::look() {
    if (!page_) return;
    const QColor back = mix(t().editor, tint(), t().dark ? .13 : .22);
    page_->editor()->setStyleSheet(QString("QPlainTextEdit { background: %1; border: none; }").arg(back.name()));
    theme::roundPopup(this);
    update();
}

void StickyNote::title() {
    if (!page_) return;
    QString s;
    if (!page_->path().isEmpty()) s = page_->title();
    else
        for (QTextBlock b = page_->editor()->document()->begin(); b.isValid() && s.isEmpty(); b = b.next()) s = b.text().simplified();
    while (s.startsWith('#')) s = s.mid(1);
    s = s.simplified();
    setWindowTitle(s.isEmpty() ? tx("Sticky note") : s.left(60));
    name_->setText(name_->fontMetrics().elidedText(s, Qt::ElideRight, qMax(20, name_->width())));
}

void StickyNote::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), mix(t().editor, tint(), t().dark ? .13 : .22));
    p.fillRect(QRect(0, 0, width(), HEAD + 1), mix(t().window, tint(), t().dark ? .34 : .55));
    p.setPen(mix(t().border, tint(), .4));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void StickyNote::closeEvent(QCloseEvent* e) {
    QWidget::closeEvent(e);
    AppCore* core = AppCore::exists() ? AppCore::get() : nullptr;
    if (!core) return;
    core->forgetSticky(this);
    if (!gone_ && page_ && !page_->isBlank()) {
        // what isn't in a file waits on the start page
        if (!keep() || page_->path().isEmpty()) {
            core->addWaiting(page_);
            if (MainWindow* w = core->front(); w && w->isVisible()) w->notify("The note waits on the start page.", "note");
            else core->notify("Freepad", tx("The note waits on the start page."));
        }
    }
    core->saveSession();
}

void StickyNote::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    title();
    timer_.start();
}

void StickyNote::moveEvent(QMoveEvent* e) {
    QWidget::moveEvent(e);
    timer_.start();
}

void StickyNote::contextMenuEvent(QContextMenuEvent* e) {
    if (e->pos().y() > HEAD) return;
    QMenu m(this);
    m.addAction(tx(rolled_ ? "Show all of it" : "Only its title"), this, [this] { setRolled(!rolled_); });
    QAction* a = m.addAction(tx("Always on top"), this, [this] { setOnTop(!onTop_); });
    a->setCheckable(true);
    a->setChecked(onTop_);
    m.addSeparator();
    m.addAction(theme::icon("delete"), tx(page_ && page_->path().isEmpty() ? "Throw it away…" : "Take it off the desktop…"), this, &StickyNote::removeNote);
    m.exec(e->globalPos());
}

bool StickyNote::eventFilter(QObject* o, QEvent* e) {
    if (o == head_ && e->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) {
        if (windowHandle()) windowHandle()->startSystemMove();
        return true;
    }
    if (o == head_ && e->type() == QEvent::MouseButtonDblClick) {
        setRolled(!rolled_);
        return true;
    }
    return QWidget::eventFilter(o, e);
}

bool StickyNote::event(QEvent* e) {
    if (e->type() == QEvent::WindowActivate && page_ && !page_->path().isEmpty() && page_->changedOnDisk() && !page_->isModified()) {
        QString err;
        page_->load(page_->path(), &err);
    }
    return QWidget::event(e);
}

// frameless, but its edges can be dragged
bool StickyNote::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
    const MSG* m = static_cast<MSG*>(message);
    if (m->message == WM_NCHITTEST) {
        RECT r;
        GetWindowRect(m->hwnd, &r);
        const int edge = qRound(EDGE * devicePixelRatioF()), x = GET_X_LPARAM(m->lParam), y = GET_Y_LPARAM(m->lParam);
        const bool l = x < r.left + edge, rr = x >= r.right - edge, tt = !rolled_ && y < r.top + edge / 2, b = !rolled_ && y >= r.bottom - edge;
        const LRESULT hit = tt && l ? HTTOPLEFT : tt && rr ? HTTOPRIGHT : b && l ? HTBOTTOMLEFT : b && rr ? HTBOTTOMRIGHT : l ? HTLEFT : rr ? HTRIGHT : tt ? HTTOP : b ? HTBOTTOM : 0;
        if (hit) {
            *result = hit;
            return true;
        }
    }
    return QWidget::nativeEvent(type, message, result);
}
