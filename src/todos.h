// What is to be done, from all notes: every "- [ ]", with the day it is due ("@2026-12-05", also with a time).
#pragma once
#include <QDateTime>
#include <QTimer>
#include <QVector>
#include <QWidget>

class EmptyState;
class NoteIndex;
class QLineEdit;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;
struct NoteInfo;

struct Todo {
    QString path, note;  // the note's file, or "tab:" and its name; what it is called
    int line = 0;
    QString raw, text;   // the line as it is; without its mark and date
    bool done = false, hasTime = false;
    QDateTime due;
};

namespace todos {
QVector<Todo> in(const QString& text, const QString& path, const QString& note);
bool parse(const QString& line, Todo* t);
QString withDone(const QString& line, bool done);
QString withDue(const QString& line, const QDateTime& due, bool time);  // an invalid one takes it away
QDateTime dayIn(QString* text, const QDate& today);  // "call Mum tomorrow": takes the day out of it
QString dueText(const Todo& t, const QDate& today);
bool change(const Todo& t, const QString& line, QString* err);  // in its tab, or in its file
bool addTo(const QString& file, const QString& line, QString* err);
}  // namespace todos

class TodoPanel : public QWidget {
    Q_OBJECT
public:
    explicit TodoPanel(NoteIndex* index, QWidget* parent = nullptr);
    std::function<QVector<NoteInfo>()> openNotes;
    void refresh();
    const QVector<Todo>& all() const { return all_; }
    bool setDone(const Todo& t, bool done);
    bool setDue(const Todo& t, const QDateTime& due, bool time = false);
    bool add(const QString& text);
    QLineEdit* field() const { return field_; }
    int shown() const;

signals:
    void openNote(const QString& path, int line);
    void said(const QString& text, const QString& icon);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    void menu(const Todo& t, const QPoint& at);
    const Todo* of(QTreeWidgetItem* it) const;
    bool put(const Todo& t, const QString& line);
    NoteIndex* index_;
    QLineEdit* field_;
    QTreeWidget* tree_;
    QStackedWidget* stack_;
    EmptyState* empty_;
    QVector<Todo> all_;
    QTimer timer_;
    bool doneOpen_ = false;
};
