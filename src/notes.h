// All notes together: finding them, their tags, and what links to what.
#pragma once
#include <QDateTime>
#include <QFileSystemWatcher>
#include <QHash>
#include <QStringList>
#include <QTimer>
#include <QWidget>
#include <atomic>
#include <memory>

class EmptyState;
class QLabel;
class QListView;
class QStackedWidget;
class QTreeWidget;
class SearchField;
class QHBoxLayout;

struct NoteInfo {
    QString path, title, text;  // text: what can be searched
    QDateTime when;
    QStringList tags, links;
    bool board = false, locked = false;
};

// Reads the notes folder in the background and keeps up with it.
class NoteIndex : public QObject {
    Q_OBJECT
public:
    explicit NoteIndex(QObject* parent);
    ~NoteIndex() override;
    static QString defaultFolder();
    QString folder() const { return folder_; }
    void setFolder(const QString& dir);
    void refresh();
    const QVector<NoteInfo>& all() const { return notes_; }
    QStringList titles() const;
    QHash<QString, int> tags() const;
    static QStringList tagsIn(const QString& text);
    static QStringList linksIn(const QString& text);
    static NoteInfo read(const QString& path);

signals:
    void changed();

private:
    QString folder_;
    QVector<NoteInfo> notes_;
    QFileSystemWatcher watch_;
    QTimer timer_;
    std::shared_ptr<std::atomic_bool> cancel_;
};

class NotesPanel : public QWidget {
    Q_OBJECT
public:
    explicit NotesPanel(NoteIndex* index, QWidget* parent = nullptr);
    void focusSearch(const QString& text = {});
    void setCurrent(const QString& path, const QString& title);  // whose links are shown
    // notes in open tabs that no file knows about yet
    std::function<QVector<NoteInfo>()> openNotes;
    void refresh();
    int shown() const;
    class TodoPanel* todos() const { return todos_; }
    void showTodos(bool on);
    bool todosShown() const;

signals:
    void openNote(const QString& path, int line);
    void newNote();
    void chooseFolder();
    void said(const QString& text, const QString& icon);

private:
    NoteIndex* index_;
    SearchField* field_;
    QTreeWidget* tree_;
    QStackedWidget* stack_;
    EmptyState* empty_;
    class Segmented* which_;
    TodoPanel* todos_;
    QStackedWidget* both_;
    QWidget* tagBox_;
    QHBoxLayout* tagRow_;
    QString tag_, currentPath_, currentTitle_;
    QTimer timer_;
};
