// What belongs to the whole app and not to one window: its settings, its windows and their session, the icon in the
// notification area, shortcuts that work in every program, starting with Windows.
#pragma once
#include <QAbstractNativeEventFilter>
#include <QHash>
#include <QIcon>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QObject>
#include <QTimer>
#include <QVector>
#include <functional>

class MainWindow;
class QMenu;
class QSettings;
class QSystemTrayIcon;

class AppCore : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    static AppCore* get();  // made when first asked for
    static bool exists();
    static void drop();     // when the last window is gone
    static QString dataDir();
    QSettings* settings() const { return qs_; }
    static QString tempFolder();  // Freepad's own in Temp: what is run and checked from there, copies of PDFs
    void tidyTemp();              // throws away what in it is older than a day and no tab uses

    // windows
    const QVector<MainWindow*>& windows() const { return windows_; }
    MainWindow* front() const;
    void add(MainWindow* w);
    void remove(MainWindow* w);
    void activated(MainWindow* w);
    MainWindow* newWindow();
    void quit();
    void restart();
    class Speech* speech();
    class Updates* updates();
    void update(const struct Update& u);  // downloads it, checks it, closes Freepad and installs it; Freepad opens again
    bool quitting() const { return quitting_; }
    bool saveSession();
    void restoreMore(const QString& dir, const QJsonArray& more);

    // the tabs from last time, which wait on the start page. What isn't saved in a file is kept until it is brought
    // back; the others only until something else has been open
    struct Waiting {
        QString uid, title, detail, note;
        QIcon icon;
    };
    void loadWaiting(const QJsonObject& session);
    const QJsonArray& waiting() const { return waiting_; }
    QString waitingFolder() const { return waitingFolder_; }
    QList<Waiting> unsavedWaiting() const;
    QStringList waitingNames() const;
    QString unsavedFor(const QString& path) const;  // its uid, when changes to that file wait
    QJsonObject takeWaiting(const QString& uid);
    QJsonArray takeAllWaiting();
    void addWaiting(class Page* p);

    // notes on the desktop
    const QVector<class StickyNote*>& stickies() const { return stickies_; }
    StickyNote* addSticky(class TextPage* p, const QJsonObject& how = {});
    StickyNote* newSticky(const QString& text = {});
    StickyNote* stickyFor(const QString& path) const;
    void forgetSticky(StickyNote* s) { stickies_.removeAll(s); }
    void restoreStickies(const QJsonArray& a);
    void dropStickies();  // the session has them
    TextPage* openText(const QString& path) const;  // wherever it is open


    class NoteIndex* notes();
    class Reminders* reminders();

    // the notification area
    bool tray() const { return trayOn_; }
    void setTray(bool on);
    bool keepsRunning() const { return keep_; }
    void setKeepsRunning(bool on);
    bool trayUsable() const;
    void notify(const QString& title, const QString& text, const std::function<void()>& click = {});
    void toggleShown();

    // starting with Windows
    static bool startsWithWindows();
    static void setStartsWithWindows(bool on);

    // shortcuts that work in every program
    struct Hotkey {
        QString id, title;
        QKeySequence def, keys;
        bool on = true, ok = false, always = true;  // always: not only while something is active
        int number = 0;
    };
    const QVector<Hotkey>& hotkeys() const { return hot_; }
    void setHotkey(const QString& id, const QKeySequence& keys, bool on);
    QString hotkeyText(const QString& id) const;  // empty when it can't be used
    bool clickThroughHotkey(bool on);             // only taken while it is needed

    // the app's own shortcuts, as people changed them
    QList<QKeySequence> keys(const QString& id, const QList<QKeySequence>& def) const;
    void setKeys(const QString& id, const QList<QKeySequence>& keys, const QList<QKeySequence>& def);

    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override;
    void pressed(const QString& id);

signals:
    void changed();
    void keysChanged();

private:
    AppCore();
    ~AppCore() override;
    void buildTray();
    void registerKeys();
    bool take(Hotkey& h);
    void release(Hotkey& h);

    QSettings* qs_;
    class Speech* speech_ = nullptr;
    class Updates* updates_ = nullptr;
    QString updating_;  // the version being downloaded
    void install(const QString& installer, const struct Update& u);
    QVector<MainWindow*> windows_;
    QVector<StickyNote*> stickies_;
    QJsonArray waiting_;
    QString waitingFolder_;
    MainWindow* last_ = nullptr;
    QSystemTrayIcon* icon_ = nullptr;
    QMenu* menu_ = nullptr;
    bool trayOn_ = true, keep_ = false, quitting_ = false;
    QVector<Hotkey> hot_;
    std::function<void()> click_;
    class NoteIndex* notes_ = nullptr;
    class Reminders* reminders_ = nullptr;
};
