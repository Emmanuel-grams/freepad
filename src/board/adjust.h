// Changes to finished pictures: adjustment layers, filters, blurs, the effects around layers.
#pragma once
#include <QColor>
#include <QImage>
#include <QString>
#include <QVector>
#include <array>

namespace adjust {
enum Kind { None, Brightness, HueSat, Levels, Exposure, ColorBalance, BlackWhite, PhotoFilter, Invert, Posterize, Threshold, Blur, Sharpen, Pixelate, Noise, Edges, Emboss, Vignette };

struct Param {
    const char* name;
    double min, max, def;
};
struct Info {
    Kind kind;
    const char* id;
    const char* name;
    QVector<Param> params;  // at most 5
    bool layer;             // also as an adjustment layer
    bool around;            // looks at neighbouring pixels
};
const QVector<Info>& all();
const Info& info(int kind);
int fromId(const QString& id);
using Values = std::array<double, 5>;
Values defaults(int kind);

// straight colours, opaque: what is below shows its own transparency. scale: pixels per board unit.
QImage apply(const QImage& premultiplied, int kind, const Values& v, double scale, QPoint at = {});
// the same, keeping the picture's own transparency
QImage filter(const QImage& premultiplied, int kind, const Values& v, double scale);

void blur(QImage& img, double radius);                      // premultiplied, in place
QImage alphaOf(const QImage& img, const QColor& c);         // its shape, in one colour
QImage grown(const QImage& img, double by, const QColor& c);  // its shape, wider
}  // namespace adjust
