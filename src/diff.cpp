#include "diff.h"

#include <QHash>
#include <QRegularExpression>

namespace diff {
namespace {
// Myers' algorithm on numbers, in linear space, with a limit after which it settles for less than the best.
struct Myers {
    const QVector<int>&a, &b;
    QVector<bool> da, db;  // what is deleted, inserted
    QVector<int> vf, vb;
    int budget = 60'000'000;

    Myers(const QVector<int>& x, const QVector<int>& y) : a(x), b(y), da(x.size()), db(y.size()) {
        const int n = int(x.size() + y.size()) * 2 + 4;
        vf.resize(n);
        vb.resize(n);
    }

    bool middle(int a0, int a1, int b0, int b1, int* x, int* y) {
        const int n = a1 - a0, m = b1 - b0, delta = n - m, off = int(vf.size()) / 2;
        const bool odd = delta & 1;
        vf[off + 1] = 0;
        vb[off + 1] = 0;
        const int max = (n + m + 1) / 2;
        for (int d = 0; d <= max; ++d) {
            if ((budget -= d * 2 + 2) < 0) return false;
            for (int k = -d; k <= d; k += 2) {
                int i = k == -d || (k != d && vf[off + k - 1] < vf[off + k + 1]) ? vf[off + k + 1] : vf[off + k - 1] + 1;
                int j = i - k;
                while (i < n && j < m && a[a0 + i] == b[b0 + j]) ++i, ++j;
                vf[off + k] = i;
                if (odd && k - delta >= -(d - 1) && k - delta <= d - 1 && i + vb[off - (k - delta)] >= n) {
                    *x = a0 + i;
                    *y = b0 + j;
                    return true;
                }
            }
            for (int k = -d; k <= d; k += 2) {
                int i = k == -d || (k != d && vb[off + k - 1] < vb[off + k + 1]) ? vb[off + k + 1] : vb[off + k - 1] + 1;
                int j = i - k;
                while (i < n && j < m && a[a1 - 1 - i] == b[b1 - 1 - j]) ++i, ++j;
                vb[off + k] = i;
                if (!odd && -k + delta >= -d && -k + delta <= d && i + vf[off - k + delta] >= n) {
                    *x = a1 - i;
                    *y = b1 - j;
                    return true;
                }
            }
        }
        return false;
    }

    void run(int a0, int a1, int b0, int b1) {
        while (a0 < a1 && b0 < b1 && a[a0] == b[b0]) ++a0, ++b0;
        while (a0 < a1 && b0 < b1 && a[a1 - 1] == b[b1 - 1]) --a1, --b1;
        if (a0 == a1) {
            for (int i = b0; i < b1; ++i) db[i] = true;
            return;
        }
        if (b0 == b1) {
            for (int i = a0; i < a1; ++i) da[i] = true;
            return;
        }
        int x = 0, y = 0;
        if (!middle(a0, a1, b0, b1, &x, &y) || (x == a0 && y == b0) || (x == a1 && y == b1)) {
            for (int i = a0; i < a1; ++i) da[i] = true;
            for (int i = b0; i < b1; ++i) db[i] = true;
            return;
        }
        run(a0, x, b0, y);
        run(x, a1, y, b1);
    }
};

template <class T>
QVector<Piece> pieces(const QVector<T>& a, const QVector<T>& b) {
    QHash<T, int> id;
    QVector<int> x, y;
    x.reserve(a.size());
    y.reserve(b.size());
    auto number = [&](const T& s) {
        const auto it = id.constFind(s);
        if (it != id.constEnd()) return *it;
        const int n = int(id.size());
        id.insert(s, n);
        return n;
    };
    for (auto& s : a) x << number(s);
    for (auto& s : b) y << number(s);
    Myers m(x, y);
    m.run(0, int(x.size()), 0, int(y.size()));
    QVector<Piece> out;
    int i = 0, j = 0;
    while (i < x.size() || j < y.size()) {
        Piece p;
        p.a = i;
        p.b = j;
        while (i < x.size() && j < y.size() && !m.da[i] && !m.db[j]) ++i, ++j;
        p.an = i - p.a;
        p.bn = j - p.b;
        if (p.an) out << p;
        p = Piece();
        p.same = false;
        p.a = i;
        p.b = j;
        while (i < x.size() && m.da[i]) ++i;
        while (j < y.size() && m.db[j]) ++j;
        p.an = i - p.a;
        p.bn = j - p.b;
        if (p.an || p.bn) out << p;
    }
    return out;
}
}  // namespace

QVector<Piece> lines(const QStringList& a, const QStringList& b) { return pieces<QString>(a, b); }

void words(const QString& a, const QString& b, QVector<Span>* inA, QVector<Span>* inB) {
    inA->clear();
    inB->clear();
    static const QRegularExpression re(R"(\w+|\s+|.)");
    auto split = [](const QString& s) {
        QVector<QString> v;
        auto it = re.globalMatch(s);
        while (it.hasNext()) v << it.next().captured();
        return v;
    };
    const auto x = split(a), y = split(b);
    if (x.size() > 2000 || y.size() > 2000) return;
    const auto p = pieces<QString>(x, y);
    int same = 0;
    for (auto& q : p)
        if (q.same)
            for (int i = 0; i < q.an; ++i) same += int(x[q.a + i].trimmed().size());
    if (same * 4 < qMin(a.trimmed().size(), b.trimmed().size())) return;  // nothing in common: the whole line says it
    auto offsets = [](const QVector<QString>& v) {
        QVector<int> o{0};
        for (auto& s : v) o << o.last() + int(s.size());
        return o;
    };
    const auto ox = offsets(x), oy = offsets(y);
    for (auto& q : p)
        if (!q.same) {
            if (q.an) inA->append({ox[q.a], ox[q.a + q.an] - ox[q.a]});
            if (q.bn) inB->append({oy[q.b], oy[q.b + q.bn] - oy[q.b]});
        }
}

}  // namespace diff
