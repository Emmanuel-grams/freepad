#include "theme.h"

#include "access.h"
#include "motionfx.h"

#include "i18n.h"

#include <QApplication>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFrame>
#include <QHash>
#include <QIconEngine>
#include <QLabel>
#include <QPainter>
#include <QRegularExpression>
#include <QPainterPath>
#include <QPalette>
#include <QStyle>
#include <QStyleHints>
#include <QTimer>
#include <QToolButton>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <functional>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <dwmapi.h>

namespace theme {
namespace {
Tokens tok;
QString curTheme = "dark", curAccent = "orange";

QColor alpha(QColor c, double a) {
    c.setAlphaF(float(a));
    return c;
}

QColor blend(const QColor& a, const QColor& b, double k) {
    return QColor(int(a.red() + (b.red() - a.red()) * k), int(a.green() + (b.green() - a.green()) * k),
                  int(a.blue() + (b.blue() - a.blue()) * k));
}

double luminance(const QColor& c) {
    auto f = [](double v) { return v <= .03928 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * f(c.redF()) + .7152 * f(c.greenF()) + .0722 * f(c.blueF());
}

double contrast(const QColor& a, const QColor& b) {
    const double x = luminance(a) + .05, y = luminance(b) + .05;
    return x > y ? x / y : y / x;
}

Tokens build(const QString& id, const QColor& accent) {
    Tokens k;
    if (id == "contrast" || id == "contrast_light") {
        k.dark = id == "contrast";
        const QColor bg = k.dark ? Qt::black : Qt::white, fg = k.dark ? Qt::white : Qt::black;
        k.window = k.panel = k.raised = k.editor = k.field = bg;
        k.line = k.border = k.dark ? QColor("#c8c8c8") : QColor("#303030");
        k.text = k.text2 = fg;
        k.text3 = k.dark ? QColor("#d2d2d2") : QColor("#2c2c2c");
        k.hover = alpha(fg, .18);
        k.pressed = alpha(fg, .3);
        k.info = k.dark ? QColor("#7fd4ff") : QColor("#003e9c");
        k.good = k.dark ? QColor("#5cff8a") : QColor("#00571f");
        k.warn = k.dark ? QColor("#ffe14d") : QColor("#6b3d00");
        k.bad = k.dark ? QColor("#ff9a91") : QColor("#9b0000");
        k.shadow = QColor(0, 0, 0, 0);
        QColor ac = accent;
        for (int i = 0; i < 30 && contrast(ac, bg) < 7; ++i) ac = k.dark ? ac.lighter(107) : ac.darker(108);
        k.accent = k.accentText = k.accentHover = ac;
        k.onAccent = contrast(ac, Qt::white) > contrast(ac, Qt::black) ? Qt::white : Qt::black;
        k.accentSoft = blend(bg, ac, k.dark ? .34 : .22);
        return k;
    }
    if (id == "light") {
        k.dark = false;
        k.window = QColor("#eeeef1");
        k.panel = QColor("#f6f6f8");
        k.raised = QColor("#ffffff");
        k.editor = QColor("#ffffff");
        k.field = QColor("#ffffff");
        k.line = QColor("#e0e0e5");
        k.border = QColor("#d0d0d7");
        k.text = QColor("#1d1d22");
        k.text2 = QColor("#5a5a64");
        k.text3 = QColor("#85858f");
        k.hover = QColor(0, 0, 0, 13);
        k.pressed = QColor(0, 0, 0, 24);
        k.info = QColor("#1a66d0");
        k.good = QColor("#1f8a53");
        k.warn = QColor("#b26a00");
        k.bad = QColor("#cf3527");
        k.shadow = QColor(20, 20, 30, 60);
    } else {
        k.window = QColor("#151517");
        k.panel = QColor("#1a1a1d");
        k.raised = QColor("#242428");
        k.editor = QColor("#111113");
        k.field = QColor("#111113");
        k.line = QColor("#26262a");
        k.border = QColor("#35353b");
        k.text = QColor("#e6e6ea");
        k.text2 = QColor("#a0a0aa");
        k.text3 = QColor("#74747e");
        k.hover = QColor(255, 255, 255, 15);
        k.pressed = QColor(255, 255, 255, 26);
        k.info = QColor("#5b9dff");
        k.good = QColor("#56c28a");
        k.warn = QColor("#f0b13c");
        k.bad = QColor("#ff6b5e");
        k.shadow = QColor(0, 0, 0, 170);
        if (id == "midnight") {
            k.window = QColor("#000000");
            k.panel = QColor("#08080a");
            k.raised = QColor("#17171a");
            k.editor = QColor("#000000");
            k.field = QColor("#0c0c0e");
            k.line = QColor("#1b1b1f");
            k.border = QColor("#2b2b31");
        } else if (id == "graphite") {
            k.window = QColor("#24252a");
            k.panel = QColor("#292a30");
            k.raised = QColor("#34353c");
            k.editor = QColor("#1f2024");
            k.field = QColor("#1f2024");
            k.line = QColor("#36373e");
            k.border = QColor("#45464f");
            k.text = QColor("#e9e9ee");
            k.text2 = QColor("#adaeb8");
            k.text3 = QColor("#82838e");
        }
    }
    k.accent = k.dark ? accent : accent.darker(108);
    k.accentHover = k.dark ? accent.lighter(112) : k.accent.darker(108);
    const QColor ink("#17120f");
    k.onAccent = contrast(k.accent, Qt::white) > contrast(k.accent, ink) ? QColor(Qt::white) : ink;
    k.accentText = k.accent;  // accent-coloured text must stay readable
    for (int i = 0; i < 12 && contrast(k.accentText, k.panel) < 4.5; ++i)
        k.accentText = k.dark ? k.accentText.lighter(108) : k.accentText.darker(110);
    k.accentSoft = alpha(k.accent, k.dark ? .16 : .12);
    const QString& cb = access::opt().colors;
    if (cb == "redgreen") {  // blue and orange instead of green and red
        k.good = k.dark ? QColor("#56b4e9") : QColor("#0072b2");
        k.bad = k.dark ? QColor("#ff8a3c") : QColor("#c24a00");
        k.warn = k.dark ? QColor("#f0e442") : QColor("#8a6d00");
        k.info = k.dark ? QColor("#b9a7ff") : QColor("#5a3fb5");
    } else if (cb == "blueyellow") {
        k.good = k.dark ? QColor("#2fd0a5") : QColor("#00795c");
        k.bad = k.dark ? QColor("#ff6b8a") : QColor("#c2143f");
        k.warn = k.dark ? QColor("#ffa9c6") : QColor("#a33a6b");
        k.info = k.dark ? QColor("#d8d8e0") : QColor("#4a4a55");
    }
    return k;
}

// Segoe Fluent Icons (Win 11) / Segoe MDL2 Assets (Win 10) share these code points.
const QHash<QString, char16_t>& glyphs() {
    static const QHash<QString, char16_t> g = {
        {"undo", 0xE7A7}, {"redo", 0xE7A6}, {"save", 0xE74E}, {"open", 0xE8E5}, {"folder", 0xE8B7},
        {"folder_open", 0xE838}, {"folder_new", 0xE8F4}, {"delete", 0xE74D}, {"add", 0xE710}, {"edit", 0xE70F},
        {"settings", 0xE713}, {"info", 0xE946}, {"check", 0xE73E}, {"zoom_in", 0xE8A3}, {"zoom_out", 0xE71F},
        {"fit", 0xE9A6}, {"grid", 0xE80A}, {"play", 0xE768}, {"stop", 0xE71A}, {"close", 0xE711}, {"rename", 0xE8AC},
        {"menu", 0xE700}, {"more", 0xE712}, {"down", 0xE70D}, {"up", 0xE70E}, {"left", 0xE76B}, {"right", 0xE76C},
        {"search", 0xE721}, {"pin", 0xE718}, {"pinned", 0xE840}, {"eye", 0xE7B3}, {"eye_off", 0xED1A},
        {"lock", 0xE72E}, {"unlock", 0xE785}, {"layers", 0xE81E}, {"pen", 0xE76D}, {"highlighter", 0xE7E6},
        {"eraser", 0xE75C}, {"select", 0xE8B0}, {"image", 0xEB9F}, {"sticky", 0xE70B}, {"hand", 0xE7C2},
        {"eyedropper", 0xEF3C}, {"code", 0xE943}, {"note", 0xE8A5}, {"copy", 0xE8C8}, {"bold", 0xE8DD},
        {"italic", 0xE8DB}, {"underline", 0xE8DC}, {"align_left", 0xE8E4}, {"align_center", 0xE8E3},
        {"align_right", 0xE8E2}, {"bullets", 0xE8FD}, {"terminal", 0xE756}, {"duplicate", 0xE8C8}, {"board", 0xEDC6},
        {"monitor", 0xE7F4}, {"refresh", 0xE72C}, {"files", 0xE8B7}, {"replace", 0xE8AB}, {"tools", 0xE90F},
        {"palette", 0xE790}, {"book", 0xE82D}, {"puzzle", 0xEA86}, {"keyboard", 0xE765}, {"history", 0xE81C},
        {"link", 0xE71B}, {"font", 0xE8D2}, {"home", 0xE80F}, {"download", 0xE896}, {"min", 0xE921}, {"max", 0xE922},
        {"restore", 0xE923}, {"x", 0xE8BB}, {"warning", 0xE7BA}, {"error", 0xEA39}, {"cut", 0xE8C6},
        {"paste", 0xE77F}, {"help", 0xE897}, {"print", 0xE749}, {"fullscreen", 0xE740}, {"accept", 0xE8FB},
        {"minus", 0xE738}, {"sort", 0xE8CB}, {"moon", 0xE708}, {"sun", 0xE706}, {"math", 0xE8EF}, {"tag", 0xE8EC}, {"tools2", 0xEC7A},
    };
    return g;
}

QPen pen(const QColor& c, double w = 1.25) { return QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }

void letters(QPainter& p, const QColor& c, const QRectF& r, const QString& s, int px, QFont::Weight w = QFont::DemiBold) {
    QFont f(family());
    f.setPixelSize(px);
    f.setWeight(w);
    p.setFont(f);
    p.setPen(c);
    p.drawText(r, Qt::AlignCenter, s);
}

using Draw = std::function<void(QPainter&, const QColor&)>;

// icons the font doesn't have, drawn on a 16 x 16 grid
const QHash<QString, Draw>& drawn() {
    static const QHash<QString, Draw> d = {
        {"line", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(2.5, 13.5), QPointF(13.5, 2.5));
         }},
        {"pdf", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             QPainterPath s;
             s.moveTo(9.5, 1.8);
             s.lineTo(4.2, 1.8);
             s.quadTo(3, 1.8, 3, 3);
             s.lineTo(3, 13);
             s.quadTo(3, 14.2, 4.2, 14.2);
             s.lineTo(11.8, 14.2);
             s.quadTo(13, 14.2, 13, 13);
             s.lineTo(13, 5.3);
             s.closeSubpath();
             s.moveTo(9.5, 1.8);
             s.lineTo(9.5, 5.3);
             s.lineTo(13, 5.3);
             p.drawPath(s);
             // what its sign looks like, roughly
             QPainterPath a;
             a.moveTo(5.3, 12);
             a.cubicTo(7.4, 10.6, 8.2, 8.4, 7.9, 7.2);
             a.cubicTo(7.4, 8.6, 9, 10.6, 10.9, 10.4);
             a.cubicTo(9.2, 9.8, 7, 10.4, 5.3, 12);
             p.drawPath(a);
         }},
        {"signature", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             QPainterPath s;
             s.moveTo(2.2, 10.2);
             s.cubicTo(5, 8.4, 6.8, 5, 6, 3.4);
             s.cubicTo(5, 1.8, 3.4, 6.6, 4.4, 9.4);
             s.cubicTo(5, 11, 6.4, 9.4, 7.2, 7.8);
             s.cubicTo(7.2, 10, 8.4, 10, 9.4, 8.2);
             s.cubicTo(9.6, 10, 11, 9.6, 13.8, 8.6);
             p.drawPath(s);
             p.drawLine(QPointF(2.2, 13.4), QPointF(13.8, 13.4));
         }},
        {"stamp", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             QPainterPath s;
             s.moveTo(6.6, 9.2);
             s.cubicTo(6.9, 7.4, 5.4, 6.6, 5.4, 4.6);
             s.cubicTo(5.4, 2.9, 6.6, 2, 8, 2);
             s.cubicTo(9.4, 2, 10.6, 2.9, 10.6, 4.6);
             s.cubicTo(10.6, 6.6, 9.1, 7.4, 9.4, 9.2);
             p.drawPath(s);
             p.drawRoundedRect(QRectF(2.6, 9.2, 10.8, 2.9), .8, .8);
             p.drawLine(QPointF(3.2, 14.2), QPointF(12.8, 14.2));
         }},
        {"cover", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(2, 3), QPointF(14, 3));
             p.drawLine(QPointF(2, 13), QPointF(10, 13));
             p.drawRoundedRect(QRectF(2, 5.4, 12, 5.2), 1, 1);
         }},
        {"blackout", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(2, 3), QPointF(14, 3));
             p.drawLine(QPointF(2, 13), QPointF(10, 13));
             p.setBrush(c);
             p.drawRoundedRect(QRectF(2, 5.4, 12, 5.2), 1, 1);
         }},
        {"squiggly", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             QPainterPath s;
             s.moveTo(1.8, 13.2);
             for (int i = 0; i < 6; ++i) s.lineTo(1.8 + (i + 1) * 2.07, i % 2 ? 13.2 : 11.4);
             p.drawPath(s);
             QPainterPath u;
             u.moveTo(4.2, 2);
             u.lineTo(4.2, 5.6);
             u.cubicTo(4.2, 10, 11.8, 10, 11.8, 5.6);
             u.lineTo(11.8, 2);
             p.drawPath(u);
         }},
        {"rotate_left", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawArc(QRectF(3, 3, 10, 10), -50 * 16, 200 * 16);
             p.drawLine(QPointF(3.5, 6.2), QPointF(1.6, 9));
             p.drawLine(QPointF(3.5, 6.2), QPointF(6.4, 7.8));
         }},
        {"rotate_right", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawArc(QRectF(3, 3, 10, 10), 30 * 16, 200 * 16);
             p.drawLine(QPointF(12.5, 6.2), QPointF(14.4, 9));
             p.drawLine(QPointF(12.5, 6.2), QPointF(9.6, 7.8));
         }},
        {"fit_width", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(2, 3), QPointF(2, 13));
             p.drawLine(QPointF(14, 3), QPointF(14, 13));
             p.drawLine(QPointF(4.6, 8), QPointF(11.4, 8));
             p.drawLine(QPointF(4.6, 8), QPointF(6.8, 5.8));
             p.drawLine(QPointF(4.6, 8), QPointF(6.8, 10.2));
             p.drawLine(QPointF(11.4, 8), QPointF(9.2, 5.8));
             p.drawLine(QPointF(11.4, 8), QPointF(9.2, 10.2));
         }},
        {"arrow", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(2.5, 13.5), QPointF(13, 3));
             p.drawLine(QPointF(7.5, 2.8), QPointF(13.2, 2.8));
             p.drawLine(QPointF(13.2, 2.8), QPointF(13.2, 8.5));
         }},
        {"square", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(2, 3, 12, 10), .8, .8);
         }},
        {"rrect", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(2, 3, 12, 10), 3.4, 3.4);
         }},
        {"oval", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QRectF(2, 2, 12, 12));
         }},
        {"triangle", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             const QPointF pts[] = {{8, 2.5}, {14, 13.2}, {2, 13.2}};
             p.drawPolygon(pts, 3);
         }},
        {"diamond", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             const QPointF pts[] = {{8, 1.8}, {14.2, 8}, {8, 14.2}, {1.8, 8}};
             p.drawPolygon(pts, 4);
         }},
        {"alpha_lock", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1.8, 1.8, 12.4, 12.4), 2, 2);
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             for (int i = 0; i < 4; ++i)
                 for (int j = 0; j < 4; ++j)
                     if ((i + j) % 2) p.drawRect(QRectF(3 + i * 2.5, 3 + j * 2.5, 2.5, 2.5));
         }},
        {"dashed", [](QPainter& p, const QColor& c) {
             QPen q = pen(c);
             q.setWidthF(1.8);
             p.setPen(q);
             for (double x : {1.4, 6.6, 11.8}) p.drawLine(QPointF(x, 8), QPointF(x + 2.8, 8));
         }},
        {"star", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             QPolygonF s;
             for (int i = 0; i < 10; ++i) {
                 const double a = -M_PI / 2 + i * M_PI / 5, r = i % 2 ? 2.9 : 6.8;
                 s << QPointF(8 + r * std::cos(a), 8.5 + r * std::sin(a));
             }
             p.drawPolygon(s);
         }},
        {"hexagon", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawPolygon(QPolygonF({QPointF(4.8, 2.4), QPointF(11.2, 2.4), QPointF(14.4, 8), QPointF(11.2, 13.6), QPointF(4.8, 13.6), QPointF(1.6, 8)}));
         }},
        {"parallelogram", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawPolygon(QPolygonF({QPointF(4.6, 3.6), QPointF(14.6, 3.6), QPointF(11.4, 12.4), QPointF(1.4, 12.4)}));
         }},
        {"bubble", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             QPainterPath b;
             b.addRoundedRect(QRectF(1.8, 2.4, 12.4, 8.6), 2.4, 2.4);
             QPainterPath tail;
             tail.addPolygon(QPolygonF({QPointF(4.4, 10.6), QPointF(4.4, 14.2), QPointF(8.4, 10.6)}));
             tail.closeSubpath();
             p.drawPath(b.united(tail));
         }},
        {"cylinder", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QRectF(3, 1.6, 10, 4));
             p.drawLine(QPointF(3, 3.6), QPointF(3, 12.4));
             p.drawLine(QPointF(13, 3.6), QPointF(13, 12.4));
             p.drawArc(QRectF(3, 10.4, 10, 4), 180 * 16, 180 * 16);
         }},
        {"type", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(3, 3), QPointF(13, 3));
             p.drawLine(QPointF(3, 3), QPointF(3, 5));
             p.drawLine(QPointF(13, 3), QPointF(13, 5));
             p.drawLine(QPointF(8, 3), QPointF(8, 13.2));
             p.drawLine(QPointF(6, 13.2), QPointF(10, 13.2));
         }},
        {"opacity", [](QPainter& p, const QColor& c) {
             const QRectF r(2, 2, 12, 12);
             QPainterPath half;
             half.moveTo(8, 2);
             half.arcTo(r, 90, -180);
             half.closeSubpath();
             p.fillPath(half, c);
             p.setPen(pen(c));
             p.drawEllipse(r);
             p.setPen(pen(c, 1));
             p.drawPoint(QPointF(5.6, 5.2));
             p.drawPoint(QPointF(4.6, 8));
             p.drawPoint(QPointF(5.6, 10.8));
         }},
        {"corner", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1.5, 2.5, 13, 11), 2.2, 2.2);
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawRoundedRect(QRectF(8, 7.6, 5.2, 4.6), 1, 1);
         }},
        {"clip_mask", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(5, 3), QPointF(5, 12.5));
             p.drawLine(QPointF(5, 12.5), QPointF(2.6, 10.1));
             p.drawLine(QPointF(5, 12.5), QPointF(7.4, 10.1));
             p.drawLine(QPointF(5, 3), QPointF(13.5, 3));
         }},
        {"merge", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(8, 2), QPointF(8, 9.5));
             p.drawLine(QPointF(8, 9.5), QPointF(5.2, 6.7));
             p.drawLine(QPointF(8, 9.5), QPointF(10.8, 6.7));
             p.drawLine(QPointF(2.5, 13.3), QPointF(13.5, 13.3));
         }},
        {"strike", [](QPainter& p, const QColor& c) {
             letters(p, c, QRectF(0, 0, 16, 15), "S", 13, QFont::Normal);
             p.setPen(pen(c));
             p.drawLine(QPointF(2, 8.4), QPointF(14, 8.4));
         }},
        {"accessibility", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QPointF(8, 3.2), 1.5, 1.5);
             p.drawLine(QPointF(3, 6.2), QPointF(13, 6.2));
             p.drawLine(QPointF(8, 6.2), QPointF(8, 9.6));
             p.drawLine(QPointF(8, 9.6), QPointF(5.4, 14));
             p.drawLine(QPointF(8, 9.6), QPointF(10.6, 14));
         }},
        {"heading", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             letters(p, c, QRectF(0, 0, 16, 16), "H", 13, QFont::DemiBold);
         }},
        {"quote", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             letters(p, c, QRectF(0, 3, 16, 16), "”", 19, QFont::DemiBold);
         }},
        {"numbered", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             letters(p, c, QRectF(0, 0, 6, 8), "1", 7, QFont::DemiBold);
             letters(p, c, QRectF(0, 8, 6, 8), "2", 7, QFont::DemiBold);
             p.drawLine(QPointF(7.5, 4), QPointF(15, 4));
             p.drawLine(QPointF(7.5, 12), QPointF(15, 12));
         }},
        {"bullets2", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.setBrush(c);
             p.drawEllipse(QPointF(2.6, 4), 1, 1);
             p.drawEllipse(QPointF(2.6, 12), 1, 1);
             p.drawLine(QPointF(6.5, 4), QPointF(15, 4));
             p.drawLine(QPointF(6.5, 12), QPointF(15, 12));
         }},
        {"checklist", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1, 1.5, 5, 5), 1, 1);
             p.drawRoundedRect(QRectF(1, 9.5, 5, 5), 1, 1);
             p.drawPolyline(QPolygonF({QPointF(2, 12), QPointF(3.3, 13.3), QPointF(6.6, 9.2)}));
             p.drawLine(QPointF(8.5, 4), QPointF(15, 4));
             p.drawLine(QPointF(8.5, 12), QPointF(15, 12));
         }},
        {"table", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1.5, 2.5, 13, 11), 1.5, 1.5);
             p.drawLine(QPointF(1.5, 6.2), QPointF(14.5, 6.2));
             p.drawLine(QPointF(1.5, 9.9), QPointF(14.5, 9.9));
             p.drawLine(QPointF(8, 2.5), QPointF(8, 13.5));
         }},
        {"compare", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1.5, 2.5, 5.5, 11), 1.5, 1.5);
             p.drawRoundedRect(QRectF(9, 2.5, 5.5, 11), 1.5, 1.5);
             p.drawLine(QPointF(3.2, 6), QPointF(5.2, 6));
             p.drawLine(QPointF(10.8, 10), QPointF(12.8, 10));
         }},
        {"split", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1.5, 2.5, 13, 11), 2, 2);
             p.drawLine(QPointF(8, 2.5), QPointF(8, 13.5));
         }},
        {"rule", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(1.5, 8), QPointF(14.5, 8));
         }},
        {"bookmark", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawPolygon(QPolygonF({QPointF(4, 2), QPointF(12, 2), QPointF(12, 14), QPointF(8, 10.6), QPointF(4, 14)}));
         }},
        {"record", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawEllipse(QPointF(8, 8), 4.6, 4.6);
         }},
        {"bell", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             QPainterPath b(QPointF(3, 11.5));
             b.cubicTo(QPointF(4.6, 10), QPointF(4.2, 8), QPointF(4.4, 6.4));
             b.cubicTo(QPointF(4.8, 1.6), QPointF(11.2, 1.6), QPointF(11.6, 6.4));
             b.cubicTo(QPointF(11.8, 8), QPointF(11.4, 10), QPointF(13, 11.5));
             b.closeSubpath();
             p.drawPath(b);
             p.drawArc(QRectF(6.2, 11, 3.6, 3.6), 180 * 16, 180 * 16);
         }},
        {"key", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QPointF(5, 8), 3, 3);
             p.drawLine(QPointF(8, 8), QPointF(14.5, 8));
             p.drawLine(QPointF(12, 8), QPointF(12, 11));
             p.drawLine(QPointF(14.2, 8), QPointF(14.2, 10.2));
         }},
        {"tag", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawPolygon(QPolygonF({QPointF(2, 3), QPointF(8, 2.2), QPointF(14, 8.2), QPointF(8.2, 14), QPointF(2.2, 8)}));
             p.drawEllipse(QPointF(5.4, 5.6), 1, 1);
         }},
        {"history2", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawArc(QRectF(2.5, 2.5, 11, 11), 100 * 16, -330 * 16);
             p.drawLine(QPointF(8, 4.8), QPointF(8, 8.4));
             p.drawLine(QPointF(8, 8.4), QPointF(10.6, 9.8));
             p.drawPolyline(QPolygonF({QPointF(4.4, 1.6), QPointF(6.6, 3), QPointF(5.2, 5.2)}));
         }},
        {"beaker", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(6, 2), QPointF(10, 2));
             p.drawPolyline(QPolygonF({QPointF(6.6, 2), QPointF(6.6, 6.4), QPointF(2.6, 13.4), QPointF(13.4, 13.4), QPointF(9.4, 6.4), QPointF(9.4, 2)}));
             p.drawLine(QPointF(4.4, 10.2), QPointF(11.6, 10.2));
         }},
        {"bug", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QRectF(4.6, 5, 6.8, 8.6));
             p.drawLine(QPointF(8, 5), QPointF(8, 13.4));
             p.drawArc(QRectF(5.6, 2, 4.8, 5), 0, 180 * 16);
             p.drawLine(QPointF(1.6, 9.2), QPointF(4.6, 9.2));
             p.drawLine(QPointF(11.4, 9.2), QPointF(14.4, 9.2));
             p.drawLine(QPointF(2.4, 4.6), QPointF(5.2, 6.6));
             p.drawLine(QPointF(13.6, 4.6), QPointF(10.8, 6.6));
             p.drawLine(QPointF(2.4, 14), QPointF(5.2, 12));
             p.drawLine(QPointF(13.6, 14), QPointF(10.8, 12));
         }},
        {"step_over", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawArc(QRectF(2, 3, 12, 11), 20 * 16, 140 * 16);
             p.drawPolyline(QPolygonF({QPointF(13.8, 2.6), QPointF(13.6, 6.6), QPointF(9.8, 6.2)}));
             p.setBrush(c);
             p.drawEllipse(QPointF(8, 12.4), 1.6, 1.6);
         }},
        {"step_into", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(8, 1.6), QPointF(8, 8.6));
             p.drawPolyline(QPolygonF({QPointF(5, 5.8), QPointF(8, 8.8), QPointF(11, 5.8)}));
             p.setBrush(c);
             p.drawEllipse(QPointF(8, 12.8), 1.6, 1.6);
         }},
        {"step_out", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(8, 9), QPointF(8, 2));
             p.drawPolyline(QPolygonF({QPointF(5, 4.8), QPointF(8, 1.8), QPointF(11, 4.8)}));
             p.setBrush(c);
             p.drawEllipse(QPointF(8, 12.8), 1.6, 1.6);
         }},
        {"pause", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawRoundedRect(QRectF(4, 3, 2.8, 10), 1, 1);
             p.drawRoundedRect(QRectF(9.2, 3, 2.8, 10), 1, 1);
         }},
        {"bulb", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QRectF(4, 1.6, 8, 8.6));
             p.drawLine(QPointF(6.2, 12), QPointF(9.8, 12));
             p.drawLine(QPointF(6.8, 14.2), QPointF(9.2, 14.2));
         }},
        {"lasso", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QRectF(2, 2, 12, 7.6));
             p.drawPolyline(QPolygonF({QPointF(5, 9.4), QPointF(4, 11.6), QPointF(5.8, 14)}));
         }},
        {"frame", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(4.4, 1.6), QPointF(4.4, 14.4));
             p.drawLine(QPointF(11.6, 1.6), QPointF(11.6, 14.4));
             p.drawLine(QPointF(1.6, 4.4), QPointF(14.4, 4.4));
             p.drawLine(QPointF(1.6, 11.6), QPointF(14.4, 11.6));
         }},
        {"bucket", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawPolygon(QPolygonF({QPointF(7, 2.4), QPointF(12.6, 8), QPointF(7.4, 13.2), QPointF(1.8, 7.6)}));
             p.drawLine(QPointF(1.8, 7.6), QPointF(12.6, 8));
             p.setBrush(c);
             p.drawEllipse(QPointF(14, 12.4), 1.1, 1.6);
         }},
        {"laser", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QPointF(8, 8), 2, 2);
             for (int k = 0; k < 8; ++k) {
                 const double a = k * 3.14159265 / 4;
                 p.drawLine(QPointF(8 + 4.2 * std::cos(a), 8 + 4.2 * std::sin(a)), QPointF(8 + 6.4 * std::cos(a), 8 + 6.4 * std::sin(a)));
             }
         }},
        {"gradient", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             QLinearGradient g(2, 8, 14, 8);
             QColor e = c;
             e.setAlpha(10);
             g.setColorAt(0, c);
             g.setColorAt(1, e);
             p.setBrush(g);
             p.drawRoundedRect(QRectF(2, 3, 12, 10), 2, 2);
         }},
        {"elbow", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawPolyline(QPolygonF({QPointF(2, 4), QPointF(8, 4), QPointF(8, 12), QPointF(13, 12)}));
             p.drawPolyline(QPolygonF({QPointF(11, 9.6), QPointF(13.6, 12), QPointF(11, 14.4)}));
         }},
        {"curve", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             QPainterPath b(QPointF(2, 12.5));
             b.cubicTo(QPointF(6, 2), QPointF(9, 14), QPointF(14, 3.5));
             p.drawPath(b);
         }},
        {"group", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1.5, 1.5, 8, 8), 1.5, 1.5);
             p.drawRoundedRect(QRectF(6.5, 6.5, 8, 8), 1.5, 1.5);
         }},
        {"flip_h", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(8, 1.5), QPointF(8, 14.5));
             p.drawPolygon(QPolygonF({QPointF(6, 4), QPointF(6, 12), QPointF(1.5, 12)}));
             p.setBrush(c);
             p.drawPolygon(QPolygonF({QPointF(10, 4), QPointF(10, 12), QPointF(14.5, 12)}));
         }},
        {"flip_v", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(1.5, 8), QPointF(14.5, 8));
             p.drawPolygon(QPolygonF({QPointF(4, 6), QPointF(12, 6), QPointF(12, 1.5)}));
             p.setBrush(c);
             p.drawPolygon(QPolygonF({QPointF(4, 10), QPointF(12, 10), QPointF(12, 14.5)}));
         }},
        {"align_l", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(2, 1.5), QPointF(2, 14.5));
             p.drawRect(QRectF(4.5, 3.5, 9, 3.4));
             p.drawRect(QRectF(4.5, 9.2, 5.5, 3.4));
         }},
        {"align_hc", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(8, 1.5), QPointF(8, 14.5));
             p.drawRect(QRectF(3, 3.5, 10, 3.4));
             p.drawRect(QRectF(5, 9.2, 6, 3.4));
         }},
        {"align_r", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(14, 1.5), QPointF(14, 14.5));
             p.drawRect(QRectF(2.5, 3.5, 9, 3.4));
             p.drawRect(QRectF(6, 9.2, 5.5, 3.4));
         }},
        {"align_t", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(1.5, 2), QPointF(14.5, 2));
             p.drawRect(QRectF(3.5, 4.5, 3.4, 9));
             p.drawRect(QRectF(9.2, 4.5, 3.4, 5.5));
         }},
        {"align_vc", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(1.5, 8), QPointF(14.5, 8));
             p.drawRect(QRectF(3.5, 3, 3.4, 10));
             p.drawRect(QRectF(9.2, 5, 3.4, 6));
         }},
        {"align_b", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(1.5, 14), QPointF(14.5, 14));
             p.drawRect(QRectF(3.5, 2.5, 3.4, 9));
             p.drawRect(QRectF(9.2, 6, 3.4, 5.5));
         }},
        {"dist_h", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(1.8, 2), QPointF(1.8, 14));
             p.drawLine(QPointF(14.2, 2), QPointF(14.2, 14));
             p.drawRect(QRectF(6, 4, 4, 8));
         }},
        {"dist_v", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(2, 1.8), QPointF(14, 1.8));
             p.drawLine(QPointF(2, 14.2), QPointF(14, 14.2));
             p.drawRect(QRectF(4, 6, 8, 4));
         }},
        {"mask", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1.5, 2.5, 13, 11), 2, 2);
             p.setBrush(c);
             p.drawEllipse(QPointF(8, 8), 3, 3);
         }},
        {"adjust", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QPointF(8, 8), 6, 6);
             p.setBrush(c);
             p.drawChord(QRectF(2, 2, 12, 12), 90 * 16, 180 * 16);
         }},
        {"fx", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             letters(p, c, QRectF(0, 0, 16, 16), "fx", 11, QFont::DemiBold);
         }},
        {"present", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1.5, 2.5, 13, 9), 1.5, 1.5);
             p.drawLine(QPointF(8, 11.5), QPointF(8, 14.2));
             p.drawLine(QPointF(5, 14.4), QPointF(11, 14.4));
             p.drawPolygon(QPolygonF({QPointF(6.6, 4.8), QPointF(6.6, 9.2), QPointF(10.2, 7)}));
         }},
        {"speak", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawPolygon(QPolygonF({QPointF(2, 6), QPointF(4.6, 6), QPointF(8, 3), QPointF(8, 13), QPointF(4.6, 10), QPointF(2, 10)}));
             p.drawArc(QRectF(7.4, 5, 5, 6), -60 * 16, 120 * 16);
             p.drawArc(QRectF(7, 2.6, 8, 10.8), -55 * 16, 110 * 16);
         }},
        {"spark", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawPolygon(QPolygonF({QPointF(7, 2), QPointF(8.6, 6.4), QPointF(13, 8), QPointF(8.6, 9.6), QPointF(7, 14), QPointF(5.4, 9.6), QPointF(1, 8), QPointF(5.4, 6.4)}));
         }},
        {"template", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(1.5, 1.5, 13, 4), 1, 1);
             p.drawRoundedRect(QRectF(1.5, 8, 5, 6.5), 1, 1);
             p.drawRoundedRect(QRectF(9, 8, 5.5, 6.5), 1, 1);
         }},
        {"snap", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawArc(QRectF(3, 2, 10, 10), 180 * 16, 180 * 16);
             p.drawLine(QPointF(3, 7), QPointF(3, 2.4));
             p.drawLine(QPointF(13, 7), QPointF(13, 2.4));
             p.drawLine(QPointF(1.6, 4.6), QPointF(4.4, 4.6));
             p.drawLine(QPointF(11.6, 4.6), QPointF(14.4, 4.6));
         }},
        {"crop", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawPolyline(QPolygonF({QPointF(4.4, 1), QPointF(4.4, 11.6), QPointF(15, 11.6)}));
             p.drawPolyline(QPolygonF({QPointF(1, 4.4), QPointF(11.6, 4.4), QPointF(11.6, 15)}));
         }},
        {"brush2", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(14, 2), QPointF(7.4, 8.6));
             QPainterPath b(QPointF(7.4, 8.6));
             b.cubicTo(QPointF(3.6, 7.6), QPointF(5, 12), QPointF(1.6, 13.4));
             b.cubicTo(QPointF(5.4, 15), QPointF(9.6, 13), QPointF(7.4, 8.6));
             p.drawPath(b);
         }},
        {"close", [](QPainter& p, const QColor& c) {
             p.setPen(QPen(c, 1.5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(3.2, 3.2), QPointF(12.8, 12.8));
             p.drawLine(QPointF(12.8, 3.2), QPointF(3.2, 12.8));
         }},
        {"branch", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QPointF(4.5, 3.6), 1.7, 1.7);
             p.drawEllipse(QPointF(4.5, 12.4), 1.7, 1.7);
             p.drawEllipse(QPointF(11.5, 5), 1.7, 1.7);
             p.drawLine(QPointF(4.5, 5.4), QPointF(4.5, 10.6));
             QPainterPath b(QPointF(11.5, 6.8));
             b.cubicTo(QPointF(11.5, 9.6), QPointF(4.9, 8), QPointF(4.6, 10.4));
             p.drawPath(b);
         }},
        {"panel_bottom", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(2, 2.5, 12, 11), 2, 2);
             p.drawLine(QPointF(2, 9.6), QPointF(14, 9.6));
         }},
        {"panel_left", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(2, 2.5, 12, 11), 2, 2);
             p.drawLine(QPointF(6.3, 2.5), QPointF(6.3, 13.5));
         }},
        {"symbols", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawLine(QPointF(2.5, 3.5), QPointF(5, 3.5));
             p.drawLine(QPointF(7, 3.5), QPointF(13.5, 3.5));
             p.drawLine(QPointF(5, 8), QPointF(7, 8));
             p.drawLine(QPointF(9, 8), QPointF(13.5, 8));
             p.drawLine(QPointF(5, 12.5), QPointF(7, 12.5));
             p.drawLine(QPointF(9, 12.5), QPointF(13.5, 12.5));
             p.drawLine(QPointF(3.2, 5.4), QPointF(3.2, 12.5));
         }},
        {"case", [](QPainter& p, const QColor& c) { letters(p, c, QRectF(-1, 0, 18, 15), "Aa", 12); }},
        {"word", [](QPainter& p, const QColor& c) {
             letters(p, c, QRectF(-1, -2, 18, 15), "ab", 11);
             p.setPen(pen(c));
             p.drawLine(QPointF(2, 13.4), QPointF(14, 13.4));
             p.drawLine(QPointF(2, 11.6), QPointF(2, 13.4));
             p.drawLine(QPointF(14, 11.6), QPointF(14, 13.4));
         }},
        {"regex", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             const QPointF m(10, 6.4);
             for (double a : {0.0, 60.0, 120.0}) {
                 const double r = a * M_PI / 180;
                 const QPointF v(std::sin(r) * 4, std::cos(r) * 4);
                 p.drawLine(m - v, m + v);
             }
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawEllipse(QPointF(3.4, 12.2), 1.2, 1.2);
         }},
    };
    return d;
}

class GlyphEngine : public QIconEngine {
public:
    GlyphEngine(const QString& n, Tint t) : name_(n), tint_(t) {}

    void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const Tokens& k = t();
        QColor c = k.text2;
        switch (tint_) {
        case Tint::Auto:
            c = state == QIcon::On                                      ? k.accentText
                : mode == QIcon::Active || mode == QIcon::Selected ? k.text
                                                                        : blend(k.text, k.text2, .45);
            break;
        case Tint::Dim: c = k.text2; break;
        case Tint::Accent: c = k.accentText; break;
        case Tint::OnAccent: c = k.onAccent; break;
        case Tint::Good: c = k.good; break;
        case Tint::Warn: c = k.warn; break;
        case Tint::Bad: c = k.bad; break;
        case Tint::Info: c = k.info; break;
        }
        if (mode == QIcon::Disabled) c = alpha(k.text3, .55);
        paintIcon(p, rect, name_, c);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap pm(size);
        if (pm.isNull()) return pm;
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, pm.rect(), mode, state);
        return pm;
    }

    QIconEngine* clone() const override { return new GlyphEngine(name_, tint_); }

private:
    QString name_;
    Tint tint_;
};

class FileEngine : public QIconEngine {
public:
    FileEngine(const QString& l, const QColor& c, const QString& glyph) : letters_(l), color_(c), glyph_(glyph) {}
    void paint(QPainter* p, const QRect& r, QIcon::Mode, QIcon::State) override {
        const QColor c = t().dark ? color_ : color_.darker(150);
        if (!glyph_.isEmpty()) return paintIcon(p, r, glyph_, c);
        p->save();
        QFont f(family());
        f.setPixelSize(qMax(6, int(r.height() * (letters_.size() > 2 ? .5 : letters_.size() > 1 ? .64 : .78))));
        f.setWeight(QFont::Bold);
        p->setFont(f);
        p->setPen(c);
        p->drawText(r.adjusted(-4, 0, 4, 0), Qt::AlignCenter, letters_);
        p->restore();
    }
    QPixmap pixmap(const QSize& s, QIcon::Mode m, QIcon::State st) override {
        QPixmap pm(s);
        if (pm.isNull()) return pm;
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, pm.rect(), m, st);
        return pm;
    }
    QIconEngine* clone() const override { return new FileEngine(*this); }

private:
    QString letters_;
    QColor color_;
    QString glyph_;
};

// Windows gives Qt a font of its own, Segoe UI 9 pt, for some kinds of widget: lists, trees, tables and combo box
// lists (QAbstractItemView), menus, the menu bar, tooltips (QTipLabel), the status bar, message boxes, dock and MDI
// titles. Qt keeps those apart from the app's font and puts them back each time the style is set: setStyle(), the
// first style sheet, clearing the sheet. So an app that sets EG Tessel and then a style sheet still draws all of them
// in Segoe UI. They're given the app's family by name after the sheet (restyle) and after Windows' settings change
// (Polisher); their sizes stay as Windows has them. The other names are kinds Qt can be given a font for on other
// versions: left alone unless they come with one of their own.
// EG Tessel's line is 2 px shorter than Segoe UI's at 12 px (14 against 16), so the rows of menus, the menu bar,
// tooltips, headers and table cells have 1 px more padding above and below than they had: each is as tall as before.
// Lists, trees and combo box lists need none: their min-height decides.
void keepFonts() {
    if (!qApp) return;
    const QFont want = QApplication::font();
    QList<const char*> changed;
    for (const char* kind : {"QAbstractItemView", "QMenu", "QMenuBar", "QTipLabel", "QStatusBar", "QMessageBox", "QDockWidgetTitle",
                             "QMdiSubWindowTitleBar", "QMenuItem", "QListView", "QHeaderView", "QComboMenuItem", "QComboLineEdit",
                             "QLabel", "QPushButton", "QCheckBox", "QRadioButton", "QToolButton", "QTabButton"}) {
        QFont f = QApplication::font(kind);
        if (f.families() == want.families()) continue;
        f.setFamilies(want.families());
        for (const QFont::Tag& tag : want.featureTags()) f.setFeature(tag, want.featureValue(tag));  // tnum and the like
        QApplication::setFont(f, kind);
        changed << kind;
    }
    if (changed.isEmpty()) return;
    // Qt tells the widgets inside windows, not windows of these kinds (menus, a list on its own): tell them
    QEvent e(QEvent::ApplicationFontChange);
    for (QWidget* w : QApplication::topLevelWidgets())
        for (const char* kind : changed)
            if (w->inherits(kind)) {
                QCoreApplication::sendEvent(w, &e);
                break;
            }
}

// rounded corners for the windows Qt makes by itself: menus, tooltips, combo box lists
class Polisher : public QObject {
public:
    using QObject::QObject;
    // buttons can be reached with Tab; clicking them still leaves the keyboard where it was
    static void reach(QWidget* w) {
        auto* b = qobject_cast<QToolButton*>(w);
        if (!b || b->objectName().startsWith("caption") || b->objectName() == "stripMore" || b->objectName() == "tabClose" || b->property("picture").toBool()) return;
        if (b->inherits("QMenuBarExtension") || (b->parentWidget() && b->parentWidget()->inherits("QTabBar"))) return;
        if (access::opt().tabButtons && b->focusPolicy() == Qt::NoFocus) {
            b->setFocusPolicy(Qt::TabFocus);
            b->setProperty("reached", true);
        } else if (!access::opt().tabButtons && b->property("reached").toBool()) {
            b->setFocusPolicy(Qt::NoFocus);
        }
        if (b->accessibleName().isEmpty() && b->text().isEmpty()) {
            static const QRegularExpression tags("<[^>]*>");
            b->setAccessibleName(b->toolTip().section("<", 0, 0).remove(tags).trimmed());
        }
    }
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() == QEvent::Polish && o->isWidgetType()) reach(static_cast<QWidget*>(o));
        if (e->type() == QEvent::ThemeChange) {  // Windows' settings changed: Qt may give its own fonts back
            static bool due = false;             // once, after the change has settled, however many windows hear of it
            if (!due) {
                due = true;
                QTimer::singleShot(0, qApp, [] {
                    due = false;
                    keepFonts();
                });
            }
        }
        if (e->type() == QEvent::Show && o->isWidgetType()) {
            auto* w = static_cast<QWidget*>(o);
            if (w->isWindow() && (w->inherits("QMenu") || w->inherits("QTipLabel") ||
                                  w->inherits("QComboBoxPrivateContainer") || w->property("rounded").toBool()))
                roundPopup(w);
        }
        return false;
    }
};
}  // namespace

const Tokens& t() { return tok; }

Notifier* notifier() {
    static Notifier n;
    return &n;
}

const QVector<ThemeInfo>& themes() {
    static const QVector<ThemeInfo> v = {
        {"dark", "Dark"}, {"graphite", "Graphite"}, {"midnight", "Midnight"}, {"light", "Light"}};
    return v;
}

const QVector<AccentInfo>& accents() {
    static const QVector<AccentInfo> v = {
        {"orange", "Orange", QColor("#ff7a3d")}, {"amber", "Amber", QColor("#f5b53d")},
        {"green", "Green", QColor("#4cc38a")},      {"teal", "Teal", QColor("#35c0c4")},
        {"blue", "Blue", QColor("#5b9dff")},        {"violet", "Violet", QColor("#a383ff")},
        {"rose", "Rose", QColor("#ff6f9c")}};
    return v;
}

QString themeId() { return curTheme; }
QString accentId() { return curAccent; }

void paintIcon(QPainter* p, const QRectF& r, const QString& name, const QColor& c) {
    p->save();
    p->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const auto d = drawn().constFind(name);
    const double s = qMin(r.width(), r.height());
    if (d != drawn().constEnd()) {
        p->translate(r.x() + (r.width() - s) / 2, r.y() + (r.height() - s) / 2);
        p->scale(s / 16, s / 16);
        p->setBrush(Qt::NoBrush);
        (*d)(*p, c);
    } else {
        QFont f;
        f.setFamilies({"Segoe Fluent Icons", "Segoe MDL2 Assets"});  // Windows 11, Windows 10
        // looking for other fonts with these characters would load every font on the PC, at every start
        // (and colour fringes from sub-pixel smoothing make icons look dirty)
        f.setStyleStrategy(QFont::StyleStrategy(QFont::NoFontMerging | QFont::NoSubpixelAntialias));
        f.setPixelSize(qMax(1, int(s)));
        p->setFont(f);
        p->setPen(c);
        p->drawText(r.adjusted(-4, -4, 4, 4), Qt::AlignCenter, QString(QChar(glyphs().value(name, u'?'))));
    }
    p->restore();
}

QPixmap pixmap(const QString& name, int size, const QColor& c, double dpr) {
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintIcon(&p, QRectF(0, 0, size, size), name, c);
    return pm;
}

QIcon icon(const QString& name, Tint tint) { return QIcon(new GlyphEngine(name, tint)); }

QIcon fileIcon(const QString& fileName, bool dir, bool open) {
    static QHash<QString, QIcon> cache;
    struct K {
        const char* ext;
        const char* letters;
        const char* color;
    };
    static const QHash<QString, QPair<QString, QColor>> kinds = [] {
        const K list[] = {
            {"py pyw pyi", "Py", "#5aa0e0"}, {"js mjs cjs", "JS", "#f0d04c"}, {"ts mts cts", "TS", "#4d9be6"},
            {"jsx", "JX", "#5ac8e0"}, {"tsx", "TX", "#5ac8e0"}, {"json jsonc json5", "{}", "#e0b84c"},
            {"html htm xhtml", "<>", "#f0764c"}, {"css", "#", "#5a9cf0"}, {"scss sass less styl", "#", "#e06c9c"},
            {"c", "C", "#7aa6e0"}, {"h", "H", "#b08ae0"}, {"cpp cc cxx", "C+", "#6a9ce8"},
            {"hpp hh hxx", "H+", "#b08ae0"}, {"cs", "C#", "#8ccf6a"}, {"java", "J", "#e8925a"},
            {"kt kts", "K", "#b98aff"}, {"swift", "Sw", "#ff8a4c"}, {"go", "Go", "#5accd8"}, {"rs", "Rs", "#e0936a"},
            {"rb", "Rb", "#e0605a"}, {"php", "Ph", "#9a9ce0"}, {"lua luau", "Lu", "#6a8cf0"},
            {"sh bash zsh fish", "$_", "#8ccf6a"}, {"ps1 psm1", ">_", "#5a9cf0"}, {"bat cmd", "::", "#a0a8b0"},
            {"pdf", "PDF", "#e0564c"}, {"sql", "Sq", "#e0b84c"}, {"md markdown", "M", "#6aa8e8"}, {"txt log", "T", "#a0a0aa"},
            {"xml svg xaml", "<>", "#8ccf6a"}, {"yaml yml", "Y", "#e06c75"}, {"toml ini cfg conf", "=", "#a0a8b0"},
            {"vue", "V", "#5ccf9a"}, {"svelte", "S", "#ff6a4c"}, {"dart", "D", "#5accd8"}, {"zig", "Z", "#f0b04c"},
            {"hs", "Hs", "#b08ae0"}, {"ml mli", "ML", "#e8925a"}, {"ex exs", "Ex", "#b08ae0"}, {"erl", "Er", "#e0605a"},
            {"clj cljs", "()", "#8ccf6a"}, {"scala", "Sc", "#e0605a"}, {"r", "R", "#6aa8e8"}, {"jl", "Jl", "#b08ae0"},
            {"pl pm", "Pl", "#6aa8e8"}, {"asm s", "As", "#a0a8b0"},
            {"glsl hlsl wgsl frag vert metal", "Gl", "#5accd8"}, {"tex", "Tx", "#8ccf6a"}, {"gd", "Gd", "#5a9cf0"},
            {"sol", "So", "#a0a8c0"}, {"nim", "N", "#f0d04c"}, {"f90 f95 f", "F", "#b08ae0"},
            {"vb vbs bas", "Vb", "#5aa0e0"}, {"cmake", "Cm", "#8ccf6a"}};
        QHash<QString, QPair<QString, QColor>> h;
        for (auto& k : list)
            for (auto& e : QString::fromLatin1(k.ext).split(' '))
                h.insert(e, {QString::fromLatin1(k.letters), QColor(QLatin1String(k.color))});
        return h;
    }();
    if (dir) {
        const QString key = open ? "<dir-open>" : "<dir>";
        if (!cache.contains(key)) cache.insert(key, QIcon(new FileEngine({}, QColor("#a8a8b4"), open ? "folder_open" : "folder")));
        return cache[key];
    }
    QString ext = QFileInfo(fileName).suffix().toLower();
    if (QFileInfo(fileName).fileName().toLower() == "cmakelists.txt") ext = "cmake";
    if (!cache.contains(ext)) {
        QIcon i;
        static const QStringList pics = {"png", "jpg", "jpeg", "gif", "webp", "bmp", "ico"};
        if (kinds.contains(ext)) i = QIcon(new FileEngine(kinds[ext].first, kinds[ext].second, {}));
        else if (ext == "freepad" || ext == "egboard") i = QIcon(new FileEngine({}, QColor("#ff7a3d"), "board"));
        else if (pics.contains(ext)) i = QIcon(new FileEngine({}, QColor("#8ccf6a"), "image"));
        else i = QIcon(new FileEngine({}, QColor("#8b8b95"), "note"));
        cache.insert(ext, i);
    }
    return cache[ext];
}

void setButtonIcon(QToolButton* b, const QString& name, Tint tint) { b->setIcon(icon(name, tint)); }

QIcon badged(const QIcon& i) {
    QIcon out;
    for (int k : {1, 2}) {
        QPixmap pm(16 * k, 16 * k);
        pm.setDevicePixelRatio(k);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        i.paint(&p, QRect(0, 0, 16, 16));
        p.setPen(Qt::NoPen);
        p.setBrush(tok.accent);
        p.drawRoundedRect(QRectF(11, 9, 5, 7), 1.5, 1.5);
        out.addPixmap(pm);
    }
    return out;
}

QToolButton* iconButton(const QString& name, const QString& tipText, int size, bool checkable, QWidget* parent) {
    auto* b = new QToolButton(parent);
    b->setIcon(icon(name));
    b->setIconSize(QSize(size, size));
    b->setFixedSize(size + 14, size + 14);
    b->setToolTip(tipText);
    b->setAccessibleName(tipText.section('<', 0, 0).trimmed());
    b->setCheckable(checkable);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

QFrame* vline(QWidget* parent) {
    auto* f = new QFrame(parent);
    f->setObjectName("vline");
    return f;
}

QLabel* label(const QString& english, Type type, const char* role) {
    const QString text = tx(english);
    auto* l = new QLabel(text);
    l->setFont(font(type));
    if (role) l->setProperty("role", role);
    return l;
}

QString tip(const QString& what, const QString& keys) {
    if (keys.isEmpty()) return tx(what);
    return QString("%1 (%2)").arg(tx(what), keys);
}

// EG Tessel, the EG apps' own typeface, is built in: the static, hinted weights Freepad uses (Regular, Italic,
// SemiBold, Bold). Loaded once, before the first text; without them (a build without assets/fonts) Segoe UI, but not
// "Segoe UI Variable": finding its optical sizes doubles the time the app takes to start.
QString family() {
    static const QString f = [] {
        int ok = 0;
        for (const char* s : {"Regular", "Italic", "SemiBold", "Bold"}) {
            QFile file(QStringLiteral(":/fonts/EGTessel-%1.ttf").arg(QLatin1String(s)));
            if (file.open(QIODevice::ReadOnly) && QFontDatabase::addApplicationFontFromData(file.readAll()) >= 0) ++ok;
        }
        return ok == 4 ? QStringLiteral("EG Tessel") : QStringLiteral("Segoe UI");
    }();
    return f;
}

QFont font(Type type) {
    const QString base = family();
    QFont f(base);
    const bool own = access::opt().uiFont && !access::opt().readingFont.isEmpty();
    if (own) f.setFamily(access::opt().readingFont);
    auto set = [&](int px, QFont::Weight w) {
        // both keep their semibold under a family of its own name, as Windows' older font menus want
        if (w == QFont::DemiBold && !own) f.setFamily(base + (base == "Segoe UI" ? " Semibold" : " SemiBold"));
        f.setPixelSize(px);
        f.setWeight(w);
    };
    switch (type) {
    case Type::Caption: set(11, QFont::Normal); break;
    case Type::Body: set(13, QFont::Normal); break;
    case Type::Strong: set(13, QFont::DemiBold); break;
    case Type::Subtitle: set(15, QFont::DemiBold); break;
    case Type::Title: set(20, QFont::DemiBold); break;
    case Type::Display: set(30, QFont::DemiBold); break;
    }
    return f;
}

QString monoFamily() {
    // asking for one family at a time: listing all installed fonts takes half a second
    static const QString fam = [] {
        for (const char* f : {"Cascadia Mono", "Consolas"}) {
            const QString name = QString::fromLatin1(f);
            if (QFontInfo(QFont(name)).family() == name) return name;
        }
        return QStringLiteral("Courier New");
    }();
    return fam;
}

bool motion() { return access::motion(); }

void roundPopup(QWidget* w) {
    const HWND h = reinterpret_cast<HWND>(w->winId());
    const int round = w->inherits("QTipLabel") ? 3 : 2;  // DWMWCP_ROUNDSMALL, DWMWCP_ROUND
    DwmSetWindowAttribute(h, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &round, sizeof(round));
    const COLORREF c = RGB(tok.border.red(), tok.border.green(), tok.border.blue());
    DwmSetWindowAttribute(h, 34 /* DWMWA_BORDER_COLOR */, &c, sizeof(c));
}

// ---------------------------------------------------------------- stylesheet
static const char* STYLESHEET = R"CSS(
* { outline: none; }
QMainWindow, QDialog { background: @window; }
QWidget { color: @text; }
QToolTip { background: @raised; color: @text; border: none; padding: 6px 8px; }
QMenuBar { background: @window; border: none; padding: 1px 6px; }
QMenuBar::item { padding: 5px 10px; background: transparent; border-radius: 5px; color: @text2; }
QMenuBar::item:selected { background: @hover; color: @text; }
QMenu { background: @raised; border: none; padding: 5px; }
QMenu::item { padding: 7px 28px 7px 12px; border-radius: 5px; margin: 0 1px; }
QMenu::item:selected { background: @accentSoft; color: @text; }
QMenu::item:disabled { color: @text3; background: transparent; }
QMenu::separator { height: 1px; background: @line; margin: 5px 6px; }
QMenu::icon { padding-left: 8px; }
QMenu::indicator { width: 14px; height: 14px; padding-left: 8px; }
QToolButton { border: none; border-radius: 6px; padding: 0; background: transparent; }
QToolButton:hover { background: @fxHover; }
QToolButton:pressed { background: @fxPressed; }
QToolButton:checked { background: @fxChecked; color: @accentText; }
QToolButton:disabled { color: @text3; }
QToolButton::menu-indicator { image: none; width: 0; }
QToolButton[kind="text"] { padding: 4px 10px; color: @text2; }
QToolButton[kind="text"]:hover { color: @text; }
QToolButton[kind="text"]:checked { color: @accentText; }
QPushButton { background: @raised; border: 1px solid @border; border-radius: 6px; padding: 5px 14px; min-height: 18px; }
QPushButton:hover { background: @fxRaised; }
QPushButton:pressed { background: @raised; color: @text2; }
QPushButton:focus { border-color: @accent; }
QPushButton[accent="true"] { background: @accent; color: @onAccent; border: 1px solid @accent; font-weight: 600; }
QPushButton[accent="true"]:hover { background: @fxAccent; border-color: @fxAccent; }
QPushButton[accent="true"]:disabled { background: @raised; color: @text3; border-color: @border; }
QPushButton[kind="ghost"] { background: transparent; border-color: transparent; color: @text2; }
QPushButton[kind="ghost"]:hover { background: @fxHover; color: @text; }
QPushButton[kind="link"] { background: transparent; border: none; color: @accentText; padding: 2px 0; text-align: left; }
QPushButton[kind="link"]:hover { text-decoration: underline; }
QPushButton[kind="heading"] { background: transparent; border: none; color: @text2; padding: 2px 2px; text-align: left; }
QPushButton[kind="heading"]:hover { color: @accentText; }
QPushButton:disabled { color: @text3; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit {
    background: @field; border: 1px solid @border; border-radius: 6px; padding: 4px 8px;
    selection-background-color: @selection; selection-color: @text;
}
QLineEdit:hover, QSpinBox:hover, QComboBox:hover { border-color: @borderHover; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QComboBox:on { border-color: @fxFocus; }
QLineEdit:disabled, QSpinBox:disabled, QComboBox:disabled { color: @text3; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox::down-arrow { image: url(:/ui/down-@mode.png); width: 10px; height: 10px; }
QComboBox QAbstractItemView { background: @raised; border: none; padding: 4px; outline: none; selection-background-color: @accentSoft; selection-color: @text; }
QComboBox QAbstractItemView::item { min-height: 26px; border-radius: 5px; padding: 0 8px; }
QSpinBox::up-button, QDoubleSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::down-button { width: 0; border: none; }
QSlider::groove:horizontal { height: 4px; background: @track; border-radius: 2px; }
QSlider::sub-page:horizontal { background: @accent; border-radius: 2px; }
QSlider::handle:horizontal { background: @knob; width: 14px; height: 14px; margin: -5px 0; border-radius: 7px; }
QSlider::handle:horizontal:hover { background: @knobHover; }
QSlider::sub-page:horizontal:disabled { background: @text3; }
QSplitter::handle { background: @line; }
QSplitter::handle:horizontal { width: 1px; }
QSplitter::handle:vertical { height: 1px; }
QSplitter::handle:hover { background: @accent; }
QScrollBar:horizontal { height: 12px; background: transparent; margin: 0; }
QScrollBar:vertical { width: 12px; background: transparent; margin: 0; }
QScrollBar::handle { background: @scroll; border-radius: 3px; min-width: 28px; min-height: 28px; margin: 3px; }
QScrollBar::handle:hover { background: @scrollHover; border-radius: 4px; margin: 2px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QAbstractScrollArea::corner { background: transparent; }
QCheckBox { spacing: 8px; }
QCheckBox::indicator { width: 16px; height: 16px; border: 1px solid @border; border-radius: 4px; background: @field; }
QCheckBox::indicator:hover { border-color: @accent; }
QCheckBox::indicator:checked { background: @accent; border: 1px solid @accent; image: url(:/ui/check-@mode.png); }
QLabel { background: transparent; }
QLabel[role="dim"], QLabel[role="panelTitle"] { color: @text2; }
QLabel[role="hint"] { color: @text3; }
QLabel[role="accent"] { color: @accentText; }
QTreeView, QListView { background: transparent; border: none; outline: none; }
QListView { show-decoration-selected: 1; }
QTreeView { show-decoration-selected: 0; }
QTreeView::item, QListView::item { min-height: 26px; border-radius: 5px; padding-left: 2px; color: @text; }
QListView::item:hover { background: @hover; }
QListView::item:selected { background: @accentSoft; color: @text; }
QTreeView::item:hover, QTreeView::item:selected { background: transparent; }
QTreeView::branch, QTreeView::branch:selected, QTreeView::branch:hover { background: transparent; }
QTableView { background: @editor; alternate-background-color: @panel; color: @text; border: none; outline: none; gridline-color: @line; selection-background-color: @accentSoft; selection-color: @text; }
QTableView::item { padding: 3px 6px; }
QHeaderView { background: @panel; border: none; }
QHeaderView::section { background: @panel; color: @text2; border: none; border-right: 1px solid @line; border-bottom: 1px solid @line; padding: 6px 8px; }
QHeaderView::section:vertical { color: @text3; padding: 3px 8px; }
QTableCornerButton::section { background: @panel; border: none; border-right: 1px solid @line; border-bottom: 1px solid @line; }
QScrollArea { background: transparent; border: none; }

QWidget#titleBar, QWidget#menuRow { background: @window; }
QTextBrowser#markdownView { background: @editor; border: none; border-left: 1px solid @line; }
QToolButton#chip { background: @raised; color: @text2; border: 1px solid @border; border-radius: 11px; padding: 1px 9px; }
QToolButton#chip:hover { color: @text; }
QToolButton#chip:checked { background: @accentSoft; color: @accentText; border-color: @accent; }
QWidget#lockScreen { background: @editor; }
QTabBar#tabs { background: transparent; border: none; }
QTabBar#tabs::tab { background: transparent; color: @text2; padding: 0 4px 0 10px; margin: 6px 2px 5px 2px; height: 31px; border-radius: 7px; min-width: 40px; max-width: 210px; }
QTabBar#tabs::tab:hover { background: @fxHover; color: @text; }
QTabBar#tabs::tab:selected { background: @fxTab; color: @text; }
QTabBar#tabs[plain="true"]::tab:selected { background: @tabActive; }
QTabBar#tabs::scroller { width: 24px; }
QTabBar#tabs QToolButton { background: @window; border-radius: 5px; }
QTabBar#tabs QToolButton::left-arrow { image: url(:/ui/left-@mode.png); width: 10px; height: 10px; }
QTabBar#tabs QToolButton::right-arrow { image: url(:/ui/right-@mode.png); width: 10px; height: 10px; }
QTabBar#tabs QToolButton:hover { background: @raised; }
QTabBar#tabs QToolButton#tabClose { background: transparent; }
QTabBar#tabs QToolButton#tabClose:hover { background: @fxPressed; }
QToolButton#caption { border-radius: 0; }
QToolButton#caption:hover, QToolButton#caption[hot="true"] { background: @fxHover; }
QToolButton#captionClose { border-radius: 0; }
QToolButton#captionClose:hover { background: @fxClose; }
QFrame#pane { border: none; }
QFrame#pane[split="true"] { border-top: 2px solid @window; }
QFrame#pane[active="true"] { border-top: 2px solid @accent; }
QLabel#throughNote { background: @accent; color: @onAccent; border-radius: 12px; padding: 4px 14px; font-weight: 600; }
QWidget#rail { background: @window; border-right: 1px solid @line; }
QWidget#rail QToolButton { border-radius: 8px; }
QWidget#sidebar { background: @panel; }
QWidget#bottomPanel { background: @panel; border-top: 1px solid @line; }
QWidget#codeBar { background: @editor; border-bottom: 1px solid @line; }
QWidget#findBar { background: @raised; border: 1px solid @border; border-radius: 10px; }
QToolButton#crumb { color: @text2; padding: 2px 5px; border-radius: 4px; }
QToolButton#crumb:hover { color: @text; }
QToolButton#runButton { color: @text; padding: 0 10px; border-radius: 6px; }
QToolButton#runButton:hover { background: @fxChecked; }
QToolButton#panelTab { color: @text2; padding: 0 10px; border-radius: 6px; }
QToolButton#panelTab:hover { color: @text; }
QToolButton#panelTab:checked { color: @text; background: @fxHover; }
QStatusBar { background: @window; color: @text2; border-top: 1px solid @line; }
QStatusBar::item { border: none; }
QToolButton#statusButton { color: @text2; padding: 2px 8px; border-radius: 4px; }
QToolButton#statusButton:hover { color: @text; background: @fxHover; }
QPlainTextEdit#editor { background: @editor; border: none; border-radius: 0; padding: 0; }
QWidget#layersPanel { background: @panel; border-left: 1px solid @line; }
QWidget#stripBody { background: transparent; }
QScrollArea#strip { background: transparent; border: none; }
QToolButton#stripMore { background: @raised; border-radius: 5px; }
QFrame#vline { background: @line; max-width: 1px; min-width: 1px; margin: 7px 4px; border: none; }
QFrame#hline { background: @line; max-height: 1px; min-height: 1px; border: none; }
QFrame#popup { background: @raised; border: none; }
QFrame#card { background: @panel; border: 1px solid @line; border-radius: 10px; }
QToolButton#segment { background: transparent; color: @text2; border-radius: 5px; padding: 0 10px; }
QToolButton#segment:hover { color: @text; }
QToolButton#segment:checked { background: @fxSeg; color: @text; }
QListView#palette { background: transparent; border: none; }
QListView#palette::item { min-height: 34px; border-radius: 6px; }
QLineEdit#paletteField { background: transparent; border: none; border-radius: 0; padding: 4px 4px; }
QListView#navList::item { min-height: 34px; border-radius: 7px; padding-left: 6px; }
QListView#navList { padding: 4px; }
)CSS";

static QString override_;

static void restyle(QApplication& app) {
    QColor ac = accents().first().color;
    for (auto& a : accents())
        if (a.id == curAccent) ac = a.color;
    tok = build(override_.isEmpty() ? curTheme : override_, ac);
    app.styleHints()->setColorScheme(tok.dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);

    QPalette pal;
    auto put = [&](QPalette::ColorRole r, const QColor& c) { pal.setColor(r, c); };
    put(QPalette::Window, tok.window);
    put(QPalette::WindowText, tok.text);
    put(QPalette::Base, tok.editor);
    put(QPalette::AlternateBase, tok.panel);
    put(QPalette::ToolTipBase, tok.raised);
    put(QPalette::ToolTipText, tok.text);
    put(QPalette::Text, tok.text);
    put(QPalette::Button, tok.raised);
    put(QPalette::ButtonText, tok.text);
    put(QPalette::BrightText, Qt::white);
    put(QPalette::Highlight, blend(tok.editor, tok.accent, tok.dark ? .42 : .3));
    put(QPalette::HighlightedText, tok.text);
    put(QPalette::Link, tok.info);
    put(QPalette::PlaceholderText, tok.text3);
    put(QPalette::Accent, tok.accent);
    for (auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) pal.setColor(QPalette::Disabled, r, tok.text3);
    app.setPalette(pal);

    const auto& ac2 = access::opt();
    auto rgba = [](const QColor& c) {
        return QString("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
    };
    QVector<QPair<QString, QColor>> vars = {
        {"@window", tok.window}, {"@panel", tok.panel}, {"@raisedHover", blend(tok.raised, tok.text, .07)},
        {"@raised", tok.raised}, {"@editor", tok.editor}, {"@field", tok.field}, {"@line", tok.line},
        {"@borderHover", blend(tok.border, tok.text, .18)}, {"@border", tok.border}, {"@text2", tok.text2},
        {"@text3", tok.text3}, {"@text", tok.text}, {"@accentSoft", tok.accentSoft}, {"@accentHover", tok.accentHover},
        {"@accentText", tok.accentText}, {"@accent", tok.accent}, {"@onAccent", tok.onAccent}, {"@hover", tok.hover},
        {"@pressed", tok.pressed}, {"@tabActive", tok.dark ? blend(tok.window, Qt::white, .085) : QColor(Qt::white)},
        {"@selection", blend(tok.field, tok.accent, tok.dark ? .42 : .3)}, {"@track", blend(tok.panel, tok.text, .16)},
        {"@knobHover", tok.dark ? QColor(Qt::white) : tok.accentHover}, {"@knob", tok.dark ? QColor("#e6e6ea") : tok.accent},
        {"@scrollHover", alpha(tok.text, .34)}, {"@scroll", alpha(tok.text, .18)}, {"@segOn", blend(tok.field, tok.text, tok.dark ? .13 : .1)}};
    // with animations, what is pointed at, pressed or chosen is painted by motionfx
    const bool fx = motion::on();
    const QColor none(0, 0, 0, 0);
    vars << QPair<QString, QColor>{"@fxHover", fx ? none : tok.hover} << QPair<QString, QColor>{"@fxPressed", fx ? none : tok.pressed} << QPair<QString, QColor>{"@fxChecked", fx ? none : tok.accentSoft}
         << QPair<QString, QColor>{"@fxRaised", fx ? tok.raised : blend(tok.raised, tok.text, .07)} << QPair<QString, QColor>{"@fxAccent", fx ? tok.accent : tok.accentHover} << QPair<QString, QColor>{"@fxFocus", fx && !ac2.strongFocus ? tok.border : tok.accent}
         << QPair<QString, QColor>{"@fxTab", fx ? none : tok.dark ? blend(tok.window, Qt::white, .085) : QColor(Qt::white)} << QPair<QString, QColor>{"@fxClose", fx ? none : QColor("#c42b1c")}
         << QPair<QString, QColor>{"@fxSeg", fx ? none : blend(tok.field, tok.text, tok.dark ? .13 : .1)};
    // longer names first, so @text doesn't eat the start of @text2
    std::sort(vars.begin(), vars.end(), [](auto& a, auto& b) { return a.first.size() > b.first.size(); });
    QString css = QString::fromUtf8(STYLESHEET);
    if (highContrast())  // edges instead of shades
        css += "QMenu, QToolTip, QFrame#popup { border: 1px solid @border; } QToolButton:hover { border: 1px solid @border; } QToolButton:checked { border: 1px solid @accent; }"
               "QMenu::item:selected { border: 1px solid @accent; } QTabBar#tabs::tab:selected { border: 1px solid @accent; } QPushButton { border: 1px solid @border; }"
               "QSlider::groove:horizontal { background: @border; } QListView::item:selected { border: 1px solid @accent; } QScrollBar::handle { background: @border; }"
               "QToolButton#panelTab:checked, QToolButton#segment:checked { border: 1px solid @accent; }";
    css += ac2.strongFocus ? QString("QToolButton:focus, QPushButton:focus, QCheckBox:focus, QListView:focus, QTreeView:focus, QComboBox:focus, QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus { border: 3px solid @accent; }"
                                     "QTabBar#tabs::tab:focus { border: 2px solid @accent; } QSlider:focus { border: 2px solid @accent; border-radius: 4px; }")
                           : QString("QToolButton:focus { border: 1px solid @accent; } QSlider:focus { border: 1px solid @accent; border-radius: 4px; }");
    if (ac2.bigTargets)
        css += "QScrollBar:horizontal { height: 20px; } QScrollBar:vertical { width: 20px; } QScrollBar::handle { border-radius: 6px; min-width: 44px; min-height: 44px; }"
               "QSplitter::handle:horizontal { width: 7px; } QSplitter::handle:vertical { height: 7px; } QSlider::handle:horizontal { width: 22px; height: 22px; margin: -9px 0; border-radius: 11px; }"
               "QMenu::item { padding: 11px 34px 11px 16px; } QTreeView::item, QListView::item { min-height: 34px; } QCheckBox::indicator { width: 22px; height: 22px; }";
    css.replace("@mode", tok.dark ? "dark" : "light");
    for (auto& [k, v] : vars) css.replace(k, v.alpha() == 255 ? v.name() : rgba(v));
    app.setStyleSheet(css);
    keepFonts();  // after the sheet, which gives lists, menus and tooltips Windows' own font again
}

void set(const QString& th, const QString& ac) {
    if (th == curTheme && ac == curAccent && tok.text.isValid()) return;
    curTheme = th;
    curAccent = ac;
    if (!qApp) return;
    restyle(*qApp);
    emit notifier()->changed();
}

void setOverride(const QString& id) {
    if (id == override_) return;
    override_ = id;
    if (!qApp || !tok.text.isValid()) return;
    restyle(*qApp);
    emit notifier()->changed();
}

bool highContrast() { return override_.startsWith("contrast") || curTheme.startsWith("contrast"); }

void refresh() {
    if (!qApp || !tok.text.isValid()) return;
    if (const QFont f = font(Type::Body); qApp->font() != f) {
        qApp->setStyleSheet({});  // with one in place, lists would forget the heights of their rows
        qApp->setFont(f);
    }
    restyle(*qApp);  // which gives lists, menus and tooltips the new family (keepFonts)
    for (auto* w : QApplication::allWidgets()) Polisher::reach(w);
    emit notifier()->changed();
}

void apply(QApplication& app) {
    QApplication::setStyle("Fusion");
    app.setFont(font(Type::Body));
    app.installEventFilter(new Polisher(&app));
    motion::install();
    restyle(app);
}
}  // namespace theme
