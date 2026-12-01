// Debugging: breakpoints, stepping, variables, the call stack, a console.
#pragma once
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QWidget>

#include "dap.h"
#include "tasks.h"

class EmptyState;
class FloatingPanel;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QSettings;
class QSplitter;
class QStackedWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

struct Breakpoint {
    int line = 0;  // from 0
    QString condition, log;
    bool on = true, verified = true;
};

struct DebugPlan {  // how to debug something
    QString adapter;         // its name
    QString program;         // the adapter
    QStringList args;
    bool tcp = false;        // {port} in args
    QJsonObject launch;      // what it is told
    QStringList compile;     // first
    QString dir;
    QString error;           // why it can't be done
    QString tool, hint;      // what is missing, and what would install it
    QStringList check;       // has to succeed, or the tool is missing
};

class Debugger : public QObject {
    Q_OBJECT
public:
    enum State { Idle, Starting, Running, Stopped };
    struct Frame {
        int id = 0, line = 0, col = 0;
        QString name, path;
    };
    struct Thread {
        int id = 0;
        QString name;
    };
    explicit Debugger(QObject* parent = nullptr);
    ~Debugger() override;

    State state() const { return state_; }
    bool active() const { return state_ != Idle; }
    static DebugPlan planFor(const QString& lang, const QString& file, const RunSetup& setup, const QString& folder);
    static QVector<QPair<QString, DebugPlan>> configurations(const QString& folder, const QString& file, const QString& lang);  // .vscode/launch.json, .freepad/debug.json
    static bool canDebug(const QString& lang);

    void start(const DebugPlan& p);
    void stop();
    void restart();
    void resume();
    void pause();
    void step(const QString& how);  // "next", "stepIn", "stepOut"
    void runTo(const QString& path, int line);
    void pickFrame(int index);
    void pickThread(int id);
    const QVector<Frame>& frames() const { return frames_; }
    const QVector<Thread>& threads() const { return threads_; }
    int frameIndex() const { return frame_; }
    int thread() const { return thread_; }
    QString reason() const { return reason_; }

    using Vars = std::function<void(const QJsonArray& variables)>;
    void scopes(const Vars& f);
    void variables(int reference, const Vars& f);
    void evaluate(const QString& expression, const QString& context, const std::function<void(bool ok, const QString& value, int reference, const QString& type)>& f);
    void setVariable(int reference, const QString& name, const QString& value, const std::function<void(bool ok, const QString& s)>& f);
    DapClient* client() const { return dap_; }

    // breakpoints
    const QMap<QString, QVector<Breakpoint>>& breakpoints() const { return breaks_; }
    QVector<Breakpoint> breakpointsOf(const QString& path) const { return breaks_.value(key(path)); }
    QMap<int, int> marksOf(const QString& path) const;  // for Editor::setBreakpoints
    void toggle(const QString& path, int line);
    void change(const QString& path, const Breakpoint& b);
    void remove(const QString& path, int line);
    void removeAll();
    void shift(const QString& path, int line, int by);
    void load(QSettings* qs);
    const QJsonArray& exceptionKinds() const { return exceptionKinds_; }
    QSet<QString> exceptions() const { return exceptions_; }
    void setException(const QString& id, bool on);
    static QString key(const QString& path);

signals:
    void stateChanged();
    void framesChanged();
    void breakpointsChanged(const QString& path);  // empty: all
    void output(const QString& text, const QString& category);
    void terminalWanted(const QString& command, const QString& dir, const QMap<QString, QString>& env, const QString& title, const QString& shown);
    void toolMissing(const QString& what, const QString& tool, const QString& hint);
    void said(const QString& text, bool error);

private:
    void launch();
    void setState(State s);
    void stoppedAt(const QJsonObject& body);
    void loadFrames();
    void sendBreakpoints(const QString& path);
    void sendExceptions();
    void save();
    void over(const QString& why);

    State state_ = Idle;
    DebugPlan plan_;
    QPointer<DapClient> dap_;
    QPointer<QProcess> compiler_;
    QVector<Thread> threads_;
    QVector<Frame> frames_;
    int frame_ = 0, thread_ = 0;
    QString reason_;
    QMap<QString, QVector<Breakpoint>> breaks_;
    QMap<QString, QString> shown_;  // paths as they were given
    QJsonArray exceptionKinds_;
    QSet<QString> exceptions_{"uncaught"};
    QSettings* qs_ = nullptr;
    bool restarting_ = false, configured_ = false, quitting_ = false;
    QString once_;                  // run to here
    int onceLine_ = -1;
};

class DebugPanel : public QWidget {
    Q_OBJECT
public:
    DebugPanel(Debugger* d, QWidget* parent = nullptr);
    QTreeWidget* variables() const { return vars_; }
    QTreeWidget* stackTree() const { return stackTree_; }
    QTreeWidget* breakTree() const { return breaks_; }
    void addWatch(const QString& expression);
    QStringList watches() const { return watches_; }

signals:
    void startWanted();
    void configWanted();
    void openLocation(const QString& path, int line);
    void breakpointEditWanted(const QString& path, int line);

private:
    void refreshState();
    void refreshFrames();
    void refreshBreaks();
    void refreshVars();
    void refreshWatches();
    void fill(QTreeWidgetItem* parent, const QJsonArray& vars);
    QTreeWidgetItem* row(QTreeWidgetItem* parent, QTreeWidget* tree, const QString& name, const QString& value, int reference, const QString& type);
    void expand(QTreeWidgetItem* it);

    Debugger* dbg_;
    QToolButton *go_, *pause_, *over_, *into_, *out_, *restart_, *stop_;
    QTreeWidget *vars_, *watch_, *stackTree_, *breaks_;
    QLabel* status_;
    QSplitter* split_;
    QStringList watches_;
    QSet<QString> open_;   // what was unfolded, to keep it that way
    int round_ = 0;
};

class DebugConsole : public QWidget {
    Q_OBJECT
public:
    DebugConsole(Debugger* d, QWidget* parent = nullptr);
    void add(const QString& text, const QString& category);
    void clear();
    QString text() const;
    QLineEdit* field() const { return field_; }

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    Debugger* dbg_;
    QPlainTextEdit* out_;
    QLineEdit* field_;
    QStringList history_;
    int at_ = 0;
};

// The buttons above the code while something is being debugged.
class DebugBar : public QWidget {
    Q_OBJECT
public:
    DebugBar(Debugger* d, QWidget* parent);
    void place();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    void refresh();
    Debugger* dbg_;
    QToolButton *go_, *over_, *into_, *out_, *restart_, *stop_;
    QPoint grab_;
    bool moved_ = false;
};
