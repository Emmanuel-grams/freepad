// What belongs to the whole app and not to one window: its settings, its windows and their session, the icon in the
// notification area, shortcuts that work in every program, starting with Windows.
#pragma once
#include <QAbstractNativeEventFilter>
#include <QHash>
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
    bool quitting() const { return quitting_; }
    bool saveSession();
    void restoreMore(const QString& dir, const class QJsonArray& more);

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
    QVector<MainWindow*> windows_;
    MainWindow* last_ = nullptr;
    QSystemTrayIcon* icon_ = nullptr;
    QMenu* menu_ = nullptr;
    bool trayOn_ = true, keep_ = false, quitting_ = false;
    QVector<Hotkey> hot_;
    std::function<void()> click_;
    class NoteIndex* notes_ = nullptr;
    class Reminders* reminders_ = nullptr;
};
