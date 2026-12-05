#include "appcore.h"

#include <QProcess>

#include "access.h"
#include "ai.h"
#include "updates.h"
#include "version.h"
#include "speech.h"
#include "translator.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QUuid>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "i18n.h"
#include "mainwindow.h"
#include "math/formulamodel.h"
#include "math/screenbox.h"
#include "notes.h"
#include "page.h"
#include "reminders.h"
#include "screendraw.h"
#include "ide/editor.h"
#include "stickynote.h"
#include "textpage.h"
#include "textio.h"
#include "theme.h"

namespace {
AppCore* core = nullptr;
const char* RUN_KEY = R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run)";

// Earlier versions had other names: take their settings and unsaved tabs along, once.
void migrate(QSettings* to, const QString& dir) {
    if (to->value("migrated").toBool()) return;
    to->setValue("migrated", true);
    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    for (const char* n : {"EGFreepad", "EGNotepad"}) {  // the newest first
        const QString name = QString::fromLatin1(n);
        QSettings from(name, name);
        if (!to->contains("opacity"))
            for (const QString& k : from.allKeys())
                if (k != "migrated") to->setValue(k, from.value(k));
        const QString old = data + "/" + name + "/session";
        if (QFileInfo::exists(old + "/session.json") && !QFileInfo::exists(dir + "/session/session.json"))
            for (const QString& f : QDir(old).entryList(QDir::Files)) QFile::copy(old + "/" + f, dir + "/session/" + f);
        // syntax files somebody added
        if (QDir(data + "/" + name + "/syntax").exists() && !QDir(dir + "/syntax").exists()) {
            QDir().mkpath(dir + "/syntax");
            for (const QString& f : QDir(data + "/" + name + "/syntax").entryList(QDir::Files)) QFile::copy(data + "/" + name + "/syntax/" + f, dir + "/syntax/" + f);
        }
    }
}

bool winKey(const QKeySequence& k, UINT* mods, UINT* vk) {
    if (k.isEmpty()) return false;
    const QKeyCombination c = k[0];
    const auto m = c.keyboardModifiers();
    *mods = (m & Qt::ControlModifier ? MOD_CONTROL : 0) | (m & Qt::AltModifier ? MOD_ALT : 0) | (m & Qt::ShiftModifier ? MOD_SHIFT : 0) | (m & Qt::MetaModifier ? MOD_WIN : 0);
    const int key = c.key();
    if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)) *vk = UINT(key);
    else if (key >= Qt::Key_F1 && key <= Qt::Key_F24) *vk = UINT(VK_F1 + key - Qt::Key_F1);
    else {
        static const QHash<int, UINT> m2 = {{Qt::Key_Space, VK_SPACE}, {Qt::Key_Tab, VK_TAB}, {Qt::Key_Return, VK_RETURN}, {Qt::Key_Escape, VK_ESCAPE}, {Qt::Key_Insert, VK_INSERT}, {Qt::Key_Delete, VK_DELETE},
                                            {Qt::Key_Home, VK_HOME}, {Qt::Key_End, VK_END}, {Qt::Key_PageUp, VK_PRIOR}, {Qt::Key_PageDown, VK_NEXT}, {Qt::Key_Left, VK_LEFT}, {Qt::Key_Right, VK_RIGHT},
                                            {Qt::Key_Up, VK_UP}, {Qt::Key_Down, VK_DOWN}, {Qt::Key_Pause, VK_PAUSE}, {Qt::Key_ScrollLock, VK_SCROLL}};
        if (m2.contains(key)) *vk = m2[key];
        else {
            const SHORT s = key < 0x10000 ? VkKeyScanW(WCHAR(key)) : SHORT(-1);
            if (s == -1) return false;
            *vk = LOBYTE(s);
        }
    }
    // a bare letter would be taken away from every other program
    return *mods & (MOD_CONTROL | MOD_ALT | MOD_WIN) || (*vk >= VK_F1 && *vk <= VK_F24) || *vk == VK_PAUSE || *vk == VK_SCROLL;
}
}  // namespace

AppCore* AppCore::get() {
    if (!core) core = new AppCore;
    return core;
}

bool AppCore::exists() { return core != nullptr; }

void AppCore::drop() {
    delete core;
    core = nullptr;
}

QString AppCore::dataDir() {
    QString d = qEnvironmentVariable("FREEPAD_DATA");  // the tests keep their own
    if (d.isEmpty()) d = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Freepad";
    QDir().mkpath(d + "/session");
    return d;
}

QString AppCore::tempFolder() { return QDir::tempPath() + "/Freepad"; }

void AppCore::tidyTemp() {
    // what a tab reads or runs from there stays, however old, also a tab that waits on the start page
    QSet<QString> used;
    auto use = [&used](const QString& path) {
        if (!path.isEmpty()) used << QFileInfo(path).absoluteFilePath().toLower();
    };
    for (auto* w : windows_)
        for (Page* p : w->pages()) {
            use(p->path());
            if (auto* t = qobject_cast<TextPage*>(p)) use(t->servicePath());
        }
    for (const auto& v : waiting_) use(v.toObject()["path"].toString());
    const QDateTime old = QDateTime::currentDateTime().addDays(-1);
    for (const QFileInfo& f : QDir(tempFolder()).entryInfoList(QDir::Files | QDir::Dirs | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
        if (f.lastModified() >= old || used.contains(f.absoluteFilePath().toLower())) continue;
        if (f.isDir()) QDir(f.absoluteFilePath()).removeRecursively();
        else QFile::remove(f.absoluteFilePath());  // a program that still runs can't be removed
    }
}

AppCore::AppCore() {
    const bool own = qEnvironmentVariableIsSet("FREEPAD_DATA");
    qs_ = own ? new QSettings(dataDir() + "/settings.ini", QSettings::IniFormat, this) : new QSettings("Freepad", "Freepad", this);
    if (!own) migrate(qs_, dataDir());
    i18n::setFolder(dataDir() + "/lang");
    i18n::set(qs_->value("language").toString());
    Translator::install();
    access::load(qs_);
    ai::load(qs_);
    access::installInterfaces();
    access::apply();
    formulamodel::setFolder(dataDir() + "/formula");
    trayOn_ = qs_->value("tray", !own).toBool();
    keep_ = qs_->value("keepRunning", false).toBool();
    auto hot = [this, own](const char* id, const char* title, const char* def, bool always) {
        Hotkey h;
        h.id = QLatin1String(id);
        h.title = QLatin1String(title);
        h.def = QKeySequence(QLatin1String(def));
        h.keys = QKeySequence(qs_->value("hotkeys/" + h.id, QLatin1String(def)).toString());
        h.on = qs_->value("hotkeys/" + h.id + "On", !own).toBool();
        h.always = always;
        h.number = 0x46F0 + int(hot_.size());
        hot_ << h;
    };
    hot("show", "Show or hide Freepad", "Ctrl+Alt+Shift+F", true);
    hot("note", "New note", "Ctrl+Alt+Shift+N", true);
    hot("board", "New whiteboard", "Ctrl+Alt+Shift+B", true);
    hot("through", "Let clicks through, on and off", "Ctrl+Alt+Shift+X", false);
    hot("top", "Always on top, on and off", "", true);
    hot("math", "Read math on the screen", "Ctrl+Alt+Shift+M", true);
    hot("draw", "Draw on the screen", "Ctrl+Alt+Shift+D", true);
    hot("sticky", "New sticky note", "Ctrl+Alt+Shift+K", true);
    hot("words", "Copy text from the screen", "Ctrl+Alt+Shift+T", true);
    QCoreApplication::instance()->installNativeEventFilter(this);
    registerKeys();
    QTimer::singleShot(0, this, [this] {
        if (trayOn_) buildTray();
        reminders()->check();
        if (qs_->value("updates/auto", false).toBool()) QTimer::singleShot(15000, this, [this] { updates()->checkDaily(); });
    });
}

AppCore::~AppCore() {
    dropStickies();
    QCoreApplication::instance()->removeNativeEventFilter(this);
    for (auto& h : hot_) release(h);
    delete icon_;
    delete menu_;
}

// ---------------------------------------------------------------- windows
MainWindow* AppCore::front() const {
    if (last_ && windows_.contains(last_)) return last_;
    return windows_.isEmpty() ? nullptr : windows_.first();
}

void AppCore::add(MainWindow* w) {
    if (!windows_.contains(w)) windows_ << w;
    if (!last_) last_ = w;
}

void AppCore::remove(MainWindow* w) {
    windows_.removeAll(w);
    if (last_ == w) last_ = windows_.isEmpty() ? nullptr : windows_.last();
}

void AppCore::activated(MainWindow* w) { last_ = w; }

MainWindow* AppCore::newWindow() {
    MainWindow* from = front();
    auto* w = new MainWindow({}, true);
    w->setAttribute(Qt::WA_DeleteOnClose);
    if (from) {
        w->resize(from->isMaximized() ? QSize(1000, 680) : from->size());
        w->move(from->pos() + QPoint(36, 36));
    }
    w->show();
    return w;
}

void AppCore::quit() {
    quitting_ = true;
    const auto all = windows_;
    for (auto* w : all) w->finishEditing();
    bool asked = true;
    if (!all.isEmpty() && all.first()->restores()) asked = !saveSession();
    for (auto* w : all) {
        w->setClosingAll(!asked);
        if (windows_.contains(w) && !w->close()) {
            quitting_ = false;
            for (auto* x : all)
                if (windows_.contains(x)) x->setClosingAll(false);
            return;
        }
    }
    dropStickies();
    if (qApp->property("main").toBool()) QCoreApplication::quit();
}

void AppCore::restart() {
    const QString exe = QCoreApplication::applicationFilePath();
    const QStringList args{QString("--after=%1").arg(QCoreApplication::applicationPid()), "--restore"};  // in the middle of something
    connect(qApp, &QCoreApplication::aboutToQuit, this, [exe, args] { QProcess::startDetached(exe, args); });
    quit();
}

Updates* AppCore::updates() {
    if (updates_) return updates_;
    updates_ = new Updates(qs_, this);
    connect(updates_, &Updates::said, this, [this](const QString& s, bool bad) {
        if (MainWindow* w = front()) w->notify(s, bad ? "warning" : "check");
    });
    connect(updates_, &Updates::found, this, [this](const Update& u) {
        if (MainWindow* w = front()) w->notify(tx("Freepad %1 is out. You have %2.").arg(u.version, FREEPAD_VERSION), "info", tx("Update"), [this, u] { update(u); });
    });
    connect(updates_, &Updates::progress, this, [this](int p) {
        // said once; then only the number changes, which a screen reader isn't told each time
        if (MainWindow* w = front(); w && p < 100)
            w->notify(tx("Downloading Freepad %1… %2 %").arg(updating_).arg(p), "info", tx("Stop"), [this] { updates_->stop(); }, p == 0);
    });
    connect(updates_, &Updates::ready, this, &AppCore::install);
    return updates_;
}

void AppCore::update(const Update& u) {
    if (updates()->busy()) return;
    updating_ = u.version;
    updates_->download(u);
}

void AppCore::install(const QString& installer, const Update& u) {
    // The click on "Update" was the question. Freepad closes as it always does, keeping what is open where it is set
    // to (otherwise it asks about what isn't saved); then the installer, which waits until Freepad is gone, puts the
    // new version in place and opens it again.
    const bool restore = !windows_.isEmpty() && windows_.first()->restores();
    const qint64 pid = QCoreApplication::applicationPid();
    if (MainWindow* w = front()) w->notify(tx("Installing Freepad %1. Freepad opens again in a moment.").arg(u.version));
    auto start = std::make_shared<QMetaObject::Connection>();
    *start = connect(qApp, &QCoreApplication::aboutToQuit, this, [installer, pid, restore] { Updates::install(installer, pid, restore); });
    quit();
    if (quitting_) return;
    disconnect(*start);  // something wasn't saved, and stays open: the update waits, already downloaded
    if (MainWindow* w = front()) w->notify(tx("Freepad %1 is ready to be installed when Freepad can close.").arg(u.version), "info", tx("Update"), [this, u] { update(u); });
}

Speech* AppCore::speech() {
    if (!speech_) speech_ = new Speech(this);
    return speech_;
}

bool AppCore::saveSession() {
    if (windows_.isEmpty()) return true;
    const QString dir = dataDir() + "/session";
    bool ok = true;
    QSet<QString> used{"session.json"};
    QJsonObject root = windows_.first()->sessionState(dir, &used, &ok);
    QJsonArray more;
    for (int i = 1; i < windows_.size(); ++i) {
        const QJsonObject o = windows_[i]->sessionState(dir, &used, &ok);
        if (!o["tabs"].toArray().isEmpty()) more.append(o);
    }
    if (!more.isEmpty()) root["more"] = more;
    bool open = !more.isEmpty();  // pinned ones are always
    for (const auto& v : root["tabs"].toArray()) open = open || !v.toObject()["pinned"].toBool();
    QJsonArray wait;
    for (const auto& v : std::as_const(waiting_)) {
        const QJsonObject o = v.toObject();
        if (o.contains("base")) used.insert(o["base"].toString());
        if (o.contains("buffer")) used.insert(o["buffer"].toString());
        else if (open) continue;  // what is open now is what comes next time
        wait.append(o);
    }
    if (!wait.isEmpty()) root["waiting"] = wait;
    QJsonArray notes;
    for (auto* n : std::as_const(stickies_)) {
        const QJsonObject o = n->state(dir);
        if (o.isEmpty() || n->page()->isBlank()) continue;
        if (o.contains("failed")) ok = false;
        if (o.contains("buffer")) used.insert(o["buffer"].toString());
        notes.append(o);
    }
    if (!notes.isEmpty()) root["stickies"] = notes;
    if (!open && root["folder"].toString().isEmpty() && !waitingFolder_.isEmpty()) root["folder"] = waitingFolder_;
    QString err;
    if (!textio::writeFile(dir + "/session.json", QJsonDocument(root).toJson(), &err)) return false;
    if (!ok) return false;
    // only then forget what is no longer needed
    for (auto& f : QDir(dir).entryList({"*.txt", "*.freepad", "*.egboard", "*.locked", "*.pdf"}, QDir::Files))
        if (!used.contains(f)) QFile::remove(dir + "/" + f);
    return true;
}

void AppCore::loadWaiting(const QJsonObject& session) {
    waiting_ = {};
    auto add = [this](const QJsonArray& tabs) {
        for (const auto& v : tabs) {
            QJsonObject o = v.toObject();
            if (o["uid"].toString().isEmpty()) o["uid"] = QUuid::createUuid().toString(QUuid::Id128).left(12);
            if (o.contains("buffer") || QFileInfo::exists(o["path"].toString())) waiting_.append(o);
        }
    };
    add(session["tabs"].toArray());
    for (const auto& w : session["more"].toArray()) add(w.toObject()["tabs"].toArray());
    add(session["waiting"].toArray());
    waitingFolder_ = session["folder"].toString();
}

void AppCore::addWaiting(Page* p) {
    QJsonObject o = p->state(dataDir() + "/session");
    if (!o.contains("buffer")) return;
    o["uid"] = p->uid();
    o["name"] = p->untitledName();
    waiting_.append(o);
    for (auto* w : std::as_const(windows_)) w->fillStart();
}

// ---------------------------------------------------------------- sticky notes
StickyNote* AppCore::addSticky(TextPage* p, const QJsonObject& how) {
    auto* s = new StickyNote(p, how);
    stickies_ << s;
    connect(s, &StickyNote::changed, this, [this] { saveSession(); });
    s->show();
    return s;
}

StickyNote* AppCore::newSticky(const QString& text) {
    auto* p = new TextPage;
    QStringList names;
    for (auto* s : std::as_const(stickies_))
        if (s->page()) names << s->page()->untitledName();
    for (const auto& v : std::as_const(waiting_)) names << v.toObject()["name"].toString();
    QString name = tx("Sticky note");
    for (int n = 2; names.contains(name); ++n) name = QString("%1 %2").arg(tx("Sticky note")).arg(n);
    p->setUntitledName(name);
    p->setLanguage("Markdown", true);
    p->editor()->document()->setModified(false);
    StickyNote* s = addSticky(p);
    if (!text.isEmpty()) p->editor()->insertPlainText(text);
    s->bringUp();
    return s;
}

StickyNote* AppCore::stickyFor(const QString& path) const {
    for (auto* s : stickies_)
        if (s->page() && !s->page()->path().isEmpty() && QFileInfo(s->page()->path()) == QFileInfo(path)) return s;
    return nullptr;
}

void AppCore::restoreStickies(const QJsonArray& a) {
    for (const auto& v : a) {
        const QJsonObject o = v.toObject();
        const QString path = o["path"].toString();
        if (!o.contains("buffer") && (path.isEmpty() || !QFileInfo::exists(path))) continue;  // gone since
        auto* p = new TextPage;
        if (!o["uid"].toString().isEmpty()) p->setUid(o["uid"].toString());
        p->setUntitledName(o["name"].toString());
        p->restore(o, dataDir() + "/session");
        addSticky(p, o);
    }
}

void AppCore::dropStickies() {
    const auto all = stickies_;
    stickies_.clear();
    qDeleteAll(all);
}

TextPage* AppCore::openText(const QString& path) const {
    for (auto* w : windows_)
        for (auto* p : w->pages())
            if (auto* x = qobject_cast<TextPage*>(p); x && !x->twinOf() && !x->path().isEmpty() && QFileInfo(x->path()) == QFileInfo(path)) return x;
    StickyNote* s = stickyFor(path);
    return s ? s->page() : nullptr;
}

QList<AppCore::Waiting> AppCore::unsavedWaiting() const {
    QList<Waiting> l;
    for (const auto& v : waiting_) {
        const QJsonObject o = v.toObject();
        const QString buffer = o["buffer"].toString(), path = o["path"].toString(), lang = o["language"].toString();
        if (buffer.isEmpty()) continue;
        Waiting w;
        w.uid = o["uid"].toString();
        w.title = !path.isEmpty() ? QFileInfo(path).fileName() : o["name"].toString().isEmpty() ? tx("Untitled") : o["name"].toString();
        const bool locked = buffer.endsWith(".locked"), board = o["kind"].toString() == "board", pdf = o["kind"].toString() == "pdf";
        w.note = locked ? tx("locked") : path.isEmpty() ? tx("not saved yet") : tx("changes not saved");
        w.icon = locked ? theme::icon("key", theme::Tint::Dim) : board ? theme::icon("board", theme::Tint::Dim) : pdf ? theme::icon("pdf", theme::Tint::Dim) : !path.isEmpty() ? theme::fileIcon(path) : theme::icon(lang.isEmpty() || lang == "Markdown" ? "note" : "code", theme::Tint::Dim);
        QFile f(dataDir() + "/session/" + buffer);
        if (!locked && !board && !pdf && f.open(QIODevice::ReadOnly)) {  // how it begins
            const auto lines = QString::fromUtf8(f.read(2000)).split('\n');
            for (auto& s : lines)
                if (const QString x = s.simplified(); !x.isEmpty()) {
                    w.detail = x.left(120);
                    break;
                }
        }
        l << w;
    }
    return l;
}

QStringList AppCore::waitingNames() const {
    QStringList l;
    for (const auto& v : waiting_) {
        const QJsonObject o = v.toObject();
        const QString path = o["path"].toString();
        l << (path.isEmpty() ? o["name"].toString() : QFileInfo(path).fileName());
    }
    return l;
}

QString AppCore::unsavedFor(const QString& path) const {
    for (const auto& v : waiting_) {
        const QJsonObject o = v.toObject();
        if (o.contains("buffer") && !o["path"].toString().isEmpty() && QFileInfo(o["path"].toString()) == QFileInfo(path)) return o["uid"].toString();
    }
    return {};
}

QJsonObject AppCore::takeWaiting(const QString& uid) {
    for (int i = 0; i < waiting_.size(); ++i)
        if (waiting_[i].toObject()["uid"].toString() == uid) return waiting_.takeAt(i).toObject();
    return {};
}

QJsonArray AppCore::takeAllWaiting() {
    const QJsonArray a = waiting_;
    waiting_ = {};
    waitingFolder_.clear();
    return a;
}

void AppCore::restoreMore(const QString& dir, const QJsonArray& more) {
    for (const auto& v : more) {
        auto* w = new MainWindow({}, true);
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->restoreState(v.toObject(), dir);
        w->show();
    }
}

// ---------------------------------------------------------------- notification area
bool AppCore::trayUsable() const { return icon_ && icon_->isVisible(); }

void AppCore::setTray(bool on) {
    trayOn_ = on;
    qs_->setValue("tray", on);
    if (on) buildTray();
    else {
        delete icon_;
        icon_ = nullptr;
        if (keep_) setKeepsRunning(false);
    }
    emit changed();
}

void AppCore::setKeepsRunning(bool on) {
    keep_ = on;
    qs_->setValue("keepRunning", on);
    if (on && !trayOn_) setTray(true);
    emit changed();
}

void AppCore::buildTray() {
    if (icon_ || !QSystemTrayIcon::isSystemTrayAvailable()) return;
    icon_ = new QSystemTrayIcon(QApplication::windowIcon());
    icon_->setToolTip("Freepad");
    if (!menu_) {
        menu_ = new QMenu;
        connect(menu_, &QMenu::aboutToShow, this, [this] {
            menu_->clear();
            MainWindow* w = front();
            auto on = [this](auto f) {
                return [this, f] {
                    if (MainWindow* x = front()) {
                        x->bringToFront();
                        f(x);
                    }
                };
            };
            menu_->addAction(tx(w && w->isVisible() && !w->isMinimized() ? "Hide Freepad" : "Show Freepad"), this, &AppCore::toggleShown);
            menu_->addSeparator();
            menu_->addAction(theme::icon("note"), tx("New note"), this, on([](MainWindow* x) { x->newNote(); }));
            menu_->addAction(theme::icon("sticky"), tx("New sticky note"), this, [this] { newSticky(); });
            menu_->addAction(theme::icon("code"), tx("New code file"), this, on([](MainWindow* x) { x->newCode(); }));
            menu_->addAction(theme::icon("board"), tx("New whiteboard"), this, on([](MainWindow* x) { x->newBoard(); }));
            menu_->addSeparator();
            menu_->addAction(theme::icon("pen"), tx("Draw on the screen"), this, [w] { ScreenDraw::start(w); });
            menu_->addAction(theme::icon("font"), tx("Copy text from the screen"), this, [w] { ScreenBox::start(w, true, ScreenBox::Words); });
            menu_->addSeparator();
            if (w) {
                QAction* a = menu_->addAction(tx("Always on top"), this, [w] { w->setOnTop(!w->onTop()); });
                a->setCheckable(true);
                a->setChecked(w->onTop());
                a = menu_->addAction(tx("Let clicks through"), this, [w] { w->setClickThrough(!w->clickThrough()); });
                a->setCheckable(true);
                a->setChecked(w->clickThrough());
            }
            menu_->addSeparator();
            menu_->addAction(tx("Settings…"), this, on([](MainWindow* x) { x->openSettings(); }));
            menu_->addAction(tx("Exit"), this, &AppCore::quit);
        });
    }
    icon_->setContextMenu(menu_);
    connect(icon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger) toggleShown();
    });
    connect(icon_, &QSystemTrayIcon::messageClicked, this, [this] {
        if (click_) click_();
    });
    icon_->show();
}

void AppCore::notify(const QString& title, const QString& text, const std::function<void()>& click) {
    click_ = click;
    if (!icon_) buildTray();
    if (icon_) icon_->showMessage(title, text, QApplication::windowIcon(), 12000);
}

void AppCore::toggleShown() {
    MainWindow* w = front();
    if (!w) return;
    if (w->clickThrough()) w->setClickThrough(false);
    if (w->isVisible() && !w->isMinimized() && (w->isActiveWindow() || w->onTop())) w->hide();
    else w->bringToFront();
}

NoteIndex* AppCore::notes() {
    if (!notes_) {
        notes_ = new NoteIndex(this);
        QTimer::singleShot(1200, notes_, &NoteIndex::refresh);  // not while starting
    }
    return notes_;
}

Reminders* AppCore::reminders() {
    if (!reminders_) {
        reminders_ = new Reminders(this);
        connect(reminders_, &Reminders::due, this, [](const Reminder& r) {
            auto* p = new ReminderPopup(r);
            p->show();
        });
    }
    return reminders_;
}

// ---------------------------------------------------------------- starting with Windows
bool AppCore::startsWithWindows() { return QSettings(RUN_KEY, QSettings::NativeFormat).contains("Freepad"); }

void AppCore::setStartsWithWindows(bool on) {
    QSettings s(RUN_KEY, QSettings::NativeFormat);
    if (on) s.setValue("Freepad", QString("\"%1\" --hidden").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
    else s.remove("Freepad");
}

// ---------------------------------------------------------------- shortcuts
void AppCore::registerKeys() {
    for (auto& h : hot_) {
        release(h);
        if (h.on && h.always) take(h);
    }
}

bool AppCore::take(Hotkey& h) {
    UINT mods = 0, vk = 0;
    if (!winKey(h.keys, &mods, &vk)) return h.ok = false;
    return h.ok = RegisterHotKey(nullptr, h.number, mods | MOD_NOREPEAT, vk);
}

void AppCore::release(Hotkey& h) {
    if (h.ok) UnregisterHotKey(nullptr, h.number);
    h.ok = false;
}

void AppCore::setHotkey(const QString& id, const QKeySequence& keys, bool on) {
    for (auto& h : hot_)
        if (h.id == id) {
            const bool active = h.ok;
            release(h);
            h.keys = keys;
            h.on = on;
            qs_->setValue("hotkeys/" + id, keys.toString(QKeySequence::PortableText));
            qs_->setValue("hotkeys/" + id + "On", on);
            if (on && (h.always || active)) take(h);
        }
    emit changed();
}

QString AppCore::hotkeyText(const QString& id) const {
    for (auto& h : hot_)
        if (h.id == id) return h.ok ? h.keys.toString(QKeySequence::NativeText) : QString();
    return {};
}

bool AppCore::clickThroughHotkey(bool on) {
    for (auto& h : hot_)
        if (h.id == "through") {
            if (!on) {
                for (auto* w : std::as_const(windows_))
                    if (w->clickThrough()) return true;  // still needed
                release(h);
                return true;
            }
            if (h.ok || take(h)) return true;
            // somebody else has it: any other will do, as long as there is a way back
            const QKeySequence keep = h.keys;
            for (const char* k : {"Ctrl+Alt+Shift+F12", "Ctrl+Alt+Shift+F11", "Ctrl+Shift+F12"}) {
                h.keys = QKeySequence(QLatin1String(k));
                if (take(h)) return true;
            }
            h.keys = keep;
            return false;
        }
    return false;
}

QList<QKeySequence> AppCore::keys(const QString& id, const QList<QKeySequence>& def) const {
    const QVariant v = qs_->value("keys/" + id);
    if (!v.isValid()) return def;
    QList<QKeySequence> out;
    for (const QString& s : v.toStringList())
        if (!s.isEmpty()) out << QKeySequence(s, QKeySequence::PortableText);
    return out;
}

void AppCore::setKeys(const QString& id, const QList<QKeySequence>& keys, const QList<QKeySequence>& def) {
    if (keys == def) qs_->remove("keys/" + id);
    else {
        QStringList l;
        for (auto& k : keys) l << k.toString(QKeySequence::PortableText);
        qs_->setValue("keys/" + id, l.isEmpty() ? QStringList{""} : l);
    }
    emit keysChanged();
}

bool AppCore::nativeEventFilter(const QByteArray&, void* message, qintptr*) {
    const MSG* m = static_cast<MSG*>(message);
    if (m->message != WM_HOTKEY) return false;
    for (auto& h : hot_)
        if (int(m->wParam) == h.number) {
            const QString id = h.id;
            QTimer::singleShot(0, this, [this, id] { pressed(id); });
            return true;
        }
    return false;
}

void AppCore::pressed(const QString& id) {
    MainWindow* w = front();
    if (!w) return;
    if (id == "show") toggleShown();
    else if (id == "through") {
        // back from every window at once; on again for the front one
        bool any = false;
        for (auto* x : std::as_const(windows_))
            if (x->clickThrough()) {
                x->setClickThrough(false);
                any = true;
            }
        if (!any) w->setClickThrough(true);
    } else if (id == "math") ScreenBox::start(w, false);
    else if (id == "words") ScreenBox::start(w, false, ScreenBox::Words);
    else if (id == "draw") ScreenDraw::start(w);
    else if (id == "sticky") newSticky();
    else if (id == "top") w->setOnTop(!w->onTop());
    else if (id == "note" || id == "board") {
        if (w->clickThrough()) w->setClickThrough(false);
        w->bringToFront();
        if (id == "note") w->newNote();
        else w->newBoard();
    }
}
