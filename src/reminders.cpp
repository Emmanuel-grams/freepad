#include "reminders.h"

#include <QApplication>
#include <QDateTimeEdit>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QUuid>
#include <QVBoxLayout>

#include "appcore.h"
#include "i18n.h"
#include "mainwindow.h"
#include "textio.h"
#include "theme.h"
#include "widgets.h"
#include "winapi.h"

using theme::t;

Reminders::Reminders(QObject* parent) : QObject(parent) {
    load();
    timer_.setInterval(10000);
    connect(&timer_, &QTimer::timeout, this, &Reminders::check);
    if (!list_.isEmpty()) timer_.start();
}

void Reminders::load() {
    QByteArray data;
    if (!textio::readFile(AppCore::dataDir() + "/reminders.json", &data, nullptr)) return;
    for (const auto& v : QJsonDocument::fromJson(data).array()) {
        const QJsonObject o = v.toObject();
        Reminder r{o["id"].toString(), o["text"].toString(), o["note"].toString(), QDateTime::fromString(o["when"].toString(), Qt::ISODate), o["repeat"].toString()};
        if (r.when.isValid()) list_ << r;
    }
}

void Reminders::save() {
    std::sort(list_.begin(), list_.end(), [](const Reminder& a, const Reminder& b) { return a.when < b.when; });
    QJsonArray a;
    for (auto& r : std::as_const(list_)) a.append(QJsonObject{{"id", r.id}, {"text", r.text}, {"note", r.note}, {"when", r.when.toString(Qt::ISODate)}, {"repeat", r.repeat}});
    QString err;
    textio::writeFile(AppCore::dataDir() + "/reminders.json", QJsonDocument(a).toJson(), &err);
    if (list_.isEmpty()) timer_.stop();
    else timer_.start();
    emit changed();
}

void Reminders::add(Reminder r) {
    if (r.id.isEmpty()) r.id = QUuid::createUuid().toString(QUuid::Id128).left(12);
    list_ << r;
    save();
}

void Reminders::remove(const QString& id) {
    list_.removeIf([&](const Reminder& r) { return r.id == id; });
    shown_.remove(id);
    save();
}

void Reminders::snooze(const QString& id, int minutes) {
    for (auto& r : list_)
        if (r.id == id) r.when = QDateTime::currentDateTime().addSecs(minutes * 60);
    shown_.remove(id);
    save();
}

QDateTime Reminders::next(const QDateTime& from, const QString& repeat) {
    const QDateTime now = QDateTime::currentDateTime();
    QDateTime t = from;
    do {
        if (repeat == "day") t = t.addDays(1);
        else if (repeat == "week") t = t.addDays(7);
        else if (repeat == "month") t = t.addMonths(1);
        else if (repeat == "weekday") {
            do t = t.addDays(1);
            while (t.date().dayOfWeek() > 5);
        } else return {};
    } while (t <= now);
    return t;
}

void Reminders::done(const QString& id) {
    for (auto& r : list_)
        if (r.id == id && !r.repeat.isEmpty()) {
            r.when = next(r.when, r.repeat);
            shown_.remove(id);
            return save();
        }
    remove(id);
}

void Reminders::check() {
    const QDateTime now = QDateTime::currentDateTime();
    const auto list = list_;
    for (auto& r : list)
        if (r.when <= now && !shown_.contains(r.id)) {
            shown_.insert(r.id);
            emit due(r);
        }
}

QString Reminders::whenText(const QDateTime& w) {
    const QDate today = QDate::currentDate();
    const QString time = QLocale().toString(w.time(), QLocale::ShortFormat);
    if (w.date() == today) return tx("Today, %1").arg(time);
    if (w.date() == today.addDays(1)) return tx("Tomorrow, %1").arg(time);
    if (w.date() > today && w.date() < today.addDays(7)) return QLocale().dayName(w.date().dayOfWeek()) + ", " + time;
    return QLocale().toString(w, QLocale::ShortFormat);
}

// ---------------------------------------------------------------- making one
ReminderDialog::ReminderDialog(const QString& text, const QString& note, QWidget* parent) : QDialog(parent), note_(note) {
    setWindowTitle(tx("Remind me"));
    setMinimumWidth(440);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(12);
    v->addWidget(theme::label("Remind me", theme::Type::Title));
    text_ = new QLineEdit(text.simplified().left(200));
    text_->setPlaceholderText(tx("What about?"));
    v->addWidget(text_);
    auto* quick = new QHBoxLayout;
    quick->setSpacing(6);
    const QDateTime now = QDateTime::currentDateTime();
    when_ = new QDateTimeEdit(now.addSecs(3600));
    auto add = [&](const QString& name, const QDateTime& at) {
        auto* b = new QPushButton(tx(name));
        b->setAutoDefault(false);
        b->setStyleSheet("padding: 5px 8px;");
        connect(b, &QPushButton::clicked, this, [this, at] { when_->setDateTime(at); });
        quick->addWidget(b);
    };
    add("10 minutes", now.addSecs(600));
    add("1 hour", now.addSecs(3600));
    if (now.time() < QTime(18, 30)) add("This evening", QDateTime(now.date(), QTime(19, 0)));
    add("Tomorrow", QDateTime(now.date().addDays(1), QTime(9, 0)));
    add("Next week", QDateTime(now.date().addDays(8 - now.date().dayOfWeek()), QTime(9, 0)));
    quick->addStretch(1);
    v->addLayout(quick);
    auto* row = new QHBoxLayout;
    when_->setCalendarPopup(true);
    when_->setDisplayFormat(QLocale().dateFormat(QLocale::ShortFormat) + "   " + QLocale().timeFormat(QLocale::ShortFormat));
    when_->setMinimumDateTime(now);
    row->addWidget(when_, 1);
    auto* seg = new Segmented;
    seg->addOption("Once", "");
    seg->addOption("Daily", "day");
    seg->addOption("Weekdays", "weekday");
    seg->addOption("Weekly", "week");
    seg->addOption("Monthly", "month");
    seg->setCurrent("");
    connect(seg, &Segmented::picked, this, [this](const QString& id) { repeat_ = id; });
    row->addWidget(seg);
    v->addLayout(row);
    if (!AppCore::startsWithWindows() && !AppCore::get()->keepsRunning()) {
        auto* l = theme::label("Reminders come up while Freepad is running. Settings › Window can keep it running next to the clock.", theme::Type::Caption, "dim");
        l->setWordWrap(true);
        v->addWidget(l);
    }
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* cancel = new QPushButton(tx("Cancel"));
    auto* ok = new QPushButton(tx("Remind me"));
    ok->setProperty("accent", true);
    ok->setDefault(true);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, &ReminderDialog::accept);
    buttons->addWidget(cancel);
    buttons->addWidget(ok);
    v->addLayout(buttons);
    list_ = new QListWidget;
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMaximumHeight(160);
    v->addWidget(theme::label("Coming up", theme::Type::Strong, "dim"));
    v->addWidget(list_);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        auto* it = list_->itemAt(at);
        if (!it) return;
        QMenu m(this);
        m.addAction(tx("Delete"), this, [it] { AppCore::get()->reminders()->remove(it->data(Qt::UserRole).toString()); });
        m.exec(list_->viewport()->mapToGlobal(at));
    });
    connect(AppCore::get()->reminders(), &Reminders::changed, this, &ReminderDialog::refresh);
    refresh();
    text_->setFocus();
    winapi::setCaptionColor(winId(), t().panel);
}

void ReminderDialog::refresh() {
    list_->clear();
    for (auto& r : AppCore::get()->reminders()->all()) {
        auto* it = new QListWidgetItem(theme::icon("bell", theme::Tint::Dim), Reminders::whenText(r.when) + "   " + r.text + (r.repeat.isEmpty() ? QString() : "   ↻"));
        it->setData(Qt::UserRole, r.id);
        list_->addItem(it);
    }
    if (!list_->count()) list_->addItem(tx("Nothing yet"));
}

void ReminderDialog::accept() {
    Reminder r;
    r.text = text_->text().trimmed().isEmpty() ? tx("Reminder") : text_->text().trimmed();
    r.note = note_;
    r.when = when_->dateTime();
    r.repeat = repeat_;
    AppCore::get()->reminders()->add(r);
    QDialog::accept();
}

// ---------------------------------------------------------------- when it is time
ReminderPopup::ReminderPopup(const Reminder& r) : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint), r_(r) {
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setWindowTitle(r.text);
    setAccessibleName(tx("Reminder") + ": " + r.text);
    setFixedWidth(360);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(10);
    auto* top = new QHBoxLayout;
    auto* icon = new QLabel;
    icon->setPixmap(theme::pixmap("bell", 18, t().accent, devicePixelRatioF()));
    top->addWidget(icon);
    top->addWidget(theme::label(Reminders::whenText(r.when), theme::Type::Caption, "dim"), 1);
    v->addLayout(top);
    auto* text = theme::label({}, theme::Type::Subtitle);
    text->setText(r.text);
    text->setWordWrap(true);
    v->addWidget(text);
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    auto button = [&](const QString& name, bool accent, const std::function<void()>& f) {
        auto* b = new QPushButton(tx(name));
        if (accent) b->setProperty("accent", true);
        connect(b, &QPushButton::clicked, this, [this, f] {
            f();
            close();
        });
        row->addWidget(b);
        return b;
    };
    const QString id = r.id, note = r.note;
    auto* later = button("Later", false, [] {});
    later->disconnect(this);
    auto* m = new QMenu(later);
    for (int min : {5, 15, 60, 24 * 60})
        m->addAction(min < 60 ? tx("%1 minutes").arg(min) : min == 60 ? tx("1 hour") : tx("Tomorrow"), this, [this, id, min] {
            AppCore::get()->reminders()->snooze(id, min);
            close();
        });
    later->setMenu(m);
    if (!note.isEmpty())
        button("Open note", false, [id, note] {
            if (MainWindow* w = AppCore::get()->front()) {
                w->bringToFront();
                w->openFiles({note});
            }
            AppCore::get()->reminders()->done(id);
        });
    row->addStretch(1);
    button("Done", true, [id] { AppCore::get()->reminders()->done(id); });
    v->addLayout(row);
    adjustSize();
    const QRect area = QApplication::primaryScreen()->availableGeometry();
    move(area.right() - width() - 16, area.bottom() - height() - 16);
    setProperty("rounded", true);
    theme::roundPopup(this);
    QApplication::beep();
}

void ReminderPopup::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), t().raised);
    p.fillRect(QRect(0, 0, 4, height()), t().accent);
}
