#include "mainwindow.h"

#include "motionfx.h"

#include <QtGui/qpa/qplatformwindow_p.h>

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QRegularExpression>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QPropertyAnimation>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabBar>
#include <QTextBlock>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWindow>

#include "access.h"
#include "aipanel.h"
#include "updates.h"
#include "appcore.h"
#include "speech.h"
#include "board/boardmath.h"
#include "board/boardpage.h"
#include "board/layerspanel.h"
#include "comparepage.h"
#include "diff.h"
#include "docking.h"
#include "findbar.h"
#include "history.h"
#include "i18n.h"
#include "ide/debugger.h"
#include "ide/editor.h"
#include "ide/panels.h"
#include "ide/tasks.h"
#include "ide/testpanel.h"
#include "ide/syntax.h"
#include "ide/terminal.h"
#include "ide/tools.h"
#include "math/mathcard.h"
#include "math/notemath.h"
#include "math/screenbox.h"
#include "notes.h"
#include "passworddialog.h"
#include "pdf/pdfpage.h"
#include "popups.h"
#include "reminders.h"
#include "settingsdialog.h"
#include "spell.h"
#include "ide/snippets.h"
#include "notextras.h"
#include "screendraw.h"
#include "startpage.h"
#include "stickynote.h"
#include "textio.h"
#include "textpage.h"
#include "theme.h"
#include "version.h"
#include "widgets.h"
#include "winapi.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <windowsx.h>

using theme::t;

namespace {
QString suffixed(const QString& file, const QString& suffix) { return QFileInfo(file).suffix().isEmpty() ? file + "." + suffix : file; }

// a dot for unsaved changes, a cross to close
void setCloseLook(QToolButton* x, bool dot) {
    x->setProperty("dot", dot);
    x->update();
}

class CloseButton : public QToolButton {
public:
    CloseButton() {
        setObjectName("tabClose");
        setFixedSize(20, 20);
        setFocusPolicy(Qt::NoFocus);
        setToolTip(theme::tip("Close", "Ctrl+W"));
    }

protected:
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
    void paintEvent(QPaintEvent* e) override {
        QToolButton::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (property("dot").toBool() && !underMouse()) {
            p.setPen(Qt::NoPen);
            p.setBrush(t().accent);
            p.drawEllipse(QPointF(width() / 2.0, height() / 2.0), 3.6, 3.6);
        } else {
            theme::paintIcon(&p, QRectF(width() / 2.0 - 4.5, height() / 2.0 - 4.5, 9, 9), "close", underMouse() ? t().text : t().text3);
        }
    }
};

// white on red, in the light themes too
class WindowClose : public QToolButton {
public:
    WindowClose() {
        setToolTip("Close");
        setAccessibleName("Close");
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
    void paintEvent(QPaintEvent* e) override {
        QToolButton::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        theme::paintIcon(&p, QRectF(width() / 2.0 - 5, height() / 2.0 - 5, 10, 10), "x", underMouse() ? QColor(Qt::white) : t().text2);
    }
};

bool sealedBoard(const QString& path) {
    QByteArray data;
    return textio::readFile(path, &data, nullptr) && crypto::isSealed(data) && crypto::kindOf(data) == "board";
}

bool isImage(const QString& path) {
    static const QStringList ext = {"png", "jpg", "jpeg", "bmp", "gif", "webp", "ico", "tif", "tiff"};
    return ext.contains(QFileInfo(path).suffix().toLower());
}

}  // namespace

QString MainWindow::dataDir() { return AppCore::dataDir(); }

MainWindow::MainWindow(const QStringList& files, bool extra) : extra_(extra) {
    qs_ = AppCore::get()->settings();
    AppCore::get()->add(this);
    connect(AppCore::get(), &AppCore::keysChanged, this, &MainWindow::applyKeys);
    tools::setSettings(qs_);
    setWindowTitle("Freepad");
    setAcceptDrops(true);
    setMinimumSize(260, 200);
    resize(1120, 740);
    theme::set(qs_->value("theme", "dark").toString(), qs_->value("accent", "orange").toString());
    dock_ = new CornerDock(this);
    fadeAnim_ = new QPropertyAnimation(this, "windowOpacity", this);
    fadeAnim_->setEasingCurve(QEasingCurve::OutCubic);
    git_ = new Git(this);

    buildTop();
    loadSettings();
    buildMenus();
    statusBar()->setSizeGripEnabled(false);
    statusBar()->setFixedHeight(theme::H_STATUS);
    stBranch_ = new QToolButton;
    stProblems_ = new QToolButton;
    for (auto* b : {stBranch_, stProblems_}) {
        b->setObjectName("statusButton");
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setIconSize(QSize(13, 13));
        statusBar()->addWidget(b);
        b->hide();
    }
    stMacro_ = new QToolButton;
    stMacro_->setObjectName("statusButton");
    stMacro_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    stMacro_->setIcon(theme::icon("record", theme::Tint::Bad));
    stMacro_->setIconSize(QSize(13, 13));
    stMacro_->setText(" " + tx("Recording a macro"));
    stMacro_->setFocusPolicy(Qt::NoFocus);
    statusBar()->addWidget(stMacro_);
    stMacro_->hide();
    connect(stMacro_, &QToolButton::clicked, this, &MainWindow::stopMacro);
    stBranch_->setIcon(theme::icon("branch", theme::Tint::Dim));
    stBranch_->setToolTip("Source control");
    stProblems_->setToolTip("Problems");
    connect(stBranch_, &QToolButton::clicked, this, [this] { showSide("git"); });
    connect(stProblems_, &QToolButton::clicked, this, [this] {
        bottomShown_ = true;
        bottom_->showProblems();
        refreshIde();
    });
    toast_ = new Toast(centralWidget());
    drop_ = new motion::DropCover(centralWidget());

    dock_->contentSize = [this] {
        Page* p = currentPage();
        const QSize s = p ? p->contentSize() : size();
        int h = title_->height();
        if (bar_->isVisible()) h += bar_->height();
        if (statusBar()->isVisible()) h += statusBar()->height();
        return s + QSize(2, h + 2);
    };
    connect(dock_, &CornerDock::changed, this, &MainWindow::refreshWindowButtons);
    fitTimer_.setInterval(400);
    connect(&fitTimer_, &QTimer::timeout, this, [this] {  // "fit to contents" follows the contents
        Page* p = currentPage();
        if (!p || p->revision == fitRevision_) return;
        fitRevision_ = p->revision;
        dock_->refit();
    });
    topTimer_.setInterval(600);
    connect(&topTimer_, &QTimer::timeout, this, &MainWindow::keepOnTop);
    sessionTimer_.setInterval(8000);
    connect(&sessionTimer_, &QTimer::timeout, this, [this] {
        for (auto* p : std::as_const(pages_))
            if (p->revision != p->savedRevision) {
                saveSession();
                return;
            }
    });
    previewTimer_.setSingleShot(true);
    previewTimer_.setInterval(1200);
    connect(&previewTimer_, &QTimer::timeout, this, [this] { applyOpacity(); });
    connect(git_, &Git::changed, this, [this] {
        stBranch_->setText(" " + git_->branch() + (git_->behind() ? QString("  ↓%1").arg(git_->behind()) : QString()) + (git_->ahead() ? QString("  ↑%1").arg(git_->ahead()) : QString()));
        refreshIde();
        if (auto* p = textPage()) updateGutterChanges(p);
    });
    connect(theme::notifier(), &theme::Notifier::changed, this, [this] {
        for (auto* p : std::as_const(pages_)) refreshTab(p);
        refreshWindowButtons();
        update();
    });

    if (!extra_) {
        if (startWith_ == "tabs") restoreSession(true);
        else if (files.contains("--restore")) restoreSession(false);
        else {
            AppCore::get()->loadWaiting(readSession());
            bringPinned();
        }
        AppCore::get()->restoreStickies(readSession()["stickies"].toArray());
    }
    openFiles(files);
    bool only = true;  // pinned ones
    for (auto* p : std::as_const(pages_)) only = only && p->pinned;
    if (only && !extra_ && (pages_.isEmpty() || (startWith_ != "tabs" && !files.contains("--restore")))) {
        if (startWith_ == "note") newNote();
        else showStart();
    }
    if (!extra_ && files.contains("--updated")) {  // opened again by the installer, after Freepad updated itself
        QTimer::singleShot(500, this, [this] { notify(tx("Freepad is updated to %1.").arg(FREEPAD_VERSION), "check"); });
        QTimer::singleShot(60000, qApp, &Updates::tidy);  // the installer is long done by then
    }
    sessionTimer_.start();
    autosaveTimer_.setInterval(1000);
    connect(&autosaveTimer_, &QTimer::timeout, this, [this] { autosaveNow(false); });
    setAutosave(autosave_);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        // the side one works in is the one the tabs and menus are about
        if (!now || right_.isEmpty()) return;
        for (auto* p : std::as_const(pages_))
            if (p->isAncestorOf(now) && p != currentPage()) tabs_->setCurrentIndex(indexOf(p));
    });
    lastUse_ = QDateTime::currentDateTime();
    lockTimer_.setInterval(20000);
    connect(&lockTimer_, &QTimer::timeout, this, [this] {
        const int minutes = qs_->value("lockAfter", 10).toInt();
        if (minutes <= 0 || lastUse_.secsTo(QDateTime::currentDateTime()) < minutes * 60) return;
        bool any = false;
        for (auto* p : std::as_const(pages_)) any = any || (p->isProtected() && !p->isLocked());
        if (any) lockPages();
    });
    lockTimer_.start();
    qApp->installEventFilter(this);
    refreshWindowButtons();
    pageChanged();
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
    disconnect(qApp, nullptr, this, nullptr);
    QVector<Page*> all = pages_;
    pages_.clear();
    // second views go before what they show
    std::stable_sort(all.begin(), all.end(), [](Page* a, Page* b) { return (a->twinOf() != nullptr) > (b->twinOf() != nullptr); });
    qDeleteAll(all);
    if (!AppCore::exists()) return;
    AppCore::get()->remove(this);
    if (AppCore::get()->windows().isEmpty()) {
        tools::setSettings(nullptr);
        lsp::shutdown();
        AppCore::drop();
    }
}

// ---------------------------------------------------------------- building
void MainWindow::buildTop() {
    auto* central = new QWidget;
    auto* v = new QVBoxLayout(central);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    topPad_ = new QWidget;  // a maximised window reaches a little beyond the screen
    topPad_->setObjectName("titleBar");
    topPad_->setAttribute(Qt::WA_StyledBackground);
    topPad_->setFixedHeight(0);
    v->addWidget(topPad_);
    title_ = new QWidget;
    title_->setObjectName("titleBar");
    title_->setAttribute(Qt::WA_StyledBackground);
    title_->setFixedHeight(theme::H_TITLE);
    auto* h = new QHBoxLayout(title_);
    h->setContentsMargins(8, 0, 0, 0);
    h->setSpacing(2);
    menuBtn_ = theme::iconButton("menu", "Menu", 15);
    menuBtn_->setFixedSize(34, 30);
    menuBtn_->setPopupMode(QToolButton::InstantPopup);
    h->addWidget(menuBtn_);
    tabs_ = new QTabBar;
    tabs_->setObjectName("tabs");
    tabs_->setDrawBase(false);
    tabs_->setExpanding(false);
    tabs_->setMovable(true);
    tabs_->setElideMode(Qt::ElideRight);
    tabs_->setUsesScrollButtons(true);
    tabs_->setFocusPolicy(Qt::NoFocus);
    tabs_->setIconSize(QSize(16, 16));
    tabs_->setContextMenuPolicy(Qt::CustomContextMenu);
    tabs_->installEventFilter(this);
    tabs_->setFixedHeight(theme::H_TITLE);
    pill_ = new motion::TabPill(tabs_);
    h->addWidget(tabs_);
    plus_ = theme::iconButton("add", theme::tip("New tab", "Ctrl+N"), 12);
    plus_->setFixedSize(30, 30);
    plus_->setPopupMode(QToolButton::InstantPopup);
    auto* pm = new QMenu(plus_);
    pm->addAction(theme::icon("note"), "Note", this, [this] { newNote(); });
    pm->addAction(theme::icon("code"), "Code file", this, [this] { newCode(); });
    pm->addAction(theme::icon("board"), "Whiteboard", this, [this] { newBoard(); });
    plus_->setMenu(pm);
    h->addWidget(plus_);
    h->addStretch(1);
    findBtn_ = theme::iconButton("search", theme::tip("Find anything", "Ctrl+Shift+P"), 14);
    opacityBtn_ = theme::iconButton("opacity", "Window opacity", 15);
    pin_ = theme::iconButton("pin", theme::tip("Always on top", "Ctrl+Alt+T"), 15, true);
    cornerBtn_ = theme::iconButton("corner", "Fit to a corner", 16, true);
    for (auto* b : {findBtn_, opacityBtn_, pin_, cornerBtn_}) {
        b->setFixedSize(32, 30);
        h->addWidget(b);
    }
    h->addSpacing(8);
    min_ = theme::iconButton("min", "Minimize", 10);
    max_ = theme::iconButton("max", {}, 10);  // Windows shows its snap layouts instead of a tooltip
    max_->setAccessibleName(tx("Maximize"));
    close_ = new WindowClose;
    close_->setAccessibleName(tx("Close"));
    for (auto* b : {min_, max_, close_}) {
        b->setObjectName(b == close_ ? "captionClose" : "caption");
        b->setFixedSize(46, theme::H_TITLE);
        h->addWidget(b);
    }
    connect(min_, &QToolButton::clicked, this, &QWidget::showMinimized);
    connect(max_, &QToolButton::clicked, this, [this] { isMaximized() ? showNormal() : showMaximized(); });
    connect(close_, &QToolButton::clicked, this, &QWidget::close);
    v->addWidget(title_);
    bar_ = new QMenuBar;
    bar_->setNativeMenuBar(false);
    v->addWidget(bar_);

    stack_ = new QStackedWidget;
    stack_->setMinimumSize(0, 0);
    stackR_ = new QStackedWidget;
    stackR_->setMinimumSize(0, 0);
    panes_ = new QSplitter(Qt::Horizontal);
    auto pane = [this](QStackedWidget* s) {
        auto* f = new QFrame;
        f->setObjectName("pane");
        auto* l = new QVBoxLayout(f);
        l->setContentsMargins(0, 0, 0, 0);
        l->addWidget(s);
        panes_->addWidget(f);
        return f;
    };
    paneL_ = pane(stack_);
    paneR_ = pane(stackR_);
    paneR_->hide();
    panes_->setChildrenCollapsible(false);
    buildIde();
    v->addWidget(hsplit_->parentWidget(), 1);
    setCentralWidget(central);
    opacityBtn_->installEventFilter(this);

    connect(tabs_, &QTabBar::currentChanged, this, &MainWindow::pageChanged);
    connect(tabs_, &QTabBar::tabMoved, this, [this](int from, int to) {
        pages_.move(from, to);
        QTimer::singleShot(0, this, [this] {  // the pinned ones stay first
            if (QGuiApplication::mouseButtons() & Qt::LeftButton) return;
            for (int i = 1; i < pages_.size(); ++i)
                if (pages_[i]->pinned && !pages_[i - 1]->pinned) {
                    int to = 0;
                    while (to < i && pages_[to]->pinned) ++to;
                    tabs_->moveTab(i, to);
                    return;
                }
        });
    });
    connect(tabs_, &QTabBar::customContextMenuRequested, this, [this](QPoint at) {
        const int i = tabs_->tabAt(at);
        if (i < 0) return;
        Page* p = pages_[i];
        QMenu m(this);
        if (p->kind() != Page::Start) m.addAction(theme::icon(p->pinned ? "pinned" : "pin"), tx(p->pinned ? "Unpin" : "Pin"), this, [this, p] { setPinned(p, !p->pinned); });
        if (p->kind() != Page::Start) m.addAction("Save", this, [this, p] { savePage(p); });
        m.addAction("Close", this, [this, p] { closePage(p); });
        if (p->kind() != Page::Start) {
            m.addAction(onRight(p) ? "Move to the left side" : "Move to the right side", this, [this, p] { moveToOtherSide(p); });
            m.addAction("Move to a new window", this, [this, p] { moveToNewWindow(p); });
        }
        m.addAction("Close others", this, [this, p] {
            const auto all = pages_;
            for (auto* q : all)
                if (q != p && !q->pinned && !closePage(q)) return;
        });
        if (!p->path().isEmpty()) {
            m.addSeparator();
            m.addAction("Show in Explorer", this, [p] { QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(p->path())}); });
            m.addAction("Copy path", this, [p] { QApplication::clipboard()->setText(QDir::toNativeSeparators(p->path())); });
        }
        m.exec(tabs_->mapToGlobal(at));
    });
    connect(findBtn_, &QToolButton::clicked, this, [this] { openPalette(textPage() && textPage()->isCode() ? QString() : QString(">")); });
    connect(opacityBtn_, &QToolButton::clicked, this, [this] {
        if (!opacityPopup_) {
            opacityPopup_ = new OpacityPopup(this);
            connect(opacityPopup_, &OpacityPopup::opacityChanged, this, &MainWindow::setOpacityPercent);
            connect(opacityPopup_, &OpacityPopup::fadeChanged, this, &MainWindow::setFade);
            connect(opacityPopup_, &OpacityPopup::throughChanged, this, [this](bool on) {
                opacityPopup_->close();
                setClickThrough(on);
            });
        }
        opacityPopup_->setState(opacity_, fade_);
        opacityPopup_->setThrough(through_, AppCore::get()->hotkeyText("through"));
        opacityPopup_->openBelow(opacityBtn_);
    });
    connect(pin_, &QToolButton::clicked, this, &MainWindow::setOnTop);
    connect(cornerBtn_, &QToolButton::clicked, this, [this] {
        cornerBtn_->setChecked(dock_->corner() != Corner::None);
        if (!cornerPopup_) cornerPopup_ = new CornerPopup(dock_, this);
        cornerPopup_->refresh();
        cornerPopup_->openBelow(cornerBtn_);
    });
}

void MainWindow::buildIde() {
    auto* box = box_ = new QWidget;
    auto* h = new QHBoxLayout(box);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    rail_ = new QWidget;
    rail_->setObjectName("rail");
    rail_->setAttribute(Qt::WA_StyledBackground);
    rail_->setFixedWidth(48);
    auto* r = new QVBoxLayout(rail_);
    r->setContentsMargins(5, 6, 6, 8);
    r->setSpacing(4);
    auto button = [&](const QString& id, const QString& icon, const QString& tip) {
        auto* b = theme::iconButton(icon, tip, 18, true);
        b->setFixedSize(36, 36);
        connect(b, &QToolButton::clicked, this, [this, id] { showSide(sideShown_ && sideWhich_ == id ? QString() : id); });
        railButtons_[id] = b;
        r->addWidget(b);
    };
    button("files", "files", theme::tip("Files", "Ctrl+Shift+X"));
    button("search", "search", theme::tip("Search all files", "Ctrl+Shift+F"));
    button("outline", "symbols", theme::tip("Outline", "Ctrl+Shift+O"));
    button("git", "branch", theme::tip("Source control", "Ctrl+Shift+G"));
    button("debug", "bug", theme::tip("Debug", "Ctrl+F6"));
    button("tests", "beaker", theme::tip("Tests", "Ctrl+Shift+Y"));
    button("notes", "note", theme::tip("All notes", "Ctrl+Alt+F"));
    button("ai", "spark", theme::tip("Assistant", "Ctrl+Alt+Y"));
    railButtons_["ai"]->setVisible(ai::opt().on);
    r->addStretch(1);
    auto* term = theme::iconButton("terminal", theme::tip("Terminal", "Ctrl+`"), 17);
    term->setFixedSize(36, 36);
    connect(term, &QToolButton::clicked, this, &MainWindow::toggleBottom);
    r->addWidget(term);
    auto* set = theme::iconButton("settings", theme::tip("Settings", "Ctrl+,"), 17);
    set->setFixedSize(36, 36);
    // not from within the press: a screen reader that presses it would have to wait until the settings are closed
    connect(set, &QToolButton::clicked, this, [this] { openSettings(); }, Qt::QueuedConnection);
    r->addWidget(set);
    h->addWidget(rail_);
    railMark_ = new motion::SlideMark(rail_, Qt::Vertical);

    hsplit_ = new QSplitter(Qt::Horizontal);
    side_ = new QWidget;
    side_->setObjectName("sidebar");
    side_->setAttribute(Qt::WA_StyledBackground);
    side_->setMinimumWidth(170);
    auto* sv = new QVBoxLayout(side_);
    sv->setContentsMargins(0, 0, 0, 0);
    sideStack_ = new QStackedWidget;
    sv->addWidget(sideStack_);
    explorer_ = new Explorer(git_);
    search_ = new SearchPanel;
    outline_ = new OutlinePanel;
    gitPanel_ = new GitPanel(git_);
    tests_ = new TestPanel;
    dbg_ = new Debugger(this);
    dbg_->load(qs_);
    debugPanel_ = new DebugPanel(dbg_);
    ai_ = new AiPanel;
    ai_->document = [this](QString* name, QString* language, QString* text, QString* selection) {
        TextPage* p = textPage();
        if (!p || p->isProtected()) return false;  // what is protected isn't sent anywhere
        *name = p->title();
        *language = p->isCode() ? p->editor()->language().title() : QString();
        *text = p->editor()->rawText();
        *selection = p->editor()->textCursor().selectedText().replace(QChar::ParagraphSeparator, '\n');
        return true;
    };
    connect(ai_, &AiPanel::settingsWanted, this, [this] { openSettings("Assistant"); });
    connect(ai_, &AiPanel::said, this, [this](const QString& s) { notify(s, "check"); });
    connect(ai_, &AiPanel::insertWanted, this, [this](const QString& code) {
        TextPage* p = textPage();
        if (!p || p->editor()->isReadOnly()) return notify(tx("Open a note or code to insert it into."));
        p->editor()->textCursor().insertText(code);
        p->setFocus();
    });
    notes_ = new NotesPanel(AppCore::get()->notes());
    notes_->openNotes = [this] {
        QVector<NoteInfo> out;
        for (auto* w : AppCore::get()->windows())
            for (auto* p : w->pages()) {
                auto* x = qobject_cast<TextPage*>(p);
                if (!x || x->twinOf() || x->isProtected() || x->isBlank() || x->isCode()) continue;
                NoteInfo n;
                n.path = x->path();
                n.title = x->path().isEmpty() ? x->title() : QFileInfo(x->path()).completeBaseName();
                n.text = x->editor()->rawText();
                n.when = QDateTime::currentDateTime();
                n.tags = NoteIndex::tagsIn(n.text);
                n.links = NoteIndex::linksIn(n.text);
                // other text files that happen to be open aren't notes
                if (!n.path.isEmpty() && !QDir::fromNativeSeparators(n.path).startsWith(AppCore::get()->notes()->folder(), Qt::CaseInsensitive)) continue;
                out << n;
            }
        for (auto* s : AppCore::get()->stickies()) {
            if (!s->page() || s->page()->isBlank()) continue;
            NoteInfo n;
            n.path = s->page()->path();
            n.title = n.path.isEmpty() ? s->page()->untitledName() : QFileInfo(n.path).completeBaseName();
            n.text = s->page()->editor()->rawText();
            n.when = QDateTime::currentDateTime();
            n.tags = NoteIndex::tagsIn(n.text);
            n.links = NoteIndex::linksIn(n.text);
            if (!n.path.isEmpty() && !QDir::fromNativeSeparators(n.path).startsWith(AppCore::get()->notes()->folder(), Qt::CaseInsensitive)) continue;
            out << n;
        }
        return out;
    };
    connect(notes_, &NotesPanel::openNote, this, [this](const QString& path, int line) {
        if (path.startsWith("tab:")) {
            for (auto* w : AppCore::get()->windows())
                for (auto* p : w->pages())
                    if (p->title() == path.mid(4)) {
                        w->bringToFront();
                        w->showPage(p);
                        if (auto* x = qobject_cast<TextPage*>(p); x && line >= 0) x->editor()->goTo(line);
                        return;
                    }
            for (auto* s : AppCore::get()->stickies())
                if (s->page() && s->page()->path().isEmpty() && s->page()->untitledName() == path.mid(4)) return s->bringUp();
            return;
        }
        openFiles({path});
        if (line >= 0 && textPage() && QFileInfo(textPage()->path()) == QFileInfo(path)) textPage()->editor()->goTo(line);
        if (sideOverlay_) {
            notesSide_ = false;
            refreshIde();
        }
    });
    connect(notes_, &NotesPanel::newNote, this, [this] { newNote(); });
    connect(notes_, &NotesPanel::said, this, [this](const QString& s, const QString& icon) { notify(s, icon); });
    connect(notes_, &NotesPanel::chooseFolder, this, [this] {
        NoteIndex* n = AppCore::get()->notes();
        QDir().mkpath(NoteIndex::defaultFolder());
        const QString d = QFileDialog::getExistingDirectory(this, tx("Notes folder"), n->folder());
        if (!d.isEmpty()) n->setFolder(d);
    });
    for (QWidget* w : std::initializer_list<QWidget*>{explorer_, search_, outline_, gitPanel_, debugPanel_, tests_, notes_, ai_}) sideStack_->addWidget(w);
    vsplit_ = new QSplitter(Qt::Vertical);
    bottom_ = new BottomPanel;
    vsplit_->addWidget(panes_);
    vsplit_->addWidget(bottom_);
    vsplit_->setStretchFactor(0, 1);
    vsplit_->setStretchFactor(1, 0);
    vsplit_->setCollapsible(0, false);
    vsplit_->setCollapsible(1, false);
    vsplit_->setSizes({500, 220});
    hsplit_->addWidget(side_);
    hsplit_->addWidget(vsplit_);
    hsplit_->setStretchFactor(0, 0);
    hsplit_->setStretchFactor(1, 1);
    hsplit_->setCollapsible(0, false);
    hsplit_->setCollapsible(1, false);
    hsplit_->setSizes({246, 800});
    connect(hsplit_, &QSplitter::splitterMoved, this, [this] {
        if (!sideOverlay_ && side_->isVisible()) sideWidth_ = side_->width();
    });
    h->addWidget(hsplit_, 1);
    rail_->hide();
    side_->hide();
    bottom_->hide();

    connect(explorer_, &Explorer::openFile, this, [this](const QString& p, bool) {
        openFiles({p});
        if (sideOverlay_) showSide({});
    });
    connect(explorer_, &Explorer::openFolderRequested, this, &MainWindow::openFolderDialog);
    connect(explorer_, &Explorer::terminalRequested, this, [this](const QString& d) {
        bottomShown_ = true;
        refreshIde();
        bottom_->newTerminal(d);
    });
    connect(explorer_, &Explorer::renamed, this, [this](const QString& from, const QString& to) {
        for (auto* p : std::as_const(pages_))
            if (p->path().compare(from, Qt::CaseInsensitive) == 0) p->setPath(to);
    });
    connect(explorer_, &Explorer::message, this, [this](const QString& s) { notify(s, "warning"); });
    search_->setOpenFiles([this] {
        QHash<QString, QString> h;
        for (auto* p : std::as_const(pages_))
            if (auto* x = qobject_cast<TextPage*>(p); x && !x->path().isEmpty()) h.insert(QDir::fromNativeSeparators(x->path()), x->editor()->rawText());
        return h;
    });
    connect(search_, &SearchPanel::openLocation, this, &MainWindow::openLocation);
    connect(search_, &SearchPanel::message, this, [this](const QString& s) { notify(s); });
    connect(search_, &SearchPanel::filesChanged, this, [this] { QTimer::singleShot(0, this, &MainWindow::checkDisk); });
    connect(outline_, &OutlinePanel::picked, this, [this](int line, int col) {
        if (auto* p = textPage()) p->editor()->goTo(line, col);
        if (sideOverlay_) showSide({});
    });
    connect(gitPanel_, &GitPanel::openFile, this, [this](const QString& p) { openFiles({p}); });
    connect(gitPanel_, &GitPanel::openDiff, this, [this](const QString& title, const QString& text) {
        TextPage* page = nullptr;
        for (auto* p : std::as_const(pages_))
            if (p->path().isEmpty() && p->untitledName() == title) page = qobject_cast<TextPage*>(p);
        const bool fresh = !page;
        if (fresh) page = new TextPage;
        page->showDiff(title, text);
        if (fresh) addPage(page);
        else tabs_->setCurrentIndex(indexOf(page));
    });
    connect(gitPanel_, &GitPanel::said, this, [this](const QString& s, bool err) { notify(s.size() > 260 ? s.left(258) + "…" : s, err ? "error" : "check"); });
    connect(gitPanel_, &GitPanel::filesChanged, this, [this] { QTimer::singleShot(60, this, &MainWindow::checkDisk); });
    connect(gitPanel_, &GitPanel::compareWith, this, [this](const QString& path, const QString& title, const QString& old) {
        openFiles({path});
        TextPage* p = textPage();
        if (p && QFileInfo(p->path()) == QFileInfo(path)) compareTexts(title, QString(old).remove('\r'), p->title(), p);
    });
    connect(gitPanel_, &GitPanel::cloneWanted, this, &MainWindow::cloneRepository);
    debugConsole_ = new DebugConsole(dbg_);
    bottom_->addPage(tx("Debug console"), "bug", debugConsole_);
    debugBar_ = new DebugBar(dbg_, paneL_);
    paneL_->installEventFilter(this);
    connect(dbg_, &Debugger::stateChanged, this, &MainWindow::refreshDebug);
    connect(dbg_, &Debugger::framesChanged, this, &MainWindow::refreshDebug);
    connect(dbg_, &Debugger::breakpointsChanged, this, [this](const QString& path) {
        for (auto* p : std::as_const(pages_))
            if (auto* x = qobject_cast<TextPage*>(p); x && (path.isEmpty() || Debugger::key(x->servicePath()) == Debugger::key(path))) showBreakpoints(x);
    });
    connect(dbg_, &Debugger::said, this, [this](const QString& s, bool bad) { notify(s, bad ? "error" : "check"); });
    connect(dbg_, &Debugger::toolMissing, this, [this](const QString& what, const QString&, const QString& hint) {
        if (hint.isEmpty()) return notify(what, "warning");
        notify(what, "warning", tx("Install…"), [this, hint] {
            // typed into a terminal, not run: the person decides
            bottomShown_ = true;
            refreshIde();
            Terminal* x = bottom_->newTerminal(workDir());
            QTimer::singleShot(900, x, [x, hint] { x->sendText(hint); });
        });
    });
    connect(dbg_, &Debugger::terminalWanted, this, [this](const QString& command, const QString& dir, const QMap<QString, QString>& env, const QString& title, const QString& shown) {
        bottomShown_ = true;
        refreshIde();
        bottom_->runTab(command, dir, title, env, shown);
    });
    connect(debugPanel_, &DebugPanel::startWanted, this, &MainWindow::debugCurrent);
    connect(debugPanel_, &DebugPanel::configWanted, this, &MainWindow::debugWith);
    connect(debugPanel_, &DebugPanel::openLocation, this, [this](const QString& path, int line) { openLocation({path, line, 0, line, 0, {}}); });
    connect(debugPanel_, &DebugPanel::breakpointEditWanted, this, &MainWindow::editBreakpoint);
    connect(tests_, &TestPanel::said, this, [this](const QString& s, bool bad) { notify(s, bad ? "error" : "check"); });
    connect(tests_, &TestPanel::openTest, this, [this](const QString& file, const QString& name) {
        QStringList where;
        if (!file.isEmpty()) where << file;
        else where = explorer_->allFiles(3000);
        const QRegularExpression re("(?:def|fn|func|void|Task|test|it)\\b[\\s(\"'`]*" + QRegularExpression::escape(name) + "\\b");
        for (auto& f : std::as_const(where)) {
            QByteArray data;
            if (QFileInfo(f).size() > 1'000'000 || !textio::readFile(f, &data, nullptr)) continue;
            const QStringList l = textio::decode(data).text.split('\n');
            for (int i = 0; i < l.size(); ++i)
                if (re.match(l[i]).hasMatch()) return openLocation({f, i, 0, i, 0, {}});
        }
        if (!file.isEmpty()) openLocation({file, 0, 0, 0, 0, {}});
        else notify(tx("“%1” wasn't found.").arg(name));
    });
    connect(bottom_, &BottomPanel::closeRequested, this, [this] {
        bottomShown_ = false;
        refreshIde();
        if (auto* p = currentPage()) p->setFocus();
    });
    connect(bottom_, &BottomPanel::openLocation, this, &MainWindow::openLocation);
    connect(bottom_, &BottomPanel::terminalWanted, this, [this] { bottom_->newTerminal(workDir()); });
    connect(bottom_, &BottomPanel::countsChanged, this, &MainWindow::refreshIde);
    connect(bottom_, &BottomPanel::runFinished, this, [this] {
        if (running_ && pages_.contains(running_)) running_->setRunning(false);
        running_ = nullptr;
        git_->refresh();
    });
}

QAction* MainWindow::act(QMenu* m, const QString& text, const QList<QKeySequence>& keys, const std::function<void()>& f, bool checkable) {
    auto* a = new QAction(text, this);
    const QString id = QString(text).remove('&').remove("…");
    commands_ << Command{id, id, m ? QString(m->title()).remove('&') : QString(), keys, a};
    a->setShortcuts(AppCore::get()->keys(id, keys));
    a->setShortcutContext(Qt::WindowShortcut);
    a->setCheckable(checkable);
    connect(a, &QAction::triggered, this, [f] { f(); });
    addAction(a);  // so shortcuts work while the menu bar is hidden
    all_ << a;
    connect(a, &QAction::triggered, this, [this, id] {
        if (recording_ && !playing_ && !id.contains("macro", Qt::CaseInsensitive)) macro_.append(QJsonObject{{"c", id}});
    });
    if (m) {
        m->addAction(a);
        menuOf_[a] = QString(m->title()).remove('&');
    }
    return a;
}

void MainWindow::buildMenus() {
    using K = QKeySequence;
    auto page = [this](auto fn) {
        return [this, fn] {
            if (Page* p = currentPage()) (p->*fn)();
        };
    };
    auto text = [this](QAction* a) { textActions_ << a; };
    auto code = [this](QAction* a) { codeActions_ << a; };
    auto board = [this](QAction* a) { boardActions_ << a; };
    auto note = [this](QAction* a) { noteActions_ << a; };
    auto pdf = [this](QAction* a) { pdfActions_ << a; };
    auto withPdf = [this](auto f) {
        return [this, f] {
            if (PdfPage* p = pdfPage()) f(p);
        };
    };
    auto withText = [this](auto f) {
        return [this, f] {
            if (TextPage* p = textPage()) f(p);
        };
    };
    auto withBoard = [this](auto f) {
        return [this, f] {
            if (BoardPage* p = boardPage()) f(p);
        };
    };
    // ---- File
    mFile_ = bar_->addMenu("&File");
    act(mFile_, "New &note", {K("Ctrl+N")}, [this] { newNote(); });
    act(mFile_, "New &code file", {K("Ctrl+Alt+N")}, [this] { newCode(); });
    act(mFile_, "New &whiteboard", {K("Ctrl+Shift+B")}, [this] { newBoard(); });
    act(mFile_, "New PDF", {}, [this] { newPdf(); });
    act(nullptr, "New PDF from pictures…", {}, [this] { newPdf(true); });
    mFile_->addSeparator();
    act(mFile_, "&Open file…", {K("Ctrl+O")}, [this] { openDialog(); });
    act(mFile_, "Open &folder…", {K("Ctrl+Shift+D")}, [this] { openFolderDialog(); });
    QMenu* recent = mFile_->addMenu("Open &recent");
    connect(recent, &QMenu::aboutToShow, this, [this, recent] { fillRecent(recent); });
    act(mFile_, "Close folder", {}, [this] { openFolder({}); });
    act(mFile_, "New window", {K("Ctrl+Alt+Shift+W")}, [] { AppCore::get()->newWindow()->showStart(); });
    mFile_->addSeparator();
    act(mFile_, "&Save", {K("Ctrl+S")}, [this] { if (currentPage()) savePage(currentPage()); });
    act(mFile_, "Save &as…", {K("Ctrl+Shift+S")}, [this] { if (currentPage()) savePage(currentPage(), true); });
    act(mFile_, "Save a&ll", {K("Ctrl+Alt+Shift+S")}, [this] {
        for (auto* p : std::as_const(pages_))
            if (p->isModified() && !savePage(p)) return;
    });
    board(act(mFile_, "&Export as picture…", {K("Ctrl+M")}, withBoard([](BoardPage* p) { p->exportImage(); })));
    text(act(mFile_, "Export as PDF or web page…", {}, withText([](TextPage* p) { noteexport::ask(p); })));
    act(mFile_, "&Print…", {}, page(&Page::print));
    mFile_->addSeparator();
    act(mFile_, "&Close tab", {K("Ctrl+W")}, [this] { if (currentPage()) closePage(currentPage()); });
    act(mFile_, "Reopen closed &tab", {K("Ctrl+Shift+T")}, [this] {
        while (!closed_.isEmpty()) {
            const QString f = closed_.takeLast();
            if (QFileInfo::exists(f)) return openFiles({f});
        }
        notify("No closed file to open again.");
    });
    act(nullptr, "Next tab", {K("Ctrl+Tab"), K("Ctrl+PgDown")}, [this] { if (tabs_->count()) tabs_->setCurrentIndex((tabs_->currentIndex() + 1) % tabs_->count()); });
    act(nullptr, "Previous tab", {K("Ctrl+Shift+Tab"), K("Ctrl+PgUp")}, [this] { if (tabs_->count()) tabs_->setCurrentIndex((tabs_->currentIndex() + tabs_->count() - 1) % tabs_->count()); });
    mFile_->addSeparator();
    act(mFile_, "S&ettings…", {K("Ctrl+,")}, [this] { openSettings(); });
    act(mFile_, "E&xit", {}, [] { AppCore::get()->quit(); });
    act(nullptr, "Close window", {K("Alt+F4")}, [this] { close(); });

    // ---- Edit
    mEdit_ = bar_->addMenu("&Edit");
    act(mEdit_, "&Undo", {K("Ctrl+Z")}, page(&Page::undo));
    act(mEdit_, "&Redo", {K("Ctrl+Y"), K("Ctrl+Shift+Z")}, page(&Page::redo));
    mEdit_->addSeparator();
    act(mEdit_, "Cu&t", {K("Ctrl+X")}, page(&Page::cut));
    act(mEdit_, "&Copy", {K("Ctrl+C")}, page(&Page::copy));
    act(mEdit_, "&Paste", {K("Ctrl+V")}, page(&Page::paste));
    act(mEdit_, "De&lete", {}, page(&Page::remove));
    act(mEdit_, "Select &all", {K("Ctrl+A")}, page(&Page::selectAll));
    mEdit_->addSeparator();
    text(act(mEdit_, "&Find…", {K("Ctrl+F")}, withText([](TextPage* p) { p->findBar()->open(false); })));
    text(act(mEdit_, "Find &next", {K("F3")}, withText([](TextPage* p) { p->findBar()->findNext(false); })));
    text(act(mEdit_, "Find pre&vious", {K("Shift+F3")}, withText([](TextPage* p) { p->findBar()->findNext(true); })));
    text(act(mEdit_, "R&eplace…", {K("Ctrl+H")}, withText([](TextPage* p) { p->findBar()->open(true); })));
    act(mEdit_, "Find in all files…", {K("Ctrl+Shift+F")}, [this] {
        showSide("search");
        search_->focusSearch(textPage() ? textPage()->editor()->textCursor().selectedText() : QString());
    });
    text(act(mEdit_, "&Go to line…", {K("Ctrl+G")}, withText([](TextPage* p) { p->goToDialog(); })));
    mEdit_->addSeparator();
    act(mEdit_, "Solve &math", {K("Ctrl+Shift+M")}, [this] { solveMath(); });
    act(mEdit_, "Read math on the sc&reen…", {}, [this] { ScreenBox::start(this, true); });
    act(mEdit_, "Copy text from the screen…", {}, [this] { ScreenBox::start(this, true, ScreenBox::Words); });
    act(mEdit_, "Draw on the screen", {}, [this] { ScreenDraw::start(this); });
    note(act(mEdit_, "Time and &date", {K("F5")}, withText([](TextPage* p) { p->editor()->insertAtCursor(QLocale().toString(QDateTime::currentDateTime(), QLocale::ShortFormat)); })));

    QMenu* bm = mEdit_->addMenu("&Bookmarks");
    text(act(bm, "Set or remove a bookmark", {K("Ctrl+Alt+K")}, withText([](TextPage* p) { p->editor()->toggleBookmark(); })));
    text(act(bm, "Next bookmark", {K("Ctrl+Alt+L")}, withText([](TextPage* p) { p->editor()->goBookmark(1); })));
    text(act(bm, "Previous bookmark", {K("Ctrl+Alt+J")}, withText([](TextPage* p) { p->editor()->goBookmark(-1); })));
    text(act(bm, "Remove all bookmarks", {}, withText([](TextPage* p) { p->editor()->clearBookmarks(); })));
    QMenu* mm = mEdit_->addMenu("&Macros");
    aRecord_ = act(mm, "Record a macro", {K("Ctrl+Alt+R")}, [this] { recording_ ? stopMacro() : startMacro(); }, true);
    text(aRecord_);
    text(act(mm, "Play the macro", {K("Ctrl+Alt+E")}, [this] { playMacro(); }));
    text(act(mm, "Play it several times…", {}, [this] {
        bool ok = false;
        const int n = QInputDialog::getInt(this, "Freepad", tx("How many times?"), 10, 1, 10000, 1, &ok);
        if (ok) playMacro(n);
    }));
    text(act(mm, "Keep the macro…", {}, [this] {
        if (macro_.isEmpty()) return notify("Record a macro first.");
        bool ok = false;
        const QString n = QInputDialog::getText(this, "Freepad", tx("Name of the macro:"), QLineEdit::Normal, {}, &ok).trimmed().replace('/', '-');
        if (ok && !n.isEmpty()) qs_->setValue("macros/" + n, QString::fromUtf8(QJsonDocument(macro_).toJson(QJsonDocument::Compact)));
    }));
    QMenu* kept = mm->addMenu("Kept macros");
    connect(kept, &QMenu::aboutToShow, this, [this, kept] {
        kept->clear();
        qs_->beginGroup("macros");
        const QStringList names = qs_->childKeys();
        qs_->endGroup();
        for (auto& n : names) {
            QMenu* one = kept->addMenu(QString(n).replace('&', "&&"));
            one->addAction(tx("Play"), this, [this, n] { playMacro(1, n); });
            one->addAction(tx("Delete"), this, [this, n] { qs_->remove("macros/" + n); });
        }
        if (names.isEmpty()) kept->addAction(tx("None yet"))->setEnabled(false);
    });
    QMenu* cm = mEdit_->addMenu("Com&pare");
    text(act(cm, "Compare with a file…", {}, withText([this](TextPage* p) {
        const QString f = QFileDialog::getOpenFileName(this, tx("Compare with"), p->path().isEmpty() ? QString() : QFileInfo(p->path()).absolutePath());
        if (f.isEmpty()) return;
        QByteArray data;
        QString err;
        if (!textio::readFile(f, &data, &err)) return notify(err, "error");
        compareTexts(QFileInfo(f).fileName(), textio::decode(data).text, p->title(), p);
    })));
    text(act(cm, "Compare with another tab…", {}, withText([this](TextPage* p) {
        if (!palette_) palette_ = new Palette(this);
        palette_->open(tx("Compare with which tab?"), {}, [this, p](const QString& q, QString* filter) {
            *filter = q.trimmed();
            QVector<PaletteItem> out;
            for (auto* x : std::as_const(pages_))
                if (auto* o = qobject_cast<TextPage*>(x); o && o != p && !o->twinOf()) {
                    PaletteItem i;
                    i.icon = o->icon();
                    i.title = o->title();
                    i.act = [this, p, o] { if (indexOf(o) >= 0 && indexOf(p) >= 0) compare(p, o); };
                    out << i;
                }
            return out;
        });
    })));
    text(act(cm, "Compare with the clipboard", {}, withText([this](TextPage* p) { compareTexts(tx("Clipboard"), QApplication::clipboard()->text().remove('\r'), p->title(), p); })));
    text(act(cm, "Compare with the saved file", {}, withText([this](TextPage* p) {
        QByteArray data;
        QString err;
        if (p->path().isEmpty() || !textio::readFile(p->path(), &data, &err)) return notify("This hasn't been saved to a file yet.");
        compareTexts(tx("Saved"), textio::decode(data).text, p->title(), p);
    })));
    aSpell_ = act(mEdit_, "Check spelling", {K("F7")}, [this] {
        Editor::look.spelling = !Editor::look.spelling;
        applyLook();
        refreshActions();
    }, true);
    text(aSpell_);
    mEdit_->addSeparator();

    // ---- Format
    mFormat_ = bar_->addMenu("F&ormat");
    auto prose = [this](QAction* a) { proseActions_ << a; };
    const std::tuple<const char*, const char*, const char*> formats[] = {{"Bold", "Ctrl+B", "bold"}, {"Italic", "Ctrl+I", "italic"}, {"Strikethrough", "Ctrl+Shift+X", "strike"}, {"Code text", "Ctrl+`", "code"}, {nullptr, nullptr, nullptr},
                                                                        {"Heading 1", "Ctrl+Alt+1", "h1"}, {"Heading 2", "Ctrl+Alt+2", "h2"}, {"Heading 3", "Ctrl+Alt+3", "h3"}, {"No heading", "Ctrl+Alt+0", "h0"}, {nullptr, nullptr, nullptr},
                                                                        {"List", "Ctrl+Shift+8", "list"}, {"Numbered list", "Ctrl+Shift+7", "numbers"}, {"Checklist", "Ctrl+Shift+9", "check"}, {"Quotation", "Ctrl+Shift+.", "quote"}, {nullptr, nullptr, nullptr},
                                                                        {"Link", "Ctrl+K", "link"}, {"Picture…", "", "image"}, {"Table", "", "table"}, {"Dividing line", "", "rule"}};
    for (auto& [name, key, what] : formats) {
        if (!name) {
            mFormat_->addSeparator();
            continue;
        }
        prose(act(mFormat_, name, *key ? QList<K>{K(key)} : QList<K>{}, withText([w = QString(what)](TextPage* p) { p->format(w); })));
    }
    mFormat_->addSeparator();
    aPreview_ = act(mFormat_, "Preview", {K("Ctrl+Shift+V")}, withText([](TextPage* p) {
        if (!p->isMarkdown() && !p->previewShown() && p->dataKind().isEmpty()) p->format("none");
        p->setPreview(!p->previewShown());
    }), true);
    prose(aPreview_);

    // ---- Notes
    mNotes_ = bar_->addMenu("&Notes");
    act(mNotes_, "All notes", {K("Ctrl+Alt+F")}, [this] { (ide_ ? sideShown_ && sideWhich_ == "notes" : notesSide_) ? showSide({}) : showNotes(); });
    text(act(mNotes_, "Insert a link to a note…", {K("Ctrl+Alt+I")}, [this] { insertNoteLink(); }));
    mNotes_->addSeparator();
    act(mNotes_, "Today's note", {K("Ctrl+Alt+C")}, [this] {
        QString err;
        const QString f = notetemplates::today(&err);
        if (f.isEmpty()) return notify(err, "warning");
        openFiles({f});
    });
    act(mNotes_, "New note from a template…", {K("Ctrl+Alt+V")}, [this] { fromTemplate(); });
    text(act(mNotes_, "Keep as a template…", {}, withText([this](TextPage* p) {
        bool ok = false;
        QString err;
        const QString n = QInputDialog::getText(this, "Freepad", tx("Name of the template:"), QLineEdit::Normal, QFileInfo(p->title()).completeBaseName(), &ok);
        if (!ok || n.trimmed().isEmpty()) return;
        if (notetemplates::keep(n, p->editor()->rawText(), &err)) notify(tx("Kept as the template “%1”").arg(n.trimmed()), "check");
        else notify(err, "warning");
    })));
    act(mNotes_, "To-dos", {K("Ctrl+Alt+B")}, [this] {
        const bool open = (ide_ ? sideShown_ && sideWhich_ == "notes" : notesSide_ && !aiSide_) && notes_->todosShown();
        if (open) return showSide({});
        showSide("notes");
        notes_->showTodos(true);
    });
    act(mNotes_, "New sticky note", {K("Ctrl+Alt+U")}, [] { AppCore::get()->newSticky(); });
    aSticky_ = act(mNotes_, "Make it a sticky note", {}, [this] { makeSticky(); });
    act(mNotes_, "Remind me…", {K("Ctrl+Alt+D")}, [this] { remind(); });
    mNotes_->addSeparator();
    aProtect_ = act(mNotes_, "Protect with a password…", {}, [this] { protectPage(); });
    aLock_ = act(mNotes_, "Lock protected tabs now", {K("Ctrl+Alt+Shift+L")}, [this] { lockPages(); });
    aHistory_ = act(mNotes_, "Earlier versions…", {K("Ctrl+Alt+H")}, [this] { showHistory(); });
    mNotes_->addSeparator();
    act(mNotes_, "Choose the notes folder…", {}, [this] { emit notes_->chooseFolder(); });

    // ---- Code
    mCode_ = bar_->addMenu("&Code");
    text(act(mCode_, "&Language…", {K("Ctrl+Shift+L")}, [this] { pickLanguage(); }));
    mCode_->addSeparator();
    code(act(mCode_, "&Run", {K("F5"), K("Ctrl+R")}, [this] { runCurrent(); }));
    code(act(mCode_, "&Stop", {K("Shift+F5")}, [this] {
        if (dbg_->active()) return dbg_->stop();
        if (bottom_->runTerminal()) bottom_->runTerminal()->stop();
    }));
    code(act(mCode_, "Run with &arguments…", {K("Ctrl+F5")}, [this] { runWith(); }));
    mCode_->addSeparator();
    code(act(mCode_, "&Debug, or go on", {K("F6")}, [this] { debugCurrent(); }));
    code(act(mCode_, "Debug with a configuration…", {K("Shift+F6")}, [this] { debugWith(); }));
    code(act(mCode_, "Breakpoint here", {K("F9")}, [this] { toggleBreakpoint(); }));
    code(act(mCode_, "Step over", {K("F10")}, [this] { dbg_->step("next"); }));
    code(act(mCode_, "Step into", {K("Ctrl+F11")}, [this] { dbg_->step("stepIn"); }));
    code(act(mCode_, "Step out", {K("Shift+F11")}, [this] { dbg_->step("stepOut"); }));
    code(act(mCode_, "Run to the cursor", {K("Ctrl+F10")}, [this] {
        if (TextPage* p = textPage()) dbg_->runTo(p->servicePath(), p->editor()->textCursor().blockNumber());
        if (!dbg_->active()) debugCurrent();
    }));
    code(act(mCode_, "Watch what is selected", {}, [this] {
        if (TextPage* p = textPage()) {
            const QString e = p->editor()->textCursor().hasSelection() ? p->editor()->textCursor().selectedText() : p->editor()->wordAt(p->editor()->textCursor().position());
            if (!e.trimmed().isEmpty()) debugPanel_->addWatch(e.trimmed());
        }
        showSide("debug");
    }));
    act(mCode_, "Debug panel", {K("Ctrl+F6")}, [this] { showSide(sideShown_ && sideWhich_ == "debug" ? QString() : "debug"); });
    mCode_->addSeparator();
    code(act(mCode_, "&Build", {K("Ctrl+F7")}, [this] { build(); }));
    code(act(mCode_, "Run a &task…", {K("Shift+F7")}, [this] { runTask(); }));
    code(act(mCode_, "Run the last task again", {K("Ctrl+Shift+F7")}, [this] { lastTask(); }));
    act(mCode_, "Tests", {K("Ctrl+Shift+Y")}, [this] { showSide(sideShown_ && sideWhich_ == "tests" ? QString() : "tests"); });
    code(act(mCode_, "Run all tests", {}, [this] {
        showSide("tests");
        QTimer::singleShot(0, tests_, &TestPanel::runAll);
    }));
    act(mCode_, "Split the terminal", {}, [this] {
        bottomShown_ = true;
        refreshIde();
        bottom_->splitTerminal();
    });
    mCode_->addSeparator();
    code(act(mCode_, "Go to &definition", {K("F12")}, withText([](TextPage* p) {
        const auto [l, c] = p->editor()->lineCol(p->editor()->textCursor().position());
        if (p->service()) p->service()->definition(l, c);
    })));
    code(act(mCode_, "Find references", {K("Shift+F12")}, withText([](TextPage* p) {
        const auto [l, c] = p->editor()->lineCol(p->editor()->textCursor().position());
        if (p->service()) p->service()->references(l, c);
    })));
    code(act(mCode_, "Re&name symbol…", {K("F2")}, withText([](TextPage* p) { p->renameSymbol(); })));
    code(act(mCode_, "&Format file", {K("Shift+Alt+F")}, withText([](TextPage* p) { if (p->service()) p->service()->format(); })));
    code(act(mCode_, "&Quick fix…", {K("Ctrl+.")}, withText([](TextPage* p) { p->quickFix({}); })));
    code(act(mCode_, "Table or tree", {K("Ctrl+Shift+V")}, withText([this](TextPage* p) {
        if (p->dataKind().isEmpty()) notify("That is for CSV and JSON.");
        else p->setPreview(!p->previewShown());
    })));
    act(mCode_, "Your snippets…", {}, [this] { SnippetsDialog(this).exec(); });
    text(act(mCode_, "Make a snippet of the selection…", {}, withText([this](TextPage* p) {
        QString s = p->editor()->textCursor().selectedText();
        s.replace(QChar::ParagraphSeparator, '\n');
        if (s.trimmed().isEmpty()) return notify("Select the text first.");
        s.replace('\\', "\\\\").replace('$', "\\$");
        Snippet x;
        x.body = s;
        if (p->isCode()) x.languages << p->editor()->language().name;
        SnippetsDialog(this, x).exec();
    })));
    code(act(mCode_, "Suggest", {K("Ctrl+Space")}, withText([](TextPage* p) { p->editor()->triggerCompletion(true); })));
    code(act(mCode_, "Next problem", {K("F8")}, withText([this](TextPage* p) {
        Editor* e = p->editor();
        QVector<Diagnostic> d = e->diagnostics();
        if (d.isEmpty()) return notify("No problems in this file.", "check");
        std::sort(d.begin(), d.end(), [](auto& a, auto& b) { return std::pair(a.line, a.col) < std::pair(b.line, b.col); });
        const auto at = e->lineCol(e->textCursor().position());
        for (auto& x : d)
            if (std::pair(x.line, x.col) > std::pair(at.first, at.second)) return e->goTo(x.line, x.col);
        e->goTo(d.first().line, d.first().col);
    })));
    mCode_->addSeparator();
    QMenu* gm = mCode_->addMenu("Source co&ntrol");
    act(gm, "Pull", {}, [this] { gitPanel_->pull(); });
    act(gm, "Push", {}, [this] { gitPanel_->push(); });
    act(gm, "Look for changes on the server", {}, [this] { gitPanel_->fetch(); });
    act(gm, "New branch…", {}, [this] { gitPanel_->newBranch(); });
    act(gm, "Put changes aside", {}, [this] { gitPanel_->stash(true); });
    act(gm, "Copy a repository from a server…", {}, [this] { cloneRepository(); });
    gm->addSeparator();
    code(act(gm, "This file's history…", {}, withText([this](TextPage* p) {
        if (!p->path().isEmpty()) gitPanel_->showFileHistory(p->path());
    })));
    aBlame_ = act(gm, "Show who wrote each line", {}, [this] {
        Editor::look.blame = !Editor::look.blame;
        aBlame_->setChecked(Editor::look.blame);
        for (auto* p : std::as_const(pages_))
            if (auto* x = qobject_cast<TextPage*>(p)) {
                if (Editor::look.blame) updateGutterChanges(x);
                else x->editor()->setBlame({});
            }
    }, true);
    text(act(mCode_, "Toggle &comment", {K("Ctrl+/")}, withText([](TextPage* p) { p->editor()->toggleComment(); })));
    text(act(mCode_, "&Indent", {K("Ctrl+]")}, withText([](TextPage* p) { p->editor()->indent(true); })));
    text(act(mCode_, "O&utdent", {K("Ctrl+[")}, withText([](TextPage* p) { p->editor()->indent(false); })));
    QMenu* lines = mCode_->addMenu("Li&nes");
    text(act(lines, "Move line up", {K("Alt+Up")}, withText([](TextPage* p) { p->editor()->moveLines(-1); })));
    text(act(lines, "Move line down", {K("Alt+Down")}, withText([](TextPage* p) { p->editor()->moveLines(1); })));
    text(act(lines, "Duplicate line", {K("Shift+Alt+Down")}, withText([](TextPage* p) { p->editor()->duplicateLines(); })));
    text(act(lines, "Delete line", {K("Ctrl+Shift+K")}, withText([](TextPage* p) { p->editor()->deleteLines(); })));
    text(act(lines, "Join lines", {K("Ctrl+J")}, withText([](TextPage* p) { p->editor()->joinLines(); })));
    text(act(lines, "Sort lines", {}, withText([](TextPage* p) { p->editor()->sortLines(); })));
    text(act(lines, "Trim trailing spaces", {}, withText([](TextPage* p) { p->editor()->trimTrailing(); })));
    text(act(lines, "UPPERCASE", {K("Ctrl+Shift+U")}, withText([](TextPage* p) { p->editor()->changeCase(true); })));
    text(act(lines, "lowercase", {K("Ctrl+U")}, withText([](TextPage* p) { p->editor()->changeCase(false); })));
    QMenu* sel = mCode_->addMenu("Se&veral cursors");
    text(act(sel, "Select the next same word", {K("Ctrl+D")}, withText([](TextPage* p) { p->editor()->addNextOccurrence(); })));
    text(act(sel, "Select all same words", {K("Ctrl+F2")}, withText([](TextPage* p) { p->editor()->selectAllOccurrences(); })));
    text(act(sel, "One more cursor above", {K("Ctrl+Alt+Up")}, withText([](TextPage* p) { p->editor()->addCursorBelow(-1); })));
    text(act(sel, "One more cursor below", {K("Ctrl+Alt+Down")}, withText([](TextPage* p) { p->editor()->addCursorBelow(1); })));
    QMenu* fold = mCode_->addMenu("F&olding");
    code(act(fold, "Fold or unfold here", {K("Ctrl+Shift+["), K("Ctrl+Shift+]")}, withText([](TextPage* p) {
        Editor* e = p->editor();
        QTextBlock b = e->textCursor().block();
        while (b.isValid() && !e->foldable(b)) b = b.previous();
        if (b.isValid()) e->toggleFold(b);
    })));
    code(act(fold, "Fold everything", {}, withText([](TextPage* p) { p->editor()->foldAll(); })));
    code(act(fold, "Unfold everything", {}, withText([](TextPage* p) { p->editor()->unfoldAll(); })));

    // ---- Board
    mBoard_ = bar_->addMenu("&Board");
    board(act(mBoard_, "&Insert image…", {}, withBoard([](BoardPage* p) { p->insertImage(); })));
    board(act(mBoard_, "Insert a PDF…", {}, withBoard([this](BoardPage* p) {
        const QString f = QFileDialog::getOpenFileName(this, tx("Insert a PDF…"), qs_->value("dir", QDir::homePath()).toString(), "PDF (*.pdf)");
        if (!f.isEmpty()) p->insertPdf(f);
    })));
    board(act(mBoard_, "Ruler", {}, withBoard([](BoardPage* p) { p->canvas()->setRuler(p->canvas()->ruler() == 1 ? 0 : 1); })));
    board(act(mBoard_, "Protractor", {}, withBoard([](BoardPage* p) { p->canvas()->setRuler(p->canvas()->ruler() == 2 ? 0 : 2); })));
    board(act(mBoard_, "&Duplicate", {K("Ctrl+D")}, withBoard([](BoardPage* p) { p->canvas()->duplicateSelection(); })));
    mBoard_->addSeparator();
    board(act(mBoard_, "Bring to &front", {K("Ctrl+Shift+]")}, withBoard([](BoardPage* p) { p->canvas()->reorder(2); })));
    board(act(mBoard_, "Bring f&orward", {K("Ctrl+]")}, withBoard([](BoardPage* p) { p->canvas()->reorder(1); })));
    board(act(mBoard_, "Send &backward", {K("Ctrl+[")}, withBoard([](BoardPage* p) { p->canvas()->reorder(-1); })));
    board(act(mBoard_, "Send to bac&k", {K("Ctrl+Shift+[")}, withBoard([](BoardPage* p) { p->canvas()->reorder(-2); })));
    mBoard_->addSeparator();
    board(act(mBoard_, "Fit &everything", {K("Ctrl+1")}, withBoard([](BoardPage* p) { p->canvas()->fitContent(); })));
    QMenu* arr = mBoard_->addMenu("&Arrange");
    board(act(arr, "&Group objects", {K("Ctrl+Alt+G")}, withBoard([](BoardPage* p) { p->canvas()->groupSelection(); })));
    board(act(arr, "&Ungroup objects", {K("Ctrl+Alt+Shift+G")}, withBoard([](BoardPage* p) { p->canvas()->ungroupSelection(); })));
    arr->addSeparator();
    const char* aligns[] = {"Align left edges", "Align centres", "Align right edges", "Align tops", "Align middles", "Align bottoms"};
    for (int i = 0; i < 6; ++i) board(act(arr, aligns[i], {}, withBoard([i](BoardPage* p) { p->canvas()->alignSelection(i); })));
    board(act(arr, "Space evenly across", {}, withBoard([](BoardPage* p) { p->canvas()->distributeSelection(true); })));
    board(act(arr, "Space evenly down", {}, withBoard([](BoardPage* p) { p->canvas()->distributeSelection(false); })));
    arr->addSeparator();
    board(act(arr, "Flip left to right", {}, withBoard([](BoardPage* p) { p->canvas()->flipSelection(true); })));
    board(act(arr, "Flip upside down", {}, withBoard([](BoardPage* p) { p->canvas()->flipSelection(false); })));
    QMenu* fm = mBoard_->addMenu("Fil&ter");
    connect(fm, &QMenu::aboutToShow, this, [this, fm] {
        fm->clear();
        if (BoardPage* p = boardPage()) p->canvas()->fillFilterMenu(fm);
    });
    mBoard_->addSeparator();
    board(act(mBoard_, "&Templates…", {}, withBoard([](BoardPage* p) { p->templatesDialog(); })));
    board(act(mBoard_, "&Present", {K("Shift+F5")}, withBoard([](BoardPage* p) { p->present(); })));
    board(act(mBoard_, "Find on the board…", {K("Ctrl+F")}, withBoard([](BoardPage* p) { p->find(); })));
    board(act(nullptr, "Find next on the board", {K("F3")}, withBoard([](BoardPage* p) { p->find(1); })));
    board(act(nullptr, "Find previous on the board", {K("Shift+F3")}, withBoard([](BoardPage* p) { p->find(-1); })));
    board(act(mBoard_, "Snap to other objects", {}, withBoard([this](BoardPage* p) {
        Canvas::opt.snap = !Canvas::opt.snap;
        notify(Canvas::opt.snap ? tx("Objects snap to each other") : tx("Objects no longer snap to each other"));
        p->canvas()->update();
    })));
    QMenu* bg = mBoard_->addMenu("Back&ground and grid");
    connect(bg, &QMenu::aboutToShow, this, [this, bg] {
        bg->clear();
        if (BoardPage* p = boardPage()) p->fillBoardMenu(bg);
    });

    // ---- Layer
    mLayer_ = bar_->addMenu("&Layer");
    board(act(mLayer_, "&New layer", {K("Ctrl+Shift+N")}, withBoard([](BoardPage* p) { p->board()->addLayer(); })));
    board(act(mLayer_, "New &group", {K("Ctrl+G")}, withBoard([](BoardPage* p) { p->board()->addGroup(); })));
    board(act(mLayer_, "&Duplicate layer / layer via copy", {K("Ctrl+J")}, withBoard([](BoardPage* p) { p->layerOrCopy(); })));
    mLayer_->addSeparator();
    board(act(mLayer_, "&Merge down", {K("Ctrl+E")}, withBoard([](BoardPage* p) { p->mergeDown(); })));
    board(act(mLayer_, "Merge &visible", {K("Ctrl+Shift+E")}, withBoard([](BoardPage* p) { p->board()->mergeVisible(); })));
    mLayer_->addSeparator();
    QMenu* ad = mLayer_->addMenu("New &adjustment layer");
    for (auto& i : adjust::all())
        if (i.layer) board(act(ad, QString::fromUtf8(i.name), {}, withBoard([k = int(i.kind)](BoardPage* p) { p->board()->addAdjustment(k); })));
    board(act(mLayer_, "Layer e&ffects…", {}, withBoard([](BoardPage* p) { p->layers()->editEffects(p->board()->active()); })));
    board(act(mLayer_, "Add or paint &mask", {}, withBoard([](BoardPage* p) {
        const int id = p->board()->active();
        p->board()->addMask(id, false);
        p->canvas()->setMaskEdit(id);
    })));
    mLayer_->addSeparator();
    QMenu* al = mLayer_->addMenu("&Active layer");
    connect(al, &QMenu::aboutToShow, this, [this, al] {
        al->clear();
        if (BoardPage* p = boardPage()) p->layers()->fillMenu(al, p->board()->active());
    });
    aLayers_ = act(mLayer_, "&Layers panel", {K("F7")}, withBoard([](BoardPage* p) { p->toggleLayers(); }), true);
    board(aLayers_);

    // ---- PDF: made when it is opened, as it depends on the PDF; what has keys or is looked for by its name is here
    mPdf_ = bar_->addMenu("&PDF");
    connect(mPdf_, &QMenu::aboutToShow, this, [this] {
        mPdf_->clear();
        if (PdfPage* p = pdfPage()) p->fillMenu(mPdf_);
    });
    pdf(act(nullptr, "Find in the PDF…", {K("Ctrl+F")}, withPdf([](PdfPage* p) { p->find(); })));
    pdf(act(nullptr, "Find next in the PDF", {K("F3")}, withPdf([](PdfPage* p) { p->find(1); })));
    pdf(act(nullptr, "Find previous in the PDF", {K("Shift+F3")}, withPdf([](PdfPage* p) { p->find(-1); })));
    pdf(act(nullptr, "Pages, contents and notes of the PDF", {K("F7")}, withPdf([](PdfPage* p) { p->togglePanel(); })));
    pdf(act(nullptr, "Duplicate in the PDF", {K("Ctrl+D")}, withPdf([](PdfPage* p) { p->view()->duplicateSelection(); })));
    pdf(act(nullptr, "Whole page of the PDF", {K("Ctrl+1")}, withPdf([](PdfPage* p) { p->view()->setFit(pdf::View::Fit::Page); })));
    pdf(act(nullptr, "PDF as wide as the window", {K("Ctrl+2")}, withPdf([](PdfPage* p) { p->view()->setFit(pdf::View::Fit::Width); })));
    pdf(act(nullptr, "Turn the pages left", {K("Ctrl+Shift+,")}, withPdf([](PdfPage* p) { p->rotatePages(-90); })));
    pdf(act(nullptr, "Turn the pages right", {K("Ctrl+Shift+.")}, withPdf([](PdfPage* p) { p->rotatePages(90); })));
    pdf(act(nullptr, "Insert a blank page into the PDF", {}, withPdf([](PdfPage* p) { p->insertBlank(p->view()->currentPage() + 1); })));
    pdf(act(nullptr, "Delete pages of the PDF", {}, withPdf([](PdfPage* p) { p->deletePages(); })));
    pdf(act(nullptr, "Read the text of scanned pages", {}, withPdf([](PdfPage* p) {
        QVector<int> all;
        for (int i = 0; i < p->view()->pageCount(); ++i) all << i;
        p->readPictures(all);
    })));
    pdf(act(nullptr, "Black out for good", {}, withPdf([](PdfPage* p) { p->blackOut(); })));
    pdf(act(nullptr, "Back to where I was in the PDF", {K("Alt+Left")}, withPdf([](PdfPage* p) { p->view()->goBack(); })));

    // ---- View
    mView_ = bar_->addMenu("&View");
    act(mView_, "&Find anything…", {K("Ctrl+Shift+P"), K("F1")}, [this] { openPalette(">"); });
    code(act(mView_, "Go to fi&le…", {K("Ctrl+P")}, [this] { openPalette({}); }));
    code(act(mView_, "Go to s&ymbol in the project…", {K("Ctrl+Alt+O")}, [this] { openPalette("#"); }));
    note(act(nullptr, "Print note or board", {K("Ctrl+P")}, page(&Page::print)));
    code(act(mView_, "Go to s&ymbol…", {K("Ctrl+T")}, [this] { openPalette("@"); }));
    mView_->addSeparator();
    code(act(mView_, "Files", {K("Ctrl+Shift+X")}, [this] { showSide(sideShown_ && sideWhich_ == "files" && ide_ ? QString() : "files"); }));
    act(mView_, "Outline", {K("Ctrl+Shift+O")}, [this] { showSide(sideShown_ && sideWhich_ == "outline" && ide_ ? QString() : "outline"); });
    act(mView_, "Source control", {K("Ctrl+Shift+G")}, [this] { showSide(sideShown_ && sideWhich_ == "git" && ide_ ? QString() : "git"); });
    code(act(mView_, "Side panel", {K("Ctrl+B")}, [this] { showSide(sideShown_ && ide_ ? QString() : sideWhich_); }));
    code(act(mView_, "Terminal and problems", {K("Ctrl+`")}, [this] { toggleBottom(); }));
    act(mView_, "New terminal", {K("Ctrl+Shift+`")}, [this] {
        bottomShown_ = true;
        refreshIde();
        bottom_->newTerminal(workDir());
    });
    mView_->addSeparator();
    aWrap_ = act(mView_, "&Word wrap", {K("Alt+Z")}, withText([](TextPage* p) { p->editor()->setWrap(!p->editor()->wrap()); }), true);
    text(aWrap_);
    act(mView_, "Zoom &in", {K("Ctrl+="), K("Ctrl++")}, page(&Page::zoomIn));
    act(mView_, "Zoom &out", {K("Ctrl+-")}, page(&Page::zoomOut));
    act(mView_, "&Reset zoom", {K("Ctrl+0")}, page(&Page::zoomReset));
    mView_->addSeparator();
    QMenu* th = mView_->addMenu("&Theme");
    for (auto& i : theme::themes()) act(th, i.name, {}, [this, id = i.id] { setTheme(id, theme::accentId()); });
    aMenu_ = act(mView_, "&Menu bar", {}, [this] { setMenuShown(!showMenu_); }, true);
    aStatus_ = act(mView_, "&Status bar", {}, [this] { setStatusShown(!showStatus_); }, true);
    aMenu_->setChecked(showMenu_);
    aStatus_->setChecked(showStatus_);
    act(mView_, "Start page", {}, [this] { showStart(); });
    act(mFile_, "Bring back the tabs from last time", {}, [this] {
        if (AppCore::get()->waiting().isEmpty()) notify("There are no tabs from last time.");
        else bringBackAll();
    });
    act(mView_, "Assistant", {K("Ctrl+Alt+Y")}, [this] {
        const bool open = ide_ ? sideShown_ && sideWhich_ == "ai" : notesSide_ && aiSide_;
        showSide(open ? QString() : "ai");
        if (!open) QTimer::singleShot(0, ai_->field(), qOverload<>(&QWidget::setFocus));
    });
    QMenu* rm = mView_->addMenu("Accessibilit&y");
    act(rm, "Read aloud, or stop", {K("Ctrl+Alt+Shift+R")}, [this] { readAloud(); });
    act(rm, "Pause reading, or go on", {}, [] {
        Speech* s = AppCore::get()->speech();
        if (s->paused()) s->resume();
        else s->pause();
    });
    act(rm, "To the next area", {K("Alt+F6")}, [this] { nextArea(1); });
    act(rm, "To the previous area", {K("Alt+Shift+F6")}, [this] { nextArea(-1); });
    act(rm, "High contrast", {}, [] {
        access::opt().contrast = theme::highContrast() ? "off" : "on";
        access::save(AppCore::get()->settings());
        access::apply();
    });
    act(rm, "Only the current paragraph stands out", {}, [this] {
        access::opt().dimOthers = !access::opt().dimOthers;
        access::save(AppCore::get()->settings());
        applyLook();
    });
    act(rm, "Accessibility settings…", {}, [this] { openSettings("Accessibility"); });
    act(mView_, "F&ull screen", {K("F11")}, [this] {
        toggleFullScreen();
    });

    // ---- Window
    mWindow_ = bar_->addMenu("&Window");
    aOnTop_ = act(mWindow_, "Always on &top", {K("Ctrl+Alt+T")}, [this] { setOnTop(!onTop_); }, true);
    QMenu* om = mWindow_->addMenu("&Opacity");
    for (int p : {100, 90, 80, 70, 60, 50, 40, 30, 20}) om->addAction(QString("%1 %").arg(p), this, [this, p] { setOpacityPercent(p); });
    om->addSeparator();
    act(om, "More opaque", {K("Ctrl+Alt+="), K("Ctrl+Alt++")}, [this] { setOpacityPercent(opacity_ + 5); });
    act(om, "Less opaque", {K("Ctrl+Alt+-")}, [this] { setOpacityPercent(opacity_ - 5); });
    aFade_ = act(mWindow_, "&Solid while I'm using it", {}, [this] { setFade(!fade_); }, true);
    aThrough_ = act(mWindow_, "Let clicks through", {}, [this] { setClickThrough(!through_); }, true);
    mWindow_->addSeparator();
    act(mWindow_, "Pin or unpin the tab", {K("Ctrl+Alt+P")}, [this] {
        if (Page* p = currentPage()) setPinned(p, !p->pinned);
    });
    act(mWindow_, "Split right", {K("Ctrl+\\")}, [this] { splitPage(Qt::Horizontal); });
    act(mWindow_, "Split down", {K("Ctrl+Shift+\\")}, [this] { splitPage(Qt::Vertical); });
    act(mWindow_, "Move tab to the other side", {K("Ctrl+Alt+\\")}, [this] { moveToOtherSide(currentPage()); });
    act(mWindow_, "Close split", {}, [this] { closeSplit(); });
    act(mWindow_, "Move tab to a new window", {}, [this] { moveToNewWindow(currentPage()); });
    mWindow_->addSeparator();
    const std::tuple<const char*, const char*, Corner> corners[] = {
        {"Top left corner", "Ctrl+Alt+Q", Corner::TopLeft}, {"Top right corner", "Ctrl+Alt+W", Corner::TopRight}, {"Bottom left corner", "Ctrl+Alt+A", Corner::BottomLeft}, {"Bottom right corner", "Ctrl+Alt+S", Corner::BottomRight}};
    for (auto& [name, key, c] : corners) act(mWindow_, name, {K(key)}, [this, k = c] { dock_->dock(k); });
    act(mWindow_, "Out of the corner", {K("Ctrl+Alt+Z")}, [this] { dock_->undock(); });
    QMenu* sm = mWindow_->addMenu("Corner &size");
    connect(sm, &QMenu::aboutToShow, this, [this, sm] {
        sm->clear();
        for (auto& s : CornerDock::presets()) {
            QAction* a = sm->addAction(s.label, this, [this, k = s.key] { dock_->setSizeKey(k); });
            a->setCheckable(true);
            a->setChecked(dock_->sizeKey() == s.key);
        }
    });
    aMagnet_ = act(mWindow_, "Snap when dragged near a corner", {}, [this] { dock_->setMagnet(!dock_->magnet()); }, true);
    aGap_ = act(mWindow_, "Leave a small gap at the edges", {}, [this] { dock_->setGap(!dock_->gap()); }, true);
    act(mWindow_, "Next &monitor", {K("Ctrl+Alt+M")}, [this] { dock_->nextMonitor(); });

    // ---- Help
    mHelp_ = bar_->addMenu("&Help");
    act(mHelp_, "Check for updates…", {}, [] { AppCore::get()->updates()->check(false); });
    act(mHelp_, "&Keyboard shortcuts", {K("Ctrl+F1")}, [this] { openSettings("Keyboard"); });
    act(mHelp_, "&Languages", {}, [this] { openSettings("Languages"); });
    act(mHelp_, "&About Freepad", {}, [this] { openSettings("About"); });

    mMain_ = new QMenu(this);
    for (auto* m : {mFile_, mEdit_, mFormat_, mNotes_, mCode_, mBoard_, mLayer_, mView_, mWindow_, mHelp_}) mMain_->addMenu(m);
    menuBtn_->setMenu(mMain_);
}

QList<QPair<QString, QString>> MainWindow::shortcutList() const {
    QList<QPair<QString, QString>> out;
    for (auto* a : all_)
        if (!a->shortcuts().isEmpty() && menuOf_.contains(a)) out << qMakePair(menuOf_[a] + ": " + QString(a->text()).remove('&').remove("…"), a->shortcuts().first().toString());
    return out;
}

// ---------------------------------------------------------------- tabs
Page* MainWindow::currentPage() const {
    const int i = tabs_->currentIndex();
    return i >= 0 && i < pages_.size() ? pages_[i] : nullptr;
}

TextPage* MainWindow::textPage() const { return qobject_cast<TextPage*>(currentPage()); }
BoardPage* MainWindow::boardPage() const { return qobject_cast<BoardPage*>(currentPage()); }
PdfPage* MainWindow::pdfPage() const { return qobject_cast<PdfPage*>(currentPage()); }
QString MainWindow::currentLanguage() const { return textPage() ? textPage()->editor()->language().name : QString(); }

QString MainWindow::freshName(const QString& base) const {
    for (int n = 1;; ++n) {
        const QString name = n == 1 ? base : QString("%1 %2").arg(base).arg(n);
        bool used = false;
        for (auto* p : pages_) used = used || (p->path().isEmpty() && p->untitledName() == name);
        for (const auto& v : AppCore::get()->waiting()) used = used || (v.toObject()["path"].toString().isEmpty() && v.toObject()["name"].toString() == name);
        if (!used) return name;
    }
}

void MainWindow::removeSpareStart() {
    const auto all = pages_;
    for (auto* p : all)
        if (p->kind() == Page::Start && pages_.size() > 1) dropPage(p);
}

TextPage* MainWindow::newNote(const QString& language) {
    auto* p = new TextPage;
    p->setUntitledName(freshName(tx(language.isEmpty() ? "Untitled" : "Code")));
    if (!language.isEmpty()) p->setLanguage(language, true);
    addPage(p);
    removeSpareStart();
    p->setFocus();
    return p;
}

TextPage* MainWindow::newCode() { return newNote(qs_->value("lastLanguage", "Python").toString()); }

BoardPage* MainWindow::newBoard() {
    auto* p = new BoardPage;
    p->setUntitledName(freshName(tx("Board")));
    p->startWith(t().dark ? QColor("#17171a") : QColor("#ffffff"));
    addPage(p);
    removeSpareStart();
    p->setFocus();
    return p;
}

PdfPage* MainWindow::newPdf(bool pictures) {
    QStringList files;
    if (pictures) {
        files = QFileDialog::getOpenFileNames(this, tx("New PDF from pictures…"), qs_->value("dir", QDir::homePath()).toString(), "Pictures (*.png *.jpg *.jpeg *.bmp *.webp *.gif)");
        if (files.isEmpty()) return nullptr;
    }
    auto* p = new PdfPage;
    p->setUntitledName(freshName("PDF"));
    if (!pictures) p->startEmpty();
    else if (!p->startFromPictures(files)) {
        delete p;
        notify("None of them can be read.", "warning");
        return nullptr;
    }
    addPage(p);
    removeSpareStart();
    p->setFocus();
    return p;
}

WelcomePage* MainWindow::showStart() {
    for (auto* p : std::as_const(pages_))
        if (auto* s = qobject_cast<WelcomePage*>(p)) {
            tabs_->setCurrentIndex(indexOf(s));
            return s;
        }
    auto* s = new WelcomePage;
    connect(s, &WelcomePage::newNote, this, [this] { newNote(); });
    connect(s, &WelcomePage::newCode, this, [this] { newCode(); });
    connect(s, &WelcomePage::newBoard, this, [this] { newBoard(); });
    connect(s, &WelcomePage::openFile, this, &MainWindow::openDialog);
    connect(s, &WelcomePage::openFolder, this, &MainWindow::openFolderDialog);
    connect(s, &WelcomePage::settings, this, [this] { openSettings(); }, Qt::QueuedConnection);
    connect(s, &WelcomePage::openRecent, this, [this](const QString& p) {
        if (QFileInfo(p).isDir()) openFolder(p);
        else openFiles({p});
    });
    connect(s, &WelcomePage::bringBack, this, &MainWindow::bringBack, Qt::QueuedConnection);
    connect(s, &WelcomePage::bringBackAll, this, &MainWindow::bringBackAll, Qt::QueuedConnection);
    addPage(s);
    s->setFocus();  // or the first button would get it when the window becomes active
    return s;
}

void MainWindow::wire(TextPage* p) {
    connect(p, &TextPage::languagePickRequested, this, &MainWindow::pickLanguage);
    connect(p, &TextPage::runRequested, this, &MainWindow::runCurrent);
    connect(p, &TextPage::debugRequested, this, &MainWindow::debugCurrent);
    connect(p, &TextPage::stopRequested, this, [this] {
        if (dbg_->active()) dbg_->stop();
        else if (bottom_->runTerminal()) bottom_->runTerminal()->stop();
    });
    connect(p, &TextPage::panelToggleRequested, this, &MainWindow::toggleBottom);
    connect(p, &TextPage::symbolPickRequested, this, [this] { openPalette("@"); });
    connect(p->editor(), &Editor::actionsWanted, p, &TextPage::quickFix);
    connect(p->editor(), &Editor::breakpointToggled, this, [this, p](int line) {
        if (p->path().isEmpty() && p->isModified()) {  // an unsaved file gets its place once it is run
            QString err;
            p->fileForRun(&err);
        }
        dbg_->toggle(p->servicePath(), line);
    });
    connect(p->editor(), &Editor::breakpointMenu, this, [this, p](int line, const QPoint& at) {
        const QString path = p->servicePath();
        bool have = false, on = true;
        for (auto& b : dbg_->breakpointsOf(path))
            if (b.line == line) {
                have = true;
                on = b.on;
            }
        QMenu m(this);
        m.addAction(have ? "Remove the breakpoint" : "Add a breakpoint", this, [this, path, line] { dbg_->toggle(path, line); });
        if (have)
            m.addAction(on ? "Turn it off" : "Turn it on", this, [this, path, line] {
                for (Breakpoint b : dbg_->breakpointsOf(path))
                    if (b.line == line) {
                        b.on = !b.on;
                        dbg_->change(path, b);
                        break;
                    }
            });
        m.addAction("Condition…", this, [this, path, line] { editBreakpoint(path, line); });
        if (dbg_->state() == Debugger::Stopped) m.addAction("Run to here", this, [this, path, line] { dbg_->runTo(path, line); });
        m.exec(at);
    });
    connect(p->editor(), &Editor::linesShifted, this, [this, p](int line, int by) { dbg_->shift(p->servicePath(), line, by); });
    connect(p->editor(), &Editor::hoverWanted, this, [this, p](int line, int col, int id) {
        if (dbg_->state() != Debugger::Stopped) return;
        // the word and what it belongs to: a.b.c
        const QString s = p->editor()->document()->findBlockByNumber(line).text();
        auto word = [&](int i) { return i >= 0 && i < s.size() && (s[i].isLetterOrNumber() || s[i] == '_'); };
        int from = col, to = col;
        if (!word(from) && word(from - 1)) --from;
        while (word(to)) ++to;
        while (word(from - 1) || (from > 1 && s[from - 1] == '.' && word(from - 2))) --from;
        const QString e = s.mid(from, to - from);
        if (e.isEmpty() || e[0].isDigit()) return;
        QPointer<Editor> ed = p->editor();
        dbg_->evaluate(e, "hover", [ed, e, id](bool ok, const QString& v, int, const QString& type) {
            if (ok && ed && !v.isEmpty()) ed->showHover("```\n" + e + " = " + v.left(1500) + "\n```" + (type.isEmpty() ? QString() : "\n\n" + type), id);
        });
    });
    connect(p, &TextPage::openLocation, this, &MainWindow::openLocation);
    connect(p, &TextPage::applyEdit, this, &MainWindow::applyWorkspaceEdit);
    connect(p, &TextPage::linkActivated, this, &MainWindow::openLink);
    connect(p, &TextPage::foundReferences, this, [this](const QString& title, const QList<Location>& l) {
        if (l.isEmpty()) return notify(title + ": none");
        if (l.size() == 1) return openLocation(l.first());
        showSide("search");
        search_->showResults(title, l);
    });
    connect(p, &TextPage::diagnosticsChanged, this, [this, p] {
        const QString path = p->service() ? p->servicePath() : QString();
        const QString before = p->property("problemPath").toString();
        if (!before.isEmpty() && before != path) bottom_->clearProblems(before);
        p->setProperty("problemPath", path);
        if (!path.isEmpty()) bottom_->setProblems(path, p->editor()->diagnostics());
    });
    connect(p, &TextPage::symbolsChanged, this, [this, p] {
        if (p == currentPage()) outline_->setSymbols(p->symbols(), true);
    });
    connect(p->editor(), &QPlainTextEdit::cursorPositionChanged, this, [this, p] {
        if (p == currentPage() && outline_->isVisible()) outline_->markLine(p->editor()->textCursor().blockNumber());
    });
    connect(p->editor(), &Editor::languageChanged, this, [this, p] { showBreakpoints(p); });
    connect(p, &Page::titleChanged, this, [this, p] {  // another name: other breakpoints
        if (p->property("breakPath").toString() != p->servicePath()) showBreakpoints(p);
    });
    showBreakpoints(p);
    new GhostWriter(p);
    connect(p->editor(), &Editor::menuWanted, this, [this, p](QMenu* m) {
        Editor* e = p->editor();
        if (!p->isCode() && !e->textCursor().block().text().trimmed().isEmpty() && Editor::look.math > 0) {
            m->addSeparator();
            m->addAction(theme::icon("math"), "Solve math", this, [p] { p->math()->solve(); });
        }
        if (p->isCode() && p->service()) {
            m->addSeparator();
            if (p->service()->canFix()) m->addAction("Quick fix…", this, [p] { p->quickFix({}); });
            m->addAction("Go to definition", this, [p, e] {
                const auto [l, c] = e->lineCol(e->textCursor().position());
                if (p->service()) p->service()->definition(l, c);
            });
            m->addAction("Find references", this, [p, e] {
                const auto [l, c] = e->lineCol(e->textCursor().position());
                if (p->service()) p->service()->references(l, c);
            });
            m->addAction("Rename symbol…", this, [p] { p->renameSymbol(); });
        }
        if (ai::opt().on && !p->isProtected()) {
            m->addSeparator();
            QMenu* a = m->addMenu(theme::icon("spark"), "Ask the assistant");
            const bool code = p->isCode();
            const std::pair<const char*, const char*> asks[] = {
                {code ? "Explain" : "Summarise", code ? "Explain this code." : "Summarise this."},
                {code ? "Find problems" : "Correct spelling and grammar", code ? "Find mistakes and problems in this code, and say how to mend them." : "Correct spelling and grammar. Change nothing else, and give the whole corrected text in one code block."},
                {code ? "Make it simpler" : "Improve the writing", code ? "Make this code simpler and clearer without changing what it does." : "Improve the writing: clearer and shorter, the same meaning and language. Give the whole text in one code block."},
                {code ? "Write tests" : "Make a list of it", code ? "Write tests for this code." : "Turn this into a clear list."},
                {code ? "Write comments" : "Go on writing", code ? "Add helpful comments to this code." : "Go on writing in the same voice, for a paragraph or two."}};
            for (auto& [name, question] : asks) a->addAction(name, this, [this, q = QString::fromUtf8(question)] { askAssistant(q, false); });
        }
    });
    connect(p->editor(), &Editor::languageChanged, this, [this, p] {
        if (p->isCode()) qs_->setValue("lastLanguage", p->editor()->language().name);
        if (p == currentPage()) {
            refreshIde();
            refreshActions();
        }
    });
}

void MainWindow::addPage(Page* p, bool activate) {
    motion::Change strip(title_, activate && tabs_->count() > 0);
    pages_.append(p);
    stackOf(p)->addWidget(p);
    p->setCompact(compact_);
    if (auto* x = qobject_cast<TextPage*>(p)) wire(x);
    if (auto* x = qobject_cast<PdfPage*>(p))
        connect(x, &PdfPage::noteWanted, this, [this](const QString& title, const QString& text) {
            TextPage* n = newNote();
            n->setUntitledName(title);
            n->editor()->insertPlainText(text);
            refreshTab(n);
        });
    const int i = tabs_->addTab(QString());
    auto* x = new CloseButton;
    connect(x, &QToolButton::clicked, this, [this, p] { closePage(p); });
    tabs_->setTabButton(i, QTabBar::RightSide, x);
    connect(p, &Page::titleChanged, this, [this, p] { refreshTab(p); });
    connect(p, &Page::statusChanged, this, [this, p] {
        if (p == currentPage()) refreshActions();
    });
    connect(p, &Page::message, this, [this](const QString& s) { notify(s); });
    connect(p, &Page::locking, this, [this, p] {
        const auto all = pages_;
        for (auto* q : all)
            if (q->twinOf() == p) dropPage(q);
    });
    connect(p, &Page::lockChanged, this, [this, p] {
        refreshTab(p);
        if (p == currentPage()) refreshActions();
    });
    refreshTab(p);
    if (!activate) return;
    arriving_ = true;
    tabs_->setCurrentIndex(i);
    arriving_ = false;
    if (!strip.wanted()) return;
    title_->layout()->activate();
    pill_->snap();
    const QRect r = tabs_->tabRect(i).translated(tabs_->pos());
    const int until = plus_->isVisible() ? plus_->geometry().right() + 1 : tabs_->geometry().right() + 1;
    if (r.right() < until) strip.row(r.x(), r.width(), true, until);
}

void MainWindow::refreshTab(Page* p) {
    const int i = indexOf(p);
    if (i < 0) return;
    QString s = p->title();
    s.replace('&', "&&");
    tabs_->setTabText(i, p->pinned ? QString() : s);
    tabs_->setTabToolTip(i, p->pinned ? p->title() + (p->path().isEmpty() ? QString() : "\n" + QDir::toNativeSeparators(p->path())) : p->path().isEmpty() ? QString() : QDir::toNativeSeparators(p->path()));
    tabs_->setAccessibleTabName(i, p->pinned ? tx("%1, pinned").arg(p->title()) : p->title());
    tabs_->setTabIcon(i, onRight(p) ? theme::badged(p->icon()) : p->icon());
    if (auto* x = qobject_cast<QToolButton*>(tabs_->tabButton(i, QTabBar::RightSide))) {
        setCloseLook(x, p->isModified());
        const QSize want = p->pinned && !p->isModified() ? QSize(0, 20) : QSize(20, 20);  // a dot when it isn't saved
        if (x->size() != want) {
            x->setFixedSize(want);
            tabs_->setTabButton(i, QTabBar::RightSide, x);
        }
    }
    if (p == currentPage()) refreshTitle();
}

void MainWindow::pageChanged() {
    Page* p = currentPage();
    if (!p) return;
    const bool other = stackOf(p)->currentWidget() != p, start = p->kind() == Page::Start;
    // what stays as it is doesn't take part: often only the page changes
    const bool ideWill = (textPage() && textPage()->isCode()) || (start && !folder_.isEmpty());
    motion::Change change(isSplit() || ideWill == ide_ ? static_cast<QWidget*>(stackOf(p)) : box_, other && stackOf(p)->currentWidget() && !leaving_ && !closing_);
    stackOf(p)->setCurrentWidget(p);
    refreshPanes();
    if (isActiveWindow() && !p->isAncestorOf(QApplication::focusWidget())) p->setFocus();
    fillStart();
    if (auto* x = qobject_cast<TextPage*>(p)) {
        outline_->setSymbols(x->symbols(), true);
        if (!x->path().isEmpty()) explorer_->reveal(x->path());
        updateGutterChanges(x);
    } else {
        outline_->setSymbols({}, false);
    }
    notes_->setCurrent(p->path(), p->title());
    refreshTitle();
    refreshStatus();
    refreshActions();
    refreshIde();
    QTimer::singleShot(0, this, &MainWindow::checkDisk);
    if (dock_->sizeKey() == "fit") dock_->refit();
    const int at = tabs_->currentIndex();
    if (change.wanted() && start) change.cascade(static_cast<WelcomePage*>(p)->parts());
    else if (change.wanted()) change.play(arriving_ ? motion::Way::Up : at > lastTab_ ? motion::Way::Left : motion::Way::Right);
    lastTab_ = at;
}

void MainWindow::refreshTitle() {
    Page* p = currentPage();
    if (!p) return;
    setWindowTitle(p->kind() == Page::Start ? QString("Freepad") : QString("%1%2 - Freepad").arg(p->isModified() ? "*" : "", p->title()));
}

void MainWindow::refreshStatus() {
    Page* p = currentPage();
    for (auto it = statusBoxes_.begin(); it != statusBoxes_.end(); ++it)
        if (it.key() != p) it.value()->hide();
    if (!p) return;
    QWidget*& box = statusBoxes_[p];
    if (!box) {  // one box per page: the widgets in it come and go as they please
        box = new QWidget;
        auto* h = new QHBoxLayout(box);
        h->setContentsMargins(0, 0, 6, 0);
        h->setSpacing(2);
        for (auto* w : p->statusWidgets()) {
            const bool hidden = w->isHidden() && w->testAttribute(Qt::WA_WState_ExplicitShowHide);
            h->addWidget(w);
            w->setVisible(!hidden);
        }
        statusBar()->addPermanentWidget(box);
    }
    box->show();
}

void MainWindow::refreshActions() {
    Page* p = currentPage();
    if (!p) return;
    const bool text = p->kind() == Page::Text, code = text && textPage()->isCode();
    for (auto* a : std::as_const(textActions_)) a->setEnabled(text);
    for (auto* a : std::as_const(codeActions_)) a->setEnabled(code);
    for (auto* a : std::as_const(noteActions_)) a->setEnabled(!code);
    for (auto* a : std::as_const(proseActions_)) a->setEnabled(text && !code);
    mFormat_->menuAction()->setVisible(text && !code);
    if (auto* x = textPage()) aPreview_->setChecked(x->previewShown());
    aSpell_->setChecked(Editor::look.spelling);
    const bool real = text || p->kind() == Page::Board, isPdf = p->kind() == Page::Pdf;
    aProtect_->setEnabled(real && !p->isLocked() && !p->twinOf());
    aProtect_->setText(tx(real && p->isProtected() ? "Remove the password…" : "Protect with a password…"));
    aHistory_->setEnabled((real || isPdf) && !p->path().isEmpty());
    for (auto* a : std::as_const(pdfActions_)) a->setEnabled(isPdf);
    mPdf_->menuAction()->setVisible(isPdf);
    for (auto* a : std::as_const(boardActions_)) a->setEnabled(p->kind() == Page::Board);
    mCode_->menuAction()->setVisible(text);
    mBoard_->menuAction()->setVisible(p->kind() == Page::Board);
    mLayer_->menuAction()->setVisible(p->kind() == Page::Board);
    if (auto* x = textPage()) aWrap_->setChecked(x->editor()->wrap());
    if (auto* b = boardPage()) aLayers_->setChecked(b->layersShown());
}

bool MainWindow::savePage(Page* p, bool as) {
    if (p->twinOf()) p = p->twinOf();
    if (p->kind() == Page::Start || p->kind() == Page::Compare) return true;
    QString path = p->path();
    if (as || path.isEmpty()) {
        const QString dir = !path.isEmpty() ? QFileInfo(path).absolutePath() : !folder_.isEmpty() && p->kind() == Page::Text && static_cast<TextPage*>(p)->isCode() ? folder_
                                            : QDir(AppCore::get()->notes()->folder()).exists() ? AppCore::get()->notes()->folder()
                                            : qs_->value("dir", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
        const QString name = path.isEmpty() ? p->untitledName() + "." + p->defaultSuffix() : QFileInfo(path).fileName();
        path = QFileDialog::getSaveFileName(this, "Save as", dir + "/" + name, p->saveFilter());
        if (path.isEmpty()) return false;
        path = suffixed(path, p->defaultSuffix());
        qs_->setValue("dir", QFileInfo(path).absolutePath());
    }
    if (auto* x = qobject_cast<TextPage*>(p); x && Editor::look.formatOnSave && x->service() && x->isModified() && !closing_) x->service()->formatNow(1500);
    QString err;
    if (!p->save(path, &err)) {
        QMessageBox::warning(this, "Freepad", QString("Couldn't save %1.\n\n%2").arg(QDir::toNativeSeparators(path), err));
        return false;
    }
    addRecent(path);
    refreshTab(p);
    p->savedRevision = p->revision - 1;  // the session forgets its changes soon
    git_->refresh();
    if (auto* x = qobject_cast<TextPage*>(p)) updateGutterChanges(x);
    return true;
}

bool MainWindow::closePage(Page* p) {
    const int i = indexOf(p);
    if (i < 0) return true;
    if (p->pinned && !closing_ && !closingAll_) {
        notify(tx("%1 is pinned.").arg(p->title()), "pinned", "Unpin", [this, p = QPointer<Page>(p)] {
            if (p) setPinned(p, false);
        });
        return false;
    }
    if (p->isModified()) {
        tabs_->setCurrentIndex(i);
        QMessageBox box(QMessageBox::NoIcon, "Freepad", QString("Save changes to %1?").arg(p->title()), QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
        box.setDefaultButton(QMessageBox::Save);
        box.button(QMessageBox::Save)->setProperty("accent", true);
        const int r = box.exec();
        if (r == QMessageBox::Cancel) return false;
        if (r == QMessageBox::Save && !savePage(p)) return false;
    }
    if (!p->path().isEmpty()) closed_.append(p->path());
    dropPage(p);
    if (pages_.isEmpty()) {
        if (startWith_ == "note") newNote();
        else showStart();
    }
    saveSession();
    return true;
}

void MainWindow::dropPage(Page* p) {
    const int i = indexOf(p);
    if (i < 0) return;
    if (QWidget* box = statusBoxes_.take(p)) {
        statusBar()->removeWidget(box);
        box->setParent(p);  // it goes with its page
        box->hide();
    }
    if (p == running_) running_ = nullptr;
    const QString pp = p->property("problemPath").toString();
    if (!pp.isEmpty()) bottom_->clearProblems(pp);
    motion::Change strip(title_, pages_.size() > 1);
    motion::Change content(isSplit() ? static_cast<QWidget*>(panes_) : box_, p == currentPage() && pages_.size() > 1);  // while its page is still there
    const QRect gone = tabs_->tabRect(i).translated(tabs_->pos());
    const int until = plus_->isVisible() ? plus_->geometry().right() + 1 : tabs_->geometry().right() + 1;
    pages_.removeAt(i);
    QWidget* x = tabs_->tabButton(i, QTabBar::RightSide);
    leaving_ = true;
    tabs_->removeTab(i);
    leaving_ = false;
    if (x) x->deleteLater();
    stackOf(p)->removeWidget(p);
    right_.remove(p);
    p->disconnect(this);
    p->deleteLater();
    // other views of it go with it
    const auto all = pages_;
    for (auto* q : all)
        if (q->twinOf() == p) dropPage(q);
    pageChanged();
    if (content.wanted()) content.play(motion::Way::Fade);
    if (strip.wanted() && gone.right() < until) {
        title_->layout()->activate();
        pill_->snap();
        strip.row(gone.x(), gone.width(), false, until);
    }
}

void MainWindow::openDialog() {
    const QString dir = currentPage() && !currentPage()->path().isEmpty() ? QFileInfo(currentPage()->path()).absolutePath() : qs_->value("dir", QDir::homePath()).toString();
    openFiles(QFileDialog::getOpenFileNames(this, "Open", dir, "All files (*.*);;Text documents (*.txt);;Whiteboards (*.freepad *.egboard)"));
}

void MainWindow::openFolderDialog() {
    const QString d = QFileDialog::getExistingDirectory(this, "Open folder", folder_.isEmpty() ? qs_->value("dir", QDir::homePath()).toString() : folder_);
    if (!d.isEmpty()) openFolder(d);
}

void MainWindow::openFolder(const QString& dir) {
    folder_ = dir.isEmpty() ? QString() : QDir(dir).absolutePath();
    explorer_->setFolder(folder_);
    search_->setFolder(folder_);
    lsp::setWorkspace(folder_);
    git_->setFolder(folder_);
    tests_->setFolder(folder_);
    if (!folder_.isEmpty()) {
        addRecent(folder_, "recentFolders");
        sideShown_ = true;
        sideWhich_ = "files";
    }
    refreshIde();
}

void MainWindow::openFiles(const QStringList& files) {
    for (const QString& f : files) {
        if (f.startsWith("--")) continue;
        const QString path = QFileInfo(f).absoluteFilePath();
        bool have = false;
        for (int i = 0; i < pages_.size(); ++i)
            if (!pages_[i]->path().isEmpty() && QFileInfo(pages_[i]->path()) == QFileInfo(path)) {
                tabs_->setCurrentIndex(i);
                have = true;
            }
        if (have) continue;
        if (StickyNote* s = AppCore::get()->stickyFor(path)) {
            s->bringUp();
            continue;
        }
        // changes to it are waiting: those, and not what it was before
        if (const QString waits = AppCore::get()->unsavedFor(path); !waits.isEmpty() && bringBack(waits)) continue;
        if (QFileInfo(path).isDir()) {
            openFolder(path);
            continue;
        }
        Page* blank = currentPage() && currentPage()->isBlank() ? currentPage() : nullptr;
        QString err;
        Page* p = nullptr;
        if (!QFileInfo::exists(path)) {
            // like Notepad: a file name that doesn't exist yet is a new file with that name
            auto* x = new TextPage;
            x->setPath(path);
            x->setLanguage(syntax::forFile(path), false);
            p = x;
        } else if (path.endsWith(".pdf", Qt::CaseInsensitive)) {
            p = new PdfPage;
            p->setParent(this);  // it may ask for a password
            p->hide();
        } else if (isImage(path)) {
            auto* b = new BoardPage;
            b->setUntitledName(QFileInfo(path).completeBaseName());
            addPage(b);
            b->canvas()->insertImageFile(path, QPointF(0, 0));
            b->canvas()->fit(false);
            if (blank) dropPage(blank);
            continue;
        } else if (path.endsWith(".freepad", Qt::CaseInsensitive) || path.endsWith(".egboard", Qt::CaseInsensitive) || sealedBoard(path)) {
            p = new BoardPage;
        } else {
            p = new TextPage;
        }
        if (QFileInfo::exists(path) && !p->load(path, &err)) {
            delete p;
            QMessageBox::warning(this, "Freepad", QString("Couldn't open %1.\n\n%2").arg(QDir::toNativeSeparators(path), err));
            continue;
        }
        addPage(p);
        if (blank) dropPage(blank);
        addRecent(path);
        qs_->setValue("dir", QFileInfo(path).absolutePath());
        p->setFocus();
    }
}

void MainWindow::checkDisk() {
    Page* p = currentPage();
    if (!p || checking_ || closing_ || !isActiveWindow() || !p->changedOnDisk()) return;
    checking_ = true;
    p->stampDisk();
    if (!p->isModified()) {  // nothing to lose: just show what is there now
        QString err;
        if (p->load(p->path(), &err)) notify(p->title() + " was changed by another program and has been reloaded.");
        refreshTab(p);
    } else if (QMessageBox::question(this, "Freepad", QString("%1 was changed by another program.\nReload it and lose your own changes?").arg(p->title())) == QMessageBox::Yes) {
        QString err;
        if (!p->load(p->path(), &err)) notify(err, "error");
        refreshTab(p);
    }
    checking_ = false;
}

void MainWindow::fillRecent(QMenu* m) {
    m->clear();
    const QStringList dirs = qs_->value("recentFolders").toStringList(), l = qs_->value("recent").toStringList();
    for (auto& d : dirs) m->addAction(theme::icon("folder"), QDir::toNativeSeparators(d), this, [this, d] { openFolder(d); });
    if (!dirs.isEmpty() && !l.isEmpty()) m->addSeparator();
    for (auto& f : l) m->addAction(theme::fileIcon(f), QDir::toNativeSeparators(f), this, [this, f] { openFiles({f}); });
    if (l.isEmpty() && dirs.isEmpty()) {
        m->addAction("Nothing yet")->setEnabled(false);
        return;
    }
    m->addSeparator();
    m->addAction("Clear list", this, [this] {
        qs_->remove("recent");
        qs_->remove("recentFolders");
    });
}

void MainWindow::addRecent(const QString& path, const char* key) {
    QStringList l = qs_->value(QLatin1String(key)).toStringList();
    l.removeAll(path);
    l.prepend(path);
    while (l.size() > (QLatin1String(key) == QLatin1String("recent") ? 14 : 6)) l.removeLast();
    qs_->setValue(QLatin1String(key), l);
}

void MainWindow::notify(const QString& text, const QString& icon) { toast_->say(tx(text), icon); }
void MainWindow::notify(const QString& text, const QString& icon, const QString& action, const std::function<void()>& f, bool announce) { toast_->say(tx(text), icon, tx(action), f, announce); }

// ---------------------------------------------------------------- IDE
void MainWindow::refreshIde() {
    Page* p = currentPage();
    const bool code = textPage() && textPage()->isCode();
    ide_ = p && (code || (p->kind() == Page::Start && !folder_.isEmpty()));
    const bool sideWas = side_->isVisible(), bottomWas = bottom_->isVisible();
    const bool sideWill = ide_ ? sideShown_ && !(compact_ && !sideOverlay_) : notesSide_, bottomWill = ide_ && bottomShown_;
    motion::Change panels(box_, (sideWas != sideWill || bottomWas != bottomWill) && compact_ == sideOverlay_ && !closing_);
    auto in = [this](QWidget* w) { return [this, w] { return QRect(box_->mapFrom(centralWidget(), w->mapTo(centralWidget(), QPoint())), w->size()); }; };
    const std::function<QRect()> sideAt = in(side_), bottomAt = in(bottom_);
    const QRect sideRect = sideAt(), bottomRect = bottomAt();
    rail_->setVisible(ide_ && !compact_);
    // in a small window the side panel lies over the code instead of taking its space
    const bool overlay = compact_;
    if (overlay != sideOverlay_) {
        sideOverlay_ = overlay;
        if (overlay) {
            sideWide_ = sideShown_;
            side_->setParent(centralWidget());
            sideShown_ = sideNarrow_;
        } else {
            sideNarrow_ = sideShown_;
            sideShown_ = sideShown_ || sideWide_;  // as it was before the window got small
            hsplit_->insertWidget(0, side_);
            hsplit_->setStretchFactor(0, 0);
            hsplit_->setStretchFactor(1, 1);
            hsplit_->setCollapsible(0, false);
            hsplit_->setSizes({sideWidth_, qMax(200, hsplit_->width() - sideWidth_)});
        }
    }
    side_->setVisible(ide_ ? sideShown_ : notesSide_);
    if (!sideWas && side_->isVisible() && !overlay && hsplit_->width() > sideWidth_ + 200) hsplit_->setSizes({sideWidth_, hsplit_->width() - sideWidth_});
    if (overlay) placeSideOverlay();
    bottom_->setVisible(ide_ && bottomShown_);
    for (auto it = railButtons_.begin(); it != railButtons_.end(); ++it) it.value()->setChecked(sideShown_ && it.key() == sideWhich_);
    QWidget* w = sideWhich_ == "search" ? static_cast<QWidget*>(search_) : sideWhich_ == "outline" ? static_cast<QWidget*>(outline_) : sideWhich_ == "git" ? static_cast<QWidget*>(gitPanel_) : sideWhich_ == "tests" ? static_cast<QWidget*>(tests_) : sideWhich_ == "debug" ? static_cast<QWidget*>(debugPanel_) : sideWhich_ == "ai" ? static_cast<QWidget*>(ai_) : explorer_;
    if (!ide_ || sideWhich_ == "notes") w = !ide_ && aiSide_ ? static_cast<QWidget*>(ai_) : notes_;
    if (sideWas && side_->isVisible()) motion::switchTo(sideStack_, w, motion::Way::Up);
    else sideStack_->setCurrentWidget(w);
    if (panels.wanted()) {
        const bool side = sideWas != side_->isVisible(), comes = side ? !sideWas : !bottomWas;
        if (side && bottomWas != bottom_->isVisible()) panels.play(motion::Way::Fade);
        else if (side) panels.panel(Qt::LeftEdge, comes ? sideAt : [sideRect] { return sideRect; }, comes, sideOverlay_ ? motion::Change::Covered : textPage() && !textPage()->editor()->wrap() ? motion::Change::Moves : motion::Change::Fades);
        else panels.panel(Qt::BottomEdge, comes ? bottomAt : [bottomRect] { return bottomRect; }, comes);
    }
    markRail();
    stBranch_->setVisible(ide_ && !git_->branch().isEmpty());
    const int e = bottom_->errors(), wn = bottom_->warnings();
    stProblems_->setVisible(ide_ && code);
    stProblems_->setIcon(theme::icon(e ? "error" : wn ? "warning" : "accept", e ? theme::Tint::Bad : wn ? theme::Tint::Warn : theme::Tint::Dim));
    stProblems_->setText(" " + (e || wn ? QString("%1   %2").arg(e ? tx(e == 1 ? "%1 error" : "%1 errors").arg(e) : QString(), wn ? tx(wn == 1 ? "%1 warning" : "%1 warnings").arg(wn) : QString()).trimmed() : tx("No problems")));
}

void MainWindow::markRail() {
    if (!railMark_) return;
    QTimer::singleShot(0, railMark_, [this] {  // the buttons are where they belong by then
        QRect r;
        for (auto* b : std::as_const(railButtons_))
            if (b->isChecked() && b->isVisible()) r = QRect(1, b->y() + 9, 3, b->height() - 18);
        railMark_->moveTo(r);
    });
}

void MainWindow::placeSideOverlay() {
    if (!sideOverlay_ || !side_->isVisible()) return;
    const QPoint at = hsplit_->mapTo(centralWidget(), QPoint(0, 0));
    side_->setGeometry(at.x(), at.y(), qMin(260, hsplit_->width() - 40), hsplit_->height());
    side_->raise();
}

void MainWindow::showSide(const QString& which) {
    if (which.isEmpty()) {
        sideShown_ = false;
        sideNarrow_ = false;
        notesSide_ = false;
    } else if (which == "ai" && !ide_) {
        notesSide_ = aiSide_ = true;
        ai_->refresh();
    } else if (which == "notes" && !ide_) {
        notesSide_ = true;
        aiSide_ = false;
        notes_->refresh();
    } else {
        sideShown_ = true;
        sideWhich_ = which;
        if (which == "notes") notes_->refresh();
        if (!ide_ && which == "files" && folder_.isEmpty()) return openFolderDialog();
        if (!ide_) notify("The side panel goes with code. Open a code file or a folder to use it.");
        if (which == "git") git_->refresh();
        if (which == "ai") ai_->refresh();
        if (which == "tests") {
            tests_->setFolder(projectDir());
            QTimer::singleShot(0, tests_, &TestPanel::shown);
        }
        if (which == "outline" && textPage()) outline_->markLine(textPage()->editor()->textCursor().blockNumber());
    }
    refreshIde();
    if (which == "search") search_->focusSearch();
}

QString MainWindow::workDir() const {
    if (!folder_.isEmpty()) return folder_;
    if (currentPage() && !currentPage()->path().isEmpty()) return QFileInfo(currentPage()->path()).absolutePath();
    return QDir::homePath();
}

void MainWindow::toggleBottom() {
    if (!ide_) {
        newCode();
        bottomShown_ = false;
    }
    bottomShown_ = !bottomShown_;
    refreshIde();
    if (bottomShown_) bottom_->showTerminal(workDir());
    else if (auto* p = currentPage()) p->setFocus();
}

void MainWindow::runCurrent() {
    TextPage* p = textPage();
    if (!p || !p->isCode()) return notify("Pick a language first (bottom right), then run.");
    const QString lang = p->editor()->language().name;
    QString err;
    const QString file = p->fileForRun(&err);
    if (file.isEmpty()) return notify(err.isEmpty() ? QString("The file couldn't be saved.") : err, "error");
    tools::forget();
    const auto r = tools::runFor(lang, file);
    if (r.openInBrowser) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(file));
        return;
    }
    if (r.command.isEmpty()) {
        if (!r.known) {
            toast_->say(QString("There is no usual way to run %1.").arg(syntax::title(lang)), "info", "Set a command", [this] { openSettings("Languages"); });
            return;
        }
        const QString hint = tools::installHint(r.tool);
        toast_->say(QString("%1 needs %2, which isn't installed.").arg(syntax::title(lang), r.tool), "warning", hint.isEmpty() ? QString("Settings") : QString("Install…"), [this, hint] {
            if (hint.isEmpty()) return openSettings("Languages");
            // typed into a terminal, not run: the person decides
            bottomShown_ = true;
            refreshIde();
            Terminal* x = bottom_->newTerminal(workDir());
            QTimer::singleShot(900, x, [x, hint] { x->sendText(hint); });
        });
        return;
    }
    bottomShown_ = true;
    refreshIde();
    running_ = p;
    p->setRunning(true);
    const RunSetup setup = setupOf(p->path());
    QString dir = p->path().isEmpty() ? QFileInfo(file).absolutePath() : QFileInfo(p->path()).absolutePath();
    if (!setup.dir.isEmpty() && QFileInfo(setup.dir).isDir()) dir = setup.dir;
    bottom_->runTab(setup.args.isEmpty() ? r.command : r.command + " " + setup.args, dir, p->title(), setup.env);
    p->setFocus();
    if (bottom_->runTerminal()) bottom_->runTerminal()->setFocus();
}

static QString runKey(const QString& file) { return "runfile/" + QString::fromLatin1(QCryptographicHash::hash(QFileInfo(file).absoluteFilePath().toLower().toUtf8(), QCryptographicHash::Md5).toHex()); }

RunSetup MainWindow::setupOf(const QString& file) const { return file.isEmpty() ? RunSetup() : RunSetup::fromText(qs_->value(runKey(file)).toString()); }

// ---------------------------------------------------------------- reading aloud, and the keyboard
void MainWindow::readAloud() {
    Speech* sp = AppCore::get()->speech();
    if (sp->speaking()) return sp->stop();
    if (!sp->available()) return notify(tx("Windows has no voice to read with."), "warning");
    QString text;
    reading_ = nullptr;
    if (TextPage* p = textPage()) {
        const QTextCursor c = p->editor()->textCursor();
        const QString all = p->editor()->rawText();
        readFrom_ = c.hasSelection() ? c.selectionStart() : c.position();
        text = c.hasSelection() ? all.mid(c.selectionStart(), c.selectionEnd() - c.selectionStart()) : all.mid(readFrom_);
        if (text.trimmed().isEmpty()) {  // at the end: from the start
            readFrom_ = 0;
            text = all;
        }
        reading_ = p->editor();
    } else if (BoardPage* b = boardPage()) {
        QVector<ItemPtr> l = b->canvas()->selectedItems();
        if (l.isEmpty())
            b->board()->walk(b->board()->root(), [&](const Node& n) {
                if (b->board()->isShown(n.id)) l += n.items;
            });
        std::sort(l.begin(), l.end(), [](const ItemPtr& x, const ItemPtr& y) { return qAbs(x->c.y() - y->c.y()) > 40 ? x->c.y() < y->c.y() : x->c.x() < y->c.x(); });
        for (auto& i : l) {
            if (i->kind() == Item::Text) text += std::static_pointer_cast<const TextItem>(i)->doc()->toPlainText() + ".\n";
            else if (i->kind() == Item::Frame) text += std::static_pointer_cast<const FrameItem>(i)->title + ".\n";
        }
    }
    if (text.trimmed().isEmpty()) return notify(tx("There is nothing to read here."));
    disconnect(readWord_);
    readWord_ = connect(sp, &Speech::word, this, [this](int from, int len) {
        if (reading_ && access::opt().follow) reading_->setSpoken(from < 0 ? -1 : readFrom_ + from, len);
    });
    sp->speak(text);
}

void MainWindow::askAssistant(const QString& question, bool wholeFile) {
    QString why;
    showSide("ai");
    if (!ai::ready(&why)) return;
    TextPage* p = textPage();
    if (!p) return;
    if (p->isProtected()) return notify(tx("Protected notes aren't sent to the assistant."));
    QString text = wholeFile ? QString() : p->editor()->textCursor().selectedText().replace(QChar::ParagraphSeparator, '\n');
    const bool selected = !text.trimmed().isEmpty();
    if (!selected) text = p->editor()->rawText();
    if (text.trimmed().isEmpty()) return notify(tx("There is nothing to ask about here."));
    QString fence = "```";
    while (text.contains(fence)) fence += "`";
    ai_->ask(question, QString(selected ? "Selected in “%1”:\n" : "The file “%1”:\n").arg(p->title()) + fence + (p->isCode() ? p->editor()->language().title().toLower() : QString()) + "\n" + text + "\n" + fence + "\n\n", selected ? tx("the selection") : p->title());
}

void MainWindow::aiChanged() {
    for (auto* w : AppCore::get()->windows()) {
        w->railButtons_["ai"]->setVisible(ai::opt().on);
        w->ai_->refresh();
        if (!ai::opt().on && w->sideWhich_ == "ai") w->sideWhich_ = "files";
        if (!ai::opt().on) w->aiSide_ = false;
        w->refreshIde();
    }
}

void MainWindow::nextArea(int dir) {
    QList<QWidget*> areas;
    auto add = [&](QWidget* w) {
        if (w && w->isVisible()) areas << w;
    };
    add(title_);
    add(rail_);
    add(side_);
    add(stack_);
    if (isSplit()) add(stackR_);
    if (auto* b = boardPage()) add(b->layers());
    add(bottom_);
    add(statusBar());
    if (areas.isEmpty()) return;
    int now = -1;
    for (QWidget* f = QApplication::focusWidget(); f && now < 0; f = f->parentWidget()) now = int(areas.indexOf(f));
    const int n = int(areas.size());
    for (int step = 1; step <= n; ++step) {
        QWidget* a = areas[((now < 0 ? (dir > 0 ? -1 : 0) : now) + dir * step + n * 8) % n];
        QWidget* target = nullptr;
        if (a == title_) target = tabs_;
        else if (a == stack_ || a == stackR_) target = static_cast<QStackedWidget*>(a)->currentWidget();
        else
            for (auto* w : a->findChildren<QWidget*>())
                if (w->isVisible() && w->isEnabled() && w->focusPolicy() & Qt::TabFocus && !w->focusProxy()) {
                    target = w;
                    break;
                }
        if (!target) continue;
        target->setFocus(Qt::TabFocusReason);
        const QString names[] = {tx("Tabs"), tx("Activity bar"), tx("Side panel"), tx("Document"), tx("Document"), tx("Layers"), tx("Panel below"), tx("Status bar")};
        const QList<QWidget*> order{title_, rail_, side_, stack_, stackR_, boardPage() ? static_cast<QWidget*>(boardPage()->layers()) : nullptr, bottom_, statusBar()};
        access::announce(names[qMax(0, int(order.indexOf(a)))], this);
        return;
    }
}

// ---------------------------------------------------------------- debugging
void MainWindow::showBreakpoints(TextPage* p) {
    p->setProperty("breakPath", p->servicePath());
    p->editor()->takesBreakpoints = Debugger::canDebug(p->editor()->language().name) && !p->isProtected();
    p->editor()->setBreakpoints(p->editor()->takesBreakpoints ? dbg_->marksOf(p->servicePath()) : QMap<int, int>());
}

void MainWindow::refreshDebug() {
    const bool stopped = dbg_->state() == Debugger::Stopped && !dbg_->frames().isEmpty();
    const auto f = stopped ? dbg_->frames()[dbg_->frameIndex()] : Debugger::Frame();
    if (stopped && !f.path.isEmpty() && QFileInfo::exists(f.path)) {
        openLocation({f.path, f.line, 0, f.line, 0, {}});
        if (ide_ && sideShown_ && sideWhich_ != "debug" && !sideOverlay_ && !side_->property("debugShown").toBool()) {
            side_->setProperty("debugShown", true);  // once a session; after that it is up to the person
            showSide("debug");
        }
    }
    for (auto* p : std::as_const(pages_))
        if (auto* x = qobject_cast<TextPage*>(p)) {
            x->editor()->setExecutionLine(stopped && Debugger::key(x->servicePath()) == Debugger::key(f.path) ? f.line : -1);
            x->editor()->setProperty("debugging", dbg_->state() == Debugger::Stopped);
        }
    if (!dbg_->active()) side_->setProperty("debugShown", false);
    debugBar_->place();
    refreshActions();
}

void MainWindow::startPlan(const DebugPlan& p) {
    ide_ = true;
    if (p.error.isEmpty()) {
        bottomShown_ = true;
        refreshIde();
        debugConsole_->clear();
        bottom_->showPage(debugConsole_);
        if (textPage()) textPage()->editor()->setFocus();
    }
    dbg_->start(p);
}

void MainWindow::debugCurrent() {
    if (dbg_->state() == Debugger::Stopped) return dbg_->resume();
    if (dbg_->active()) return;
    TextPage* p = textPage();
    if (!p || !p->isCode()) return notify(tx("Open a code file to debug it."));
    QString err;
    const QString file = p->fileForRun(&err);
    if (file.isEmpty()) return notify(err.isEmpty() ? tx("The file couldn't be saved.") : err, "error");
    startPlan(Debugger::planFor(p->editor()->language().name, file, setupOf(p->path()), folder_));
}

void MainWindow::debugWith() {
    if (dbg_->active()) return;
    const QString dir = projectDir();
    TextPage* p = textPage();
    const QString file = p ? p->path() : QString();
    if (dir.isEmpty()) return debugCurrent();
    const auto list = Debugger::configurations(dir, file, p ? p->editor()->language().name : QString());
    QMenu m(this);
    for (auto& [name, plan] : list) m.addAction(QString(name).replace('&', "&&"), this, [this, plan = plan] { startPlan(plan); });
    if (!list.isEmpty()) m.addSeparator();
    if (p && Debugger::canDebug(p->editor()->language().name)) m.addAction(tx("Debug %1").arg(p->title()).replace('&', "&&"), this, &MainWindow::debugCurrent);
    m.addAction("Write a configuration of my own…", this, [this, dir] {
        const QString f = dir + "/.freepad/debug.json";
        if (!QFileInfo::exists(f)) {
            QDir().mkpath(QFileInfo(f).absolutePath());
            QString err;
            textio::writeFile(f, "// The same as Visual Studio Code's launch.json. \"adapter\" is for debuggers Freepad doesn't know.\n{\n  \"configurations\": [\n    {\n      \"name\": \"This file\",\n      \"type\": \"python\",\n      \"request\": \"launch\",\n      \"program\": \"${file}\",\n      \"args\": [],\n      \"env\": {}\n    }\n  ]\n}\n", &err);
        }
        openFiles({f});
    });
    m.exec(QCursor::pos());
}

void MainWindow::toggleBreakpoint() {
    TextPage* p = textPage();
    if (!p || !p->editor()->takesBreakpoints) return notify(tx("There is no debugger for this language."));
    emit p->editor()->breakpointToggled(p->editor()->textCursor().blockNumber());
}

void MainWindow::editBreakpoint(const QString& path, int line) {
    Breakpoint b;
    b.line = line;
    for (auto& x : dbg_->breakpointsOf(path))
        if (x.line == line) b = x;
    QDialog d(this);
    d.setWindowTitle(tx("Breakpoint"));
    d.setMinimumWidth(420);
    auto* f = new QFormLayout(&d);
    f->setContentsMargins(20, 18, 20, 18);
    f->setVerticalSpacing(10);
    auto *cond = new QLineEdit(b.condition), *log = new QLineEdit(b.log);
    cond->setPlaceholderText("i > 10");
    log->setPlaceholderText("i is {i}");
    for (auto* x : {cond, log}) x->setFont(QFont(theme::monoFamily()));
    f->addRow(tx("Stop only if"), cond);
    f->addRow(tx("Print instead of stopping"), log);
    auto* ok = new QPushButton(tx("Save"));
    ok->setProperty("accent", true);
    ok->setDefault(true);
    connect(ok, &QPushButton::clicked, &d, &QDialog::accept);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    row->addWidget(ok);
    f->addRow(row);
    if (d.exec() != QDialog::Accepted) return;
    b.condition = cond->text().trimmed();
    b.log = log->text().trimmed();
    b.on = true;
    dbg_->change(path, b);
}

void MainWindow::runWith() {
    TextPage* p = textPage();
    if (!p || !p->isCode()) return;
    if (p->path().isEmpty()) return notify(tx("Save the file first: its arguments are kept for it."));
    RunDialog d(p->title(), setupOf(p->path()), this);
    if (d.exec() != QDialog::Accepted) return;
    const QString s = d.setup().toText();
    if (s.isEmpty()) qs_->remove(runKey(p->path()));
    else qs_->setValue(runKey(p->path()), s);
    runCurrent();
}

// the folder that is open, or the project the file belongs to
QString MainWindow::projectDir() const {
    if (!folder_.isEmpty()) return folder_;
    if (currentPage() && !currentPage()->path().isEmpty()) return lsp::rootFor(currentPage()->path());
    return {};
}

void MainWindow::runTask(const Task& t) {
    for (auto* p : std::as_const(pages_))  // what is on screen is what counts
        if (auto* x = qobject_cast<TextPage*>(p); x && x->isCode() && x->isModified() && !x->path().isEmpty() && !x->twinOf()) quietSave(x);
    ide_ = true;
    bottomShown_ = true;
    refreshIde();
    lastTask_ = t.source + "/" + t.name;
    bottom_->taskTab(t.name, t.command, t.dir, t.env);
}

void MainWindow::runTask() {
    const QString dir = projectDir();
    if (dir.isEmpty()) return notify(tx("Open a folder first: tasks belong to a project."));
    if (!palette_) palette_ = new Palette(this);
    const auto list = std::make_shared<QVector<Task>>(tasks::find(dir));
    palette_->open(list->isEmpty() ? tx("No tasks yet") : tx("Which task?"), {}, [this, list, dir](const QString& q, QString* filter) {
        *filter = q.trimmed();
        QVector<PaletteItem> out;
        for (auto& t : std::as_const(*list)) {
            PaletteItem i;
            i.icon = theme::icon(t.build ? "tools2" : "play", theme::Tint::Dim);
            i.title = t.name;
            i.detail = t.source + "   " + t.command;
            i.keys = t.build ? "Ctrl+F7" : "";
            i.boost = t.source + "/" + t.name == lastTask_ ? 10 : 0;
            i.act = [this, t] { runTask(t); };
            out << i;
        }
        PaletteItem own;
        own.icon = theme::icon("edit", theme::Tint::Dim);
        own.title = tx("Write tasks of my own…");
        own.detail = ".freepad/tasks.json";
        own.boost = -5;
        own.act = [this, dir] {
            QString err;
            if (tasks::makeFile(dir, &err)) openFiles({tasks::file(dir)});
            else notify(err, "error");
        };
        out << own;
        return out;
    });
}

void MainWindow::build() {
    const auto list = tasks::find(projectDir());
    for (auto& t : list)
        if (t.build) return runTask(t);
    notify(list.isEmpty() ? tx("Nothing to build was found here. Write a task of your own (Shift+F7).") : tx("None of the tasks here is for building. Pick one (Shift+F7)."));
}

void MainWindow::lastTask() {
    for (auto& t : tasks::find(projectDir()))
        if (t.source + "/" + t.name == lastTask_) return runTask(t);
    runTask();
}

void MainWindow::openLocation(const Location& l) {
    if (l.path.isEmpty()) return;
    TextPage* p = nullptr;
    for (auto* x : std::as_const(pages_))
        if (auto* tp = qobject_cast<TextPage*>(x); tp && tp->servicePath().compare(QDir::fromNativeSeparators(l.path), Qt::CaseInsensitive) == 0) p = tp;
    if (p) tabs_->setCurrentIndex(indexOf(p));
    else {
        if (!QFileInfo::exists(l.path)) return notify(QDir::toNativeSeparators(l.path) + " doesn't exist.", "warning");
        openFiles({l.path});
        p = textPage();
    }
    if (p && l.line >= 0) {
        if (l.endLine > l.line || (l.endLine == l.line && l.endCol > l.col)) p->editor()->selectRange(l.line, l.col, l.endLine, l.endCol);
        else p->editor()->goTo(l.line, l.col);
    }
    if (sideOverlay_) showSide({});
}

// What a language server wants changed: in open tabs so that it can be undone, otherwise in the files.
void MainWindow::applyWorkspaceEdit(const QJsonObject& e) {
    QHash<QString, QJsonArray> byFile;
    const QJsonObject ch = e["changes"].toObject();
    for (auto it = ch.begin(); it != ch.end(); ++it) byFile[lsp::toPath(it.key())] = it.value().toArray();
    for (const auto& v : e["documentChanges"].toArray()) {
        const QJsonObject o = v.toObject();
        if (o.contains("edits"))
            for (const auto& x : o["edits"].toArray()) byFile[lsp::toPath(o["textDocument"]["uri"].toString())].append(x);
    }
    int files = 0;
    for (auto it = byFile.begin(); it != byFile.end(); ++it) {
        struct E {
            int a, b;
            QString text;
        };
        TextPage* page = nullptr;
        for (auto* x : std::as_const(pages_))
            if (auto* tp = qobject_cast<TextPage*>(x); tp && tp->servicePath().compare(it.key(), Qt::CaseInsensitive) == 0) page = tp;
        QString text;
        textio::Decoded d;
        if (page) {
            text = page->editor()->rawText();
        } else {
            QByteArray data;
            QString err;
            if (!textio::readFile(it.key(), &data, &err)) {
                notify(err, "error");
                continue;
            }
            d = textio::decode(data);
            if (d.binary) continue;
            text = d.text;
        }
        QVector<int> starts{0};
        for (int i = 0; i < text.size(); ++i)
            if (text[i] == '\n') starts << i + 1;
        auto pos = [&](const QJsonObject& o) {
            const int line = o["line"].toInt();
            if (line >= starts.size()) return int(text.size());
            const int end = line + 1 < starts.size() ? starts[line + 1] - 1 : int(text.size());
            return qMin(end, starts[line] + o["character"].toInt());
        };
        QVector<E> edits;
        for (const auto& v : it.value()) {
            const QJsonObject o = v.toObject();
            edits << E{pos(o["range"]["start"].toObject()), pos(o["range"]["end"].toObject()), o["newText"].toString().remove('\r')};
        }
        std::stable_sort(edits.begin(), edits.end(), [](const E& a, const E& b) { return a.a > b.a; });  // from the end, so positions stay right
        if (page) {
            Editor* ed = page->editor();
            // one that replaces everything: only the lines that differ, so that marks and folds stay
            if (edits.size() == 1 && edits[0].b - edits[0].a > text.size() * 2 / 3 && text.size() > 200) {
                const E whole = edits[0];
                const QString now = text.left(whole.a) + whole.text + text.mid(whole.b);
                const QStringList la = text.split('\n'), lb = now.split('\n');
                QVector<int> from{0};
                for (auto& l : la) from << from.last() + int(l.size()) + 1;
                edits.clear();
                for (auto& q : diff::lines(la, lb)) {
                    if (q.same) continue;
                    QString t = lb.mid(q.b, q.bn).join('\n');
                    int x = from[q.a], y = from[q.a + q.an];
                    if (q.a + q.an < la.size()) {
                        if (q.bn) t += '\n';
                    } else {  // at the end there is no line break to go with it
                        y = int(text.size());
                        if (q.a > 0) {
                            --x;
                            if (q.bn) t.prepend('\n');
                        }
                    }
                    edits.prepend(E{x, y, t});
                }
            }
            QTextCursor c(ed->document());
            const int keep = ed->textCursor().position();
            const auto [kl, kc] = ed->lineCol(keep);
            int moved = keep;
            bool inside = false;
            for (auto& x : edits) {
                if (x.b <= keep) moved += int(x.text.size()) - (x.b - x.a);
                else if (x.a < keep) inside = true;
            }
            c.beginEditBlock();
            for (auto& x : edits) {
                c.setPosition(x.a);
                c.setPosition(x.b, QTextCursor::KeepAnchor);
                c.insertText(x.text);
            }
            c.endEditBlock();
            QTextCursor back = ed->textCursor();
            back.setPosition(inside ? ed->positionOf(kl, kc) : qBound(0, moved, ed->document()->characterCount() - 1));
            ed->setTextCursor(back);
        } else {
            for (auto& x : edits) text.replace(x.a, x.b - x.a, x.text);
            QString err;
            if (!textio::writeFile(it.key(), textio::encode(text, d.encoding, d.eol), &err)) notify(err, "error");
        }
        ++files;
    }
    if (files > 1) notify(QString("Changed %1 files.").arg(files), "check");
    git_->refresh();
}

void MainWindow::updateGutterChanges(TextPage* p) {
    if (p->path().isEmpty() || !p->isCode() || git_->top().isEmpty()) return;
    QPointer<TextPage> keep(p);
    git_->lineChanges(p->path(), [keep](const QMap<int, char>& m) {
        if (keep && !keep->isModified()) keep->editor()->setLineChanges(m);
    });
    if (Editor::look.blame)
        git_->blame(p->path(), [keep](const QHash<int, QString>& m) {
            if (keep && !keep->isModified()) keep->editor()->setBlame(m);
        });
}

void MainWindow::cloneRepository() {
    if (tools::find("git").isEmpty()) return notify(tx("Git isn't installed."), "error");
    bool ok = false;
    const QString url = QInputDialog::getText(this, tx("Copy a repository"), tx("Address of the repository on the server:"), QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || url.isEmpty()) return;
    const QString parent = QFileDialog::getExistingDirectory(this, tx("Where to?"), qs_->value("dir", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString());
    if (parent.isEmpty()) return;
    cloneInto(url, parent);
}

void MainWindow::cloneInto(const QString& url, const QString& parent) {
    // quotes and the like have no place in an address
    if (url.contains('"') || url.startsWith('-')) return notify(tx("That isn't an address."), "error");
    QString name = url.section('/', -1);
    if (name.isEmpty()) name = url.section('/', -2, -2);
    if (name.endsWith(".git")) name.chop(4);
    const QString dir = parent + "/" + name;
    if (QFileInfo::exists(dir)) return notify(tx("%1 exists already.").arg(QDir::toNativeSeparators(dir)), "error");
    bottomShown_ = true;
    ide_ = true;
    refreshIde();
    Terminal* x = bottom_->runTab(QString("\"%1\" clone --progress -- \"%2\" \"%3\"").arg(QDir::toNativeSeparators(tools::find("git")), url, name), parent, "git clone");
    connect(x, &Terminal::finished, this, [this, dir](int code) {
        if (code == 0) openFolder(dir);
    }, Qt::SingleShotConnection);
}

void MainWindow::openPalette(const QString& initial) {
    if (!palette_) palette_ = new Palette(this);
    auto files = std::make_shared<QStringList>();
    struct Found {
        QVector<ProjectSymbol> list;
        QString asked;
        bool guessed = false;
    };
    auto found = std::make_shared<Found>();
    palette_->open("Go to a file, or type  > for commands   = to calculate   @ for symbols   # for the project's   : for a line", initial, [this, files, found](const QString& asked, QString* filter) {
        QVector<PaletteItem> out;
        const QString q = asked.startsWith(">=") ? asked.mid(1) : asked;  // it opens with > for commands
        if (q.startsWith('>')) {
            *filter = q.mid(1).trimmed();
            for (auto* a : std::as_const(all_)) {
                if (!a->isEnabled() || !menuOf_.contains(a)) continue;
                PaletteItem i;
                i.title = QString(a->text()).remove('&').remove("…");
                i.detail = menuOf_[a];
                i.keys = a->shortcuts().isEmpty() ? QString() : a->shortcuts().first().toString();
                i.act = [a] { a->trigger(); };
                out << i;
            }
            return out;
        }
        if (q.startsWith('=')) {
            filter->clear();
            const QString problem = q.mid(1).trimmed();
            if (problem.isEmpty()) {
                PaletteItem i;
                i.icon = theme::icon("math", theme::Tint::Dim);
                i.title = tx("Type a calculation, such as 12.5 % of 80 or x² = 2");
                return QVector<PaletteItem>{i};
            }
            return calculate(problem);
        }
        if (q.startsWith('@')) {
            *filter = q.mid(1).trimmed();
            if (auto* p = textPage())
                for (auto& s : p->symbols()) {
                    PaletteItem i;
                    i.icon = OutlinePanel::kindIcon(s.kind);
                    i.title = s.name;
                    i.detail = QString("line %1").arg(s.line + 1);
                    i.act = [this, l = s.line, c = s.col] { if (auto* x = textPage()) x->editor()->goTo(l, c); };
                    out << i;
                }
            return out;
        }
        if (q.startsWith('#')) {
            *filter = q.mid(1).trimmed();
            const QString ask = filter->left(2).toLower();
            if (found->asked != ask || found->asked.isNull()) {  // once per beginning; the palette filters the rest
                found->asked = ask.isNull() ? QString("") : ask;
                auto add = [this, found](const QVector<ProjectSymbol>& more) {
                    QSet<QString> have;
                    for (auto& x : std::as_const(found->list)) have << x.path.toLower() + ':' + QString::number(x.line) + x.name;
                    int n = 0;
                    for (auto& x : more)
                        if (const QString k = x.path.toLower() + ':' + QString::number(x.line) + x.name; !have.contains(k)) {
                            found->list << x;
                            have << k;
                            ++n;
                        }
                    if (n && palette_ && palette_->isVisible()) palette_->refresh();
                };
                lsp::workspaceSymbols(*filter, add);
                if (!found->guessed) {
                    found->guessed = true;
                    if (!folder_.isEmpty()) lsp::guessProjectSymbols(folder_, this, add);
                    else if (auto* p = textPage(); p && !p->path().isEmpty()) lsp::guessProjectSymbols(QFileInfo(p->path()).absolutePath(), this, add);
                }
            }
            const QDir top(workDir());
            for (auto& x : std::as_const(found->list)) {
                PaletteItem i;
                i.icon = OutlinePanel::kindIcon(x.kind);
                i.title = x.name;
                i.detail = (x.container.isEmpty() ? QString() : x.container + "  ") + QDir::toNativeSeparators(top.relativeFilePath(x.path)) + QString(":%1").arg(x.line + 1);
                i.act = [this, x] { openLocation({x.path, x.line, x.col, x.line, x.col + int(x.name.size()), {}}); };
                out << i;
            }
            return out;
        }
        if (q.startsWith(':')) {
            filter->clear();
            if (auto* p = textPage()) {
                const int n = q.mid(1).section(':', 0, 0).toInt();
                PaletteItem i;
                i.title = n > 0 ? QString("Go to line %1").arg(qMin(n, p->editor()->blockCount())) : QString("Type a line number, 1 to %1").arg(p->editor()->blockCount());
                i.act = [this, n] { if (auto* x = textPage(); x && n > 0) x->editor()->goTo(n - 1); };
                out << i;
            }
            return out;
        }
        *filter = q.trimmed();
        QSet<QString> seen;
        for (int k = 0; k < pages_.size(); ++k) {
            PaletteItem i;
            i.icon = pages_[k]->icon();
            i.title = pages_[k]->title();
            i.detail = "open tab";
            i.boost = 12;
            i.act = [this, p = pages_[k]] { if (indexOf(p) >= 0) tabs_->setCurrentIndex(indexOf(p)); };
            if (!pages_[k]->path().isEmpty()) seen.insert(QFileInfo(pages_[k]->path()).absoluteFilePath().toLower());
            if (pages_[k] != currentPage()) out << i;
        }
        if (files->isEmpty() && !folder_.isEmpty()) *files = explorer_->allFiles(20000);
        auto add = [&](const QString& f, int boost, const QString& detail) {
            if (seen.contains(f.toLower())) return;
            seen.insert(f.toLower());
            PaletteItem i;
            i.icon = theme::fileIcon(f);
            i.title = QFileInfo(f).fileName();
            i.detail = detail;
            i.boost = boost;
            i.act = [this, f] { openFiles({f}); };
            out << i;
        };
        for (auto& f : qs_->value("recent").toStringList())
            if (QFileInfo::exists(f)) add(QFileInfo(f).absoluteFilePath(), 6, QDir::toNativeSeparators(QFileInfo(f).absolutePath()));
        const QDir d(folder_);
        for (auto& f : std::as_const(*files)) {
            const QString rel = d.relativeFilePath(QFileInfo(f).absolutePath());
            add(f, 0, rel == "." ? d.dirName() : QDir::toNativeSeparators(rel));
        }
        return out;
    });
}

void MainWindow::pickLanguage() {
    TextPage* p = textPage();
    if (!p) return;
    if (!palette_) palette_ = new Palette(this);
    palette_->open(QString("Which language? (%1 to choose from)").arg(syntax::count()), {}, [this, p](const QString& q, QString* filter) {
        *filter = q.trimmed();
        QVector<PaletteItem> out;
        auto add = [&](const QString& name, int boost) {
            const auto& l = syntax::lang(name);
            PaletteItem i;
            i.icon = name.isEmpty() ? theme::icon("note", theme::Tint::Dim) : theme::fileIcon("x." + l.suffix());
            i.title = l.title();
            i.detail = l.title() == name || name.isEmpty() ? l.section : name + ", " + l.section;
            i.boost = boost;
            i.act = [this, p, name] { if (indexOf(p) >= 0) p->setLanguage(name, true); };
            out << i;
        };
        add({}, 5);
        static const QStringList common = {"Python", "JavaScript", "TypeScript", "HTML", "CSS", "C++", "C#", "Java", "Rust", "Go", "PHP (HTML)", "SQL", "PowerShell", "Markdown", "JSON"};
        if (filter->isEmpty())
            for (auto& n : common) add(n, 0);
        for (auto& n : syntax::names())
            if (!filter->isEmpty() || !common.contains(n)) {
                if (filter->isEmpty() || fuzzyScore(*filter, n) || fuzzyScore(*filter, syntax::title(n))) add(n, common.contains(n) ? 8 : 0);
            }
        return out;
    });
}

// ---------------------------------------------------------------- commands
void MainWindow::applyKeys() {
    for (auto& c : std::as_const(commands_)) c.action->setShortcuts(AppCore::get()->keys(c.id, c.def));
}

int MainWindow::modesOf(QAction* a) const {
    if (pdfActions_.contains(a)) return 8;
    if (boardActions_.contains(a)) return 4;
    if (codeActions_.contains(a)) return 2;
    if (textActions_.contains(a)) return 3;
    if (noteActions_.contains(a)) return 5;
    if (proseActions_.contains(a)) return 1;
    return 15;
}

QAction* MainWindow::command(const QString& id) const {
    for (auto& c : commands_)
        if (c.id == id) return c.action;
    return nullptr;
}

// ---------------------------------------------------------------- side by side, and other windows
void MainWindow::refreshPanes() {
    Page* p = currentPage();
    if (!right_.isEmpty() && right_.size() >= pages_.size()) {  // nothing left on the left: the right side becomes it
        for (auto* q : std::as_const(right_)) {
            stackR_->removeWidget(q);
            stack_->addWidget(q);
        }
        right_.clear();
        for (auto* q : std::as_const(pages_)) refreshTab(q);
        if (p) stack_->setCurrentWidget(p);
    }
    const bool split = !right_.isEmpty();
    if (paneR_->isHidden() == split) {
        paneR_->setVisible(split);
        if (split) {
            const int w = panes_->orientation() == Qt::Horizontal ? panes_->width() : panes_->height();
            panes_->setSizes({w / 2, w - w / 2});
        }
    }
    // the removed page may have been the one shown
    if (stack_->currentWidget() && right_.contains(static_cast<Page*>(stack_->currentWidget())))
        for (auto* q : std::as_const(pages_))
            if (!right_.contains(q)) stack_->setCurrentWidget(q);
    for (auto* f : {paneL_, paneR_}) {
        const bool active = split && p && (f == paneR_) == right_.contains(p);
        if (f->property("active").toBool() == active && f->property("split").toBool() == split) continue;
        f->setProperty("active", active);
        f->setProperty("split", split);
        f->style()->unpolish(f);
        f->style()->polish(f);
    }
}

void MainWindow::moveToOtherSide(Page* p) {
    if (!p || indexOf(p) < 0) return;
    if (!right_.contains(p) && pages_.size() - right_.size() < 2) return splitPage(panes_->orientation());
    stackOf(p)->removeWidget(p);
    if (!right_.remove(p)) right_.insert(p);
    stackOf(p)->addWidget(p);
    for (auto* q : std::as_const(pages_))
        if (!right_.contains(q) && q != p && stack_->currentWidget() == nullptr) stack_->setCurrentWidget(q);
    refreshTab(p);
    tabs_->setCurrentIndex(indexOf(p));
    pageChanged();
}

Page* MainWindow::makeTwin(Page* p) {
    if (p->twinOf()) p = p->twinOf();
    Page* t = nullptr;
    if (auto* x = qobject_cast<TextPage*>(p)) t = new TextPage(x);
    else if (auto* b = qobject_cast<BoardPage*>(p)) t = new BoardPage(b);
    return t;
}

void MainWindow::splitPage(Qt::Orientation o) {
    Page* p = currentPage();
    if (!p) return;
    motion::Change change(panes_, !isSplit());
    panes_->setOrientation(o);
    Page* t = makeTwin(p);
    if (!t) return notify(tx("Open a note, code or a whiteboard first."));
    if (onRight(p)) {
        // the other side gets it
        addPage(t, false);
        stack_->setCurrentWidget(t);
        tabs_->setCurrentIndex(indexOf(t));
        return;
    }
    right_.insert(t);
    addPage(t);
    pageChanged();
    if (change.wanted()) change.panel(o == Qt::Horizontal ? Qt::RightEdge : Qt::BottomEdge, [this] { return paneR_->geometry(); }, true);
}

void MainWindow::closeSplit() {
    Page* p = currentPage();
    motion::Change change(panes_, isSplit());
    const QRect pane = paneR_->geometry();
    const Qt::Edge edge = panes_->orientation() == Qt::Horizontal ? Qt::RightEdge : Qt::BottomEdge;
    const auto all = right_;
    for (auto* q : all) {
        if (q->twinOf()) {
            if (q == p) p = q->twinOf();
            dropPage(q);
            continue;
        }
        stackR_->removeWidget(q);
        right_.remove(q);
        stack_->addWidget(q);
        refreshTab(q);
    }
    if (p && indexOf(p) >= 0) tabs_->setCurrentIndex(indexOf(p));
    pageChanged();
    if (change.wanted()) change.panel(edge, [pane] { return pane; }, false);
}

Page* MainWindow::takePage(Page* p) {
    const int i = indexOf(p);
    if (i < 0) return nullptr;
    const auto all = pages_;
    for (auto* q : all)
        if (q->twinOf() == p) dropPage(q);
    if (QWidget* box = statusBoxes_.take(p)) {
        statusBar()->removeWidget(box);
        box->hide();
        QTimer::singleShot(1000, box, &QObject::deleteLater);  // its widgets move on before that
    }
    if (p == running_) running_ = nullptr;
    const int at = indexOf(p);
    pages_.removeAt(at);
    QWidget* x = tabs_->tabButton(at, QTabBar::RightSide);
    tabs_->removeTab(at);
    if (x) x->deleteLater();
    stackOf(p)->removeWidget(p);
    right_.remove(p);
    p->disconnect(this);
    if (auto* t = qobject_cast<TextPage*>(p)) {
        t->editor()->disconnect(this);
        const QString pp = p->property("problemPath").toString();
        if (!pp.isEmpty()) bottom_->clearProblems(pp);
    }
    p->setParent(nullptr);
    if (pages_.isEmpty()) showStart();
    pageChanged();
    return p;
}

void MainWindow::adoptPage(Page* p) {
    if (pages_.size() == 1 && pages_[0]->kind() == Page::Start) {
        addPage(p);
        removeSpareStart();
    } else {
        addPage(p);
    }
    p->setFocus();
}

MainWindow* MainWindow::moveToNewWindow(Page* p) {
    if (!p || p->kind() == Page::Start) return nullptr;
    if (p->twinOf()) {  // a second view can't live on its own: take the real one
        Page* real = p->twinOf();
        dropPage(p);
        p = real;
    }
    takePage(p);
    MainWindow* w = AppCore::get()->newWindow();
    w->adoptPage(p);
    return w;
}

void MainWindow::finishEditing() {
    for (auto* p : std::as_const(pages_))
        if (auto* b = qobject_cast<BoardPage*>(p)) b->canvas()->finishText();
}

// ---------------------------------------------------------------- notes
void MainWindow::fromTemplate() {
    if (!palette_) palette_ = new Palette(this);
    const auto all = notetemplates::all();
    palette_->open(tx("Which template?"), {}, [this, all](const QString& q, QString* filter) {
        *filter = q.trimmed();
        QVector<PaletteItem> out;
        for (auto& x : all) {
            PaletteItem i;
            i.icon = theme::icon("note", theme::Tint::Dim);
            i.title = x.name;
            i.detail = x.own ? tx("yours") : QString();
            i.boost = x.own ? 2 : 0;
            i.act = [this, x] {
                TextPage* p = newNote("Markdown");
                int at = 0;
                p->editor()->insertPlainText(notetemplates::fill(x.text, x.name, &at));
                QTextCursor c = p->editor()->textCursor();
                c.setPosition(qMin(at, p->editor()->document()->characterCount() - 1));
                p->editor()->setTextCursor(c);
                p->setFocus();
            };
            out << i;
        }
        return out;
    });
}

void MainWindow::makeSticky() {
    auto* p = qobject_cast<TextPage*>(currentPage());
    if (p && p->twinOf()) p = qobject_cast<TextPage*>(p->twinOf());
    if (!p || p->isCode()) return notify("Only notes can be sticky notes.");
    if (p->isProtected()) return notify("A protected note stays in the window.");
    const QRect at(mapToGlobal(QPoint(60, 80)), QSize(300, 260));
    takePage(p);
    StickyNote* s = AppCore::get()->addSticky(p, {{"sticky", QJsonObject{{"x", at.x()}, {"y", at.y()}, {"w", at.width()}, {"h", at.height()}}}});
    s->bringUp();
    saveSession();
}

void MainWindow::showPage(Page* p) {
    if (indexOf(p) >= 0) tabs_->setCurrentIndex(indexOf(p));
}

void MainWindow::showNotes(const QString& search) {
    showSide("notes");
    notes_->showTodos(false);
    notes_->focusSearch(search);
}

void MainWindow::insertNoteLink() {
    TextPage* p = textPage();
    if (!p) return;
    if (!palette_) palette_ = new Palette(this);
    palette_->open(tx("Link to which note?"), {}, [this, p](const QString& q, QString* filter) {
        *filter = q.trimmed();
        QVector<PaletteItem> out;
        auto add = [&](const QString& title, const QString& detail, int boost) {
            PaletteItem i;
            i.icon = theme::icon("note", theme::Tint::Dim);
            i.title = title;
            i.detail = detail;
            i.boost = boost;
            i.act = [this, p, title] {
                if (indexOf(p) < 0) return;
                p->editor()->insertAtCursor("[[" + title + "]]");
                p->setFocus();
            };
            out << i;
        };
        for (auto& n : AppCore::get()->notes()->all()) add(n.title, QDir(AppCore::get()->notes()->folder()).relativeFilePath(n.path), 2);
        if (!filter->isEmpty()) add(*filter, tx("a new note"), -50);
        return out;
    });
}

void MainWindow::remind() {
    QString s;
    if (auto* x = textPage(); x && !x->isProtected()) {
        s = x->editor()->textCursor().selectedText();
        if (s.isEmpty()) s = x->editor()->textCursor().block().text();
        static const QRegularExpression lead("^\\s*(?:#+|[-*+]|\\d+[.)])\\s*(?:\\[[ xX]\\]\\s*)?");
        s.remove(lead);
    }
    ReminderDialog d(s, currentPage() ? currentPage()->path() : QString(), this);
    d.exec();
}

void MainWindow::protectPage() {
    Page* p = currentPage();
    if (!p || p->isLocked() || p->twinOf()) return;
    if (p->isProtected()) {
        if (QMessageBox::question(this, "Freepad", tx("Remove the password? Anybody with the file can read it then.")) != QMessageBox::Yes) return;
        p->unprotect();
        if (!p->path().isEmpty()) savePage(p);
        return;
    }
    PasswordDialog d(this);
    if (d.exec() != QDialog::Accepted) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    p->protect(crypto::makeKey(d.password()));
    QApplication::restoreOverrideCursor();
    // what was kept in the clear goes
    if (!p->path().isEmpty()) {
        history::forget(p->path());
        savePage(p);
    }
    saveSession();
    notify("Protected. Without the password, nobody can read it again, not even you.", "check");
}

void MainWindow::lockPages() {
    int n = 0;
    const auto all = pages_;
    for (auto* p : all)
        if (p->isProtected() && !p->isLocked()) {
            p->lock();
            ++n;
        }
    if (n) saveSession();
    else notify("No open tab is protected with a password.");
}

void MainWindow::showHistory() {
    Page* p = currentPage();
    if (!p) return;
    if (p->twinOf()) p = p->twinOf();
    const auto list = history::versions(p->path());
    if (list.isEmpty()) return notify("There are no earlier versions yet. One is kept each time you save.");
    if (!palette_) palette_ = new Palette(this);
    palette_->open(tx("Which version?"), {}, [this, p, list](const QString& q, QString* filter) {
        *filter = q.trimmed();
        QVector<PaletteItem> out;
        for (auto& v : list) {
            PaletteItem i;
            i.icon = theme::icon("history2", theme::Tint::Dim);
            const QDateTime when = v.when.toLocalTime();
            i.title = when.date() == QDate::currentDate() ? tx("Today, %1").arg(QLocale().toString(when.time(), QLocale::ShortFormat)) : QLocale().toString(when, QLocale::ShortFormat);
            i.detail = QLocale().formattedDataSize(v.size);
            i.act = [this, p, v, title = i.title] {
                if (indexOf(p) < 0) return;
                QByteArray data = history::read(v);
                if (crypto::isSealed(data) && !p->openSealed(&data)) return notify("That version was protected with another password.", "warning");
                if (auto* x = qobject_cast<TextPage*>(p)) {
                    compareTexts(title, textio::decode(data).text, x->title(), x);
                } else if (auto* b = qobject_cast<BoardPage*>(p)) {
                    auto* n = new BoardPage;
                    QString err;
                    if (!n->board()->fromBytes(data, &err)) {
                        delete n;
                        return notify(err, "error");
                    }
                    n->setUntitledName(QFileInfo(b->path()).completeBaseName() + " (" + title + ")");
                    n->board()->setUnsaved();
                    addPage(n);
                    n->canvas()->fit(false);
                } else if (p->kind() == Page::Pdf) {
                    const QString copy = QDir::tempPath() + "/Freepad/" + QFileInfo(p->path()).completeBaseName() + " " + QString::number(v.when.toSecsSinceEpoch()) + ".pdf";
                    QDir().mkpath(QFileInfo(copy).absolutePath());
                    QString err;
                    auto* n = new PdfPage;
                    if (!textio::writeFile(copy, data, &err) || !n->load(copy, &err)) {
                        delete n;
                        return notify(err, "error");
                    }
                    n->setPath({});
                    n->setUntitledName(QFileInfo(p->path()).completeBaseName() + " (" + title + ")");
                    QFile::remove(copy);
                    addPage(n);
                }
            };
            out << i;
        }
        return out;
    });
}

// ---------------------------------------------------------------- links, macros, comparing
void MainWindow::openLink(const QString& link) {
    QString s = link.trimmed();
    if (s.startsWith("[[") && s.endsWith("]]")) return openNote(s.mid(2, s.size() - 4).section('|', 0, 0).trimmed());
    if (s.startsWith("note:")) return openNote(QUrl::fromPercentEncoding(s.mid(5).toUtf8()).trimmed());
    if (s.startsWith("www.", Qt::CaseInsensitive)) s.prepend("https://");
    static const QRegularExpression mail("^[\\w.+-]+@[\\w-]+\\.[\\w.-]+$");
    if (mail.match(s).hasMatch()) s.prepend("mailto:");
    const QUrl u(s);
    const QString scheme = u.scheme().toLower();
    if (scheme == "http" || scheme == "https" || scheme == "mailto") {
        QDesktopServices::openUrl(u);
        return;
    }
    if (s.startsWith('#')) {  // a heading in the same text
        if (auto* p = textPage())
            for (auto& y : p->symbols())
                if (QString(y.name).toLower().replace(' ', '-') == s.mid(1).toLower()) return p->editor()->goTo(y.line);
        return;
    }
    // files; nothing that would start a program
    QString f = u.isLocalFile() ? u.toLocalFile() : scheme.size() <= 1 ? QUrl::fromPercentEncoding(s.section('#', 0, 0).toUtf8()) : QString();
    if (f.isEmpty()) return notify(tx("Links of this kind aren't opened: %1").arg(scheme), "warning");
    if (QFileInfo(f).isRelative() && currentPage() && !currentPage()->path().isEmpty()) f = QFileInfo(currentPage()->path()).absolutePath() + "/" + f;
    if (!QFileInfo::exists(f)) return notify(tx("%1 doesn't exist.").arg(QDir::toNativeSeparators(f)), "warning");
    openFiles({f});
}

void MainWindow::openNote(const QString& name) {
    for (auto* p : std::as_const(pages_))
        if (QFileInfo(p->title()).completeBaseName().compare(name, Qt::CaseInsensitive) == 0 || p->title().compare(name, Qt::CaseInsensitive) == 0) return tabs_->setCurrentIndex(indexOf(p));
    // next to the note with the link, then in the notes folder
    QStringList dirs;
    if (currentPage() && !currentPage()->path().isEmpty()) dirs << QFileInfo(currentPage()->path()).absolutePath();
    if (!folder_.isEmpty()) dirs << folder_;
    dirs << AppCore::get()->notes()->folder();
    for (auto& n : AppCore::get()->notes()->all())
        if (n.title.compare(name, Qt::CaseInsensitive) == 0) return openFiles({n.path});
    for (const QString& d : std::as_const(dirs))
        for (const char* ext : {"", ".md", ".txt", ".freepad"})
            if (QFileInfo(d + "/" + name + ext).isFile()) return openFiles({d + "/" + name + ext});
    TextPage* n = newNote("Markdown");
    n->setUntitledName(name);
    n->editor()->insertPlainText("# " + name + "\n\n");
    refreshTab(n);
    notify(tx("There was no note called “%1”, so here is a new one.").arg(name));
}

void MainWindow::startMacro() {
    if (!textPage()) return;
    macro_ = {};
    recording_ = true;
    Editor::tap = [this](QKeyEvent* e) {
        if (!recording_ || playing_ || !textPage() || QApplication::focusWidget() != textPage()->editor()) return;
        const int k = e->key();
        if (k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt || k == Qt::Key_Meta) return;
        macro_.append(QJsonObject{{"k", k}, {"m", int(e->modifiers())}, {"t", e->text()}});
    };
    aRecord_->setChecked(true);
    stMacro_->show();
}

void MainWindow::stopMacro() {
    recording_ = false;
    Editor::tap = nullptr;
    aRecord_->setChecked(false);
    stMacro_->hide();
    notify(macro_.isEmpty() ? tx("Nothing was recorded.") : tx("Recorded. %1 plays it.").arg(command("Play the macro")->shortcut().toString(QKeySequence::NativeText)), "check");
}

void MainWindow::playMacro(int times, const QString& name) {
    if (recording_) stopMacro();
    QJsonArray steps = macro_;
    if (!name.isEmpty()) steps = QJsonDocument::fromJson(qs_->value("macros/" + name).toString().toUtf8()).array();
    TextPage* p = textPage();
    if (!p || steps.isEmpty()) return notify("Record a macro first.");
    p->editor()->setFocus();
    playing_ = true;
    QPointer<TextPage> alive(p);
    for (int n = 0; n < times && alive; ++n) {
        const int before = p->editor()->textCursor().position(), size = p->editor()->document()->characterCount();
        for (const auto& v : std::as_const(steps)) {
            const QJsonObject o = v.toObject();
            if (o.contains("c")) {
                if (QAction* a = command(o["c"].toString()); a && a->isEnabled()) a->trigger();
            } else if (alive) {
                QKeyEvent press(QEvent::KeyPress, o["k"].toInt(), Qt::KeyboardModifiers(o["m"].toInt()), o["t"].toString());
                QApplication::sendEvent(p->editor(), &press);
            }
            if (!alive) break;
        }
        // at the end of the text it would go on doing nothing
        if (alive && times > 1 && p->editor()->textCursor().position() == before && p->editor()->document()->characterCount() == size) break;
    }
    playing_ = false;
}

ComparePage* MainWindow::compare(TextPage* a, TextPage* b) {
    if (a->twinOf()) a = qobject_cast<TextPage*>(a->twinOf());
    if (b->twinOf()) b = qobject_cast<TextPage*>(b->twinOf());
    auto* p = new ComparePage({a->title(), {}, a->editor()->language().name, a}, {b->title(), {}, b->editor()->language().name, b});
    addPage(p);
    return p;
}

ComparePage* MainWindow::compareTexts(const QString& titleA, const QString& a, const QString& titleB, TextPage* b) {
    if (b->twinOf()) b = qobject_cast<TextPage*>(b->twinOf());
    auto* p = new ComparePage({titleA, a, b->editor()->language().name, nullptr}, {titleB, {}, b->editor()->language().name, b});
    addPage(p);
    return p;
}

// ---------------------------------------------------------------- saving by itself
void MainWindow::setAutosave(const QString& when) {
    autosave_ = when;
    if (when == "delay") autosaveTimer_.start();
    else autosaveTimer_.stop();
}

void MainWindow::autosaveNow(bool all) {
    for (auto* p : std::as_const(pages_)) {
        if (p->path().isEmpty() || p->twinOf() || !p->isModified() || p->kind() == Page::Pdf) continue;  // PDFs only when it is said
        if (!all && p->property("seen").toInt() != p->revision) {  // still being worked on
            p->setProperty("seen", p->revision);
            continue;
        }
        if (p->changedOnDisk()) continue;  // somebody else changed it too: that needs a decision
        quietSave(p);
    }
}

bool MainWindow::quietSave(Page* p) {
    QString err;
    p->setProperty("quiet", true);
    const bool ok = p->save(p->path(), &err);
    p->setProperty("quiet", false);
    if (!ok) {
        if (!p->property("saveFailed").toBool()) notify(tx("Couldn't save %1 by itself. %2").arg(p->title(), err), "warning");
        p->setProperty("saveFailed", true);
        return false;
    }
    p->setProperty("saveFailed", false);
    refreshTab(p);
    return true;
}

// ---------------------------------------------------------------- window
void MainWindow::setTheme(const QString& th, const QString& ac) {
    qs_->setValue("theme", th);
    qs_->setValue("accent", ac);
    if (th == theme::themeId() && ac == theme::accentId()) return;
    motion::restyle([&] { theme::set(th, ac); });
}

void MainWindow::setMenuShown(bool on) {
    showMenu_ = on;
    aMenu_->setChecked(on);
    updateCompact();
}

void MainWindow::setStatusShown(bool on) {
    showStatus_ = on;
    aStatus_->setChecked(on);
    updateCompact();
}

void MainWindow::setCompactMode(int m) {
    compactMode_ = m;
    updateCompact();
}

void MainWindow::setOnTop(bool on) {
    onTop_ = on;
    winapi::setTopmost(winId(), on);
    if (on) topTimer_.start();
    else topTimer_.stop();
    refreshWindowButtons();
}

void MainWindow::keepOnTop() {
    // other windows can be "always on top" too; whoever asked last is in front, so ask again when covered
    if (!onTop_ || isMinimized() || !isVisible() || ScreenDraw::current()) return;  // the drawing stays above
    if (QApplication::activePopupWidget() || QApplication::activeModalWidget()) return;
    if (!winapi::isTopmost(winId()) || winapi::coveredByOther(winId())) winapi::setTopmost(winId(), true);
}

void MainWindow::setOpacityPercent(int p) {
    p = qBound(10, p, 100);
    opacity_ = p;
    refreshWindowButtons();
    applyOpacity(true);
    if (fade_) previewTimer_.start();
}

void MainWindow::setFade(bool on) {
    fade_ = on;
    refreshWindowButtons();
    applyOpacity();
}

void MainWindow::setClickThrough(bool on) {
    if (on == through_) return;
    AppCore* core = AppCore::get();
    if (on && !core->clickThroughHotkey(true) && !core->trayUsable())
        return notify(tx("Clicks can't go through now: there would be no way to get the window back. Turn on the icon next to the clock first."), "warning");
    if (on) topBefore_ = onTop_;
    through_ = on;
    if (on) {
        setOnTop(true);
        applyOpacity(true);
        winapi::setClickThrough(winId(), true, windowOpacity());
    } else {
        winapi::setClickThrough(winId(), false, 1);
        core->clickThroughHotkey(false);
        setOnTop(topBefore_);
        applyOpacity();
    }
    if (!throughNote_) {
        throughNote_ = new QLabel(centralWidget());
        throughNote_->setObjectName("throughNote");
        throughNote_->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    const QString key = core->hotkeyText("through");
    throughNote_->setText(key.isEmpty() ? tx("Clicks go through  ·  click the icon next to the clock to stop") : tx("Clicks go through  ·  %1 to stop").arg(key));
    throughNote_->setVisible(on);
    placeThroughNote();
    refreshWindowButtons();
    emit core->changed();
}

void MainWindow::placeThroughNote() {
    if (!throughNote_ || !throughNote_->isVisible()) return;
    throughNote_->adjustSize();
    throughNote_->move((centralWidget()->width() - throughNote_->width()) / 2, title_->geometry().bottom() + 8);
    throughNote_->raise();
}

void MainWindow::setThroughOpacity(int p) {
    throughOpacity_ = qBound(10, p, 95);
    if (through_) applyOpacity(true);
}

void MainWindow::applyOpacity(bool preview) {
    // any window of ours counts as "in use": dialogs, pop-ups
    const bool inUse = QApplication::activeWindow() != nullptr;
    const double want = through_ ? qMin(opacity_, throughOpacity_) / 100.0 : fade_ && inUse && !preview ? 1.0 : opacity_ / 100.0;
    fadeAnim_->stop();
    if (preview || !isVisible() || !theme::motion()) return setWindowOpacity(want);
    if (qAbs(windowOpacity() - want) < .004) return;
    fadeAnim_->setDuration(motion::ms(motion::FAST));
    fadeAnim_->setStartValue(windowOpacity());
    fadeAnim_->setEndValue(want);
    fadeAnim_->start();
}

void MainWindow::refreshWindowButtons() {
    opacityBtn_->setToolTip(QString("Window opacity: %1 %").arg(opacity_));
    theme::setButtonIcon(opacityBtn_, "opacity", opacity_ < 100 ? theme::Tint::Accent : theme::Tint::Auto);
    pin_->setChecked(onTop_);
    theme::setButtonIcon(pin_, onTop_ ? "pinned" : "pin");
    pin_->setToolTip(theme::tip(onTop_ ? "Always on top: on" : "Always on top", "Ctrl+Alt+T"));
    const bool docked = dock_->corner() != Corner::None;
    cornerBtn_->setChecked(docked);
    cornerBtn_->setToolTip(docked ? "Fitted to a corner: " + dock_->sizeLabel() : QString("Fit to a corner"));
    if (docked && dock_->sizeKey() == "fit") fitTimer_.start();
    else fitTimer_.stop();
    if (aOnTop_) {
        aOnTop_->setChecked(onTop_);
        aFade_->setChecked(fade_);
        aThrough_->setChecked(through_);
        aMagnet_->setChecked(dock_->magnet());
        aGap_->setChecked(dock_->gap());
    }
    if (opacityPopup_ && opacityPopup_->isVisible()) opacityPopup_->setState(opacity_, fade_);
}

void MainWindow::updateCompact() {
    const bool small = width() < 640 || height() < 420;
    const bool on = compactMode_ == 1 || (compactMode_ == 0 && small);
    bar_->setVisible(showMenu_ && !on);
    statusBar()->setVisible(showStatus_ && !on);
    findBtn_->setVisible(width() > 460);
    plus_->setVisible(width() > 400);
    max_->setVisible(width() > 400);
    min_->setVisible(width() > 320);
    for (auto* b : {findBtn_, opacityBtn_, pin_, cornerBtn_}) b->setFixedWidth(on ? 28 : 32);
    for (auto* b : {min_, max_, close_}) b->setFixedWidth(on ? 38 : 46);
    if (on != compact_) {
        compact_ = on;
        for (auto* p : std::as_const(pages_)) p->setCompact(on);
        refreshActions();
        refreshIde();
    }
    placeSideOverlay();
    placeThroughNote();
}

void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    updateCompact();
}

// The title bar is ours: Windows keeps its frame, shadow, snapping and animations, but gives us its caption's space.
void MainWindow::applyFrame() {
    auto* nw = windowHandle() ? windowHandle()->nativeInterface<QNativeInterface::Private::QWindowsWindow>() : nullptr;
    if (!nw) return;
    const UINT dpi = GetDpiForWindow(reinterpret_cast<HWND>(winId()));
    RECT r{};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    const QMargins want = isFullScreen() || toFull_ ? QMargins() : QMargins(0, int(r.top), 0, 0);  // r.top is negative
    setFrame(want);
    const int beyond = isMaximized() ? qRound((-r.top - GetSystemMetricsForDpi(SM_CYCAPTION, dpi)) / devicePixelRatioF()) : 0;
    topPad_->setFixedHeight(qMax(0, beyond));
    theme::setButtonIcon(max_, isMaximized() ? "restore" : "max");
}

void MainWindow::setFrame(const QMargins& margins) {
    auto* nw = windowHandle() ? windowHandle()->nativeInterface<QNativeInterface::Private::QWindowsWindow>() : nullptr;
    if (!nw) return;
    if (nw->customMargins() == margins) {
        framed_ = true;  // it started in full screen
        return;
    }
    // Qt makes the window smaller or bigger by the difference. It is as big as it should be already,
    // except the first time, when what is inside should get the size
    keepRect_ = framed_;
    nw->setCustomMargins(margins);
    keepRect_ = false;
    framed_ = true;
}

void MainWindow::toggleFullScreen() {
    if (!isFullScreen()) {
        maxBefore_ = isMaximized();
        // the frame goes first: with it the window would be higher than the screen, and Qt wouldn't take it for full
        toFull_ = true;
        setFrame({});
        showFullScreen();
        toFull_ = false;
    } else if (maxBefore_) {
        showMaximized();
    } else {
        showNormal();
    }
}

bool MainWindow::isCaption(const QPoint& local) const {
    QWidget* c = const_cast<MainWindow*>(this)->childAt(local);
    if (c == title_ || c == topPad_) return true;
    if (c == tabs_) return tabs_->tabAt(tabs_->mapFrom(const_cast<MainWindow*>(this), local)) < 0;
    return false;
}

void MainWindow::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    if (!firstShow_) return;
    firstShow_ = false;
    applyFrame();
    updateCompact();
    applyOpacity();
    if (onTop_) setOnTop(true);
    QTimer::singleShot(0, dock_, &CornerDock::refit);
}

void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::ActivationChange) {
        QTimer::singleShot(0, this, [this] {
            applyOpacity();
            if (!isActiveWindow() && autosave_ == "focus" && !QApplication::activeModalWidget()) autosaveNow(true);
            if (isActiveWindow()) {
                AppCore::get()->activated(this);
                checkDisk();
                git_->refresh();
            }
        });
    } else if (e->type() == QEvent::WindowStateChange && !firstShow_) {
        applyFrame();
        QTimer::singleShot(0, this, [this] {
            applyFrame();
            updateCompact();
            dock_->refit();
        });
        // going in and out of full screen takes the window out of the topmost ones, sometimes a little later
        for (int ms : {0, 40, 120, 250, 450})
            QTimer::singleShot(ms, this, [this] {
                if (onTop_ && !winapi::isTopmost(winId())) winapi::setTopmost(winId(), true);
            });
    }
}

bool MainWindow::nativeEvent(const QByteArray&, void* message, qintptr* result) {
    const MSG* m = static_cast<MSG*>(message);
    dock_->handleNative(message);
    if (m->message == WM_SETTINGCHANGE && m->wParam == SPI_SETCLIENTAREAANIMATION) QTimer::singleShot(0, this, [] { motion::refresh(); });
    if (m->message == WM_SETTINGCHANGE && m->wParam == SPI_SETHIGHCONTRAST) QTimer::singleShot(0, this, [] { access::apply(); });
    auto overMax = [this](const QPoint& local) { return max_->isVisible() && QRect(max_->mapTo(this, QPoint(0, 0)), max_->size()).contains(local); };
    auto hot = [this](bool on) {
        if (max_->property("hot").toBool() == on) return;
        max_->setProperty("hot", on);
        max_->style()->unpolish(max_);
        max_->style()->polish(max_);
        max_->update();
    };
    switch (m->message) {
    case WM_NCHITTEST: {
        if (isFullScreen()) break;
        POINT at{GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam)};
        ScreenToClient(m->hwnd, &at);
        const QPoint local = (QPointF(at.x, at.y) / devicePixelRatioF()).toPoint();
        if (!rect().contains(local)) break;  // the resize borders are Windows' business
        if (!isMaximized() && local.y() < 5) {
            *result = local.x() < 10 ? HTTOPLEFT : local.x() > width() - 10 ? HTTOPRIGHT : HTTOP;
            return true;
        }
        if (overMax(local)) {  // Windows 11 shows its snap layouts for this
            *result = HTMAXBUTTON;
            return true;
        }
        if (isCaption(local)) {
            *result = HTCAPTION;
            return true;
        }
        break;
    }
    case WM_NCMOUSEMOVE: hot(m->wParam == HTMAXBUTTON); break;
    case WM_NCMOUSELEAVE:
    case WM_MOUSEMOVE: hot(false); break;
    case WM_NCLBUTTONDOWN:
        if (m->wParam == HTMAXBUTTON) {
            *result = 0;
            return true;
        }
        break;
    case WM_NCLBUTTONUP:
        if (m->wParam == HTMAXBUTTON) {
            hot(false);
            isMaximized() ? showNormal() : showMaximized();
            *result = 0;
            return true;
        }
        break;
    case WM_WINDOWPOSCHANGING:
        if (keepRect_) reinterpret_cast<WINDOWPOS*>(m->lParam)->flags |= SWP_NOSIZE | SWP_NOMOVE;
        break;
    case WM_DPICHANGED: QTimer::singleShot(0, this, &MainWindow::applyFrame); break;
    case WM_WINDOWPOSCHANGED:
        // whatever took the window out of the topmost ones (full screen does, at times): back in at once
        if (onTop_ && !(GetWindowLongW(m->hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST))
            QTimer::singleShot(0, this, [this] {
                if (onTop_ && !isMinimized() && !winapi::isTopmost(winId())) winapi::setTopmost(winId(), true);
            });
        break;
    default: break;
    }
    return false;
}

bool MainWindow::eventFilter(QObject* o, QEvent* e) {
    if (debugBar_ && o == paneL_ && e->type() == QEvent::Resize) debugBar_->place();
    switch (e->type()) {
    case QEvent::MouseButtonRelease:
        if (o == tabs_ && static_cast<QMouseEvent*>(e)->button() == Qt::MiddleButton) {
            const int i = tabs_->tabAt(static_cast<QMouseEvent*>(e)->position().toPoint());
            if (i >= 0) closePage(pages_[i]);
            return true;
        }
        break;
    case QEvent::Wheel:
        if (o == opacityBtn_) {
            setOpacityPercent(opacity_ + (static_cast<QWheelEvent*>(e)->angleDelta().y() > 0 ? 5 : -5));
            return true;
        }
        break;
    case QEvent::KeyPress:
        lastUse_ = QDateTime::currentDateTime();
        altAlone_ = static_cast<QKeyEvent*>(e)->key() == Qt::Key_Alt && isActiveWindow() && !QApplication::activePopupWidget();
        break;
    case QEvent::MouseButtonPress:
        altAlone_ = false;
        lastUse_ = QDateTime::currentDateTime();
        break;
    case QEvent::KeyRelease:
        // Alt on its own shows and hides the menus
        if (altAlone_ && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Alt && o == windowHandle()) {
            altAlone_ = false;
            if (!compact_ && !showMenu_) {
                bar_->setVisible(!bar_->isVisible());
                return true;
            }
        }
        break;
    default: break;
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (!e->mimeData()->hasUrls()) return;
    e->acceptProposedAction();
    drop_->show(true, int(e->mimeData()->urls().size()));
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent*) { drop_->show(false); }

void MainWindow::dropEvent(QDropEvent* e) {
    drop_->show(false);
    QStringList files;
    for (auto& u : e->mimeData()->urls())
        if (u.isLocalFile()) files << u.toLocalFile();
    e->acceptProposedAction();
    QTimer::singleShot(0, this, [this, files] { openFiles(files); });
}

void MainWindow::bringToFront() {
    if (isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized);  // maximized again, if it was
    show();
    raise();
    activateWindow();
    winapi::forceForeground(winId());
}

void MainWindow::closeEvent(QCloseEvent* e) {
    finishEditing();
    AppCore* core = AppCore::get();
    const bool last = core->windows().size() <= 1;
    if (last && (core->keepsRunning() || !core->stickies().isEmpty()) && !core->quitting() && core->trayUsable()) {
        // still there, next to the clock
        saveSession();
        saveSettings();
        hide();
        if (!core->keepsRunning() && !qs_->value("sticky/told", false).toBool()) {
            qs_->setValue("sticky/told", true);
            core->notify("Freepad", tx("Freepad stays next to the clock for the sticky notes."));
        }
        if (startWith_ == "start") showStart();  // the tabs stay next to it
        return e->ignore();
    }
    // unsaved tabs come back next time; if they can't be kept (that is switched off, or other windows stay), ask about each
    if (!closingAll_ && (!last || !restore_ || !saveSession())) {
        const auto all = pages_;
        closing_ = true;
        for (auto* p : all)
            if (p->isModified() && !closePage(p)) {
                closing_ = false;
                return e->ignore();
            }
        if (last) saveSession();
    }
    closing_ = true;
    if (through_) setClickThrough(false);
    saveSettings();
    core->remove(this);
    if (!last && !core->quitting()) core->saveSession();
    if (core->windows().isEmpty()) core->dropStickies();
    if (core->windows().isEmpty() && qApp->property("main").toBool()) QTimer::singleShot(0, qApp, &QCoreApplication::quit);
    for (auto* x : bottom_->terminals()) x->stop();
    e->accept();
}

// ---------------------------------------------------------------- session and settings
void MainWindow::openSettings(const QString& page) {
    SettingsDialog d(this, page);
    d.exec();
    saveSettings();
    // a language server may have been set up meanwhile
    tools::forget();
}

bool MainWindow::saveSession() { return AppCore::get()->saveSession(); }

QJsonObject MainWindow::sessionState(const QString& dir, QSet<QString>* used, bool* ok) {
    QJsonArray tabs;
    for (auto* p : std::as_const(pages_)) {
        p->savedRevision = p->revision;
        if (p->isBlank() || p->twinOf()) continue;
        QJsonObject o = p->state(dir);
        if (o.isEmpty()) continue;
        o["uid"] = p->uid();
        o["name"] = p->untitledName();
        if (p == currentPage()) o["current"] = true;
        if (onRight(p)) o["right"] = true;
        if (p->pinned) o["pinned"] = true;
        if (o.contains("failed")) *ok = false;
        if (o.contains("buffer")) used->insert(o["buffer"].toString());
        if (o.contains("base")) used->insert(o["base"].toString());
        tabs.append(o);
    }
    QJsonObject root{{"tabs", tabs}, {"folder", folder_}};
    if (extra_) {
        root["geometry"] = QString::fromLatin1(saveGeometry().toBase64());
        root["onTop"] = onTop_;
        root["opacity"] = opacity_;
    }
    return root;
}

QJsonObject MainWindow::readSession() {
    QByteArray data;
    if (!textio::readFile(dataDir() + "/session/session.json", &data, nullptr)) return {};
    return QJsonDocument::fromJson(data).object();
}

void MainWindow::restoreSession(bool everything) {
    const QString dir = dataDir() + "/session";
    QJsonObject root = readSession();
    if (everything) {  // what waited as well
        QJsonArray tabs = root["tabs"].toArray();
        for (const auto& v : root["waiting"].toArray()) tabs.append(v);
        root["tabs"] = tabs;
    } else {
        AppCore::get()->loadWaiting({{"waiting", root["waiting"]}});
    }
    restoreState(root, dir);
    if (!root["more"].toArray().isEmpty()) QTimer::singleShot(0, this, [dir, root] { AppCore::get()->restoreMore(dir, root["more"].toArray()); });
}

Page* MainWindow::restoreTab(const QJsonObject& o, const QString& dir) {
    const QString path = o["path"].toString();
    if (!o.contains("buffer") && (path.isEmpty() || !QFileInfo::exists(path))) return nullptr;  // gone since
    const QString kind = o["kind"].toString();
    Page* p = kind == "board" ? static_cast<Page*>(new BoardPage) : kind == "pdf" ? static_cast<Page*>(new PdfPage) : new TextPage;
    if (!o["uid"].toString().isEmpty()) p->setUid(o["uid"].toString());
    p->setUntitledName(o["name"].toString().isEmpty() ? freshName(tx("Untitled")) : o["name"].toString());
    if (o["right"].toBool()) right_.insert(p);
    p->pinned = o["pinned"].toBool();
    addPage(p, false);
    p->restore(o, dir);
    p->savedRevision = p->revision;
    refreshTab(p);
    return p;
}

bool MainWindow::bringBack(const QString& uid) {
    AppCore* core = AppCore::get();
    QJsonObject o;
    for (const auto& v : core->waiting())
        if (v.toObject()["uid"].toString() == uid) o = v.toObject();
    if (o.isEmpty()) {
        fillStart();  // another window has it by now
        return false;
    }
    Page* same = nullptr;
    if (const QString path = o["path"].toString(); !path.isEmpty())
        for (auto* p : std::as_const(pages_))
            if (!p->path().isEmpty() && !p->twinOf() && QFileInfo(p->path()) == QFileInfo(path)) same = p;
    if (same && same->isModified()) {  // two versions of the same file can't both go on
        tabs_->setCurrentIndex(indexOf(same));
        notify(tx("%1 is open with other changes. Save or close it first.").arg(same->title()), "warning");
        return false;
    }
    o.remove("right");
    Page* p = restoreTab(o, dataDir() + "/session");
    if (!p) return false;
    core->takeWaiting(uid);
    if (stackOf(p)->indexOf(p) < 0) stackOf(p)->addWidget(p);
    tabs_->setCurrentIndex(indexOf(p));
    if (same) dropPage(same);
    removeSpareStart();
    pageChanged();
    p->setFocus();
    saveSession();
    for (auto* w : core->windows()) w->fillStart();
    return true;
}

void MainWindow::setPinned(Page* p, bool on) {
    const int i = indexOf(p);
    if (i < 0 || p->pinned == on || p->kind() == Page::Start) return;
    p->pinned = on;
    int to = 0;
    for (auto* q : std::as_const(pages_)) to += q->pinned && q != p;
    if (to != i) tabs_->moveTab(i, to);
    refreshTab(p);
    p->savedRevision = p->revision - 1;  // the session should know
}

// pinned tabs are there from the beginning
void MainWindow::bringPinned() {
    AppCore* core = AppCore::get();
    QStringList ids;
    for (const auto& v : core->waiting())
        if (v.toObject()["pinned"].toBool()) ids << v.toObject()["uid"].toString();
    for (auto& id : std::as_const(ids)) {
        QJsonObject o = core->takeWaiting(id);
        o.remove("right");
        restoreTab(o, dataDir() + "/session");
    }
    for (auto* p : std::as_const(pages_))
        if (stackOf(p)->indexOf(p) < 0) stackOf(p)->addWidget(p);
}

void MainWindow::bringBackAll() {
    AppCore* core = AppCore::get();
    const QString folder = core->waitingFolder(), dir = dataDir() + "/session";
    if (!folder.isEmpty() && folder_.isEmpty() && QFileInfo(folder).isDir()) {
        const bool side = sideShown_;
        const QString which = sideWhich_;
        openFolder(folder);
        sideShown_ = side;
        sideWhich_ = which;
    }
    Page* current = nullptr;
    for (const auto& v : core->takeAllWaiting()) {
        QJsonObject o = v.toObject();
        const QString path = o["path"].toString();
        Page* same = nullptr;
        for (auto* p : std::as_const(pages_))
            if (!path.isEmpty() && !p->path().isEmpty() && QFileInfo(p->path()) == QFileInfo(path)) same = p;
        if (same && !o.contains("buffer")) continue;  // it is here already
        const bool replaces = same && !same->isModified();
        if (same && !replaces) o["path"] = QString();  // other changes to the same file: as a note of its own
        Page* p = restoreTab(o, dir);
        if (p && replaces) dropPage(same);
        if (p && (o["current"].toBool() || !current)) current = p;
    }
    if (right_.size() == pages_.size()) right_.clear();
    for (auto* p : std::as_const(pages_))
        if (stackOf(p)->indexOf(p) < 0) stackOf(p)->addWidget(p);
    for (auto* w : core->windows()) w->fillStart();
    if (!current) return notify("There are no tabs from last time.");  // gone since, all of them
    tabs_->setCurrentIndex(indexOf(current));
    removeSpareStart();
    if (right_.size() == pages_.size()) right_.clear();
    pageChanged();
    current->setFocus();
    saveSession();
}

void MainWindow::fillStart() {
    auto* s = qobject_cast<WelcomePage*>(currentPage());
    if (!s) return;
    s->setWaiting(AppCore::get()->unsavedWaiting(), AppCore::get()->waitingNames());
    s->setRecent(qs_->value("recent").toStringList(), qs_->value("recentFolders").toStringList());
}

void MainWindow::restoreState(const QJsonObject& root, const QString& dir) {
    if (extra_) {
        const QByteArray geo = QByteArray::fromBase64(root["geometry"].toString().toLatin1());
        if (!geo.isEmpty()) restoreGeometry(geo);
        onTop_ = root["onTop"].toBool();
        opacity_ = qBound(10, root["opacity"].toInt(100), 100);
    }
    const QString folder = root["folder"].toString();
    if (!folder.isEmpty() && QFileInfo(folder).isDir()) {
        const bool side = sideShown_;
        const QString which = sideWhich_;
        openFolder(folder);
        sideShown_ = side;
        sideWhich_ = which;
    }
    Page* current = nullptr;
    for (const auto& v : root["tabs"].toArray())
        if (Page* p = restoreTab(v.toObject(), dir); p && v.toObject()["current"].toBool()) current = p;
    if (right_.size() == pages_.size()) right_.clear();  // never an empty left side
    for (auto* p : std::as_const(pages_))
        if (stackOf(p)->indexOf(p) < 0) stackOf(p)->addWidget(p);
    if (current) tabs_->setCurrentIndex(indexOf(current));
    if (extra_ && pages_.isEmpty()) showStart();
    pageChanged();
}

void MainWindow::loadSettings() {
    const QByteArray geo = qs_->value("geometry").toByteArray();
    if (!geo.isEmpty()) restoreGeometry(geo);
    onTop_ = qs_->value("onTop", false).toBool();
    opacity_ = qBound(10, qs_->value("opacity", 100).toInt(), 100);
    fade_ = qs_->value("fade", false).toBool();
    showStatus_ = qs_->value("status", true).toBool();
    showMenu_ = qs_->value("menu", false).toBool();
    restore_ = qs_->value("restore", true).toBool();
    startWith_ = qs_->value("startWith", "start").toString();
    compactMode_ = qBound(0, qs_->value("compact", 0).toInt(), 2);
    throughOpacity_ = qBound(10, qs_->value("throughOpacity", 70).toInt(), 95);
    autosave_ = qs_->value("autosave", "off").toString();
    sideShown_ = qs_->value("ide/side", true).toBool();
    sideWhich_ = qs_->value("ide/panel", "files").toString();
    bottomShown_ = qs_->value("ide/bottom", false).toBool();
    if (qs_->contains("ide/hsplit") && hsplit_->restoreState(qs_->value("ide/hsplit").toByteArray()) && hsplit_->sizes().value(0) > 60) sideWidth_ = hsplit_->sizes()[0];
    if (qs_->contains("ide/vsplit")) vsplit_->restoreState(qs_->value("ide/vsplit").toByteArray());
    Terminal::shell = qs_->value("ide/shell").toString();
    dock_->load(*qs_);
    Editor::Look& l = Editor::look;
    l.noteFont = qs_->value("note/font", "Consolas").toString();
    l.noteSize = qBound(5.0, qs_->value("note/size", 11.0).toDouble(), 96.0);
    l.codeFont = qs_->value("code/font", theme::monoFamily()).toString();
    l.codeSize = qBound(5.0, qs_->value("code/size", 10.5).toDouble(), 96.0);
    l.tab = qBound(1, qs_->value("code/tab", 4).toInt(), 16);
    auto flag = [this](const char* k, bool* v, bool def) { *v = qs_->value(QLatin1String(k), def).toBool(); };
    flag("code/spaces", &l.spaces, true);
    flag("code/pairs", &l.pairs, true);
    flag("code/complete", &l.complete, true);
    flag("code/guides", &l.guides, true);
    flag("code/whitespace", &l.whitespace, false);
    flag("code/numbers", &l.lineNumbers, true);
    flag("code/minimap", &l.minimap, true);
    flag("code/folding", &l.folding, true);
    flag("code/hover", &l.hover, true);
    flag("note/numbers", &l.noteLineNumbers, false);
    flag("write/spelling", &l.spelling, true);
    flag("write/spellCode", &l.spellCode, false);
    flag("write/autocorrect", &l.autocorrect, true);
    flag("write/links", &l.links, true);
    l.math = qBound(0, qs_->value("math/show", 2).toInt(), 2);
    flag("math/degrees", &l.mathDegrees, false);
    l.handwriting = qBound(0, qs_->value("math/handwriting", 2).toInt(), 2);
    l.mathDigits = qBound(1, qs_->value("math/digits", 6).toInt(), 15);
    flag("code/sticky", &l.sticky, true);
    flag("code/swatches", &l.swatches, true);
    flag("code/inlays", &l.inlays, true);
    flag("code/semantic", &l.semantic, true);
    flag("code/blame", &l.blame, false);
    flag("code/formatOnSave", &l.formatOnSave, false);
    spell::setLanguages(qs_->value("write/languages").toStringList());
    BoardPage::loadOptions(*qs_);
    PdfPage::loadOptions(*qs_);
}

void MainWindow::saveSettings() {
    if (extra_ && AppCore::get()->windows().size() > 1) return qs_->sync();  // the first window's are kept
    if (dock_->corner() == Corner::None) qs_->setValue("geometry", saveGeometry());
    qs_->setValue("onTop", onTop_);
    qs_->setValue("opacity", opacity_);
    qs_->setValue("fade", fade_);
    qs_->setValue("status", showStatus_);
    qs_->setValue("menu", showMenu_);
    qs_->setValue("restore", restore_);
    qs_->setValue("startWith", startWith_);
    qs_->setValue("compact", compactMode_);
    qs_->setValue("throughOpacity", throughOpacity_);
    qs_->setValue("autosave", autosave_);
    qs_->setValue("ide/side", sideOverlay_ ? sideWide_ : sideShown_);
    if (!sideOverlay_ && ide_ && sideShown_) qs_->setValue("ide/hsplit", hsplit_->saveState());
    qs_->setValue("ide/panel", sideWhich_);
    if (ide_ && bottomShown_) qs_->setValue("ide/vsplit", vsplit_->saveState());
    qs_->setValue("ide/shell", Terminal::shell);
    dock_->save(*qs_);
    const Editor::Look& l = Editor::look;
    qs_->setValue("note/font", l.noteFont);
    qs_->setValue("note/size", l.noteSize);
    qs_->setValue("code/font", l.codeFont);
    qs_->setValue("code/size", l.codeSize);
    qs_->setValue("code/tab", l.tab);
    qs_->setValue("code/spaces", l.spaces);
    qs_->setValue("code/pairs", l.pairs);
    qs_->setValue("code/complete", l.complete);
    qs_->setValue("code/guides", l.guides);
    qs_->setValue("code/whitespace", l.whitespace);
    qs_->setValue("code/numbers", l.lineNumbers);
    qs_->setValue("code/minimap", l.minimap);
    qs_->setValue("code/folding", l.folding);
    qs_->setValue("code/hover", l.hover);
    qs_->setValue("code/swatches", l.swatches);
    qs_->setValue("note/numbers", l.noteLineNumbers);
    qs_->setValue("write/spelling", l.spelling);
    qs_->setValue("write/spellCode", l.spellCode);
    qs_->setValue("write/autocorrect", l.autocorrect);
    qs_->setValue("write/links", l.links);
    qs_->setValue("math/show", l.math);
    qs_->setValue("math/degrees", l.mathDegrees);
    qs_->setValue("math/handwriting", l.handwriting);
    qs_->setValue("math/digits", l.mathDigits);
    qs_->setValue("code/sticky", l.sticky);
    qs_->setValue("code/inlays", l.inlays);
    qs_->setValue("code/semantic", l.semantic);
    qs_->setValue("code/blame", l.blame);
    qs_->setValue("code/formatOnSave", l.formatOnSave);
    BoardPage::saveOptions(*qs_);
    PdfPage::saveOptions(*qs_);
    qs_->sync();
}

void MainWindow::applyLook() {
    for (auto* p : std::as_const(pages_))
        if (auto* x = qobject_cast<TextPage*>(p)) x->editor()->applyLook();
    refreshMath();
}

void MainWindow::refreshMath() {
    for (auto* w : AppCore::get()->windows())
        for (auto* p : std::as_const(w->pages_))
            if (auto* x = qobject_cast<TextPage*>(p)) x->math()->refresh();
            else if (auto* b = qobject_cast<BoardPage*>(p)) b->math()->refresh();
}

void MainWindow::solveMath() {
    if (auto* p = textPage(); p && p->math()->solve()) return;
    if (auto* b = qobject_cast<BoardPage*>(currentPage()); b && b->math()->solve()) return;
    openPalette("=");
}

// "=" in the palette: a calculator
QVector<PaletteItem> MainWindow::calculate(const QString& problem) {
    QVector<PaletteItem> out;
    cas::Engine e;
    e.options = NoteMath::options();
    e.budget = 400'000;
    if (auto* p = textPage()) e.names = p->math()->names();
    const cas::Answer a = e.answer(problem);
    if (!a.ok) {
        PaletteItem i;
        i.icon = theme::icon("math", theme::Tint::Dim);
        i.title = MathCard::errorText(a.error);
        out << i;
        return out;
    }
    auto add = [&](const QString& title, const QString& detail, const QString& icon, std::function<void()> f) {
        PaletteItem i;
        i.icon = theme::icon(icon, theme::Tint::Accent);
        i.title = title;
        i.detail = detail;
        i.act = std::move(f);
        out << i;
    };
    auto copy = [this](const QString& s) {
        return [this, s] {
            QGuiApplication::clipboard()->setText(s);
            notify("Copied", "copy");
        };
    };
    const bool value = a.kind == "value" || a.kind == "convert";
    add(value && a.exact && !a.text.contains(QStringLiteral("≈")) ? "= " + a.text : a.text, tx("Enter copies it"), "math", copy(value ? a.fill : a.text));
    for (int i = 1; i < a.results.size() && i < 7; ++i) {
        const QString s = cas::plain(a.results[i].math, e.options);
        add(s, tx(a.results[i].label), "copy", copy(s));
    }
    auto card = [this, problem, o = e.options, names = e.names](bool steps) {
        return [this, problem, o, names, steps] {
            auto* c = new MathCard(this);
            MathCard::Ask ask;
            ask.problem = problem;
            ask.options = o;
            ask.names = [names] { return names; };
            if (steps) MathCard::remember(true);
            c->open(ask, QRect(mapToGlobal(QPoint(qMax(0, (width() - 440) / 2), 70)), QSize(440, 1)));
        };
    };
    if (!a.steps.isEmpty()) add(tx("Show the steps"), {}, "bullets", card(true));
    else if (!a.curves.isEmpty()) add(tx("Show the graph"), {}, "math", card(false));
    return out;
}
