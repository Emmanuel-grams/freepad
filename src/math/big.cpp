#include "big.h"

#include <algorithm>
#include <cmath>

namespace cas {
static thread_local qint64 left_ = 2'000'000;

void tick(qint64 n) {
    left_ -= n;
    if (left_ < 0) throw Stop();
}

Budget::Budget(qint64 n) : before_(left_) { left_ = n; }
Budget::~Budget() { left_ = before_; }

// ---------------------------------------------------------------- whole numbers
Big::Big(qint64 v) {
    neg_ = v < 0;
    quint64 u = neg_ ? quint64(0) - quint64(v) : quint64(v);
    while (u) {
        m_ << quint32(u);
        u >>= 32;
    }
}

void Big::trim() {
    while (!m_.isEmpty() && m_.last() == 0) m_.removeLast();
    if (m_.isEmpty()) neg_ = false;
}

Big Big::parse(const QString& s, int base) {
    Big r;
    for (QChar c : s) {
        const int d = c.isDigit() ? c.digitValue() : c.toLower().unicode() - 'a' + 10;
        quint64 carry = quint64(d);
        for (auto& x : r.m_) {
            const quint64 v = quint64(x) * quint64(base) + carry;
            x = quint32(v);
            carry = v >> 32;
        }
        if (carry) r.m_ << quint32(carry);
        tick(1 + r.m_.size() / 4);
    }
    r.trim();
    return r;
}

int Big::bits() const {
    if (m_.isEmpty()) return 0;
    int n = int(m_.size() - 1) * 32;
    for (quint32 x = m_.last(); x; x >>= 1) ++n;
    return n;
}

qint64 Big::toLong() const {
    quint64 u = 0;
    for (qsizetype i = m_.size() - 1; i >= 0; --i) u = (u << 32) | m_[i];
    return neg_ ? -qint64(u) : qint64(u);
}

double Big::toDouble() const {
    double v = 0;
    for (qsizetype i = m_.size() - 1; i >= 0; --i) v = v * 4294967296.0 + m_[i];
    return neg_ ? -v : v;
}

QString Big::toString(int base) const {
    if (m_.isEmpty()) return "0";
    QVector<quint32> m = m_;
    QString s;
    const quint32 chunk = base == 10 ? 1'000'000'000u : base == 16 ? 0x10000000u : base == 2 ? 0x10000000u : 0x8000000u;  // 10^9, 16^7, 2^28, 8^9
    const int width = base == 10 ? 9 : base == 16 ? 7 : base == 2 ? 28 : 9;
    while (!m.isEmpty()) {
        quint64 rem = 0;
        for (qsizetype i = m.size() - 1; i >= 0; --i) {
            const quint64 v = (rem << 32) | m[i];
            m[i] = quint32(v / chunk);
            rem = v % chunk;
        }
        while (!m.isEmpty() && m.last() == 0) m.removeLast();
        QString part = QString::number(rem, base);
        if (!m.isEmpty()) part = part.rightJustified(width, '0');
        s.prepend(part);
        tick(1 + m.size() / 4);
    }
    return neg_ ? "-" + s : s;
}

Big Big::abs() const {
    Big r = *this;
    r.neg_ = false;
    return r;
}

Big Big::operator-() const {
    Big r = *this;
    if (!r.m_.isEmpty()) r.neg_ = !r.neg_;
    return r;
}

int Big::cmpAbs(const Big& a, const Big& b) {
    if (a.m_.size() != b.m_.size()) return a.m_.size() < b.m_.size() ? -1 : 1;
    for (qsizetype i = a.m_.size() - 1; i >= 0; --i)
        if (a.m_[i] != b.m_[i]) return a.m_[i] < b.m_[i] ? -1 : 1;
    return 0;
}

int Big::cmp(const Big& a, const Big& b) {
    if (a.neg_ != b.neg_) return a.neg_ ? -1 : 1;
    return a.neg_ ? -cmpAbs(a, b) : cmpAbs(a, b);
}

Big Big::addAbs(const Big& a, const Big& b) {
    Big r;
    const qsizetype n = std::max(a.m_.size(), b.m_.size());
    r.m_.reserve(n + 1);
    quint64 carry = 0;
    for (qsizetype i = 0; i < n; ++i) {
        const quint64 v = quint64(i < a.m_.size() ? a.m_[i] : 0) + (i < b.m_.size() ? b.m_[i] : 0) + carry;
        r.m_ << quint32(v);
        carry = v >> 32;
    }
    if (carry) r.m_ << quint32(carry);
    return r;
}

Big Big::subAbs(const Big& a, const Big& b) {
    Big r;
    r.m_.reserve(a.m_.size());
    qint64 borrow = 0;
    for (qsizetype i = 0; i < a.m_.size(); ++i) {
        qint64 v = qint64(a.m_[i]) - (i < b.m_.size() ? b.m_[i] : 0) - borrow;
        borrow = v < 0;
        if (v < 0) v += qint64(1) << 32;
        r.m_ << quint32(v);
    }
    r.trim();
    return r;
}

Big operator+(const Big& a, const Big& b) {
    if (a.neg_ == b.neg_) {
        Big r = Big::addAbs(a, b);
        r.neg_ = a.neg_ && !r.m_.isEmpty();
        return r;
    }
    const int c = Big::cmpAbs(a, b);
    if (c == 0) return Big();
    Big r = c > 0 ? Big::subAbs(a, b) : Big::subAbs(b, a);
    r.neg_ = c > 0 ? a.neg_ : b.neg_;
    return r;
}

Big operator-(const Big& a, const Big& b) { return a + (-b); }

Big operator*(const Big& a, const Big& b) {
    Big r;
    if (a.m_.isEmpty() || b.m_.isEmpty()) return r;
    tick(1 + a.m_.size() * b.m_.size() / 64);
    r.m_.fill(0, a.m_.size() + b.m_.size());
    for (qsizetype i = 0; i < a.m_.size(); ++i) {
        quint64 carry = 0;
        for (qsizetype k = 0; k < b.m_.size(); ++k) {
            const quint64 v = quint64(a.m_[i]) * b.m_[k] + r.m_[i + k] + carry;
            r.m_[i + k] = quint32(v);
            carry = v >> 32;
        }
        r.m_[i + b.m_.size()] += quint32(carry);
    }
    r.neg_ = a.neg_ != b.neg_;
    r.trim();
    return r;
}

void Big::divmod(const Big& a, const Big& b, Big* q, Big* r) {
    if (b.isZero()) throw Error{"Division by zero"};
    if (cmpAbs(a, b) < 0) {
        if (q) *q = Big();
        if (r) *r = a;
        return;
    }
    Big quo, rem;
    if (b.m_.size() == 1) {
        quo.m_.resize(a.m_.size());
        quint64 x = 0;
        for (qsizetype i = a.m_.size() - 1; i >= 0; --i) {
            x = (x << 32) | a.m_[i];
            quo.m_[i] = quint32(x / b.m_[0]);
            x %= b.m_[0];
        }
        rem = Big(qint64(x));
    } else {  // Knuth's algorithm D
        tick(1 + a.m_.size() * b.m_.size() / 64);
        int s = 0;
        for (quint32 top = b.m_.last(); !(top & 0x80000000u); top <<= 1) ++s;
        auto shl = [s](const QVector<quint32>& v, bool extra) {
            QVector<quint32> o(v.size() + (extra ? 1 : 0), 0);
            quint32 c = 0;
            for (qsizetype i = 0; i < v.size(); ++i) {
                o[i] = (v[i] << s) | c;
                c = s ? v[i] >> (32 - s) : 0;
            }
            if (extra) o[v.size()] = c;
            return o;
        };
        QVector<quint32> u = shl(a.m_, true);
        const QVector<quint32> v = shl(b.m_, false);
        const qsizetype n = v.size(), m = u.size() - n - 1;
        quo.m_.fill(0, m + 1);
        for (qsizetype j = m; j >= 0; --j) {
            const quint64 top = (quint64(u[j + n]) << 32) | u[j + n - 1];
            quint64 qh = top / v[n - 1], rh = top % v[n - 1];
            while (qh >> 32 || qh * v[n - 2] > ((rh << 32) | u[j + n - 2])) {
                --qh;
                rh += v[n - 1];
                if (rh >> 32) break;
            }
            qint64 borrow = 0;
            quint64 carry = 0;
            for (qsizetype i = 0; i < n; ++i) {
                const quint64 p = qh * v[i] + carry;
                carry = p >> 32;
                qint64 t = qint64(u[i + j]) - borrow - qint64(quint32(p));
                borrow = t < 0;
                u[i + j] = quint32(t);
            }
            qint64 t = qint64(u[j + n]) - borrow - qint64(carry);
            borrow = t < 0;
            u[j + n] = quint32(t);
            if (borrow) {
                --qh;
                quint64 c = 0;
                for (qsizetype i = 0; i < n; ++i) {
                    const quint64 x = quint64(u[i + j]) + v[i] + c;
                    u[i + j] = quint32(x);
                    c = x >> 32;
                }
                u[j + n] += quint32(c);
            }
            quo.m_[j] = quint32(qh);
        }
        rem.m_.resize(n);
        for (qsizetype i = 0; i < n; ++i) rem.m_[i] = s ? (u[i] >> s) | (quint32(quint64(u[i + 1]) << (32 - s))) : u[i];
    }
    quo.neg_ = a.neg_ != b.neg_;
    rem.neg_ = a.neg_;
    quo.trim();
    rem.trim();
    if (q) *q = quo;
    if (r) *r = rem;
}

Big operator/(const Big& a, const Big& b) {
    Big q;
    Big::divmod(a, b, &q, nullptr);
    return q;
}

Big operator%(const Big& a, const Big& b) {
    Big r;
    Big::divmod(a, b, nullptr, &r);
    return r;
}

Big Big::gcd(Big a, Big b) {
    a = a.abs();
    b = b.abs();
    while (!b.isZero()) {
        tick();
        Big r = a % b;
        a = b;
        b = r;
    }
    return a;
}

Big Big::pow(unsigned n) const {
    if (qint64(bits()) * n > 220'000) throw Stop();
    Big r(1), b = *this;
    while (n) {
        if (n & 1) r = r * b;
        n >>= 1;
        if (n) b = b * b;
    }
    return r;
}

Big Big::root(unsigned k, bool* exact) const {
    if (isZero() || isOne() || k == 1) {
        if (exact) *exact = true;
        return *this;
    }
    // Newton, from above
    Big x(1);
    for (int i = 0; i < bits() / int(k) + 1; ++i) x = x + x;
    while (true) {
        tick(4);
        const Big p = x.pow(k - 1);
        const Big y = (x * Big(qint64(k) - 1) + *this / p) / Big(qint64(k));
        if (!(y < x)) break;
        x = y;
    }
    if (exact) *exact = x.pow(k) == *this;
    return x;
}

// ---------------------------------------------------------------- fractions
Rat::Rat(const Big& n, const Big& d) : n_(n), d_(d) {
    if (d_.isZero()) throw Error{"Division by zero"};
    if (d_.isNeg()) {
        n_ = -n_;
        d_ = -d_;
    }
    if (d_.isOne()) return;
    const Big g = Big::gcd(n_, d_);
    if (!g.isOne()) {
        n_ = n_ / g;
        d_ = d_ / g;
    }
}

Rat Rat::parse(const QString& text, bool* ok) {
    QString s = text.toLower();
    qint64 exp = 0;
    if (const int e = int(s.indexOf('e')); e >= 0) {
        bool good = false;
        exp = s.mid(e + 1).toLongLong(&good);
        if (!good || qAbs(exp) > 5000) {
            *ok = false;
            return {};
        }
        s = s.left(e);
    }
    const int dot = int(s.indexOf('.'));
    QString digits = s;
    digits.remove('.');
    if (dot >= 0) exp -= s.size() - dot - 1;
    *ok = !digits.isEmpty() && digits.size() < 4000;
    for (QChar c : digits) *ok = *ok && c.isDigit();
    if (!*ok) return {};
    const Big n = Big::parse(digits);
    return exp >= 0 ? Rat(n * Big(10).pow(unsigned(exp))) : Rat(n, Big(10).pow(unsigned(-exp)));
}

double Rat::toDouble() const {
    const int nb = n_.bits(), db = d_.bits();
    if (nb < 1000 && db < 1000) return n_.toDouble() / d_.toDouble();
    // both too large for a double: as much of them as fits
    const int shift = std::max(0, std::min(nb, db) - 200);
    const Big two = Big(2).pow(unsigned(shift));
    return (n_ / two).toDouble() / (d_ / two).toDouble();
}

Rat Rat::inv() const { return Rat(d_, n_); }

Rat Rat::operator-() const {
    Rat r = *this;
    r.n_ = -r.n_;
    return r;
}

Rat Rat::pow(qint64 n) const {
    if (n < 0) return inv().pow(-n);
    Rat r;
    r.n_ = n_.pow(unsigned(n));
    r.d_ = d_.pow(unsigned(n));
    return r;
}

Big Rat::floor() const {
    Big q, r;
    Big::divmod(n_, d_, &q, &r);
    return r.isNeg() ? q - Big(1) : q;
}

bool Rat::terminates(int digits) const {
    Big d = d_;
    int twos = 0, fives = 0;
    while (d.isEven() && twos <= digits + 1) {
        d = d / Big(2);
        ++twos;
    }
    while (fives <= digits + 1 && (d % Big(5)).isZero()) {
        d = d / Big(5);
        ++fives;
    }
    return d.isOne() && std::max(twos, fives) <= digits;
}

QString Rat::toDecimal(int places, bool* exact) const {
    const Big scale = Big(10).pow(unsigned(places));
    Big q, r;
    Big::divmod(n_.abs() * scale, d_, &q, &r);
    if (exact) *exact = r.isZero();
    if (!(r + r < d_)) q = q + Big(1);
    QString s = q.toString().rightJustified(places + 1, '0');
    if (places) {
        s.insert(s.size() - places, '.');
        while (s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
    }
    return n_.isNeg() && s != "0" ? "-" + s : s;
}

QString Rat::toString() const { return isInt() ? n_.toString() : n_.toString() + "/" + d_.toString(); }

int Rat::cmp(const Rat& a, const Rat& b) {
    if (a.d_ == b.d_) return Big::cmp(a.n_, b.n_);
    return Big::cmp(a.n_ * b.d_, b.n_ * a.d_);
}

Rat operator+(const Rat& a, const Rat& b) { return a.d_ == b.d_ ? Rat(a.n_ + b.n_, a.d_) : Rat(a.n_ * b.d_ + b.n_ * a.d_, a.d_ * b.d_); }
Rat operator-(const Rat& a, const Rat& b) { return a + (-b); }
Rat operator*(const Rat& a, const Rat& b) { return Rat(a.n_ * b.n_, a.d_ * b.d_); }
Rat operator/(const Rat& a, const Rat& b) { return Rat(a.n_ * b.d_, a.d_ * b.n_); }
}  // namespace cas
