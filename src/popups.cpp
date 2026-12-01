#include "popups.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include "docking.h"
#include "i18n.h"
#include "theme.h"
#include "widgets.h"

using theme::t;

namespace {
QWidget* switchRow(const QString& text, ToggleSwitch** out) {
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(12);
    auto* l = new QLabel(text);
    *out = new ToggleSwitch;
    h->addWidget(l, 1);
    h->addWidget(*out);
    return w;
}
}  // namespace

Popup::Popup(QWidget* parent) : QFrame(parent, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
    setObjectName("popup");
    setProperty("rounded", true);
}

void Popup::openBelow(QWidget* anchor) {
    adjustSize();
    const QPoint at = anchor->mapToGlobal(QPoint(anchor->width() - width(), anchor->height() + 6));
    const QRect area = anchor->screen()->availableGeometry();
    QPoint p(qBound(area.left() + 4, at.x(), qMax(area.left() + 4, area.right() - width() - 4)), at.y());
    if (p.y() + height() > area.bottom()) p.setY(anchor->mapToGlobal(QPoint(0, 0)).y() - height() - 6);
    if (p.y() < area.top()) p.setY(area.top() + 4);
    move(p);
    show();
}

OpacityPopup::OpacityPopup(QWidget* parent) : Popup(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 12, 16, 16);
    v->setSpacing(12);
    v->addWidget(theme::label("Window opacity", theme::Type::Strong));
    auto* row = new QHBoxLayout;
    row->setSpacing(12);
    slider_ = new QSlider(Qt::Horizontal);
    slider_->setRange(10, 100);
    slider_->setMinimumWidth(190);
    spin_ = new QSpinBox;
    spin_->setRange(10, 100);
    spin_->setSuffix(" %");
    spin_->setFixedWidth(66);
    spin_->setAlignment(Qt::AlignCenter);
    row->addWidget(slider_, 1);
    row->addWidget(spin_);
    v->addLayout(row);
    auto* pre = new QHBoxLayout;
    pre->setSpacing(6);
    for (int p : {100, 85, 70, 50, 30}) {
        auto* b = new QPushButton(QString::number(p));
        b->setFocusPolicy(Qt::NoFocus);
        b->setStyleSheet("padding: 4px 0;");
        connect(b, &QPushButton::clicked, this, [this, p] { slider_->setValue(p); });
        pre->addWidget(b, 1);
    }
    v->addLayout(pre);
    v->addWidget(hline());
    v->addWidget(switchRow("Solid while I'm using this window", &fade_));
    v->addWidget(switchRow("Let clicks through", &through_));
    key_ = theme::label({}, theme::Type::Caption, "dim");
    key_->setWordWrap(true);
    v->addWidget(key_);
    connect(slider_, &QSlider::valueChanged, spin_, &QSpinBox::setValue);
    connect(spin_, &QSpinBox::valueChanged, slider_, &QSlider::setValue);
    connect(slider_, &QSlider::valueChanged, this, &OpacityPopup::opacityChanged);
    connect(fade_, &QAbstractButton::toggled, this, &OpacityPopup::fadeChanged);
    connect(through_, &QAbstractButton::toggled, this, &OpacityPopup::throughChanged);
}

void OpacityPopup::setThrough(bool on, const QString& key) {
    const QSignalBlocker me(this);
    through_->setChecked(on);
    key_->setText(tx("The mouse reaches what is behind the window. %1 turns it off again.").arg(key.isEmpty() ? QString("Ctrl+Alt+Shift+X") : key));
}

void OpacityPopup::setState(int percent, bool fade) {
    const QSignalBlocker a(slider_), b(spin_), c(fade_);
    slider_->setValue(percent);
    spin_->setValue(percent);
    if (fade_->isChecked() != fade) {
        fade_->blockSignals(false);
        const QSignalBlocker me(this);
        fade_->setChecked(fade);
    }
}

ScreenMap::ScreenMap(CornerDock* dock, QWidget* window, QWidget* parent) : QWidget(parent), dock_(dock), window_(window) {
    setMouseTracking(true);
    setFixedSize(268, 152);
    setCursor(Qt::PointingHandCursor);
}

int ScreenMap::cornerAt(QPointF p) const { return 1 + (p.x() > width() / 2.0 ? 1 : 0) + (p.y() > height() / 2.0 ? 2 : 0); }

QRectF ScreenMap::winRect(int corner) const {
    const winapi::Monitor m = winapi::monitorOf(window_->winId());
    if (!m.valid()) return {};
    const QRect r = dock_->targetRect(Corner(corner), m);
    const QRectF screen = QRectF(rect()).adjusted(2, 2, -2, -2);
    const double sx = screen.width() / m.full.width(), sy = screen.height() / m.full.height();
    return QRectF(screen.x() + (r.x() - m.full.x()) * sx, screen.y() + (r.y() - m.full.y()) * sy, r.width() * sx, r.height() * sy);
}

void ScreenMap::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(t().border, 1));
    p.setBrush(t().field);
    p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 9, 9);
    // the taskbar
    const winapi::Monitor m = winapi::monitorOf(window_->winId());
    if (m.valid() && m.work.bottom() < m.full.bottom()) {
        const double hgt = double(m.full.bottom() - m.work.bottom()) / m.full.height() * height();
        p.setPen(Qt::NoPen);
        p.setBrush(t().line);
        p.drawRoundedRect(QRectF(2, height() - hgt - 2, width() - 4, hgt), 4, 4);
    }
    const int cur = int(dock_->corner());
    for (int c = 1; c <= 4; ++c) {
        if (c == cur || c == hover_) continue;
        const bool right = c == 2 || c == 4, bottom = c >= 3;
        const QPointF k(right ? width() - 14 : 14, bottom ? height() - 18 : 14);
        p.setPen(QPen(t().text3, 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(k, k + QPointF(right ? -11 : 11, 0));
        p.drawLine(k, k + QPointF(0, bottom ? -11 : 11));
    }
    auto draw = [&](int c, bool solid) {
        const QRectF r = winRect(c).adjusted(1, 1, -1, -1);
        QColor f = t().accent;
        f.setAlpha(solid ? 170 : 60);
        p.setBrush(f);
        p.setPen(QPen(t().accent, 1.4));
        p.drawRoundedRect(r, 4, 4);
        p.drawLine(QPointF(r.left(), r.top() + 7), QPointF(r.right(), r.top() + 7));
    };
    if (cur) draw(cur, true);
    if (hover_ && hover_ != cur) draw(hover_, false);
    if (!cur && !hover_) {
        p.setPen(t().text3);
        p.drawText(rect(), Qt::AlignCenter, "Click a corner");
    }
}

void ScreenMap::mouseMoveEvent(QMouseEvent* e) {
    hover_ = cornerAt(e->position());
    update();
}

void ScreenMap::leaveEvent(QEvent*) {
    hover_ = 0;
    update();
}

void ScreenMap::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) emit picked(cornerAt(e->position()));
}

CornerPopup::CornerPopup(CornerDock* dock, QWidget* parent) : Popup(parent), dock_(dock) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 12, 16, 16);
    v->setSpacing(12);
    v->addWidget(theme::label("Fit to a corner", theme::Type::Strong));
    map_ = new ScreenMap(dock, parent->window(), this);
    v->addWidget(map_, 0, Qt::AlignHCenter);
    auto* row = new QHBoxLayout;
    row->setSpacing(12);
    auto* sl = theme::label("Size", theme::Type::Body, "dim");
    row->addWidget(sl);
    size_ = new QComboBox;
    for (auto& s : CornerDock::presets())
        size_->addItem(s.w > 0 ? QString("%1   %2 × %3 %").arg(s.label).arg(qRound(s.w * 100)).arg(qRound(s.h * 100)) : s.label, s.key);
    size_->addItem("Custom", "custom");
    size_->setMinimumHeight(30);
    row->addWidget(size_, 1);
    v->addLayout(row);
    customRow_ = new QWidget;
    auto* cr = new QHBoxLayout(customRow_);
    cr->setContentsMargins(0, 0, 0, 0);
    cr->setSpacing(8);
    w_ = new QSpinBox;
    h_ = new QSpinBox;
    for (auto* s : {w_, h_}) {
        s->setRange(8, 100);
        s->setSuffix(" %");
        s->setKeyboardTracking(false);
        s->setAlignment(Qt::AlignCenter);
    }
    cr->addWidget(theme::label("Width", theme::Type::Body, "dim"));
    cr->addWidget(w_, 1);
    cr->addWidget(theme::label("Height", theme::Type::Body, "dim"));
    cr->addWidget(h_, 1);
    v->addWidget(customRow_);
    v->addWidget(hline());
    v->addWidget(switchRow("Leave a small gap at the edges", &gap_));
    v->addWidget(switchRow("Snap when dragged near a corner", &magnet_));
    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(8);
    undock_ = new QPushButton("Undock");
    next_ = new QPushButton("Next monitor");
    undock_->setFocusPolicy(Qt::NoFocus);
    next_->setFocusPolicy(Qt::NoFocus);
    bottom->addWidget(undock_, 1);
    bottom->addWidget(next_, 1);
    v->addLayout(bottom);

    connect(map_, &ScreenMap::picked, this, [this](int c) {
        dock_->dock(Corner(c));
        refresh();
    });
    connect(size_, &QComboBox::activated, this, [this] {
        const QString key = size_->currentData().toString();
        if (key == "custom") dock_->setCustomShare(dock_->customShare());
        else dock_->setSizeKey(key);
        refresh();
    });
    auto custom = [this] {
        dock_->setCustomShare(QSizeF(w_->value() / 100.0, h_->value() / 100.0));
        refresh();
    };
    connect(w_, &QSpinBox::valueChanged, this, custom);
    connect(h_, &QSpinBox::valueChanged, this, custom);
    connect(gap_, &QAbstractButton::clicked, this, [this](bool on) {
        dock_->setGap(on);
        refresh();
    });
    connect(magnet_, &QAbstractButton::clicked, this, [this](bool on) { dock_->setMagnet(on); });
    connect(undock_, &QPushButton::clicked, this, [this] {
        dock_->undock();
        refresh();
    });
    connect(next_, &QPushButton::clicked, this, [this] {
        dock_->nextMonitor();
        refresh();
    });
    refresh();
}

void CornerPopup::refresh() {
    const QSignalBlocker a(size_), b(w_), c(h_);
    size_->setCurrentIndex(qMax(0, size_->findData(dock_->sizeKey())));
    customRow_->setVisible(dock_->sizeKey() == "custom");
    w_->setValue(qRound(dock_->customShare().width() * 100));
    h_->setValue(qRound(dock_->customShare().height() * 100));
    gap_->setChecked(dock_->gap());
    magnet_->setChecked(dock_->magnet());
    undock_->setEnabled(dock_->corner() != Corner::None);
    next_->setVisible(winapi::monitors().size() > 1);
    map_->update();
    if (isVisible()) adjustSize();
}
