#include "expr.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace cas {
namespace {
Ex node(K k, const QString& name, const Exs& a = {}) {
    auto n = std::make_shared<Node>();
    n->k = k;
    n->name = name;
    n->a = a;
    return n;
}
const Ex ZERO = [] {
    auto n = std::make_shared<Node>();
    n->k = K::Num;
    return Ex(n);
}();
const Ex ONE = [] {
    auto n = std::make_shared<Node>();
    n->k = K::Num;
    n->q = Rat(1);
    return Ex(n);
}();
const double PI = 3.14159265358979323846;

Ex numberSum(const Ex& a, const Ex& b) {
    if (a->k == K::Num && b->k == K::Num) return num(a->q + b->q);
    return real((a->k == K::Num ? a->q.toDouble() : a->d) + (b->k == K::Num ? b->q.toDouble() : b->d));
}
Ex numberProduct(const Ex& a, const Ex& b) {
    if (isNum(a, 0) || isNum(b, 0)) return ZERO;
    if (a->k == K::Num && b->k == K::Num) return num(a->q * b->q);
    return real((a->k == K::Num ? a->q.toDouble() : a->d) * (b->k == K::Num ? b->q.toDouble() : b->d));
}
bool number(const Ex& e) { return e->k == K::Num || e->k == K::Real; }
double dbl(const Ex& e) { return e->k == K::Num ? e->q.toDouble() : e->d; }
}  // namespace

Ex num(const Rat& q) {
    if (q.isZero()) return ZERO;
    if (q.isOne()) return ONE;
    auto n = std::make_shared<Node>();
    n->k = K::Num;
    n->q = q;
    return n;
}

Ex real(double d) {
    auto n = std::make_shared<Node>();
    n->k = K::Real;
    n->d = d;
    return n;
}

Ex konst(const QString& name) { return node(K::Const, name); }
Ex sym(const QString& name) { return node(K::Sym, name); }
Ex unit(const QString& name) { return node(K::Unit, name); }
Ex rel(const QString& op, const Ex& l, const Ex& r) { return node(K::Rel, op, {l, r}); }
Ex list(const Exs& items) { return node(K::List, {}, items); }
Ex neg(const Ex& a) { return mul(num(-1), a); }
Ex sub(const Ex& a, const Ex& b) { return add(a, neg(b)); }
Ex div(const Ex& a, const Ex& b) { return mul(a, pow(b, num(-1))); }
Ex sqrt(const Ex& a) { return pow(a, num(Rat(1, 2))); }
Ex exp(const Ex& a) { return pow(konst("e"), a); }
Ex ln(const Ex& a) { return fn("ln", {a}); }

bool isNum(const Ex& e) { return e->k == K::Num; }
bool isNum(const Ex& e, qint64 v) { return e->k == K::Num && e->q.isInt() && e->q.num().fits() && e->q.num().toLong() == v; }
bool isInt(const Ex& e) { return e->k == K::Num && e->q.isInt(); }
bool isConst(const Ex& e, const char* name) { return e->k == K::Const && e->name == QLatin1String(name); }
bool isFn(const Ex& e, const char* name) { return e->k == K::Fn && e->name == QLatin1String(name); }
bool isSym(const Ex& e, const QString& name) { return e->k == K::Sym && e->name == name; }

int compare(const Ex& a, const Ex& b) {
    if (a == b) return 0;
    if (a->k != b->k) return int(a->k) < int(b->k) ? -1 : 1;
    switch (a->k) {
    case K::Num: return Rat::cmp(a->q, b->q);
    case K::Real: return a->d < b->d ? -1 : a->d > b->d ? 1 : 0;
    case K::Const:
    case K::Sym:
    case K::Unit: return QString::compare(a->name, b->name);
    default: break;
    }
    if (const int c = QString::compare(a->name, b->name)) return c;
    if (a->a.size() != b->a.size()) return a->a.size() < b->a.size() ? -1 : 1;
    for (int i = 0; i < a->a.size(); ++i)
        if (const int c = compare(a->a[i], b->a[i])) return c;
    return 0;
}

void split(const Ex& t, Ex* number_, Ex* rest) {
    if (number(t)) {
        *number_ = t;
        *rest = ONE;
        return;
    }
    if (t->k == K::Mul && number(t->a[0])) {
        *number_ = t->a[0];
        if (t->a.size() == 2) {
            *rest = t->a[1];
        } else {
            *rest = node(K::Mul, {}, t->a.mid(1));
        }
        return;
    }
    *number_ = ONE;
    *rest = t;
}

// ---------------------------------------------------------------- sums
Ex add(Exs in) {
    tick(in.size());
    Ex c = ZERO;
    std::map<Ex, Ex, Less> terms;
    std::function<void(const Ex&)> put = [&](const Ex& t) {
        if (t->k == K::Add) {
            for (auto& x : t->a) put(x);
            return;
        }
        if (t->k == K::Rel || t->k == K::List) throw Error{"This can't be added"};
        if (number(t)) {
            c = numberSum(c, t);
            return;
        }
        Ex n, r;
        split(t, &n, &r);
        auto it = terms.find(r);
        if (it == terms.end()) terms.emplace(r, n);
        else it->second = numberSum(it->second, n);
    };
    for (auto& t : in) put(t);
    Exs out;
    for (auto& [r, n] : terms) {
        if (isNum(n, 0) || (n->k == K::Real && n->d == 0)) continue;
        if (isConst(r, "inf")) {
            // infinity swallows what is finite
        }
        if (isNum(n, 1)) out << r;
        else if (r->k == K::Mul) {
            Exs a{n};
            a += r->a;
            out << node(K::Mul, {}, a);
        } else {
            out << node(K::Mul, {}, {n, r});
        }
    }
    if (out.isEmpty()) return c;
    if (!isNum(c, 0) && !(c->k == K::Real && c->d == 0)) out.prepend(c);
    if (out.size() == 1) return out[0];
    std::sort(out.begin(), out.end(), Less());
    return node(K::Add, {}, out);
}

// ---------------------------------------------------------------- products
namespace {
// n^(1/k) of whole numbers, taken apart: outside * inside^(1/k), as simple as it gets
void rootOf(const Big& n, unsigned k, Big* outside, Big* inside, unsigned* index) {
    *outside = Big(1);
    *index = k;
    bool exact = false;
    const Big r = n.root(k, &exact);
    if (exact) {
        *outside = r;
        *inside = Big(1);
        return;
    }
    QVector<QPair<Big, int>> primes;
    Big rest = n;
    auto take = [&](const Big& p) {
        int e = 0;
        while (true) {
            Big q, m;
            Big::divmod(rest, p, &q, &m);
            if (!m.isZero()) break;
            rest = q;
            ++e;
        }
        if (e) primes.append({p, e});
    };
    for (qint64 p = 2; p < 20000 && !rest.isOne(); p += p == 2 ? 1 : 2) {
        tick(1);
        if (p > 3 && (p % 3 == 0 || (p > 5 && p % 5 == 0))) continue;
        if (rest.bits() <= 30 && p * p > rest.toLong()) break;
        take(Big(p));
    }
    if (!rest.isOne()) {
        // what is left has only large factors: perhaps a power of one
        bool done = false;
        for (unsigned j = std::min(6u, k); j >= 2 && !done; --j) {
            bool ex = false;
            const Big s = rest.root(j, &ex);
            if (ex) {
                primes.append({s, int(j)});
                done = true;
            }
        }
        if (!done) primes.append({rest, 1});
    }
    int g = int(k);
    for (auto& [p, e] : primes) {
        *outside = *outside * p.pow(unsigned(e) / k);
        e %= int(k);
        if (e) g = int(Big::gcd(Big(g), Big(e)).toLong());
    }
    *inside = Big(1);
    for (auto& [p, e] : primes)
        if (e) *inside = *inside * p.pow(unsigned(e / g));
    *index = inside->isOne() ? 1 : k / unsigned(g);
}

// a positive fraction to a fractional power
Ex numberPower(const Rat& b, const Rat& e) {
    const Big whole = e.floor();
    const Rat part = e - Rat(whole);
    if (!whole.fits() || !part.den().fits() || part.den().toLong() > 64) return node(K::Pow, {}, {num(b), num(e)});
    Ex out = num(b.pow(whole.toLong()));
    if (part.isZero()) return out;
    const unsigned p = unsigned(part.num().toLong()), k = unsigned(part.den().toLong());
    // (n/d)^(p/k) = (n^p * d^(k-p))^(1/k) / d
    const Big inner = b.num().pow(p) * (b.den().isOne() ? Big(1) : b.den().pow(k - p));
    Big o, i;
    unsigned idx;
    rootOf(inner, k, &o, &i, &idx);
    const Rat factor = Rat(o, b.den());
    if (i.isOne()) return numberProduct(out, num(factor));
    const Ex root = node(K::Pow, {}, {num(Rat(i)), num(Rat(1, qint64(idx)))});
    const Ex f = numberProduct(out, num(factor));
    return isNum(f, 1) ? root : node(K::Mul, {}, {f, root});
}
}  // namespace

Ex mul(Exs in) {
    tick(in.size());
    Ex c = ONE;
    std::map<Ex, Ex, Less> powers;  // base, exponent
    std::map<Ex, Rat, Less> roots;  // exponent, product of what is under it
    QVector<Ex> todo;
    for (auto& f : in) todo << f;
    int guard = 0;
    for (int i = 0; i < todo.size(); ++i) {
        if (++guard > 20000) throw Stop();
        const Ex f = todo[i];
        if (f->k == K::Mul) {
            for (auto& x : f->a) todo << x;
            continue;
        }
        if (f->k == K::Rel || f->k == K::List) throw Error{"This can't be multiplied"};
        if (number(f)) {
            c = numberProduct(c, f);
            continue;
        }
        Ex b = f, e = ONE;
        if (f->k == K::Pow) {
            b = f->a[0];
            e = f->a[1];
        }
        if (b->k == K::Num && e->k == K::Num && b->q.sign() > 0) {
            auto it = roots.find(e);
            if (it == roots.end()) roots.emplace(e, b->q);
            else it->second = it->second * b->q;
            continue;
        }
        auto it = powers.find(b);
        if (it == powers.end()) powers.emplace(b, e);
        else it->second = add(it->second, e);
    }
    if (isNum(c, 0)) return c;
    Exs out;
    auto keep = [&](const Ex& p) {  // what came out of putting powers together
        Exs l = p->k == K::Mul ? p->a : Exs{p};
        for (auto& x : l) {
            if (number(x)) c = numberProduct(c, x);
            else out << x;
        }
    };
    for (auto& [e, b] : roots) keep(numberPower(b, e->q));
    for (auto& [b, e] : powers) {
        if (isNum(e, 1)) out << b;
        else keep(pow(b, e));
    }
    if (isNum(c, 0)) return c;
    if (c->k == K::Real) {  // not exact any more: numbers become one
        Exs rest;
        for (auto& x : out) {
            bool plain = x->k == K::Const && x->name != "i" && x->name != "inf";
            if (x->k == K::Pow && x->a[0]->k == K::Num && x->a[1]->k == K::Num) plain = true;
            if (plain) c = real(c->d * value(x).real());
            else rest << x;
        }
        out = rest;
    }
    // powers may have left several of one kind behind
    std::sort(out.begin(), out.end(), Less());
    bool again = false;
    for (int i = 0; i + 1 < out.size() && !again; ++i) {
        const Ex &x = out[i], &y = out[i + 1];
        const Ex bx = x->k == K::Pow ? x->a[0] : x, by = y->k == K::Pow ? y->a[0] : y;
        again = same(bx, by);
    }
    int numeric = 0;
    for (auto& x : out) numeric += x->k == K::Pow && x->a[0]->k == K::Num && x->a[1]->k == K::Num && x->a[0]->q.sign() > 0;
    if (!again && numeric > 1) {
        std::map<Ex, int, Less> seen;
        for (auto& x : out)
            if (x->k == K::Pow && x->a[0]->k == K::Num && x->a[1]->k == K::Num && ++seen[x->a[1]] > 1) again = true;
    }
    if (again) {
        out.prepend(c);
        return mul(out);
    }
    if (out.isEmpty()) return c;
    // a number times a sum: the number goes in
    if (out.size() == 1 && out[0]->k == K::Add && c->k == K::Num && !isNum(c, 1)) {
        bool flat = true;
        for (auto& x : out[0]->a) flat = flat && x->k != K::Add;
        if (flat) {
            Exs l;
            for (auto& x : out[0]->a) l << mul(c, x);
            return add(l);
        }
    }
    if (!isNum(c, 1)) out.prepend(c);
    if (out.size() == 1) return out[0];
    return node(K::Mul, {}, out);
}

// ---------------------------------------------------------------- powers
Ex pow(const Ex& b, const Ex& e) {
    tick();
    if (b->k == K::Rel || e->k == K::Rel || b->k == K::List || e->k == K::List) throw Error{"This can't be a power"};
    if (isNum(e, 0)) return ONE;
    if (isNum(e, 1)) return b;
    if (isNum(b, 1)) return ONE;
    if (isNum(b, 0)) {
        if (number(e)) {
            if (dbl(e) > 0) return ZERO;
            throw Error{"Division by zero"};
        }
        return node(K::Pow, {}, {b, e});
    }
    if (b->k == K::Num && e->k == K::Num) {
        if (e->q.isInt()) {
            if (!e->q.num().fits()) return node(K::Pow, {}, {b, e});
            const qint64 n = e->q.num().toLong();
            const qint64 bits = std::max(b->q.num().bits(), b->q.den().bits());
            if (qAbs(n) > 100'000 || bits * qAbs(n) > 100'000) return node(K::Pow, {}, {b, e});
            return num(b->q.pow(n));
        }
        if (b->q.sign() > 0) return numberPower(b->q, e->q);
        // a root of a negative number
        if (e->q.den() == Big(2)) {
            const Ex r = numberPower(-b->q, e->q);
            const Big p = e->q.num();
            return mul(r, pow(konst("i"), num(Rat(p))));
        }
        if (!e->q.den().isEven()) {  // the real one
            const Ex r = numberPower(-b->q, e->q);
            return e->q.num().isEven() ? r : neg(r);
        }
        return node(K::Pow, {}, {b, e});
    }
    if (number(b) && number(e)) {
        const double x = dbl(b), y = dbl(e), v = std::pow(x, y);
        if (!std::isnan(v)) return real(v);
        const Cx z = std::pow(Cx(x, 0), y);
        return add(real(z.real()), mul(real(z.imag()), konst("i")));
    }
    if (e->k == K::Real && b->k == K::Const && b->name != "i" && b->name != "inf") return real(std::pow(value(b).real(), e->d));
    if (isConst(b, "i") && isInt(e) && e->q.num().fits()) {
        switch (((e->q.num().toLong() % 4) + 4) % 4) {
        case 0: return ONE;
        case 1: return b;
        case 2: return num(-1);
        default: return neg(b);
        }
    }
    if (isConst(b, "inf") && number(e)) return dbl(e) > 0 ? b : ZERO;
    if (isConst(b, "e")) {
        if (isFn(e, "ln")) return e->a[0];
        if (e->k == K::Mul) {  // e^(k ln x) = x^k
            for (int i = 0; i < e->a.size(); ++i)
                if (isFn(e->a[i], "ln")) {
                    Exs rest = e->a;
                    rest.removeAt(i);
                    const Ex k = mul(rest);
                    if (!has(k, [](const Ex& x) { return isFn(x, "ln"); })) return pow(e->a[i]->a[0], k);
                }
            // e^(i pi q)
            Ex c, r;
            split(e, &c, &r);
            if (c->k == K::Num && r->k == K::Mul && r->a.size() == 2 && isConst(r->a[0], "i") && isConst(r->a[1], "pi")) {
                const Ex angle = mul(c, konst("pi")), co = fn("cos", {angle}), si = fn("sin", {angle});
                if (co->k != K::Fn && si->k != K::Fn) return add(co, mul(si, konst("i")));
            }
        }
    }
    if (b->k == K::Pow) {
        const Ex &x = b->a[0], &m = b->a[1];
        const bool positive = x->k == K::Num ? x->q.sign() > 0 : isConst(x, "e") || isConst(x, "pi");
        if (isInt(e) || positive) return pow(x, mul(m, e));
        if (m->k == K::Num && e->k == K::Num) {
            const Rat r = m->q * e->q;
            // the square root of a square is the size of a number
            if (m->q.isInt() && m->q.num().isEven() && !(r.isInt() && r.num().isEven()) && !has(x, [](const Ex& y) { return isConst(y, "i"); })) return pow(fn("abs", {x}), num(r));
            return pow(x, num(r));
        }
    }
    if (b->k == K::Mul) {
        if (isInt(e)) {
            Exs l;
            for (auto& x : b->a) l << pow(x, e);
            return mul(l);
        }
        if (e->k == K::Num) {  // what is surely positive comes out
            Exs in, outer;
            for (auto& x : b->a) {
                const bool positive = (x->k == K::Num && x->q.sign() > 0) || isConst(x, "pi") || isConst(x, "e") || x->k == K::Unit || (x->k == K::Pow && x->a[0]->k == K::Num && x->a[0]->q.sign() > 0) ||
                                      (x->k == K::Pow && isInt(x->a[1]) && x->a[1]->q.num().isEven() && x->a[0]->k != K::Unit) || isFn(x, "abs") || (x->k == K::Pow && x->a[0]->k == K::Unit);
                if (positive) outer << pow(x, e);
                else in << x;
            }
            if (!outer.isEmpty() && !in.isEmpty()) {
                const Ex rest = mul(in);
                // -x under a square root stays there
                outer << (rest->k == K::Mul || rest->k == K::Num ? (rest->k == K::Num ? pow(rest, e) : node(K::Pow, {}, {rest, e})) : pow(rest, e));
                return mul(outer);
            }
            if (in.isEmpty()) return mul(outer);
        }
    }
    if (b->k == K::Unit && e->k == K::Num) return node(K::Pow, {}, {b, e});
    if (e->k == K::Add && b->k != K::Num && !isConst(b, "e")) {
        // x^(n + ...) stays together
    }
    return node(K::Pow, {}, {b, e});
}

// ---------------------------------------------------------------- functions
namespace {
// a multiple of pi: 3/4 for 3 pi / 4
bool piPart(const Ex& e, Rat* q) {
    if (isNum(e, 0)) {
        *q = Rat(0);
        return true;
    }
    if (isConst(e, "pi")) {
        *q = Rat(1);
        return true;
    }
    if (e->k == K::Mul && e->a.size() == 2 && e->a[0]->k == K::Num && isConst(e->a[1], "pi")) {
        *q = e->a[0]->q;
        return true;
    }
    return false;
}

// the sine of q pi, where it is known
Ex sineAt(Rat q) {
    const Rat two(2);
    q = q - two * Rat((q / two).floor());  // 0 <= q < 2
    bool minus = false;
    if (!(q < Rat(1))) {
        q = q - Rat(1);
        minus = true;
    }
    if (Rat(1, 2) < q) q = Rat(1) - q;
    Ex v;
    if (q.isZero()) v = ZERO;
    else if (q == Rat(1, 6)) v = num(Rat(1, 2));
    else if (q == Rat(1, 4)) v = mul(num(Rat(1, 2)), sqrt(num(2)));
    else if (q == Rat(1, 3)) v = mul(num(Rat(1, 2)), sqrt(num(3)));
    else if (q == Rat(1, 2)) v = ONE;
    else if (q == Rat(1, 12)) v = mul(num(Rat(1, 4)), sub(sqrt(num(6)), sqrt(num(2))));
    else if (q == Rat(5, 12)) v = mul(num(Rat(1, 4)), add(sqrt(num(6)), sqrt(num(2))));
    else return nullptr;
    return minus ? neg(v) : v;
}

Big factorial(qint64 n) {
    if (n > 3000) throw Stop();
    Big r(1);
    for (qint64 i = 2; i <= n; ++i) r = r * Big(i);
    return r;
}

Ex inverseAt(const Ex& x, bool sine) {  // arcsin and arccos of what is known
    for (const Rat& q : {Rat(0), Rat(1, 6), Rat(1, 4), Rat(1, 3), Rat(1, 2)}) {
        const Ex s = sineAt(q);
        for (int sign : {1, -1}) {
            if (!same(sign > 0 ? s : neg(s), x)) continue;
            const Rat angle = sine ? (sign > 0 ? q : -q) : Rat(1, 2) - (sign > 0 ? q : -q);
            return mul(num(angle), konst("pi"));
        }
    }
    return nullptr;
}

bool negative(const Ex& e) {  // begins with a minus
    if (number(e)) return dbl(e) < 0;
    if (e->k == K::Mul && number(e->a[0])) return dbl(e->a[0]) < 0;
    if (e->k == K::Add) {
        for (auto& x : e->a)
            if (!negative(x)) return false;
        return true;
    }
    return false;
}

const QMap<QString, std::function<double(double)>>& oneArg() {
    static const QMap<QString, std::function<double(double)>> m = {
        {"sin", [](double x) { return std::sin(x); }},     {"cos", [](double x) { return std::cos(x); }},     {"tan", [](double x) { return std::tan(x); }},
        {"asin", [](double x) { return std::asin(x); }},   {"acos", [](double x) { return std::acos(x); }},   {"atan", [](double x) { return std::atan(x); }},
        {"sinh", [](double x) { return std::sinh(x); }},   {"cosh", [](double x) { return std::cosh(x); }},   {"tanh", [](double x) { return std::tanh(x); }},
        {"asinh", [](double x) { return std::asinh(x); }}, {"acosh", [](double x) { return std::acosh(x); }}, {"atanh", [](double x) { return std::atanh(x); }},
        {"ln", [](double x) { return std::log(x); }},      {"abs", [](double x) { return std::fabs(x); }},    {"gamma", [](double x) { return std::tgamma(x); }},
        {"floor", [](double x) { return std::floor(x); }}, {"ceil", [](double x) { return std::ceil(x); }},   {"round", [](double x) { return std::round(x); }},
        {"sign", [](double x) { return double((x > 0) - (x < 0)); }}};
    return m;
}
}  // namespace

Ex fn(const QString& name, const Exs& in) {
    tick();
    Exs a = in;
    if (a.size() == 1) {
        const Ex x = a[0];
        if (name == "sqrt") return sqrt(x);
        if (name == "cbrt") return pow(x, num(Rat(1, 3)));
        if (name == "exp") return exp(x);
        if (name == "log") return div(ln(x), ln(num(10)));
        if (name == "log2") return div(ln(x), ln(num(2)));
        if (name == "sec") return pow(fn("cos", {x}), num(-1));
        if (name == "csc") return pow(fn("sin", {x}), num(-1));
        if (name == "cot") return mul(fn("cos", {x}), pow(fn("sin", {x}), num(-1)));
        if (x->k == K::Real) {
            auto it = oneArg().constFind(name);
            if (it != oneArg().constEnd()) {
                const double v = (*it)(x->d);
                if (!std::isnan(v)) return real(v);
            }
        }
        Rat q;
        if (name == "sin" || name == "cos" || name == "tan") {
            if (piPart(x, &q)) {
                if (name == "tan") {
                    const Ex s = sineAt(q), c = sineAt(q + Rat(1, 2));
                    if (c && isNum(c, 0)) throw Error{"The tangent isn't defined here"};
                    if (s && c) {
                        // sin/cos with roots below the line looks clumsy
                        if (c->k == K::Num || s->k == K::Num || same(s, c) || same(s, neg(c))) {
                            if (same(s, c)) return ONE;
                            if (same(s, neg(c))) return num(-1);
                        }
                        const Rat third = q - Rat(q.floor());
                        if (third == Rat(1, 6)) return div(sqrt(num(3)), num(3));
                        if (third == Rat(1, 3)) return sqrt(num(3));
                        if (third == Rat(2, 3)) return neg(sqrt(num(3)));
                        if (third == Rat(5, 6)) return neg(div(sqrt(num(3)), num(3)));
                        if (third == Rat(1, 12)) return sub(num(2), sqrt(num(3)));
                        if (third == Rat(5, 12)) return add(num(2), sqrt(num(3)));
                        if (third == Rat(7, 12)) return sub(num(-2), sqrt(num(3)));
                        if (third == Rat(11, 12)) return sub(sqrt(num(3)), num(2));
                        return div(s, c);
                    }
                } else if (const Ex v = sineAt(name == "sin" ? q : q + Rat(1, 2))) {
                    return v;
                }
            }
            if (negative(x)) return name == "cos" ? fn(name, {neg(x)}) : neg(fn(name, {neg(x)}));
            if (name == "sin" && isFn(x, "asin")) return x->a[0];
            if (name == "cos" && isFn(x, "acos")) return x->a[0];
            if (name == "tan" && isFn(x, "atan")) return x->a[0];
            if (name == "sin" && isFn(x, "acos")) return sqrt(sub(ONE, pow(x->a[0], num(2))));
            if (name == "cos" && isFn(x, "asin")) return sqrt(sub(ONE, pow(x->a[0], num(2))));
        }
        if (name == "asin" || name == "acos") {
            if (const Ex v = inverseAt(x, name == "asin")) return v;
            if (x->k == K::Num && Rat(1) < x->q.abs()) throw Error{"There is no such angle"};
            if (name == "asin" && negative(x)) return neg(fn("asin", {neg(x)}));
        }
        if (name == "atan") {
            if (isNum(x, 0)) return ZERO;
            const QPair<Ex, Rat> known[] = {{ONE, Rat(1, 4)}, {sqrt(num(3)), Rat(1, 3)}, {div(sqrt(num(3)), num(3)), Rat(1, 6)}};
            for (auto& [v, r] : known) {
                if (same(v, x)) return mul(num(r), konst("pi"));
                if (same(neg(v), x)) return mul(num(-r), konst("pi"));
            }
            if (isConst(x, "inf")) return mul(num(Rat(1, 2)), konst("pi"));
            if (negative(x)) return neg(fn("atan", {neg(x)}));
        }
        if ((name == "sinh" || name == "tanh" || name == "asinh" || name == "atanh") && isNum(x, 0)) return ZERO;
        if (name == "cosh" && isNum(x, 0)) return ONE;
        if (name == "sinh" && negative(x)) return neg(fn(name, {neg(x)}));
        if (name == "cosh" && negative(x)) return fn(name, {neg(x)});
        if (name == "ln") {
            if (isNum(x, 1)) return ZERO;
            if (isNum(x, 0)) throw Error{"The logarithm of zero isn't defined"};
            if (isConst(x, "e")) return ONE;
            if (isConst(x, "inf")) return x;
            if (x->k == K::Pow && isConst(x->a[0], "e")) return x->a[1];
            if (x->k == K::Num && x->q.sign() > 0 && !x->q.isInt() && x->q.num().isOne()) return neg(ln(num(Rat(x->q.den()))));
            if (x->k == K::Pow && x->a[0]->k == K::Num && x->a[1]->k == K::Num) return mul(x->a[1], ln(x->a[0]));
            if (isInt(x) && x->q.sign() > 0 && x->q.num().bits() < 200) {  // ln 8 = 3 ln 2
                for (unsigned k : {7u, 5u, 3u, 2u}) {
                    bool exact = false;
                    const Big r = x->q.num().root(k, &exact);
                    if (exact && !r.isOne()) return mul(num(qint64(k)), ln(num(Rat(r))));
                }
            }
        }
        if (name == "abs") {
            if (x->k == K::Num) return num(x->q.abs());
            if (isFn(x, "abs")) return x;
            if (isConst(x, "pi") || isConst(x, "e")) return x;
            if (x->k == K::Mul && number(x->a[0])) {
                Ex n, r;
                split(x, &n, &r);
                if (!isNum(n, 1)) return mul(fn("abs", {n}), fn("abs", {r}));
            }
            if (x->k == K::Pow && isInt(x->a[1]) && x->a[1]->q.num().isEven()) return x;
            if (x->k == K::Pow && x->a[0]->k == K::Num && x->a[0]->q.sign() > 0) return x;
            if (x->k != K::Sym && symbols(x).isEmpty() && !has(x, [](const Ex& y) { return y->k == K::Unit; })) {
                const Cx v = value(x);
                if (std::isfinite(v.real()) && std::fabs(v.imag()) < 1e-14 * (1 + std::fabs(v.real()))) return v.real() < 0 ? neg(x) : x;
                // the length of a complex number
                if (has(x, [](const Ex& y) { return isConst(y, "i"); })) {
                    const Ex im = x->k == K::Add ? ZERO : x;
                    Exs re, ima;
                    const Exs terms = x->k == K::Add ? x->a : Exs{im};
                    bool good = true;
                    for (auto& t : terms) {
                        if (isConst(t, "i")) ima << ONE;
                        else if (t->k == K::Mul && std::any_of(t->a.begin(), t->a.end(), [](const Ex& y) { return isConst(y, "i"); })) {
                            Exs r;
                            for (auto& y : t->a)
                                if (!isConst(y, "i")) r << y;
                            ima << mul(r);
                        } else if (!has(t, [](const Ex& y) { return isConst(y, "i"); })) re << t;
                        else good = false;
                    }
                    if (good) return sqrt(add(pow(add(re), num(2)), pow(add(ima), num(2))));
                }
            }
            if (negative(x) && x->k != K::Add) return fn("abs", {neg(x)});
        }
        if (x->k == K::Num) {
            if (name == "floor") return num(Rat(x->q.floor()));
            if (name == "ceil") return num(Rat(-((-x->q).floor())));
            if (name == "round") return num(x->q.sign() < 0 ? Rat(-((-x->q + Rat(1, 2)).floor())) : Rat((x->q + Rat(1, 2)).floor()));
            if (name == "sign") return num(x->q.sign());
        }
        if (name == "floor" || name == "ceil" || name == "round" || name == "sign") {
            if (symbols(x).isEmpty()) {
                const double v = realValue(x);
                if (std::isfinite(v) && std::fabs(v) < 1e15) return num(qint64(name == "floor" ? std::floor(v) : name == "ceil" ? std::ceil(v) : name == "round" ? std::round(v) : double((v > 0) - (v < 0))));
            }
        }
        if (name == "factorial") {
            if (isInt(x)) {
                if (x->q.sign() < 0) throw Error{"A negative number has no factorial"};
                if (!x->q.num().fits() || x->q.num().toLong() > 3000) return node(K::Fn, name, a);
                return num(Rat(factorial(x->q.num().toLong())));
            }
            if (number(x)) return real(std::tgamma(dbl(x) + 1));
        }
        if (name == "conj") return map(x, [](const Ex& y) { return isConst(y, "i") ? neg(y) : y; });
        if (name == "re" || name == "im") {
            if (!has(x, [](const Ex& y) { return isConst(y, "i"); })) return name == "re" ? x : ZERO;
            const Ex c = fn("conj", {x});
            return name == "re" ? mul(num(Rat(1, 2)), add(x, c)) : mul({num(Rat(-1, 2)), konst("i"), sub(x, c)});
        }
        if (name == "isprime" && isInt(x) && x->q.num().fits()) {
            const qint64 n = x->q.num().toLong();
            bool p = n > 1;
            for (qint64 k = 2; p && k * k <= n; ++k) {
                tick();
                if (n % k == 0) p = false;
            }
            return num(p ? 1 : 0);
        }
    }
    if (a.size() == 2) {
        if (name == "log") return div(ln(a[1]), ln(a[0]));  // log(base, x)
        if (name == "root") return pow(a[1], pow(a[0], num(-1)));
        if (name == "pow") return pow(a[0], a[1]);
        if (name == "mod" && a[0]->k == K::Num && a[1]->k == K::Num) {
            if (a[1]->q.isZero()) throw Error{"Division by zero"};
            return num(a[0]->q - a[1]->q * Rat((a[0]->q / a[1]->q).floor()));
        }
        if (name == "round" && a[0]->k == K::Num && isInt(a[1]) && a[1]->q.num().fits() && qAbs(a[1]->q.num().toLong()) < 100) {
            const Ex s = num(Rat(10).pow(a[1]->q.num().toLong()));
            return div(fn("round", {mul(a[0], s)}), s);
        }
        if ((name == "ncr" || name == "npr") && isInt(a[0]) && isInt(a[1]) && a[0]->q.num().fits() && a[1]->q.num().fits()) {
            const qint64 n = a[0]->q.num().toLong(), k = a[1]->q.num().toLong();
            if (n < 0 || k < 0 || k > n) return ZERO;
            if (n > 100000) throw Stop();
            Big t(1);
            for (qint64 i = 0; i < k; ++i) t = t * Big(n - i);
            return num(name == "npr" ? Rat(t) : Rat(t, factorial(k)));
        }
        if (name == "atan2") {
            const double y = realValue(a[0]), x = realValue(a[1]);
            if (std::isfinite(x) && std::isfinite(y)) return real(std::atan2(y, x));
        }
    }
    if (!a.isEmpty()) {
        if (a.size() == 1 && a[0]->k == K::List) a = a[0]->a;
        const bool all = std::all_of(a.begin(), a.end(), number);
        if (name == "gcd" || name == "lcm") {
            if (std::all_of(a.begin(), a.end(), isInt)) {
                Big g = a[0]->q.num().abs();
                for (int i = 1; i < a.size(); ++i) {
                    const Big b = a[i]->q.num().abs();
                    if (name == "gcd") g = Big::gcd(g, b);
                    else g = b.isZero() ? Big() : g / Big::gcd(g, b) * b;
                }
                return num(Rat(g));
            }
        }
        if (name == "sum") return add(a);
        if (name == "product") return mul(a);
        if (name == "mean") return div(add(a), num(a.size()));
        if (name == "min" || name == "max") {
            if (all) {
                Ex best = a[0];
                for (auto& x : a)
                    if (name == "min" ? dbl(x) < dbl(best) : dbl(x) > dbl(best)) best = x;
                return best;
            }
        }
        if (all && name == "median") {
            std::sort(a.begin(), a.end(), [](const Ex& x, const Ex& y) { return dbl(x) < dbl(y); });
            const int n = int(a.size());
            return n % 2 ? a[n / 2] : mul(num(Rat(1, 2)), add(a[n / 2 - 1], a[n / 2]));
        }
        if (name == "variance" || name == "stdev" || name == "pvariance" || name == "pstdev") {
            const bool whole = name.startsWith('p');
            if (a.size() < (whole ? 1 : 2)) throw Error{"More numbers are needed for this"};
            const Ex m = fn("mean", a);
            Exs sq;
            for (auto& x : a) sq << pow(sub(x, m), num(2));
            const Ex v = div(add(sq), num(qint64(a.size()) - (whole ? 0 : 1)));
            return name.endsWith("stdev") ? sqrt(v) : v;
        }
    }
    return node(K::Fn, name, a.isEmpty() ? in : a);
}

// ---------------------------------------------------------------- looking at and changing
bool has(const Ex& e, const std::function<bool(const Ex&)>& f) {
    if (f(e)) return true;
    for (auto& x : e->a)
        if (has(x, f)) return true;
    return false;
}

bool has(const Ex& e, const QString& symbol) {
    return has(e, [&](const Ex& x) { return isSym(x, symbol); });
}

bool hasReal(const Ex& e) {
    return has(e, [](const Ex& x) { return x->k == K::Real; });
}

QVector<QString> symbols(const Ex& e) {
    QVector<QString> out;
    std::function<void(const Ex&)> go = [&](const Ex& x) {
        if (x->k == K::Sym && !out.contains(x->name)) out << x->name;
        for (auto& y : x->a) go(y);
    };
    go(e);
    std::sort(out.begin(), out.end());
    return out;
}

int size(const Ex& e) {
    int n = 1;
    for (auto& x : e->a) n += size(x);
    return n;
}

static Ex again(const Ex& e, const Exs& a) {
    switch (e->k) {
    case K::Add: return add(a);
    case K::Mul: return mul(a);
    case K::Pow: return pow(a[0], a[1]);
    case K::Fn: return fn(e->name, a);
    case K::Rel: return rel(e->name, a[0], a[1]);
    case K::List: return list(a);
    default: return e;
    }
}

Ex map(const Ex& e, const std::function<Ex(const Ex&)>& f) {
    if (e->a.isEmpty()) return f(e);
    Exs a;
    bool changed = false;
    for (auto& x : e->a) {
        const Ex y = map(x, f);
        changed = changed || y != x;
        a << y;
    }
    return f(changed ? again(e, a) : e);
}

Ex subs(const Ex& e, const Ex& what, const Ex& with) {
    if (same(e, what)) return with;
    if (e->a.isEmpty()) return e;
    Exs a;
    bool changed = false;
    for (auto& x : e->a) {
        const Ex y = subs(x, what, with);
        changed = changed || y != x;
        a << y;
    }
    return changed ? again(e, a) : e;
}

Ex subs(const Ex& e, const QMap<QString, Ex>& with) {
    if (with.isEmpty()) return e;
    if (e->k == K::Sym) return with.value(e->name, e);
    if (e->a.isEmpty()) return e;
    Exs a;
    bool changed = false;
    for (auto& x : e->a) {
        const Ex y = subs(x, with);
        changed = changed || y != x;
        a << y;
    }
    return changed ? again(e, a) : e;
}

void fraction(const Ex& e, Ex* top, Ex* bottom) {
    Exs t, b;
    const Exs l = e->k == K::Mul ? e->a : Exs{e};
    for (auto& x : l) {
        if (x->k == K::Num) {
            t << num(Rat(x->q.num()));
            b << num(Rat(x->q.den()));
        } else if (x->k == K::Pow && !isConst(x->a[0], "e")) {
            Ex c, r;
            split(x->a[1], &c, &r);
            if (number(c) && dbl(c) < 0) b << pow(x->a[0], neg(x->a[1]));
            else t << x;
        } else {
            t << x;
        }
    }
    *top = mul(t);
    *bottom = mul(b);
}

// ---------------------------------------------------------------- values
Cx value(const Ex& e, const QMap<QString, Cx>& at) {
    const double NaN = std::nan("");
    switch (e->k) {
    case K::Num: return e->q.toDouble();
    case K::Real: return e->d;
    case K::Const:
        if (e->name == "pi") return PI;
        if (e->name == "e") return std::exp(1.0);
        if (e->name == "i") return Cx(0, 1);
        if (e->name == "inf") return HUGE_VAL;
        return NaN;
    case K::Sym: {
        auto it = at.constFind(e->name);
        return it == at.constEnd() ? Cx(NaN, 0) : *it;
    }
    case K::Unit: return NaN;
    case K::Add: {
        Cx s = 0;
        for (auto& x : e->a) s += value(x, at);
        return s;
    }
    case K::Mul: {
        Cx s = 1;
        for (auto& x : e->a) {
            const Cx v = value(x, at);
            // numbers without an imaginary part stay so, also at infinity
            s = s.imag() == 0 && v.imag() == 0 ? Cx(s.real() * v.real(), 0) : s * v;
        }
        return s;
    }
    case K::Pow: {
        const Cx b = value(e->a[0], at);
        const Ex& x = e->a[1];
        if (x->k == K::Num) {
            if (x->q.isInt() && x->q.num().fits() && qAbs(x->q.num().toLong()) < 64) {
                const qint64 n = x->q.num().toLong();
                if (b.imag() == 0) return std::pow(b.real(), double(n));
                Cx r = 1;
                for (qint64 i = 0; i < qAbs(n); ++i) r *= b;
                return n < 0 ? 1.0 / r : r;
            }
            if (b.imag() == 0) {
                if (b.real() >= 0) return std::pow(b.real(), x->q.toDouble());
                if (!x->q.den().isEven()) {  // the real root
                    const double v = std::pow(-b.real(), x->q.toDouble());
                    return x->q.num().isEven() ? v : -v;
                }
            }
        }
        const Cx p = value(x, at);
        if (b.imag() == 0 && p.imag() == 0) {
            const double v = std::pow(b.real(), p.real());
            if (!std::isnan(v)) return v;
        }
        return std::pow(b, p);
    }
    case K::Fn: {
        const QString& n = e->name;
        if (e->a.size() == 1) {
            const Cx z = value(e->a[0], at);
            const double x = z.real();
            if (z.imag() == 0) {
                if (n == "factorial") return std::tgamma(x + 1);
                if (n == "ln") return x < 0 ? Cx(std::log(-x), PI) : Cx(std::log(x), 0);
                auto it = oneArg().constFind(n);
                if (it != oneArg().constEnd()) {
                    const double v = (*it)(x);
                    if (!std::isnan(v) || std::isnan(x)) return v;
                    if (n == "asin") return std::asin(z);
                    if (n == "acos") return std::acos(z);
                    if (n == "acosh") return std::acosh(z);
                    if (n == "atanh") return std::atanh(z);
                    return v;
                }
            }
            if (n == "sin") return std::sin(z);
            if (n == "cos") return std::cos(z);
            if (n == "tan") return std::tan(z);
            if (n == "asin") return std::asin(z);
            if (n == "acos") return std::acos(z);
            if (n == "atan") return std::atan(z);
            if (n == "sinh") return std::sinh(z);
            if (n == "cosh") return std::cosh(z);
            if (n == "tanh") return std::tanh(z);
            if (n == "ln") return std::log(z);
            if (n == "abs") return std::abs(z);
        }
        if (e->a.size() >= 1) {
            QVector<double> v;
            for (auto& x : e->a) {
                const Cx z = value(x, at);
                if (z.imag() != 0) return NaN;
                v << z.real();
            }
            if (n == "min") return *std::min_element(v.begin(), v.end());
            if (n == "max") return *std::max_element(v.begin(), v.end());
            if (n == "mod" && v.size() == 2) return v[0] - v[1] * std::floor(v[0] / v[1]);
            if (n == "atan2" && v.size() == 2) return std::atan2(v[0], v[1]);
        }
        return NaN;
    }
    default: return NaN;
    }
}

double realValue(const Ex& e, const QMap<QString, Cx>& at) {
    const Cx v = value(e, at);
    if (std::isnan(v.real()) || std::isnan(v.imag())) return std::nan("");
    if (v.imag() != 0 && std::fabs(v.imag()) > 1e-11 * (1 + std::fabs(v.real()))) return std::nan("");
    return v.real();
}
}  // namespace cas
