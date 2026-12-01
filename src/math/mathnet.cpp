#include "mathnet.h"

#include <QDataStream>
#include <QFloat16>
#include <QIODevice>
#include <algorithm>
#include <cmath>
#include <cstring>

#define KERNELS kernelsBase
#include "mathnet_kernels.inc"

bool MathNet::fast() {
#if defined(__x86_64__)
    static const bool yes = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma") && !qEnvironmentVariableIsSet("FREEPAD_PLAIN");
    return yes;
#else
    return false;
#endif
}

static const Kernels& kernels() { return MathNet::fast() ? kernelsAvx2() : kernelsBase(); }

// "FPMR", version, the sizes, the tokens, then the numbers: whole bytes with a factor for each row, or halves of floats
bool MathNet::load(const QByteArray& data) {
    QDataStream s(data);
    s.setByteOrder(QDataStream::LittleEndian);
    s.setFloatingPointPrecision(QDataStream::SinglePrecision);
    char magic[4];
    quint32 version = 0, count = 0;
    qint32 dm, ch, blocks, layers, heads;
    if (s.readRawData(magic, 4) != 4 || std::memcmp(magic, "FPMR", 4) != 0) return false;
    s >> version >> dm >> ch >> blocks >> layers >> heads >> count;
    if (version != 1 || dm < 16 || dm > 1024 || count > 4000) return false;
    tokens_.clear();
    tensors_.clear();
    bytes_ = 0;
    for (quint32 i = 0; i < count; ++i) {
        quint16 n = 0;
        s >> n;
        QByteArray b(n, Qt::Uninitialized);
        s.readRawData(b.data(), n);
        tokens_ << QString::fromUtf8(b);
    }
    s >> count;
    for (quint32 i = 0; i < count && s.status() == QDataStream::Ok; ++i) {
        quint16 n = 0;
        quint8 kind = 0, dims = 0;
        s >> n;
        QByteArray name(n, Qt::Uninitialized);
        s.readRawData(name.data(), n);
        s >> kind >> dims;
        Tensor t;
        qint64 size = 1;
        for (int d = 0; d < dims; ++d) {
            qint32 k = 0;
            s >> k;
            t.shape << k;
            size *= k;
        }
        if (size <= 0 || size > 20'000'000) return false;
        t.v.resize(size_t(size));
        if (kind == 0) {  // floats
            s.readRawData(reinterpret_cast<char*>(t.v.data()), int(size * 4));
        } else if (kind == 2) {  // halves
            std::vector<qfloat16> f(static_cast<size_t>(size));
            s.readRawData(reinterpret_cast<char*>(f.data()), int(size * 2));
            qFloatFromFloat16(t.v.data(), f.data(), qsizetype(size));
        } else {          // bytes; the last dimension's rows have a factor each
            const qint64 rows = size / t.shape.last();
            std::vector<float> f(static_cast<size_t>(rows));
            s.readRawData(reinterpret_cast<char*>(f.data()), int(rows * 4));
            std::vector<qint8> q(static_cast<size_t>(size));
            s.readRawData(reinterpret_cast<char*>(q.data()), int(size));
            const int w = t.shape.last();
            for (qint64 r = 0; r < rows; ++r)
                for (int k = 0; k < w; ++k) t.v[size_t(r * w + k)] = f[size_t(r)] * float(q[size_t(r * w + k)]);
        }
        bytes_ += size * 4;
        tensors_.insert(QString::fromUtf8(name), std::move(t));
    }
    dm_ = dm;
    ch_ = ch;
    blocks_ = blocks;
    layers_ = layers;
    heads_ = heads;
    return s.status() == QDataStream::Ok && tensors_.contains("emb") && tensors_.contains("enc.s1.weight");
}

const float* MathNet::t(const QString& name) const {
    const auto it = tensors_.constFind(name);
    Q_ASSERT(it != tensors_.constEnd());
    return it->v.data();
}
const float* MathNet::t(const char* name) const { return t(QString::fromLatin1(name)); }

std::vector<float> MathNet::encode(const std::vector<float>& picture, int W, int H, int* count) const {
    const Kernels& k = kernels();
    int h = H, w = W;
    auto half = [](int n) { return (n + 1) / 2; };
    std::vector<float> a(size_t(half(h)) * half(w) * 24);
    k.conv(picture.data(), h, w, 1, 24, 3, 1, t("enc.s1.weight"), t("enc.s1.bias"), a.data());
    h = half(h);
    w = half(w);
    k.hardswish(a.data(), int(a.size()));
    std::vector<float> x(size_t(half(h)) * half(w) * ch_);
    k.conv(a.data(), h, w, 24, ch_, 3, 1, t("enc.s2.weight"), t("enc.s2.bias"), x.data());
    h = half(h);
    w = half(w);
    k.norm(x.data(), h * w, ch_, t("enc.n0.n.weight"), t("enc.n0.n.bias"));
    std::vector<float> dw, up;
    auto block = [&](const QString& p, int c) {
        const int n = h * w, m = 3 * c;
        dw.resize(size_t(n) * c);
        k.depthwise(x.data(), h, w, c, t(p + "dw.weight"), t(p + "dw.bias"), dw.data());
        k.norm(dw.data(), n, c, t(p + "n.weight"), t(p + "n.bias"));
        const float *wa = t(p + "a.weight"), *ba = t(p + "a.bias"), *wb = t(p + "b.weight"), *bb = t(p + "b.bias"), *g = t(p + "g");
        // a few at a time, so that it stays in the cache
        const int part = 16;
        up.resize(size_t(part) * (m + c));
        for (int i = 0; i < n; i += part) {
            const int l = std::min(part, n - i);
            k.linear(dw.data() + size_t(i) * c, l, c, m, wa, ba, up.data());
            k.hardswish(up.data(), l * m);
            float* out = up.data() + size_t(part) * m;
            k.linear(up.data(), l, m, c, wb, bb, out);
            float* to = x.data() + size_t(i) * c;
            for (int r = 0; r < l; ++r)
                for (int j = 0; j < c; ++j) to[r * c + j] += out[r * c + j] * g[j];
        }
    };
    for (int i = 0; i < 2; ++i) block(QString("enc.b1.%1.").arg(i), ch_);
    k.norm(x.data(), h * w, ch_, t("enc.n1.n.weight"), t("enc.n1.n.bias"));
    std::vector<float> y(size_t(h / 2) * (w / 2) * dm_);
    k.conv(x.data(), h, w, ch_, dm_, 2, 0, t("enc.d.weight"), t("enc.d.bias"), y.data());
    h /= 2;
    w /= 2;
    x.swap(y);
    for (int i = 0; i < blocks_; ++i) block(QString("enc.b2.%1.").arg(i), dm_);
    k.norm(x.data(), h * w, dm_, t("enc.n2.weight"), t("enc.n2.bias"));
    // where it is
    const int q = dm_ / 4;
    std::vector<float> f(static_cast<size_t>(q));
    for (int i = 0; i < q; ++i) f[size_t(i)] = std::exp(float(2 * i) * float(-std::log(10000.0) / (dm_ / 2)));
    for (int r = 0; r < h; ++r)
        for (int c = 0; c < w; ++c) {
            float* p = x.data() + (size_t(r) * w + c) * dm_;
            for (int i = 0; i < q; ++i) {
                p[i] += std::sin(float(r) * f[size_t(i)]);
                p[q + i] += std::cos(float(r) * f[size_t(i)]);
                p[2 * q + i] += std::sin(float(c) * f[size_t(i)]);
                p[3 * q + i] += std::cos(float(c) * f[size_t(i)]);
            }
        }
    *count = h * w;
    return x;
}

std::vector<MathNet::Guess> MathNet::read(const std::vector<float>& picture, int W, int H, int beams) const {
    const Kernels& k = kernels();
    int n = 0;
    const std::vector<float> m = encode(picture, W, H, &n);
    const int c = dm_, V = int(tokens_.size()), LONGEST = 96;
    struct Memory {  // what the layers see of the picture
        std::vector<float> k, v;
    };
    std::vector<Memory> mem(static_cast<size_t>(layers_));
    for (int l = 0; l < layers_; ++l) {
        const QString p = QString("dec.%1.ca.").arg(l);
        mem[size_t(l)].k.resize(size_t(n) * c);
        mem[size_t(l)].v.resize(size_t(n) * c);
        k.linear(m.data(), n, c, c, t(p + "k.weight"), t(p + "k.bias"), mem[size_t(l)].k.data());
        k.linear(m.data(), n, c, c, t(p + "v.weight"), t(p + "v.bias"), mem[size_t(l)].v.data());
    }
    struct Beam {
        QVector<int> tokens{1};
        double log = 0, least = 0;
        std::vector<std::vector<float>> k, v;  // of what has been written so far
    };
    std::vector<Beam> live(1);
    live[0].k.resize(size_t(layers_));
    live[0].v.resize(size_t(layers_));
    std::vector<Guess> done;
    std::vector<float> x(static_cast<size_t>(c)), y(static_cast<size_t>(c)), q(static_cast<size_t>(c)), kk(static_cast<size_t>(c)), vv(static_cast<size_t>(c)), o(static_cast<size_t>(c)), ff(size_t(3 * c)), score(size_t(std::max(n, 128))), logit(static_cast<size_t>(V));
    const float *emb = t("emb"), *pos = t("pos"), *bias = t("bias"), *out = t("out");
    for (int step = 0; step < LONGEST && !live.empty(); ++step) {
        struct Next {
            int beam, token;
            double log, p;
        };
        std::vector<Next> next;
        for (size_t b = 0; b < live.size(); ++b) {
            Beam& bm = live[b];
            const int token = bm.tokens.last();
            for (int i = 0; i < c; ++i) x[size_t(i)] = emb[token * c + i] + pos[step * c + i];
            for (int l = 0; l < layers_; ++l) {
                const QString p = QString("dec.%1.").arg(l);
                y = x;
                k.norm(y.data(), 1, c, t(p + "n1.weight"), t(p + "n1.bias"));
                k.linear(y.data(), 1, c, c, t(p + "sa.q.weight"), t(p + "sa.q.bias"), q.data());
                k.linear(y.data(), 1, c, c, t(p + "sa.k.weight"), t(p + "sa.k.bias"), kk.data());
                k.linear(y.data(), 1, c, c, t(p + "sa.v.weight"), t(p + "sa.v.bias"), vv.data());
                bm.k[size_t(l)].insert(bm.k[size_t(l)].end(), kk.begin(), kk.end());
                bm.v[size_t(l)].insert(bm.v[size_t(l)].end(), vv.begin(), vv.end());
                k.attend(q.data(), bm.k[size_t(l)].data(), bm.v[size_t(l)].data(), step + 1, c, heads_, o.data(), score.data());
                k.linear(o.data(), 1, c, c, t(p + "sa.o.weight"), t(p + "sa.o.bias"), y.data());
                for (int i = 0; i < c; ++i) x[size_t(i)] += y[size_t(i)];
                y = x;
                k.norm(y.data(), 1, c, t(p + "n2.weight"), t(p + "n2.bias"));
                k.linear(y.data(), 1, c, c, t(p + "ca.q.weight"), t(p + "ca.q.bias"), q.data());
                k.attend(q.data(), mem[size_t(l)].k.data(), mem[size_t(l)].v.data(), n, c, heads_, o.data(), score.data());
                k.linear(o.data(), 1, c, c, t(p + "ca.o.weight"), t(p + "ca.o.bias"), y.data());
                for (int i = 0; i < c; ++i) x[size_t(i)] += y[size_t(i)];
                y = x;
                k.norm(y.data(), 1, c, t(p + "n3.weight"), t(p + "n3.bias"));
                k.linear(y.data(), 1, c, 3 * c, t(p + "f1.weight"), t(p + "f1.bias"), ff.data());
                k.hardswish(ff.data(), 3 * c);
                k.linear(ff.data(), 1, 3 * c, c, t(p + "f2.weight"), t(p + "f2.bias"), y.data());
                for (int i = 0; i < c; ++i) x[size_t(i)] += y[size_t(i)];
            }
            k.norm(x.data(), 1, c, t("n.weight"), t("n.bias"));
            k.linear(x.data(), 1, c, V, out, bias, logit.data());
            float most = -1e30f;
            for (float v : logit) most = std::max(most, v);
            double sum = 0;
            for (float v : logit) sum += std::exp(double(v - most));
            const double ls = std::log(sum);
            // the likeliest few
            QVector<int> order;
            for (int v = 2; v < V; ++v) order << v;
            const int take = std::min<int>(beams, int(order.size()));
            std::partial_sort(order.begin(), order.begin() + take, order.end(), [&](int a, int d) { return logit[size_t(a)] > logit[size_t(d)]; });
            for (int i = 0; i < take; ++i) {
                const double lp = double(logit[size_t(order[i])] - most) - ls;
                next.push_back({int(b), order[i], bm.log + lp, lp});
            }
        }
        std::sort(next.begin(), next.end(), [](const Next& a, const Next& b) { return a.log > b.log; });
        std::vector<Beam> now;
        for (auto& e : next) {
            if (int(now.size()) >= beams) break;
            const Beam& from = live[size_t(e.beam)];
            if (e.token == 2) {
                Guess g;
                g.tokens = from.tokens.mid(1);
                g.sure = std::exp(std::min(from.least, e.p));
                g.score = e.log / double(g.tokens.size() + 1);
                if (!g.tokens.isEmpty()) done.push_back(g);
                continue;
            }
            Beam b = from;
            b.tokens << e.token;
            b.log = e.log;
            b.least = std::min(b.least, e.p);
            now.push_back(std::move(b));
        }
        live = std::move(now);
        std::sort(done.begin(), done.end(), [](const Guess& a, const Guess& b) { return a.score > b.score; });
        // nothing that isn't finished can become better than what is
        if (int(done.size()) >= beams && !live.empty() && live[0].log / double(live[0].tokens.size()) < done[size_t(beams - 1)].score) break;
        if (int(done.size()) >= 2 * beams) break;
    }
    if (done.empty() && !live.empty()) {
        Guess g;
        g.tokens = live[0].tokens.mid(1);
        done.push_back(g);
    }
    if (int(done.size()) > beams) done.resize(size_t(beams));
    return done;
}
