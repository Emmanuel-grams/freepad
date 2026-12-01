// Whole numbers of any size, and fractions of them.
#pragma once
#include <QString>
#include <QVector>
#include <cstdint>

namespace cas {
// What a calculation may cost. Whoever goes over it is thrown Stop.
struct Stop {};
struct Error {
    QString text;
};
void tick(qint64 n = 1);
class Budget {  // for as long as it lives, in this thread
public:
    explicit Budget(qint64 n);
    ~Budget();

private:
    qint64 before_;
};

class Big {
public:
    Big(qint64 v = 0);
    static Big parse(const QString& digits, int base = 10);
    bool isZero() const { return m_.isEmpty(); }
    bool isNeg() const { return neg_; }
    bool isOne() const { return !neg_ && m_.size() == 1 && m_[0] == 1; }
    bool isEven() const { return m_.isEmpty() || !(m_[0] & 1); }
    int sign() const { return m_.isEmpty() ? 0 : neg_ ? -1 : 1; }
    int bits() const;
    bool fits() const { return bits() <= 62; }
    qint64 toLong() const;  // if it fits
    double toDouble() const;
    QString toString(int base = 10) const;
    Big abs() const;
    Big operator-() const;
    Big pow(unsigned n) const;
    Big root(unsigned k, bool* exact) const;  // of one that isn't negative; rounded down
    static int cmp(const Big& a, const Big& b);
    static Big gcd(Big a, Big b);
    static void divmod(const Big& a, const Big& b, Big* q, Big* r);  // towards zero

    friend Big operator+(const Big& a, const Big& b);
    friend Big operator-(const Big& a, const Big& b);
    friend Big operator*(const Big& a, const Big& b);
    friend Big operator/(const Big& a, const Big& b);
    friend Big operator%(const Big& a, const Big& b);
    friend bool operator==(const Big& a, const Big& b) { return cmp(a, b) == 0; }
    friend bool operator!=(const Big& a, const Big& b) { return cmp(a, b) != 0; }
    friend bool operator<(const Big& a, const Big& b) { return cmp(a, b) < 0; }

private:
    void trim();
    static int cmpAbs(const Big& a, const Big& b);
    static Big addAbs(const Big& a, const Big& b);
    static Big subAbs(const Big& a, const Big& b);  // a >= b
    QVector<quint32> m_;                            // lowest first
    bool neg_ = false;
};

class Rat {
public:
    Rat(qint64 v = 0) : n_(v), d_(1) {}
    Rat(const Big& n) : n_(n), d_(1) {}
    Rat(const Big& n, const Big& d);
    static Rat parse(const QString& decimal, bool* ok);  // "12", "0.25", "1.5e-3"
    const Big& num() const { return n_; }
    const Big& den() const { return d_; }
    bool isZero() const { return n_.isZero(); }
    bool isOne() const { return n_.isOne() && d_.isOne(); }
    bool isInt() const { return d_.isOne(); }
    int sign() const { return n_.sign(); }
    double toDouble() const;
    Rat abs() const { return Rat(n_.abs(), d_); }
    Rat inv() const;
    Rat operator-() const;
    Rat pow(qint64 n) const;
    Big floor() const;
    bool terminates(int digits) const;                    // as a decimal, within so many places
    QString toDecimal(int places, bool* exact) const;     // rounded, without trailing zeros
    QString toString() const;                             // "3/4"
    static int cmp(const Rat& a, const Rat& b);

    friend Rat operator+(const Rat& a, const Rat& b);
    friend Rat operator-(const Rat& a, const Rat& b);
    friend Rat operator*(const Rat& a, const Rat& b);
    friend Rat operator/(const Rat& a, const Rat& b);
    friend bool operator==(const Rat& a, const Rat& b) { return a.n_ == b.n_ && a.d_ == b.d_; }
    friend bool operator!=(const Rat& a, const Rat& b) { return !(a == b); }
    friend bool operator<(const Rat& a, const Rat& b) { return cmp(a, b) < 0; }

private:
    Big n_, d_;
};
}  // namespace cas
