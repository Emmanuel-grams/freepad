#include "passworddialog.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "i18n.h"
#include "theme.h"
#include "winapi.h"

using theme::t;

PasswordDialog::PasswordDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tx("Protect with a password"));
    setMinimumWidth(380);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(10);
    v->addWidget(theme::label("Protect with a password", theme::Type::Title));
    auto* l = theme::label("There is no way back without it: nobody can reset it or read the note for you.", theme::Type::Body, "dim");
    l->setWordWrap(true);
    v->addWidget(l);
    a_ = new QLineEdit;
    b_ = new QLineEdit;
    a_->setEchoMode(QLineEdit::Password);
    b_->setEchoMode(QLineEdit::Password);
    a_->setPlaceholderText(tx("Password"));
    b_->setPlaceholderText(tx("The same again"));
    a_->setAccessibleName(tx("Password"));
    b_->setAccessibleName(tx("The same password again"));
    v->addWidget(a_);
    v->addWidget(b_);
    note_ = theme::label({}, theme::Type::Caption);
    v->addWidget(note_);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    auto* cancel = new QPushButton(tx("Cancel"));
    ok_ = new QPushButton(tx("Protect"));
    ok_->setProperty("accent", true);
    ok_->setDefault(true);
    row->addWidget(cancel);
    row->addWidget(ok_);
    v->addLayout(row);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok_, &QPushButton::clicked, this, &QDialog::accept);
    connect(a_, &QLineEdit::textChanged, this, &PasswordDialog::refresh);
    connect(b_, &QLineEdit::textChanged, this, &PasswordDialog::refresh);
    refresh();
    winapi::setCaptionColor(winId(), t().panel);
}

QString PasswordDialog::password() const { return a_->text(); }

void PasswordDialog::refresh() {
    const QString p = a_->text();
    QString s;
    QColor c = t().text3;
    if (!b_->text().isEmpty() && p != b_->text()) {
        s = tx("The two are different.");
        c = t().warn;
    } else if (!p.isEmpty() && p.size() < 8) {
        s = tx("Short passwords can be guessed. Use at least 8 characters, better a few words.");
        c = t().warn;
    } else if (!p.isEmpty()) {
        s = tx("Good");
        c = t().good;
    }
    note_->setText(QString("<span style='color:%1'>%2</span>").arg(c.name(), s));
    ok_->setEnabled(!p.isEmpty() && p == b_->text());
}
