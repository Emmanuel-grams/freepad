#include "lockscreen.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include "i18n.h"
#include "page.h"
#include "theme.h"

using theme::t;

LockScreen::LockScreen(Page* page) : QWidget(page), page_(page) {
    setObjectName("lockScreen");
    setAttribute(Qt::WA_StyledBackground);
    auto* v = new QVBoxLayout(this);
    v->addStretch(2);
    auto* icon = new QLabel;
    icon->setPixmap(theme::pixmap("key", 34, t().accent, devicePixelRatioF()));
    icon->setAlignment(Qt::AlignCenter);
    v->addWidget(icon);
    auto* title = theme::label("This is protected with a password", theme::Type::Subtitle);
    title->setAlignment(Qt::AlignCenter);
    v->addWidget(title);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    field_ = new QLineEdit;
    field_->setEchoMode(QLineEdit::Password);
    field_->setPlaceholderText(tx("Password"));
    field_->setAccessibleName(tx("Password"));
    field_->setFixedWidth(220);
    auto* open = new QPushButton(tx("Unlock"));
    open->setProperty("accent", true);
    row->addWidget(field_);
    row->addWidget(open);
    row->addStretch(1);
    v->addSpacing(10);
    v->addLayout(row);
    note_ = theme::label({}, theme::Type::Caption);
    note_->setAlignment(Qt::AlignCenter);
    v->addWidget(note_);
    v->addStretch(3);
    connect(field_, &QLineEdit::returnPressed, this, &LockScreen::attempt);
    connect(open, &QPushButton::clicked, this, &LockScreen::attempt);
    setFocusProxy(field_);
}

void LockScreen::ask() {
    field_->clear();
    note_->clear();
    setGeometry(page_->rect());
    show();
    raise();
    if (page_->isVisible()) field_->setFocus();
}

void LockScreen::attempt() {
    if (field_->text().isEmpty()) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = page_->unlock(field_->text());
    QApplication::restoreOverrideCursor();
    if (ok) {
        tries_ = 0;
        field_->clear();
        return;
    }
    ++tries_;
    note_->setText(QString("<span style='color:%1'>%2</span>").arg(t().bad.name(), tx("That isn't the password.")));
    field_->selectAll();
    // guessing gets slower
    setEnabled(false);
    QTimer::singleShot(qMin(8000, 250 * tries_ * tries_), this, [this] {
        setEnabled(true);
        field_->setFocus();
    });
}
