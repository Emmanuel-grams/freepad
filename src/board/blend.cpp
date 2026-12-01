#include "blend.h"

#include <QPainter>
#include <QSemaphore>
#include <QThread>
#include <QThreadPool>
#include <algorithm>
#include <cmath>

const QVector<BlendInfo>& blendModes() {
    static const QVector<BlendInfo> v = {
        {Blend::PassThrough, "pass", "Pass Through", true},
        {Blend::Normal, "normal", "Normal", false},
        {Blend::Dissolve, "dissolve", "Dissolve", true},
        {Blend::Darken, "darken", "Darken", false},
        {Blend::Multiply, "multiply", "Multiply", false},
        {Blend::ColorBurn, "color-burn", "Color Burn", false},
        {Blend::LinearBurn, "linear-burn", "Linear Burn", false},
        {Blend::DarkerColor, "darker-color", "Darker Color", true},
        {Blend::Lighten, "lighten", "Lighten", false},
        {Blend::Screen, "screen", "Screen", false},
        {Blend::ColorDodge, "color-dodge", "Color Dodge", false},
        {Blend::LinearDodge, "linear-dodge", "Linear Dodge (Add)", false},
        {Blend::LighterColor, "lighter-color", "Lighter Color", true},
        {Blend::Overlay, "overlay", "Overlay", false},
        {Blend::SoftLight, "soft-light", "Soft Light", false},
        {Blend::HardLight, "hard-light", "Hard Light", false},
        {Blend::VividLight, "vivid-light", "Vivid Light", false},
        {Blend::LinearLight, "linear-light", "Linear Light", false},
        {Blend::PinLight, "pin-light", "Pin Light", false},
        {Blend::HardMix, "hard-mix", "Hard Mix", true},
        {Blend::Difference, "difference", "Difference", false},
        {Blend::Exclusion, "exclusion", "Exclusion", false},
        {Blend::Subtract, "subtract", "Subtract", false},
        {Blend::Divide, "divide", "Divide", true},
        {Blend::Hue, "hue", "Hue", false},
        {Blend::Saturation, "saturation", "Saturation", false},
        {Blend::Color, "color", "Color", false},
        {Blend::Luminosity, "luminosity", "Luminosity", false},
    };
    return v;
}

const BlendInfo& blendInfo(Blend m) {
    for (auto& b : blendModes())
        if (b.mode == m) return b;
    return blendModes()[1];
}

Blend blendFromId(const QString& id) {
    for (auto& b : blendModes())
        if (id == QLatin1String(b.id)) return b.mode;
    return Blend::Normal;
}

namespace {
struct V3 {
    float r, g, b;
};

inline float clamp01(float x) { return x < 0.f ? 0.f : x > 1.f ? 1.f : x; }

// b: what is below, s: what is drawn on it
inline float burn(float b, float s) { return b >= 1.f ? 1.f : s <= 0.f ? 0.f : 1.f - std::min(1.f, (1.f - b) / s); }
inline float dodge(float b, float s) { return b <= 0.f ? 0.f : s >= 1.f ? 1.f : std::min(1.f, b / (1.f - s)); }
inline float hardLight(float b, float s) {
    return s <= .5f ? 2.f * b * s : 1.f - 2.f * (1.f - b) * (1.f - s);
}
inline float softLight(float b, float s) {
    return s <= .5f ? 2.f * b * s + b * b * (1.f - 2.f * s) : 2.f * b * (1.f - s) + std::sqrt(b) * (2.f * s - 1.f);
}

template <Blend M>
inline float channel(float b, float s) {
    if constexpr (M == Blend::Darken) return std::min(b, s);
    if constexpr (M == Blend::Multiply) return b * s;
    if constexpr (M == Blend::ColorBurn) return burn(b, s);
    if constexpr (M == Blend::LinearBurn) return std::max(0.f, b + s - 1.f);
    if constexpr (M == Blend::Lighten) return std::max(b, s);
    if constexpr (M == Blend::Screen) return b + s - b * s;
    if constexpr (M == Blend::ColorDodge) return dodge(b, s);
    if constexpr (M == Blend::LinearDodge) return std::min(1.f, b + s);
    if constexpr (M == Blend::Overlay) return hardLight(s, b);
    if constexpr (M == Blend::SoftLight) return softLight(b, s);
    if constexpr (M == Blend::HardLight) return hardLight(b, s);
    if constexpr (M == Blend::VividLight) return s <= .5f ? burn(b, 2.f * s) : dodge(b, 2.f * s - 1.f);
    if constexpr (M == Blend::LinearLight) return clamp01(b + 2.f * s - 1.f);
    if constexpr (M == Blend::PinLight) return s <= .5f ? std::min(b, 2.f * s) : std::max(b, 2.f * s - 1.f);
    if constexpr (M == Blend::HardMix) return b + s >= 1.f ? 1.f : 0.f;
    if constexpr (M == Blend::Difference) return std::fabs(b - s);
    if constexpr (M == Blend::Exclusion) return b + s - 2.f * b * s;
    if constexpr (M == Blend::Subtract) return std::max(0.f, b - s);
    if constexpr (M == Blend::Divide) return s <= 0.f ? (b > 0.f ? 1.f : 0.f) : std::min(1.f, b / s);
    return s;
}

inline float lum(V3 c) { return .3f * c.r + .59f * c.g + .11f * c.b; }
inline float sat(V3 c) { return std::max({c.r, c.g, c.b}) - std::min({c.r, c.g, c.b}); }

inline V3 clipColor(V3 c) {
    const float l = lum(c), n = std::min({c.r, c.g, c.b}), x = std::max({c.r, c.g, c.b});
    if (n < 0.f) {
        const float k = l / (l - n);
        c = {l + (c.r - l) * k, l + (c.g - l) * k, l + (c.b - l) * k};
    }
    if (x > 1.f) {
        const float k = (1.f - l) / (x - l);
        c = {l + (c.r - l) * k, l + (c.g - l) * k, l + (c.b - l) * k};
    }
    return c;
}

inline V3 setLum(V3 c, float l) {
    const float d = l - lum(c);
    return clipColor({c.r + d, c.g + d, c.b + d});
}

inline V3 setSat(V3 c, float s) {
    const float n = std::min({c.r, c.g, c.b}), x = std::max({c.r, c.g, c.b});
    if (x <= n) return {0, 0, 0};
    const float k = s / (x - n);
    return {(c.r - n) * k, (c.g - n) * k, (c.b - n) * k};
}

template <Blend M>
inline V3 mix(V3 b, V3 s) {
    if constexpr (M == Blend::Hue) return setLum(setSat(s, sat(b)), lum(b));
    else if constexpr (M == Blend::Saturation) return setLum(setSat(b, sat(s)), lum(b));
    else if constexpr (M == Blend::Color) return setLum(s, lum(b));
    else if constexpr (M == Blend::Luminosity) return setLum(b, lum(s));
    else if constexpr (M == Blend::DarkerColor) return lum(s) < lum(b) ? s : b;
    else if constexpr (M == Blend::LighterColor) return lum(s) > lum(b) ? s : b;
    else return {channel<M>(b.r, s.r), channel<M>(b.g, s.g), channel<M>(b.b, s.b)};
}

struct Job {
    QRgb* dst;
    qsizetype dstStride;  // in pixels
    const QRgb* src;
    qsizetype srcStride;
    int w, h;
    float opacity;
    int seedX, seedY;
};

template <Blend M>
void rows(const Job& j, int y0, int y1) {
    constexpr float k = 1.f / 255.f;
    for (int y = y0; y < y1; ++y) {
        QRgb* d = j.dst + y * j.dstStride;
        const QRgb* s = j.src + y * j.srcStride;
        for (int x = 0; x < j.w; ++x) {
            const QRgb sp = s[x];
            const int sa = qAlpha(sp);
            if (sa == 0) continue;  // most of a whiteboard layer is empty
            if constexpr (M == Blend::Dissolve) {
                // a fixed noise pattern decides which pixels show, at full strength
                quint32 n = quint32(x + j.seedX) * 374761393u + quint32(y + j.seedY) * 668265263u;
                n = (n ^ (n >> 13)) * 1274126177u;
                if (float((n >> 16) & 0xff) * k >= sa * k * j.opacity) continue;
                d[x] = qRgb(qRed(sp) * 255 / sa, qGreen(sp) * 255 / sa, qBlue(sp) * 255 / sa);
                continue;
            }
            const QRgb dp = d[x];
            const float as = sa * k * j.opacity, ab = qAlpha(dp) * k;
            const float us = 1.f / sa;
            const V3 cs{qRed(sp) * us, qGreen(sp) * us, qBlue(sp) * us};
            const V3 pb{qRed(dp) * k, qGreen(dp) * k, qBlue(dp) * k};
            V3 out;
            const float is = 1.f - as;
            if (ab <= 0.f) {
                out = {as * cs.r, as * cs.g, as * cs.b};
            } else {
                const float ub = 1.f / ab;
                const V3 cb{clamp01(pb.r * ub), clamp01(pb.g * ub), clamp01(pb.b * ub)};
                const V3 m = mix<M>(cb, cs);
                const float f1 = as * (1.f - ab), f2 = as * ab;
                out = {f1 * cs.r + f2 * m.r + is * pb.r, f1 * cs.g + f2 * m.g + is * pb.g,
                       f1 * cs.b + f2 * m.b + is * pb.b};
            }
            const float ao = as + ab * is;
            const int a = int(ao * 255.f + .5f);
            auto q = [&](float v) { return std::min(a, int(clamp01(v) * 255.f + .5f)); };
            d[x] = qRgba(q(out.r), q(out.g), q(out.b), a);
        }
    }
}

using RowFn = void (*)(const Job&, int, int);

RowFn rowFn(Blend m) {
    switch (m) {
#define CASE(X) \
    case Blend::X: return rows<Blend::X>;
        CASE(Dissolve) CASE(Darken) CASE(Multiply) CASE(ColorBurn) CASE(LinearBurn) CASE(DarkerColor) CASE(Lighten)
        CASE(Screen) CASE(ColorDodge) CASE(LinearDodge) CASE(LighterColor) CASE(Overlay) CASE(SoftLight)
        CASE(HardLight) CASE(VividLight) CASE(LinearLight) CASE(PinLight) CASE(HardMix) CASE(Difference)
        CASE(Exclusion) CASE(Subtract) CASE(Divide) CASE(Hue) CASE(Saturation) CASE(Color) CASE(Luminosity)
#undef CASE
    default: return nullptr;
    }
}
}  // namespace

void composite(QImage& dst, QPoint at, const QImage& src, QRect sr, Blend mode, double opacity) {
    if (opacity <= 0 || src.isNull()) return;
    // keep both rectangles inside their images
    const QRect want = sr;
    sr &= src.rect();
    at += sr.topLeft() - want.topLeft();
    const QRect onDst = QRect(at, sr.size()) & dst.rect();
    sr.translate(onDst.topLeft() - at);
    sr.setSize(onDst.size());
    if (sr.isEmpty()) return;

    const RowFn fn = rowFn(mode);
    if (!fn) {  // Normal; Qt's own is vectorised
        QPainter p(&dst);
        p.setOpacity(opacity);
        p.drawImage(onDst.topLeft(), src, sr);
        return;
    }
    Job j;
    j.dstStride = dst.bytesPerLine() / 4;
    j.dst = reinterpret_cast<QRgb*>(dst.bits()) + onDst.y() * j.dstStride + onDst.x();
    j.srcStride = src.bytesPerLine() / 4;
    j.src = reinterpret_cast<const QRgb*>(src.constBits()) + sr.y() * j.srcStride + sr.x();
    j.w = sr.width();
    j.h = sr.height();
    j.opacity = float(opacity);
    j.seedX = onDst.x();
    j.seedY = onDst.y();
    const int threads = std::min(QThread::idealThreadCount(), 8);
    if (qint64(j.w) * j.h < 120'000 || threads < 2) return fn(j, 0, j.h);
    QSemaphore done;
    const int step = (j.h + threads - 1) / threads;
    int n = 0;
    for (int y = step; y < j.h; y += step, ++n)
        QThreadPool::globalInstance()->start([&, y] {
            fn(j, y, std::min(j.h, y + step));
            done.release();
        });
    fn(j, 0, std::min(step, j.h));
    done.acquire(n);
}
