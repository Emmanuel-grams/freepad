#include "solve.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

#include "algebra.h"

namespace cas {
static Ex rat(qint64 a, qint64 b = 1) { return num(Rat(a, b)); }

static void addOnce(Exs* l, const Ex& e) {
    for (auto& x : *l)
        if (same(x, e)) return;
    *l << e;
}

static bool isReal(const Ex& e) { return !has(e, [](const Ex& y) { return isConst(y, "i"); }); }

// does it hold there?
static bool holds(const Ex& f, const QString& x, const Ex& v) {
    if (!symbols(v).isEmpty() || symbols(f).size() > 1) return true;
    const Cx z = value(v);
    if (!std::isfinite(z.real()) || !std::isfinite(z.imag())) return false;
    const Cx w = value(f, {{x, z}});
    if (std::isnan(w.real()) || std::isnan(w.imag()) || std::isinf(w.real())) {
        try {
            return isNum(simplify(subs(f, sym(x), v)), 0);
        } catch (const Error&) {
            return false;
        }
    }
    // how large its parts are
    double scale = 1;
    const Exs ts = f->k == K::Add ? f->a : Exs{f};
    for (auto& t : ts) scale = std::max(scale, std::abs(value(t, {{x, z}})));
    return std::abs(w) < 1e-7 * scale;
}

namespace {
struct Solver {
    QString x;
    Steps* st;
    int depth = 0;
    bool numeric = false;
    Ex period = {};
    QVector<QPair<Ex, int>> several = {};

    Ex X() const { return sym(x); }
    void say(const char* t, const Ex& m = nullptr) const {
        if (st) st->say(t, m);
    }
    Ex equals(const Ex& l, const Ex& r) const { return rel("=", l, r); }

    static int timesIn(const Ex& e, const QString& x) {
        if (isSym(e, x)) return 1;
        int n = 0;
        for (auto& y : e->a) n += timesIn(y, x);
        return n;
    }

    // f(x) = 0 for a polynomial
    Exs poly(const Exs& c, bool top) {
        Exs out;
        const int n = int(c.size()) - 1;
        if (n == 1) {
            const Ex r = simplify(neg(div(c[0], c[1])));
            if (top) {
                if (!isNum(c[0], 0)) say("Everything without the unknown goes to the other side", equals(mul(c[1], X()), neg(c[0])));
                if (!isNum(c[1], 1)) say("Divided by what stands in front of it", equals(X(), r));
            }
            return {r};
        }
        // only one power: x^n = k
        bool pure = true;
        for (int i = 1; i < n; ++i) pure = pure && isNum(c[i], 0);
        if (n == 2 && pure && !isNum(c[0], 0)) {
            const Ex k = simplify(neg(div(c[0], c[2])));
            const Ex r = sqrt(k);
            if (top) {
                say("Solved for the square", equals(pow(X(), num(2)), k));
                say("The square root, with both signs", equals(X(), fn("±", {r})));
            }
            return {r, neg(r)};
        }
        if (n == 2) {
            const Ex &a = c[2], &b = c[1], &k = c[0];
            if (isNum(k, 0)) {
                const Ex r = simplify(neg(div(b, a)));
                if (top) say("x can be taken out: a product is zero when one of its factors is", equals(mul(X(), add(mul(a, X()), b)), num(0)));
                return {num(0), r};
            }
            const Ex D = expand(sub(mul(b, b), mul({num(4), a, k})));
            // whole fractions: taken apart
            const Ex rD = sqrt(D);
            if (top && D->k == K::Num && rD->k == K::Num && a->k == K::Num) {
                if (isNum(D, 0)) {
                    const Ex r = simplify(neg(div(b, mul(num(2), a))));
                    say("It is the square of a sum", equals(mul(a, pow(sub(X(), r), num(2))), num(0)));
                    several.append({r, 2});
                    return {r};
                }
                Poly p{k->q, b->q, a->q};
                Rat con;
                const auto f = factored(p, &con);
                Exs l{num(con)};
                for (auto& g : f) l << pow(fromPoly(g.p, X()), num(g.times));
                say("Factored", equals(mul(l), num(0)));
                say("A product is zero when one of its factors is");
            } else if (top) {
                say("The quadratic formula: x = (−b ± √(b² − 4ac)) / 2a");
                say("with a, b and c", list({a, b, k}));
                say("What is under the root", equals(sym("D"), D));
            }
            if (isNum(D, 0)) {
                const Ex r = simplify(neg(div(b, mul(num(2), a))));
                several.append({r, 2});
                return {r};
            }
            const Ex below = pow(mul(num(2), a), num(-1));
            return {simplify(mul(below, add(neg(b), rD))), simplify(mul(below, sub(neg(b), rD)))};
        }
        Poly p;
        for (auto& k : c) {
            if (k->k != K::Num) {
                p.clear();
                break;
            }
            p << k->q;
        }
        if (p.isEmpty()) {
            // powers of x^m
            int m = 0;
            for (int i = 1; i <= n; ++i)
                if (!isNum(c[i], 0)) m = int(std::gcd(m, i));
            if (m == n) {
                const Ex k = simplify(neg(div(c[0], c[n])));
                const Ex r = pow(k, rat(1, n));
                return n % 2 ? Exs{r} : Exs{r, neg(r)};
            }
            if (m > 1) {
                Exs cc;
                for (int i = 0; i <= n; i += m) cc << c[i];
                Exs res;
                for (auto& y : poly(cc, false)) {
                    const Ex r = pow(y, rat(1, m));
                    res << r;
                    if (m % 2 == 0) res << neg(r);
                }
                return res;
            }
            return {};
        }
        Rat con;
        const auto f = factored(p, &con);
        if (top && (f.size() > 1 || (f.size() == 1 && f[0].times > 1))) {
            Exs l{num(con)};
            for (auto& g : f) l << pow(fromPoly(g.p, X()), num(g.times));
            say("Factored", equals(mul(l), num(0)));
            say("A product is zero when one of its factors is");
        }
        for (auto& g : f) {
            const int d = degree(g.p);
            Exs cc;
            for (auto& k : g.p) cc << num(k);
            Exs here;
            if (d <= 2) {
                here = poly(cc, false);
            } else {
                int m = 0;
                for (int i = 1; i <= d; ++i)
                    if (!g.p[i].isZero()) m = int(std::gcd(m, i));
                if (m == d) {  // x^d = k
                    const Ex k = num(-g.p[0] / g.p[d]);
                    if (d % 2 || k->q.sign() > 0) {
                        const Ex r = pow(k, rat(1, d));
                        here << r;
                        if (d % 2 == 0) here << neg(r);
                        if (top) say("The root", equals(X(), r));
                    }
                } else if (m > 1 && d / m <= 2) {  // a quadratic in x^m
                    Exs q;
                    for (int i = 0; i <= d; i += m) q << num(g.p[i]);
                    if (top) say("A quadratic equation for a power of the unknown", pow(X(), num(m)));
                    for (auto& y : poly(q, false)) {
                        const double v = realValue(y);
                        if (std::isnan(v)) continue;  // not real
                        if (v < 0 && m % 2 == 0) continue;
                        const Ex r = v < 0 ? neg(pow(neg(y), rat(1, m))) : pow(y, rat(1, m));
                        here << r;
                        if (m % 2 == 0) here << neg(r);
                    }
                } else {
                    numeric = true;
                    for (double r : realRoots(g.p)) here << real(r);
                }
            }
            for (auto& r : here) {
                addOnce(&out, r);
                if (g.times > 1) several.append({r, g.times});
            }
        }
        return out;
    }

    // l = r, where x stands only once in l: what is around it is undone, from the outside
    Exs isolate(Ex l, Ex r, bool top) {
        if (isSym(l, x)) return {r};
        if (depth > 24) return {};
        ++depth;
        struct Down {
            int& d;
            ~Down() { --d; }
        } down{depth};
        auto on = [&](const Ex& nl, const Ex& nr, const char* why) {
            const Ex s = simplify(nr);
            if (top) say(why, equals(nl, s));
            return isolate(nl, s, top);
        };
        switch (l->k) {
        case K::Add: {
            Exs with, without;
            for (auto& t : l->a) (has(t, x) ? with : without) << t;
            return on(add(with), sub(r, add(without)), "Everything without the unknown goes to the other side");
        }
        case K::Mul: {
            Exs with, without;
            for (auto& t : l->a) (has(t, x) ? with : without) << t;
            if (without.isEmpty() || with.size() > 1) return {};
            return on(mul(with), div(r, mul(without)), "Divided by what stands in front of it");
        }
        case K::Pow: {
            const Ex &b = l->a[0], &n = l->a[1];
            if (!has(n, x)) {
                if (n->k == K::Num && n->q.sign() < 0 && zero(r)) return {};  // a fraction of a number isn't zero
                if (n->k == K::Num && isNum(n, -1)) return on(b, pow(r, num(-1)), "The reciprocal of both sides");
                const bool even = n->k == K::Num && n->q.num().isEven();
                const bool evenRoot = n->k == K::Num && n->q.den().isEven();
                if (n->k == K::Num && evenRoot && symbols(r).isEmpty()) {
                    const double v = realValue(r);
                    if (std::isfinite(v) && v < 0) return {};  // a root isn't negative
                }
                const Ex root = pow(r, pow(n, num(-1)));
                if (!even) {
                    if (n->k == K::Num && n->q.isInt() && symbols(r).isEmpty() && realValue(r) < 0) return on(b, neg(pow(neg(r), pow(n, num(-1)))), "The root of both sides");
                    return on(b, root, evenRoot || (n->k == K::Num && !n->q.isInt()) ? "Both sides to the power that undoes the root" : "The root of both sides");
                }
                Exs out = on(b, root, "The root of both sides, with both signs");
                if (!isNum(root, 0)) {
                    const bool was = st && st->muted;
                    if (st) st->muted = true;
                    for (auto& y : isolate(b, neg(root), false)) addOnce(&out, y);
                    if (st) st->muted = was;
                }
                return out;
            }
            if (!has(b, x)) {
                if (symbols(r).isEmpty()) {
                    const double v = realValue(r);
                    if (std::isfinite(v) && v <= 0 && b->k != K::Sym) return {};
                }
                const Ex e = isConst(b, "e") ? ln(r) : simplify(div(ln(r), ln(b)));
                return on(n, e, "The logarithm of both sides");
            }
            return {};
        }
        case K::Fn: {
            if (l->a.size() != 1) return {};
            const Ex u = l->a[0];
            const QString& n = l->name;
            const double v = symbols(r).isEmpty() ? realValue(r) : std::nan("");
            if (n == "ln") return on(u, exp(r), "e to the power of both sides");
            if (n == "asin") return on(u, fn("sin", {r}), "The sine of both sides");
            if (n == "acos") return on(u, fn("cos", {r}), "The cosine of both sides");
            if (n == "atan") return on(u, fn("tan", {r}), "The tangent of both sides");
            if (n == "sinh") return on(u, fn("asinh", {r}), "The inverse function of both sides");
            if (n == "tanh") return on(u, fn("atanh", {r}), "The inverse function of both sides");
            if (n == "abs") {
                if (std::isfinite(v) && v < 0) return {};
                Exs out = on(u, r, "What is between the bars may be positive or negative");
                if (!isNum(r, 0))
                    for (auto& y : isolate(u, neg(r), false)) addOnce(&out, y);
                return out;
            }
            if (n == "sin" || n == "cos" || n == "tan") {
                if (n != "tan" && std::isfinite(v) && std::fabs(v) > 1 + 1e-12) return {};
                const Ex pi = konst("pi");
                Exs starts;
                if (n == "sin") {
                    const Ex a = fn("asin", {r});
                    starts = {a, sub(pi, a)};
                } else if (n == "cos") {
                    const Ex a = fn("acos", {r});
                    starts = {a, neg(a)};
                } else {
                    starts = {fn("atan", {r})};
                }
                // the same again after a whole turn
                Exs lin;
                if (polynomial(u, x, &lin, 1) && lin.size() == 2) {
                    const Ex p = simplify(div(mul(num(n == "tan" ? 1 : 2), pi), lin[1]));
                    period = p;
                }
                if (top) say("The inverse function of both sides; the same again after each turn", equals(u, starts[0]));
                Exs out;
                for (auto& s : starts)
                    for (auto& y : isolate(u, s, false)) addOnce(&out, simplify(y));
                return out;
            }
            return {};
        }
        default: return {};
        }
    }

    // f is a polynomial in something: e^x, sin x, sqrt x
    Exs hidden(const Ex& f, bool top) {
        Exs ks;
        std::function<void(const Ex&)> look = [&](const Ex& e) {
            if (!has(e, x)) return;
            if (e->k == K::Fn || (e->k == K::Pow && (!isInt(e->a[1]) || e->a[0]->k == K::Fn || has(e->a[1], x)))) {
                const Ex k = e->k == K::Pow && isInt(e->a[1]) ? e->a[0] : e;
                addOnce(&ks, k);
                if (k->k == K::Pow && has(k->a[1], x)) {  // e^2x = (e^x)^2
                    Ex c, r;
                    split(k->a[1], &c, &r);
                    if (c->k == K::Num && !isNum(c, 1)) addOnce(&ks, pow(k->a[0], r));
                    if (k->a[0]->k == K::Num)  // 4^x = (2^x)^2
                        for (qint64 p : {2, 3, 5, 10}) {
                            const Ex q = simplify(div(ln(k->a[0]), ln(num(p))));
                            if (isInt(q) && !isNum(q, 1)) addOnce(&ks, pow(num(p), k->a[1]));
                        }
                }
                if (k->k == K::Pow && k->a[1]->k == K::Num) addOnce(&ks, pow(k->a[0], num(Rat(Big(1), k->a[1]->q.den()))));
                return;
            }
            for (auto& y : e->a) look(y);
        };
        const Ex g = expand(f);
        look(g);
        look(f);
        const QString u = QString("\x01v%1").arg(depth);
        const Ex U = sym(u);
        for (auto& k : ks) {
            for (const Ex& whole : {g, f}) {
                Ex w = map(whole, [&](const Ex& y) -> Ex {
                    if (same(y, k)) return U;
                    if (y->k == K::Pow && k->k == K::Pow && has(k->a[1], x) && has(y->a[1], x)) {
                        if (same(y->a[0], k->a[0])) {
                            const Ex q = simplify(div(y->a[1], k->a[1]));
                            if (isInt(q)) return pow(U, q);
                        } else if (y->a[0]->k == K::Num && k->a[0]->k == K::Num && same(y->a[1], k->a[1])) {
                            const Ex q = simplify(div(ln(y->a[0]), ln(k->a[0])));
                            if (isInt(q)) return pow(U, q);
                        }
                    }
                    if (y->k == K::Pow && k->k == K::Pow && k->a[1]->k == K::Num && y->a[1]->k == K::Num && same(y->a[0], k->a[0])) {
                        const Rat q = y->a[1]->q / k->a[1]->q;
                        if (q.isInt()) return pow(U, num(q));
                    }
                    if (isFn(k, "sin") && y->k == K::Pow && isFn(y->a[0], "cos") && same(y->a[0]->a[0], k->a[0]) && isInt(y->a[1]) && y->a[1]->q.num().isEven()) return pow(sub(num(1), pow(U, num(2))), num(y->a[1]->q / Rat(2)));
                    if (isFn(k, "cos") && y->k == K::Pow && isFn(y->a[0], "sin") && same(y->a[0]->a[0], k->a[0]) && isInt(y->a[1]) && y->a[1]->q.num().isEven()) return pow(sub(num(1), pow(U, num(2))), num(y->a[1]->q / Rat(2)));
                    return y;
                });
                if (has(w, x) && k->k == K::Pow && k->a[1]->k == K::Num && k->a[1]->q == Rat(1, 2)) {
                    // sqrt(a x + b) = u, so x = (u^2 - b)/a
                    Exs lin;
                    if (polynomial(k->a[0], x, &lin, 1) && lin.size() == 2) w = subs(w, X(), div(sub(pow(U, num(2)), lin[0]), lin[1]));
                }
                if (has(w, x) || !has(w, u)) continue;
                Solver in{u, nullptr, depth + 1};
                const Exs vs = in.zeros(w, false);
                if (vs.isEmpty() && !in.numeric) {
                    Exs c;
                    if (!polynomial(together(w), u, &c)) continue;
                }
                numeric = numeric || in.numeric;
                if (top) {
                    say("A new unknown makes it simpler", equals(sym("u"), k));
                    say("Solved for it", vs.isEmpty() ? nullptr : list(vs));
                }
                Exs out;
                for (auto& v : vs) {
                    if (!isReal(v)) continue;
                    Solver back{x, nullptr, depth + 1};
                    Exs r = timesIn(k, x) == 1 ? back.isolate(k, v, false) : back.zeros(sub(k, v), false);
                    if (back.period) period = back.period;
                    numeric = numeric || back.numeric;
                    for (auto& y : r) addOnce(&out, y);
                }
                return out;
            }
        }
        return {};
    }

    // sin 2u = 2 sin u cos u, and the like, if u itself is there as well
    Ex angles(const Ex& f) const {
        Exs us;
        std::function<void(const Ex&)> look = [&](const Ex& e) {
            if ((isFn(e, "sin") || isFn(e, "cos") || isFn(e, "tan")) && has(e, x)) addOnce(&us, e->a[0]);
            for (auto& y : e->a) look(y);
        };
        look(f);
        if (us.size() < 2) {
            // tan with sin or cos of the same: all as sin and cos
            if (us.size() == 1 && has(f, [](const Ex& e) { return isFn(e, "tan"); }) && has(f, [](const Ex& e) { return isFn(e, "sin") || isFn(e, "cos"); })) {
                const Ex g = map(f, [&](const Ex& e) { return isFn(e, "tan") ? div(fn("sin", e->a), fn("cos", e->a)) : e; });
                Ex t, b;
                fraction(together(g), &t, &b);
                return same(t, f) ? nullptr : t;
            }
            return nullptr;
        }
        Ex u = us[0];
        for (auto& w : us)
            if (std::fabs(realValue(subs(w, X(), num(1)))) < std::fabs(realValue(subs(u, X(), num(1))))) u = w;
        bool changed = false;
        const bool sines = has(f, [&](const Ex& e) { return isFn(e, "sin") && same(e->a[0], u); });
        const Ex S = fn("sin", {u}), C = fn("cos", {u});
        Ex g = map(f, [&](const Ex& e) -> Ex {
            if (!isFn(e, "sin") && !isFn(e, "cos")) return e;
            const Ex k = simplify(div(e->a[0], u));
            if (isNum(k, 2)) {
                changed = true;
                if (e->name == "sin") return mul({num(2), S, C});
                return sines ? sub(num(1), mul(num(2), pow(S, num(2)))) : sub(mul(num(2), pow(C, num(2))), num(1));
            }
            if (isNum(k, 3)) {
                changed = true;
                if (e->name == "sin") return sub(mul(num(3), S), mul(num(4), pow(S, num(3))));
                return sub(mul(num(4), pow(C, num(3))), mul(num(3), C));
            }
            return e;
        });
        if (!changed) return nullptr;
        g = expand(g);
        const Ex t = factor(g);
        return t->k == K::Mul ? t : g;
    }

    // a sin u + b cos u + c
    bool wave(const Ex& f, bool top, Exs* out) {
        Exs us;
        std::function<void(const Ex&)> look = [&](const Ex& e) {
            if ((isFn(e, "sin") || isFn(e, "cos")) && has(e, x)) addOnce(&us, e->a[0]);
            for (auto& y : e->a) look(y);
        };
        look(f);
        if (us.size() != 1) return false;
        const Ex u = us[0], S = sym("\x01s"), C = sym("\x01c");
        const Ex g = expand(map(f, [&](const Ex& e) { return isFn(e, "sin") && same(e->a[0], u) ? S : isFn(e, "cos") && same(e->a[0], u) ? C : e; }));
        Exs a, b, lin;
        if (has(g, x) || !polynomial(g, S->name, &a, 1) || a.size() != 2 || has(a[1], C->name)) return false;
        if (!polynomial(a[0], C->name, &b, 1) || b.size() != 2) return false;
        if (!polynomial(u, x, &lin, 1) || lin.size() != 2) return false;
        const Ex A = a[1], B = b[1], K0 = b[0];
        const double av = realValue(A), bv = realValue(B), kv = realValue(K0);
        if (!std::isfinite(av) || !std::isfinite(bv) || !std::isfinite(kv)) return false;
        const Ex R = sqrt(expand(add(mul(A, A), mul(B, B))));
        Ex phi = fn("atan", {simplify(div(B, A))});
        if (av < 0) phi = add(phi, konst("pi"));
        if (top) say("Written as one wave: R·sin(u + φ)", equals(mul(R, fn("sin", {add(u, phi)})), neg(K0)));
        const double r = -kv / std::hypot(av, bv);
        period = simplify(div(mul(num(2), konst("pi")), lin[1]));
        if (std::fabs(r) > 1 + 1e-12) {
            period = nullptr;
            return true;
        }
        const Ex base = fn("asin", {simplify(div(neg(K0), R))});
        for (const Ex& s : {base, sub(konst("pi"), base)}) addOnce(out, simplify(div(sub(sub(s, phi), lin[0]), lin[1])));
        return true;
    }

    Exs byTrying(const Ex& f) {
        numeric = true;
        Exs out;
        if (symbols(f).size() != 1) return out;
        // near zero first; farther away only if there is nothing
        for (double reach : {12.0, 100.0, 10000.0}) {
            tryWithin(f, reach, &out);
            if (!out.isEmpty()) break;
        }
        return out;
    }

    void tryWithin(const Ex& f, double reach, Exs* outp) {
        Exs& out = *outp;
        auto v = [&](double t) { return realValue(f, {{x, t}}); };
        QVector<double> at;
        const int n = reach < 50 ? 1200 : 4000;
        for (int i = -n; i <= n; ++i) at << reach * (reach > 1000 ? std::pow(std::fabs(double(i) / n), 3) * (i < 0 ? -1 : 1) : double(i) / n);
        double last = std::nan(""), lx = 0;
        for (double t : at) {
            tick(3);
            const double w = v(t);
            if (std::isfinite(w) && w == 0) addRoot(&out, t);
            else if (std::isfinite(w) && std::isfinite(last) && (w > 0) != (last > 0) && last != 0) {
                double a = lx, b = t, fa = last;
                for (int i = 0; i < 80; ++i) {
                    const double m = (a + b) / 2, fm = v(m);
                    if (!std::isfinite(fm)) break;
                    if ((fm > 0) == (fa > 0)) {
                        a = m;
                        fa = fm;
                    } else {
                        b = m;
                    }
                }
                const double r = (a + b) / 2;
                if (std::fabs(v(r)) < 1e-6 * (1 + std::fabs(last) + std::fabs(w))) addRoot(&out, r);
            } else if (std::isfinite(w) && std::isfinite(last) && std::fabs(w) < .1) {
                // touching without crossing
                double r = t;
                for (int i = 0; i < 40; ++i) {
                    const double h = 1e-6 * (1 + std::fabs(r)), d = (v(r + h) - v(r - h)) / (2 * h);
                    if (!std::isfinite(d) || d == 0) break;
                    const double n = r - v(r) / d;
                    if (!std::isfinite(n) || std::fabs(n - t) > .2) break;
                    if (std::fabs(n - r) < 1e-13) break;
                    r = n;
                }
                if (std::fabs(v(r)) < 1e-12) addRoot(&out, r);
            }
            last = w;
            lx = t;
            if (out.size() > 12) break;
        }
    }
    void addRoot(Exs* out, double r) const {
        const double n = std::round(r * 1e9) / 1e9;
        for (auto& e : *out)
            if (std::fabs(realValue(e) - n) < 1e-6 * (1 + std::fabs(n))) return;
        if (std::fabs(r - std::round(r)) < 1e-9) *out << num(qint64(std::llround(r)));
        else *out << real(r);
    }

    // f = 0
    Exs zeros(const Ex& in, bool top) {
        tick(30);
        if (depth > 8) return {};
        ++depth;
        struct Down {
            int& d;
            ~Down() { --d; }
        } down{depth};
        Ex f = in;
        // over one line: what is above has to be zero
        if (!hasReal(f)) {
            const Ex t = together(f);
            Ex a, b;
            fraction(t, &a, &b);
            if (has(b, x) && !same(a, f)) {
                if (top) say("Over one line; the top has to be zero", equals(a, num(0)));
                f = a;
            }
            if (!has(f, x)) return {};
        }
        // a product is zero when one of its factors is
        if (f->k == K::Mul) {
            Exs with;
            for (auto& t : f->a)
                if (has(t, x)) with << t;
            if (with.size() > 1) {
                bool sums = false;
                for (auto& t : with) sums = sums || t->k != K::Pow || !isInt(t->a[1]) || t->a[1]->q.sign() > 0;
                if (sums) {
                    if (top) say("A product is zero when one of its factors is", equals(mul(with), num(0)));
                    QVector<QPair<Exs, Ex>> parts;
                    Ex longest;
                    for (auto& t : with) {
                        period = nullptr;
                        const Exs z = zeros(t, false);
                        parts.append({z, period});
                        if (period && (!longest || realValue(period) > realValue(longest))) longest = period;
                    }
                    Exs out;
                    for (auto& [z, p] : parts)
                        for (auto& r : z) {
                            addOnce(&out, r);
                            if (!longest || !p) continue;
                            const Ex k = simplify(div(longest, p));  // a shorter turn fits several times
                            if (isInt(k) && k->q.num().toLong() < 13)
                                for (qint64 i = 1; i < k->q.num().toLong(); ++i) addOnce(&out, simplify(add(r, mul(num(i), p))));
                        }
                    period = longest;
                    return out;
                }
            }
            f = mul(with);
        }
        if (f->k == K::Pow && f->a[1]->k == K::Num && f->a[1]->q.sign() > 0) return zeros(f->a[0], top);
        Exs c;
        if (polynomial(f, x, &c) && c.size() >= 2) {
            bool decimals = false;
            for (auto& k : c) decimals = decimals || hasReal(k);
            if (!decimals || c.size() <= 3) {
                // common factors first
                if (c.size() > 2 && isNum(c[0], 0)) {
                    int m = 0;
                    while (isNum(c[m], 0)) ++m;
                    if (c.size() - m > 1 && !(c.size() == 3 && m == 1)) {
                        if (top) say("x can be taken out: a product is zero when one of its factors is");
                        Exs out{num(0)};
                        for (auto& r : poly(c.mid(m), top)) addOnce(&out, r);
                        if (m > 1) several.append({num(0), m});
                        return out;
                    }
                    if (c.size() - m == 1) return {num(0)};
                }
                const Exs r = poly(c, top);
                if (!r.isEmpty() || numeric) return r;
                bool all = true;
                for (auto& k : c) all = all && k->k == K::Num;
                if (all) return r;  // there is none
            }
        }
        if (timesIn(f, x) == 1) {
            const Exs r = isolate(f, num(0), top);
            return r;
        }
        Exs h = hidden(f, top);
        if (!h.isEmpty()) return h;
        if (const Ex g = angles(f); g) {
            if (top) say("The angles made the same", equals(g, num(0)));
            return zeros(g, top);
        }
        if (Exs w; wave(f, top, &w)) return w;
        if (const Ex g = doubleAngles(f); !same(g, f) && timesIn(g, x) < timesIn(f, x)) {
            if (top) say("sin u · cos u = sin(2u) / 2", equals(g, num(0)));
            return zeros(g, top);
        }
        // two roots: one to the other side, and squared
        if (f->k == K::Add) {
            for (auto& t : f->a) {
                Ex n, r;
                split(t, &n, &r);
                if (r->k != K::Pow || r->a[1]->k != K::Num || !(r->a[1]->q == Rat(1, 2)) || !has(r->a[0], x)) continue;
                const Ex rest = sub(f, t);
                const Ex sq = expand(sub(mul(t, t), mul(rest, rest)));
                if (size(sq) > 200) continue;
                if (top) {
                    say("The root stands alone on one side", equals(t, neg(rest)));
                    say("Both sides squared", equals(expand(mul(t, t)), expand(mul(rest, rest))));
                }
                return zeros(sq, top);
            }
            // |a| = |b| and the like
            for (auto& t : f->a) {
                Ex n, r;
                split(t, &n, &r);
                if (!isFn(r, "abs") || !has(r, x)) continue;
                const Ex u = r->a[0];
                Exs out;
                for (auto& y : zeros(subs(f, r, u), false)) addOnce(&out, y);
                for (auto& y : zeros(subs(f, r, neg(u)), false)) addOnce(&out, y);
                if (top) say("What is between the bars may be positive or negative");
                return out;
            }
        }
        const Ex ft = factor(f);
        if (!same(ft, f) && ft->k == K::Mul) {
            int n = 0;
            for (auto& t : ft->a) n += has(t, x);
            if (n > 1) return zeros(ft, top);
        }
        // logarithms together
        const Ex s = simplify(f);
        if (!same(s, f) && timesIn(s, x) < timesIn(f, x)) {
            if (top) say("Simplified", equals(s, num(0)));
            return zeros(s, top);
        }
        if (has(f, [](const Ex& y) { return isFn(y, "ln"); }) && f->k == K::Add) {
            // ln a + ln b = c -> a b = e^c
            Exs inside, rest;
            bool ok = true;
            for (auto& t : f->a) {
                Ex n, r;
                split(t, &n, &r);
                if (isFn(r, "ln") && isInt(n) && has(r, x)) inside << pow(r->a[0], n);
                else if (!has(t, x)) rest << t;
                else ok = false;
            }
            if (ok && !inside.isEmpty()) {
                const Ex e = sub(mul(inside), exp(neg(add(rest))));
                if (top) say("The logarithms put together, and e to the power of both sides", equals(mul(inside), exp(neg(add(rest)))));
                return zeros(e, top);
            }
        }
        // sin and cos of the same: tan of the half
        if (top) say("Found by coming closer step by step");
        return byTrying(f);
    }
};
}  // namespace

Solution solve(const Ex& eq, const QString& x, Steps* st) {
    Solution out;
    if (eq->k != K::Rel || eq->name != "=") throw Error{"This isn't an equation"};
    const Ex f = sub(eq->a[0], eq->a[1]);
    if (!has(expand(f), x)) {
        out.everything = zero(f);
        return out;
    }
    if (isNum(expand(f), 0)) {
        out.everything = true;
        return out;
    }
    Solver s{x, st};
    Exs v;
    const Ex l = eq->a[0], r = eq->a[1];
    Exs c;
    const bool isPoly = polynomial(f, x, &c);
    if (!isPoly && !has(r, x) && Solver::timesIn(l, x) == 1) v = s.isolate(l, r, true);
    else if (!isPoly && !has(l, x) && Solver::timesIn(r, x) == 1) v = s.isolate(r, l, true);
    else {
        if (st && !isNum(r, 0)) {
            const Ex e = expand(f);
            if (isPoly) st->say(c.size() > 2 ? "Everything on one side" : "Multiplied out, everything on one side", rel("=", e, num(0)));
        }
        v = s.zeros(f, true);
    }
    for (auto& e : v) {
        const Ex y = e->k == K::Real ? e : simplify(e);
        if (!holds(f, x, y) && !(s.numeric && y->k == K::Real)) {
            if (st) st->say("This one doesn't hold when it is put in, so it is dropped", rel("=", sym(x), y));
            continue;
        }
        addOnce(&out.values, y);
    }
    out.several = s.several;
    out.period = s.period;
    out.numeric = s.numeric;
    bool numbers = true;
    for (auto& e : out.values) numbers = numbers && symbols(e).isEmpty();
    if (numbers)
        std::stable_sort(out.values.begin(), out.values.end(), [](const Ex& a, const Ex& b) {
            const Cx p = value(a), q = value(b);
            if ((p.imag() != 0) != (q.imag() != 0)) return p.imag() == 0;
            return std::fabs(p.real() - q.real()) > 1e-12 ? p.real() < q.real() : p.imag() > q.imag();
        });
    // 0 and pi, each turn, are all of them half a turn apart
    if (out.period && numbers && !out.numeric && out.values.size() > 1 && std::isfinite(realValue(out.period))) {
        const double P = realValue(out.period);
        auto same = [](double a, double b, double p) {
            const double d = (a - b) / p;
            return std::fabs(d - std::round(d)) * p < 1e-9;
        };
        QVector<double> v;
        Exs once;
        for (auto& e : std::as_const(out.values)) {
            const double at = realValue(e);
            bool there = false;
            for (double b : v) there = there || same(at, b, P);
            if (there) continue;
            v << at;
            once << e;
        }
        out.values = once;
        const int n = int(v.size());
        for (int m = n; m > 1; --m) {
            if (n % m) continue;
            const double p = P / m;
            bool all = true;
            for (double a : v) {
                bool there = false;
                for (double b : v) there = there || same(a + p, b, P);
                all = all && there && std::isfinite(a);
            }
            if (!all) continue;
            QVector<int> order;
            for (int i = 0; i < n; ++i) order << i;
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                const double p = std::fabs(v[a]), q = std::fabs(v[b]);
                return std::fabs(p - q) > 1e-9 ? p < q : v[a] > v[b];
            });
            QVector<int> keep;
            for (int i : order) {
                bool there = false;
                for (int k : keep) there = there || same(v[i], v[k], p);
                if (!there) keep << i;
            }
            std::sort(keep.begin(), keep.end());
            Exs less;
            for (int i : keep) less << out.values[i];
            out.values = less;
            out.period = simplify(div(out.period, num(m)));
            break;
        }
    }
    return out;
}

// ---------------------------------------------------------------- inequalities
Range inequality(const Ex& r, const QString& x, Steps* st) {
    Range out;
    const QString op = r->name;
    const bool with = op == "<=" || op == ">=";
    const bool greater = op == ">" || op == ">=";
    const Ex f = simplify(sub(r->a[0], r->a[1]));
    if (symbols(f).size() > 1 || (!symbols(f).isEmpty() && symbols(f)[0] != x)) {
        out.known = false;
        return out;
    }
    auto good = [&](double v) { return std::isfinite(v) && (greater ? v > 0 : v < 0); };
    if (!has(f, x)) {
        const double v = realValue(f);
        out.everything = good(v) || (with && v == 0);
        return out;
    }
    if (st) st->say("Everything on one side", rel(op, f, num(0)));
    // where it can change: its zeros, and where it isn't defined
    struct Point {
        double v;
        Ex e;
        bool zero;
    };
    QVector<Point> pts;
    Steps quiet;
    quiet.muted = true;
    const auto z = solve(rel("=", f, num(0)), x, &quiet);
    if (z.numeric && z.values.isEmpty()) {
        // perhaps there is none
    }
    if (z.period) {
        out.known = false;
        return out;
    }
    for (auto& e : z.values) {
        const double v = realValue(e);
        if (std::isfinite(v)) pts.append({v, e, true});
    }
    Ex top, bottom;
    fraction(together(f), &top, &bottom);
    if (has(bottom, x))
        for (auto& e : solve(rel("=", bottom, num(0)), x, &quiet).values) {
            const double v = realValue(e);
            if (std::isfinite(v)) pts.append({v, e, false});
        }
    // ln and roots begin somewhere
    std::function<void(const Ex&)> edges = [&](const Ex& e) {
        if (has(e, x)) {
            if (isFn(e, "ln") || (e->k == K::Pow && e->a[1]->k == K::Num && e->a[1]->q.den().isEven())) {
                const Ex in = isFn(e, "ln") ? e->a[0] : e->a[0];
                const bool closed = e->k == K::Pow && e->a[1]->q.sign() > 0;
                for (auto& s : solve(rel("=", in, num(0)), x, &quiet).values) {
                    const double v = realValue(s);
                    if (std::isfinite(v)) pts.append({v, s, closed && good(realValue(f, {{x, v}}))});
                }
            }
            for (auto& y : e->a) edges(y);
        }
    };
    edges(f);
    std::sort(pts.begin(), pts.end(), [](const Point& a, const Point& b) { return a.v < b.v; });
    for (int i = 0; i + 1 < pts.size();) {
        if (std::fabs(pts[i].v - pts[i + 1].v) < 1e-10 * (1 + std::fabs(pts[i].v))) {
            pts[i].zero = pts[i].zero && pts[i + 1].zero;
            pts.removeAt(i + 1);
        } else {
            ++i;
        }
    }
    if (st && !pts.isEmpty()) {
        Exs l;
        for (auto& p : pts) l << p.e;
        st->say("It can only change sides here", list(l));
        st->say("One value from each part tells which parts belong");
    }
    auto test = [&](double a, double b) {
        double m = std::isinf(a) && std::isinf(b) ? .317 : std::isinf(a) ? b - 1.37 : std::isinf(b) ? a + 1.37 : (a + b) / 2;
        return good(realValue(f, {{x, m}}));
    };
    QVector<Interval> parts;
    for (int i = 0; i <= pts.size(); ++i) {
        const double a = i ? pts[i - 1].v : -HUGE_VAL, b = i < pts.size() ? pts[i].v : HUGE_VAL;
        if (test(a, b)) {
            Interval v;
            if (i) {
                v.from = pts[i - 1].e;
                v.withFrom = pts[i - 1].zero && (with || good(realValue(f, {{x, a}})));
            }
            if (i < pts.size()) {
                v.to = pts[i].e;
                v.withTo = pts[i].zero && (with || good(realValue(f, {{x, b}})));
            }
            parts << v;
        }
        if (i < pts.size() && with && pts[i].zero) {  // the point itself
            Interval p;
            p.from = p.to = pts[i].e;
            p.withFrom = p.withTo = true;
            parts << p;
        }
    }
    // what touches becomes one
    for (int i = 0; i + 1 < parts.size();) {
        auto &a = parts[i], &b = parts[i + 1];
        if (a.to && b.from && same(a.to, b.from) && (a.withTo || b.withFrom)) {
            a.to = b.to;
            a.withTo = b.withTo;
            parts.removeAt(i + 1);
        } else {
            ++i;
        }
    }
    out.parts = parts;
    out.everything = parts.size() == 1 && !parts[0].from && !parts[0].to;
    return out;
}

// ---------------------------------------------------------------- systems
SystemSolution solve(const Exs& eqs, const QVector<QString>& xs, Steps* st) {
    SystemSolution out;
    Exs fs;
    for (auto& e : eqs) {
        if (e->k != K::Rel || e->name != "=") throw Error{"This isn't an equation"};
        fs << expand(sub(e->a[0], e->a[1]));
    }
    // linear?
    bool linear = true;
    QVector<Exs> m;
    for (auto& f : fs) {
        Exs row;
        Ex rest = f;
        for (auto& x : xs) {
            Exs c;
            if (!polynomial(rest, x, &c, 1)) {
                linear = false;
                break;
            }
            const Ex k = c.size() > 1 ? c[1] : num(0);
            for (auto& y : xs) linear = linear && !has(k, y);
            row << k;
            rest = c[0];
        }
        if (!linear) break;
        row << neg(rest);
        m << row;
    }
    if (linear) {
        const int n = int(xs.size()), rows = int(m.size());
        auto shown = [&](const Exs& row) {
            Exs l;
            for (int i = 0; i < n; ++i) l << mul(row[i], sym(xs[i]));
            return rel("=", add(l), row[n]);
        };
        QVector<int> pivot(n, -1);
        int r = 0;
        for (int c = 0; c < n && r < rows; ++c) {
            int p = -1;
            for (int i = r; i < rows; ++i)
                if (!zero(m[i][c])) {
                    if (p < 0 || (isNum(m[i][c], 1) && !isNum(m[p][c], 1))) p = i;
                }
            if (p < 0) continue;
            std::swap(m[p], m[r]);
            const Ex inv = pow(m[r][c], num(-1));
            for (int k = c; k <= n; ++k) m[r][k] = simplify(mul(m[r][k], inv));
            for (int i = 0; i < rows; ++i) {
                if (i == r || zero(m[i][c])) continue;
                const Ex w = m[i][c];
                for (int k = c; k <= n; ++k) m[i][k] = simplify(sub(m[i][k], mul(m[r][k], w)));
            }
            if (st && st->list.size() < 14) {
                Exs l;
                for (auto& row : m) {
                    bool any = false;
                    for (int k = 0; k <= n; ++k) any = any || !zero(row[k]);
                    if (any) l << shown(row);
                }
                st->say("One unknown taken out of the other equations", list(l));
            }
            pivot[c] = r++;
        }
        for (int i = r; i < rows; ++i)
            if (!zero(m[i][n])) {
                out.none = true;
                return out;
            }
        QMap<QString, Ex> way;
        for (int c = 0; c < n; ++c) {
            if (pivot[c] < 0) {
                out.many = true;
                way[xs[c]] = sym(xs[c]);
                continue;
            }
            Exs l{m[pivot[c]][n]};
            for (int k = c + 1; k < n; ++k)
                if (pivot[k] < 0) l << neg(mul(m[pivot[c]][k], sym(xs[k])));
            way[xs[c]] = simplify(add(l));
        }
        out.ways << way;
        return out;
    }
    // one unknown after the other put into the rest
    std::function<bool(Exs, QVector<QString>, QMap<QString, Ex>, int)> go = [&](Exs rest, QVector<QString> left, QMap<QString, Ex> known, int depth) -> bool {
        tick(50);
        if (depth > 6 || out.ways.size() > 12) return true;
        for (int i = 0; i < rest.size();) {
            rest[i] = expand(rest[i]);
            if (isNum(rest[i], 0)) rest.removeAt(i);
            else if (symbols(rest[i]).isEmpty()) return true;  // a contradiction
            else ++i;
        }
        if (rest.isEmpty()) {
            for (auto& x : left) known[x] = sym(x);
            // put the later ones into the earlier
            for (int round = 0; round < 4; ++round)
                for (auto it = known.begin(); it != known.end(); ++it) {
                    QMap<QString, Ex> others = known;
                    others.remove(it.key());
                    *it = simplify(subs(*it, others));
                }
            QMap<QString, Cx> at;
            bool numbers = true;
            for (auto it = known.begin(); it != known.end(); ++it) {
                numbers = numbers && symbols(*it).isEmpty();
                at[it.key()] = value(*it);
            }
            if (numbers)
                for (auto& f : fs) {
                    const Cx v = value(f, at);
                    if (!(std::abs(v) < 1e-6)) return true;
                }
            for (auto& w : out.ways) {
                bool sameOne = true;
                for (auto it = known.begin(); it != known.end(); ++it) sameOne = sameOne && same(w.value(it.key()), *it);
                if (sameOne) return true;
            }
            out.ways << known;
            out.many = out.many || !left.isEmpty();
            return true;
        }
        // the easiest: the one with an unknown that stands alone and only once
        int be = -1, bx = -1, best = 1000;
        for (int i = 0; i < rest.size(); ++i)
            for (int k = 0; k < left.size(); ++k) {
                if (!has(rest[i], left[k])) continue;
                Exs c;
                int cost = 60;
                if (polynomial(rest[i], left[k], &c, 8)) {
                    cost = int(c.size()) * 10;
                    for (auto& y : left) cost += has(c.last(), y) ? 8 : 0;
                }
                cost += int(symbols(rest[i]).size()) * 4 + size(rest[i]) / 4;
                if (cost < best) {
                    best = cost;
                    be = i;
                    bx = k;
                }
            }
        if (be < 0) return false;
        const QString x = left[bx];
        Steps quiet;
        quiet.muted = true;
        const auto s = solve(rel("=", rest[be], num(0)), x, &quiet);
        if (s.numeric && s.values.isEmpty()) return false;
        if (s.period) return false;
        if (st && depth < 3 && !s.values.isEmpty()) {
            Exs l;
            for (auto& v : s.values) l << rel("=", sym(x), v);
            st->say("Solved for one unknown, and put into the others", l.size() == 1 ? l[0] : list(l));
        }
        for (auto& v : s.values) {
            if (!isReal(v)) continue;
            Exs next;
            bool ok = true;
            for (int i = 0; i < rest.size(); ++i) {
                if (i == be) continue;
                try {
                    Ex f = together(subs(rest[i], sym(x), v)), t, b;
                    fraction(f, &t, &b);
                    next << t;
                } catch (const Error&) {
                    ok = false;
                }
            }
            if (!ok) continue;
            QVector<QString> l = left;
            l.removeAt(bx);
            QMap<QString, Ex> k = known;
            k[x] = v;
            if (!go(next, l, k, depth + 1)) return false;
        }
        return true;
    };
    out.known = go(fs, xs, {}, 0);
    out.none = out.known && out.ways.isEmpty();
    return out;
}
}  // namespace cas
