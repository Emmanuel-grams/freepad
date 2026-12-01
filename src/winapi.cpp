#include "winapi.h"

#include <QColor>
#include <QMargins>
#include <algorithm>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <dwmapi.h>
#include <tlhelp32.h>

namespace winapi {
namespace {
HWND H(WId w) { return reinterpret_cast<HWND>(w); }
QRect qr(const RECT& r) { return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top); }

Monitor info(HMONITOR m) {
    Monitor out;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!m || !GetMonitorInfoW(m, &mi)) return out;
    out.handle = m;
    out.name = QString::fromWCharArray(mi.szDevice);
    out.full = qr(mi.rcMonitor);
    out.work = qr(mi.rcWork);
    out.primary = mi.dwFlags & MONITORINFOF_PRIMARY;
    return out;
}

BOOL CALLBACK collect(HMONITOR m, HDC, LPRECT, LPARAM p) {
    const Monitor mon = info(m);
    if (mon.valid()) reinterpret_cast<QVector<Monitor>*>(p)->append(mon);
    return TRUE;
}
}  // namespace

QVector<Monitor> monitors() {
    QVector<Monitor> out;
    EnumDisplayMonitors(nullptr, nullptr, collect, reinterpret_cast<LPARAM>(&out));
    std::sort(out.begin(), out.end(), [](const Monitor& a, const Monitor& b) {
        return std::pair(a.full.x(), a.full.y()) < std::pair(b.full.x(), b.full.y());
    });
    return out;
}

Monitor monitorOf(WId w) { return info(MonitorFromWindow(H(w), MONITOR_DEFAULTTONEAREST)); }

Monitor monitorAt(QPoint p) { return info(MonitorFromPoint(POINT{p.x(), p.y()}, MONITOR_DEFAULTTONEAREST)); }

QPoint cursorPos() {
    POINT p{};
    GetCursorPos(&p);
    return QPoint(p.x, p.y);
}

QRect windowRect(WId w) {
    RECT r{};
    GetWindowRect(H(w), &r);
    return qr(r);
}

QRect visibleRect(WId w) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(H(w), DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) || r.right <= r.left)
        return windowRect(w);
    return qr(r);
}

void place(WId w, const QRect& v) {
    const QRect a = windowRect(w), b = visibleRect(w);
    QMargins m(b.left() - a.left(), b.top() - a.top(), a.right() - b.right(), a.bottom() - b.bottom());
    auto ok = [](int x) { return x >= 0 && x < 64; };
    if (!ok(m.left()) || !ok(m.top()) || !ok(m.right()) || !ok(m.bottom())) m = QMargins();
    const QRect t = v.marginsAdded(m);
    SetWindowPos(H(w), nullptr, t.x(), t.y(), t.width(), t.height(),
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void setTopmost(WId w, bool on) {
    SetWindowPos(H(w), on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

bool isTopmost(WId w) { return GetWindowLongPtrW(H(w), GWL_EXSTYLE) & WS_EX_TOPMOST; }

bool coveredByOther(WId w) {
    const HWND me = H(w);
    RECT mine{};
    GetWindowRect(me, &mine);
    const DWORD pid = GetCurrentProcessId();
    int n = 0;
    for (HWND h = GetWindow(me, GW_HWNDPREV); h && n < 400; h = GetWindow(h, GW_HWNDPREV), ++n) {
        if (!IsWindowVisible(h) || IsIconic(h)) continue;
        DWORD p = 0;
        GetWindowThreadProcessId(h, &p);
        if (p == pid) continue;
        // click-through overlays (recorders, FPS counters) are no obstacle
        if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT) continue;
        BOOL cloaked = FALSE;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        if (cloaked) continue;
        RECT r{}, x{};
        GetWindowRect(h, &r);
        if (!IntersectRect(&x, &r, &mine)) continue;
        wchar_t cls[96] = L"";
        GetClassNameW(h, cls, 95);
        const QString c = QString::fromWCharArray(cls);
        // the taskbar, Start, tooltips, menus and the like belong in front
        static const char* shell[] = {"Shell_TrayWnd", "Shell_SecondaryTrayWnd", "tooltips_class32", "#32768",
                                      "Windows.UI.Core.CoreWindow", "XamlExplorerHostIslandWindow",
                                      "TaskListThumbnailWnd", "NotifyIconOverflowWindow", "ForegroundStaging",
                                      "Xaml_WindowedPopupClass", "TopLevelWindowForOverflowXamlIsland",
                                      "MultitaskingViewFrame", "SysDragImage"};
        bool skip = false;
        for (const char* s : shell) skip = skip || c == QLatin1String(s);
        if (!skip) return true;
    }
    return false;
}

void setCaptionColor(WId w, const QColor& c) {
    COLORREF v = RGB(c.red(), c.green(), c.blue());
    DwmSetWindowAttribute(H(w), 35 /* DWMWA_CAPTION_COLOR, Windows 11 */, &v, sizeof(v));
}

void forceForeground(WId w) { SetForegroundWindow(H(w)); }

void setClickThrough(WId w, bool on, double opacity) {
    const HWND h = H(w);
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (on) {
        const bool layered = ex & WS_EX_LAYERED;
        SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_LAYERED | WS_EX_TRANSPARENT);
        if (!layered) SetLayeredWindowAttributes(h, 0, BYTE(qBound(25, int(opacity * 255), 255)), LWA_ALPHA);  // or it would vanish
    } else {
        SetWindowLongPtrW(h, GWL_EXSTYLE, ex & ~LONG_PTR(WS_EX_TRANSPARENT));
    }
}
void killTree(qint64 pid) {
    if (pid <= 0) return;
    QVector<QPair<DWORD, DWORD>> all;  // process, parent
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W e{};
        e.dwSize = sizeof(e);
        for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) all.append({e.th32ProcessID, e.th32ParentProcessID});
        CloseHandle(snap);
    }
    QVector<DWORD> dead{DWORD(pid)};
    for (int i = 0; i < dead.size(); ++i)
        for (auto& p : std::as_const(all))
            if (p.second == dead[i] && p.first != dead[i] && !dead.contains(p.first)) dead << p.first;
    for (int i = int(dead.size()) - 1; i >= 0; --i)
        if (const HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, dead[i])) {
            TerminateProcess(h, 1);
            CloseHandle(h);
        }
}
}  // namespace winapi
