// Fits the window into a corner of the screen: picks the size, keeps it there when the screen changes, and
// catches the window when it is dragged near a corner.
#pragma once
#include <QMargins>
#include <QObject>
#include <QSizeF>
#include <QString>
#include <QTimer>
#include <functional>

#include "motion.h"
#include "winapi.h"

class QWidget;
class QSettings;

enum class Corner { None, TopLeft, TopRight, BottomLeft, BottomRight };

struct SizePreset {
    QString key, label;
    double w, h;  // share of the screen's work area
};

class CornerDock : public QObject {
    Q_OBJECT
public:
    explicit CornerDock(QWidget* win);

    static const QVector<SizePreset>& presets();
    Corner corner() const { return corner_; }
    QString sizeKey() const { return sizeKey_; }
    QString sizeLabel() const;
    bool gap() const { return gap_; }
    bool magnet() const { return magnet_; }
    QSizeF customShare() const { return custom_; }

    void dock(Corner c, const winapi::Monitor& m = {});
    void undock();  // back to the size and place from before
    void refit();
    void nextMonitor();
    void setSizeKey(const QString& key);
    void setCustomShare(const QSizeF& share);
    void setGap(bool on);
    void setMagnet(bool on);
    QRect targetRect(Corner c, const winapi::Monitor& m) const;

    // asks the window how big it would like to be for "fit to contents" (client area, logical pixels)
    std::function<QSize()> contentSize;

    void handleNative(void* msg);
    void load(QSettings& qs);
    void save(QSettings& qs) const;

signals:
    void changed();

private:
    Corner cornerNear(const QRect& visible, winapi::Monitor* mon) const;
    void showGhost(const QRect& r);
    void hideGhost();
    void apply(bool glide = false);
    void send(const QRect& to, bool glide);  // physical pixels
    void step();
    QRect now() const;                       // where it is, or is on its way to

    QWidget* win_;
    QWidget* ghost_ = nullptr;
    Corner corner_ = Corner::None;
    QString sizeKey_ = "medium";
    QSizeF custom_{0.33, 0.5};
    bool gap_ = true, magnet_ = true;
    QString monitorName_;
    QRect restore_;  // visible rect from before docking (physical)
    bool wasMax_ = false;  // and whether it was maximized
    QRect dragStart_;
    QMargins dragMargins_;
    bool inMove_ = false;
    motion::Value way_;
    QRect from_, to_;
    bool heavy_ = false;
    QTimer refitTimer_;
};
