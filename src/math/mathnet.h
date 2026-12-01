// A small network that reads a formula from a picture. Its numbers are in reader.bin; tools/reader has what made them.
#pragma once
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>
#include <vector>

struct Kernels {
    void (*linear)(const float* x, int n, int in, int out, const float* w, const float* b, float* y);
    void (*norm)(float* x, int n, int c, const float* g, const float* b);
    void (*hardswish)(float* x, int n);
    void (*depthwise)(const float* x, int H, int W, int c, const float* w, const float* b, float* y);
    void (*conv)(const float* x, int H, int W, int in, int out, int k, int pad, const float* w, const float* b, float* y);
    void (*attend)(const float* q, const float* k, const float* v, int n, int c, int heads, float* out, float* score);
};
const Kernels& kernelsBase();
const Kernels& kernelsAvx2();

class MathNet {
public:
    bool load(const QByteArray& data);           // false if it isn't one
    qint64 bytes() const { return bytes_; }      // in memory
    const QStringList& tokens() const { return tokens_; }
    struct Guess {
        QVector<int> tokens;
        double sure = 0;    // the likelihood of the token it was least sure of
        double score = 0;   // how likely all of it is, per token
    };
    // white on black, 0 to 1, row by row; most likely first
    std::vector<Guess> read(const std::vector<float>& picture, int width, int height, int beams = 4) const;
    static bool fast();     // AVX2

private:
    struct Tensor {
        QVector<int> shape;
        std::vector<float> v;
    };
    const float* t(const char* name) const;
    const float* t(const QString& name) const;
    std::vector<float> encode(const std::vector<float>& picture, int W, int H, int* n) const;
    QHash<QString, Tensor> tensors_;
    QStringList tokens_;
    int dm_ = 0, ch_ = 0, blocks_ = 0, layers_ = 0, heads_ = 6;
    qint64 bytes_ = 0;
};
