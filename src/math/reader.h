// Reads math that isn't text: strokes of the pen, pictures, parts of the screen.
#pragma once
#include <QImage>
#include <QPolygonF>
#include <QRect>
#include <QStringList>
#include <QVector>
#include <functional>

#include "syntax.h"

namespace reader {
struct Reading {
    QString text;       // as one would type it; a line for each formula
    QString latex;
    double sure = 0;    // 0 to 1: of what it was least sure of
    QString by;         // "small", "words" or "large"
    QString error;      // in English
    bool ok() const { return !text.isEmpty(); }
};
using Cancelled = std::function<bool()>;

// they take a moment: call them beside the window
Reading strokes(const QVector<QPolygonF>& s, const cas::Options& o, const Cancelled& cancelled = {});
Reading picture(const QImage& p, const cas::Options& o, const Cancelled& cancelled = {});

// the same formula, as the engine reads it and people write it
QString asText(const QString& latex, const cas::Options& o, bool* understood = nullptr);
bool looksLikeMath(const Reading& r, double least = .6);  // rather than a drawing

bool loaded();
qint64 memory();     // what the small reader takes while it is loaded
void unload();       // happens by itself, half a minute after it was last used

// parts of it, for tests
struct Piece {
    std::vector<float> px;  // white on black
    int w = 0, h = 0;
};
QImage drawn(const QVector<QPolygonF>& s);         // white on black, the size the reader is used to
QImage cleaned(const QImage& p);                   // any picture, white on black
QVector<QRect> lines(const QImage& whiteOnBlack);  // its formulas, from top to bottom
Piece piece(const QImage& whiteOnBlack);
QString latexOf(const QStringList& tokens);
bool useFile(const QString& file);                 // another network
}  // namespace reader
