#include "screenwords.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QThreadPool>
#include <QTextCursor>
#include <QVBoxLayout>

#include "access.h"
#include "i18n.h"
#include "ide/editor.h"
#include "mainwindow.h"
#include "math/winwords.h"
#include "motionfx.h"
#include "textpage.h"
#include "theme.h"

std::function<QString(const QImage&)> ScreenWords::reader = [](const QImage& picture) {
    // small letters are read better when they are bigger
    const auto lines = winwords::read(picture, picture.height() < 1200 && picture.width() < 2600 ? 2 : 1);
    QString s;
    double bottom = 0, high = 0, left = 1e9;
    for (auto& l : lines) left = qMin(left, l.where.left());
    for (auto& l : lines) {
        if (!s.isEmpty()) s += l.where.top() - bottom > high * .9 ? "\n\n" : "\n";  // a gap is a new paragraph
        // what is indented stays so, about
        const double letter = l.text.isEmpty() ? 0 : l.where.width() / l.text.size();
        if (letter > 0) s += QString(qBound(0, int((l.where.left() - left) / letter + .3), 24), ' ');
        s += l.text;
        bottom = l.where.bottom();
        high = l.where.height();
    }
    return s;
};

ScreenWords::ScreenWords(MainWindow* w, QWidget* parent) : Popup(parent), window_(w) {
    setAttribute(Qt::WA_DeleteOnClose);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 12, 16, 14);
    v->setSpacing(10);
    title_ = theme::label("Text on the screen", theme::Type::Strong);
    v->addWidget(title_);
    text_ = new QPlainTextEdit;
    text_->setMinimumSize(360, 120);
    text_->setAccessibleName(tx("Text on the screen"));
    v->addWidget(text_);
    auto* h = new QHBoxLayout;
    note_ = new QPushButton(tx("Put it in a note"));
    copy_ = new QPushButton(tx("Copy"));
    copy_->setProperty("accent", true);
    h->addStretch(1);
    h->addWidget(note_);
    h->addWidget(copy_);
    v->addLayout(h);
    connect(copy_, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(text());
        close();
    });
    connect(note_, &QPushButton::clicked, this, [this] {
        const QString s = text();
        MainWindow* w = window_;
        close();
        if (!w) return;
        w->bringToFront();
        if (TextPage* p = w->newNote()) p->editor()->insertPlainText(s + "\n");
    });
}

QString ScreenWords::text() const { return text_->toPlainText(); }

void ScreenWords::read(const QImage& picture, const QRect& anchor) {
    anchor_ = anchor;
    working_ = true;
    title_->setText(tx("Reading…"));
    text_->setEnabled(false);
    copy_->setEnabled(false);
    note_->setEnabled(false);
    place();
    show();
    motion::setBusy(this, true);
    QPointer<ScreenWords> self(this);
    QThreadPool::globalInstance()->start([self, picture] {
        const QString s = reader(picture);
        QMetaObject::invokeMethod(qApp, [self, s] {
            if (!self) return;
            motion::setBusy(self, false);
            self->working_ = false;
            self->text_->setEnabled(true);
            self->text_->setPlainText(s);
            self->text_->setFocus();
            const bool any = !s.trimmed().isEmpty();
            self->copy_->setEnabled(any);
            self->note_->setEnabled(any);
            if (any) QGuiApplication::clipboard()->setText(s);
            self->title_->setText(any ? tx("Copied. It can be corrected here.")
                                      : winwords::possible() ? tx("No text was found in that box.") : tx("Windows can't read text in your languages. Its language settings can add that."));
            access::announce(any ? tx("Copied") + ". " + s.left(300) : self->title_->text(), self);
            emit self->done();
        });
    });
}

void ScreenWords::place() {
    const QScreen* s = QGuiApplication::screenAt(anchor_.center());
    const QRect area = (s ? s : QGuiApplication::primaryScreen())->availableGeometry();
    resize(qBound(400, anchor_.width(), 640), qBound(220, anchor_.height() + 120, 420));
    QPoint p(anchor_.left(), anchor_.bottom() + 8);
    if (p.y() + height() > area.bottom()) p.setY(anchor_.top() - height() - 8);
    if (p.y() < area.top()) p.setY(area.bottom() - height() - 8);
    p.setX(qBound(area.left() + 4, p.x(), qMax(area.left() + 4, area.right() - width() - 4)));
    move(p);
}
