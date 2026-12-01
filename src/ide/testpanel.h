// Finds and runs a project's tests.
#pragma once
#include <QHash>
#include <QPointer>
#include <QProcess>
#include <QWidget>
#include <functional>

class EmptyState;
class QLabel;
class QPlainTextEdit;
class QSplitter;
class QStackedWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

struct TestCase {
    enum State { Unknown, Queued, Running, Passed, Failed, Skipped };
    QString id, name, group, file;
    State state = Unknown;
    double seconds = -1;
    QString output;
};

// One way of testing: how to list, run and read the results.
struct TestKind {
    QString id, name;
    std::function<QStringList()> list;                       // the command; empty: nothing to list, running shows them
    std::function<QStringList(const QStringList& ids)> run;  // empty ids: all
    std::function<void(const QString& out, QVector<TestCase>&)> readList;
    // one line of output while it runs: changes or adds tests; the last one said to fail collects what follows
    std::function<void(const QString& line, class TestRunner*)> readLine;
    std::function<void(class TestRunner*)> finished;
};

class TestRunner : public QObject {
    Q_OBJECT
public:
    explicit TestRunner(QObject* parent = nullptr);
    void setFolder(const QString& dir);
    QString folder() const { return folder_; }
    QString kindName() const { return kind_.name; }
    void discover();
    void run(const QStringList& ids = {});
    void stop();
    bool busy() const { return proc_ && proc_->state() != QProcess::NotRunning; }
    QVector<TestCase>& tests() { return tests_; }
    QString output() const { return output_; }
    int count(TestCase::State s) const;
    // for the kinds' readers
    TestCase* test(const QString& id, bool make = true);
    void result(const QString& id, TestCase::State s, double seconds = -1);
    void note(const QString& id, const QString& text);
    QString tempFile() const { return temp_; }

signals:
    void changed();       // the list
    void updated();       // states or output
    void finished(int passed, int failed);
    void said(const QString& text);

private:
    bool findKind();
    void start(const QStringList& command, const std::function<void(int code)>& done, bool lines);
    TestKind pytest(const QString& python);
    TestKind unittest(const QString& python);
    TestKind cargo();
    TestKind go();
    TestKind ctest(const QString& build);
    TestKind dotnet();
    TestKind jest(bool vitest);
    TestKind node();

    QString folder_, output_, buffer_, temp_;
    TestKind kind_;
    QVector<TestCase> tests_;
    QHash<QString, int> index_;
    QPointer<QProcess> proc_;
    bool running_ = false;
};

class TestPanel : public QWidget {
    Q_OBJECT
public:
    explicit TestPanel(QWidget* parent = nullptr);
    TestRunner* runner() const { return runner_; }
    void setFolder(const QString& dir);
    void shown();  // looks for tests the first time
    QTreeWidget* tree() const { return tree_; }
    void runAll();
    void runFailed();

signals:
    void openTest(const QString& file, const QString& name);
    void said(const QString& text, bool error);

private:
    void rebuild();
    void refresh();
    void showOutput();
    QTreeWidgetItem* itemOf(const QString& id) const;
    QStringList idsOf(QTreeWidgetItem* it) const;

    TestRunner* runner_;
    QToolButton *all_, *failed_, *stop_;
    QLabel* summary_;
    QTreeWidget* tree_;
    QPlainTextEdit* out_;
    QSplitter* split_;
    EmptyState* empty_;
    QStackedWidget* stack_;
    bool looked_ = false;
    QTimer* soon_;
};
