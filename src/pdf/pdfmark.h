// What is put onto a page: drawn, written, highlighted, stuck on. In the page's own measure: points, from its top left corner,
// however it is turned.
#pragma once
#include <QColor>
#include <QDateTime>
#include <QImage>
#include <QPainterPath>
#include <QPolygonF>
#include <QString>
#include <QVector>
#include "pdfobj.h"

class QPainter;

namespace pdf {
struct Mark {
    enum Kind : quint8 { Ink, Marker, Highlight, Underline, Strike, Squiggly, Text, Note, Rect, Oval, Line, Arrow, Picture, Cover, Black, Link, Kept };  // Kept: of another program, only to be taken away
    quint64 id = 0;
    Kind kind = Ink;
    QRectF box;                // of those that have one
    double angle = 0;          // of the box, clockwise around its middle
    QVector<QPolygonF> lines;  // strokes; four corners a line of text; two points
    QColor color, fill;        // an invalid fill is none
    double width = 1.5, opacity = 1;
    bool frame = false;        // around a text
    QString text;              // what is written, or what is said about it; where a link goes
    QString font;
    double size = 12;
    bool bold = false, italic = false;
    int align = 0;             // left, middle, right
    QByteArray image;          // a PNG or JPEG
    QString author;
    QDateTime made;

    bool onText() const { return kind == Highlight || kind == Underline || kind == Strike || kind == Squiggly; }
    bool strokes() const { return kind == Ink || kind == Marker; }
    bool ends() const { return kind == Line || kind == Arrow; }
    bool boxed() const { return !onText() && !strokes() && !ends(); }
    bool operator==(const Mark& o) const;
};

// one thing to paint
struct Piece {
    QPainterPath path;
    QColor fill, stroke;
    double width = 0;
    bool round = true, multiply = false;
    QByteArray image;
    QTransform at;  // of the picture: from a square of one
};

QVector<Piece> look(const Mark& m);
void paint(QPainter* p, const Mark& m);
QRectF bounds(const Mark& m);                            // all that it paints
QTransform placed(const Mark& m);                        // from its box as it would stand straight
bool touches(const Mark& m, QPointF at, double reach);
void moveBy(Mark* m, QPointF d);
void scaleTo(Mark* m, const QRectF& from, const QRectF& to);
double textHeight(const Mark& m, double width);          // what its text needs
double textWidth(const Mark& m);                         // on lines of their own
quint64 freshId();
const QImage& pictureOf(const QByteArray& image);        // decoded, and kept for a while
QPainterPath smooth(const QPolygonF& line);
QByteArray ops(const QPainterPath& path);                // as it is written on a page
QByteArray rgb(const QColor& c, bool stroke);
}  // namespace pdf
