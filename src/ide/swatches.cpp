#include "swatches.h"

#include <QRegularExpression>
#include <cmath>
#include <QSet>

namespace swatches {
namespace {
const QRegularExpression& hex() {
    static const QRegularExpression re(R"((?<![\w&#/])#([0-9a-fA-F]{8}|[0-9a-fA-F]{6}|[0-9a-fA-F]{3,4})(?![\w-]))");
    return re;
}
const QRegularExpression& func() {
    static const QRegularExpression re(R"(\b(rgb|hsl)a?\(\s*([\d.]+)(%|deg)?\s*[,\s]\s*([\d.]+)(%)?\s*[,\s]\s*([\d.]+)(%)?\s*(?:[,/]\s*([\d.]+)(%)?\s*)?\))", QRegularExpression::CaseInsensitiveOption);
    return re;
}
const QRegularExpression& zero() {
    static const QRegularExpression re(R"((?<=Color\()0x([0-9a-fA-F]{8}))");
    return re;
}

QColor fromHex(QString h) {
    if (h.size() < 5) {
        QString w;
        for (QChar c : std::as_const(h)) w += QString(2, c);
        h = w;
    }
    bool ok = false;
    const uint v = h.toUInt(&ok, 16);
    return h.size() == 8 ? QColor((v >> 24) & 255, (v >> 16) & 255, (v >> 8) & 255, v & 255) : QColor((v >> 16) & 255, (v >> 8) & 255, v & 255);
}

QColor fromFunc(const QRegularExpressionMatch& m) {
    auto num = [&](int i) { return m.captured(i).toDouble(); };
    const double a = m.captured(8).isEmpty() ? 1 : qBound(0.0, num(8) / (m.captured(9) == "%" ? 100 : 1), 1.0);
    QColor c;
    if (m.captured(1).compare("rgb", Qt::CaseInsensitive) == 0) {
        auto one = [&](int i, bool pct) { return qBound(0, qRound(num(i) * (pct ? 2.55 : 1)), 255); };
        c = QColor(one(2, m.captured(3) == "%"), one(4, m.captured(5) == "%"), one(6, m.captured(7) == "%"));
    } else {
        c = QColor::fromHslF(float(std::fmod(num(2), 360.0) / 360.0), float(qBound(0.0, num(4) / 100, 1.0)), float(qBound(0.0, num(6) / 100, 1.0))).toRgb();
    }
    c.setAlphaF(float(a));
    return c;
}
}  // namespace

bool styleLanguage(const QString& name) {
    static const QSet<QString> s{"CSS", "SCSS", "LESS", "Sass", "Stylus", "HTML", "XML", "SVG", "QML", "PostCSS", "Vue", "Svelte"};
    return s.contains(name) || name.startsWith("HTML") || name.startsWith("CSS");
}

QVector<Found> in(const QString& line, bool style) {
    QVector<Found> l;
    const bool h = line.contains('#'), f = line.contains(QLatin1String("rgb"), Qt::CaseInsensitive) || line.contains(QLatin1String("hsl"), Qt::CaseInsensitive);
    if (h)
        for (auto it = hex().globalMatch(line); it.hasNext();) {
            const auto m = it.next();
            const QString d = m.captured(1);
            const QChar before = m.capturedStart() > 0 ? line[m.capturedStart() - 1] : QChar();
            const bool quoted = before == '"' || before == '\'' || before == '`';
            if (!style && !quoted) {  // "#add this" is a comment somewhere
                bool digit = false;
                for (QChar c : d) digit = digit || c.isDigit();
                if (d.size() < 6 || !digit) continue;
            }
            l.append({int(m.capturedStart()), int(m.capturedLength()), fromHex(d)});
        }
    if (f)
        for (auto it = func().globalMatch(line); it.hasNext();) {
            const auto m = it.next();
            const QColor c = fromFunc(m);
            if (c.isValid()) l.append({int(m.capturedStart()), int(m.capturedLength()), c});
        }
    if (line.contains(QLatin1String("Color(0x")))
        for (auto it = zero().globalMatch(line); it.hasNext();) {
            const auto m = it.next();
            bool ok = false;
            const uint v = m.captured(1).toUInt(&ok, 16);
            l.append({int(m.capturedStart()), int(m.capturedLength()), QColor((v >> 16) & 255, (v >> 8) & 255, v & 255, (v >> 24) & 255)});
        }
    std::sort(l.begin(), l.end(), [](const Found& a, const Found& b) { return a.col < b.col; });
    return l;
}

QString written(const QColor& c, const QString& as) {
    auto two = [](int v) { return QString("%1").arg(v, 2, 16, QChar('0')); };
    auto alpha = [&] { return QString::number(qRound(c.alphaF() * 100) / 100.0); };
    if (as.startsWith("0x")) {
        const QString s = two(c.alpha()) + two(c.red()) + two(c.green()) + two(c.blue());
        return "0x" + (as.mid(2) == as.mid(2).toLower() ? s : s.toUpper());
    }
    if (as.startsWith('#')) {
        QString s = two(c.red()) + two(c.green()) + two(c.blue());
        const bool hadAlpha = as.size() == 9 || as.size() == 5;
        if (hadAlpha || c.alpha() < 255) s += two(c.alpha());
        if (as.size() <= 5) {  // short, if it can stay short
            bool can = true;
            for (int i = 0; i + 1 < s.size(); i += 2) can = can && s[i] == s[i + 1];
            if (can) {
                QString k;
                for (int i = 0; i < s.size(); i += 2) k += s[i];
                s = k;
            }
        }
        return "#" + (as == as.toUpper() && as != as.toLower() ? s.toUpper() : s);
    }
    const auto m = func().match(as);
    const bool comma = as.contains(','), hadA = !m.captured(8).isEmpty() || c.alpha() < 255;
    const QString sep = comma ? ", " : " ", name = m.captured(1).toLower(), fn = as.left(as.indexOf('(')).toLower();
    QString body;
    if (name == "hsl") body = QString::number(qMax(0, c.hslHue())) + sep + QString::number(qRound(c.hslSaturationF() * 100)) + "%" + sep + QString::number(qRound(c.lightnessF() * 100)) + "%";
    else body = QString::number(c.red()) + sep + QString::number(c.green()) + sep + QString::number(c.blue());
    if (hadA) body += (comma ? ", " : " / ") + alpha();
    return (comma && hadA && !fn.endsWith('a') ? fn + "a" : fn) + "(" + body + ")";
}
}  // namespace swatches
