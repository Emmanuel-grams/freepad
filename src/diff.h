// What changed between two texts, line by line and within lines.
#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

namespace diff {
struct Piece {  // lines a..a+an on the left became lines b..b+bn on the right; both empty-handed pieces are equal runs
    int a = 0, an = 0, b = 0, bn = 0;
    bool same = true;
};
QVector<Piece> lines(const QStringList& a, const QStringList& b);

struct Span {
    int start = 0, length = 0;
};
// the parts of two similar lines that differ
void words(const QString& a, const QString& b, QVector<Span>* inA, QVector<Span>* inB);
}  // namespace diff
