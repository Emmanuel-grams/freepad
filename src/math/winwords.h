// Windows' own text recogniser, for lines of words: "Solve 2x + 5 = 17". It works on the PC alone.
#pragma once
#include <QImage>
#include <QRectF>
#include <QStringList>
#include <QVector>

namespace winwords {
struct Word {
    QString text;
    QRectF where;
};
struct Line {
    QString text;
    QRectF where;
    QVector<Word> words;
};
bool possible();
QVector<Line> read(const QImage& picture, double scale = 2);  // not on the window's thread: it waits
}  // namespace winwords
