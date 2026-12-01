// Reminders: kept in a file, shown by a small window above everything when they are due.
#pragma once
#include <QDateTime>
#include <QDialog>
#include <QTimer>
#include <QVector>

class MainWindow;
class QDateTimeEdit;
class QLineEdit;
class QListWidget;

struct Reminder {
    QString id, text, note;  // note: the file it belongs to, or nothing
    QDateTime when;
    QString repeat;          // "", "day", "weekday", "week", "month"
};

class Reminders : public QObject {
    Q_OBJECT
public:
    explicit Reminders(QObject* parent);
    const QVector<Reminder>& all() const { return list_; }  // the next one first
    void add(Reminder r);
    void remove(const QString& id);
    void snooze(const QString& id, int minutes);
    void done(const QString& id);  // the next time, if it repeats
    void check();
    static QDateTime next(const QDateTime& from, const QString& repeat);
    static QString whenText(const QDateTime& t);

signals:
    void changed();
    void due(const Reminder& r);

private:
    void load();
    void save();
    QVector<Reminder> list_;
    QSet<QString> shown_;
    QTimer timer_;
};

// "Remind me"
class ReminderDialog : public QDialog {
    Q_OBJECT
public:
    ReminderDialog(const QString& text, const QString& note, QWidget* parent);

private:
    void accept() override;
    void refresh();
    QLineEdit* text_;
    QDateTimeEdit* when_;
    QString note_, repeat_;
    QListWidget* list_;
};

// what comes up when it is time
class ReminderPopup : public QWidget {
    Q_OBJECT
public:
    explicit ReminderPopup(const Reminder& r);
    QString id() const { return r_.id; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    Reminder r_;
};
