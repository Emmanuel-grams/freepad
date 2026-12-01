#include "git.h"

#include "../motionfx.h"

#include <QCheckBox>
#include <QClipboard>
#include <QCursor>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "../i18n.h"
#include "../theme.h"
#include "../widgets.h"
#include "panels.h"
#include "tools.h"

using theme::t;

namespace {
QString native(const QString& p) { return QDir::toNativeSeparators(p); }
constexpr int DIM = Qt::UserRole + 21, BADGE = Qt::UserRole + 24, BADGE_COLOR = Qt::UserRole + 25, STAGED = Qt::UserRole + 28, STATUS = Qt::UserRole + 29, KIND = Qt::UserRole + 30, SECTION = Qt::UserRole + 31;

QString ago(qint64 secs) {
    const qint64 d = QDateTime::currentSecsSinceEpoch() - secs;
    auto n = [](qint64 v, const char* one, const char* many) { return v == 1 ? tx(one) : tx(many).arg(v); };
    if (d < 90) return tx("just now");
    if (d < 3600) return n(d / 60, "a minute ago", "%1 minutes ago");
    if (d < 86400) return n(d / 3600, "an hour ago", "%1 hours ago");
    if (d < 86400 * 30) return n(d / 86400, "a day ago", "%1 days ago");
    if (d < 86400 * 365) return n(d / (86400 * 30), "a month ago", "%1 months ago");
    return n(d / (86400 * 365), "a year ago", "%1 years ago");
}
}  // namespace

// ---------------------------------------------------------------- git
Git::Git(QObject* parent) : QObject(parent) {
    timer_.setSingleShot(true);
    timer_.setInterval(250);
    connect(&timer_, &QTimer::timeout, this, [this] {
        auto nothing = [this] {
            top_.clear();
            branch_.clear();
            upstream_.clear();
            state_.clear();
            ahead_ = behind_ = 0;
            changes_.clear();
            byPath_.clear();
            emit changed();
        };
        if (dir_.isEmpty() || tools::find("git").isEmpty()) return nothing();
        run({"rev-parse", "--show-toplevel", "--absolute-git-dir"}, [this, nothing](bool ok, const QString& out) {
            if (!ok) return nothing();
            top_ = out.section('\n', 0, 0).trimmed();
            gitDir_ = out.section('\n', 1, 1).trimmed();
            const QDir g(gitDir_);
            state_ = g.exists("MERGE_HEAD") ? "merge" : g.exists("rebase-merge") || g.exists("rebase-apply") ? "rebase" : g.exists("CHERRY_PICK_HEAD") ? "cherry-pick" : g.exists("REVERT_HEAD") ? "revert" : "";
            run({"status", "--porcelain=v1", "-b", "-uall", "-z"}, [this](bool ok2, const QString& s) {
                if (!ok2) return;
                changes_.clear();
                byPath_.clear();
                upstream_.clear();
                ahead_ = behind_ = 0;
                gone_ = false;
                const QStringList parts = s.split(QChar(0), Qt::SkipEmptyParts);
                for (int i = 0; i < parts.size(); ++i) {
                    const QString& l = parts[i];
                    if (l.startsWith("## ")) {
                        QString head = l.mid(3);
                        const int box = int(head.indexOf(" ["));
                        if (box > 0) {
                            const QString info = head.mid(box + 2);
                            static const QRegularExpression a("ahead (\\d+)"), b("behind (\\d+)");
                            ahead_ = a.match(info).captured(1).toInt();
                            behind_ = b.match(info).captured(1).toInt();
                            gone_ = info.startsWith("gone");
                            head = head.left(box);
                        }
                        branch_ = head.section("...", 0, 0);
                        upstream_ = head.section("...", 1, 1);
                        if (branch_.startsWith("No commits yet on ")) branch_ = branch_.mid(18);
                        if (branch_.startsWith("HEAD (no branch)")) branch_ = tx("no branch");
                        continue;
                    }
                    if (l.size() < 4) continue;
                    Change c;
                    c.staged = l[0].toLatin1();
                    c.work = l[1].toLatin1();
                    c.path = l.mid(3);
                    const QString two = l.left(2);
                    c.conflict = two.contains('U') || two == "AA" || two == "DD";
                    if (c.staged == 'R' || c.staged == 'C') ++i;  // the old name follows
                    changes_ << c;
                    byPath_.insert((top_ + "/" + c.path).toLower(), c.conflict ? '!' : c.staged == '?' ? 'U' : c.work != ' ' ? c.work : c.staged);
                }
                emit changed();
            });
        });
    });
}

void Git::setFolder(const QString& dir) {
    dir_ = dir;
    refresh();
}

void Git::refresh() { timer_.start(); }

int Git::conflicts() const {
    int n = 0;
    for (auto& c : changes_) n += c.conflict;
    return n;
}

char Git::statusOf(const QString& p) const { return byPath_.value(QDir::fromNativeSeparators(p).toLower(), 0); }

void Git::run(const QStringList& args, const Done& f) {
    const QString exe = tools::find("git");
    if (exe.isEmpty() || dir_.isEmpty()) return f(false, tx("Git isn't installed."));
    auto* p = new QProcess(this);
    p->setWorkingDirectory(dir_);
    QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
    e.insert("GIT_TERMINAL_PROMPT", "0");  // it would wait for an answer nobody can type; its own windows still come
    e.insert("GIT_OPTIONAL_LOCKS", "0");
    e.insert("GIT_EDITOR", "true");        // messages are written here, not in an editor it opens
    p->setProcessEnvironment(e);
    connect(p, &QProcess::finished, this, [p, f](int code, QProcess::ExitStatus) {
        const QString out = QString::fromUtf8(p->readAllStandardOutput()), err = QString::fromUtf8(p->readAllStandardError());
        p->deleteLater();
        f(code == 0, code == 0 ? out : (err.trimmed().isEmpty() ? out : err.trimmed().isEmpty() || out.trimmed().isEmpty() ? err : err + "\n" + out));
    });
    connect(p, &QProcess::errorOccurred, this, [p, f](QProcess::ProcessError er) {
        if (er != QProcess::FailedToStart) return;
        p->deleteLater();
        f(false, tx("Git couldn't be started."));
    });
    p->start(exe, QStringList{"-c", "core.quotepath=off"} + args);
}

void Git::lineChanges(const QString& path, const std::function<void(const QMap<int, char>&)>& f) {
    if (top_.isEmpty() || !QDir::fromNativeSeparators(path).startsWith(top_ + "/", Qt::CaseInsensitive)) return f({});
    run({"diff", "-U0", "--no-color", "--no-ext-diff", "HEAD", "--", native(path)}, [f](bool ok, const QString& out) {
        QMap<int, char> m;
        static const QRegularExpression re(R"(^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@)", QRegularExpression::MultilineOption);
        if (ok) {
            auto it = re.globalMatch(out);
            while (it.hasNext()) {
                const auto x = it.next();
                const int del = x.captured(2).isEmpty() ? 1 : x.captured(2).toInt(), start = x.captured(3).toInt(), add = x.captured(4).isEmpty() ? 1 : x.captured(4).toInt();
                if (add == 0) m[start] = 'd';
                for (int i = 0; i < add; ++i) m[start - 1 + i] = del == 0 ? 'a' : 'm';
            }
        }
        f(m);
    });
}

void Git::branches(const std::function<void(const QList<Branch>&)>& f) {
    run({"for-each-ref", "--sort=-committerdate", "--format=%(refname)%09%(refname:short)%09%(upstream:short)%09%(HEAD)%09%(committerdate:unix)", "refs/heads", "refs/remotes"}, [f](bool ok, const QString& out) {
        QList<Branch> l;
        if (ok)
            for (const QString& line : out.split('\n', Qt::SkipEmptyParts)) {
                const QStringList p = line.split('\t');
                if (p.size() < 5 || p[0].endsWith("/HEAD")) continue;
                Branch b;
                b.remote = p[0].startsWith("refs/remotes/");
                b.name = p[1];
                b.upstream = p[2];
                b.current = p[3] == "*";
                b.when = ago(p[4].toLongLong());
                l << b;
            }
        f(l);
    });
}

void Git::log(int count, const QString& path, const std::function<void(const QList<Commit>&)>& f) {
    QStringList args{"log", "-n", QString::number(count), "--pretty=format:%h%x1f%s%x1f%an%x1f%at%x1f%D"};
    if (!path.isEmpty()) args << "--follow" << "--" << native(path);
    run(args, [f](bool ok, const QString& out) {
        QList<Commit> l;
        if (ok)
            for (const QString& line : out.split('\n', Qt::SkipEmptyParts)) {
                const QStringList p = line.split(QChar(0x1f));
                if (p.size() < 5) continue;
                l << Commit{p[0], p[1], p[2], ago(p[3].toLongLong()), p[4]};
            }
        f(l);
    });
}

void Git::stashes(const std::function<void(const QList<Stash>&)>& f) {
    run({"stash", "list", "--pretty=format:%gd%x1f%s%x1f%at"}, [f](bool ok, const QString& out) {
        QList<Stash> l;
        if (ok)
            for (const QString& line : out.split('\n', Qt::SkipEmptyParts)) {
                const QStringList p = line.split(QChar(0x1f));
                if (p.size() >= 3) l << Stash{p[0], p[1], ago(p[2].toLongLong())};
            }
        f(l);
    });
}

void Git::blame(const QString& path, const std::function<void(const QHash<int, QString>&)>& f) {
    if (top_.isEmpty() || !QDir::fromNativeSeparators(path).startsWith(top_ + "/", Qt::CaseInsensitive)) return f({});
    run({"blame", "--line-porcelain", "--", native(path)}, [f](bool ok, const QString& out) {
        QHash<int, QString> m;
        if (!ok) return f(m);
        int line = -1;
        QString author, summary;
        qint64 when = 0;
        bool own = false;
        for (const QString& l : out.split('\n')) {
            if (l.startsWith('\t')) {
                if (line >= 0) m[line] = own ? tx("Not committed yet") : author + ", " + ago(when) + "  ·  " + summary;
                line = -1;
            } else if (line < 0) {
                const QStringList p = l.split(' ');
                if (p.size() >= 3 && p[0].size() >= 40) {
                    line = p[2].toInt() - 1;
                    own = p[0].startsWith("0000000000");
                }
            } else if (l.startsWith("author ")) author = l.mid(7);
            else if (l.startsWith("author-time ")) when = l.mid(12).toLongLong();
            else if (l.startsWith("summary ")) summary = l.mid(8);
        }
        f(m);
    });
}

// ---------------------------------------------------------------- panel
GitPanel::GitPanel(Git* git, QWidget* parent) : QWidget(parent), git_(git) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* rf = theme::iconButton("refresh", "Refresh", 13);
    auto* more = theme::iconButton("more", "More", 14);
    v->addWidget(panelHeader("Source control", {rf, more}));
    stack_ = new QStackedWidget;
    empty_ = new EmptyState("branch", "No repository", "Open a folder that is in a Git repository to see and commit its changes, or start one in the open folder.", "Start a repository here");
    stack_->addWidget(empty_);
    auto* page = new QWidget;
    auto* pv = new QVBoxLayout(page);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(0);
    auto* box = new QWidget;
    auto* bv = new QVBoxLayout(box);
    bv->setContentsMargins(10, 0, 10, 10);
    bv->setSpacing(8);
    auto* top = new QHBoxLayout;
    top->setSpacing(4);
    branch_ = new QToolButton;
    branch_->setObjectName("textButton");
    branch_->setIcon(theme::icon("branch", theme::Tint::Dim));
    branch_->setIconSize(QSize(14, 14));
    branch_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    branch_->setToolTip(tx("Switch branch, or make a new one"));
    branch_->setFixedHeight(28);
    branch_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    sync_ = textButton("Sync");
    sync_->setFixedHeight(28);
    top->addWidget(branch_, 1);
    top->addWidget(sync_);
    bv->addLayout(top);
    stateRow_ = new QWidget;
    auto* sr = new QHBoxLayout(stateRow_);
    sr->setContentsMargins(0, 0, 0, 0);
    stateText_ = theme::label({}, theme::Type::Body);
    stateText_->setWordWrap(true);
    auto* abort = new QPushButton(tx("Cancel it"));
    goOn_ = new QPushButton(tx("Continue"));
    sr->addWidget(stateText_, 1);
    sr->addWidget(abort);
    sr->addWidget(goOn_);
    bv->addWidget(stateRow_);
    text_ = new QPlainTextEdit;
    text_->setPlaceholderText(tx("What changed?"));
    text_->setAccessibleName(tx("Commit message"));
    text_->setFixedHeight(64);
    text_->setTabChangesFocus(true);
    bv->addWidget(text_);
    auto* cr = new QHBoxLayout;
    cr->setSpacing(4);
    commit_ = new QPushButton(tx("Commit"));
    commit_->setProperty("accent", true);
    commitMore_ = theme::iconButton("down", "More ways to commit", 10);
    cr->addWidget(commit_, 1);
    cr->addWidget(commitMore_);
    bv->addLayout(cr);
    pv->addWidget(box);
    tree_ = new QTreeWidget;
    tree_->setHeaderHidden(true);
    tree_->setRootIsDecorated(false);
    tree_->setIndentation(14);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setUniformRowHeights(true);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setTextElideMode(Qt::ElideRight);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setAccessibleName(tx("Source control"));
    useRichRows(tree_);
    pv->addWidget(tree_, 1);
    stack_->addWidget(page);
    v->addWidget(stack_, 1);

    connect(rf, &QToolButton::clicked, git_, &Git::refresh);
    connect(more, &QToolButton::clicked, this, &GitPanel::moreMenu);
    connect(empty_, &EmptyState::clicked, this, &GitPanel::init);
    connect(branch_, &QToolButton::clicked, this, &GitPanel::branchMenu);
    connect(sync_, &QToolButton::clicked, this, &GitPanel::sync);
    connect(abort, &QPushButton::clicked, this, &GitPanel::abortState);
    connect(goOn_, &QPushButton::clicked, this, &GitPanel::continueState);
    connect(commit_, &QPushButton::clicked, this, [this] { commit(false); });
    connect(commitMore_, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        const bool can = commit_->isEnabled();
        m.addAction("Commit", this, [this] { commit(false); })->setEnabled(can);
        m.addAction("Commit and push", this, [this] { commit(true); })->setEnabled(can);
        m.addSeparator();
        m.addAction("Add to the last commit", this, &GitPanel::amend)->setEnabled(!log_.isEmpty() || git_->ahead());
        m.addAction("Take back the last commit (keeps the changes)", this, &GitPanel::undoCommit);
        m.exec(commitMore_->mapToGlobal(QPoint(0, commitMore_->height() + 2)));
    });
    connect(git_, &Git::changed, this, &GitPanel::rebuild);
    connect(text_, &QPlainTextEdit::textChanged, this, [this] { commit_->setEnabled(!text_->toPlainText().trimmed().isEmpty() && !git_->changes().isEmpty() && !git_->conflicts()); });
    connect(tree_, &QTreeWidget::itemClicked, this, &GitPanel::itemClicked);
    connect(tree_, &QWidget::customContextMenuRequested, this, &GitPanel::itemMenu);
    auto fold = [this](QTreeWidgetItem* it, bool open) {
        const QString s = it->data(0, SECTION).toString();
        if (s.isEmpty()) return;
        if (open) closed_.remove(s);
        else closed_.insert(s);
        if (open && s == "history") {
            logKey_.clear();
            rebuild();
        }
    };
    connect(tree_, &QTreeWidget::itemExpanded, this, [fold](QTreeWidgetItem* it) { fold(it, true); });
    connect(tree_, &QTreeWidget::itemCollapsed, this, [fold](QTreeWidgetItem* it) { fold(it, false); });
    rebuild();
}

void GitPanel::busy(const QString& what) {
    motion::setBusy(this, !what.isEmpty());
    sync_->setEnabled(what.isEmpty());
    if (!what.isEmpty()) sync_->setText(what);
}

void GitPanel::act(const QStringList& args, const QString& success, const std::function<void(bool)>& then) {
    const QPointer<GitPanel> alive(this);
    git_->run(args, [this, alive, success, then](bool ok, const QString& out) {
        if (!alive) return;
        if (!ok) emit said(out.trimmed(), true);
        else if (!success.isEmpty()) emit said(success, false);
        git_->refresh();
        emit filesChanged();
        if (then) then(ok);
    });
}

void GitPanel::rebuild() {
    const int scroll = tree_->verticalScrollBar()->value();
    const QSignalBlocker quiet(tree_);
    tree_->clear();
    if (git_->top().isEmpty()) {
        const bool have = !tools::find("git").isEmpty();
        empty_->setText(have ? "No repository" : "Git isn't installed", have ? "Open a folder that is in a Git repository to see and commit its changes, or start one in the open folder." : "With Git installed, changes, branches and history appear here.");
        for (auto* b : empty_->findChildren<QPushButton*>()) b->setVisible(have && !git_->folder().isEmpty());
        stack_->setCurrentIndex(0);
        return;
    }
    stack_->setCurrentIndex(1);
    branch_->setText(" " + git_->branch());
    busy({});
    const int a = git_->ahead(), b = git_->behind();
    sync_->setText(git_->upstream().isEmpty() ? tx("Publish") : a || b ? QString("%1%2").arg(b ? QString("↓%1 ").arg(b) : QString(), a ? QString("↑%1").arg(a) : QString()).trimmed() : tx("Sync"));
    sync_->setToolTip(git_->upstream().isEmpty() ? tx("Push this branch to the server for the first time") : b && a ? tx("Pull %1 and push %2 commits").arg(b).arg(a) : b ? tx("Pull %1 commits").arg(b) : a ? tx("Push %1 commits").arg(a) : tx("Look for changes on the server"));
    const QString st = git_->state();
    stateRow_->setVisible(!st.isEmpty());
    const int conflicts = git_->conflicts();
    if (!st.isEmpty()) {
        const QString name = st == "merge" ? tx("Merging") : st == "rebase" ? tx("Rebasing") : st == "cherry-pick" ? tx("Taking over a commit") : tx("Reverting a commit");
        stateText_->setText(name + ": " + (conflicts ? tx("%1 to solve").arg(conflicts) : tx("ready")));
        goOn_->setEnabled(conflicts == 0);
    }
    auto head = [&](const QString& title, const QString& id) {
        auto* h = new QTreeWidgetItem(tree_);
        h->setText(0, title);
        h->setForeground(0, t().text2);
        h->setFlags(Qt::ItemIsEnabled);
        h->setData(0, SECTION, id);
        return h;
    };
    auto fileRow = [&](QTreeWidgetItem* parent, const Git::Change& c, char s, bool staged) {
        auto* it = new QTreeWidgetItem(parent);
        it->setText(0, QFileInfo(c.path).fileName());
        it->setIcon(0, theme::fileIcon(c.path));
        const QString dir = QFileInfo(c.path).path();
        it->setData(0, DIM, dir == "." ? QString() : native(dir));
        it->setData(0, Qt::UserRole, c.path);
        it->setData(0, BADGE, c.conflict ? QString("!") : s == '?' ? QString("U") : QString(QChar(s)));
        it->setData(0, BADGE_COLOR, c.conflict ? "bad" : s == '?' || s == 'A' ? "good" : s == 'D' ? "bad" : "warn");
        it->setData(0, STAGED, staged);
        it->setData(0, STATUS, QChar(c.conflict ? '!' : s));
        it->setData(0, KIND, "file");
        it->setToolTip(0, native(c.path));
    };
    auto section = [&](const QString& title, const QString& id, int which) {
        QTreeWidgetItem* h = nullptr;
        for (auto& c : git_->changes()) {
            if (which == 0 ? !c.conflict : c.conflict) continue;
            const char s = which == 1 ? c.staged : c.work;
            if (which != 0 && (s == ' ' || (which == 1 && c.staged == '?'))) continue;
            if (!h) h = head(title, id);
            fileRow(h, c, s, which == 1);
        }
        if (h) {
            h->setData(0, BADGE, QString::number(h->childCount()));
            h->setExpanded(!closed_.contains(id));
        }
    };
    section(tx("To solve"), "conflicts", 0);
    section(tx("Staged"), "staged", 1);
    section(tx("Changes"), "changes", 2);
    if (git_->changes().isEmpty()) {
        auto* it = new QTreeWidgetItem(tree_);
        it->setText(0, tx("Nothing has changed"));
        it->setForeground(0, t().text3);
        it->setFlags(Qt::NoItemFlags);
    }
    if (!stashes_.isEmpty()) {
        auto* h = head(tx("Put aside"), "stashes");
        for (auto& s : std::as_const(stashes_)) {
            auto* it = new QTreeWidgetItem(h);
            it->setText(0, s.subject);
            it->setData(0, DIM, s.when);
            it->setData(0, Qt::UserRole, s.ref);
            it->setData(0, KIND, "stash");
            it->setIcon(0, theme::icon("paste", theme::Tint::Dim));
        }
        h->setData(0, BADGE, QString::number(h->childCount()));
        h->setExpanded(!closed_.contains("stashes"));
    }
    auto* h = head(tx("History"), "history");
    h->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    for (auto& c : std::as_const(log_)) {
        auto* it = new QTreeWidgetItem(h);
        it->setText(0, c.subject);
        it->setData(0, DIM, c.author + ", " + c.when);
        it->setData(0, Qt::UserRole, c.hash);
        it->setData(0, KIND, "commit");
        it->setIcon(0, theme::icon("history", theme::Tint::Dim));
        it->setToolTip(0, c.hash + "  " + c.subject + (c.refs.isEmpty() ? QString() : "\n" + c.refs));
        QStringList refs;
        for (const QString& r : c.refs.split(", ", Qt::SkipEmptyParts)) refs << QString(r).remove("HEAD -> ");
        if (!refs.isEmpty()) it->setData(0, BADGE, refs.first());
    }
    if (log_.isEmpty()) {
        auto* it = new QTreeWidgetItem(h);
        it->setText(0, "…");
        it->setFlags(Qt::NoItemFlags);
    }
    h->setExpanded(!closed_.contains("history"));
    tree_->verticalScrollBar()->setValue(scroll);
    commit_->setEnabled(!text_->toPlainText().trimmed().isEmpty() && !git_->changes().isEmpty() && !conflicts);
    if (st == "merge" && text_->toPlainText().trimmed().isEmpty()) {  // git's own words for it
        QFile f(git_->top() + "/.git/MERGE_MSG");
        if (f.open(QIODevice::ReadOnly)) {
            QStringList l = QString::fromUtf8(f.readAll()).split('\n');
            l.removeIf([](const QString& x) { return x.startsWith('#'); });
            text_->setPlainText(l.join('\n').trimmed());
        }
    }
    // the rest takes a moment, and is only asked for when it may be different
    const QString key = git_->top() + git_->branch() + QString::number(a) + "/" + QString::number(b) + QString::number(git_->changes().size()) + st + (closed_.contains("history") ? "" : "h");
    if (key == logKey_) return;
    logKey_ = key;
    const QPointer<GitPanel> alive(this);
    git_->stashes([this, alive](const QList<Git::Stash>& l) {
        if (!alive) return;
        bool same = l.size() == stashes_.size();
        for (int i = 0; same && i < l.size(); ++i) same = l[i].ref == stashes_[i].ref && l[i].subject == stashes_[i].subject;
        stashes_ = l;
        if (!same) rebuild();
    });
    if (!closed_.contains("history"))
        git_->log(60, {}, [this, alive](const QList<Git::Commit>& l) {
            if (!alive) return;
            log_ = l;
            rebuild();
        });
}

void GitPanel::itemClicked(QTreeWidgetItem* it) {
    const QString kind = it->data(0, KIND).toString(), what = it->data(0, Qt::UserRole).toString();
    if (it->data(0, SECTION).isValid()) return it->setExpanded(!it->isExpanded());
    if (kind == "commit") return showCommit(what, it->text(0));
    if (kind == "stash") {
        git_->run({"stash", "show", "-p", "--no-color", what}, [this, it = it->text(0)](bool ok, const QString& out) {
            if (ok) emit openDiff(it + " (" + tx("put aside") + ")", out);
        });
        return;
    }
    if (kind != "file") return;
    const bool staged = it->data(0, STAGED).toBool();
    const QChar st = it->data(0, STATUS).toChar();
    if (st == '?' || st == '!') return emit openFile(git_->top() + "/" + what);
    QStringList args{"diff", "--no-color", "--no-ext-diff"};
    if (staged) args << "--cached";
    git_->run(args + QStringList{"--", git_->top() + "/" + what}, [this, what](bool ok, const QString& out) {
        if (ok) emit openDiff(QFileInfo(what).fileName() + " (" + tx("changes") + ")", out);
    });
}

void GitPanel::showCommit(const QString& hash, const QString& subject) {
    git_->run({"show", "--no-color", "--no-ext-diff", "--stat", "-p", hash}, [this, hash, subject](bool ok, const QString& out) {
        if (ok) emit openDiff(hash + " " + subject.left(40), out);
        else emit said(out.trimmed(), true);
    });
}

void GitPanel::showFileHistory(const QString& path) {
    git_->log(80, path, [this, path](const QList<Git::Commit>& l) {
        if (l.isEmpty()) return emit said(tx("This file has no history yet."), false);
        QMenu m(this);
        for (auto& c : l) m.addAction(QString(c.subject.left(60) + "   " + c.author + ", " + c.when).replace('&', "&&"), this, [this, c, path] {
            git_->run({"show", c.hash + ":" + QDir(git_->top()).relativeFilePath(path)}, [this, c, path](bool ok, const QString& old) {
                if (ok) emit compareWith(path, QFileInfo(path).fileName() + " @ " + c.hash, old);
                else emit said(old.trimmed(), true);
            });
        });
        m.exec(QCursor::pos());
    });
}

void GitPanel::itemMenu(const QPoint& at) {
    QTreeWidgetItem* it = tree_->itemAt(at);
    if (!it) return;
    const QString kind = it->data(0, KIND).toString(), what = it->data(0, Qt::UserRole).toString();
    const QPoint global = tree_->viewport()->mapToGlobal(at);
    QMenu m(this);
    if (kind == "commit") {
        m.addAction("Show", this, [this, what, s = it->text(0)] { showCommit(what, s); });
        m.addAction("New branch from here…", this, [this, what] {
            bool ok = false;
            const QString n = QInputDialog::getText(this, tx("New branch"), tx("Name:"), QLineEdit::Normal, {}, &ok).trimmed();
            if (ok && !n.isEmpty()) act({"switch", "-c", n, what}, tx("On %1").arg(n));
        });
        m.addAction("Take over this commit (cherry-pick)", this, [this, what] { act({"cherry-pick", what}); });
        m.addAction("Undo this commit with a new one (revert)", this, [this, what] { act({"revert", "--no-edit", what}); });
        m.addAction("Copy its number", this, [this, what] { git_->run({"rev-parse", what}, [](bool ok, const QString& out) { if (ok) QGuiApplication::clipboard()->setText(out.trimmed()); }); });
    } else if (kind == "stash") {
        m.addAction("Get back", this, [this, what] { act({"stash", "pop", what}, {}, [this](bool) { logKey_.clear(); }); });
        m.addAction("Get back and keep it here", this, [this, what] { act({"stash", "apply", what}); });
        m.addAction("Delete…", this, [this, what] {
            if (QMessageBox::question(this, "Freepad", tx("Delete what was put aside? This can't be undone.")) == QMessageBox::Yes) act({"stash", "drop", what}, {}, [this](bool) { logKey_.clear(); });
        });
    } else if (kind == "file") {
        const QString path = git_->top() + "/" + what;
        const bool staged = it->data(0, STAGED).toBool();
        const QChar st = it->data(0, STATUS).toChar();
        m.addAction("Open file", this, [this, path] { emit openFile(path); });
        if (st == '!') {
            m.addSeparator();
            m.addAction("Keep mine", this, [this, path] { act({"checkout", "--ours", "--", path}, {}, [this, path](bool ok) { if (ok) act({"add", "--", path}); }); });
            m.addAction("Take theirs", this, [this, path] { act({"checkout", "--theirs", "--", path}, {}, [this, path](bool ok) { if (ok) act({"add", "--", path}); }); });
            m.addAction("It is solved", this, [this, path] { act({"add", "--", path}); });
        } else {
            if (st != '?' && st != 'A') {
                m.addAction("Compare with the last commit", this, [this, path, what] {
                    git_->run({"show", "HEAD:" + what}, [this, path](bool ok, const QString& old) {
                        if (ok) emit compareWith(path, QFileInfo(path).fileName() + " (" + tx("last commit") + ")", old);
                        else emit said(old.trimmed(), true);
                    });
                });
                m.addAction("Its history…", this, [this, path] { showFileHistory(path); });
            }
            m.addSeparator();
            if (staged) m.addAction("Unstage", this, [this, path] { act({"restore", "--staged", "--", path}); });
            else m.addAction("Stage", this, [this, path] { act({"add", "--", path}); });
            if (!staged && st != '?')
                m.addAction("Discard changes…", this, [this, path] {
                    if (QMessageBox::question(this, "Freepad", tx("Throw away the changes in %1? This can't be undone.").arg(QFileInfo(path).fileName())) == QMessageBox::Yes) act({"restore", "--", path});
                });
            if (st == '?')
                m.addAction("Ignore this file", this, [this, what] {
                    QFile f(git_->top() + "/.gitignore");
                    if (!f.open(QIODevice::ReadWrite)) return emit said(f.errorString(), true);
                    const QByteArray old = f.readAll();
                    f.write((old.isEmpty() || old.endsWith('\n') ? QByteArray() : QByteArray("\n")) + "/" + what.toUtf8() + "\n");
                    f.close();
                    git_->refresh();
                });
        }
    } else if (it->data(0, SECTION).toString() == "changes") {
        m.addAction("Stage everything", this, [this] { act({"add", "-A"}); });
    } else if (it->data(0, SECTION).toString() == "staged") {
        m.addAction("Unstage everything", this, [this] { act({"reset", "-q"}); });
    }
    if (!m.isEmpty()) m.exec(global);
}

void GitPanel::moreMenu() {
    QMenu m(this);
    const bool repo = !git_->top().isEmpty();
    auto add = [&](const char* text, auto f, bool on = true) { m.addAction(QString::fromUtf8(text), this, f)->setEnabled(on && repo); };
    add("Pull", [this] { pull(); });
    add("Push", [this] { push(); });
    add("Look for changes on the server (fetch)", [this] { fetch(); });
    m.addSeparator();
    add("New branch…", [this] { newBranch(); });
    add("Put changes aside (stash)", [this] { stash(false); }, !git_->changes().isEmpty());
    add("Put changes and new files aside", [this] { stash(true); }, !git_->changes().isEmpty());
    m.addSeparator();
    add("Stage everything", [this] { act({"add", "-A"}); }, !git_->changes().isEmpty());
    add("Add to the last commit", [this] { amend(); });
    add("Take back the last commit (keeps the changes)", [this] { undoCommit(); });
    m.addSeparator();
    add("Set the server's address…", [this] {
        git_->run({"remote", "get-url", "origin"}, [this](bool have, const QString& url) {
            bool ok = false;
            const QString u = QInputDialog::getText(this, tx("Server"), tx("Address of the repository on the server:"), QLineEdit::Normal, have ? url.trimmed() : QString(), &ok).trimmed();
            if (ok && !u.isEmpty()) act(have ? QStringList{"remote", "set-url", "origin", u} : QStringList{"remote", "add", "origin", u}, tx("Saved."));
        });
    });
    m.addAction("Copy a repository from a server (clone)…", this, &GitPanel::cloneWanted);
    if (!repo && !git_->folder().isEmpty()) m.addAction("Start a repository here", this, &GitPanel::init);
    m.exec(QCursor::pos());
}

void GitPanel::init() {
    if (git_->folder().isEmpty()) return;
    act({"init", "-b", "main"}, tx("Started a repository."));
}

// ---------------------------------------------------------------- branches
void GitPanel::fillBranchMenu(QMenu* m, const QList<Git::Branch>& list) {
    m->addAction(theme::icon("add"), "New branch…", this, &GitPanel::newBranch);
    m->addSeparator();
    QSet<QString> local;
    for (auto& b : list)
        if (!b.remote) local << b.name << b.upstream;
    int n = 0;
    for (auto& b : list) {
        if (b.remote) continue;
        QAction* a = m->addAction(QString(b.name + "\t" + b.when).replace('&', "&&"), this, [this, b] { switchTo(b.name, false); });
        a->setCheckable(true);
        a->setChecked(b.current);
        if (++n >= 25) break;
    }
    QMenu* remote = nullptr;
    for (auto& b : list) {
        if (!b.remote || local.contains(b.name)) continue;
        if (!remote) {
            m->addSeparator();
            remote = m->addMenu("On the server");
        }
        remote->addAction(QString(b.name).replace('&', "&&"), this, [this, b] { switchTo(b.name, true); });
        if (remote->actions().size() > 40) break;
    }
    m->addSeparator();
    QMenu* mm = m->addMenu("Merge into %1");
    mm->setTitle(tx("Merge into %1").arg(git_->branch()).replace('&', "&&"));
    QMenu* del = m->addMenu("Delete a branch");
    n = 0;
    for (auto& b : list) {
        if (b.current || ++n > 40) continue;
        mm->addAction(QString(b.name).replace('&', "&&"), this, [this, b] { merge(b.name); });
        if (!b.remote)
            del->addAction(QString(b.name).replace('&', "&&"), this, [this, b] {
                const QPointer<GitPanel> alive(this);
                git_->run({"branch", "-d", b.name}, [this, alive, b](bool ok, const QString& out) {
                    if (!alive) return;
                    if (ok) return emit said(tx("Deleted %1.").arg(b.name), false);
                    if (!out.contains("not fully merged")) return emit said(out.trimmed(), true);
                    if (QMessageBox::question(this, "Freepad", tx("%1 has commits that are nowhere else. Delete it anyway? They would be lost.").arg(b.name)) == QMessageBox::Yes) act({"branch", "-D", b.name}, tx("Deleted %1.").arg(b.name));
                });
            });
    }
    mm->setEnabled(!mm->isEmpty());
    del->setEnabled(!del->isEmpty());
}

void GitPanel::branchMenu() {
    const QPointer<GitPanel> alive(this);
    git_->branches([this, alive](const QList<Git::Branch>& l) {
        if (!alive) return;
        QMenu m(this);
        fillBranchMenu(&m, l);
        m.exec(branch_->mapToGlobal(QPoint(0, branch_->height() + 2)));
    });
}

void GitPanel::newBranch() {
    bool ok = false;
    QString n = QInputDialog::getText(this, tx("New branch"), tx("Name:"), QLineEdit::Normal, {}, &ok).trimmed();
    n.replace(QRegularExpression("\\s+"), "-");
    if (ok && !n.isEmpty()) act({"switch", "-c", n}, tx("On %1").arg(n));
}

void GitPanel::switchTo(const QString& name, bool remote) {
    const QPointer<GitPanel> alive(this);
    const QStringList args = remote ? QStringList{"switch", "--track", name} : QStringList{"switch", name};
    git_->run(args, [this, alive, args, name](bool ok, const QString& out) {
        if (!alive) return;
        if (!ok && out.contains("would be overwritten")) {
            if (QMessageBox::question(this, "Freepad", tx("Your changes stand in the way of %1. Put them aside first? You find them under “Put aside” afterwards.").arg(name)) == QMessageBox::Yes)
                act({"stash", "push", "-u"}, {}, [this, args](bool done) {
                    if (done) act(args);
                });
            return;
        }
        if (!ok) emit said(out.trimmed(), true);
        else emit said(tx("On %1").arg(name), false);
        git_->refresh();
        emit filesChanged();
    });
}

void GitPanel::merge(const QString& name) {
    const QPointer<GitPanel> alive(this);
    git_->run({"merge", "--no-edit", name}, [this, alive, name](bool ok, const QString& out) {
        if (!alive) return;
        if (ok) emit said(out.contains("Already up to date") ? tx("There is nothing new in %1.").arg(name) : tx("Merged %1.").arg(name), false);
        else if (out.contains("CONFLICT")) emit said(tx("Both changed the same lines. Solve the files under “To solve”, then continue."), true);
        else emit said(out.trimmed(), true);
        git_->refresh();
        emit filesChanged();
    });
}

void GitPanel::abortState() {
    const QString s = git_->state();
    if (s.isEmpty()) return;
    if (QMessageBox::question(this, "Freepad", tx("Go back to how it was before? What you solved so far is lost.")) != QMessageBox::Yes) return;
    text_->clear();
    act({s, "--abort"}, tx("Back to how it was."));
}

void GitPanel::continueState() {
    const QString s = git_->state();
    if (s.isEmpty() || git_->conflicts()) return;
    const QString msg = text_->toPlainText().trimmed();
    auto done = [this](bool ok) {
        if (ok) text_->clear();
    };
    if (s == "merge") act(msg.isEmpty() ? QStringList{"commit", "--no-edit"} : QStringList{"commit", "-m", msg}, tx("Merged."), done);
    else act({s, "--continue"}, tx("Done."), done);
}

// ---------------------------------------------------------------- commits
void GitPanel::askWho(const std::function<void()>& then) {
    QDialog d(this);
    d.setWindowTitle(tx("Who commits?"));
    auto* f = new QFormLayout(&d);
    f->setContentsMargins(20, 18, 20, 18);
    auto* l = theme::label("Git writes a name and an e-mail address into every commit. Others see them once you push.", theme::Type::Body, "dim");
    l->setWordWrap(true);
    f->addRow(l);
    auto *name = new QLineEdit, *mail = new QLineEdit;
    f->addRow(tx("Name"), name);
    f->addRow(tx("E-mail"), mail);
    auto* all = new QCheckBox(tx("For all repositories on this PC"));
    all->setChecked(true);
    f->addRow(all);
    auto* ok = new QPushButton(tx("Save"));
    ok->setProperty("accent", true);
    f->addRow(ok);
    connect(ok, &QPushButton::clicked, &d, &QDialog::accept);
    if (d.exec() != QDialog::Accepted || name->text().trimmed().isEmpty() || mail->text().trimmed().isEmpty()) return;
    QStringList c{"config"};
    if (all->isChecked()) c << "--global";
    const QString m = mail->text().trimmed();
    act(c + QStringList{"user.name", name->text().trimmed()}, {}, [this, c, m, then](bool good) {
        if (good) act(c + QStringList{"user.email", m}, {}, [then](bool g) { if (g) then(); });
    });
}

void GitPanel::commit(bool thenPush) {
    const QString msg = text_->toPlainText().trimmed();
    if (msg.isEmpty()) return;
    bool staged = false;
    for (auto& c : git_->changes()) staged = staged || (c.staged != ' ' && c.staged != '?');
    const QPointer<GitPanel> alive(this);
    auto go = [this, alive, msg, thenPush] {
        git_->run({"commit", "-m", msg}, [this, alive, thenPush](bool ok, const QString& out) {
            if (!alive) return;
            if (!ok && out.contains("user.email")) return askWho([this, thenPush] { commit(thenPush); });
            if (ok) {
                text_->clear();
                logKey_.clear();
            }
            emit said(ok ? tx("Committed.") : out.trimmed(), !ok);
            git_->refresh();
            if (ok && thenPush) push();
        });
    };
    if (staged) return go();
    // nothing staged: everything, as the list shows it
    git_->run({"add", "-A"}, [this, alive, go](bool ok, const QString& out) {
        if (!alive) return;
        if (ok) go();
        else emit said(out.trimmed(), true);
    });
}

void GitPanel::amend() {
    const QString msg = text_->toPlainText().trimmed();
    if (git_->ahead() == 0 && !git_->upstream().isEmpty() &&
        QMessageBox::question(this, "Freepad", tx("The last commit is on the server already. Changing it makes your history differ from the server's. Go on?")) != QMessageBox::Yes)
        return;
    bool staged = false;
    for (auto& c : git_->changes()) staged = staged || (c.staged != ' ' && c.staged != '?');
    QStringList args{"commit", "--amend"};
    if (!staged) args << "-a";
    if (msg.isEmpty()) args << "--no-edit";
    else args << "-m" << msg;
    act(args, tx("Added to the last commit."), [this](bool ok) {
        if (ok) text_->clear();
        logKey_.clear();
    });
}

void GitPanel::undoCommit() {
    if (git_->ahead() == 0 && !git_->upstream().isEmpty()) return emit said(tx("The last commit is on the server already. Use “Undo this commit with a new one” in the history."), true);
    const QPointer<GitPanel> alive(this);
    git_->run({"log", "-1", "--pretty=%B"}, [this, alive](bool ok, const QString& out) {
        if (!alive || !ok) return;
        const QString msg = out.trimmed();
        act({"reset", "--soft", "HEAD~1"}, tx("Took back the last commit. Its changes are staged."), [this, msg](bool good) {
            if (good && text_->toPlainText().trimmed().isEmpty()) text_->setPlainText(msg);
            logKey_.clear();
        });
    });
}

void GitPanel::stash(bool untracked) {
    const QString msg = text_->toPlainText().trimmed();
    QStringList a{"stash", "push"};
    if (untracked) a << "-u";
    if (!msg.isEmpty()) a << "-m" << msg;
    act(a, tx("Put aside."), [this](bool) { logKey_.clear(); });
}

// ---------------------------------------------------------------- the server
void GitPanel::fetch() {
    busy(tx("Looking…"));
    act({"fetch", "--prune"}, {}, [this](bool ok) {
        busy({});
        if (ok) emit said(tx("Looked for changes."), false);
    });
}

void GitPanel::pull() {
    busy(tx("Pulling…"));
    const QPointer<GitPanel> alive(this);
    git_->run({"pull", "--no-edit"}, [this, alive](bool ok, const QString& out) {
        if (!alive) return;
        busy({});
        if (!ok && (out.contains("divergent branches") || out.contains("reconcile"))) {
            QMessageBox q(QMessageBox::Question, "Freepad", tx("Both you and the server have new commits."), QMessageBox::Cancel, this);
            QAbstractButton* m = q.addButton(tx("Merge them"), QMessageBox::AcceptRole);
            QAbstractButton* r = q.addButton(tx("Put mine on top (rebase)"), QMessageBox::AcceptRole);
            q.exec();
            if (q.clickedButton() == m) act({"pull", "--no-rebase", "--no-edit"});
            else if (q.clickedButton() == r) act({"pull", "--rebase"});
            return;
        }
        if (ok) emit said(out.contains("Already up to date") ? tx("Nothing new on the server.") : tx("Pulled."), false);
        else if (out.contains("CONFLICT")) emit said(tx("Both changed the same lines. Solve the files under “To solve”, then continue."), true);
        else emit said(out.trimmed(), true);
        logKey_.clear();
        git_->refresh();
        emit filesChanged();
    });
}

void GitPanel::push() {
    busy(tx("Pushing…"));
    const QPointer<GitPanel> alive(this);
    auto result = [this, alive](bool ok, const QString& out) {
        if (!alive) return;
        busy({});
        if (ok) emit said(tx("Pushed."), false);
        else if (out.contains("rejected") || out.contains("fetch first")) emit said(tx("The server has newer commits. Pull first."), true);
        else emit said(out.trimmed(), true);
        logKey_.clear();
        git_->refresh();
    };
    if (!git_->upstream().isEmpty() && !git_->gone()) return git_->run({"push"}, result);
    git_->run({"remote"}, [this, alive, result](bool ok, const QString& out) {
        if (!alive) return;
        QString remote = out.split('\n').value(0).trimmed();
        if (ok && remote.isEmpty()) {
            busy({});
            bool good = false;
            const QString u = QInputDialog::getText(this, tx("Server"), tx("Address of the repository on the server:"), QLineEdit::Normal, {}, &good).trimmed();
            if (!good || u.isEmpty()) return;
            return act({"remote", "add", "origin", u}, {}, [this](bool added) {
                if (added) push();
            });
        }
        git_->run({"push", "-u", remote, "HEAD"}, result);
    });
}

void GitPanel::sync() {
    if (git_->upstream().isEmpty()) return push();
    const QPointer<GitPanel> alive(this);
    busy(tx("Looking…"));
    git_->run({"fetch", "--prune"}, [this, alive](bool ok, const QString& out) {
        if (!alive) return;
        busy({});
        if (!ok) return emit said(out.trimmed(), true);
        git_->run({"rev-list", "--left-right", "--count", "HEAD...@{upstream}"}, [this, alive](bool good, const QString& n) {
            if (!alive || !good) return;
            const int mine = n.section('\t', 0, 0).trimmed().toInt(), theirs = n.section('\t', 1, 1).trimmed().toInt();
            git_->refresh();
            if (theirs) pull();
            else if (mine) push();
            else emit said(tx("Everything is the same here and on the server."), false);
        });
    });
}
