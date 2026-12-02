// Colours written in code: "#ff7a3d", "rgb(255 122 61)", "hsl(19, 100%, 62%)", Color(0xFFFF7A3D).
#pragma once
#include <QColor>
#include <QString>
#include <QVector>

namespace swatches {
struct Found {
    int col = 0, length = 0;
    QColor color;
};
QVector<Found> in(const QString& line, bool style);  // style: a language of looks, where "#abc" is nothing else
QString written(const QColor& c, const QString& as);  // in the way the other one is
bool styleLanguage(const QString& name);
}  // namespace swatches
