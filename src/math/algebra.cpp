#include "algebra.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace cas {
// ---------------------------------------------------------------- multiplying out
static Exs termsOf(const Ex& e) { return e->k == K::Add ? e->a : Exs{e}; }

static Ex expandProduct(const Ex& a, const Ex& b) {
    const Exs x = termsOf(a), y = termsOf(b);
    if (x.size() * y.size() > 6000) throw Stop();
    Exs out;
    out.reserve(x.size() * y.size());
    for (auto& p : x)
        for (auto& q : y) out << mul(p, q);
    return add(out);
}

Ex expand(const Ex& e) {
    tick();
    if (e->a.isEmpty()) return e;
    switch (e->k) {
    case K::Add: {
        Exs l;
        for (auto& x : e->a) l << expand(x);
        return add(l);
    }
    case K::Mul: {
        Ex r = num(1);
        Exs plain;
        for (auto& x : e->a) {
            const Ex y = expand(x);
            if (y->k == K::Add) r = expandProduct(r, y);
            else plain << y;
        }
        return plain.isEmpty() ? r : expandProduct(r, mul(plain));
    }
    case K::Pow: {
        const Ex b = expand(e->a[0]), n = expand(e->a[1]);
        if (b->k == K::Add && isInt(n) && n->q.num().fits()) {
            const qint64 k = n->q.num().toLong();
            if (k >= 2 && k <= 40) {
                Ex r = b;
                for (qint64 i = 1; i < k; ++i) r = expandProduct(r, b);
                return r;
            }
            if (k <= -1 && k >= -40) return pow(expand(pow(b, num(-k))), num(-1));
        }
        if (n->k == K::Add && (isConst(b, "e") || b->k == K::Num || b->k == K::Sym)) {  // a^(x+y) = a^x a^y
            Exs l;
            for (auto& x : n->a) l << pow(b, x);
            return mul(l);
        }
        return pow(b, n);
    }
    case K::Rel: return rel(e->name, expand(e->a[0]), expand(e->a[1]));
    case K::Fn: {
        Exs l;
        for (auto& x : e->a) l << expand(x);
        return fn(e->name, l);
    }
    case K::List: {
        Exs l;
        for (auto& x : e->a) l << expand(x);
        return list(l);
    }
    default: return e;
    }
}

bool zero(const Ex& e) {
    if (isNum(e, 0)) return true;
    if (e->k == K::Real) return std::fabs(e->d) < 1e-12;
    const Ex x = expand(e);
    if (isNum(x, 0)) return true;
    // at several places, as numbers
    const auto s = symbols(e);
    if (s.size() > 6) return false;
    int good = 0;
    for (int t = 0; t < 12 && good < 5; ++t) {
        QMap<QString, Cx> at;
        double scale = 0;
        for (int i = 0; i < s.size(); ++i) at[s[i]] = Cx(.3137 + .7211 * t + .5173 * i + .131 * t * i, 0);
        const Cx v = value(x, at);
        if (!std::isfinite(v.real()) || !std::isfinite(v.imag())) continue;
        for (auto& p : termsOf(x)) scale = std::max(scale, std::abs(value(p, at)));
        if (std::abs(v) > 1e-9 * (1 + scale)) return false;
        ++good;
    }
    return good >= 3;
}

// ---------------------------------------------------------------- polynomials
bool polynomial(const Ex& e, const QString& x, Exs* out, int most) {
    const Ex p = expand(e);
    std::map<qint64, Exs> by;
    for (auto& t : termsOf(p)) {
        qint64 n = 0;
        Exs rest;
        const Exs fs = t->k == K::Mul ? t->a : Exs{t};
        for (auto& f : fs) {
            if (isSym(f, x)) n += 1;
            else if (f->k == K::Pow && isSym(f->a[0], x)) {
                if (!isInt(f->a[1]) || f->a[1]->q.sign() < 0 || !f->a[1]->q.num().fits()) return false;
                n += f->a[1]->q.num().toLong();
            } else if (has(f, x)) {
                return false;
            } else {
                rest << f;
            }
        }
        if (n > most) return false;
        by[n] << mul(rest);
    }
    out->clear();
    const qint64 deg = by.empty() ? 0 : by.rbegin()->first;
    for (qint64 i = 0; i <= deg; ++i) *out << (by.count(i) ? add(by[i]) : num(0));
    while (out->size() > 1 && isNum(out->last(), 0)) out->removeLast();
    return true;
}

bool polynomial(const Ex& e, const QString& x, Poly* p, int most) {
    Exs c;
    if (!polynomial(e, x, &c, most)) return false;
    p->clear();
    for (auto& k : c) {
        if (k->k != K::Num) return false;
        *p << k->q;
    }
    *p = trim(*p);
    return true;
}

Poly trim(Poly p) {
    while (!p.isEmpty() && p.last().isZero()) p.removeLast();
    return p;
}

int degree(const Poly& p) { return int(p.size()) - 1; }

Ex fromPoly(const Poly& p, const Ex& x) {
    Exs l;
    for (int i = 0; i < p.size(); ++i) l << mul(num(p[i]), pow(x, num(i)));
    return add(l);
}

Poly times(const Poly& a, const Poly& b) {
    if (a.isEmpty() || b.isEmpty()) return {};
    Poly r(a.size() + b.size() - 1);
    for (int i = 0; i < a.size(); ++i)
        for (int k = 0; k < b.size(); ++k) r[i + k] = r[i + k] + a[i] * b[k];
    return trim(r);
}

Poly plus(const Poly& a, const Poly& b) {
    Poly r(std::max(a.size(), b.size()));
    for (int i = 0; i < r.size(); ++i) r[i] = (i < a.size() ? a[i] : Rat(0)) + (i < b.size() ? b[i] : Rat(0));
    return trim(r);
}

Poly scaled(const Poly& a, const Rat& k) {
    Poly r = a;
    for (auto& x : r) x = x * k;
    return trim(r);
}

void divide(const Poly& a, const Poly& b, Poly* q, Poly* r) {
    if (b.isEmpty()) throw Error{"Division by zero"};
    Poly rem = trim(a), quo(std::max<qsizetype>(0, a.size() - b.size() + 1));
    while (rem.size() >= b.size()) {
        tick(b.size());
        const int d = int(rem.size() - b.size());
        const Rat k = rem.last() / b.last();
        quo[d] = k;
        for (int i = 0; i < b.size(); ++i) rem[i + d] = rem[i + d] - b[i] * k;
        rem.removeLast();
        rem = trim(rem);
    }
    if (q) *q = trim(quo);
    if (r) *r = rem;
}

Poly common(Poly a, Poly b) {
    a = trim(a);
    b = trim(b);
    while (!b.isEmpty()) {
        Poly r;
        divide(a, b, nullptr, &r);
        a = b;
        b = r.isEmpty() ? r : scaled(r, r.last().inv());
    }
    return a.isEmpty() ? a : scaled(a, a.last().inv());
}

Poly derived(const Poly& p) {
    Poly r;
    for (int i = 1; i < p.size(); ++i) r << p[i] * Rat(i);
    return trim(r);
}

Rat at(const Poly& p, const Rat& x) {
    Rat v;
    for (qsizetype i = p.size() - 1; i >= 0; --i) v = v * x + p[i];
    return v;
}

// with whole coefficients that have nothing in common; the factor taken out goes to *k
static Poly primitive(const Poly& p, Rat* k) {
    Big den(1), g(0);
    for (auto& c : p) den = den / Big::gcd(den, c.den()) * c.den();
    for (auto& c : p) g = Big::gcd(g, (c * Rat(den)).num());
    if (g.isZero()) g = Big(1);
    if (!p.isEmpty() && p.last().sign() < 0) g = -g;
    *k = Rat(g, den);
    return scaled(p, k->inv());
}

static QVector<Big> divisors(const Big& n, int most) {
    QVector<Big> out;
    if (n.bits() > 40) return out;
    const qint64 v = qAbs(n.toLong());
    for (qint64 i = 1; i * i <= v; ++i) {
        tick(1);
        if (i > 1'000'000) return {};
        if (v % i) continue;
        out << Big(i);
        if (i != v / i) out << Big(v / i);
        if (out.size() > most) return {};
    }
    std::sort(out.begin(), out.end());
    return out;
}

// a factor of the second degree with whole coefficients, if there is one (Kronecker's way)
static bool quadraticFactor(const Poly& p, Poly* f) {
    const int n = degree(p);
    if (n < 4 || n > 10) return false;
    const Rat v0 = at(p, 0), v1 = at(p, 1), v2 = at(p, -1);
    if (v0.isZero() || v1.isZero() || v2.isZero()) return false;
    const auto d0 = divisors(v0.num(), 60), d1 = divisors(v1.num(), 60), d2 = divisors(v2.num(), 60);
    if (d0.isEmpty() || d1.isEmpty() || d2.isEmpty() || d0.size() * d1.size() * d2.size() > 6000) return false;
    for (auto& a : d0)
        for (auto& b0 : d1)
            for (auto& c0 : d2)
                for (int s = 0; s < 4; ++s) {
                    tick(2);
                    const Rat y0(a), y1 = s & 1 ? -Rat(b0) : Rat(b0), y2 = s & 2 ? -Rat(c0) : Rat(c0);
                    // through (0, y0), (1, y1), (-1, y2)
                    const Rat c2 = (y1 + y2) / Rat(2) - y0, c1 = (y1 - y2) / Rat(2);
                    if (c2.isZero() || !c2.isInt() || !c1.isInt()) continue;
                    const Poly q{y0, c1, c2};
                    Poly quo, rem;
                    divide(p, q, &quo, &rem);
                    if (!rem.isEmpty()) continue;
                    Rat k;
                    *f = primitive(q, &k);
                    return true;
                }
    return false;
}

static void takeApart(Poly p, int times, QVector<PolyFactor>* out) {
    Rat k;
    p = primitive(p, &k);
    while (degree(p) >= 1) {
        if (degree(p) == 1) {
            out->append({p, times});
            return;
        }
        // whole-fraction roots
        bool found = false;
        if (p.first().isZero()) {
            out->append({Poly{Rat(0), Rat(1)}, times});
            p.removeFirst();
            continue;
        }
        const auto tops = divisors(p.first().num(), 400), bottoms = divisors(p.last().num(), 400);
        for (auto& b : bottoms) {
            for (auto& t : tops) {
                for (int s : {1, -1}) {
                    tick(2);
                    const Rat r(s > 0 ? t : -t, b);
                    if (!at(p, r).isZero()) continue;
                    const Poly f{-Rat(r.num()), Rat(r.den())};
                    out->append({f, times});
                    Poly q;
                    divide(p, f, &q, nullptr);
                    p = q;
                    found = true;
                    break;
                }
                if (found) break;
            }
            if (found) break;
        }
        if (found) {
            p = primitive(p, &k);
            continue;
        }
        Poly f;
        if (degree(p) >= 4 && quadraticFactor(p, &f)) {
            Poly q;
            divide(p, f, &q, nullptr);
            out->append({f, times});
            p = primitive(q, &k);
            continue;
        }
        out->append({p, times});
        return;
    }
}

QVector<PolyFactor> factored(const Poly& in, Rat* constant) {
    QVector<PolyFactor> out;
    Poly p = trim(in);
    if (p.isEmpty()) {
        *constant = Rat(0);
        return out;
    }
    if (degree(p) == 0) {
        *constant = p[0];
        return out;
    }
    // those that are there several times first (Yun)
    Poly a = common(p, derived(p)), b, c, d;
    divide(p, a, &b, nullptr);
    divide(derived(p), a, &c, nullptr);
    d = plus(c, scaled(derived(b), Rat(-1)));
    for (int i = 1; degree(b) > 0 && i < 100; ++i) {
        const Poly f = common(b, d);
        if (degree(f) > 0) takeApart(f, i, &out);
        Poly nb, nc;
        divide(b, f, &nb, nullptr);
        divide(d, f, &nc, nullptr);
        b = nb;
        d = plus(nc, scaled(derived(b), Rat(-1)));
    }
    Poly all{Rat(1)};
    for (auto& f : out)
        for (int i = 0; i < f.times; ++i) all = times(all, f.p);
    *constant = p.last() / all.last();
    std::sort(out.begin(), out.end(), [](const PolyFactor& x, const PolyFactor& y) {
        if (x.p.size() != y.p.size()) return x.p.size() < y.p.size();
        for (qsizetype i = 0; i < x.p.size(); ++i)
            if (x.p[i] != y.p[i]) return y.p[i] < x.p[i];
        return false;
    });
    return out;
}

QVector<Cx> allRoots(const Poly& in) {
    const Poly p = trim(in);
    const int n = degree(p);
    QVector<Cx> z;
    if (n < 1) return z;
    QVector<double> c;
    for (auto& x : p) c << x.toDouble() / p.last().toDouble();
    double radius = 0;
    for (int i = 0; i < n; ++i) radius = std::max(radius, std::pow(std::fabs(c[i]), 1.0 / (n - i)));
    radius = std::max(1e-6, 2 * radius);
    for (int i = 0; i < n; ++i) z << std::polar(radius * .7, 2 * 3.14159265358979 * i / n + .4);
    auto f = [&](Cx x, Cx* d) {
        Cx v = 1, dv = 0;
        for (int i = n - 1; i >= 0; --i) {
            dv = dv * x + v;
            v = v * x + c[i];
        }
        *d = dv;
        return v;
    };
    for (int round = 0; round < 400; ++round) {  // Aberth
        tick(n);
        double moved = 0;
        for (int i = 0; i < n; ++i) {
            Cx d;
            const Cx v = f(z[i], &d);
            if (std::abs(v) == 0) continue;
            const Cx r = v / d;
            Cx s = 0;
            for (int k = 0; k < n; ++k)
                if (k != i) s += 1.0 / (z[i] - z[k]);
            Cx w = r / (1.0 - r * s);
            if (!std::isfinite(w.real()) || !std::isfinite(w.imag())) w = Cx(1e-3, 1e-3);
            z[i] -= w;
            moved = std::max(moved, std::abs(w) / (1 + std::abs(z[i])));
        }
        if (moved < 1e-15) break;
    }
    for (auto& x : z)
        if (std::fabs(x.imag()) < 1e-8 * (1 + std::fabs(x.real()))) x = Cx(x.real(), 0);
    std::sort(z.begin(), z.end(), [](Cx a, Cx b) { return std::fabs(a.real() - b.real()) > 1e-9 ? a.real() < b.real() : a.imag() < b.imag(); });
    return z;
}

QVector<double> realRoots(const Poly& in) {
    QVector<double> out;
    Poly p = trim(in);
    if (degree(p) < 1) return out;
    // each once
    const Poly g = common(p, derived(p));
    if (degree(g) > 0) {
        Poly q;
        divide(p, g, &q, nullptr);
        p = q;
    }
    QVector<double> c;
    for (auto& x : p) c << x.toDouble();
    auto f = [&](double x) {
        double v = 0;
        for (qsizetype i = c.size() - 1; i >= 0; --i) v = v * x + c[i];
        return v;
    };
    for (auto& z : allRoots(p)) {
        if (z.imag() != 0) continue;
        double x = z.real();
        for (int i = 0; i < 4; ++i) {  // sharpen
            double d = 0;
            for (qsizetype k = c.size() - 1; k >= 1; --k) d = d * x + c[k] * double(k);
            if (d == 0) break;
            const double nx = x - f(x) / d;
            if (!std::isfinite(nx) || std::fabs(nx - x) > 1e-5 * (1 + std::fabs(x))) break;
            x = nx;
        }
        out << x;
    }
    std::sort(out.begin(), out.end());
    return out;
}

// ---------------------------------------------------------------- one fraction
// what is to be treated as an unknown: x, but also sin x, e^x, sqrt x
static void kernels(const Ex& e, std::map<Ex, QString, Less>* m) {
    switch (e->k) {
    case K::Num:
    case K::Real: return;
    case K::Add:
    case K::Mul:
        for (auto& x : e->a) kernels(x, m);
        return;
    case K::Pow:
        if (isInt(e->a[1])) return kernels(e->a[0], m);
        if (e->a[1]->k == K::Num) {  // x^(3/2): the unknown is x^(1/2)
            const Ex base = pow(e->a[0], num(Rat(Big(1), e->a[1]->q.den())));
            m->emplace(base, QString());
            return;
        }
        m->emplace(e, QString());
        return;
    default: m->emplace(e, QString());
    }
}

static Ex hide(const Ex& e, const std::map<Ex, QString, Less>& m) {
    auto it = m.find(e);
    if (it != m.end()) return sym(it->second);
    switch (e->k) {
    case K::Add:
    case K::Mul: {
        Exs l;
        for (auto& x : e->a) l << hide(x, m);
        return e->k == K::Add ? add(l) : mul(l);
    }
    case K::Pow:
        if (isInt(e->a[1])) return pow(hide(e->a[0], m), e->a[1]);
        if (e->a[1]->k == K::Num) {
            auto k = m.find(pow(e->a[0], num(Rat(Big(1), e->a[1]->q.den()))));
            if (k != m.end()) return pow(sym(k->second), num(Rat(e->a[1]->q.num())));
        }
        return e;
    default: return e;
    }
}

static Ex show(const Ex& e, const std::map<Ex, QString, Less>& m) {
    QMap<QString, Ex> back;
    for (auto& [k, v] : m) back.insert(v, k);
    return subs(e, back);
}

// top and bottom of a sum, over one line
static void combine(const Ex& e, Ex* top, Ex* bottom) {
    if (e->k != K::Add) {
        Ex t, b;
        fraction(e, &t, &b);
        // sums inside of a product may be fractions themselves
        Exs tops{num(1)}, bottoms{b};
        const Exs fs = t->k == K::Mul ? t->a : Exs{t};
        for (auto& f : fs) {
            if (f->k == K::Add) {
                Ex ft, fb;
                combine(f, &ft, &fb);
                tops << ft;
                bottoms << fb;
            } else if (f->k == K::Pow && f->a[0]->k == K::Add && isInt(f->a[1])) {
                Ex ft, fb;
                combine(f->a[0], &ft, &fb);
                tops << pow(ft, f->a[1]);
                bottoms << pow(fb, f->a[1]);
            } else {
                tops << f;
            }
        }
        Exs under;
        const Exs bs = b->k == K::Mul ? b->a : Exs{b};
        bottoms[0] = num(1);
        for (auto& f : bs) {
            const Ex base = f->k == K::Pow && isInt(f->a[1]) ? f->a[0] : f;
            const Ex n = f->k == K::Pow && isInt(f->a[1]) ? f->a[1] : num(1);
            if (base->k == K::Add) {
                Ex ft, fb;
                combine(base, &ft, &fb);
                bottoms << pow(ft, n);
                tops << pow(fb, n);
            } else {
                bottoms << f;
            }
        }
        *top = mul(tops);
        *bottom = mul(bottoms);
        return;
    }
    Exs tops, bottoms;
    for (auto& x : e->a) {
        Ex t, b;
        combine(x, &t, &b);
        tops << t;
        bottoms << b;
    }
    // the least that all of them go into
    std::map<Ex, qint64, Less> need;
    auto parts = [](const Ex& b, std::map<Ex, qint64, Less>* m, Rat* n) {
        *n = Rat(1);
        const Exs fs = b->k == K::Mul ? b->a : Exs{b};
        for (auto& f : fs) {
            if (f->k == K::Num) *n = *n * f->q;
            else if (f->k == K::Pow && isInt(f->a[1]) && f->a[1]->q.num().fits()) (*m)[f->a[0]] += f->a[1]->q.num().toLong();
            else (*m)[f] += 1;
        }
    };
    Big numbers(1);
    for (auto& b : bottoms) {
        std::map<Ex, qint64, Less> m;
        Rat n;
        parts(b, &m, &n);
        numbers = numbers / Big::gcd(numbers, n.num()) * n.num().abs();
        for (auto& [k, v] : m) need[k] = std::max(need[k], v);
    }
    Exs all{num(Rat(numbers))};
    for (auto& [k, v] : need) all << pow(k, num(v));
    *bottom = mul(all);
    Exs sum;
    for (int i = 0; i < tops.size(); ++i) {
        std::map<Ex, qint64, Less> m;
        Rat n;
        parts(bottoms[i], &m, &n);
        Exs f{num(Rat(numbers) / n), tops[i]};
        for (auto& [k, v] : need)
            if (const qint64 d = v - (m.count(k) ? m[k] : 0)) f << pow(k, num(d));
        sum << mul(f);
    }
    *top = add(sum);
}

Ex together(const Ex& e) {
    if (e->k == K::Rel) return rel(e->name, together(e->a[0]), together(e->a[1]));
    if (e->a.isEmpty() || hasReal(e)) return e;
    std::map<Ex, QString, Less> m;
    kernels(e, &m);
    int n = 0;
    for (auto& [k, v] : m) v = k->k == K::Sym ? k->name : QString("\x01k%1").arg(n++);
    const Ex h = hide(e, m);
    Ex t, b;
    combine(h, &t, &b);
    t = expand(t);
    const Ex eb = expand(b);
    if (isNum(t, 0)) return t;
    if (isNum(eb, 1)) return show(t, m);
    // shorten, if there is one unknown
    const auto s = symbols(add(t, mul(eb, sym("\x01z"))));
    if (s.size() == 2) {
        const QString x = s[0] == "\x01z" ? s[1] : s[0];
        Poly pt, pb;
        if (polynomial(t, x, &pt) && polynomial(eb, x, &pb) && !pb.isEmpty()) {
            const Poly g = common(pt, pb);
            Poly qt = pt, qb = pb;
            if (degree(g) > 0) {
                divide(pt, g, &qt, nullptr);
                divide(pb, g, &qb, nullptr);
            }
            Rat kt, kb;
            qt = primitive(qt, &kt);
            qb = primitive(qb, &kb);
            const Rat k = kt / kb;
            const Ex top = mul(num(Rat(k.num())), fromPoly(qt, sym(x)));
            const Ex bottom = mul(num(Rat(k.den())), fromPoly(qb, sym(x)));
            return show(mul(top, pow(bottom, num(-1))), m);
        }
    } else if (s.size() > 2) {
        // try dividing out, in each of them
        for (auto& x : s) {
            if (x == "\x01z") continue;
            Exs ct, cb;
            if (!polynomial(t, x, &ct) || !polynomial(eb, x, &cb) || cb.size() < 2 || ct.size() < cb.size()) continue;
            Exs rem = ct, quo;
            bool ok = true;
            for (int d = int(ct.size() - cb.size()); d >= 0 && ok; --d) {
                Ex k = mul(rem[d + cb.size() - 1], pow(cb.last(), num(-1)));
                k = expand(k);
                Ex kt, kbot;
                fraction(k, &kt, &kbot);
                if (kbot->k != K::Num && k->k != K::Add) {
                    ok = false;
                    break;
                }
                quo.prepend(k);
                for (int i = 0; i < cb.size(); ++i) rem[i + d] = expand(sub(rem[i + d], mul(k, cb[i])));
            }
            for (auto& r : rem) ok = ok && isNum(r, 0);
            if (!ok) continue;
            Exs l;
            for (int i = 0; i < quo.size(); ++i) l << mul(quo[i], pow(sym(x), num(i)));
            return show(expand(add(l)), m);
        }
    }
    // numbers and single factors that are above and below
    return show(mul(t, pow(b->k == K::Add ? eb : b, num(-1))), m);
}

// ---------------------------------------------------------------- simpler
// sin^2 + cos^2
static Ex trigonometry(const Ex& e) {
    return map(e, [](const Ex& x) {
        if (x->k != K::Add) return x;
        Exs t = x->a;
        for (int i = 0; i < t.size(); ++i) {
            // c * r * sin(u)^2
            const Exs fs = t[i]->k == K::Mul ? t[i]->a : Exs{t[i]};
            for (int f = 0; f < fs.size(); ++f) {
                if (fs[f]->k != K::Pow || !isNum(fs[f]->a[1], 2) || !isFn(fs[f]->a[0], "sin")) continue;
                Exs rest = fs;
                rest.removeAt(f);
                const Ex r = mul(rest), u = fs[f]->a[0]->a[0];
                const Ex partner = mul(r, pow(fn("cos", {u}), num(2)));
                Ex pn, pr;
                split(partner, &pn, &pr);
                for (int k = 0; k < t.size(); ++k) {
                    Ex n, rr;
                    split(t[k], &n, &rr);
                    if (k == i || !same(rr, pr) || n->k != K::Num || pn->k != K::Num) continue;
                    // a sin^2 + b cos^2 = a + (b - a) cos^2
                    const Ex extra = mul(num(n->q - pn->q), pr);
                    t[i] = r;
                    t[k] = extra;
                    return add(t);
                }
            }
        }
        // 1 - sin^2, and the like
        if (t.size() == 2) {
            for (int i = 0; i < 2; ++i) {
                if (!isNum(t[i])) continue;
                Ex n, r;
                split(t[1 - i], &n, &r);
                if (n->k != K::Num || !(n->q == -t[i]->q) || r->k != K::Pow || !isNum(r->a[1], 2)) continue;
                if (isFn(r->a[0], "sin")) return mul(t[i], pow(fn("cos", r->a[0]->a), num(2)));
                if (isFn(r->a[0], "cos")) return mul(t[i], pow(fn("sin", r->a[0]->a), num(2)));
            }
        }
        return x;
    });
}

// sin/cos = tan
static Ex tangents(const Ex& e) {
    return map(e, [](const Ex& x) {
        if (x->k != K::Mul) return x;
        Exs f = x->a;
        for (int i = 0; i < f.size(); ++i) {
            const Ex b = f[i]->k == K::Pow ? f[i]->a[0] : f[i], n = f[i]->k == K::Pow ? f[i]->a[1] : num(1);
            if (!isFn(b, "sin") || !isInt(n) || n->q.sign() < 0) continue;
            for (int k = 0; k < f.size(); ++k)
                if (f[k]->k == K::Pow && isFn(f[k]->a[0], "cos") && same(f[k]->a[0]->a[0], b->a[0]) && same(f[k]->a[1], neg(n))) {
                    f[i] = pow(fn("tan", b->a), n);
                    f[k] = num(1);
                    return mul(f);
                }
        }
        return x;
    });
}

// ln a + ln b, 2 ln a
static Ex logarithms(const Ex& e) {
    return map(e, [](const Ex& x) {
        if (x->k != K::Add) return x;
        Exs rest, inside;
        int n = 0;
        for (auto& t : x->a) {
            Ex c, r;
            split(t, &c, &r);
            if (isFn(r, "ln") && isInt(c) && c->q.num().fits() && qAbs(c->q.num().toLong()) < 20) {
                inside << pow(r->a[0], c);
                ++n;
            } else {
                rest << t;
            }
        }
        if (n < 2) return x;
        rest << fn("ln", {together(mul(inside))});
        return add(rest);
    });
}

// sin 2x = 2 sin x cos x, backwards
Ex doubleAngles(const Ex& e) {
    return map(e, [](const Ex& x) {
        if (x->k != K::Mul) return x;
        Exs f = x->a;
        for (int i = 0; i < f.size(); ++i)
            for (int k = 0; k < f.size(); ++k)
                if (isFn(f[i], "sin") && isFn(f[k], "cos") && same(f[i]->a[0], f[k]->a[0])) {
                    f[i] = mul(num(Rat(1, 2)), fn("sin", {mul(num(2), f[i]->a[0])}));
                    f[k] = num(1);
                    return mul(f);
                }
        return x;
    });
}

static int weight(const Ex& e) {  // how hard it is to read
    switch (e->k) {
    case K::Num: return 1 + (e->q.isInt() ? 0 : 2) + (e->q.sign() < 0 ? 1 : 0) + e->q.num().bits() / 20;
    case K::Pow: {
        const int w = weight(e->a[0]) + weight(e->a[1]) + 1;
        return e->a[1]->k == K::Num && e->a[1]->q.sign() < 0 ? w + 1 : w;
    }
    default: {
        int w = 1;
        for (auto& x : e->a) w += weight(x);
        return e->k == K::Add ? w + int(e->a.size()) - 1 : w;
    }
    }
}

// always positive, always negative, or neither
static int sure(const Ex& e) {
    switch (e->k) {
    case K::Num: return e->q.sign();
    case K::Real: return e->d > 0 ? 1 : e->d < 0 ? -1 : 0;
    case K::Const: return e->name == "pi" || e->name == "e" ? 1 : 0;
    case K::Pow:
        if (isConst(e->a[0], "e") && !has(e->a[1], [](const Ex& x) { return isConst(x, "i"); })) return 1;
        if (isInt(e->a[1]) && e->a[1]->q.num().isEven()) return sure(e->a[0]) ? 1 : 0;
        return sure(e->a[0]) > 0 ? 1 : 0;
    case K::Mul: {
        int s = 1;
        for (auto& x : e->a) s *= sure(x);
        return s;
    }
    case K::Fn: return e->name == "cosh" ? 1 : 0;
    case K::Add: {
        bool all = true;
        for (auto& x : e->a) {
            const bool square = x->k == K::Pow && isInt(x->a[1]) && x->a[1]->q.num().isEven() && !has(x, [](const Ex& y) { return isConst(y, "i"); });
            all = all && (sure(x) > 0 || square || (x->k == K::Mul && x->a.size() == 2 && x->a[0]->k == K::Num && x->a[0]->q.sign() > 0 && x->a[1]->k == K::Pow && isInt(x->a[1]->a[1]) && x->a[1]->a[1]->q.num().isEven()));
        }
        if (all) {
            for (auto& x : e->a)
                if (sure(x) > 0) return 1;
        }
        const auto s = symbols(e);
        Poly p;
        if (s.size() == 1 && polynomial(e, s[0], &p, 12) && degree(p) % 2 == 0 && realRoots(p).isEmpty()) return p.last().sign();
        return 0;
    }
    default: return 0;
    }
}

Ex withoutBars(const Ex& e) {
    return map(e, [](const Ex& x) {
        if (!isFn(x, "abs")) return x;
        const int s = sure(x->a[0]);
        return s > 0 ? x->a[0] : s < 0 ? neg(x->a[0]) : x;
    });
}

Ex simplify(const Ex& given, bool logs) {
    if (given->k == K::Rel) return rel(given->name, simplify(given->a[0], logs), simplify(given->a[1], logs));
    if (given->k == K::List) {
        Exs l;
        for (auto& x : given->a) l << simplify(x, logs);
        return list(l);
    }
    if (given->a.isEmpty()) return given;
    const Ex in = has(given, [](const Ex& x) { return isFn(x, "abs"); }) ? withoutBars(given) : given;
    if (in->a.isEmpty()) return in;
    Ex best = in;
    auto offer = [&](const Ex& e) {
        if (weight(e) < weight(best)) best = e;
    };
    auto attempt = [&](const std::function<Ex()>& f) {
        try {
            const Ex e = f();
            offer(e);
            return e;
        } catch (const Error&) {
            return best;
        }
    };
    const Ex x = attempt([&] { return expand(in); });
    attempt([&] { return together(in); });
    const Ex t = attempt([&] { return trigonometry(in); });
    attempt([&] { return together(t); });
    attempt([&] { return trigonometry(x); });
    attempt([&] { return together(trigonometry(x)); });
    attempt([&] { return tangents(best); });
    if (logs) attempt([&] { return logarithms(best); });
    attempt([&] { return doubleAngles(best); });
    if (size(in) < 120 && !symbols(best).isEmpty()) attempt([&] { return factor(best); });
    // the parts of it
    if (!best->a.isEmpty() && size(best) < 200) {
        Exs a;
        bool changed = false;
        for (auto& y : best->a) {
            const Ex s = y->a.isEmpty() || size(y) < 4 ? y : simplify(y, logs);
            changed = changed || s != y;
            a << s;
        }
        if (changed) attempt([&] {
                switch (best->k) {
                case K::Add: return add(a);
                case K::Mul: return mul(a);
                case K::Pow: return pow(a[0], a[1]);
                case K::Fn: return fn(best->name, a);
                default: return best;
                }
            });
    }
    return best;
}

// ---------------------------------------------------------------- factoring
Ex factor(const Ex& in) {
    if (in->k == K::Rel) return rel(in->name, factor(in->a[0]), factor(in->a[1]));
    if (isInt(in) || in->a.isEmpty() || hasReal(in)) return in;
    Ex whole = together(in);
    Ex top, bottom;
    fraction(whole, &top, &bottom);
    auto one = [](const Ex& e) -> Ex {
        if (e->k != K::Add) {
            if (e->k == K::Mul) {
                Exs l;
                for (auto& x : e->a) l << (x->k == K::Add ? factor(x) : x);
                return mul(l);
            }
            return e;
        }
        std::map<Ex, QString, Less> m;
        kernels(e, &m);
        int n = 0;
        for (auto& [k, v] : m) v = k->k == K::Sym ? k->name : QString("\x01k%1").arg(n++);
        const Ex h = expand(hide(e, m));
        const auto s = symbols(h);
        if (s.size() == 1) {
            Poly p;
            if (!polynomial(h, s[0], &p)) return e;
            Rat c;
            const auto f = factored(p, &c);
            Exs l{num(c)};
            for (auto& x : f) l << pow(fromPoly(x.p, sym(s[0])), num(x.times));
            return show(mul(l), m);
        }
        // several unknowns: what all terms share
        Exs terms = termsOf(h);
        Big g(0), d(1);
        std::map<Ex, Rat, Less> shared;
        bool first = true;
        for (auto& t : terms) {
            std::map<Ex, Rat, Less> here;
            Rat c(1);
            const Exs fs = t->k == K::Mul ? t->a : Exs{t};
            for (auto& f : fs) {
                if (f->k == K::Num) c = c * f->q;
                else if (f->k == K::Pow && f->a[1]->k == K::Num) here[f->a[0]] = f->a[1]->q;
                else here[f] = Rat(1);
            }
            g = Big::gcd(g, c.num());
            d = d / Big::gcd(d, c.den()) * c.den();
            if (first) shared = here;
            else
                for (auto it = shared.begin(); it != shared.end();) {
                    auto f = here.find(it->first);
                    if (f == here.end()) it = shared.erase(it);
                    else {
                        if (f->second < it->second) it->second = f->second;
                        ++it;
                    }
                }
            first = false;
        }
        Exs out{num(Rat(g.isZero() ? Big(1) : g, d))};
        for (auto& [k, v] : shared) out << pow(k, num(v));
        const Ex part = mul(out);
        Ex rest = expand(mul(h, pow(part, num(-1))));
        // what all powers of one letter share
        if (rest->k == K::Add) {
            for (auto& x : symbols(rest)) {
                Exs c;
                if (!polynomial(rest, x, &c)) continue;
                QString w;
                bool ok = true;
                for (auto& k : c)
                    for (auto& y : symbols(k)) {
                        if (w.isEmpty()) w = y;
                        ok = ok && w == y;
                    }
                if (!ok || w.isEmpty()) continue;
                QVector<Poly> ps;
                Poly g;
                for (auto& k : c) {
                    Poly p;
                    ok = ok && polynomial(k, w, &p);
                    ps << p;
                    g = common(g, p);
                }
                if (!ok || degree(g) < 1) continue;
                Rat k;
                g = primitive(g, &k);
                Exs left;
                for (int i = 0; i < ps.size(); ++i) {
                    Poly q;
                    divide(ps[i], g, &q, nullptr);
                    left << mul(fromPoly(q, sym(w)), pow(sym(x), num(i)));
                }
                return show(mul({part, factor(fromPoly(g, sym(w))), factor(expand(add(left)))}), m);
            }
        }
        // a^2 - b^2, and squares of sums
        if (rest->k == K::Add) {
            for (auto& x : symbols(rest)) {
                Exs c;
                if (!polynomial(rest, x, &c) || c.size() != 3) continue;
                // c2 x^2 + c1 x + c0: is the discriminant a square?
                const Ex disc = expand(sub(mul(c[1], c[1]), mul({num(4), c[2], c[0]})));
                Ex root = nullptr;
                if (isNum(disc, 0)) root = num(0);
                else if (disc->k == K::Num && disc->q.sign() > 0) {
                    const Ex r = sqrt(disc);
                    if (r->k == K::Num) root = r;
                } else if (disc->k == K::Mul || disc->k == K::Pow || disc->k == K::Sym) {
                    const Exs fs = disc->k == K::Mul ? disc->a : Exs{disc};
                    Exs half;
                    bool ok = true;
                    for (auto& f : fs) {
                        if (f->k == K::Num) {
                            const Ex r = f->q.sign() > 0 ? sqrt(f) : f;
                            ok = ok && f->q.sign() > 0 && r->k == K::Num;
                            half << r;
                        } else if (f->k == K::Pow && isInt(f->a[1]) && f->a[1]->q.num().isEven()) half << pow(f->a[0], num(f->a[1]->q / Rat(2)));
                        else ok = false;
                    }
                    if (ok) root = mul(half);
                } else if (disc->k == K::Add) {
                    const Ex fd = factor(disc);
                    if (fd->k == K::Pow && isInt(fd->a[1]) && fd->a[1]->q.num().isEven()) root = pow(fd->a[0], num(fd->a[1]->q / Rat(2)));
                }
                if (!root) continue;
                // (2 c2 x + c1 - r)(2 c2 x + c1 + r) / (4 c2)
                const Ex two = mul({num(2), c[2], sym(x)});
                Ex f1 = add({two, c[1], neg(root)}), f2 = add({two, c[1], root});
                auto tidy = [](const Ex& f, Ex* k) {  // take out the numbers and what all share
                    *k = num(1);
                    if (f->k != K::Add) return f;
                    Big gg(0);
                    for (auto& t : f->a) {
                        Ex cn, cr;
                        split(t, &cn, &cr);
                        if (cn->k != K::Num || !cn->q.isInt()) return f;
                        gg = Big::gcd(gg, cn->q.num());
                    }
                    if (gg.isZero() || gg.isOne()) return f;
                    *k = num(Rat(gg));
                    return expand(mul(f, num(Rat(Big(1), gg))));
                };
                Ex k1, k2;
                f1 = tidy(f1, &k1);
                f2 = tidy(f2, &k2);
                const Ex k = mul({k1, k2, pow(mul(num(4), c[2]), num(-1))});
                if (!zero(sub(mul({k, f1, f2}), rest))) continue;
                if (k->k != K::Num) continue;
                return show(mul({part, k, same(f1, f2) ? pow(factor(f1), num(2)) : mul(factor(f1), factor(f2))}), m);
            }
        }
        // all terms of one degree: as with one letter less
        if (rest->k == K::Add && symbols(rest).size() == 2) {
            const auto xs = symbols(rest);
            int deg = -1;
            bool ok = true;
            for (auto& t : rest->a) {
                int d = 0;
                const Exs fs = t->k == K::Mul ? t->a : Exs{t};
                for (auto& f : fs) {
                    if (f->k == K::Sym) ++d;
                    else if (f->k == K::Pow && f->a[0]->k == K::Sym && isInt(f->a[1]) && f->a[1]->q.num().fits()) d += int(f->a[1]->q.num().toLong());
                    else if (f->k != K::Num) ok = false;
                }
                if (deg < 0) deg = d;
                ok = ok && d == deg;
            }
            Poly p;
            if (ok && deg > 1 && polynomial(subs(rest, sym(xs[1]), num(1)), xs[0], &p) && degree(p) == deg) {
                Rat c;
                const auto f = factored(p, &c);
                if (f.size() > 1 || (f.size() == 1 && f[0].times > 1)) {
                    Exs l{part, num(c)};
                    for (auto& g : f) {
                        Exs ts;
                        for (int i = 0; i < g.p.size(); ++i) ts << mul({num(g.p[i]), pow(sym(xs[0]), num(i)), pow(sym(xs[1]), num(degree(g.p) - i))});
                        l << pow(add(ts), num(g.times));
                    }
                    return show(mul(l), m);
                }
            }
        }
        if (isNum(part, 1)) return e;
        if (symbols(rest).size() < symbols(h).size()) return show(mul(part, factor(rest)), m);
        return show(mul(part, rest), m);
    };
    const Ex t = one(top), b = one(bottom);
    return mul(t, pow(b, num(-1)));
}
}  // namespace cas
