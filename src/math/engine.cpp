#include "engine.h"
#include "matrix.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>

#include "algebra.h"
#include "solve.h"
#include "units.h"
#include "../i18n.h"

namespace cas {
namespace {
QRegularExpression re(const char* p) {
    return QRegularExpression(QString::fromUtf8(p), QRegularExpression::CaseInsensitiveOption);
}

Ex rat(qint64 a, qint64 b = 1) { return num(Rat(a, b)); }

QString unknownOf(const QVector<QString>& s) {
    for (const char* n : {"x", "y", "z", "t", "n", "a", "b", "u", "v", "w", "r", "p", "q", "k", "θ"})
        if (s.contains(QString::fromUtf8(n))) return QString::fromUtf8(n);
    return s.isEmpty() ? QString() : s.first();
}

// "five plus three"
QString wordsToSigns(QString s) {
    static const QPair<QRegularExpression, const char*> list[] = {
        {re(R"(\bto the power of\b|\braised to\b)"), "^"}, {re(R"(\bdivided by\b|\bover\b)"), "/"}, {re(R"(\bmultiplied by\b|\btimes\b)"), "*"}, {re(R"(\bplus\b)"), "+"}, {re(R"(\bminus\b)"), "-"},
        {re(R"(\bsquare root of\b|\bthe square root of\b)"), "√"}, {re(R"(\bcube root of\b)"), "∛"}, {re(R"(\s*\bsquared\b)"), "^2"}, {re(R"(\s*\bcubed\b)"), "^3"}, {re(R"(\bper ?cent\b|\bprozent\b|\bpour cent\b|\bpor ciento\b)"), "%"},
        {re(R"(\bequals\b)"), "="}, {re(R"(\bis (?:less than)\b)"), "<"}, {re(R"(\bis (?:greater than)\b)"), ">"}};
    for (auto& [r, w] : list) s.replace(r, QString::fromUtf8(w));
    s.replace(re(R"(\bthe √)"), "√");
    s.replace(re(R"((\d+|\([^()]*\))\s+choose\s+(\d+|\([^()]*\)))"), "ncr(\\1;\\2)");
    s.replace(re(R"(√\s*(\d+(?:\.\d+)?|[a-z]\b))"), "√(\\1)");
    return s;
}

const QString SOLVE = QStringLiteral("solve|löse|lösen|resuelve|resolver|résous|résoudre");
const QString SIMPLIFY = QStringLiteral("simplify|vereinfache|simplifica|simplifie");
const QString FACTOR = QStringLiteral("factorise|factorize|factor|faktorisiere|factoriza|factorise");
const QString EXPAND = QStringLiteral("expand|multipliziere aus|expande|développe");
const QString DERIVE = QStringLiteral("derivative of|differentiate|derive|ableitung von|leite ab|derivada de|deriva|dérivée de|dérive");
const QString INTEGRATE = QStringLiteral("integral of|integrate|antiderivative of|area under|integral von|integriere|integral de|integra|intégrale de|intègre");
const QString LIMIT = QStringLiteral("limit of|limit|grenzwert von|límite de|limite de");
const QString PLOT = QStringLiteral("plot|graph of|graph|draw|zeichne|dibuja|grafica|trace");
const QString ASK = QStringLiteral("what is|what's|whats|how much is|how many is|calculate|compute|evaluate|work out|berechne|was ist|wie viel ist|calcula|cuánto es|calcule|combien font");

QRegularExpression starts(const QString& words) {
    return QRegularExpression("^(?:" + words + ")\\b[\\s:]*(.*)$", QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
}
}  // namespace

Reading Engine::read(const QString& s, int units) const { return parse(s, names, options, units); }

static Answer failed(const QString& why) {
    Answer a;
    a.error = why;
    return a;
}

Answer Engine::answer(const QString& problem) {
    Budget b(budget);
    try {
        return run(problem);
    } catch (const Error& e) {
        return failed(e.text);
    } catch (const Stop&) {
        return failed("This is too much to work out here");
    } catch (const std::bad_alloc&) {
        return failed("This is too much to work out here");
    }
}

// ---------------------------------------------------------------- numbers
static QVector<QPair<Big, int>> primeFactors(Big n, bool* all) {
    QVector<QPair<Big, int>> out;
    *all = true;
    for (qint64 p = 2; p < 2'000'000; p += p == 2 ? 1 : 2) {
        if (n.bits() <= 62 && p * p > n.toLong()) break;
        if (n.bits() > 62 && p > 300'000) break;
        tick(n.bits() > 62 ? 2 : 1);
        int e = 0;
        while ((n % Big(p)).isZero()) {
            n = n / Big(p);
            ++e;
        }
        if (e) out.append({Big(p), e});
        if (n.isOne()) return out;
    }
    if (!n.isOne()) {
        *all = n.bits() <= 41;
        out.append({n, 1});
    }
    return out;
}

static T primesTree(const QVector<QPair<Big, int>>& f) {
    QVector<T> l;
    for (auto& [p, e] : f) {
        const T b = tree(Tree::Number, p.toString());
        l << (e == 1 ? b : tree(Tree::Pow, {}, {b, tree(Tree::Number, QString::number(e))}));
    }
    return l.size() == 1 ? l[0] : tree(Tree::Mul, {}, l, true);
}

static T decimalTree(const QString& shown) {  // a decimal as it is shown
    QString s = shown;
    const bool minus = s.startsWith(QChar(0x2212));
    if (minus) s = s.mid(1);
    const T n = tree(s.contains(QChar(0xb7)) ? Tree::Text : Tree::Number, s);
    return minus ? tree(Tree::Neg, {}, {n}) : n;
}

Answer Engine::number(const Ex& r, const Reading& in, const T& problem) {
    Answer a;
    a.ok = true;
    a.kind = "value";
    a.problem = problem;
    a.value = r;
    if (r->k == K::Num) {
        const Rat& q = r->q;
        if (q.isInt()) {
            const QString s = q.num().toString();
            if (s.size() > 40) {
                const double lg = (s.startsWith('-') ? s.mid(1) : s).size() - 1;
                const QString lead = s.left(s.startsWith('-') ? 2 : 1) + (options.decimalComma ? "," : ".") + s.mid(s.startsWith('-') ? 2 : 1, 9);
                QString e = QString::number(qint64(lg)), sup;
                for (QChar c : e) sup += QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹")[c.digitValue()];
                a.text = QStringLiteral("≈ ") + lead + QStringLiteral(" · 10") + sup;
                a.fill = s.size() <= 400 ? s : a.text;
                a.results << Answer::Result{"Result", tree(Tree::Text, a.text)};
                if (s.size() <= 3000) a.results << Answer::Result{"All digits", tree(Tree::Text, s)};
                a.results << Answer::Result{"Digits", tree(Tree::Number, QString::number(s.size() - s.startsWith('-')))};
                return a;
            }
            a.text = a.fill = show(r);
            a.results << Answer::Result{"Result", fromEx(r)};
            if (q.sign() > 0 && q.num().fits() && q.num().toLong() > 3) {
                bool all = true;
                const auto f = primeFactors(q.num(), &all);
                if (all && (f.size() > 1 || f[0].second > 1)) a.results << Answer::Result{"Prime factors", primesTree(f)};
                else if (all && in.operators == 0) a.results << Answer::Result{"Prime number", fromEx(r)};
                if (q.num().toLong() < (qint64(1) << 53)) {
                    a.results << Answer::Result{"Hexadecimal", tree(Tree::Text, "0x" + q.num().toString(16))};
                    if (q.num().bits() <= 32) a.results << Answer::Result{"Binary", tree(Tree::Text, "0b" + q.num().toString(2))};
                }
            }
            return a;
        }
        bool exact = false;
        const QString d = decimal(q, options, &exact);
        a.exact = exact;
        a.fill = d;
        const bool wantsDecimal = in.decimals || exact;
        a.text = wantsDecimal ? (exact ? d : QStringLiteral("≈ ") + d) : show(r) + QStringLiteral(" ≈ ") + d;
        if (wantsDecimal) a.results << Answer::Result{exact ? "Result" : "Decimal, rounded", decimalTree(d)};
        if (q.num().bits() < 80 && q.den().bits() < 80 && !(in.decimals && q.den().bits() > 24)) {
            a.results << Answer::Result{wantsDecimal ? "Fraction" : "Result", fromEx(r)};
            const Rat size = q.abs();
            if (Rat(1) < size) {
                const Big w = size.floor();
                const T mixed = tree(Tree::Mul, "mixed", {tree(Tree::Number, w.toString()), fromEx(num(size - Rat(w)))});
                a.results << Answer::Result{"Mixed number", q.sign() < 0 ? tree(Tree::Neg, {}, {mixed}) : mixed};
            }
        }
        if (!wantsDecimal) a.results << Answer::Result{"Decimal, rounded", decimalTree(d)};
        return a;
    }
    if (r->k == K::Real) {
        const QString d = decimal(r->d, options);
        a.exact = false;
        a.text = QStringLiteral("≈ ") + d;
        a.fill = d;
        a.results << Answer::Result{"Decimal, rounded", decimalTree(d)};
        return a;
    }
    const Cx v = value(r);
    if (std::isfinite(v.real()) && std::isfinite(v.imag())) {
        const bool cx = std::fabs(v.imag()) > 1e-12 * (1 + std::fabs(v.real()));
        QString d;
        if (!cx) d = decimal(v.real(), options);
        else {
            const QString im = decimal(std::fabs(v.imag()), options);
            const QString i = im == "1" ? QStringLiteral("i") : im + "i";
            d = std::fabs(v.real()) < 1e-13 * std::fabs(v.imag()) ? (v.imag() < 0 ? QStringLiteral("−") : QString()) + i : decimal(v.real(), options) + (v.imag() < 0 ? QStringLiteral(" − ") : " + ") + i;
        }
        const QString e = show(r);
        a.fill = cx ? (hasReal(r) ? d : e) : d;
        a.exact = false;
        if (hasReal(r) || (in.decimals && !cx)) a.text = QStringLiteral("≈ ") + d;
        else if (e == d) a.text = e;
        else a.text = e.size() > 60 ? QStringLiteral("≈ ") + d : e + QStringLiteral(" ≈ ") + d;
        if (!hasReal(r)) a.results << Answer::Result{"Result", fromEx(r)};
        if (e != d) a.results << Answer::Result{"Decimal, rounded", decimalTree(d)};
        return a;
    }
    a.text = a.fill = show(r);
    a.results << Answer::Result{"Result", fromEx(r)};
    return a;
}

// ---------------------------------------------------------------- expressions
Answer Engine::expression(const QString& s, bool command) {
    Reading in = read(s, true);
    if (!in.ok) {
        const Reading other = read(s, false);
        if (!other.ok) return failed(in.error);
        in = other;
    }
    Ex e;
    auto work = [&]() {
        e = ex(in.tree);
        if (in.units && hasUnits(e)) {
            if (!symbols(e).isEmpty()) throw Error{"These measures don't go together"};
            QVector<QString> used;
            std::function<void(const T&)> look = [&](const T& t) {
                if (!t) return;
                if (t->k == Tree::Unit && !used.contains(t->s)) used << t->s;
                for (auto& x : t->a) look(x);
            };
            look(in.tree);
            for (auto it = names.values.begin(); it != names.values.end(); ++it)
                if (in.names.contains(it.key()) || true) {
                    std::function<void(const Ex&)> l2 = [&](const Ex& x) {
                        if (x->k == K::Unit && !used.contains(x->name)) used << x->name;
                        for (auto& y : x->a) l2(y);
                    };
                    if (s.contains(it.key())) l2(*it);
                }
            e = tidyUnits(e, used);
        }
    };
    try {
        work();
    } catch (const Error& err) {
        if (!in.units) return failed(err.text);
        const Reading other = read(s, false);  // m may be a letter
        if (!other.ok) return failed(err.text);
        const Error first = err;
        in = other;
        try {
            work();
        } catch (const Error&) {
            return failed(first.text);
        }
        if (!symbols(e).isEmpty() && !command) return failed(first.text);
    }
    if (e->k == K::Rel || e->k == K::List) {
        Answer a;
        a.ok = true;
        a.kind = "list";
        a.problem = in.tree;
        a.text = a.fill = show(e);
        a.results << Answer::Result{"Result", fromEx(e)};
        return a;
    }
    if (hasUnits(e)) {
        Answer a;
        a.ok = true;
        a.kind = "convert";
        a.problem = in.tree;
        Exs ns, us;
        const Exs fs = e->k == K::Mul ? e->a : Exs{e};
        for (auto& f : fs) (hasUnits(f) ? us : ns) << f;
        const Ex n = mul(ns), u = mul(us);
        Reading r = in;
        r.decimals = true;
        Answer v = number(n, r, in.tree);
        // the plural of words doesn't matter: they are written short
        const T ut = fromEx(u);
        QString unitText = plain(ut, options);
        if (ut->k == Tree::Mul && ut->s == "quantity") unitText = plain(ut->a[1], options);
        a.text = v.text + " " + unitText;
        a.fill = v.fill + " " + unitText;
        a.value = e;
        a.exact = v.exact;
        a.results << Answer::Result{"Result", tree(Tree::Mul, "quantity", {decimalTree(v.fill), ut->k == Tree::Mul && ut->s == "quantity" ? ut->a[1] : ut})};
        return a;
    }
    if (symbols(e).isEmpty()) {
        Ex r = e;
        if (!hasReal(e) && e->k != K::Num) r = simplify(expand(e));
        return number(r, in, in.tree);
    }
    // with unknowns in it
    Answer a;
    a.ok = true;
    a.kind = "simplify";
    a.problem = in.tree;
    const Ex simple = simplify(e);
    a.value = simple;
    a.text = a.fill = show(simple);
    a.results << Answer::Result{"Simplified", fromEx(simple)};
    auto offer = [&](const char* label, const std::function<Ex()>& f) {
        try {
            const Ex r = f();
            if (!r) return;
            const QString t = show(r);
            for (auto& x : a.results)
                if (plain(x.math, options) == t) return;
            a.results << Answer::Result{label, fromEx(r)};
        } catch (const Error&) {
        }
    };
    offer("Expanded", [&] { return expand(e); });
    offer("Factored", [&] { return factor(simple); });
    const auto s2 = symbols(simple);
    if (s2.size() == 1) {
        const QString x = s2[0];
        offer("Derivative", [&] { return derivative(simple, x); });
        offer("Integral", [&] { return integral(simple, x); });
        try {
            Steps quiet;
            quiet.muted = true;
            const auto z = solve(rel("=", simple, num(0)), x, &quiet);
            if (!z.values.isEmpty() && z.values.size() < 8 && !z.period) {
                Exs l;
                for (auto& v : z.values) l << rel("=", sym(x), v);
                a.results << Answer::Result{"Zeros", fromEx(l.size() == 1 ? l[0] : list(l))};
            }
        } catch (const Error&) {
        }
        a.curves << Curve{subs(simple, sym(x), sym("x")), show(simple)};
    }
    return a;
}

// ---------------------------------------------------------------- equations
static T orTree(const QVector<T>& l) { return l.size() == 1 ? l[0] : tree(Tree::List, "or", l); }

static QString either(const QStringList& l) { return l.join(" " + tx("or") + " "); }

Answer Engine::equation(const QString& s, const QString& wanted) {
    Names bare = names;
    Reading in = parse(s, names, options, false);
    if (!in.ok) return failed(in.error);
    T t = in.tree;
    Ex e = toEx(t, names, options);
    // letters that have a value keep it, unless nothing would be left to look for
    if (e->k == K::Rel && (symbols(e).isEmpty() || (!wanted.isEmpty() && !has(e, wanted)))) {
        for (auto it = names.values.begin(); it != names.values.end(); ++it)
            if (it.key().size() == 1 || it.key() == wanted) bare.values.remove(it.key());
        Reading again = parse(s, bare, options, false);
        if (again.ok) {
            const Ex e2 = toEx(again.tree, bare, options);
            if (!symbols(e2).isEmpty()) {
                e = e2;
                in = again;
                t = again.tree;
            }
        }
    }
    if (e->k == K::List) {  // 1 < x < 5
        return failed("This isn't an equation");
    }
    if (e->k != K::Rel) {
        if (wanted.isEmpty()) return failed("This isn't an equation");
        e = rel("=", e, num(0));
        t = tree(Tree::Rel, "=", {t, tree(Tree::Number, "0")});
    }
    if (e->name != "=" && e->name != "!=") return inequalities(t, e);
    Answer a;
    a.ok = true;
    a.problem = t;
    const auto xs = symbols(e);
    if (xs.isEmpty()) {
        a.kind = "check";
        const bool yes = zero(sub(e->a[0], e->a[1])) == (e->name == "=");
        a.text = a.fill = tx(yes ? "true" : "false");
        a.results << Answer::Result{"Result", tree(Tree::Text, a.text)};
        if (!yes && e->name == "=") {
            const auto l = number(simplify(e->a[0]), in, t), r = number(simplify(e->a[1]), in, t);
            a.results << Answer::Result{"Left side", l.results.value(0).math} << Answer::Result{"Right side", r.results.value(0).math};
        }
        return a;
    }
    const QString x = !wanted.isEmpty() ? wanted : unknownOf(xs);
    if (!xs.contains(x)) return failed(QString("“%1” isn't in it").arg(x));
    a.kind = "solve";
    Steps st;
    st.say("The equation", e);
    const Solution sol = solve(e, x, &st);
    a.steps = st.list;
    const T X = fromEx(sym(x));
    if (sol.everything) {
        a.text = a.fill = tx("any value is right");
        a.results << Answer::Result{"Result", tree(Tree::Text, a.text)};
        return a;
    }
    if (sol.values.isEmpty()) {
        a.text = a.fill = tx(sol.numeric ? "no solution was found" : "no solution");
        a.results << Answer::Result{"Result", tree(Tree::Text, a.text)};
    } else {
        QStringList shown;
        QVector<T> ts;
        QStringList rounded;
        bool anyRounded = false;
        int complexOnes = 0;
        for (auto& v : sol.values) {
            const Cx z = value(v);
            const bool plainNumber = symbols(v).isEmpty();
            complexOnes += plainNumber && z.imag() != 0 && has(v, [](const Ex& y) { return isConst(y, "i"); });
            QString sv = show(v);
            T tv = fromEx(v);
            if (v->k == K::Real) {
                sv = decimal(v->d, options);
                tv = decimalTree(sv);
                anyRounded = true;
                shown << x + QStringLiteral(" ≈ ") + sv;
            } else if (in.decimals && v->k == K::Num) {
                bool ex_ = false;
                sv = decimal(v->q, options, &ex_);
                tv = decimalTree(sv);
                shown << x + (ex_ ? " = " : QStringLiteral(" ≈ ")) + sv;
            } else {
                shown << x + " = " + sv;
            }
            T per = tv;
            if (sol.period) {
                const T turn = tree(Tree::Mul, {}, {tree(Tree::Name, "k"), fromEx(sol.period)});
                const QString turnText = QStringLiteral("k·") + (sol.period->k == K::Add ? "(" + show(sol.period) + ")" : show(sol.period));
                per = isNum(v, 0) ? turn : tree(Tree::Add, {}, {tv, turn});
                if (isNum(v, 0)) shown.last() = x + " = " + turnText;
                else shown.last() += " + " + turnText;
            }
            ts << tree(Tree::Rel, "=", {X, per});
            if (plainNumber && v->k != K::Real && !(v->k == K::Num && v->q.isInt())) {
                const double d = realValue(v);
                if (std::isfinite(d)) rounded << decimal(d, options);
            }
        }
        const bool short_ = shown.size() <= 4;
        a.text = short_ ? either(shown) : either(shown.mid(0, 4)) + QStringLiteral(" …");
        if (sol.values.size() == 1 && rounded.size() == 1 && !sol.period && sol.values[0]->k != K::Num) a.text += QStringLiteral(" ≈ ") + rounded[0];
        a.fill = a.text;
        a.results << Answer::Result{sol.numeric || anyRounded ? "Solutions, rounded" : shown.size() == 1 ? "Solution" : "Solutions", orTree(ts)};
        if (!rounded.isEmpty() && rounded.size() <= 6 && !sol.period) {
            QVector<T> r;
            for (auto& d : rounded) r << decimalTree(d);
            a.results << Answer::Result{"Decimal, rounded", r.size() == 1 ? r[0] : tree(Tree::List, {}, r)};
        }
        if (sol.period) a.results << Answer::Result{"with k", tree(Tree::Text, tx("any whole number"))};
        for (auto& [v, n] : sol.several)
            if (sol.values.size() && n > 1) a.results << Answer::Result{"Counts several times", tree(Tree::Rel, "=", {X, fromEx(v)})};
        if (sol.numeric) a.results << Answer::Result{"Note", tree(Tree::Text, tx("found by coming closer; there may be more"))};
        if (complexOnes == sol.values.size()) a.results << Answer::Result{"Note", tree(Tree::Text, tx("no real solution"))};
        a.exact = !sol.numeric;
        if (sol.values.size() == 1) a.value = sol.values[0];
        // put in again
        if (sol.values.size() == 1 && symbols(sol.values[0]).isEmpty() && sol.values[0]->k == K::Num) {
            try {
                const Ex l = subs(e->a[0], sym(x), sol.values[0]), r = subs(e->a[1], sym(x), sol.values[0]);
                a.steps.append({"Check: put in, both sides are the same", rel("=", l, r)});
            } catch (const Error&) {
            }
        }
    }
    if (xs.size() == 1) {
        a.curves << Curve{subs(e->a[0], sym(x), sym("x")), plain(t->a[0], options)};
        if (!isNum(e->a[1], 0)) a.curves << Curve{subs(e->a[1], sym(x), sym("x")), plain(t->a[1], options)};
    }
    return a;
}

static QString rangeText(const Range& r, const QString& x, const Options& o, QVector<T>* trees) {
    QStringList l;
    const T X = tree(Tree::Name, x);
    for (auto& p : r.parts) {
        if (p.from && p.to && same(p.from, p.to)) {
            l << x + " = " + plain(p.from, o);
            *trees << tree(Tree::Rel, "=", {X, fromEx(p.from)});
        } else if (!p.from) {
            l << x + (p.withTo ? QStringLiteral(" ≤ ") : " < ") + plain(p.to, o);
            *trees << tree(Tree::Rel, p.withTo ? "<=" : "<", {X, fromEx(p.to)});
        } else if (!p.to) {
            l << x + (p.withFrom ? QStringLiteral(" ≥ ") : " > ") + plain(p.from, o);
            *trees << tree(Tree::Rel, p.withFrom ? ">=" : ">", {X, fromEx(p.from)});
        } else {
            l << plain(p.from, o) + (p.withFrom ? QStringLiteral(" ≤ ") : " < ") + x + (p.withTo ? QStringLiteral(" ≤ ") : " < ") + plain(p.to, o);
            *trees << tree(Tree::Rel, p.withTo ? "<=" : "<", {tree(Tree::Rel, p.withFrom ? "<=" : "<", {fromEx(p.from), X}), fromEx(p.to)});
        }
    }
    return either(l);
}

Answer Engine::inequalities(const T& t, const Ex& e) {
    Answer a;
    a.problem = t;
    const auto xs = symbols(e);
    a.kind = "inequality";
    if (xs.isEmpty()) {
        a.kind = "check";
        const double l = realValue(e->a[0]), r = realValue(e->a[1]);
        const bool yes = e->name == "<" ? l < r : e->name == ">" ? l > r : e->name == "<=" ? l <= r : l >= r;
        if (std::isnan(l) || std::isnan(r)) return failed("This can't be compared");
        a.ok = true;
        a.text = a.fill = tx(yes ? "true" : "false");
        a.results << Answer::Result{"Result", tree(Tree::Text, a.text)};
        return a;
    }
    if (xs.size() > 1) return failed("There is more than one unknown in it");
    Steps st;
    const Range r = inequality(e, xs[0], &st);
    if (!r.known) return failed("No solution was found for this");
    a.ok = true;
    a.steps = st.list;
    if (r.everything) a.text = tx("any value is right");
    else if (r.parts.isEmpty()) a.text = tx("no solution");
    else {
        QVector<T> ts;
        a.text = rangeText(r, xs[0], options, &ts);
        a.results << Answer::Result{"Solution", orTree(ts)};
    }
    if (a.results.isEmpty()) a.results << Answer::Result{"Result", tree(Tree::Text, a.text)};
    a.fill = a.text;
    a.curves << Curve{subs(e->a[0], sym(xs[0]), sym("x")), plain(t->a[0], options)};
    if (!isNum(e->a[1], 0)) a.curves << Curve{subs(e->a[1], sym(xs[0]), sym("x")), plain(t->a[1], options)};
    return a;
}

Answer Engine::system(const QStringList& eqs, const QVector<QString>& wanted) {
    Budget b(budget);
    try {
        Exs es;
        QVector<T> ts;
        QSet<QString> all;
        bool decimals = false;
        for (auto& s : eqs) {
            const Reading r = read(s, false);
            if (!r.ok) return failed(r.error);
            const Ex e = ex(r.tree);
            if (e->k != K::Rel || e->name != "=") return failed("This isn't an equation");
            es << e;
            ts << r.tree;
            decimals = decimals || r.decimals;
            for (auto& x : symbols(e)) all.insert(x);
        }
        QVector<QString> xs = wanted;
        if (xs.isEmpty()) {
            xs = QVector<QString>(all.begin(), all.end());
            std::sort(xs.begin(), xs.end());
            // more letters than equations: the usual ones are looked for
            if (xs.size() > es.size()) {
                QVector<QString> usual;
                for (const char* n : {"x", "y", "z", "w", "u", "v"})
                    if (xs.contains(n) && usual.size() < es.size()) usual << n;
                for (auto& x : xs)
                    if (!usual.contains(x) && usual.size() < es.size()) usual << x;
                xs = usual;
            }
        }
        Answer a;
        a.kind = "system";
        a.problem = tree(Tree::List, "system", ts);
        Steps st;
        const auto s = solve(es, xs, &st);
        a.steps = st.list;
        if (!s.known) return failed("No solution was found for this");
        a.ok = true;
        if (s.none) {
            a.text = a.fill = tx("no solution");
            a.results << Answer::Result{"Result", tree(Tree::Text, a.text)};
            return a;
        }
        QStringList ways;
        for (auto& w : s.ways) {
            QStringList l;
            QVector<T> tl;
            for (auto& x : xs) {
                const Ex v = w.value(x, sym(x));
                if (isSym(v, x)) continue;
                QString sv = show(v);
                T tv = fromEx(v);
                if (decimals && v->k == K::Num) {
                    bool ex_;
                    sv = decimal(v->q, options, &ex_);
                    tv = decimalTree(sv);
                }
                if (v->k == K::Real) sv = decimal(v->d, options);
                l << x + (v->k == K::Real ? QStringLiteral(" ≈ ") : " = ") + sv;
                tl << tree(Tree::Rel, "=", {tree(Tree::Name, x), tv});
            }
            ways << l.join(", ");
            a.results << Answer::Result{s.ways.size() > 1 ? "One solution" : "Solution", tl.size() == 1 ? tl[0] : tree(Tree::List, "system", tl)};
        }
        if (s.many) a.results << Answer::Result{"Note", tree(Tree::Text, tx("there are many solutions"))};
        a.text = a.fill = either(ways);
        return a;
    } catch (const Error& e) {
        return failed(e.text);
    } catch (const Stop&) {
        return failed("This is too much to work out here");
    }
}

// ---------------------------------------------------------------- pictures
Answer Engine::graph(const QString& in) {
    QString s = in;
    Answer a;
    a.kind = "graph";
    static const QRegularExpression range = re(R"(^(.*?)\s+(?:from|for x from|for x =|von|de|desde)\s+(\S+)\s+(?:to|bis|à|a|hasta|\.\.)\s+(\S+)$)");
    if (const auto m = range.match(s); m.hasMatch()) {
        const Reading lo = read(m.captured(2), false), hi = read(m.captured(3), false);
        if (lo.ok && hi.ok) {
            a.from = realValue(ex(lo.tree));
            a.to = realValue(ex(hi.tree));
            if (std::isfinite(a.from) && std::isfinite(a.to) && a.from < a.to) s = m.captured(1);
            else a.from = a.to = 0;
        }
    }
    static const QRegularExpression parts(R"(\s*;\s*|,\s+|\s+and\s+|\s+und\s+)");
    QVector<T> ts;
    for (QString p : s.split(parts, Qt::SkipEmptyParts)) {
        static const QRegularExpression y = re(R"(^(?:y|[a-z]\(x\))\s*=\s*(.+)$)");
        if (const auto m = y.match(p.trimmed()); m.hasMatch()) p = m.captured(1);
        Names bare = names;
        bare.values.remove("x");
        const Reading r = parse(p, bare, options, false);
        if (!r.ok) return failed(r.error);
        Ex f = toEx(r.tree, bare, options);
        const auto xs = symbols(f);
        if (f->k == K::Rel) return failed("Only functions of one letter can be drawn");
        if (xs.size() > 1 || f->k == K::List) return failed("Only functions of one letter can be drawn");
        if (xs.size() == 1) f = subs(f, sym(xs[0]), sym("x"));
        a.curves << Curve{f, plain(r.tree, options)};
        ts << tree(Tree::Rel, "=", {tree(Tree::Name, "y"), r.tree});
        if (a.curves.size() == 1) {
            auto offer = [&](const char* label, const std::function<Ex()>& g) {
                try {
                    if (const Ex e = g()) a.results << Answer::Result{label, fromEx(e)};
                } catch (const Error&) {
                }
            };
            offer("Zeros", [&]() -> Ex {
                Steps q;
                q.muted = true;
                const auto z = solve(rel("=", f, num(0)), "x", &q);
                Exs l;
                const double P = z.period ? realValue(z.period) : 0;
                for (auto& v : z.values) {
                    if (has(v, [](const Ex& k) { return isConst(k, "i"); })) continue;
                    if (P > 0 && a.from < a.to && (a.to - a.from) / P * z.values.size() < 9) {  // those that can be seen
                        const double at = realValue(v);
                        for (int n = int(std::ceil((a.from - at) / P - 1e-9)); at + n * P <= a.to + 1e-9; ++n) l << rel("=", sym("x"), simplify(add(v, mul(num(n), z.period))));
                    } else {
                        l << rel("=", sym("x"), z.period ? add(v, mul(sym("k"), z.period)) : v);
                    }
                }
                std::stable_sort(l.begin(), l.end(), [](const Ex& p, const Ex& q) {
                    const double u = realValue(p->a[1]), w = realValue(q->a[1]);
                    return std::isfinite(u) && std::isfinite(w) && u < w;
                });
                if (l.isEmpty() || l.size() > 9) return nullptr;
                return l.size() == 1 ? l[0] : list(l);
            });
            offer("Crosses the y axis at", [&]() -> Ex {
                const Ex v = subs(f, sym("x"), num(0));
                return std::isfinite(realValue(v)) ? simplify(v) : nullptr;
            });
            offer("Highest and lowest points", [&]() -> Ex {
                Steps q;
                q.muted = true;
                const Ex d = derivative(f, "x");
                if (!has(d, "x")) return nullptr;
                const auto z = solve(rel("=", d, num(0)), "x", &q);
                if (z.period) return nullptr;
                Exs l;
                for (auto& v : z.values) {
                    if (!std::isfinite(realValue(v))) continue;
                    l << list({v, simplify(subs(f, sym("x"), v))});
                }
                if (l.isEmpty() || l.size() > 6) return nullptr;
                return fn("points", l);
            });
            offer("Derivative", [&] { return derivative(f, "x"); });
        }
    }
    if (a.curves.isEmpty()) return failed("There is nothing to draw");
    a.ok = true;
    a.problem = ts.size() == 1 ? ts[0] : tree(Tree::List, {}, ts);
    QString zeros;
    for (auto& r : a.results)
        if (r.label == "Zeros") zeros = plain(r.math, options);
    a.text = a.fill = zeros.isEmpty() ? QStringLiteral("y = ") + a.curves[0].label : tx("Zeros") + ": " + zeros;
    return a;
}

// ---------------------------------------------------------------- names
Answer Engine::definition(const QString& name, const QString& right) {
    Answer v = expression(right);
    if (!v.ok || !v.value) return v.ok ? failed("This has no value") : v;
    names.values.insert(name, v.value);
    v.name = name;
    const T n = tree(Tree::Name, name);
    v.problem = tree(Tree::Rel, "=", {n, v.problem});
    if (v.kind == "simplify") v.kind = "definition";
    return v;
}

// ---------------------------------------------------------------- what is asked
Answer Engine::run(const QString& problem) {
    QString s = problem.trimmed();
    static const QRegularExpression tail(R"(\s*(?:=\s*\??|\?)\s*$)");
    const bool latexy = s.contains('\\');
    if (!s.endsWith("!=") && !s.endsWith("<=") && !s.endsWith(">=")) s.remove(tail);
    if (s.endsWith('.') && !s.endsWith("..")) s.chop(1);
    if (s.isEmpty()) return failed("There is nothing to work out");
    if (matrix::looks(s, names))
        if (const Answer a = matrix::answer(s, this); !a.kind.isEmpty() || a.ok || !a.error.isEmpty()) return a;
    static const QRegularExpression ask = starts(ASK);
    bool question = false;
    if (const auto m = ask.match(s); m.hasMatch()) {
        s = m.captured(1).trimmed();
        question = true;
        static const QRegularExpression the = re(R"(^(?:the|of|die|der|das|el|la|le)\s+)");
        s.remove(the);
    }
    if (!latexy) s = wordsToSigns(s);
    QRegularExpressionMatch m;
    auto is = [&](const QRegularExpression& r) {
        m = r.match(s);
        return m.hasMatch();
    };

    // ---- solve
    static const QRegularExpression solveRe = starts(SOLVE);
    if (is(solveRe)) {
        QString rest = m.captured(1).trimmed();
        QVector<QString> wanted;
        static const QRegularExpression forRe = re(R"(^(.*?)[,\s]+(?:for|nach|para|pour)\s+([a-zα-ω](?:_\w+)?(?:\s*(?:,|and|und|y|et)\s*[a-zα-ω](?:_\w+)?)*)\s*$)");
        static const QRegularExpression forFirst = re(R"(^(?:for|nach|para|pour)\s+([a-zα-ω](?:\s*(?:,|and|und)\s*[a-zα-ω])*)\s*[:,]?\s+(.*)$)");
        static const QRegularExpression sep = re(R"(\s*(?:,|\band\b|\bund\b|\bet\b)\s*|\s+)");
        if (const auto f = forRe.match(rest); f.hasMatch()) {
            for (auto& x : f.captured(2).split(sep, Qt::SkipEmptyParts)) wanted << x;
            rest = f.captured(1);
        } else if (const auto f2 = forFirst.match(rest); f2.hasMatch()) {
            for (auto& x : f2.captured(1).split(sep, Qt::SkipEmptyParts)) wanted << x;
            rest = f2.captured(2);
        }
        static const QRegularExpression parts = re(R"(\s*[;\n]\s*|,\s+|\s+and\s+|\s+und\s+|\s+et\s+)");
        QStringList eqs;
        for (auto& p : rest.split(parts, Qt::SkipEmptyParts)) {
            if (p.contains('=') || eqs.isEmpty()) eqs << p;
            else eqs.last() += ", " + p;
        }
        if (eqs.size() > 1) return system(eqs, wanted);
        const QString x = wanted.value(0);
        if (!rest.contains('=') && !rest.contains('<') && !rest.contains('>') && !rest.contains(QChar(0x2264)) && !rest.contains(QChar(0x2265))) {
            // solve x^2 - 4: where it is zero; solve 3 + 4: just that
            const Reading r = read(rest, false);
            if (!r.ok) return failed(r.error);
            if (symbols(ex(r.tree)).isEmpty()) return expression(rest);
            return equation(rest + " = 0", x);
        }
        return equation(rest, x);
    }

    // ---- other commands
    static const QRegularExpression simplifyRe = starts(SIMPLIFY), factorRe = starts(FACTOR), expandRe = starts(EXPAND), plotRe = starts(PLOT);
    auto changed = [&](const char* kind, const char* label, const char* why, const std::function<Ex(const Ex&)>& f) {
        const Reading r = read(m.captured(1), false);
        if (!r.ok) return failed(r.error);
        const Ex e = ex(r.tree), out = f(e);
        Answer a;
        a.ok = true;
        a.kind = kind;
        a.problem = r.tree;
        a.value = out;
        a.text = a.fill = show(out);
        a.results << Answer::Result{label, fromEx(out)};
        a.steps.append({why, rel("=", e, out)});
        const auto xs = symbols(out);
        if (xs.size() == 1) a.curves << Curve{subs(out, sym(xs[0]), sym("x")), show(out)};
        if (xs.isEmpty()) {
            const double d = realValue(out);
            if (std::isfinite(d) && !(out->k == K::Num && out->q.isInt())) a.results << Answer::Result{"Decimal, rounded", decimalTree(decimal(d, options))};
        }
        return a;
    };
    if (is(simplifyRe)) {
        Answer a = changed("simplify", "Simplified", "Simplified", [](const Ex& e) { return simplify(e); });
        if (a.ok && a.value) {
            const Ex one = cas::together(a.value);
            if (show(one) != a.text && !hasReal(one)) a.results << Answer::Result{"As one fraction", fromEx(one)};
        }
        return a;
    }
    if (is(expandRe)) return changed("expand", "Expanded", "Multiplied out, and like terms put together", [](const Ex& e) { return expand(e); });
    static const QRegularExpression primesRe = re(R"(^(?:prime factors|prime factorization|primfaktoren)\s+(?:of|von)?\s*(.*)$)");
    const bool primes = is(primesRe);
    if (primes || is(factorRe)) {
        const Reading r = read(m.captured(1), false);
        if (!r.ok) return failed(r.error);
        const Ex e = ex(r.tree);
        if (isInt(e) && e->q.sign() > 0) {
            bool all = true;
            const auto f = primeFactors(e->q.num(), &all);
            Answer a;
            a.ok = true;
            a.kind = "factor";
            a.problem = r.tree;
            const T t = f.isEmpty() ? tree(Tree::Number, "1") : primesTree(f);
            a.text = a.fill = plain(t, options);
            a.results << Answer::Result{all ? "Prime factors" : "Factors", t};
            return a;
        }
        return changed("factor", "Factored", "Factored", [](const Ex& e2) { return factor(e2); });
    }
    if (is(plotRe)) return graph(m.captured(1).trimmed());
    static const QRegularExpression primeRe = re(R"(^(?:is\s+)?(\d+)\s+(?:a\s+)?prime(?:\s+number)?$|^ist\s+(\d+)\s+(?:eine\s+)?prim(?:zahl)?$)");
    if (is(primeRe)) {
        const QString n = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
        const Ex p = fn("isprime", {num(Rat(Big::parse(n)))});
        Answer a;
        a.ok = p->k == K::Num;
        a.kind = "check";
        a.problem = tree(Tree::Number, n);
        a.text = a.fill = tx(isNum(p, 1) ? "true" : "false");
        a.results << Answer::Result{"Prime number", tree(Tree::Text, a.text)};
        return a;
    }

    // ---- derivatives
    static const QRegularExpression second = re(R"(^(?:the\s+)?(second|third|2nd|3rd|zweite|dritte)\s+(?:derivative of|ableitung von)\s+(.*)$)");
    static const QRegularExpression deriveRe = starts(DERIVE);
    static const QRegularExpression by = re(R"(^(.*?)\s+(?:with respect to|wrt|by|nach|respecto a|par rapport à)\s+([a-zα-ω])$)");
    int order = 0;
    QString what;
    if (is(second)) {
        order = m.captured(1).startsWith('s', Qt::CaseInsensitive) || m.captured(1).startsWith('2') || m.captured(1).startsWith("zw", Qt::CaseInsensitive) ? 2 : 3;
        what = m.captured(2);
    } else if (is(deriveRe)) {
        order = 1;
        what = m.captured(1);
    }
    if (order) {
        QString x;
        if (const auto b = by.match(what); b.hasMatch()) {
            what = b.captured(1);
            x = b.captured(2);
        }
        static const QRegularExpression yIs = re(R"(^(?:y|[a-z]\([a-z]\))\s*=\s*(.+)$)");
        if (const auto y = yIs.match(what); y.hasMatch()) what = y.captured(1);
        const Reading r = read(what, false);
        if (!r.ok) return failed(r.error);
        Names bare = names;
        if (!x.isEmpty()) bare.values.remove(x);
        const Ex e = toEx(r.tree, bare, options);
        if (x.isEmpty()) x = unknownOf(symbols(e));
        if (x.isEmpty()) x = "x";
        Steps st;
        Ex d = e;
        T p = r.tree;
        for (int i = 0; i < order; ++i) {
            d = derivative(d, x, i == 0 || order < 3 ? &st : nullptr);
            p = tree(Tree::Derivative, {}, {p, tree(Tree::Name, x)});
        }
        Answer a;
        a.ok = true;
        a.kind = "derivative";
        a.problem = p;
        a.value = d;
        a.steps = st.list;
        a.text = a.fill = show(d);
        a.results << Answer::Result{"Derivative", fromEx(d)};
        const Ex f = factor(d);
        if (show(f) != a.text) a.results << Answer::Result{"Factored", fromEx(f)};
        if (symbols(e).size() <= 1) {
            a.curves << Curve{subs(e, sym(x), sym("x")), plain(r.tree, options)} << Curve{subs(d, sym(x), sym("x")), a.text};
        }
        return a;
    }

    // ---- integrals
    static const QRegularExpression integrateRe = starts(INTEGRATE);
    if (is(integrateRe)) {
        QString f = m.captured(1).trimmed(), x, lo, hi;
        static const QRegularExpression between = re(R"(^(.*?)\s+(?:from|between|von|desde|de)\s+(?:([a-z])\s*=\s*)?(\S+)\s+(?:to|and|bis|hasta|a|à)\s+(\S+)$)");
        if (const auto b = between.match(f); b.hasMatch()) {
            f = b.captured(1);
            x = b.captured(2);
            lo = b.captured(3);
            hi = b.captured(4);
        }
        if (const auto b = by.match(f); b.hasMatch()) {
            f = b.captured(1);
            x = b.captured(2);
        }
        static const QRegularExpression d = re(R"(^(.*?)\s*\bd([a-zθ])$)");
        if (const auto b = d.match(f); b.hasMatch() && !b.captured(1).isEmpty()) {
            f = b.captured(1);
            x = b.captured(2);
        }
        static const QRegularExpression glued = re(R"(^(.*[a-z0-9)])d([xyzt])$)");
        if (const auto b = glued.match(f); x.isEmpty() && b.hasMatch()) {
            f = b.captured(1);
            x = b.captured(2);
        }
        const Reading r = read(f, false);
        if (!r.ok) return failed(r.error);
        const Ex e = ex(r.tree);
        if (x.isEmpty()) x = unknownOf(symbols(e));
        if (x.isEmpty()) x = "x";
        QVector<T> l{r.tree, tree(Tree::Name, x)};
        if (!lo.isEmpty()) {
            const Reading a = read(lo, false), b = read(hi, false);
            if (!a.ok || !b.ok) return failed(a.ok ? b.error : a.error);
            l << a.tree << b.tree;
        }
        const T p = tree(Tree::Integral, {}, l);
        // ∫ as it is typed takes the same way
        s = "\x02";
        Answer a;
        a.problem = p;
        a.kind = "integral";
        Steps st;
        Reading plainIn;
        if (l.size() == 4) {
            const Definite df = integral(e, x, ex(l[2]), ex(l[3]), &st);
            if (df.diverges) return failed("This integral has no finite value");
            if (!df.known) return failed("No formula was found for this");
            Answer v = number(df.exact ? df.exact : real(df.number), plainIn, p);
            v.kind = "integral";
            v.steps = st.list;
            if (symbols(e).size() <= 1) v.curves << Curve{subs(e, sym(x), sym("x")), plain(r.tree, options)};
            if (const double f0 = realValue(ex(l[2])), t0 = realValue(ex(l[3])); std::isfinite(f0) && std::isfinite(t0) && f0 < t0) {
                v.from = f0;
                v.to = t0;
            }
            if (!df.exact) v.results << Answer::Result{"Note", tree(Tree::Text, tx("found by adding up; there is no short formula"))};
            return v;
        }
        const Ex F = integral(e, x, &st);
        if (!F) return failed("No formula was found for this");
        a.ok = true;
        a.steps = st.list;
        a.value = F;
        a.text = show(F) + " + C";
        a.fill = a.text;
        a.results << Answer::Result{"Integral", tree(Tree::Add, {}, {fromEx(F), tree(Tree::Name, "C")})};
        if (symbols(e).size() <= 1) a.curves << Curve{subs(e, sym(x), sym("x")), plain(r.tree, options)} << Curve{subs(F, sym(x), sym("x")), show(F)};
        return a;
    }

    // ---- limits
    static const QRegularExpression limA = re(R"(^(?:limit|lim|limit of|grenzwert von|límite de|limite de)\s+(?:of\s+)?(.*?)\s+(?:as|when|für|cuando|quand)\s+([a-zθ])\s*(?:->|→|to|approaches|gegen|tiende a|tend vers)\s*(\S+)(?:\s+from\s+(?:the\s+)?(left|right|below|above))?$)");
    static const QRegularExpression limB = re(R"(^(?:limit|lim)\s*_?\s*\(?\s*([a-zθ])\s*(?:->|→|\bto\b)\s*([^\s()]+)\s*\)?\s+(?:of\s+)?(.*)$)");
    QString limOf, limX, limTo, side;
    if (is(limA)) {
        limOf = m.captured(1);
        limX = m.captured(2);
        limTo = m.captured(3);
        side = m.captured(4).toLower();
    } else if (is(limB)) {
        limX = m.captured(1);
        limTo = m.captured(2);
        limOf = m.captured(3);
    }
    if (!limOf.isEmpty()) {
        int way = side == "left" || side == "below" ? -1 : side == "right" || side == "above" ? 1 : 0;
        if (limTo.size() > 1 && (limTo.endsWith('+') || limTo.endsWith('-'))) {
            way = limTo.endsWith('+') ? 1 : -1;
            limTo.chop(1);
        }
        const Reading f = read(limOf, false), to = read(limTo, false);
        if (!f.ok || !to.ok) return failed(f.ok ? to.error : f.error);
        Names bare = names;
        bare.values.remove(limX);
        const Ex e = toEx(f.tree, bare, options);
        Steps st;
        const Limit l = limit(e, limX, ex(to.tree), way, &st);
        const T p = tree(Tree::Lim, way > 0 ? "+" : way < 0 ? "-" : "", {f.tree, tree(Tree::Name, limX), to.tree});
        Answer a;
        if (l.none) {
            a.ok = true;
            a.kind = "limit";
            a.problem = p;
            a.text = a.fill = tx("there is none");
            a.results << Answer::Result{"Result", tree(Tree::Text, a.text)} << Answer::Result{"From the left", fromEx(l.left)} << Answer::Result{"From the right", fromEx(l.right)};
        } else if (!l.value) {
            return failed("No limit was found");
        } else {
            a = number(l.value, Reading(), p);
            a.kind = "limit";
            a.steps = st.list;
            if (l.number) a.results << Answer::Result{"Note", tree(Tree::Text, tx("found by coming closer"))};
        }
        if (symbols(e).size() <= 1) a.curves << Curve{subs(e, sym(limX), sym("x")), plain(f.tree, options)};
        return a;
    }

    // ---- series
    static const QRegularExpression taylorRe = re(R"(^taylor(?:\s+series)?(?:\s+of)?\s+(.*?)(?:\s+(?:at|around|about)\s+(?:([a-z])\s*=\s*)?(\S+))?(?:\s+(?:to|of|up to)?\s*order\s+(\d+))?$)");
    if (is(taylorRe)) {
        const Reading r = read(m.captured(1), false);
        if (!r.ok) return failed(r.error);
        const Ex e = ex(r.tree);
        const QString x = unknownOf(symbols(e));
        if (x.isEmpty()) return failed("There is no unknown in it");
        Ex at = num(0);
        if (!m.captured(3).isEmpty()) {
            const Reading c = read(m.captured(3), false);
            if (!c.ok) return failed(c.error);
            at = ex(c.tree);
        }
        const int n = m.captured(4).isEmpty() ? 5 : qBound(0, m.captured(4).toInt(), 12);
        const Ex t = taylor(e, x, at, n);
        Answer a;
        a.ok = true;
        a.kind = "expand";
        a.problem = r.tree;
        // lowest power first
        Exs terms = t->k == K::Add ? t->a : Exs{t};
        std::stable_sort(terms.begin(), terms.end(), [&](const Ex& p, const Ex& q) {
            auto deg = [&](const Ex& y) {
                int d = 0;
                const Exs fs = y->k == K::Mul ? y->a : Exs{y};
                for (auto& f : fs) {
                    if (f->k == K::Pow && isInt(f->a[1]) && has(f->a[0], x)) d = int(f->a[1]->q.num().toLong());
                    else if (has(f, x)) d = std::max(d, 1);
                }
                return d;
            };
            return deg(p) < deg(q);
        });
        QVector<T> l;
        for (auto& y : terms) l << fromEx(y);
        const T shown = l.size() == 1 ? l[0] : tree(Tree::Add, {}, l);
        a.text = a.fill = plain(shown, options);
        a.results << Answer::Result{"Taylor polynomial", shown};
        a.curves << Curve{subs(e, sym(x), sym("x")), plain(r.tree, options)} << Curve{subs(t, sym(x), sym("x")), a.text};
        return a;
    }

    // ---- sums in words
    static const QRegularExpression sumRe = re(R"(^(?:the\s+)?sum of\s+(.*?)\s+(?:from|for)\s+([a-z])\s*=\s*(\S+)\s+to\s+(\S+)$)");
    if (is(sumRe)) s = QString("sum(%1; %2; %3; %4)").arg(m.captured(1), m.captured(2), m.captured(3), m.captured(4));
    static const QRegularExpression sumTo = re(R"(^(?:the\s+)?sum of (?:all numbers from |the numbers from |numbers from )?(\d+) to (\d+)$)");
    if (is(sumTo)) s = QString("sum(k; k; %1; %2)").arg(m.captured(1), m.captured(2));
    static const QRegularExpression listRe = re(R"(^(?:the\s+)?(mean|average|median|stdev|standard deviation|variance|max|maximum|min|minimum|gcd|lcm|sum|product) of\s+(.*)$)");
    if (is(listRe)) {
        QString f = m.captured(1).toLower();
        f = f == "average" ? "mean" : f == "standard deviation" ? "stdev" : f == "maximum" ? "max" : f == "minimum" ? "min" : f;
        QString l = m.captured(2);
        l.replace(re(R"(\s+and\s+)"), ", ");
        if (!options.decimalComma || l.contains(", ") || l.contains(';')) l.replace(QRegularExpression(R"(,\s+)"), "; ");
        s = f + "(" + l + ")";
    }

    // ---- percentages in words
    static const QRegularExpression pctA = re(R"(^(.+?)\s+(?:is|as|ist)\s+(?:what|a|wie viel)?\s*%\s+(?:of|von)\s+(.+)$)"), pctB = re(R"(^(?:what\s+)?%\s+of\s+(.+?)\s+is\s+(.+)$)"),
                                    pctC = re(R"(^(?:%\s*)?(?:change|increase|decrease|difference)\s+(?:in %\s+)?from\s+(.+?)\s+to\s+(.+?)(?:\s+in\s+%)?$)");
    QString pa, pb;
    if (is(pctA)) {
        pa = m.captured(1);
        pb = m.captured(2);
    } else if (is(pctB)) {
        pa = m.captured(2);
        pb = m.captured(1);
    }
    const bool change = pa.isEmpty() && s.contains('%') && is(pctC);
    if (!pa.isEmpty() || change) {
        const QString f = change ? QString("((%2)-(%1))/(%1)*100").arg(m.captured(1), m.captured(2)) : QString("(%1)/(%2)*100").arg(pa, pb);
        Answer a = expression(f);
        if (!a.ok) return a;
        a.text += " %";
        a.fill += " %";
        a.value = mul(a.value, rat(1, 100));
        return a;
    }

    // ---- with values put in
    static const QRegularExpression where = re(R"(^(.*?)\s+(?:where|with|at|for|when|für|mit|pour|para|con)\s+((?:[a-zα-ω]\w*\s*=\s*[^,;]+)(?:(?:[,;]|\band\b)\s*[a-zα-ω]\w*\s*=\s*[^,;]+)*)$)");
    if (is(where)) {
        Engine in = *this;
        const QString f = m.captured(1);
        static const QRegularExpression sep = re(R"(\s*(?:[;]|,\s|\band\b)\s*)");
        bool ok = true;
        for (auto& p : m.captured(2).split(sep, Qt::SkipEmptyParts)) {
            const QString n = p.section('=', 0, 0).trimmed();
            const Reading r = read(p.section('=', 1).trimmed(), true);
            if (!r.ok) {
                ok = false;
                break;
            }
            in.names.values.insert(n, ex(r.tree));
        }
        if (ok) {
            const Answer a = in.expression(f);
            if (a.ok) return a;
        }
    }

    // ---- another measure, another way to write a number
    static const QRegularExpression convertRe = re(R"(^(?:convert\s+)?(.*\S)\s+(?:in|to|into|as|en)\s+(\S.*)$)");
    if (is(convertRe) && !s.contains('=')) {
        const QString left = m.captured(1), right = m.captured(2).trimmed().toLower();
        static const QHash<QString, int> bases = {{"hex", 16}, {"hexadecimal", 16}, {"binary", 2}, {"bin", 2}, {"octal", 8}, {"oct", 8}};
        if (bases.contains(right)) {
            const Reading r = read(left, false);
            if (r.ok) {
                const Ex e = ex(r.tree);
                if (!isInt(e)) return failed("Only whole numbers can be written like this");
                Answer a;
                a.ok = true;
                a.kind = "value";
                a.problem = r.tree;
                const int b = bases[right];
                a.text = a.fill = (e->q.sign() < 0 ? "-" : "") + QString(b == 16 ? "0x" : b == 2 ? "0b" : "0o") + e->q.num().abs().toString(b);
                a.value = e;
                a.results << Answer::Result{"Result", tree(Tree::Text, a.text)};
                return a;
            }
        }
        if (right == "fraction" || right == "a fraction" || right == "decimal" || right == "%" || right == "degrees" || right == "radians") {
            const Reading r = read(left, false);
            if (r.ok) {
                Ex e = simplify(ex(r.tree));
                if (right == "%") {
                    Answer a = number(mul(e, num(100)), r, r.tree);
                    a.text += " %";
                    a.fill += " %";
                    a.value = e;
                    return a;
                }
                if (right == "degrees") e = simplify(mul({e, num(180), pow(konst("pi"), num(-1))}));
                Answer a = number(e, r, r.tree);
                if (right == "degrees") {
                    a.text += QStringLiteral("°");
                    a.fill += QStringLiteral("°");
                }
                if (right.endsWith("fraction")) {
                    a.text = a.fill = show(e);
                    a.results.prepend(Answer::Result{"Fraction", fromEx(e)});
                }
                return a;
            }
        }
        Reading target = read(m.captured(2), 2);
        if (target.ok && target.units) {
            const Ex to = ex(target.tree);
            bool onlyUnits = true;
            std::function<void(const Ex&)> look = [&](const Ex& x) {
                if (x->k == K::Sym || x->k == K::Real) onlyUnits = false;
                for (auto& y : x->a) look(y);
            };
            look(to);
            if (onlyUnits) {
                Reading from = read(left, true);
                if (from.ok && !from.units && !hasUnits(ex(from.tree))) {  // 12 in cm
                    const Reading inches = read(left + " in", true);
                    if (inches.ok && m.captured(0).contains(re(R"(\sin\s)"))) from = inches;
                }
                if (!from.ok) return failed(from.error);
                const Ex e = ex(from.tree);
                Answer a;
                a.kind = "convert";
                a.problem = from.tree;
                Ex n;
                // temperatures have their zeros elsewhere
                auto only = [](const Ex& x, Ex* k) {
                    const Exs fs = x->k == K::Mul ? x->a : Exs{x};
                    QString u;
                    Exs r;
                    for (auto& f : fs) {
                        if (f->k == K::Unit && u.isEmpty()) u = f->name;
                        else r << f;
                    }
                    *k = mul(r);
                    return hasUnits(*k) ? QString() : u;
                };
                Ex k1, k2;
                const QString u1 = only(e, &k1), u2 = only(to, &k2);
                if (temperature(u1) && temperature(u2)) n = convertTemperature(k1, u1, u2);
                else n = convert(e, to);
                Reading r = from;
                r.decimals = true;
                const Answer v = number(n, r, from.tree);
                a.ok = true;
                const T ut = target.tree;
                a.text = v.text + " " + plain(ut, options);
                a.fill = v.fill + " " + plain(ut, options);
                a.value = mul(n, to);
                a.exact = v.exact;
                a.results << Answer::Result{"Result", tree(Tree::Mul, "quantity", {decimalTree(v.fill), ut})};
                return a;
            }
        }
    }

    // ---- functions and names
    static const QRegularExpression functionRe = re(R"(^([a-z][a-z0-9_]*)\(\s*([a-zα-ω](?:\s*[,;]\s*[a-zα-ω])*)\s*\)\s*:?=\s*(.+)$)");
    if (is(functionRe) && !isFunctionName(m.captured(1))) {
        Names::Function f;
        for (auto& x : m.captured(2).split(QRegularExpression(R"(\s*[,;]\s*)"), Qt::SkipEmptyParts)) f.args << x;
        Names bare = names;
        for (auto& x : f.args) bare.values.remove(x);
        bare.functions.remove(m.captured(1));
        const Reading r = parse(m.captured(3), bare, options, false);
        if (!r.ok) return failed(r.error);
        f.body = r.tree;
        const Ex e = toEx(r.tree, bare, options);
        names.functions.insert(m.captured(1), f);
        Answer a;
        a.ok = true;
        a.kind = "definition";
        a.name = m.captured(1);
        QVector<T> args;
        for (auto& x : f.args) args << tree(Tree::Name, x);
        a.problem = tree(Tree::Rel, "=", {tree(Tree::Call, a.name, args), r.tree});
        if (f.args.size() == 1) {
            const Answer g = graph(QString(m.captured(3)).replace(QRegularExpression("\\b" + f.args[0] + "\\b"), f.args[0]));
            a.curves = {Curve{subs(e, sym(f.args[0]), sym("x")), plain(r.tree, options)}};
            if (g.ok) a.results = g.results;
        }
        if (a.results.isEmpty()) a.results << Answer::Result{"Definition", a.problem};
        a.text = a.fill = show(simplify(e));
        return a;
    }
    static const QRegularExpression nameRe = re(R"(^([a-zα-ω][a-z0-9_α-ω]*)\s*:?=\s*(.+)$)");
    if (is(nameRe) && !question && !isFunctionName(m.captured(1)) && m.captured(1) != "pi" && !m.captured(2).contains('=') && !m.captured(2).contains('<') && !m.captured(2).contains('>')) {
        const QString n = m.captured(1), right = m.captured(2);
        const Reading r = read(right, true);
        if (r.ok) {
            Ex e;
            bool good = true;
            try {
                e = ex(r.tree);
            } catch (const Error& err) {
                if (n.size() > 1) return failed(err.text);
                good = false;
            }
            if (good) {
                const auto xs = symbols(e);
                if (n == "y" && xs.size() == 1 && xs[0] == "x") return graph(right);
                if (xs.isEmpty() || (n.size() > 1 && !xs.contains(n))) return definition(n, right);
            }
        } else if (n.size() > 1) {
            return failed(r.error);
        }
    }

    // ---- what is left: an equation, or something to work out
    static const QRegularExpression parts = re(R"(\s*;\s*|,\s+|\s+and\s+|\s+und\s+)");
    const QStringList several = s.split(parts, Qt::SkipEmptyParts);
    if (several.size() > 1 && std::all_of(several.begin(), several.end(), [](const QString& p) { return p.count('=') == 1 && !p.contains('<') && !p.contains('>'); })) return system(several);
    const QString tidy = tidyInput(latexy ? fromLatex(s) : s);
    if (tidy.contains('=') || tidy.contains('<') || (tidy.contains('>') && !tidy.contains("->"))) {
        const Reading r = read(s, 0);
        if (!r.ok || r.tree->k == Tree::Rel || r.tree->k == Tree::List) return equation(s);
    }
    Answer a = expression(s, question);
    // ∫ and d/dx typed as signs: their steps as well
    if (a.ok && a.problem) {
        const T p = a.problem;
        if (p->k == Tree::Integral && p->a.size() == 2) {
            Steps st;
            const Ex f = ex(p->a[0]), F = integral(f, p->a[1]->s, &st);
            if (F) {
                a.kind = "integral";
                a.steps = st.list;
                a.text = a.fill = show(F) + " + C";
                a.results = {Answer::Result{"Integral", tree(Tree::Add, {}, {fromEx(F), tree(Tree::Name, "C")})}};
                a.curves = {};
                if (symbols(f).size() <= 1) a.curves << Curve{subs(f, sym(p->a[1]->s), sym("x")), plain(p->a[0], options)} << Curve{subs(F, sym(p->a[1]->s), sym("x")), show(F)};
            }
        } else if (p->k == Tree::Integral) {
            Steps st;
            integral(ex(p->a[0]), p->a[1]->s, ex(p->a[2]), ex(p->a[3]), &st);
            a.kind = "integral";
            a.steps = st.list;
        } else if (p->k == Tree::Derivative && p->a[0]->k != Tree::Derivative) {
            Steps st;
            derivative(ex(p->a[0]), p->a[1]->s, &st);
            a.kind = "derivative";
            a.steps = st.list;
            if (!a.results.isEmpty()) a.results[0].label = "Derivative";
        } else if (p->k == Tree::Lim) {
            Steps st;
            limit(ex(p->a[0]), p->a[1]->s, ex(p->a[2]), 0, &st);
            a.kind = "limit";
            a.steps = st.list;
        }
    }
    return a;
}

// ---------------------------------------------------------------- finding it
bool lastNumber(const QString& line, const Options& o, Rat* q) {
    static const QRegularExpression dot(R"((?<![\w.,])[-−]?\d{1,3}(?:,\d{3})+(?:\.\d+)?(?![\w,]|\.\d)|(?<![\w.,])[-−]?\d+(?:\.\d+)?(?![\w,]|\.\d))"), comma(R"((?<![\w.,])[-−]?\d{1,3}(?:\.\d{3})+(?:,\d+)?(?![\w.]|,\d)|(?<![\w.,])[-−]?\d+(?:,\d+)?(?![\w.]|,\d))");
    auto it = (o.decimalComma ? comma : dot).globalMatch(line);
    QString last;
    while (it.hasNext()) last = it.next().captured();
    if (last.isEmpty()) return false;
    last.replace(QChar(0x2212), '-');
    if (o.decimalComma) last.remove('.').replace(',', '.');
    else last.remove(',');
    const bool minus = last.startsWith('-');
    if (minus) last = last.mid(1);
    bool ok = false;
    *q = Rat::parse(last, &ok);
    if (minus) *q = -*q;
    return ok;
}

namespace {
bool dateLike(const QString& s) {
    static const QRegularExpression r(R"(^\s*\d{1,4}\s*([-/.])\s*\d{1,2}(\s*\1\s*\d{1,4})?\s*$)");
    return r.match(s).hasMatch();
}
// 12/05, 555-1234, 9-5: what only has those signs is hardly ever meant to be worked out
bool onlyWeakSigns(const QString& s) {
    for (QChar c : s)
        if (!(c.isDigit() || c.isSpace() || c == '-' || c == '/' || c == '.' || c == ',' || c == ':')) return false;
    return true;
}
}  // namespace

Found find(const QString& whole, const Engine& e) {
    Found f;
    if (whole.size() > 600) return f;
    static const QRegularExpression marks(R"(^(\s*(?:>\s*)*(?:#{1,6}\s+)?(?:[-*+•]\s+(?:\[[ xX]\]\s*)?|\(?\d{1,3}[.)]\s+|[a-hA-H][.)]\s+)?))");
    int start = int(marks.match(whole).capturedLength());
    QString line = whole.mid(start);
    while (!line.isEmpty() && line.back().isSpace()) line.chop(1);
    if (line.size() < 2) return f;
    // $...$
    static const QRegularExpression dollars(R"(\$\$?([^$]+)\$\$?)");
    if (const auto m = dollars.match(line); m.hasMatch() && (m.captured(1).contains('\\') || m.captured(1).contains('^') || m.captured(1).contains(QRegularExpression("[a-zA-Z]")))) {
        const Reading r = parse(m.captured(1), e.names, e.options, false);
        if (r.ok && r.operators > 0) {
            f.found = true;
            f.start = start + int(m.capturedStart());
            f.length = int(m.capturedLength());
            f.problem = m.captured(1);
            return f;
        }
    }
    // money
    static const QRegularExpression money(R"(([$€£¥])\s?(?=\d)|(?<=\d)\s?([$€£¥])(?=\s|$|[-+*/)=?]))");
    QString text = line;
    {
        QString sign;
        bool mixed = false, first = false;
        auto it = money.globalMatch(line);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString c = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
            if (sign.isEmpty()) {
                sign = c;
                first = !m.captured(1).isEmpty();
            } else if (sign != c) {
                mixed = true;
            }
        }
        if (!sign.isEmpty() && !mixed) {
            f.currency = sign;
            f.currencyFirst = first;
            // the places stay the same
            text = line;
            for (QChar& c : text)
                if (c == sign[0]) c = ' ';
            if (!first) text.replace(QRegularExpression(R"((\d)\s+(?=[-+*/)=?]|$))"), "\\1 ");
        }
    }
    auto hit = [&](int at, int length, const QString& problem) {
        f.found = true;
        f.start = start + at;
        f.length = length;
        f.problem = problem.trimmed();
    };
    if (matrix::looks(text, e.names)) {
        static const QRegularExpression ends(R"(\s*=\s*\??\s*$)");
        const auto m = ends.match(text);
        const bool asked = m.hasMatch() && m.capturedLength() > 0;
        const QString body = asked ? text.left(m.capturedStart()) : text;
        QString name, right;
        bool works = false;
        static const QRegularExpression ax(R"(^(?:solve\s+)?(.+?)\s*\*?\s*([\p{Ll}])\s*=\s*(.+)$)", QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::CaseInsensitiveOption);
        if (!asked && matrix::defines(body, &name, &right) && matrix::readable(right, e.names, e.options, &works)) {
            hit(0, int(line.size()), body);
            f.defines = !works;
            return f;
        }
        if (const auto q = ax.match(body); !asked && q.hasMatch() && matrix::readable(q.captured(1), e.names, e.options) && matrix::readable(q.captured(3), e.names, e.options)) {
            hit(0, int(line.size()), body);
            return f;
        }
        // it may follow some words
        static const QRegularExpression word(R"(\s+|:\s*)");
        QList<int> begins{0};
        for (auto it = word.globalMatch(body); it.hasNext() && begins.size() < 10;) begins << int(it.next().capturedEnd());
        for (int b : std::as_const(begins)) {
            if (!matrix::readable(body.mid(b), e.names, e.options, &works) || !(works || asked)) continue;
            if (b > 0 && !asked) break;  // a sentence
            hit(b, int(line.size()) - b, body.mid(b));
            f.asks = asked;
            return f;
        }
    }
    auto knownNames = [&](const Reading& r) {  // every letter has a value
        for (auto& n : r.names)
            if (!e.names.values.contains(n)) return false;
        return true;
    };

    // ---- "... ="
    static const QRegularExpression asks(R"(\s*=\s*\??\s*$)");
    if (const auto m = asks.match(text); m.hasMatch() && !text.endsWith("<=") && !text.endsWith(">=") && !text.endsWith("!=") && !text.endsWith("==")) {
        const QString body = text.left(m.capturedStart());
        static const QRegularExpression total = re(R"(^(total|sum|summe|gesamt|suma|somme|average|mean|durchschnitt|promedio|moyenne)\s*:?\s*$)");
        if (const auto t = total.match(body.trimmed()); t.hasMatch() && !e.names.known(t.captured(1))) {
            f.found = f.asks = f.total = true;
            const QString w = t.captured(1).toLower();
            f.totalKind = w == "average" || w == "mean" || w == "durchschnitt" || w == "promedio" || w == "moyenne" ? "mean" : "sum";
            f.start = start;
            f.length = int(line.size());
            f.problem = t.captured(1);
            return f;
        }
        // what is asked may follow some words
        static const QRegularExpression ask = re(R"(^(?:what is|what's|how much is|calculate|compute|evaluate|berechne|was ist|calcula|calcule)\s+)");
        QList<int> begins{0};
        if (const auto a = ask.match(body); a.hasMatch()) begins << int(a.capturedLength());
        static const QRegularExpression word(R"(\s+|:\s*)");
        auto it = word.globalMatch(body);
        while (it.hasNext() && begins.size() < 14) begins << int(it.next().capturedEnd());
        for (int b : std::as_const(begins)) {
            const QString p = body.mid(b);
            if (p.trimmed().isEmpty() || p.contains('=')) continue;
            const Reading r = parse(wordsToSigns(p), e.names, e.options, true);
            Engine probe = e;
            const bool named = r.ok && r.tree->k == Tree::Name && e.names.values.contains(r.tree->s);
            bool good = r.ok && !r.guessed && (r.operators > 0 || named || (r.tree->k == Tree::Percent));
            // a conversion or percentages
            if (!good && !r.ok) {
                static const QRegularExpression phrase = re(R"(\d.*\s(?:in|to|as|of|off|on|en)\s|%|\bchoose\b|\bof\s+\d)");
                if (phrase.match(p).hasMatch()) {
                    probe.budget = 200'000;
                    good = probe.answer(p).ok;
                }
            }
            if (!good) continue;
            if (b > 0 && r.ok && r.tree->k == Tree::Neg && body.mid(0, b).trimmed().back().isLetterOrNumber()) continue;  // "item - 5"
            f.asks = true;
            hit(b, int(line.size()) - b, p);
            return f;
        }
        // an equation that isn't finished
        f.currency.clear();
        return f;
    }

    // ---- commands
    static const QRegularExpression command("\\b(" + SOLVE + "|" + SIMPLIFY + "|" + FACTOR + "|" + EXPAND + "|" + DERIVE + "|" + INTEGRATE + "|" + LIMIT + "|lim|" + PLOT + "|taylor|prime factors of)\\b", QRegularExpression::CaseInsensitiveOption);
    auto it = command.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        QString rest = text.mid(m.capturedStart());
        if (!rest.contains(QRegularExpression(R"([0-9+*/^=()²³√∫<>]|\bx\b|→)"))) continue;
        // words after it don't belong to it
        for (int cut = 0; cut < 7; ++cut) {
            Engine probe = e;
            probe.budget = 250'000;
            // quickly: does it read at all?
            const Answer a = probe.answer(rest);
            static const QSet<QString> unread = {"This can't be read", "There is nothing to work out", "Something is missing at the end", "A sign is missing between these", "This isn't an equation", "There is no unknown in it", "A bracket is missing", "There is a bracket too many"};
            const bool read = a.ok || !(unread.contains(a.error) || a.error.contains("isn't known") || a.error.contains("needs brackets") || a.error.contains("isn't in it"));
            if (read) {
                const bool something = a.ok ? (a.kind != "value" || true) : true;
                // "graph a" says nothing
                if (something && rest.contains(QRegularExpression(R"([0-9+\-*/^=(²³√∫<>]|→)"))) {
                    hit(int(m.capturedStart()), int(rest.size()), rest);
                    return f;
                }
            }
            const int sp = int(rest.trimmed().lastIndexOf(QRegularExpression(R"([\s,.;:!?])")));
            if (sp <= m.capturedLength()) break;
            rest = rest.left(sp);
        }
    }

    // ---- questions
    static const QRegularExpression question = re(R"(\b(?:what is|what's|how much is|calculate|compute|evaluate|work out|berechne|was ist|wie viel ist|calcula|cuánto es|calcule|combien font)\s+(.+?)\s*[?.]?$)");
    if (const auto m = question.match(text); m.hasMatch()) {
        QString p = m.captured(1);
        static const QRegularExpression the = re(R"(^(?:the|of)\s+)");
        p.remove(the);
        if (p.contains(QRegularExpression(R"(\d)"))) {
            const QString w = wordsToSigns(p);
            const Reading r = parse(w, e.names, e.options, true);
            bool good = r.ok && !r.guessed && r.operators > 0 && knownNames(r);
            if (!good) {
                Engine probe = e;
                probe.budget = 200'000;
                const Answer a = probe.answer(p);
                good = a.ok && (a.kind == "convert" || a.kind == "value" || a.kind == "integral" || a.kind == "limit" || a.kind == "derivative" || a.kind == "check");
            }
            if (good) {
                hit(int(m.capturedStart(1)), int(m.capturedLength(1)), p);
                return f;
            }
        }
    }

    // ---- names and functions: "price = 80", "f(x) = x²"
    static const QRegularExpression functionRe = re(R"(^([a-z][a-z0-9_]*)\(\s*[a-zα-ω](?:\s*[,;]\s*[a-zα-ω])*\s*\)\s*:?=\s*(\S.*)$)");
    if (const auto m = functionRe.match(text); m.hasMatch() && !isFunctionName(m.captured(1))) {
        const Reading r = parse(m.captured(2), e.names, e.options, false);
        if (r.ok) {
            hit(0, int(line.size()), text);
            f.defines = true;
            return f;
        }
    }
    static const QRegularExpression nameRe = re(R"(^([a-zα-ω][a-z0-9_α-ω]*)\s*:?=\s*([^=<>]+)$)");
    if (const auto m = nameRe.match(text); m.hasMatch() && !isFunctionName(m.captured(1)) && m.captured(1) != "pi") {
        const QString n = m.captured(1);
        const Reading r = parse(m.captured(2), e.names, e.options, true);
        if (r.ok && !r.guessed && r.tree->k != Tree::List) {
            const bool known = knownNames(r);
            if (known) {
                hit(0, int(line.size()), text);
                f.defines = r.operators == 0;  // nothing to work out
                return f;
            }
            if (n == "y" && r.names.size() == 1 && r.names.contains("x") && r.operators > 0) {
                hit(0, int(line.size()), text);
                return f;
            }
        }
        if (!r.ok) {  // rate = 5 km in m
            Engine probe = e;
            probe.budget = 100'000;
            if (n.size() > 1 && m.captured(2).contains(QRegularExpression(R"(\d)")) && probe.answer(m.captured(2)).ok) {
                // the right side is a phrase
            }
        }
    }

    // ---- equations
    const QString tidy = tidyInput(text.contains('\\') ? fromLatex(text) : text);
    static const QRegularExpression relation(R"(^[^=<>!]+(=|<=|>=|<|>)[^=<>!]+$)");
    if (const auto m = relation.match(QString(tidy).replace("!=", "~")); m.hasMatch() && !tidy.contains("->") && !tidy.contains("=>")) {
        const Reading r = parse(text, e.names, e.options, false);
        static const QRegularExpression wordy(R"([A-Za-z]{4,})");
        if (r.ok && r.tree->k == Tree::Rel && !r.names.isEmpty()) {
            // a single letter on one side and nothing to work out on the other: not a problem
            const T l = r.tree->a[0], rr = r.tree->a[1];
            const bool trivial = (l->k == Tree::Name && rr->k == Tree::Name) || (l->k == Tree::Name && rr->k == Tree::Number) || (l->k == Tree::Number && rr->k == Tree::Name);
            // a formula: E = m c²
            const bool formula = m.captured(1) == "=" && r.names.size() > 1 && ((l->k == Tree::Name && l->s != "x" && l->s != "y" && l->s != "z") || (rr->k == Tree::Name && rr->s != "x" && rr->s != "y" && rr->s != "z"));
            const bool digits = text.contains(QRegularExpression(R"(\d)"));
            if (!trivial && !formula && r.operators > 0 && (digits || r.names.size() > 1) && !(r.guessed && !digits)) {
                hit(0, int(line.size()), text);
                f.unknowns = QVector<QString>(r.names.begin(), r.names.end());
                for (int i = int(f.unknowns.size()) - 1; i >= 0; --i)
                    if (e.names.values.contains(f.unknowns[i])) f.unknowns.removeAt(i);
                f.equation = f.unknowns.size() > 1;
                if (f.equation && m.captured(1) != "=") f.found = false;
                return f;
            }
        }
        f.currency.clear();
        return f;
    }

    // ---- something to work out, without an equals sign
    if (!dateLike(text) && !onlyWeakSigns(text) && text.contains(QRegularExpression(R"([\dπ√])"))) {
        const Reading r = parse(text, e.names, e.options, true);
        if (r.ok && !r.guessed && r.tree->k != Tree::Rel && r.tree->k != Tree::List) {
            const bool strong = text.contains(QRegularExpression(R"([+*×·÷^√∛∫!²³π(])")) || text.contains(QRegularExpression(R"(\d\s*%\s*(of|off|on|von)\b)"));
            const bool named = !r.names.isEmpty() ? knownNames(r) : true;
            static const QRegularExpression two(R"(\d|π|√)");
            if (r.operators > 0 && named && (strong || (r.units && r.operators > 0))) {
                hit(0, int(line.size()), text);
                return f;
            }
            bool usesName = false;
            for (auto n = e.names.values.begin(); n != e.names.values.end(); ++n)
                if (text.contains(QRegularExpression("\\b" + QRegularExpression::escape(n.key()) + "\\b"))) usesName = true;
            if (r.operators > 0 && named && usesName) {
                hit(0, int(line.size()), text);
                return f;
            }
            if (r.tree->k == Tree::Integral || r.tree->k == Tree::Derivative) {
                hit(0, int(line.size()), text);
                return f;
            }
        } else if (!r.ok) {
            static const QRegularExpression convertRe = re(R"(^[-+]?[\d.,()]+\s*[a-zµ°Ω/²³^0-9* ]+\s+(?:in|to|into|en)\s+[a-zµ°Ω/²³^0-9* ]+$)"), pct = re(R"(^\S+\s+(?:is|as)\s+what\s+(?:%|percent)\s+of\s+\S+$)");
            if (convertRe.match(text).hasMatch() || pct.match(text).hasMatch()) {
                Engine probe = e;
                probe.budget = 100'000;
                const Answer a = probe.answer(text);
                if (a.ok && (a.kind == "convert" || a.kind == "value")) {
                    hit(0, int(line.size()), text);
                    return f;
                }
            }
        }
    } else if (text.contains(QChar(0x222b)) || text.startsWith("d/d")) {
        const Reading r = parse(text, e.names, e.options, false);
        if (r.ok && (r.tree->k == Tree::Integral || r.tree->k == Tree::Derivative)) {
            hit(0, int(line.size()), text);
            return f;
        }
    } else if (!e.names.values.isEmpty() && text.contains(QRegularExpression(R"([-+*/×÷])"))) {  // price * rate
        const Reading r = parse(text, e.names, e.options, true);
        if (r.ok && !r.guessed && r.operators > 0 && knownNames(r) && r.tree->k != Tree::Rel && r.tree->k != Tree::List) {
            bool usesName = false;
            for (auto n = e.names.values.begin(); n != e.names.values.end(); ++n)
                if (text.contains(QRegularExpression("\\b" + QRegularExpression::escape(n.key()) + "\\b"))) usesName = true;
            if (usesName) {
                hit(0, int(line.size()), text);
                return f;
            }
        }
    }
    f.currency.clear();
    return f;
}

QString withCurrency(const QString& n, const Found& f, const Options& o) {
    if (f.currency.isEmpty()) return n;
    QString s = n;
    // cents
    const QChar point = o.decimalComma ? ',' : '.';
    const int p = int(s.indexOf(point));
    bool plainNumber = !s.isEmpty();
    for (QChar c : s) plainNumber = plainNumber && (c.isDigit() || c == point || c == QChar(0x2212));
    if (!plainNumber) return n;
    if (p >= 0 && s.size() - p - 1 < 2) s += '0';
    else if (p >= 0 && s.size() - p - 1 > 2) {
        bool ok = false;
        QString t = s;
        t.replace(QChar(0x2212), '-').replace(',', '.');
        const double v = t.toDouble(&ok);
        if (ok) {
            s = QString::number(v, 'f', 2);
            s.replace('-', QChar(0x2212));
            if (o.decimalComma) s.replace('.', ',');
        }
    }
    return f.currencyFirst ? (s.startsWith(QChar(0x2212)) ? QStringLiteral("−") + f.currency + s.mid(1) : f.currency + s) : s + " " + f.currency;
}

QVector<LineAnswer> answers(const QStringList& lines, const Options& o, bool everything, const std::function<bool()>& cancelled, Names* after) {
    QVector<LineAnswer> out;
    Engine e;
    e.options = o;
    e.budget = 400'000;
    // equations that follow each other belong together
    QVector<QPair<int, Found>> block;
    auto closeBlock = [&]() {
        if (block.isEmpty()) return;
        QSet<QString> unknowns;
        for (auto& [l, f] : block)
            for (auto& x : f.unknowns) unknowns.insert(x);
        if (block.size() >= 2 && unknowns.size() >= 2 && block.size() >= unknowns.size()) {
            QStringList eqs;
            for (auto& [l, f] : block) eqs << f.problem;
            LineAnswer a;
            a.line = block.last().first;
            a.found = block.last().second;
            a.found.problem = eqs.join("\n");
            a.answer = e.system(eqs);
            a.shown = a.answer.text;
            if (a.answer.ok) out << a;
        }
        block.clear();
    };
    QStringList columnText;
    QVector<Rat> column;
    bool afterTotal = false, cents = false;
    static const QRegularExpression centsRe = re(R"(\d[.,]\d\d(?!\d))");
    for (int i = 0; i < lines.size(); ++i) {
        if (cancelled && cancelled()) return out;
        const QString& line = lines[i];
        if (line.trimmed().isEmpty()) {
            closeBlock();
            column.clear();
            afterTotal = cents = false;
            continue;
        }
        Found f;
        {
            Budget b(400'000);
            try {
                f = find(line, e);
            } catch (const Stop&) {
            } catch (const Error&) {
            }
        }
        if (!f.found || !f.equation) closeBlock();
        if (f.found && f.equation) {
            block.append({i, f});
            continue;
        }
        bool counted = false;
        if (f.found) {
            LineAnswer a;
            a.line = i;
            a.found = f;
            if (f.total) {
                if (!column.isEmpty()) {
                    Exs l;
                    for (auto& q : column) l << num(q);
                    a.answer.ok = true;
                    a.answer.kind = "value";
                    const Ex v = f.totalKind == "mean" ? div(add(l), num(column.size())) : add(l);
                    bool exact = false;
                    a.answer.value = v;
                    QString sum = decimal(v->q, o, &exact);
                    if (cents) {  // 10.50, as the others are
                        const QChar point = o.decimalComma ? ',' : '.';
                        const int at = int(sum.indexOf(point));
                        if (at < 0) sum += point + QStringLiteral("00");
                        else if (sum.size() - at == 2) sum += '0';
                    }
                    a.answer.text = a.answer.fill = sum;
                    QVector<T> ts;
                    for (auto& x : l) ts << fromEx(x);
                    a.answer.problem = ts.size() == 1 ? ts[0] : tree(Tree::Add, {}, ts);
                    a.answer.results << Answer::Result{f.totalKind == "mean" ? "Average" : "Sum", fromEx(v)} << Answer::Result{"Numbers", tree(Tree::Number, QString::number(column.size()))};
                }
                column.clear();
                afterTotal = true;
                cents = false;
            } else {
                a.answer = e.answer(f.problem);
                counted = true;  // an equation's numbers aren't amounts
                if (a.answer.ok && a.answer.value && a.answer.value->k == K::Num) column << a.answer.value->q;
            }
            if (a.answer.ok && !f.defines && (f.asks || everything || f.total)) {
                a.shown = withCurrency(f.asks ? a.answer.fill : a.answer.text, f, o);
                // the value of what was given a name
                if (!a.answer.name.isEmpty() && !f.asks && a.answer.kind != "graph") a.shown = withCurrency(a.answer.text, f, o);
                if (!a.shown.isEmpty()) out << a;
            }
        }
        if (!counted && !f.total && !afterTotal) {
            Rat q;
            if (!line.trimmed().startsWith('#') && lastNumber(line, o, &q)) column << q;
            if (line.contains(centsRe)) cents = true;
        }
        if (counted && line.contains(centsRe)) cents = true;
        if (!f.total) afterTotal = false;
    }
    closeBlock();
    if (after) *after = e.names;
    std::sort(out.begin(), out.end(), [](const LineAnswer& a, const LineAnswer& b) { return a.line < b.line; });
    return out;
}
}  // namespace cas
