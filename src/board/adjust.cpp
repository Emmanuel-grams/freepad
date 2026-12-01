#include "adjust.h"

#include <QPainter>
#include <algorithm>
#include <cmath>

namespace adjust {
namespace {
inline int clamp8(double v) { return v < 0 ? 0 : v > 255 ? 255 : int(v + .5); }

QImage straight(const QImage& in) {
    QImage o = in.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < o.height(); ++y) {
        auto* l = reinterpret_cast<QRgb*>(o.scanLine(y));
        for (int x = 0; x < o.width(); ++x) l[x] |= 0xff000000u;
    }
    return o;
}

template <class F>
void each(QImage& img, F f) {
    for (int y = 0; y < img.height(); ++y) {
        auto* l = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) l[x] = f(l[x], x, y);
    }
}

template <class F>
void curve(QImage& img, F f) {  // the same for each channel
    uchar t[256];
    for (int i = 0; i < 256; ++i) t[i] = uchar(clamp8(f(i / 255.0) * 255));
    each(img, [&](QRgb c, int, int) { return qRgb(t[qRed(c)], t[qGreen(c)], t[qBlue(c)]); });
}

double lum(QRgb c) { return (.299 * qRed(c) + .587 * qGreen(c) + .114 * qBlue(c)) / 255; }

// one running-sum pass, along rows or columns, on four channels
void boxPass(const quint32* src, quint32* dst, int n, int stride, int r) {
    const int d = 2 * r + 1;
    quint32 s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    auto add = [&](quint32 v, int k) {
        s0 += quint32(int(v & 255) * k);
        s1 += quint32(int((v >> 8) & 255) * k);
        s2 += quint32(int((v >> 16) & 255) * k);
        s3 += quint32(int(v >> 24) * k);
    };
    auto at = [&](int i) { return src[qsizetype(qBound(0, i, n - 1)) * stride]; };
    for (int i = -r; i <= r; ++i) add(at(i), 1);
    const quint32 half = quint32(d) / 2;
    for (int i = 0; i < n; ++i) {
        dst[qsizetype(i) * stride] = ((s3 + half) / d) << 24 | ((s2 + half) / d) << 16 | ((s1 + half) / d) << 8 | ((s0 + half) / d);
        add(at(i + r + 1), 1);
        add(at(i - r), -1);
    }
}

QRgb convolve(const QImage& in, int x, int y, const double (&k)[9], double bias) {
    double r = bias, g = bias, b = bias;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            const QRgb c = reinterpret_cast<const QRgb*>(in.constScanLine(qBound(0, y + j, in.height() - 1)))[qBound(0, x + i, in.width() - 1)];
            const double w = k[(j + 1) * 3 + i + 1];
            r += qRed(c) * w;
            g += qGreen(c) * w;
            b += qBlue(c) * w;
        }
    return qRgb(clamp8(r), clamp8(g), clamp8(b));
}

quint32 hash(int x, int y) {
    quint32 h = quint32(x) * 374761393u + quint32(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
}  // namespace

const QVector<Info>& all() {
    static const QVector<Info> v = {
        {Brightness, "bright", "Brightness and contrast", {{"Brightness", -100, 100, 0}, {"Contrast", -100, 100, 0}}, true, false},
        {HueSat, "hue", "Hue and saturation", {{"Hue", -180, 180, 0}, {"Saturation", -100, 100, 0}, {"Lightness", -100, 100, 0}}, true, false},
        {Levels, "levels", "Levels", {{"Black", 0, 250, 0}, {"Middle", 10, 400, 100}, {"White", 5, 255, 255}}, true, false},
        {Exposure, "exposure", "Exposure", {{"Exposure", -300, 300, 0}, {"Gamma", 20, 300, 100}}, true, false},
        {ColorBalance, "balance", "Colour balance", {{"Cyan – red", -100, 100, 0}, {"Magenta – green", -100, 100, 0}, {"Yellow – blue", -100, 100, 0}}, true, false},
        {BlackWhite, "bw", "Black and white", {{"Strength", 0, 100, 100}}, true, false},
        {PhotoFilter, "photo", "Photo filter", {{"Hue", 0, 360, 35}, {"Strength", 0, 100, 35}}, true, false},
        {Invert, "invert", "Invert", {}, true, false},
        {Posterize, "posterize", "Posterize", {{"Steps", 2, 16, 4}}, true, false},
        {Threshold, "threshold", "Threshold", {{"Level", 1, 254, 128}}, true, false},
        {Vignette, "vignette", "Vignette", {{"Strength", 0, 100, 50}}, false, false},
        {Blur, "blur", "Blur", {{"Radius", 0, 60, 6}}, true, true},
        {Sharpen, "sharpen", "Sharpen", {{"Strength", 0, 300, 100}}, true, true},
        {Pixelate, "pixelate", "Pixelate", {{"Size", 2, 60, 10}}, true, true},
        {Noise, "noise", "Grain", {{"Strength", 0, 100, 20}}, true, false},
        {Edges, "edges", "Find edges", {{"Strength", 10, 300, 100}}, false, true},
        {Emboss, "emboss", "Emboss", {{"Strength", 10, 300, 100}}, false, true},
    };
    return v;
}

const Info& info(int kind) {
    static const Info none{None, "", "", {}, false, false};
    for (auto& i : all())
        if (i.kind == kind) return i;
    return none;
}

int fromId(const QString& id) {
    for (auto& i : all())
        if (id == QLatin1String(i.id)) return i.kind;
    return None;
}

Values defaults(int kind) {
    Values v{};
    const Info& i = info(kind);
    for (int k = 0; k < i.params.size() && k < 5; ++k) v[size_t(k)] = i.params[k].def;
    return v;
}

void blur(QImage& img, double radius) {
    if (radius < .4 || img.isNull()) return;
    if (img.format() != QImage::Format_ARGB32_Premultiplied) img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int w = img.width(), h = img.height(), stride = int(img.bytesPerLine() / 4);
    // three boxes come close to a Gaussian
    const double ideal = std::sqrt(12 * (radius * radius / 4) / 3 + 1);
    int lo = int(std::floor(ideal));
    if (lo % 2 == 0) --lo;
    const int m = int(std::round((12 * (radius * radius / 4) - 3 * lo * lo - 12 * lo - 9) / double(-4 * lo - 4)));
    QImage tmp(img.size(), img.format());
    auto* a = reinterpret_cast<quint32*>(img.bits());
    auto* b = reinterpret_cast<quint32*>(tmp.bits());
    const int ts = int(tmp.bytesPerLine() / 4);
    for (int k = 0; k < 3; ++k) {
        const int r = ((k < m ? lo : lo + 2) - 1) / 2;
        if (r < 1) continue;
        for (int y = 0; y < h; ++y) boxPass(a + qsizetype(y) * stride, b + qsizetype(y) * ts, w, 1, r);
        // the columns, all at once, so that memory is walked in order
        QVector<quint32> sum(qsizetype(w) * 4, 0);
        auto row = [&](int y) { return b + qsizetype(qBound(0, y, h - 1)) * ts; };
        auto add = [&](const quint32* l, int sign) {
            quint32* s = sum.data();
            for (int x = 0; x < w; ++x, s += 4) {
                const quint32 v = l[x];
                s[0] += quint32(int(v & 255) * sign);
                s[1] += quint32(int((v >> 8) & 255) * sign);
                s[2] += quint32(int((v >> 16) & 255) * sign);
                s[3] += quint32(int(v >> 24) * sign);
            }
        };
        for (int y = -r; y <= r; ++y) add(row(y), 1);
        const quint32 d = quint32(2 * r + 1), half = d / 2;
        for (int y = 0; y < h; ++y) {
            quint32* o = a + qsizetype(y) * stride;
            const quint32* s = sum.constData();
            for (int x = 0; x < w; ++x, s += 4) o[x] = ((s[3] + half) / d) << 24 | ((s[2] + half) / d) << 16 | ((s[1] + half) / d) << 8 | ((s[0] + half) / d);
            add(row(y + r + 1), 1);
            add(row(y - r), -1);
        }
    }
}

QImage apply(const QImage& in, int kind, const Values& v, double scale, QPoint at) {
    if (kind == Blur) {  // on premultiplied colours, or edges get dark
        QImage o = in.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        blur(o, v[0] * scale);
        return straight(o);
    }
    QImage o = straight(in);
    switch (kind) {
    case Brightness: {
        const double b = v[0] / 100 * .6, c = v[1] >= 0 ? 1 + v[1] / 100 * 2 : 1 + v[1] / 100;
        curve(o, [=](double x) { return (x - .5) * c + .5 + b; });
        break;
    }
    case HueSat: {
        const double dh = v[0], ds = v[1] / 100, dl = v[2] / 100;
        each(o, [=](QRgb p, int, int) {
            float h, s, l;
            QColor::fromRgb(p).getHslF(&h, &s, &l);
            h = h < 0 ? 0 : h;
            double nh = std::fmod(h * 360 + dh + 720, 360) / 360;
            double ns = qBound(0.0, ds >= 0 ? s * (1 + ds * 2) : s * (1 + ds), 1.0);
            double nl = dl >= 0 ? l + (1 - l) * dl : l * (1 + dl);
            return QColor::fromHslF(float(qMin(.9999, nh)), float(ns), float(qBound(0.0, nl, 1.0))).rgb();
        });
        break;
    }
    case Levels: {
        const double lo = v[0] / 255, hi = qMax(lo + .01, v[2] / 255), g = 100 / qMax(1.0, v[1]);
        curve(o, [=](double x) { return std::pow(qBound(0.0, (x - lo) / (hi - lo), 1.0), g); });
        break;
    }
    case Exposure: {
        const double k = std::pow(2, v[0] / 100), g = 100 / qMax(1.0, v[1]);
        curve(o, [=](double x) { return std::pow(qMax(0.0, x * k), g); });
        break;
    }
    case ColorBalance: {
        const double r = v[0] * .9, g = v[1] * .9, b = v[2] * .9;
        each(o, [=](QRgb p, int, int) {
            const double w = 1 - std::fabs(lum(p) * 2 - 1) * .5;  // the middle most
            return qRgb(clamp8(qRed(p) + r * w), clamp8(qGreen(p) + g * w), clamp8(qBlue(p) + b * w));
        });
        break;
    }
    case BlackWhite: {
        const double k = v[0] / 100;
        each(o, [=](QRgb p, int, int) {
            const double l = lum(p) * 255;
            return qRgb(clamp8(qRed(p) + (l - qRed(p)) * k), clamp8(qGreen(p) + (l - qGreen(p)) * k), clamp8(qBlue(p) + (l - qBlue(p)) * k));
        });
        break;
    }
    case PhotoFilter: {
        const QColor c = QColor::fromHsvF(float(qBound(0.0, v[0] / 360, .999)), .85f, 1.f);
        const double k = v[1] / 100;
        each(o, [=](QRgb p, int, int) {
            const double l = lum(p), r = qRed(p) * c.redF(), g = qGreen(p) * c.greenF(), b = qBlue(p) * c.blueF();
            const double l2 = (.299 * r + .587 * g + .114 * b) / 255, m = l2 > .001 ? qMin(3.0, l / l2) : 1;
            return qRgb(clamp8(qRed(p) + (r * m - qRed(p)) * k), clamp8(qGreen(p) + (g * m - qGreen(p)) * k), clamp8(qBlue(p) + (b * m - qBlue(p)) * k));
        });
        break;
    }
    case Invert: each(o, [](QRgb p, int, int) { return p ^ 0xffffffu; }); break;
    case Posterize: {
        const double n = qMax(2.0, std::round(v[0])) - 1;
        curve(o, [=](double x) { return std::round(x * n) / n; });
        break;
    }
    case Threshold: each(o, [=](QRgb p, int, int) { return lum(p) * 255 >= v[0] ? qRgb(255, 255, 255) : qRgb(0, 0, 0); }); break;
    case Vignette: {
        const double cx = o.width() / 2.0, cy = o.height() / 2.0, k = v[0] / 100;
        each(o, [=](QRgb p, int x, int y) {
            const double d = std::hypot((x - cx) / cx, (y - cy) / cy) / 1.414;
            const double m = 1 - k * qBound(0.0, (d - .35) / .65, 1.0) * qBound(0.0, (d - .35) / .65, 1.0);
            return qRgb(clamp8(qRed(p) * m), clamp8(qGreen(p) * m), clamp8(qBlue(p) * m));
        });
        break;
    }
    case Sharpen: {
        const double s = v[0] / 100;
        const double k[9] = {0, -s, 0, -s, 1 + 4 * s, -s, 0, -s, 0};
        const QImage src = o.copy();
        each(o, [&](QRgb, int x, int y) { return convolve(src, x, y, k, 0); });
        break;
    }
    case Pixelate: {
        const int n = qMax(2, qRound(v[0] * scale));
        const QImage src = o.copy();
        // the squares stay where they are on the board
        each(o, [&](QRgb, int x, int y) {
            const int gx = int(std::floor((x + at.x()) / double(n))) * n - at.x() + n / 2, gy = int(std::floor((y + at.y()) / double(n))) * n - at.y() + n / 2;
            return reinterpret_cast<const QRgb*>(src.constScanLine(qBound(0, gy, src.height() - 1)))[qBound(0, gx, src.width() - 1)];
        });
        break;
    }
    case Noise: {
        const double k = v[0] / 100 * 90;
        each(o, [=](QRgb p, int x, int y) {
            const double n = (int(hash(x + at.x(), y + at.y()) & 255) - 127.5) / 127.5 * k;
            return qRgb(clamp8(qRed(p) + n), clamp8(qGreen(p) + n), clamp8(qBlue(p) + n));
        });
        break;
    }
    case Edges: {
        const double s = v[0] / 100;
        const QImage src = o.copy();
        const double kx[9] = {-1, 0, 1, -2, 0, 2, -1, 0, 1}, ky[9] = {-1, -2, -1, 0, 0, 0, 1, 2, 1};
        each(o, [&](QRgb, int x, int y) {
            double gx = 0, gy = 0;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i) {
                    const double l = lum(reinterpret_cast<const QRgb*>(src.constScanLine(qBound(0, y + j, src.height() - 1)))[qBound(0, x + i, src.width() - 1)]);
                    gx += l * kx[(j + 1) * 3 + i + 1];
                    gy += l * ky[(j + 1) * 3 + i + 1];
                }
            const int e = 255 - clamp8(std::hypot(gx, gy) * 255 * s);
            return qRgb(e, e, e);
        });
        break;
    }
    case Emboss: {
        const double s = v[0] / 100;
        const double k[9] = {-2 * s, -s, 0, -s, 0, s, 0, s, 2 * s};
        const QImage src = o.copy();
        each(o, [&](QRgb, int x, int y) {
            const int l = clamp8(lum(convolve(src, x, y, k, 128)) * 255);
            return qRgb(l, l, l);
        });
        break;
    }
    default: break;
    }
    return o;
}

QImage filter(const QImage& in, int kind, const Values& v, double scale) {
    if (kind == Blur) {
        QImage o = in.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        blur(o, v[0] * scale);
        return o;
    }
    const QImage src = in.convertToFormat(QImage::Format_ARGB32);
    QImage o = apply(in, kind, v, scale);
    for (int y = 0; y < o.height(); ++y) {
        auto* l = reinterpret_cast<QRgb*>(o.scanLine(y));
        const auto* s = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        for (int x = 0; x < o.width(); ++x) l[x] = (l[x] & 0xffffffu) | (s[x] & 0xff000000u);
    }
    return o.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

QImage alphaOf(const QImage& img, const QColor& c) {
    QImage o(img.size(), QImage::Format_ARGB32_Premultiplied);
    o.fill(c);
    QPainter p(&o);
    p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    p.drawImage(0, 0, img);
    return o;
}

QImage grown(const QImage& img, double by, const QColor& c) {
    // how far each pixel is from the shape (two passes), then everything nearer than `by`
    const int w = img.width(), h = img.height();
    const float FAR = 1e6f;
    QVector<float> d(qsizetype(w) * h, FAR);
    for (int y = 0; y < h; ++y) {
        const auto* l = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const int a = qAlpha(l[x]);
            if (a > 0) d[qsizetype(y) * w + x] = 1 - a / 255.f;
        }
    }
    auto relax = [&](int x, int y, int dx, int dy, float cost) {
        const int nx = x + dx, ny = y + dy;
        if (nx < 0 || ny < 0 || nx >= w || ny >= h) return;
        float& v = d[qsizetype(y) * w + x];
        v = qMin(v, d[qsizetype(ny) * w + nx] + cost);
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            relax(x, y, -1, 0, 1);
            relax(x, y, 0, -1, 1);
            relax(x, y, -1, -1, 1.4142f);
            relax(x, y, 1, -1, 1.4142f);
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            relax(x, y, 1, 0, 1);
            relax(x, y, 0, 1, 1);
            relax(x, y, 1, 1, 1.4142f);
            relax(x, y, -1, 1, 1.4142f);
        }
    QImage o(img.size(), QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < h; ++y) {
        auto* l = reinterpret_cast<QRgb*>(o.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const double a = qBound(0.0, by + .5 - double(d[qsizetype(y) * w + x]), 1.0) * c.alphaF();
            l[x] = qRgba(int(c.red() * a + .5), int(c.green() * a + .5), int(c.blue() * a + .5), int(255 * a + .5));
        }
    }
    return o;
}
}  // namespace adjust
