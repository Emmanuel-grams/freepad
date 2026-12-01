// Photoshop's layer blend modes, for premultiplied ARGB images.
#pragma once
#include <QImage>
#include <QString>
#include <QVector>

enum class Blend {
    PassThrough,  // groups only: the layers inside blend with what is below the group
    Normal, Dissolve,
    Darken, Multiply, ColorBurn, LinearBurn, DarkerColor,
    Lighten, Screen, ColorDodge, LinearDodge, LighterColor,
    Overlay, SoftLight, HardLight, VividLight, LinearLight, PinLight, HardMix,
    Difference, Exclusion, Subtract, Divide,
    Hue, Saturation, Color, Luminosity,
};

struct BlendInfo {
    Blend mode;
    const char* id;
    const char* name;
    bool endsSection;
};

const QVector<BlendInfo>& blendModes();
const BlendInfo& blendInfo(Blend m);
Blend blendFromId(const QString& id);

// Draws src's srcRect onto dst at dstAt. Both must be ARGB32_Premultiplied.
void composite(QImage& dst, QPoint dstAt, const QImage& src, QRect srcRect, Blend mode, double opacity);
