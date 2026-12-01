// The bits of Win32 that Qt doesn't cover: always on top, exact placement, monitors.
#pragma once
#include <QColor>
#include <QRect>
#include <QString>
#include <QVector>
#include <qwindowdefs.h>

namespace winapi {
struct Monitor {
    void* handle = nullptr;
    QString name;
    QRect full, work;  // physical pixels; work is without the taskbar
    bool primary = false;
    bool valid() const { return handle != nullptr; }
};

QVector<Monitor> monitors();
Monitor monitorOf(WId w);
Monitor monitorAt(QPoint physical);
QPoint cursorPos();
QRect windowRect(WId w);
QRect visibleRect(WId w);  // what you see: windowRect also counts Windows' invisible resize borders
void place(WId w, const QRect& visible);
void setTopmost(WId w, bool on);
bool isTopmost(WId w);
bool coveredByOther(WId w);  // another program's window is in front of this one
void setCaptionColor(WId w, const QColor& c);
void forceForeground(WId w);
void setClickThrough(WId w, bool on, double opacity);  // the mouse reaches what is behind the window
void killTree(qint64 pid);  // a process and everything it started
}  // namespace winapi
