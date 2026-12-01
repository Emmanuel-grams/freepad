// What debugging looks like: the panel, the console, the buttons above the code.
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "../i18n.h"
#include "../theme.h"
#include "../widgets.h"
#include "debugger.h"
#include "panels.h"

using theme::t;

namespace {
constexpr int DIM = Qt::UserRole + 21, BADGE = Qt::UserRole + 24, MONO = Qt::UserRole + 26, REF = Qt::UserRole + 40, NAME = Qt::UserRole + 41, PATH = Qt::UserRole + 42, PARENT = Qt::UserRole + 43, LOADED = Qt::UserRole + 44, VALUE = Qt::UserRole + 45;

QTreeWidget* tree(const char* name) {
    auto* w = new QTreeWidget;
    w->setHeaderHidden(true);
    w->setRootIsDecorated(true);
    w->setIndentation(13);
    w->setFrameShape(QFrame::NoFrame);
    w->setUniformRowHeights(true);
    w->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    w->setTextElideMode(Qt::ElideRight);
    w->setContextMenuPolicy(Qt::CustomContextMenu);
    w->setAccessibleName(tx(name));
    useRichRows(w);
    return w;
}

QWidget* section(const char* title, QTreeWidget* w, const QList<QWidget*>& buttons = {}) {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* row = new QHBoxLayout;
    row->setContentsMargins(14, 4, 8, 2);
    row->addWidget(theme::label(QString::fromUtf8(title), theme::Type::Strong));
    row->addStretch(1);
    for (auto* b : buttons) row->addWidget(b);
    v->addLayout(row);
    v->addWidget(w, 1);
    return box;
}
}  // namespace

// ---------------------------------------------------------------- panel
DebugPanel::DebugPanel(Debugger* d, QWidget* parent) : QWidget(parent), dbg_(d) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* conf = theme::iconButton("settings", "Debug with a configuration…", 13);
    v->addWidget(panelHeader("Debug", {conf}));
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(10, 0, 10, 6);
    bar->setSpacing(1);
    go_ = theme::iconButton("play", theme::tip("Start, or go on", "F6"), 13);
    pause_ = theme::iconButton("pause", "Pause", 13);
    over_ = theme::iconButton("step_over", theme::tip("Step over", "F10"), 15);
    into_ = theme::iconButton("step_into", theme::tip("Step into", "Ctrl+F11"), 15);
    out_ = theme::iconButton("step_out", theme::tip("Step out", "Shift+F11"), 15);
    restart_ = theme::iconButton("refresh", "Start again", 13);
    stop_ = theme::iconButton("stop", theme::tip("Stop", "Shift+F5"), 12);
    for (auto* b : {go_, pause_, over_, into_, out_, restart_, stop_}) bar->addWidget(b);
    bar->addStretch(1);
    v->addLayout(bar);
    status_ = theme::label({}, theme::Type::Caption, "dim");
    status_->setWordWrap(true);
    status_->setContentsMargins(14, 0, 12, 6);
    v->addWidget(status_);
    vars_ = tree("Variables");
    watch_ = tree("Watched expressions");
    stackTree_ = tree("Call stack");
    breaks_ = tree("Breakpoints");
    stackTree_->setRootIsDecorated(false);
    breaks_->setRootIsDecorated(false);
    auto* add = theme::iconButton("add", "Watch an expression", 11);
    auto* none = theme::iconButton("delete", "Remove all breakpoints", 12);
    split_ = new QSplitter(Qt::Vertical);
    split_->setChildrenCollapsible(false);
    split_->addWidget(section("Variables", vars_));
    split_->addWidget(section("Watch", watch_, {add}));
    split_->addWidget(section("Call stack", stackTree_));
    split_->addWidget(section("Breakpoints", breaks_, {none}));
    split_->setSizes({240, 110, 130, 130});
    v->addWidget(split_, 1);

    connect(conf, &QToolButton::clicked, this, &DebugPanel::configWanted);
    connect(go_, &QToolButton::clicked, this, [this] {
        if (dbg_->state() == Debugger::Stopped) dbg_->resume();
        else if (!dbg_->active()) emit startWanted();
    });
    connect(pause_, &QToolButton::clicked, dbg_, &Debugger::pause);
    connect(over_, &QToolButton::clicked, dbg_, [this] { dbg_->step("next"); });
    connect(into_, &QToolButton::clicked, dbg_, [this] { dbg_->step("stepIn"); });
    connect(out_, &QToolButton::clicked, dbg_, [this] { dbg_->step("stepOut"); });
    connect(restart_, &QToolButton::clicked, dbg_, &Debugger::restart);
    connect(stop_, &QToolButton::clicked, dbg_, &Debugger::stop);
    connect(none, &QToolButton::clicked, dbg_, &Debugger::removeAll);
    connect(add, &QToolButton::clicked, this, [this] {
        bool ok = false;
        const QString e = QInputDialog::getText(this, tx("Watch"), tx("Expression:"), QLineEdit::Normal, {}, &ok).trimmed();
        if (ok && !e.isEmpty()) addWatch(e);
    });
    connect(vars_, &QTreeWidget::itemExpanded, this, &DebugPanel::expand);
    connect(watch_, &QTreeWidget::itemExpanded, this, &DebugPanel::expand);
    for (auto* w : {vars_, watch_})
        connect(w, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* it) { open_.remove(it->data(0, PATH).toString()); });
    connect(vars_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it) {
        const int parent = it->data(0, PARENT).toInt();
        if (!parent || it->data(0, REF).toInt() || !dbg_->client() || !dbg_->client()->can("supportsSetVariable")) return;
        bool ok = false;
        const QString name = it->data(0, NAME).toString();
        const QString now = QInputDialog::getText(this, tx("Change a value"), name + " =", QLineEdit::Normal, it->data(0, VALUE).toString(), &ok);
        if (!ok) return;
        dbg_->setVariable(parent, name, now, [this](bool good, const QString& s) {
            if (good) {
                refreshVars();
                refreshWatches();
            } else {
                status_->setText(s);
            }
        });
    });
    connect(vars_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QTreeWidgetItem* it = vars_->itemAt(at);
        if (!it) return;
        const QString name = it->data(0, NAME).toString(), value = it->data(0, VALUE).toString();
        QMenu m(this);
        m.addAction("Watch", this, [this, name] { addWatch(name); });
        m.addAction("Copy the value", this, [value] { QGuiApplication::clipboard()->setText(value); });
        m.exec(vars_->viewport()->mapToGlobal(at));
    });
    connect(watch_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QTreeWidgetItem* it = watch_->itemAt(at);
        if (!it || it->parent()) return;
        const int i = watch_->indexOfTopLevelItem(it);
        QMenu m(this);
        m.addAction("Change…", this, [this, i] {
            bool ok = false;
            const QString e = QInputDialog::getText(this, tx("Watch"), tx("Expression:"), QLineEdit::Normal, watches_.value(i), &ok).trimmed();
            if (!ok || e.isEmpty()) return;
            watches_[i] = e;
            refreshWatches();
        });
        m.addAction("Remove", this, [this, i] {
            watches_.removeAt(i);
            refreshWatches();
        });
        m.exec(watch_->viewport()->mapToGlobal(at));
    });
    connect(watch_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it) { it->setExpanded(!it->isExpanded()); });
    connect(stackTree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it) {
        if (it->data(0, REF).isValid()) dbg_->pickThread(it->data(0, REF).toInt());
        else dbg_->pickFrame(it->data(0, Qt::UserRole).toInt());
    });
    connect(breaks_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it) {
        if (!it->data(0, PATH).toString().isEmpty()) emit openLocation(it->data(0, PATH).toString(), it->data(0, Qt::UserRole).toInt());
    });
    connect(breaks_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it) {
        const bool on = it->checkState(0) == Qt::Checked;
        const QString path = it->data(0, PATH).toString(), ex = it->data(0, NAME).toString();
        if (!ex.isEmpty()) return dbg_->setException(ex, on);
        for (Breakpoint b : dbg_->breakpointsOf(path))
            if (b.line == it->data(0, Qt::UserRole).toInt() && b.on != on) {
                b.on = on;
                QMetaObject::invokeMethod(dbg_, [this, path, b] { dbg_->change(path, b); }, Qt::QueuedConnection);
            }
    });
    connect(breaks_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QTreeWidgetItem* it = breaks_->itemAt(at);
        if (!it || it->data(0, PATH).toString().isEmpty()) return;
        const QString path = it->data(0, PATH).toString();
        const int line = it->data(0, Qt::UserRole).toInt();
        QMenu m(this);
        m.addAction("Condition…", this, [this, path, line] { emit breakpointEditWanted(path, line); });
        m.addAction("Remove", this, [this, path, line] { dbg_->remove(path, line); });
        m.exec(breaks_->viewport()->mapToGlobal(at));
    });
    connect(dbg_, &Debugger::stateChanged, this, &DebugPanel::refreshState);
    connect(dbg_, &Debugger::framesChanged, this, &DebugPanel::refreshFrames);
    connect(dbg_, &Debugger::breakpointsChanged, this, &DebugPanel::refreshBreaks);
    refreshState();
    refreshBreaks();
}

void DebugPanel::refreshState() {
    const auto s = dbg_->state();
    const bool stopped = s == Debugger::Stopped;
    go_->setEnabled(!dbg_->active() || stopped);
    pause_->setEnabled(s == Debugger::Running);
    for (auto* b : {over_, into_, out_}) b->setEnabled(stopped);
    restart_->setEnabled(dbg_->active());
    stop_->setEnabled(dbg_->active());
    QString text = s == Debugger::Idle ? tx("Click left of a line number to set a breakpoint, then start.") : s == Debugger::Starting ? tx("Starting…") : s == Debugger::Running ? tx("Running") : tx("Paused");
    if (stopped && !dbg_->reason().isEmpty()) text = dbg_->reason();
    status_->setText(text);
    if (!stopped) {
        vars_->clear();
        stackTree_->clear();
        refreshWatches();
    }
}

void DebugPanel::refreshFrames() {
    stackTree_->clear();
    if (dbg_->state() == Debugger::Stopped) {
        const bool many = dbg_->threads().size() > 1;
        auto frames = [&] {
            for (int i = 0; i < dbg_->frames().size(); ++i) {
                const auto& f = dbg_->frames()[i];
                auto* it = new QTreeWidgetItem(stackTree_);
                it->setText(0, f.name);
                it->setData(0, DIM, f.path.isEmpty() ? QString() : QFileInfo(f.path).fileName() + QString(":%1").arg(f.line + 1));
                it->setData(0, Qt::UserRole, i);
                if (f.path.isEmpty() || !QFileInfo::exists(f.path)) it->setForeground(0, t().text3);
                if (i == dbg_->frameIndex()) stackTree_->setCurrentItem(it);
            }
        };
        if (!many) frames();
        else
            for (auto& x : dbg_->threads()) {
                auto* h = new QTreeWidgetItem(stackTree_);
                h->setText(0, x.name.isEmpty() ? tx("Thread %1").arg(x.id) : x.name);
                h->setData(0, REF, x.id);
                h->setForeground(0, t().text2);
                if (x.id == dbg_->thread()) frames();
            }
    }
    refreshVars();
    refreshWatches();
}

QTreeWidgetItem* DebugPanel::row(QTreeWidgetItem* parent, QTreeWidget* w, const QString& name, const QString& value, int ref, const QString& type) {
    auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(w);
    it->setText(0, name);
    it->setData(0, DIM, QString(value).replace('\n', ' ').left(300));
    it->setData(0, MONO, true);
    it->setData(0, REF, ref);
    it->setData(0, NAME, name);
    it->setData(0, VALUE, value);
    it->setToolTip(0, (type.isEmpty() ? QString() : type + "\n") + value.left(2000));
    const QString path = (parent ? parent->data(0, PATH).toString() + "/" : QString()) + name;
    it->setData(0, PATH, path);
    if (ref) {
        it->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        if (open_.contains(path)) it->setExpanded(true);
    }
    return it;
}

void DebugPanel::expand(QTreeWidgetItem* it) {
    open_ << it->data(0, PATH).toString();
    if (it->data(0, LOADED).toBool()) return;
    it->setData(0, LOADED, true);
    const int ref = it->data(0, REF).toInt(), round = round_;
    dbg_->variables(ref, [this, it, ref, round](const QJsonArray& a) {
        if (round != round_) return;  // the tree is a new one
        for (int i = 0; i < a.size() && i < 500; ++i) {
            const QJsonObject o = a[i].toObject();
            auto* c = row(it, nullptr, o["name"].toString(), o["value"].toString(), o["variablesReference"].toInt(), o["type"].toString());
            c->setData(0, PARENT, ref);
        }
    });
}

void DebugPanel::refreshVars() {
    const int scroll = vars_->verticalScrollBar()->value(), round = ++round_;
    vars_->clear();
    if (dbg_->state() != Debugger::Stopped) return;
    dbg_->scopes([this, scroll, round](const QJsonArray& scopes) {
        if (round != round_) return;
        for (int i = 0; i < scopes.size(); ++i) {
            const QJsonObject o = scopes[i].toObject();
            auto* it = new QTreeWidgetItem(vars_);
            it->setText(0, o["name"].toString());
            it->setForeground(0, t().text2);
            it->setData(0, REF, o["variablesReference"].toInt());
            it->setData(0, PATH, o["name"].toString());
            it->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
            if ((i == 0 || open_.contains(o["name"].toString())) && !o["expensive"].toBool()) it->setExpanded(true);
        }
        QTimer::singleShot(30, vars_, [this, scroll] { vars_->verticalScrollBar()->setValue(scroll); });
    });
}

void DebugPanel::addWatch(const QString& e) {
    if (!watches_.contains(e)) watches_ << e;
    refreshWatches();
}

void DebugPanel::refreshWatches() {
    watch_->clear();
    for (int i = 0; i < watches_.size(); ++i) {
        const QString e = watches_[i];
        auto* it = row(nullptr, watch_, e, dbg_->state() == Debugger::Stopped ? "…" : "", 0, {});
        if (dbg_->state() != Debugger::Stopped) continue;
        const int round = round_;
        dbg_->evaluate(e, "watch", [this, i, e, round, it](bool ok, const QString& value, int ref, const QString& type) {
            if (round != round_ || watch_->topLevelItem(i) != it) return;
            it->setData(0, DIM, value.left(300));
            it->setData(0, VALUE, value);
            it->setData(0, REF, ref);
            it->setToolTip(0, type + "\n" + value);
            it->setForeground(0, ok ? t().text : t().text3);
            if (ref) it->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        });
    }
}

void DebugPanel::refreshBreaks() {
    const QSignalBlocker b(breaks_);
    breaks_->clear();
    for (auto it = dbg_->breakpoints().begin(); it != dbg_->breakpoints().end(); ++it)
        for (auto& x : it.value()) {
            auto* r = new QTreeWidgetItem(breaks_);
            r->setText(0, QFileInfo(it.key()).fileName() + QString(":%1").arg(x.line + 1));
            r->setCheckState(0, x.on ? Qt::Checked : Qt::Unchecked);
            r->setData(0, DIM, !x.condition.isEmpty() ? tx("if %1").arg(x.condition) : x.log);
            r->setData(0, PATH, it.key());
            r->setData(0, Qt::UserRole, x.line);
            if (dbg_->active() && !x.verified) r->setForeground(0, t().text3);
        }
    for (const auto& v : dbg_->exceptionKinds()) {
        const QJsonObject o = v.toObject();
        auto* r = new QTreeWidgetItem(breaks_);
        r->setText(0, o["label"].toString());
        r->setData(0, NAME, o["filter"].toString());
        r->setCheckState(0, dbg_->exceptions().contains(o["filter"].toString()) ? Qt::Checked : Qt::Unchecked);
        r->setToolTip(0, o["description"].toString());
    }
}

// ---------------------------------------------------------------- console
DebugConsole::DebugConsole(Debugger* d, QWidget* parent) : QWidget(parent), dbg_(d) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    out_ = new QPlainTextEdit;
    out_->setReadOnly(true);
    out_->setFrameShape(QFrame::NoFrame);
    out_->setMaximumBlockCount(20000);
    QFont mono(theme::monoFamily());
    mono.setPixelSize(12);
    out_->setFont(mono);
    out_->setAccessibleName(tx("Debug output"));
    v->addWidget(out_, 1);
    field_ = new QLineEdit;
    field_->setFont(mono);
    field_->setPlaceholderText(tx("Evaluate an expression"));
    field_->setAccessibleName(tx("Evaluate an expression"));
    auto* row = new QHBoxLayout;
    row->setContentsMargins(8, 4, 8, 8);
    row->addWidget(field_);
    v->addLayout(row);
    setFocusProxy(field_);
    field_->installEventFilter(this);
    connect(field_, &QLineEdit::returnPressed, this, [this] {
        const QString e = field_->text().trimmed();
        if (e.isEmpty()) return;
        field_->clear();
        history_.removeAll(e);
        history_ << e;
        at_ = int(history_.size());
        add("> " + e + "\n", "input");
        if (!dbg_->active()) return add(tx("Nothing is being debugged.") + "\n", "info");
        dbg_->evaluate(e, "repl", [this](bool ok, const QString& s, int, const QString&) {
            if (!s.isEmpty()) add(s + "\n", ok ? "result" : "stderr");
        });
    });
    connect(dbg_, &Debugger::output, this, &DebugConsole::add);
}

bool DebugConsole::eventFilter(QObject* o, QEvent* e) {
    if (o == field_ && e->type() == QEvent::KeyPress && !history_.isEmpty()) {
        const int k = static_cast<QKeyEvent*>(e)->key();
        if (k == Qt::Key_Up || k == Qt::Key_Down) {
            at_ = qBound(0, at_ + (k == Qt::Key_Up ? -1 : 1), int(history_.size()));
            field_->setText(history_.value(at_));
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

void DebugConsole::add(const QString& text, const QString& category) {
    QTextCursor c(out_->document());
    c.movePosition(QTextCursor::End);
    QTextCharFormat f;
    f.setForeground(category == "stderr" || category == "important" ? t().bad : category == "info" || category == "adapter" || category == "console" ? t().text3 : category == "input" ? t().accentText : t().text);
    const bool end = out_->verticalScrollBar()->value() >= out_->verticalScrollBar()->maximum() - 4;
    c.insertText(QString(text).remove('\r'), f);
    if (end) out_->verticalScrollBar()->setValue(out_->verticalScrollBar()->maximum());
}

void DebugConsole::clear() { out_->clear(); }
QString DebugConsole::text() const { return out_->toPlainText(); }

// ---------------------------------------------------------------- bar
DebugBar::DebugBar(Debugger* d, QWidget* parent) : QWidget(parent), dbg_(d) {
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(16, 4, 6, 4);
    h->setSpacing(1);
    setAccessibleName(tx("Debug"));
    go_ = theme::iconButton("play", theme::tip("Go on", "F6"), 14);
    over_ = theme::iconButton("step_over", theme::tip("Step over", "F10"), 16);
    into_ = theme::iconButton("step_into", theme::tip("Step into", "Ctrl+F11"), 16);
    out_ = theme::iconButton("step_out", theme::tip("Step out", "Shift+F11"), 16);
    restart_ = theme::iconButton("refresh", "Start again", 14);
    stop_ = theme::iconButton("stop", theme::tip("Stop", "Shift+F5"), 13);
    for (auto* b : {go_, over_, into_, out_, restart_, stop_}) h->addWidget(b);
    connect(go_, &QToolButton::clicked, this, [this] {
        if (dbg_->state() == Debugger::Stopped) dbg_->resume();
        else dbg_->pause();
    });
    connect(over_, &QToolButton::clicked, this, [this] { dbg_->step("next"); });
    connect(into_, &QToolButton::clicked, this, [this] { dbg_->step("stepIn"); });
    connect(out_, &QToolButton::clicked, this, [this] { dbg_->step("stepOut"); });
    connect(restart_, &QToolButton::clicked, dbg_, &Debugger::restart);
    connect(stop_, &QToolButton::clicked, dbg_, &Debugger::stop);
    connect(dbg_, &Debugger::stateChanged, this, &DebugBar::refresh);
    setCursor(Qt::SizeAllCursor);
    for (auto* b : {go_, over_, into_, out_, restart_, stop_}) b->setCursor(Qt::ArrowCursor);
    refresh();
}

void DebugBar::refresh() {
    setVisible(dbg_->active());
    const bool stopped = dbg_->state() == Debugger::Stopped;
    theme::setButtonIcon(go_, stopped ? "play" : "pause");
    go_->setToolTip(stopped ? theme::tip("Go on", "F6") : tx("Pause"));
    go_->setEnabled(stopped || dbg_->state() == Debugger::Running);
    for (auto* b : {over_, into_, out_}) b->setEnabled(stopped);
    place();
}

void DebugBar::place() {
    if (!isVisible()) return;
    adjustSize();
    if (!moved_) move((parentWidget()->width() - width()) / 2, 52);
    else move(qBound(0, x(), qMax(0, parentWidget()->width() - width())), qBound(0, y(), qMax(0, parentWidget()->height() - height())));
    raise();
}

void DebugBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(t().border, 1));
    p.setBrush(t().raised);
    p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 9, 9);
    p.setPen(Qt::NoPen);
    p.setBrush(t().text3);
    for (int i = 0; i < 3; ++i) p.drawEllipse(QPointF(9, height() / 2.0 - 5 + i * 5), 1.3, 1.3);
}

void DebugBar::mousePressEvent(QMouseEvent* e) { grab_ = e->position().toPoint(); }

void DebugBar::mouseMoveEvent(QMouseEvent* e) {
    if (!(e->buttons() & Qt::LeftButton)) return;
    moved_ = true;
    move(mapToParent(e->position().toPoint() - grab_));
    place();
}
