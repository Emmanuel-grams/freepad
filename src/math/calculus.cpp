#include "calculus.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "algebra.h"

namespace cas {
static Ex rat(qint64 a, qint64 b = 1) { return num(Rat(a, b)); }
static Ex unsolved(const char* what, const Ex& f, const QString& x) { return fn(what, {f, sym(x)}); }
static bool freeOf(const Ex& e, const QString& x) { return !has(e, x); }

// ---------------------------------------------------------------- derivatives
static Ex derive(const Ex& e, const QString& x, Steps* st) {
    tick(2);
    if (freeOf(e, x)) return num(0);
    switch (e->k) {
    case K::Sym: return num(1);
    case K::Add: {
        if (st) st->say("The derivative of a sum is the sum of the derivatives", unsolved("derivative", e, x));
        Exs l;
        for (auto& t : e->a) l << derive(t, x, st);
        return add(l);
    }
    case K::Mul: {
        Exs with, without;
        for (auto& f : e->a) (freeOf(f, x) ? without : with) << f;
        if (with.size() == 1) return mul(mul(without), derive(with[0], x, st));
        // a quotient?
        Ex top, bottom;
        fraction(mul(with), &top, &bottom);
        if (!freeOf(bottom, x) && !freeOf(top, x)) {
            const Ex dt = derive(top, x, nullptr), db = derive(bottom, x, nullptr);
            const Ex r = mul(sub(mul(dt, bottom), mul(top, db)), pow(bottom, num(-2)));
            if (st) st->say("Quotient rule: (u/v)' = (u'v − uv') / v²", rel("=", unsolved("derivative", mul(with), x), r));
            return mul(mul(without), r);
        }
        Exs l;
        for (int i = 0; i < with.size(); ++i) {
            Exs f = with;
            f[i] = derive(with[i], x, nullptr);
            l << mul(f);
        }
        const Ex r = add(l);
        if (st) st->say("Product rule: (uv)' = u'v + uv'", rel("=", unsolved("derivative", mul(with), x), r));
        return mul(mul(without), r);
    }
    case K::Pow: {
        const Ex &b = e->a[0], &n = e->a[1];
        if (freeOf(n, x)) {
            const Ex outer = mul(n, pow(b, sub(n, num(1))));
            if (isSym(b, x)) {
                if (st) st->say("Power rule: (xⁿ)' = n·xⁿ⁻¹", rel("=", unsolved("derivative", e, x), outer));
                return outer;
            }
            const Ex r = mul(outer, derive(b, x, nullptr));
            if (st) st->say("Power rule and chain rule: (uⁿ)' = n·uⁿ⁻¹·u'", rel("=", unsolved("derivative", e, x), r));
            return r;
        }
        if (freeOf(b, x)) {
            const Ex r = mul({e, ln(b), derive(n, x, nullptr)});
            if (st) st->say(isConst(b, "e") ? "(eᵘ)' = eᵘ·u'" : "(aᵘ)' = aᵘ·ln a·u'", rel("=", unsolved("derivative", e, x), r));
            return r;
        }
        const Ex r = mul(e, add(mul(derive(n, x, nullptr), ln(b)), mul({n, derive(b, x, nullptr), pow(b, num(-1))})));
        if (st) st->say("Written as e to the power of v·ln u: (uᵛ)' = uᵛ·(v'·ln u + v·u'/u)", rel("=", unsolved("derivative", e, x), r));
        return r;
    }
    case K::Fn: {
        if (e->name == "integral" && e->a.size() == 2 && isSym(e->a[1], x)) return e->a[0];
        if (e->a.size() != 1) return fn("derivative", {e, sym(x)});
        const Ex u = e->a[0];
        Ex o;
        const QString& n = e->name;
        const Ex one = num(1), uu = pow(u, num(2));
        if (n == "sin") o = fn("cos", {u});
        else if (n == "cos") o = neg(fn("sin", {u}));
        else if (n == "tan") o = pow(fn("cos", {u}), num(-2));
        else if (n == "ln") o = pow(u, num(-1));
        else if (n == "asin") o = pow(sub(one, uu), rat(-1, 2));
        else if (n == "acos") o = neg(pow(sub(one, uu), rat(-1, 2)));
        else if (n == "atan") o = pow(add(one, uu), num(-1));
        else if (n == "sinh") o = fn("cosh", {u});
        else if (n == "cosh") o = fn("sinh", {u});
        else if (n == "tanh") o = pow(fn("cosh", {u}), num(-2));
        else if (n == "asinh") o = pow(add(uu, one), rat(-1, 2));
        else if (n == "acosh") o = pow(sub(uu, one), rat(-1, 2));
        else if (n == "atanh") o = pow(sub(one, uu), num(-1));
        else if (n == "abs") o = fn("sign", {u});
        else if (n == "sign" || n == "floor" || n == "ceil" || n == "round") return num(0);
        else return fn("derivative", {e, sym(x)});
        if (isSym(u, x)) {
            if (st) st->say("A known derivative", rel("=", unsolved("derivative", e, x), o));
            return o;
        }
        const Ex r = mul(o, derive(u, x, nullptr));
        if (st) st->say("Chain rule: f(u)' = f'(u)·u'", rel("=", unsolved("derivative", e, x), r));
        return r;
    }
    default: return fn("derivative", {e, sym(x)});
    }
}

Ex derivative(const Ex& e, const QString& x, Steps* st) {
    if (e->k == K::Rel || e->k == K::List) throw Error{"This has no derivative"};
    const Ex r = derive(e, x, st);
    const Ex s = simplify(r);
    if (st && !same(r, s)) st->say("Simplified", s);
    return s;
}

// ---------------------------------------------------------------- integrals
namespace {
struct Integrator {
    QString x;
    Steps* st;
    int depth = 0;
    int fresh = 0;

    // a x + b
    bool linear(const Ex& e, Ex* a, Ex* b) const {
        Exs c;
        if (!polynomial(e, x, &c, 1) || c.size() != 2) return false;
        *a = c[1];
        *b = c[0];
        return true;
    }
    bool quadratic(const Ex& e, Ex* a, Ex* b, Ex* c) const {
        Exs k;
        if (!polynomial(e, x, &k, 2) || k.size() != 3) return false;
        *a = k[2];
        *b = k[1];
        *c = k[0];
        return true;
    }
    void say(const char* text, const Ex& m = nullptr) const {
        if (st && depth <= 3) st->say(text, m);
    }
    static int signOf(const Ex& e) {  // of a number, or 2 if it isn't known
        if (!symbols(e).isEmpty()) return 2;
        const double v = realValue(e);
        return std::isnan(v) ? 2 : v > 1e-14 ? 1 : v < -1e-14 ? -1 : 0;
    }
    Ex X() const { return sym(x); }

    Ex run(const Ex& f) {
        if (depth > 9) return nullptr;
        tick(8);
        ++depth;
        struct Down {
            int& d;
            ~Down() { --d; }
        } down{depth};
        if (freeOf(f, x)) return mul(f, X());
        if (f->k == K::Add) {
            if (depth <= 2) say("The integral of a sum is the sum of the integrals", unsolved("integral", f, x));
            Exs l;
            for (auto& t : f->a) {
                const Ex r = run(t);
                if (!r) return whole(f);
                l << r;
            }
            return add(l);
        }
        if (f->k == K::Mul) {
            Exs with, without;
            for (auto& t : f->a) (freeOf(t, x) ? without : with) << t;
            if (!without.isEmpty()) {
                const Ex r = run(mul(with));
                return r ? mul(mul(without), r) : nullptr;
            }
        }
        if (const Ex r = simple(f)) return r;
        if (const Ex r = rational(f)) return r;
        if (const Ex r = trigPowers(f)) return r;
        if (const Ex r = roots(f)) return r;
        if (const Ex r = expTimesTrig(f)) return r;
        if (const Ex r = substitution(f)) return r;
        if (const Ex r = polyExpTrig(f)) return r;
        if (const Ex r = byParts(f)) return r;
        const Ex e = expand(f);
        if (!same(e, f)) {
            say("Multiplied out", unsolved("integral", e, x));
            if (const Ex r = run(e)) return r;
        }
        if (const Ex r = rationalising(f)) return r;
        const Ex s = simplify(f);
        if (!same(s, f) && !same(s, e))
            if (const Ex r = run(s)) return r;
        return nullptr;
    }

    // a sum that has to be looked at as a whole
    Ex whole(const Ex& f) {
        if (const Ex r = rational(f)) return r;
        const Ex t = together(f);
        if (!same(t, f) && t->k != K::Add) {
            if (const Ex r = run(t)) return r;
        }
        return nullptr;
    }

    Ex simple(const Ex& f) {
        Ex a, b;
        const Ex x_ = X();
        if (same(f, x_)) {
            const Ex r = mul(rat(1, 2), pow(x_, num(2)));
            say("Power rule: ∫xⁿ dx = xⁿ⁺¹ / (n+1)", rel("=", unsolved("integral", f, x), r));
            return r;
        }
        auto known = [&](const Ex& r, const char* why = "A known integral") {
            say(why, rel("=", unsolved("integral", f, x), r));
            return r;
        };
        if (f->k == K::Pow) {
            const Ex &u = f->a[0], &n = f->a[1];
            if (freeOf(n, x) && linear(u, &a, &b)) {
                if (isNum(n, -1)) return known(mul(pow(a, num(-1)), ln(fn("abs", {u}))), "∫1/u du = ln |u|");
                if (n->k == K::Sym || !zero(add(n, num(1)))) return known(mul(pow(u, add(n, num(1))), pow(mul(a, add(n, num(1))), num(-1))), "Power rule: ∫xⁿ dx = xⁿ⁺¹ / (n+1)");
            }
            if (freeOf(u, x) && linear(n, &a, &b)) return known(mul(f, pow(mul(a, ln(u)), num(-1))));
            if (isNum(n, -2) && u->k == K::Fn && u->a.size() == 1 && linear(u->a[0], &a, &b)) {
                const Ex w = u->a[0];
                if (u->name == "cos") return known(mul(pow(a, num(-1)), fn("tan", {w})));
                if (u->name == "sin") return known(neg(mul({pow(a, num(-1)), fn("cos", {w}), pow(fn("sin", {w}), num(-1))})));
                if (u->name == "cosh") return known(mul(pow(a, num(-1)), fn("tanh", {w})));
            }
            if (isNum(n, -1) && u->k == K::Fn && u->a.size() == 1 && linear(u->a[0], &a, &b)) {
                const Ex w = u->a[0], k = pow(a, num(-1));
                if (u->name == "cos") return known(mul(k, ln(fn("abs", {add(pow(fn("cos", {w}), num(-1)), fn("tan", {w}))}))));
                if (u->name == "sin") return known(mul(k, ln(fn("abs", {fn("tan", {mul(rat(1, 2), w)})}))));
            }
        }
        if (f->k == K::Fn && f->a.size() == 1 && linear(f->a[0], &a, &b)) {
            const Ex w = f->a[0], k = pow(a, num(-1));
            const QString& n = f->name;
            const Ex one = num(1);
            if (n == "sin") return known(neg(mul(k, fn("cos", {w}))));
            if (n == "cos") return known(mul(k, fn("sin", {w})));
            if (n == "tan") return known(neg(mul(k, ln(fn("abs", {fn("cos", {w})})))));
            if (n == "sinh") return known(mul(k, fn("cosh", {w})));
            if (n == "cosh") return known(mul(k, fn("sinh", {w})));
            if (n == "tanh") return known(mul(k, ln(fn("cosh", {w}))));
            if (n == "ln") return known(mul(k, sub(mul(w, f), w)));
            if (n == "atan") return known(mul(k, sub(mul(w, f), mul(rat(1, 2), ln(add(one, pow(w, num(2))))))));
            if (n == "asin") return known(mul(k, add(mul(w, f), sqrt(sub(one, pow(w, num(2)))))));
            if (n == "acos") return known(mul(k, sub(mul(w, f), sqrt(sub(one, pow(w, num(2)))))));
            if (n == "abs") return known(mul({k, rat(1, 2), w, f}));
        }
        if (f->k == K::Mul && f->a.size() == 2) {  // sec tan
            for (int i = 0; i < 2; ++i) {
                const Ex &p = f->a[i], &q = f->a[1 - i];
                if (isFn(p, "sin") && q->k == K::Pow && isNum(q->a[1], -2) && isFn(q->a[0], "cos") && same(p->a[0], q->a[0]->a[0]) && linear(p->a[0], &a, &b)) return known(mul(pow(a, num(-1)), pow(q->a[0], num(-1))));
                if (isFn(p, "cos") && q->k == K::Pow && isNum(q->a[1], -2) && isFn(q->a[0], "sin") && same(p->a[0], q->a[0]->a[0]) && linear(p->a[0], &a, &b)) return known(neg(mul(pow(a, num(-1)), pow(q->a[0], num(-1)))));
            }
        }
        return nullptr;
    }

    // (p x + q) / (a x^2 + b x + c)^n
    Ex overQuadratic(const Ex& p, const Ex& q, const Ex& a, const Ex& b, const Ex& c, int n) {
        const Ex Q = add({mul(a, pow(X(), num(2))), mul(b, X()), c});
        const Ex D = sub(mul({num(4), a, c}), mul(b, b));  // 4ac - b^2
        const Ex inner = add(mul({num(2), a, X()}), b);
        if (!isNum(p, 0)) {
            const Ex first = n == 1 ? mul({p, pow(mul(num(2), a), num(-1)), ln(fn("abs", {Q}))}) : mul({p, pow(mul({num(2), a, num(1 - n)}), num(-1)), pow(Q, num(1 - n))});
            const Ex rest = sub(q, mul({p, b, pow(mul(num(2), a), num(-1))}));
            if (zero(rest)) return first;
            const Ex second = overQuadratic(num(0), rest, a, b, c, n);
            return second ? add(first, second) : nullptr;
        }
        const int s = signOf(D);
        if (n > 1) {  // down by one
            const Ex k = pow(mul(num(n - 1), D), num(-1));
            const Ex lower = overQuadratic(num(0), num(1), a, b, c, n - 1);
            if (!lower) return nullptr;
            return mul(q, add(mul({inner, k, pow(Q, num(1 - n))}), mul({num(2 * (2 * n - 3)), a, k, lower})));
        }
        if (s == 1 || s == 2) {
            const Ex r = sqrt(D);
            return mul({q, num(2), pow(r, num(-1)), fn("atan", {mul(inner, pow(r, num(-1)))})});
        }
        if (s == 0) return mul({q, num(-2), pow(inner, num(-1))});
        const Ex r = sqrt(neg(D));
        return mul({q, pow(r, num(-1)), ln(fn("abs", {mul(sub(inner, r), pow(add(inner, r), num(-1)))}))});
    }

    Ex rational(const Ex& f) {
        Ex a, b, c;
        // one quadratic below the line, also with other unknowns in it
        Ex top, bottom;
        fraction(f, &top, &bottom);
        if (freeOf(bottom, x)) return nullptr;
        const Ex base = bottom->k == K::Pow && isInt(bottom->a[1]) ? bottom->a[0] : bottom;
        const int n = bottom->k == K::Pow && isInt(bottom->a[1]) && bottom->a[1]->q.num().fits() ? int(bottom->a[1]->q.num().toLong()) : 1;
        Exs t;
        const bool several = symbols(f).size() > 1;
        if (several && n >= 1 && n < 6 && quadratic(base, &a, &b, &c) && polynomial(top, x, &t, 1)) {
            const Ex r = overQuadratic(t.size() > 1 ? t[1] : num(0), t[0], a, b, c, n);
            if (r) {
                say("Completed the square below the line", rel("=", unsolved("integral", f, x), r));
                return r;
            }
        }
        Poly p, q;
        const Ex whole = together(f);
        fraction(whole, &top, &bottom);
        if (!polynomial(top, x, &p, 24) || !polynomial(bottom, x, &q, 24) || degree(q) < 1) return nullptr;
        Exs out;
        Poly quo, rem;
        divide(p, q, &quo, &rem);
        Exs shown;
        if (!quo.isEmpty()) {
            shown << fromPoly(quo, X());
            Poly up{Rat(0)};
            for (int i = 0; i < quo.size(); ++i) up << quo[i] / Rat(i + 1);
            out << fromPoly(up, X());
        }
        if (!rem.isEmpty()) {
            Rat k;
            const auto fs = factored(q, &k);
            rem = scaled(rem, k.inv());
            for (auto& x1 : fs)
                if (degree(x1.p) > 2) return quo.isEmpty() ? nullptr : nullptr;
            // rem / prod f_i^n_i = sum of A / f^j (or (A x + B) / f^j): a system of linear equations
            struct Part {
                Poly below;
                int f, j, d;
            };
            QVector<Part> parts;
            Poly all{Rat(1)};
            for (auto& g : fs)
                for (int i = 0; i < g.times; ++i) all = times(all, g.p);
            for (int i = 0; i < fs.size(); ++i)
                for (int j = 1; j <= fs[i].times; ++j) {
                    Poly d{Rat(1)};
                    for (int s = 0; s < j; ++s) d = times(d, fs[i].p);
                    for (int e = 0; e < degree(fs[i].p); ++e) parts.append({d, i, j, e});
                }
            const int N = int(parts.size());
            QVector<QVector<Rat>> m(N, QVector<Rat>(N + 1));
            for (int k2 = 0; k2 < N; ++k2) {
                Poly col;
                divide(all, parts[k2].below, &col, nullptr);
                if (parts[k2].d) col.prepend(Rat(0));
                for (int r = 0; r < N; ++r) m[r][k2] = r < col.size() ? col[r] : Rat(0);
            }
            for (int r = 0; r < N; ++r) m[r][N] = r < rem.size() ? rem[r] : Rat(0);
            for (int col = 0; col < N; ++col) {
                int piv = -1;
                for (int r = col; r < N; ++r)
                    if (!m[r][col].isZero()) {
                        piv = r;
                        break;
                    }
                if (piv < 0) return nullptr;
                std::swap(m[piv], m[col]);
                const Rat inv = m[col][col].inv();
                for (int c2 = col; c2 <= N; ++c2) m[col][c2] = m[col][c2] * inv;
                for (int r = 0; r < N; ++r) {
                    if (r == col || m[r][col].isZero()) continue;
                    const Rat w = m[r][col];
                    for (int c2 = col; c2 <= N; ++c2) m[r][c2] = m[r][c2] - m[col][c2] * w;
                    tick(N);
                }
            }
            for (int i = 0; i < N; ++i) {
                const Poly& g = fs[parts[i].f].p;
                const int j = parts[i].j;
                if (degree(g) == 1) {
                    const Rat A = m[i][N];
                    if (A.isZero()) continue;
                    const Ex u = fromPoly(g, X());
                    shown << mul(num(A), pow(u, num(-j)));
                    if (j == 1) out << mul(num(A / g[1]), ln(fn("abs", {u})));
                    else out << mul(num(A / (g[1] * Rat(1 - j))), pow(u, num(1 - j)));
                } else {
                    const Rat B = m[i][N], A = m[i + 1][N];
                    ++i;
                    if (A.isZero() && B.isZero()) continue;
                    const Ex u = fromPoly(g, X());
                    shown << mul(add(mul(num(A), X()), num(B)), pow(u, num(-j)));
                    const Ex r = overQuadratic(num(A), num(B), num(g[2]), num(g[1]), num(g[0]), j);
                    if (!r) return nullptr;
                    out << r;
                }
            }
        }
        if (shown.size() > 1) say("Taken apart into partial fractions", rel("=", f, add(shown)));
        const Ex r = add(out);
        say("Integrated one by one", rel("=", unsolved("integral", f, x), r));
        return r;
    }

    Ex trigPowers(const Ex& f) {
        // sin^m cos^n tan^k of the same linear angle
        Ex angle;
        qint64 m = 0, n = 0;
        const Exs fs = f->k == K::Mul ? f->a : Exs{f};
        QVector<QPair<Ex, Ex>> trig;  // function, power
        for (auto& g : fs) {
            const Ex b = g->k == K::Pow ? g->a[0] : g, e = g->k == K::Pow ? g->a[1] : num(1);
            if (b->k != K::Fn || b->a.size() != 1 || !isInt(e) || !e->q.num().fits()) return nullptr;
            if (b->name != "sin" && b->name != "cos" && b->name != "tan") return nullptr;
            trig.append({b, e});
        }
        Ex a, b;
        bool sameAngle = true;
        for (auto& [g, e] : trig) {
            if (!linear(g->a[0], &a, &b)) return nullptr;
            if (!angle) angle = g->a[0];
            sameAngle = sameAngle && same(angle, g->a[0]);
        }
        if (!sameAngle) {  // a product of two: to a sum
            if (trig.size() != 2 || !isNum(trig[0].second, 1) || !isNum(trig[1].second, 1)) return nullptr;
            Ex p = trig[0].first, q = trig[1].first;
            if (p->name == "tan" || q->name == "tan") return nullptr;
            const Ex s = add(p->a[0], q->a[0]), d = sub(p->a[0], q->a[0]);
            Ex r;
            if (p->name == "sin" && q->name == "sin") r = sub(fn("cos", {d}), fn("cos", {s}));
            else if (p->name == "cos" && q->name == "cos") r = add(fn("cos", {d}), fn("cos", {s}));
            else if (p->name == "sin") r = add(fn("sin", {s}), fn("sin", {d}));
            else r = sub(fn("sin", {s}), fn("sin", {d}));
            r = mul(rat(1, 2), r);
            say("The product written as a sum", rel("=", f, r));
            return run(expand(r));
        }
        for (auto& [g, e] : trig) {
            const qint64 k = e->q.num().toLong();
            if (qAbs(k) > 12) return nullptr;
            if (g->name == "sin") m += k;
            else if (g->name == "cos") n += k;
            else {
                m += k;
                n -= k;
            }
        }
        linear(angle, &a, &b);
        const Ex k = pow(a, num(-1)), S = fn("sin", {angle}), C = fn("cos", {angle}), T = fn("tan", {angle});
        if (m > 0 && m == -n) {  // tan^m
            if (m == 1) return neg(mul(k, ln(fn("abs", {C}))));
            const Ex rest = run(pow(T, num(m - 2)));
            if (!rest) return nullptr;
            const Ex r = sub(mul({k, rat(1, m - 1), pow(T, num(m - 1))}), rest);
            say("tan² = 1/cos² − 1", rel("=", unsolved("integral", f, x), r));
            return r;
        }
        if (m == 0 && n <= -3) {  // sec^j
            const qint64 j = -n;
            const Ex rest = run(pow(C, num(2 - j)));
            if (!rest) return nullptr;
            return add(mul({k, rat(1, j - 1), S, pow(C, num(1 - j))}), mul(rat(j - 2, j - 1), rest));
        }
        if (n == 0 && m <= -3) {
            const qint64 j = -m;
            const Ex rest = run(pow(S, num(2 - j)));
            if (!rest) return nullptr;
            return add(neg(mul({k, rat(1, j - 1), C, pow(S, num(1 - j))})), mul(rat(j - 2, j - 1), rest));
        }
        if (m > 0 && m % 2) {  // u = cos
            const QString u = "\x01u";
            const Ex U = sym(u);
            const Ex g = neg(mul(pow(sub(num(1), pow(U, num(2))), num((m - 1) / 2)), pow(U, num(n))));
            Integrator in{u, nullptr};
            const Ex r = in.run(expand(g));
            if (!r) return nullptr;
            const Ex out = mul(k, subs(r, U, C));
            say("Substituted u = cos, with sin² = 1 − u²", rel("=", unsolved("integral", f, x), out));
            return out;
        }
        if (n > 0 && n % 2) {
            const QString u = "\x01u";
            const Ex U = sym(u);
            const Ex g = mul(pow(sub(num(1), pow(U, num(2))), num((n - 1) / 2)), pow(U, num(m)));
            Integrator in{u, nullptr};
            const Ex r = in.run(expand(g));
            if (!r) return nullptr;
            const Ex out = mul(k, subs(r, U, S));
            say("Substituted u = sin, with cos² = 1 − u²", rel("=", unsolved("integral", f, x), out));
            return out;
        }
        if (m >= 0 && n >= 0 && m + n >= 2) {  // half angles
            const Ex c2 = fn("cos", {mul(num(2), angle)});
            const Ex s = mul(rat(1, 2), sub(num(1), c2)), c = mul(rat(1, 2), add(num(1), c2));
            const Ex g = expand(mul(pow(s, num(m / 2)), pow(c, num(n / 2))));
            say("sin² = (1 − cos 2u)/2 and cos² = (1 + cos 2u)/2", rel("=", f, g));
            return run(g);
        }
        if ((m + n) % 2 == 0 && n < 0) {  // u = tan
            const QString u = "\x01u";
            const Ex U = sym(u);
            // sin^m cos^n dx = u^m (1+u^2)^(-(m+n)/2 - 1) du
            const Ex g = mul(pow(U, num(m)), pow(add(num(1), pow(U, num(2))), num(-(m + n) / 2 - 1)));
            Integrator in{u, nullptr};
            const Ex r = in.run(expand(g));
            if (!r) return nullptr;
            const Ex out = mul(k, subs(r, U, T));
            say("Substituted u = tan", rel("=", unsolved("integral", f, x), out));
            return out;
        }
        return nullptr;
    }

    // square roots of quadratics
    Ex roots(const Ex& f) {
        Ex rest = num(1), rad;
        Rat power;
        const Exs fs = f->k == K::Mul ? f->a : Exs{f};
        for (auto& g : fs) {
            if (g->k == K::Pow && g->a[1]->k == K::Num && g->a[1]->q.den() == Big(2) && !freeOf(g->a[0], x)) {
                if (rad) return nullptr;
                rad = g->a[0];
                power = g->a[1]->q;
            } else {
                rest = mul(rest, g);
            }
        }
        if (!rad) return nullptr;
        Ex a, b, c;
        Exs t;
        if (!quadratic(rad, &a, &b, &c)) return nullptr;
        if (!polynomial(rest, x, &t, 3)) return nullptr;
        const int s = signOf(a);
        if (s != 1 && s != -1) return nullptr;
        const Ex R = sqrt(rad), inner = add(mul({num(2), a, X()}), b);
        const Ex D = sub(mul(b, b), mul({num(4), a, c}));
        auto base = [&]() -> Ex {  // of 1 / sqrt(Q)
            if (s < 0) {
                if (signOf(D) != 1) return nullptr;
                return neg(mul(pow(sqrt(neg(a)), num(-1)), fn("asin", {mul(inner, pow(sqrt(D), num(-1)))})));
            }
            const Ex ra = sqrt(a);
            return mul(pow(ra, num(-1)), ln(fn("abs", {add(inner, mul({num(2), ra, R}))})));
        };
        if (power == Rat(-1, 2) && t.size() <= 2) {
            Ex r = base();
            if (!r) return nullptr;
            if (t.size() == 2) {
                // p x + q
                const Ex p = t[1], q = t[0];
                r = add(mul({p, pow(a, num(-1)), R}), mul(sub(q, mul({p, b, pow(mul(num(2), a), num(-1))})), r));
            } else {
                r = mul(t[0], r);
            }
            say("A known integral with a square root", rel("=", unsolved("integral", f, x), r));
            return r;
        }
        if (power == Rat(1, 2) && t.size() <= 2) {
            const Ex h = base();
            if (!h) return nullptr;
            const Ex main = add(mul({inner, R, pow(mul(num(4), a), num(-1))}), mul({neg(D), pow(mul(num(8), a), num(-1)), h}));
            Ex r;
            if (t.size() == 1) r = mul(t[0], main);
            else r = add(mul({t[1], pow(mul(num(3), a), num(-1)), pow(rad, rat(3, 2))}), mul(sub(t[0], mul({t[1], b, pow(mul(num(2), a), num(-1))})), main));
            say("A known integral with a square root", rel("=", unsolved("integral", f, x), r));
            return r;
        }
        if (power == Rat(-3, 2) && t.size() == 1) {
            // 2 (2ax + b) / ((4ac - b^2) sqrt(Q))
            if (signOf(D) == 0) return nullptr;
            return mul({t[0], num(2), inner, pow(neg(D), num(-1)), pow(rad, rat(-1, 2))});
        }
        return nullptr;
    }

    Ex expTimesTrig(const Ex& f) {
        if (f->k != K::Mul || f->a.size() != 2) return nullptr;
        for (int i = 0; i < 2; ++i) {
            const Ex &p = f->a[i], &q = f->a[1 - i];
            if (p->k != K::Pow || !freeOf(p->a[0], x)) continue;
            Ex a, b, c, d;
            if (!linear(p->a[1], &a, &b) || q->k != K::Fn || (q->name != "sin" && q->name != "cos") || !linear(q->a[0], &c, &d)) continue;
            const Ex k = mul(a, ln(p->a[0])), S = fn("sin", q->a), C = fn("cos", q->a);
            const Ex below = pow(add(mul(k, k), mul(c, c)), num(-1));
            const Ex r = q->name == "sin" ? mul({p, below, sub(mul(k, S), mul(c, C))}) : mul({p, below, add(mul(k, C), mul(c, S))});
            say("Integrated by parts twice, and solved for the integral", rel("=", unsolved("integral", f, x), r));
            return r;
        }
        return nullptr;
    }

    // a polynomial times e^(ax+b) times sines and cosines: by parts until the polynomial is gone
    Ex polyExpTrig(const Ex& f) {
        const Exs fs = f->k == K::Mul ? f->a : Exs{f};
        Exs ps, es;
        Ex k = num(0);
        struct Wave {
            Ex much;
            bool sine;
            Ex angle;
        };
        QVector<Wave> waves;
        bool trig = false;
        for (auto& g : fs) {
            Ex a, b;
            if (g->k == K::Pow && freeOf(g->a[0], x) && linear(g->a[1], &a, &b)) {
                es << g;
                k = add(k, mul(a, ln(g->a[0])));
                continue;
            }
            const Ex base = g->k == K::Pow ? g->a[0] : g, n = g->k == K::Pow ? g->a[1] : num(1);
            if (base->k == K::Fn && (base->name == "sin" || base->name == "cos") && linear(base->a[0], &a, &b) && isInt(n) && n->q.sign() > 0 && n->q.num().fits() && n->q.num().toLong() <= 6) {
                for (int i = 0; i < n->q.num().toLong(); ++i) {
                    const bool sine = base->name == "sin";
                    if (!trig) {
                        waves = {{num(1), sine, base->a[0]}};
                        trig = true;
                        continue;
                    }
                    QVector<Wave> next;
                    const Ex half = rat(1, 2);
                    for (auto& w : std::as_const(waves)) {
                        const Ex s = add(w.angle, base->a[0]), d = sub(w.angle, base->a[0]), m = mul(half, w.much);
                        if (w.sine && sine) next << Wave{m, false, d} << Wave{neg(m), false, s};
                        else if (w.sine) next << Wave{m, true, s} << Wave{m, true, d};
                        else if (sine) next << Wave{m, true, s} << Wave{neg(m), true, d};
                        else next << Wave{m, false, d} << Wave{m, false, s};
                    }
                    if (next.size() > 64) return nullptr;
                    waves = next;
                }
                continue;
            }
            if (Exs c; !polynomial(g, x, &c, 24)) return nullptr;
            ps << g;
        }
        if (!trig && es.isEmpty()) return nullptr;
        const Ex P = expand(mul(ps));
        Exs powers;
        if (!polynomial(P, x, &powers, 24)) return nullptr;
        const int deg = int(powers.size()) - 1;
        // the simpler ones are shown step by step elsewhere
        if (!(deg >= 3 || (deg >= 1 && trig && !es.isEmpty()) || waves.size() > 1)) return nullptr;
        if (waves.size() > 1) {
            Exs l;
            for (auto& w : std::as_const(waves)) l << mul({w.much, fn(w.sine ? "sin" : "cos", {w.angle}), mul(es), mul(ps)});
            say("The product written as a sum", unsolved("integral", add(l), x));
        }
        if (!trig) waves = {{num(1), false, num(0)}};
        Exs out;
        for (auto& w : std::as_const(waves)) {
            const Ex c = trig ? derive(w.angle, x, nullptr) : num(0);
            const Ex D = simplify(add(mul(k, k), mul(c, c)));
            if (zero(D)) {  // the angles took each other away
                const Ex r = run(mul({w.much, fn(w.sine ? "sin" : "cos", {w.angle}), P}));
                if (!r) return nullptr;
                out << r;
                continue;
            }
            const Ex S = trig ? fn("sin", {w.angle}) : num(0), C = trig ? fn("cos", {w.angle}) : num(1), over = pow(D, num(-1));
            Ex a = w.sine ? w.much : num(0), b = w.sine ? num(0) : w.much, p = P;
            bool minus = false;
            for (int i = 0; i <= deg; ++i) {
                tick(20);
                const Ex na = simplify(mul(over, add(mul(k, a), mul(c, b)))), nb = simplify(mul(over, sub(mul(k, b), mul(c, a))));
                a = na;
                b = nb;
                const Ex t = mul(p, add(mul(a, S), mul(b, C)));
                out << (minus ? neg(t) : t);
                minus = !minus;
                p = expand(derive(p, x, nullptr));
            }
        }
        es << expand(add(out));
        const Ex r = mul(es);
        if (deg >= 1) say("By parts again and again: each time the power becomes one less", rel("=", unsolved("integral", f, x), r));
        else say("A known integral", rel("=", unsolved("integral", f, x), r));
        return r;
    }

    void candidates(const Ex& e, Exs* out) const {
        if (freeOf(e, x) || out->size() > 14) return;
        auto offer = [&](const Ex& c) {
            if (freeOf(c, x) || same(c, X())) return;
            for (auto& o : *out)
                if (same(o, c)) return;
            *out << c;
        };
        if (e->k == K::Fn) {
            for (auto& y : e->a) offer(y);
            offer(e);
        }
        if (e->k == K::Pow) {
            offer(e->a[0]);
            offer(e->a[1]);
            if (freeOf(e->a[0], x)) offer(e);
            if (isSym(e->a[0], x) && isInt(e->a[1]) && e->a[1]->q.sign() > 0) offer(e);
        }
        for (auto& y : e->a) candidates(y, out);
    }

    Ex substitution(const Ex& f) {
        if (depth > 5) return nullptr;
        Exs cs;
        candidates(f, &cs);
        if (f->k == K::Mul)  // x^(2n-1) with x^n elsewhere
            for (auto& g : f->a)
                if (isSym(g, x) || (g->k == K::Pow && isSym(g->a[0], x) && isInt(g->a[1]) && g->a[1]->q.sign() > 0)) {
                    const Ex n = g->k == K::Pow ? g->a[1] : num(1);
                    const Ex c = pow(X(), add(n, num(1)));
                    bool have = false;
                    for (auto& o : cs) have = have || same(o, c);
                    if (!have) cs << c;
                }
        std::stable_sort(cs.begin(), cs.end(), [](const Ex& a, const Ex& b) { return size(a) > size(b); });
        for (auto& g : cs) {
            Exs lin;
            if (polynomial(g, x, &lin, 1) && lin.size() == 2 && !(f->k == K::Fn || f->k == K::Pow)) {
                // a linear one only helps in a few cases
                if (lin.size() == 2 && isNum(lin[0], 0)) continue;
            }
            const Ex dg = derive(g, x, nullptr);
            if (isNum(dg, 0)) continue;
            Ex h;
            try {
                h = mul(f, pow(dg, num(-1)));
                if (size(h) < 60) h = together(h);
            } catch (const Error&) {
                continue;
            }
            const QString u = QString("\x01u%1").arg(depth);
            const Ex U = sym(u);
            Ex w = subs(h, g, U);
            if (has(w, x) && g->k == K::Pow && isSym(g->a[0], x) && isInt(g->a[1])) {  // x^4 = (x^2)^2
                const Rat n = g->a[1]->q;
                w = map(w, [&](const Ex& y) {
                    if (y->k == K::Pow && isSym(y->a[0], x) && y->a[1]->k == K::Num && (y->a[1]->q / n).isInt()) return pow(U, num(y->a[1]->q / n));
                    return y;
                });
            }
            if (has(w, x) && g->k == K::Pow && isConst(g->a[0], "e")) {  // e^2x = (e^x)^2
                w = map(w, [&](const Ex& y) {
                    if (y->k == K::Pow && isConst(y->a[0], "e")) {
                        const Ex r = mul(y->a[1], pow(g->a[1], num(-1)));
                        if (isInt(r)) return pow(U, r);
                    }
                    return y;
                });
            }
            if (has(w, x) && polynomial(g, x, &lin, 1) && lin.size() == 2) w = subs(w, X(), mul(sub(U, lin[0]), pow(lin[1], num(-1))));
            if (has(w, x)) {  // x^2 = g - c, and the like
                Exs c2;
                if (polynomial(g, x, &c2, 6) && c2.size() > 2) {
                    bool only = true;
                    for (int i = 1; i + 1 < c2.size(); ++i) only = only && isNum(c2[i], 0);
                    if (only) {
                        const Ex xn = mul(sub(U, c2[0]), pow(c2.last(), num(-1)));
                        const Rat n(c2.size() - 1);
                        w = map(w, [&](const Ex& y) {
                            if (y->k == K::Pow && isSym(y->a[0], x) && y->a[1]->k == K::Num && (y->a[1]->q / n).isInt()) return pow(xn, num(y->a[1]->q / n));
                            return y;
                        });
                    }
                }
            }
            if (has(w, x)) continue;
            if (size(w) > size(f) + 12) continue;
            Integrator in{u, nullptr, depth};
            Ex r = in.run(expand(w));
            if (!r) r = in.run(w);
            if (!r) continue;
            const Ex out = subs(r, U, g);
            say("Substituted u", rel("=", sym("u"), g));
            say("That leaves", rel("=", unsolved("integral", subs(w, U, sym("u")), "u"), subs(r, U, sym("u"))));
            return out;
        }
        return nullptr;
    }

    Ex byParts(const Ex& f) {
        if (depth > 6) return nullptr;
        Exs fs = f->k == K::Mul ? f->a : Exs{f};
        auto kind = [&](const Ex& g) {  // what is taken as u: logarithms first, then inverse functions, powers, ...
            const Ex b = g->k == K::Pow && isInt(g->a[1]) && g->a[1]->q.sign() > 0 ? g->a[0] : g;
            if (isFn(b, "ln")) return 5;
            if (isFn(b, "atan") || isFn(b, "asin") || isFn(b, "acos")) return 4;
            Exs c;
            if (polynomial(g, x, &c, 8)) return 3;
            return 0;
        };
        int best = -1, rank = 0;
        for (int i = 0; i < fs.size(); ++i)
            if (const int k = kind(fs[i]); k > rank) {
                rank = k;
                best = i;
            }
        if (best < 0 || (rank == 3 && fs.size() == 1)) return nullptr;
        // a product of polynomials is one
        Exs us{fs[best]}, vs;
        for (int i = 0; i < fs.size(); ++i) {
            if (i == best) continue;
            if (rank == 3 && kind(fs[i]) == 3) us << fs[i];
            else vs << fs[i];
        }
        const Ex u = mul(us), dv = mul(vs);
        if (rank == 3 && (vs.isEmpty() || freeOf(dv, x))) return nullptr;
        Integrator in{x, nullptr, depth};
        const Ex v = freeOf(dv, x) ? mul(dv, X()) : in.run(dv);
        if (!v) return nullptr;
        const Ex du = simplify(derive(u, x, nullptr));
        const Ex next = simplify(mul(v, du));
        if (size(next) > 3 * size(f) + 30) return nullptr;
        const Ex r = in.run(expand(next));
        if (!r) return nullptr;
        const Ex out = sub(mul(u, v), r);
        say("Integrated by parts: ∫u·v' dx = u·v − ∫u'·v dx, with u", u);
        say("and v'", dv);
        say("That gives", sub(mul(u, v), unsolved("integral", next, x)));
        return out;
    }

    // roots of x or of something linear, and functions of e^x: a new unknown makes them fractions
    Ex rationalising(const Ex& f) {
        if (depth > 4) return nullptr;
        // x^(p/q)
        Ex base;
        qint64 q = 1;
        bool ok = true;
        std::function<void(const Ex&)> look = [&](const Ex& e) {
            if (e->k == K::Pow && e->a[1]->k == K::Num && !e->a[1]->q.isInt() && !freeOf(e->a[0], x)) {
                if (!base) base = e->a[0];
                if (!same(base, e->a[0]) || !e->a[1]->q.den().fits()) ok = false;
                else q = q / std::gcd(q, e->a[1]->q.den().toLong()) * e->a[1]->q.den().toLong();
            }
            for (auto& y : e->a) look(y);
        };
        look(f);
        Ex a, b;
        if (ok && base && q > 1 && q < 13 && linear(base, &a, &b)) {
            const QString u = QString("\x01r%1").arg(depth);
            const Ex U = sym(u);
            const Ex xOf = mul(sub(pow(U, num(q)), b), pow(a, num(-1)));
            Ex w = map(f, [&](const Ex& y) {
                if (y->k == K::Pow && same(y->a[0], base) && y->a[1]->k == K::Num) return pow(U, mul(num(q), y->a[1]));
                return y;
            });
            w = subs(w, X(), xOf);
            w = mul({w, num(q), pow(U, num(q - 1)), pow(a, num(-1))});
            if (!has(w, x)) {
                Integrator in{u, nullptr, depth};
                Ex r = in.run(together(w));
                if (!r) r = in.run(expand(w));
                if (r) {
                    say("Substituted u", rel("=", sym("u"), pow(base, rat(1, q))));
                    return subs(r, U, pow(base, rat(1, q)));
                }
            }
        }
        // e^x
        if (has(f, [&](const Ex& y) { return y->k == K::Pow && isConst(y->a[0], "e") && !freeOf(y->a[1], x); })) {
            const QString u = QString("\x01e%1").arg(depth);
            const Ex U = sym(u);
            Ex w = map(f, [&](const Ex& y) {
                if (y->k == K::Pow && isConst(y->a[0], "e")) {
                    Exs c;
                    if (polynomial(y->a[1], x, &c, 1) && c.size() == 2 && isInt(c[1])) return mul(pow(konst("e"), c[0]), pow(U, c[1]));
                }
                return y;
            });
            if (!has(w, x)) {
                Integrator in{u, nullptr, depth};
                const Ex r = in.run(together(mul(w, pow(U, num(-1)))));
                if (r) {
                    say("Substituted u", rel("=", sym("u"), exp(X())));
                    return subs(r, U, exp(X()));
                }
            }
        }
        return nullptr;
    }
};

// does the derivative give back what was to be integrated?
bool rightIntegral(const Ex& F, const Ex& f, const QString& x) {
    const Ex d = derive(F, x, nullptr);
    const auto names = symbols(add(f, mul(F, sym("\x01q"))));
    int good = 0;
    for (int t = 0; t < 40 && good < 5; ++t) {
        QMap<QString, Cx> at;
        for (int i = 0; i < names.size(); ++i) at[names[i]] = .6137 + .41 * i + .0931 * t * (1 + (i % 2));
        at[x] = t % 2 ? .1731 + .1377 * t : -.2193 - .1127 * t;
        const Cx p = value(d, at), q = value(f, at);
        if (!std::isfinite(p.real()) || !std::isfinite(q.real()) || std::fabs(q.imag()) > 1e-9 || std::fabs(p.imag()) > 1e-7) continue;
        if (std::abs(p - q) > 1e-6 * (1 + std::abs(q))) return false;
        ++good;
    }
    return good >= 2;
}
}  // namespace

Ex integral(const Ex& e, const QString& x, Steps* st) {
    if (e->k == K::Rel || e->k == K::List) throw Error{"This has no integral"};
    const int before = st ? int(st->list.size()) : 0;
    Integrator in{x, st};
    Ex r = in.run(e);
    if (!r || !rightIntegral(r, e, x)) {
        if (st) st->list.resize(before);
        const Ex s = simplify(e);
        if (same(s, e)) return nullptr;
        Integrator again{x, st};
        r = again.run(s);
        if (!r || !rightIntegral(r, e, x)) {
            if (st) st->list.resize(before);
            return nullptr;
        }
    }
    // numbers on their own vanish anyway
    Ex s = simplify(r, false);
    if (!rightIntegral(s, e, x)) s = r;
    if (s->k == K::Add) {
        Exs l;
        for (auto& t : s->a)
            if (!freeOf(t, x)) l << t;
        s = add(l);
    }
    if (st && !same(s, r)) st->say("Simplified", s);
    return s;
}

// ---------------------------------------------------------------- areas, as numbers
static double tanhSinh(const std::function<double(double)>& f, double a, double b, bool* ok, double* error) {
    const double c = (a + b) / 2, h = (b - a) / 2;
    double last = 0, sum = 0;
    *error = HUGE_VAL;
    auto term = [&](double t) {
        const double s = 1.5707963267948966 * std::sinh(t), w = 1.5707963267948966 * std::cosh(t) / (std::cosh(s) * std::cosh(s));
        // how far from the end: more exact than the place itself
        const double d = 1 / (std::exp(std::fabs(s)) * std::cosh(s));
        if (d * h < 1e-300 || w < 1e-300) return 0.0;
        const double p = t < 0 ? a + h * d : b - h * d;
        if (p <= a || p >= b) return 0.0;
        const double v = f(t == 0 ? c : p);
        return std::isfinite(v) ? v * w : 0.0;
    };
    double step = 1;
    for (int k = -4; k <= 4; ++k) sum += term(k);
    last = sum * step * h;
    for (int level = 1; level <= 9; ++level) {
        step /= 2;
        for (int k = -int(4.2 / step); k <= int(4.2 / step); ++k)
            if (k & 1) sum += term(k * step);
        tick(int(8 / step));
        const double now = sum * step * h;
        *error = std::fabs(now - last);
        last = now;
        if (level > 3 && *error < 1e-13 * (1 + std::fabs(now))) break;
    }
    *ok = std::isfinite(last) && *error < 1e-7 * (1 + std::fabs(last));
    return last;
}

double area(const std::function<double(double)>& f, double a, double b, bool* ok) {
    if (a == b) {
        *ok = true;
        return 0;
    }
    if (a > b) return -area(f, b, a, ok);
    double err;
    if (std::isinf(a) && std::isinf(b)) {
        bool o1, o2;
        const double x = area(f, a, 0, &o1), y = area(f, 0, b, &o2);
        *ok = o1 && o2;
        return x + y;
    }
    if (std::isinf(b)) return tanhSinh([&](double t) { const double u = 1 - t; return f(a + t / u) / (u * u); }, 0, 1, ok, &err);
    if (std::isinf(a)) return tanhSinh([&](double t) { const double u = 1 - t; return f(b - t / u) / (u * u); }, 0, 1, ok, &err);
    const double r = tanhSinh(f, a, b, ok, &err);
    if (*ok) return r;
    // in pieces: there may be a corner
    double total = 0;
    bool all = true;
    for (int i = 0; i < 16; ++i) {
        bool o;
        total += tanhSinh(f, a + (b - a) * i / 16, a + (b - a) * (i + 1) / 16, &o, &err);
        all = all && o;
    }
    *ok = all;
    return total;
}

Definite integral(const Ex& e, const QString& x, const Ex& from, const Ex& to, Steps* st) {
    Definite d;
    const double a = realValue(from), b = realValue(to);
    const Ex F = integral(e, x, st);
    auto f = [&](double v) { return realValue(e, {{x, v}}); };
    const bool numbers = symbols(e).size() <= 1 && !std::isnan(a) && !std::isnan(b);
    if (!numbers) {
        if (!F) return d;
        d.exact = simplify(sub(subs(F, sym(x), to), subs(F, sym(x), from)));
        if (st) st->say("The upper limit put in, minus the lower one", d.exact);
        d.known = true;
        return d;
    }
    // where it isn't defined, between the limits
    QVector<double> bad;
    {
        Ex top, bottom;
        fraction(together(e), &top, &bottom);
        Poly p;
        const double lo = std::min(a, b), hi = std::max(a, b);
        if (polynomial(bottom, x, &p))
            for (double r : realRoots(p))
                if (r > lo + 1e-12 && r < hi - 1e-12) bad << r;
        if (bad.isEmpty() && std::isfinite(lo) && std::isfinite(hi)) {
            // poles of other kinds: the size shoots up and the sign changes, or it has no value
            double last = std::nan("");
            for (int i = 1; i < 800; ++i) {
                const double p0 = lo + (hi - lo) * i / 800.0, v = f(p0);
                if (std::isfinite(last) && std::isfinite(v) && std::fabs(v) > 40 && std::fabs(last) > 40 && (v > 0) != (last > 0)) bad << p0;
                last = v;
            }
        }
    }
    if (!bad.isEmpty()) {
        if (F)
            for (double r : bad)
                for (int s : {-1, 1}) {
                    const double v1 = realValue(F, {{x, r + s * 1e-7}}), v2 = realValue(F, {{x, r + s * 1e-11}});
                    if (std::isfinite(v1) && std::isfinite(v2) && std::fabs(v2 - v1) > 1) {
                        d.diverges = true;
                        return d;
                    }
                }
        else {
            d.diverges = true;
            return d;
        }
    }
    QVector<double> cuts{a};
    for (double r : bad) cuts << r;
    cuts << b;
    bool ok = true;
    double n = 0;
    for (int i = 0; i + 1 < cuts.size(); ++i) {
        bool o = false;
        n += area(f, cuts[i], cuts[i + 1], &o);
        ok = ok && o;
    }
    if (!F && std::isinf(a) != std::isinf(b) ? a == 0 || b == 0 : std::isinf(a) && std::isinf(b) && a < b) {
        // the bell: c e^(-p x²)
        Ex c, rest;
        split(e, &c, &rest);
        Exs k;
        if (!F && rest->k == K::Pow && isConst(rest->a[0], "e") && polynomial(rest->a[1], x, &k, 2) && k.size() == 3 && realValue(k[2]) < 0 && (isNum(k[1], 0) || std::isinf(a) == std::isinf(b))) {
            const Ex whole = mul({c, sqrt(div(konst("pi"), neg(k[2]))), exp(sub(k[0], div(mul(k[1], k[1]), mul(num(4), k[2]))))});
            const Ex r = simplify(std::isinf(a) && std::isinf(b) ? whole : mul(rat(b > a ? 1 : -1, 2), whole));
            if (std::fabs(realValue(r) - n) < 1e-6 * (1 + std::fabs(n))) {
                d.exact = r;
                d.number = realValue(r);
                d.known = true;
                if (st) st->say("The area under the bell curve is known", r);
                return d;
            }
        }
    }
    if (F) {
        try {
            auto put = [&](const Ex& v, int side) -> Ex {
                if (!isConst(v, "inf") && !(v->k == K::Mul)) {
                    try {
                        const Ex r = subs(F, sym(x), v);
                        if (std::isfinite(realValue(r))) return r;
                    } catch (const Error&) {
                    }
                }
                const auto l = limit(F, x, v, side);
                return l.value;
            };
            const Ex up = put(to, a < b ? -1 : 1), low = put(from, a < b ? 1 : -1);
            if (up && low) {
                const bool infinite = has(up, [](const Ex& y) { return isConst(y, "inf"); }) || has(low, [](const Ex& y) { return isConst(y, "inf"); });
                if (infinite) {
                    d.diverges = true;
                    return d;
                }
                const Ex r = simplify(sub(up, low));
                const double v = realValue(r);
                if (std::isfinite(v) && (!ok || std::fabs(v - n) < 1e-6 * (1 + std::fabs(n)))) {
                    d.exact = r;
                    d.number = v;
                    d.known = true;
                    if (st) st->say("The upper limit put in, minus the lower one", rel("=", sub(up, low), r));
                    return d;
                }
            }
        } catch (const Error&) {
        }
    }
    if (ok) {
        d.number = n;
        d.known = true;
    } else if (!std::isfinite(a) || !std::isfinite(b)) {
        d.diverges = true;
    }
    return d;
}

// ---------------------------------------------------------------- limits
namespace {
// coming closer to it
bool approach(const Ex& e, const QString& x, double to, int side, double* out, bool* infinite) {
    QVector<double> v;
    for (int i = 0; i < 7; ++i) {
        const double h = std::pow(10.0, -2.0 - .5 * i);
        const double p = std::isinf(to) ? (to > 0 ? 1 / h : -1 / h) : to + side * h;
        v << realValue(e, {{x, p}});
    }
    *infinite = false;
    int good = 0;
    for (double y : v) good += std::isfinite(y);
    if (good < 6) {
        if (std::isinf(v.last())) {
            *infinite = true;
            *out = v.last();
            return true;
        }
        return false;
    }
    // growing without end
    if (std::fabs(v[6]) > 1.5 * std::fabs(v[4]) && std::fabs(v[4]) > 1.5 * std::fabs(v[2]) && std::fabs(v[6]) > 50) {
        *infinite = true;
        *out = v[6] > 0 ? HUGE_VAL : -HUGE_VAL;
        return true;
    }
    if (std::fabs(v[6] - v[5]) > 1e-2 * (1 + std::fabs(v[6]))) return false;
    // the differences shrink evenly: go on to where they lead
    const double d1 = v[5] - v[4], d2 = v[6] - v[5];
    double r = v[6];
    if (std::fabs(d1 - d2) > 1e-14) {
        const double q = v[6] - d2 * d2 / (d2 - d1);
        if (std::isfinite(q) && std::fabs(q - v[6]) < 10 * std::fabs(d2) + 1e-9) r = q;
    }
    *out = r;
    return std::fabs(v[6] - r) < 1e-2 * (1 + std::fabs(r));
}

Ex limitOf(const Ex& e, const QString& x, const Ex& to, int side, int depth, Steps* st);

Ex put(const Ex& e, const QString& x, const Ex& to) {
    if (isConst(to, "inf") || (to->k == K::Mul && has(to, [](const Ex& y) { return isConst(y, "inf"); }))) return nullptr;
    try {
        const Ex r = subs(e, sym(x), to);
        if (!symbols(r).isEmpty()) return r;
        const Cx v = value(r);
        if (std::isfinite(v.real()) && std::isfinite(v.imag())) return simplify(r);
    } catch (const Error&) {
    }
    return nullptr;
}

Ex limitOf(const Ex& e, const QString& x, const Ex& to, int side, int depth, Steps* st) {
    tick(20);
    if (depth > 7) return nullptr;
    if (freeOf(e, x)) return e;
    if (const Ex r = put(e, x, to)) {
        if (st && depth == 0) st->say("Put in", r);
        return r;
    }
    const bool inf = isConst(to, "inf"), minusInf = to->k == K::Mul && has(to, [](const Ex& y) { return isConst(y, "inf"); });
    const Ex t = together(e);
    if (!same(t, e))
        if (const Ex r = put(t, x, to)) {
            if (st && depth == 0) {
                st->say("Put over one line and shortened", t);
                st->say("Put in", r);
            }
            return r;
        }
    Ex top, bottom;
    fraction(t, &top, &bottom);
    Poly p, q;
    if ((inf || minusInf) && polynomial(top, x, &p) && polynomial(bottom, x, &q) && !q.isEmpty()) {
        if (st && depth == 0) st->say("At infinity only the highest powers count", mul(fromPoly(Poly(p).mid(std::max(0, degree(p))), pow(sym(x), num(0))), num(1)) ? div(mul(num(p.isEmpty() ? Rat(0) : p.last()), pow(sym(x), num(std::max(0, degree(p))))), mul(num(q.last()), pow(sym(x), num(degree(q))))) : nullptr);
        if (degree(p) < degree(q)) return num(0);
        const Rat k = p.last() / q.last();
        if (degree(p) == degree(q)) return num(k);
        const bool odd = (degree(p) - degree(q)) % 2;
        const bool minus = (k.sign() < 0) != (minusInf && odd);
        return minus ? neg(konst("inf")) : konst("inf");
    }
    if (e->k == K::Add) {
        Exs l;
        int infs = 0;
        bool ok = true;
        for (auto& y : e->a) {
            const Ex r = limitOf(y, x, to, side, depth + 1, nullptr);
            if (!r) {
                ok = false;
                break;
            }
            infs += has(r, [](const Ex& z) { return isConst(z, "inf"); });
            l << r;
        }
        if (ok && infs == 0) return simplify(add(l));
        if (ok && infs == 1) {
            for (auto& r : l)
                if (has(r, [](const Ex& z) { return isConst(z, "inf"); })) return r;
        }
    }
    // powers: e^(limit of the exponent times the logarithm)
    if (e->k == K::Pow && !freeOf(e->a[1], x)) {
        const Ex inner = isConst(e->a[0], "e") ? e->a[1] : mul(e->a[1], ln(e->a[0]));
        const Ex r = limitOf(inner, x, to, side, depth + 1, nullptr);
        if (r) {
            if (st && depth == 0) st->say("The limit of the logarithm", r);
            if (isConst(r, "inf")) return r;
            if (has(r, [](const Ex& z) { return isConst(z, "inf"); })) return num(0);
            return exp(r);
        }
    }
    // functions that are continuous
    if (e->k == K::Fn && e->a.size() == 1) {
        const Ex r = limitOf(e->a[0], x, to, side, depth + 1, nullptr);
        if (r && !has(r, [](const Ex& z) { return isConst(z, "inf"); })) {
            try {
                const Ex v = fn(e->name, {r});
                if (std::isfinite(realValue(v))) return simplify(v);
            } catch (const Error&) {
            }
        }
        if (r && e->name == "ln") {
            if (isConst(r, "inf")) return r;
            if (isNum(r, 0)) return neg(konst("inf"));
        }
        if (r && e->name == "atan" && has(r, [](const Ex& z) { return isConst(z, "inf"); })) return isConst(r, "inf") ? mul(rat(1, 2), konst("pi")) : mul(rat(-1, 2), konst("pi"));
        if (r && e->name == "abs" && has(r, [](const Ex& z) { return isConst(z, "inf"); })) return konst("inf");
    }
    // de l'Hopital
    Ex a = top, b = bottom;
    if (isNum(bottom, 1) && e->k == K::Mul) {  // 0 * inf
        Exs small, large;
        for (auto& f : e->a) {
            const Ex r = limitOf(f, x, to, side, depth + 1, nullptr);
            if (!r) return nullptr;
            if (has(r, [](const Ex& z) { return isConst(z, "inf"); })) large << f;
            else small << f;
        }
        if (large.isEmpty()) {
            Exs l;
            for (auto& f : e->a) l << limitOf(f, x, to, side, depth + 1, nullptr);
            return simplify(mul(l));
        }
        const Ex s = limitOf(mul(small), x, to, side, depth + 1, nullptr);
        if (s && !isNum(s, 0) && large.size() == 1) {
            const Ex l = limitOf(large[0], x, to, side, depth + 1, nullptr);
            const double sv = realValue(s);
            if (!l || std::isnan(sv)) return nullptr;
            return (sv < 0) != !isConst(l, "inf") ? neg(konst("inf")) : konst("inf");
        }
        // the logarithm stays above
        bool logAbove = false;
        for (auto& f : large) logAbove = logAbove || has(f, [](const Ex& z) { return isFn(z, "ln"); });
        if (logAbove) {
            a = mul(large);
            b = pow(mul(small), num(-1));
        } else {
            a = mul(small);
            b = pow(mul(large), num(-1));
        }
    }
    if (freeOf(b, x)) return nullptr;
    const Ex la = limitOf(a, x, to, side, depth + 1, nullptr), lb = limitOf(b, x, to, side, depth + 1, nullptr);
    if (!la || !lb) return nullptr;
    const bool ia = has(la, [](const Ex& z) { return isConst(z, "inf"); }), ib = has(lb, [](const Ex& z) { return isConst(z, "inf"); });
    if (ib && !ia) return num(0);
    if (isNum(lb, 0) && !isNum(la, 0)) {  // it grows without end; which way?
        const double t0 = realValue(to);
        auto sign = [&](int s) {
            double v = 0;
            for (double h : {1e-5, 1e-7}) {
                v = realValue(div(a, b), {{x, std::isinf(t0) ? (t0 > 0 ? 1 / h : -1 / h) : t0 + s * h}});
                if (!std::isfinite(v) || std::fabs(v) < 10) return 0;
            }
            return v > 0 ? 1 : -1;
        };
        const int r = side >= 0 ? sign(1) : 0, l = side <= 0 ? sign(-1) : 0;
        const int w = side ? r + l : r == l ? r : 0;
        if (w) return w > 0 ? konst("inf") : neg(konst("inf"));
        return nullptr;
    }
    if (!ib && !isNum(lb, 0) && !ia) return simplify(div(la, lb));
    if ((isNum(la, 0) && isNum(lb, 0)) || (ia && ib)) {
        const Ex da = simplify(derive(a, x, nullptr)), db = simplify(derive(b, x, nullptr));
        if (isNum(db, 0)) return nullptr;
        if (st && depth <= 2) st->say("De l'Hôpital's rule: above and below are replaced by their derivatives", div(da, db));
        const Ex next = size(da) + size(db) < 80 ? simplify(div(da, db)) : div(da, db);
        return limitOf(next, x, to, side, depth + 1, st);
    }
    return nullptr;
}
}  // namespace

Limit limit(const Ex& e, const QString& x, const Ex& to, int side, Steps* st) {
    Limit out;
    const double at = realValue(to);
    Ex v;
    const int before = st ? int(st->list.size()) : 0;
    try {
        v = limitOf(e, x, to, side, 0, st);
    } catch (const Error&) {
    }
    const bool numbers = symbols(e).size() <= 1 && !std::isnan(at);
    if (!numbers) {
        out.value = v;
        return out;
    }
    auto from = [&](int s, double* r, bool* inf) { return approach(e, x, at, s, r, inf); };
    auto fits = [](const Ex& w, double r, bool inf) {
        const bool wi = has(w, [](const Ex& z) { return isConst(z, "inf"); });
        if (wi || inf) return wi && inf && (isConst(w, "inf") == (r > 0));
        const double d = realValue(w);
        return std::isfinite(d) && std::fabs(d - r) < 2e-2 * (1 + std::fabs(r));
    };
    auto asEx = [](double r, bool inf) {
        if (inf) return r > 0 ? konst("inf") : neg(konst("inf"));
        const double n = std::round(r);
        return std::fabs(r - n) < 1e-7 ? num(qint64(n)) : real(r);
    };
    if (std::isinf(at) || side != 0) {
        double r;
        bool inf;
        const bool ok = from(side ? side : 1, &r, &inf);
        if (v && (!ok || fits(v, r, inf))) {
            out.value = v;
            return out;
        }
        if (st) st->list.resize(before);
        if (ok) {
            out.value = asEx(r, inf);
            out.number = true;
        }
        return out;
    }
    double l, r;
    bool li, ri;
    const bool ol = from(-1, &l, &li), okr = from(1, &r, &ri);
    if (v && ol && okr && fits(v, l, li) && fits(v, r, ri)) {
        out.value = v;
        return out;
    }
    if (v && !ol && !okr) {
        out.value = v;
        return out;
    }
    if (st) st->list.resize(before);
    if (ol && okr) {
        const bool agree = li == ri && (li ? (l > 0) == (r > 0) : std::fabs(l - r) < 1e-3 * (1 + std::fabs(l)));
        if (agree) {
            out.value = asEx(li ? l : (l + r) / 2, li);
            out.number = true;
        } else {
            out.none = true;
            auto one = [&](int s, double w, bool inf) {
                Ex y;
                try {
                    y = limitOf(e, x, to, s, 0, nullptr);
                } catch (const Error&) {
                }
                return y && fits(y, w, inf) ? y : asEx(w, inf);
            };
            out.left = one(-1, l, li);
            out.right = one(1, r, ri);
        }
    } else if (ol != okr && v) {  // only there from one side
        if (fits(v, ol ? l : r, ol ? li : ri)) out.value = v;
    }
    return out;
}

Ex taylor(const Ex& e, const QString& x, const Ex& at, int order) {
    Exs l;
    Ex d = e;
    Big f(1);
    for (int n = 0; n <= order; ++n) {
        if (n) {
            d = derivative(d, x);
            f = f * Big(n);
        }
        const Ex c = subs(d, sym(x), at);
        l << mul({c, num(Rat(Big(1), f)), pow(sub(sym(x), at), num(n))});
    }
    return add(l);
}
}  // namespace cas
