// Git: what changed, commits, branches, remotes, stashes, history and merges.
#pragma once
#include <QHash>
#include <QMap>
#include <QSet>
#include <QTimer>
#include <QWidget>
#include <functional>

class EmptyState;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

// Runs git in a folder without blocking.
class Git : public QObject {
    Q_OBJECT
public:
    explicit Git(QObject* parent = nullptr);
    struct Change {
        QString path;         // relative to the top
        char staged = ' ', work = ' ';
        bool conflict = false;
    };
    struct Branch {
        QString name, upstream, when;
        bool remote = false, current = false;
    };
    struct Commit {
        QString hash, subject, author, when, refs;
    };
    struct Stash {
        QString ref, subject, when;
    };
    using Done = std::function<void(bool ok, const QString& out)>;

    void setFolder(const QString& dir);
    QString folder() const { return dir_; }
    void refresh();
    QString top() const { return top_; }
    QString branch() const { return branch_; }
    QString upstream() const { return upstream_; }
    bool gone() const { return gone_; }      // the server's branch was deleted
    int ahead() const { return ahead_; }
    int behind() const { return behind_; }
    QString state() const { return state_; }  // "", "merge", "rebase", "cherry-pick", "revert"
    const QList<Change>& changes() const { return changes_; }
    int conflicts() const;
    char statusOf(const QString& absPath) const;
    void run(const QStringList& args, const Done& f);
    void lineChanges(const QString& absPath, const std::function<void(const QMap<int, char>&)>& f);
    void branches(const std::function<void(const QList<Branch>&)>& f);
    void log(int count, const QString& path, const std::function<void(const QList<Commit>&)>& f);
    void stashes(const std::function<void(const QList<Stash>&)>& f);
    void blame(const QString& absPath, const std::function<void(const QHash<int, QString>&)>& f);

signals:
    void changed();

private:
    QString dir_, top_, gitDir_, branch_, upstream_, state_;
    bool gone_ = false;
    int ahead_ = 0, behind_ = 0;
    QList<Change> changes_;
    QHash<QString, char> byPath_;
    QTimer timer_;
};

class GitPanel : public QWidget {
    Q_OBJECT
public:
    explicit GitPanel(Git* git, QWidget* parent = nullptr);
    void fillBranchMenu(QMenu* m, const QList<Git::Branch>& list);
    void pull();
    void push();
    void fetch();
    void sync();
    void newBranch();
    void switchTo(const QString& branch, bool remote);
    void merge(const QString& branch);
    void stash(bool untracked);
    void amend();
    void undoCommit();
    void abortState();
    void continueState();
    void init();
    void showFileHistory(const QString& absPath);
    QTreeWidget* tree() const { return tree_; }
    QPlainTextEdit* message() const { return text_; }

signals:
    void openFile(const QString& path);
    void openDiff(const QString& title, const QString& text);
    void compareWith(const QString& path, const QString& title, const QString& oldText);
    void said(const QString& text, bool error);
    void filesChanged();   // on disk, by git
    void cloneWanted();

private:
    void rebuild();
    void commit(bool thenPush);
    void moreMenu();
    void branchMenu();
    void itemMenu(const QPoint& at);
    void itemClicked(QTreeWidgetItem* it);
    void act(const QStringList& args, const QString& success = {}, const std::function<void(bool)>& then = {});
    void askWho(const std::function<void()>& then);
    void showCommit(const QString& hash, const QString& subject);
    void busy(const QString& what);

    Git* git_;
    QToolButton *branch_, *sync_, *commitMore_;
    QWidget* stateRow_;
    QLabel* stateText_;
    QPushButton *commit_, *goOn_;
    QPlainTextEdit* text_;
    QTreeWidget* tree_;
    EmptyState* empty_;
    QStackedWidget* stack_;
    QSet<QString> closed_{"history", "stashes"};
    QList<Git::Commit> log_;
    QList<Git::Stash> stashes_;
    QString logKey_;
};
