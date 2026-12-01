// The number crunching of the reader, compiled twice: for every PC, and for those with AVX2.
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
#define RESTRICT __restrict__

// y = x * w + b; w has a row for each number that goes in
void linear(const float* RESTRICT x, int n, int in, int out, const float* RESTRICT w, const float* RESTRICT b, float* RESTRICT y) {
    for (int r = 0; r < n; ++r, x += in, y += out) {
        if (b) std::memcpy(y, b, size_t(out) * sizeof(float));
        else std::memset(y, 0, size_t(out) * sizeof(float));
        int i = 0;
        const float* k = w;
        for (; i + 8 <= in; i += 8, k += 8 * out) {
            const float a0 = x[i], a1 = x[i + 1], a2 = x[i + 2], a3 = x[i + 3], a4 = x[i + 4], a5 = x[i + 5], a6 = x[i + 6], a7 = x[i + 7];
            const float *RESTRICT k0 = k, *RESTRICT k1 = k + out, *RESTRICT k2 = k + 2 * out, *RESTRICT k3 = k + 3 * out, *RESTRICT k4 = k + 4 * out, *RESTRICT k5 = k + 5 * out, *RESTRICT k6 = k + 6 * out, *RESTRICT k7 = k + 7 * out;
            for (int j = 0; j < out; ++j) y[j] += a0 * k0[j] + a1 * k1[j] + a2 * k2[j] + a3 * k3[j] + a4 * k4[j] + a5 * k5[j] + a6 * k6[j] + a7 * k7[j];
        }
        for (; i < in; ++i, k += out) {
            const float a = x[i];
            if (a == 0) continue;
            for (int j = 0; j < out; ++j) y[j] += a * k[j];
        }
    }
}

void norm(float* RESTRICT x, int n, int c, const float* RESTRICT g, const float* RESTRICT b) {
    for (int r = 0; r < n; ++r, x += c) {
        float m = 0, v = 0;
        for (int i = 0; i < c; ++i) m += x[i];
        m /= float(c);
        for (int i = 0; i < c; ++i) v += (x[i] - m) * (x[i] - m);
        const float k = 1.0f / std::sqrt(v / float(c) + 1e-6f);
        for (int i = 0; i < c; ++i) x[i] = (x[i] - m) * k * g[i] + b[i];
    }
}

void hardswish(float* RESTRICT x, int n) {
    for (int i = 0; i < n; ++i) {
        float t = x[i] + 3.0f;
        t = t < 0.0f ? 0.0f : t;
        t = t > 6.0f ? 6.0f : t;
        x[i] = x[i] * t * (1.0f / 6.0f);
    }
}

// each channel with its own 7 x 7 window; w[49][c]
void depthwise(const float* RESTRICT x, int H, int W, int c, const float* RESTRICT w, const float* RESTRICT b, float* RESTRICT y) {
    for (int r = 0; r < H; ++r)
        for (int q = 0; q < W; ++q, y += c) {
            std::memcpy(y, b, size_t(c) * sizeof(float));
            const int y0 = std::max(0, r - 3), y1 = std::min(H - 1, r + 3), x0 = std::max(0, q - 3), x1 = std::min(W - 1, q + 3);
            for (int v = y0; v <= y1; ++v) {
                const float* RESTRICT s = x + (size_t(v) * W + x0) * c;
                const float* RESTRICT k = w + size_t((v - r + 3) * 7 + (x0 - q + 3)) * c;
                for (int u = x0; u <= x1; ++u, s += c, k += c)
                    for (int i = 0; i < c; ++i) y[i] += s[i] * k[i];
            }
        }
}

// a k x k window with steps of 2; w[k * k][in][out]
void conv(const float* RESTRICT x, int H, int W, int in, int out, int k, int pad, const float* RESTRICT w, const float* RESTRICT b, float* RESTRICT y) {
    const int oh = (H + 2 * pad - k) / 2 + 1, ow = (W + 2 * pad - k) / 2 + 1;
    for (int r = 0; r < oh; ++r)
        for (int q = 0; q < ow; ++q, y += out) {
            std::memcpy(y, b, size_t(out) * sizeof(float));
            for (int v = 0; v < k; ++v) {
                const int sy = r * 2 - pad + v;
                if (sy < 0 || sy >= H) continue;
                for (int u = 0; u < k; ++u) {
                    const int sx = q * 2 - pad + u;
                    if (sx < 0 || sx >= W) continue;
                    const float* RESTRICT s = x + (size_t(sy) * W + sx) * in;
                    const float* RESTRICT f = w + size_t(v * k + u) * in * out;
                    for (int i = 0; i < in; ++i, f += out) {
                        const float a = s[i];
                        if (a == 0) continue;
                        for (int j = 0; j < out; ++j) y[j] += a * f[j];
                    }
                }
            }
        }
}

// one question to n answers: softmax(q * k) * v for each head
void attend(const float* RESTRICT q, const float* RESTRICT k, const float* RESTRICT v, int n, int c, int heads, float* RESTRICT out, float* RESTRICT score) {
    const int d = c / heads;
    const float s = 1.0f / std::sqrt(float(d));
    for (int h = 0; h < heads; ++h) {
        const float* RESTRICT a = q + h * d;
        float most = -1e30f;
        for (int i = 0; i < n; ++i) {
            const float* RESTRICT b = k + size_t(i) * c + h * d;
            float t = 0;
            for (int j = 0; j < d; ++j) t += a[j] * b[j];
            score[i] = t * s;
            most = std::max(most, score[i]);
        }
        float sum = 0;
        for (int i = 0; i < n; ++i) {
            score[i] = score[i] - most < -30.0f ? 0.0f : std::exp(score[i] - most);
            sum += score[i];
        }
        float* RESTRICT o = out + h * d;
        std::memset(o, 0, size_t(d) * sizeof(float));
        for (int i = 0; i < n; ++i) {
            const float w = score[i] / sum;
            if (w < 1e-7f) continue;
            const float* RESTRICT b = v + size_t(i) * c + h * d;
            for (int j = 0; j < d; ++j) o[j] += w * b[j];
        }
    }
}
}  // namespace

const Kernels& KERNELS() {
    static const Kernels k{linear, norm, hardswish, depthwise, conv, attend};
    return k;
}
