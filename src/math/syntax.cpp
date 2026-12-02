#include "syntax.h"

#include <QHash>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

#include "algebra.h"
#include "calculus.h"
#include "units.h"

namespace cas {
T tree(Tree::Kind k, const QString& s, const QVector<T>& a, bool dot) {
    auto t = std::make_shared<Tree>();
    t->k = k;
    t->s = s;
    t->a = a;
    t->dot = dot;
    for (auto& x : a)
        if (x && x->deep >= t->deep) t->deep = x->deep + 1;
    return t;
}

namespace {
const QHash<QString, QString>& functionNames() {
    static const QHash<QString, QString> h = {
        {"sin", "sin"},     {"cos", "cos"},     {"tan", "tan"},       {"tg", "tan"},        {"sec", "sec"},         {"csc", "csc"},        {"cosec", "csc"},    {"cot", "cot"},       {"asin", "asin"},   {"arcsin", "asin"},
        {"sen", "sin"},     {"acos", "acos"},   {"arccos", "acos"},   {"atan", "atan"},     {"arctan", "atan"},     {"atan2", "atan2"},    {"sinh", "sinh"},    {"cosh", "cosh"},     {"tanh", "tanh"},   {"asinh", "asinh"},
        {"arsinh", "asinh"}, {"acosh", "acosh"}, {"arcosh", "acosh"}, {"atanh", "atanh"},   {"artanh", "atanh"},    {"ln", "ln"},          {"log", "log"},      {"lg", "log"},        {"log10", "log"},   {"log2", "log2"},
        {"ld", "log2"},     {"exp", "exp"},     {"sqrt", "sqrt"},     {"cbrt", "cbrt"},     {"root", "root"},       {"abs", "abs"},        {"floor", "floor"},  {"ceil", "ceil"},     {"ceiling", "ceil"}, {"round", "round"},
        {"sign", "sign"},   {"sgn", "sign"},    {"min", "min"},       {"max", "max"},       {"gcd", "gcd"},         {"gcf", "gcd"},        {"hcf", "gcd"},      {"lcm", "lcm"},       {"mod", "mod"},     {"factorial", "factorial"},
        {"ncr", "ncr"},     {"nCr", "ncr"},     {"choose", "ncr"},    {"binom", "ncr"},     {"npr", "npr"},         {"nPr", "npr"},        {"mean", "mean"},    {"avg", "mean"},      {"average", "mean"}, {"median", "median"},
        {"stdev", "stdev"}, {"std", "stdev"},   {"pstdev", "pstdev"}, {"variance", "variance"}, {"var", "variance"}, {"pvariance", "pvariance"}, {"gamma", "gamma"}, {"re", "re"},       {"im", "im"},       {"conj", "conj"},
        {"isprime", "isprime"}, {"pow", "pow"}, {"sum", "sum"},       {"product", "product"}, {"prod", "product"},  {"total", "sum"},      {"int", "int"},      {"integrate", "int"}, {"integral", "int"}, {"diff", "diff"},
        {"derivative", "diff"}, {"lim", "lim"}, {"limit", "lim"}};
    return h;
}
// those that need no brackets
bool prefixFunction(const QString& f) {
    static const QSet<QString> s = {"sin", "cos", "tan", "sec", "csc", "cot", "asin", "acos", "atan", "sinh", "cosh", "tanh", "asinh", "acosh", "atanh", "ln", "log", "log2", "exp", "sqrt", "cbrt", "abs"};
    return s.contains(f);
}
const QString GREEK = QStringLiteral("αβγδεζηθικλμνξπρστυφχψωΔΘΛΞΣΦΨΩ");
}  // namespace

bool isFunctionName(const QString& n) { return functionNames().contains(n); }

// ---------------------------------------------------------------- one way to write it
QString tidyInput(const QString& in) {
    static const QHash<QChar, QString> plainOf = {
        {QChar(0x2212), "-"}, {QChar(0x2013), "-"}, {QChar(0x00d7), "*"}, {QChar(0x22c5), "*"}, {QChar(0x00b7), "*"}, {QChar(0x2219), "*"}, {QChar(0x00f7), "/"}, {QChar(0x2215), "/"}, {QChar(0x2044), "/"},
        {QChar(0x2264), "<="}, {QChar(0x2265), ">="}, {QChar(0x2260), "!="}, {QChar(0x221e), " inf "}, {QChar(0x00a0), " "}, {QChar(0x2009), " "}, {QChar(0x202f), " "}, {QChar(0x00ba), "°"}, {QChar(0x221b), "∛"},
        {QChar(0x2126), "Ω"}, {QChar(0x00b5), "µ"}, {QChar(0x2192), "->"}, {QChar(0x2032), "'"}, {QChar(0x2019), "'"}};
    static const QString sup = QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹"), sub = QStringLiteral("₀₁₂₃₄₅₆₇₈₉");
    static const QHash<QChar, QString> vulgar = {{QChar(0x00bd), "1/2"}, {QChar(0x00bc), "1/4"}, {QChar(0x00be), "3/4"}, {QChar(0x2153), "1/3"}, {QChar(0x2154), "2/3"}, {QChar(0x2155), "1/5"}, {QChar(0x2156), "2/5"}, {QChar(0x2157), "3/5"},
                                                 {QChar(0x2158), "4/5"}, {QChar(0x2159), "1/6"}, {QChar(0x215a), "5/6"}, {QChar(0x215b), "1/8"}, {QChar(0x215c), "3/8"}, {QChar(0x215d), "5/8"}, {QChar(0x215e), "7/8"}};
    QString out;
    for (int i = 0; i < in.size(); ++i) {
        const QChar c = in[i];
        if (const int d = int(sup.indexOf(c)); d >= 0 || c == QChar(0x207b) || c == QChar(0x207f)) {  // x², x⁻¹, xⁿ
            QString e;
            while (i < in.size()) {
                const int k = int(sup.indexOf(in[i]));
                if (k >= 0) e += QString::number(k);
                else if (in[i] == QChar(0x207b)) e += '-';
                else if (in[i] == QChar(0x207a)) e += '+';
                else if (in[i] == QChar(0x207f)) e += 'n';
                else break;
                ++i;
            }
            --i;
            out += "^(" + e + ")";
            continue;
        }
        if (const int d = int(sub.indexOf(c)); d >= 0) {
            if (out.isEmpty() || !out.back().isDigit() || i == 0 || sub.indexOf(in[i - 1]) < 0) out += '_';
            out += QString::number(d);
            continue;
        }
        if (auto v = vulgar.constFind(c); v != vulgar.constEnd()) {
            int k = int(out.size());
            while (k > 0 && out[k - 1].isDigit()) --k;
            if (k < out.size()) out = out.left(k) + "(" + out.mid(k) + "+" + *v + ")";
            else out += "(" + *v + ")";
            continue;
        }
        if (auto p = plainOf.constFind(c); p != plainOf.constEnd()) {
            out += *p;
            continue;
        }
        if (c == '*' && i + 1 < in.size() && in[i + 1] == '*') {
            out += '^';
            ++i;
            continue;
        }
        out += c;
    }
    return out;
}

QString fromLatex(const QString& in) {
    QString s = in;
    for (const char* x : {"\\left", "\\right", "\\displaystyle", "\\,", "\\;", "\\!", "\\:", "\\quad", "\\limits", "$"}) s.replace(QLatin1String(x), QLatin1String(" "));
    s.replace("\\(", " ").replace("\\)", " ").replace("\\[", " ").replace("\\]", " ").replace("\\%", "%").replace("^\\circ", "°").replace("^{\\circ}", "°").replace("\\degree", "°");
    static const QPair<const char*, const char*> words[] = {
        {"cdot", "*"}, {"times", "*"}, {"div", "/"}, {"pm", "±"}, {"leq", "<="}, {"le", "<="}, {"geq", ">="}, {"ge", ">="}, {"neq", "!="}, {"ne", "!="}, {"infty", " inf "}, {"pi", "π"}, {"theta", "θ"}, {"alpha", "α"}, {"beta", "β"},
        {"gamma", "γ"}, {"delta", "δ"}, {"lambda", "λ"}, {"mu", "μ"}, {"phi", "φ"}, {"varphi", "φ"}, {"omega", "ω"}, {"rho", "ρ"}, {"sigma", "σ"}, {"tau", "τ"}, {"epsilon", "ε"}, {"to", "->"}, {"rightarrow", "->"}, {"lvert", "|"}, {"rvert", "|"}, {"mid", "|"}};
    QString out;
    auto group = [](const QString& t, int* i) -> QString {  // {...} or one character
        while (*i < t.size() && t[*i] == ' ') ++*i;
        if (*i >= t.size()) return {};
        if (t[*i] != '{') {
            if (t[*i] == '\\') {
                const int b = (*i)++;
                while (*i < t.size() && t[*i].isLetter()) ++*i;
                return t.mid(b, *i - b);
            }
            return t.mid((*i)++, 1);
        }
        int depth = 0;
        const int b = *i + 1;
        for (; *i < t.size(); ++*i) {
            if (t[*i] == '{') ++depth;
            if (t[*i] == '}' && --depth == 0) {
                const QString r = t.mid(b, *i - b);
                ++*i;
                return r;
            }
        }
        return t.mid(b);
    };
    for (int i = 0; i < s.size();) {
        if (s[i] == '\\') {
            int e = i + 1;
            while (e < s.size() && s[e].isLetter()) ++e;
            const QString w = s.mid(i + 1, e - i - 1);
            i = e;
            if (w == "frac" || w == "dfrac" || w == "tfrac") {
                const QString a = group(s, &i), b = group(s, &i);
                // d/dx, d²/dx²
                static const QRegularExpression below(R"(^d\s*([a-zA-Z])(?:\s*\^\s*\{?\s*\d\s*\}?)?$)"), above(R"(^d(?:\s*\^\s*\{?\s*(\d)\s*\}?)?$)");
                const auto up = above.match(a.trimmed()), down = below.match(b.trimmed());
                if (up.hasMatch() && down.hasMatch()) {
                    const QString n = up.captured(1);
                    out += n.isEmpty() ? " d/d" + down.captured(1) + " " : " d^" + n + "/d" + down.captured(1) + "^" + n + " ";
                } else {
                    out += "((" + fromLatex(a) + ")/(" + fromLatex(b) + "))";
                }
            } else if (w == "sqrt") {
                QString index;
                while (i < s.size() && s[i] == ' ') ++i;
                if (i < s.size() && s[i] == '[') {
                    const int c = int(s.indexOf(']', i));
                    if (c > 0) {
                        index = s.mid(i + 1, c - i - 1);
                        i = c + 1;
                    }
                }
                const QString a = group(s, &i);
                out += index.isEmpty() ? " sqrt(" + fromLatex(a) + ")" : " root(" + fromLatex(index) + ";" + fromLatex(a) + ")";
            } else if (w == "binom") {
                const QString a = group(s, &i), b = group(s, &i);
                out += " ncr(" + fromLatex(a) + ";" + fromLatex(b) + ")";
            } else if (w == "int") {
                out += "∫";
            } else if (w == "sum") {
                out += "Σ";
            } else if (w == "prod") {
                out += "∏";
            } else if (w == "text" || w == "operatorname" || w == "mathrm" || w == "mathit" || w == "mathbf") {
                out += ' ' + fromLatex(group(s, &i)) + (w == "operatorname" ? "" : " ");
            } else {
                bool found = false;
                for (auto& [a, b] : words)
                    if (w == QLatin1String(a)) {
                        out += QString::fromUtf8(b);
                        found = true;
                        break;
                    }
                if (!found) out += " " + w + (isFunctionName(w) ? " " : "");
            }
            continue;
        }
        if ((s[i] == '^' || s[i] == '_') && i + 1 < s.size()) {
            const QChar c = s[i++];
            const QString g = fromLatex(group(s, &i)).trimmed();
            const bool simple = g.size() == 1 || (c == '_' && std::all_of(g.begin(), g.end(), [](QChar x) { return x.isLetterOrNumber(); }));
            out += c + (simple ? g : "(" + g + ")");
            if (simple && i < s.size() && s[i].isLetterOrNumber()) out += ' ';  // what is raised ends here
            continue;
        }
        if (s[i] == '{' || s[i] == '}') {
            out += s[i] == '{' ? '(' : ')';
            ++i;
            continue;
        }
        out += s[i++];
    }
    return out;
}

// ---------------------------------------------------------------- reading
namespace {
struct Token {
    enum Kind { Num, Id, Op, End } k;
    QString s;
    bool space = false;  // before it
    int at = 0;
};

struct Fail {
    QString text;
};

struct Parser {
    QVector<Token> t;
    int i = 0;
    const Names& names;
    const Options& o;
    Reading& r;
    int units;  // 0 none, 1 after numbers, 2 wherever one could stand
    int bars = 0, integrals = 0, depth = 0, inside = 0;

    void lex(const QString& s) {
        int p = 0, round = 0;
        QVector<bool> call;  // for each open bracket: is it a function's?
        while (p < s.size()) {
            bool space = false;
            while (p < s.size() && s[p].isSpace()) {
                ++p;
                space = true;
            }
            if (p >= s.size()) break;
            const QChar c = s[p];
            Token k;
            k.space = space;
            k.at = p;
            if (c.isDigit() || ((c == '.' || (c == ',' && o.decimalComma)) && p + 1 < s.size() && s[p + 1].isDigit())) {
                QString n;
                bool dot = false, exp = false;
                if (c == '0' && p + 1 < s.size() && (s[p + 1] == 'x' || s[p + 1] == 'b' || s[p + 1] == 'o') && p + 2 < s.size()) {  // 0xff
                    const int base = s[p + 1] == 'x' ? 16 : s[p + 1] == 'b' ? 2 : 8;
                    int e = p + 2;
                    auto digit = [&](QChar x) {
                        const int v = x.isDigit() ? x.digitValue() : x.toLower() >= 'a' && x.toLower() <= 'f' ? x.toLower().unicode() - 'a' + 10 : 99;
                        return v < base;
                    };
                    while (e < s.size() && digit(s[e])) ++e;
                    if (e > p + 2 && (e >= s.size() || !s[e].isLetterOrNumber())) {
                        k.k = Token::Num;
                        k.s = Big::parse(s.mid(p + 2, e - p - 2), base).toString();
                        t << k;
                        p = e;
                        continue;
                    }
                }
                const bool inCall = !call.isEmpty() && call.last();
                while (p < s.size()) {
                    const QChar d = s[p];
                    if (d.isDigit()) {
                        n += d;
                        ++p;
                    } else if (d == '.' && !dot && !exp && p + 1 < s.size() && s[p + 1].isDigit() && !o.decimalComma) {
                        n += '.';
                        dot = true;
                        ++p;
                    } else if (d == '.' && !dot && !exp && !o.decimalComma && !(p + 1 < s.size() && (s[p + 1].isLetter() || s[p + 1] == '.'))) {  // "5." at the end
                        ++p;
                        break;
                    } else if (o.decimalComma && d == ',' && !dot && !exp && p + 1 < s.size() && s[p + 1].isDigit()) {
                        n += '.';
                        dot = true;
                        ++p;
                    } else if (o.decimalComma && d == '.' && !dot && p + 3 < s.size() && s[p + 1].isDigit() && s[p + 2].isDigit() && s[p + 3].isDigit() && !(p + 4 < s.size() && s[p + 4].isDigit()) && n.size() <= 3) {
                        ++p;  // 1.000
                    } else if (o.decimalComma && d == '.' && !dot && !exp && p + 1 < s.size() && s[p + 1].isDigit()) {
                        n += '.';
                        dot = true;
                        ++p;
                    } else if (!o.decimalComma && d == ',' && !inCall && !dot && p + 3 < s.size() && s[p + 1].isDigit() && s[p + 2].isDigit() && s[p + 3].isDigit() && !(p + 4 < s.size() && s[p + 4].isDigit()) && !n.isEmpty()) {
                        ++p;  // 1,000
                    } else if ((d == 'e' || d == 'E') && !exp && p + 1 < s.size() && (s[p + 1].isDigit() || ((s[p + 1] == '-' || s[p + 1] == '+') && p + 2 < s.size() && s[p + 2].isDigit()))) {
                        n += 'e';
                        exp = true;
                        ++p;
                        if (s[p] == '-' || s[p] == '+') {
                            if (s[p] == '-') n += '-';
                            ++p;
                        }
                    } else {
                        break;
                    }
                }
                k.k = Token::Num;
                k.s = n;
                r.decimals = r.decimals || dot || (exp && n.contains("e-"));
                t << k;
                continue;
            }
            if ((c.isLetter() && c != QChar(0x3a3)) || (c == QChar(0xb0) && p + 1 < s.size() && (s[p + 1] == 'C' || s[p + 1] == 'F') && !(p + 2 < s.size() && s[p + 2].isLetter())) || c == QChar(0xb5)) {
                int e = p;
                if (c == QChar(0xb0)) e += 2;
                else {
                    while (e < s.size() && (s[e].isLetter() || (e > p && s[e].isDigit() && s[e - 1] != '_' && e == p + 1 && !isFunctionName(s.mid(p, 1))) || s[e] == '_')) {
                        if (s[e] == '_') break;
                        if (GREEK.contains(s[e]) && e > p) break;  // Greek letters stand alone
                        ++e;
                        if (GREEK.contains(s[e - 1])) break;
                    }
                    // log10, atan2, log2, x1
                    if (e < s.size() && s[e].isDigit()) {
                        int f = e;
                        while (f < s.size() && s[f].isDigit()) ++f;
                        const QString w = s.mid(p, f - p);
                        if (isFunctionName(w) || names.known(w) || (e - p == 1 && f - e <= 2 && !(f < s.size() && (s[f] == '.' || s[f].isLetter())))) e = f;
                    }
                    if (e < s.size() && s[e] == '_' && e > p) {  // a subscript
                        int f = e + 1;
                        if (f < s.size() && s[f] == '(') {
                            // log_(2)
                        } else {
                            while (f < s.size() && s[f].isLetterOrNumber()) ++f;
                            if (f > e + 1 && s.mid(p, e - p) != "log") e = f;
                        }
                    }
                }
                if (e == p) throw Fail{"This can't be read"};
                k.k = Token::Id;
                k.s = s.mid(p, e - p);
                p = e;
                t << k;
                continue;
            }
            k.k = Token::Op;
            const QString two = s.mid(p, 2);
            if (two == "<=" || two == ">=" || two == "!=" || two == "==" || two == "->" || two == "=>") {
                k.s = two == "==" ? "=" : two;
                p += 2;
            } else if (QString("+-*/^()[]|!%=<>,;√∛°'∫Σ±_:∑∏").contains(c)) {
                k.s = c;
                ++p;
            } else {
                throw Fail{"This can't be read"};
            }
            if (k.s == "(" || k.s == "[") {
                call << (k.s == "[" || (!t.isEmpty() && t.last().k == Token::Id && !space && (isFunctionName(t.last().s) || names.functions.contains(t.last().s))));
                ++round;
            }
            if (k.s == ")" || k.s == "]") {
                if (!call.isEmpty()) call.removeLast();
                --round;
            }
            t << k;
        }
        Token end;
        end.k = Token::End;
        end.at = int(s.size());
        t << end;
    }

    const Token& cur() const { return t[i]; }
    const Token& next(int n = 1) const { return t[std::min<qsizetype>(i + n, t.size() - 1)]; }
    bool op(const char* s) const { return cur().k == Token::Op && cur().s == QString::fromUtf8(s); }
    bool take(const char* s) {
        if (!op(s)) return false;
        ++i;
        return true;
    }
    // what is nested too deeply is refused here, so that nothing later on has to mind
    T tree(Tree::Kind k, const QString& s = {}, const QVector<T>& a = {}, bool dot = false) const {
        const T x = cas::tree(k, s, a, dot);
        if (x->deep > 120) throw Fail{"This is nested too deeply"};
        return x;
    }
    void expect(const char* s) {
        if (!take(s)) throw Fail{"A bracket is missing"};
    }
    bool id(const char* s) const { return cur().k == Token::Id && cur().s.compare(QLatin1String(s), Qt::CaseInsensitive) == 0; }

    T relation() {
        T l = sum();
        QVector<T> chain;
        while (cur().k == Token::Op && (cur().s == "=" || cur().s == "<" || cur().s == ">" || cur().s == "<=" || cur().s == ">=" || cur().s == "!=")) {
            const QString s = t[i++].s;
            if (cur().k == Token::End) throw Fail{"Something is missing at the end"};
            const T right = sum();
            chain << tree(Tree::Rel, s, {l, right});
            l = right;
        }
        if (chain.isEmpty()) return l;
        return chain.size() == 1 ? chain[0] : tree(Tree::List, "and", chain);
    }

    T sum() {
        if (++depth > 60) throw Fail{"This is nested too deeply"};
        QVector<T> terms;
        bool first = true;
        while (true) {
            bool minus = false, plusMinus = false;
            if (take("-")) minus = true;
            else if (take("±")) plusMinus = true;
            else if (take("+")) {
            } else if (!first) break;
            if (minus && take("-")) minus = false;  // a - -b
            if (!first) ++r.operators;
            T x = term();
            if (plusMinus) {
                if (terms.isEmpty()) x = tree(Tree::PlusMinus, {}, {x});
                else {
                    const T before = terms.size() == 1 ? terms[0] : tree(Tree::Add, {}, terms);
                    terms = {tree(Tree::PlusMinus, {}, {before, x})};
                    first = false;
                    continue;
                }
            }
            terms << (minus ? tree(Tree::Neg, {}, {x}) : x);
            first = false;
        }
        --depth;
        return terms.size() == 1 ? terms[0] : tree(Tree::Add, {}, terms);
    }

    bool startsFactor() const {
        const Token& k = cur();
        if (k.k == Token::Num) return true;
        if (k.k == Token::Id) {
            if (integrals && k.s.size() == 2 && k.s[0] == 'd' && k.s[1].isLetter()) return false;
            static const QSet<QString> stop = {"of", "off", "on", "mod", "for", "from", "to", "as", "at", "where", "when", "with", "and", "or", "if", "is", "dx", "dy", "dt", "per", "in", "into", "von", "de", "pour", "para", "mit", "bei"};
            return !stop.contains(k.s.toLower()) || names.values.contains(k.s);
        }
        return k.s == "(" || k.s == "√" || k.s == "∛" || k.s == "∫" || k.s == "Σ" || k.s == "∑" || k.s == "∏" || (k.s == "|" && !bars);
    }

    static bool quantity(const T& x) {  // 5 km
        if (x->k == Tree::Unit) return true;
        if (x->k == Tree::Mul && x->s == "quantity") return true;
        return x->k == Tree::Paren && !x->a.isEmpty() && x->s == "quantity";
    }

    T term() {
        QVector<T> fs{factor()};
        auto product = [&]() -> T { return fs.size() == 1 ? fs[0] : tree(Tree::Mul, {}, fs); };
        bool signs = false;
        while (true) {
            if (op("*")) {
                ++i;
                ++r.operators;
                signs = true;
                const T f = factor();
                const T before = product();
                // keep 2*3*4 flat
                if (fs.size() > 1 && fs.size() < 100 && signs) {
                    QVector<T> a = before->dot ? before->a : QVector<T>{before};
                    a << f;
                    fs = {tree(Tree::Mul, {}, a, true)};
                } else if (fs.size() == 1 && fs[0]->k == Tree::Mul && fs[0]->dot) {
                    QVector<T> a = fs[0]->a;
                    a << f;
                    fs = {tree(Tree::Mul, {}, a, true)};
                } else {
                    fs = {tree(Tree::Mul, {}, {before, f}, true)};
                }
                continue;
            }
            if (op("/") || id("per")) {
                ++i;
                ++r.operators;
                const T f = factor();
                fs = {tree(Tree::Div, {}, {product(), f})};
                continue;
            }
            if (id("of") || id("von") || (id("de") && fs.last()->k == Tree::Percent)) {
                ++i;
                ++r.operators;
                const T f = term();
                fs = {tree(Tree::Mul, "of", {product(), f}, true)};
                continue;
            }
            if ((id("off") || id("on")) && fs.last()->k == Tree::Percent) {
                const bool off = id("off");
                ++i;
                ++r.operators;
                const T f = term();
                const T p = product();
                fs = {tree(Tree::Add, {}, {f, off ? tree(Tree::Neg, {}, {p}) : p})};
                continue;
            }
            if (id("mod")) {
                ++i;
                ++r.operators;
                const T f = factor();
                fs = {tree(Tree::Fn, "mod", {product(), f})};
                continue;
            }
            if (!startsFactor()) break;
            // one after the other: multiplied
            if (cur().k == Token::Num) {
                if (quantity(fs.last()) && next().k == Token::Id && isUnit(next().s) && units) {  // 5 ft 3 in
                    const T f = factor();
                    T& l = fs.last();
                    l = tree(Tree::Paren, "quantity", {tree(Tree::Add, {}, {l->k == Tree::Paren ? l->a[0] : l, f})});
                    continue;
                }
                throw Fail{"A sign is missing between these"};
            }
            fs << factor();
        }
        return product();
    }

    struct Deeper {
        explicit Deeper(Parser* p) : p(p) {
            if (p->inside > 100) throw Fail{"This is nested too deeply"};
            ++p->inside;
        }
        ~Deeper() { --p->inside; }
        Parser* p;
    };

    T factor() {
        const Deeper d(this);
        if (take("-")) return tree(Tree::Neg, {}, {factor()});
        if (take("+")) return factor();
        return power(primary());
    }

    T postfix(T x) {
        while (true) {
            if (op("!")) {
                ++i;
                ++r.operators;
                x = tree(Tree::Fact, {}, {x});
            } else if (op("%")) {
                // 10 % 3 is what is left over
                if ((next().k == Token::Num || (next().k == Token::Op && next().s == "(")) && cur().space) break;
                ++i;
                x = tree(Tree::Percent, {}, {x});
            } else if (op("°")) {
                ++i;
                x = tree(Tree::Degree, {}, {x});
            } else {
                return x;
            }
        }
        if (op("%")) {
            ++i;
            ++r.operators;
            return tree(Tree::Fn, "mod", {x, factor()});
        }
        return x;
    }

    T power(T x) {
        const Deeper d(this);
        x = postfix(x);
        while (op("^")) {
            ++i;
            ++r.operators;
            T e;
            if (op("-") || op("+")) {
                const bool minus = op("-");
                ++i;
                e = power(primary());
                if (minus) e = tree(Tree::Neg, {}, {e});
            } else {
                e = power(primary());
            }
            if (e->k == Tree::Paren) e = e->a[0];
            x = postfix(tree(Tree::Pow, {}, {x, e}));
        }
        return x;
    }

    QVector<T> arguments() {  // after the opening bracket
        QVector<T> a;
        if (take(")")) return a;
        while (true) {
            a << relation();
            if (take(",") || take(";")) continue;
            expect(")");
            return a;
        }
    }

    T functionArgument() {  // sin 2x: what belongs to it without brackets
        if (take("-")) return tree(Tree::Neg, {}, {functionArgument()});
        QVector<T> a{power(primary())};
        while (cur().k == Token::Id && startsFactor() && !isFunctionName(cur().s) && !(units && isUnit(cur().s) && !names.values.contains(cur().s) && a.last()->k == Tree::Number)) a << power(primary());
        return a.size() == 1 ? a[0] : tree(Tree::Mul, {}, a);
    }

    T limitsOf(const QString& kind) {  // ∫_0^1, Σ_(k=1)^n
        T lo, hi;
        while (op("_") || op("^")) {
            const bool low = op("_");
            ++i;
            T x;
            if (op("-")) {
                ++i;
                x = tree(Tree::Neg, {}, {primary()});
            } else if (op("(")) {
                ++i;
                x = relation();
                expect(")");
            } else {
                x = primary();
            }
            (low ? lo : hi) = x;
        }
        return tree(Tree::List, kind, {lo, hi});
    }

    T integralHere() {
        ++r.operators;
        const T lim = limitsOf("limits");
        ++integrals;
        T f;
        QString v;
        auto differential = [&]() {
            if (cur().k == Token::Id && cur().s.size() == 2 && cur().s[0] == 'd' && cur().s[1].isLetter()) {
                v = cur().s.mid(1);
                ++i;
                return true;
            }
            return false;
        };
        if (differential()) {
            f = tree(Tree::Number, "1");
            if (take("/")) f = tree(Tree::Div, {}, {f, factor()});
        } else {
            // "xdx"
            for (int k = i; k < t.size(); ++k) {
                static const QSet<QString> ds = {"dx", "dy", "dt", "du", "dz", "dr", "ds", "dv", "da", "dn", "dk", "dθ"};
                if (t[k].k == Token::Id && t[k].s.size() > 2 && ds.contains(t[k].s.right(2)) && !isFunctionName(t[k].s) && !names.known(t[k].s)) {
                    Token d = t[k];
                    d.s = t[k].s.right(2);
                    t[k].s.chop(2);
                    t.insert(k + 1, d);
                    break;
                }
            }
            f = sum();
            if (!differential()) v.clear();
        }
        --integrals;
        if (v.isEmpty()) {  // by the only unknown there is
            QSet<QString> used = r.names;
            v = used.contains("x") || used.isEmpty() ? "x" : used.size() == 1 ? *used.begin() : "x";
        }
        r.names.remove(v);
        QVector<T> a{f, tree(Tree::Name, v)};
        if (lim->a[0] && lim->a[1]) a << lim->a[0] << lim->a[1];
        return tree(Tree::Integral, {}, a);
    }

    T sumHere(bool product) {
        ++r.operators;
        const T lim = limitsOf("limits");
        if (!lim->a[0] || lim->a[0]->k != Tree::Rel || lim->a[0]->a[0]->k != Tree::Name || !lim->a[1]) throw Fail{"The sum needs a beginning and an end"};
        const T k = lim->a[0]->a[0];
        const T f = term();
        r.names.remove(k->s);
        return tree(product ? Tree::Product : Tree::Sum, {}, {f, k, lim->a[0]->a[1], lim->a[1]});
    }

    // lim_(x->0) f, lim(x -> 0) f, lim x->0 f
    bool limitAhead() const {
        int k = 0;
        auto at = [&](int n) -> const Token& { return t[qMin(i + n, int(t.size()) - 1)]; };
        if (at(k).s == "_" && at(k).k == Token::Op) ++k;
        if (at(k).s == "(" && at(k).k == Token::Op) ++k;
        return at(k).k == Token::Id && at(k + 1).k == Token::Op && at(k + 1).s == "->";
    }
    T limitHere() {
        const bool below = take("_"), bracket = take("(");
        const T v = tree(Tree::Name, cur().s);
        i += 2;
        T to;
        QString side;
        if (bracket) {
            to = power(primary_signed());
            if (op("+") || op("-")) side = t[i++].s;
            expect(")");
        } else {
            to = power(primary_signed());
        }
        Q_UNUSED(below);
        const T f = term();
        r.names.remove(v->s);
        return tree(Tree::Lim, side, {f, v, to});
    }
    T primary_signed() {
        if (take("-")) return tree(Tree::Neg, {}, {primary()});
        take("+");
        return primary();
    }

    T function(const QString& typed) {
        const QString f = functionNames().value(typed);
        ++r.operators;
        if (f == "lim" && limitAhead()) return limitHere();
        // log_2(8)
        T base;
        if (f == "log" && op("_")) {
            ++i;
            if (take("(")) {
                base = sum();
                expect(")");
            } else {
                base = primary();
            }
        }
        // sin^2 x, sin^-1 x
        T raised;
        if (op("^") && prefixFunction(f)) {
            ++i;
            bool minus = take("-");
            T e = primary();
            if (e->k == Tree::Paren) e = e->a[0];
            if (e->k == Tree::Neg) {
                minus = !minus;
                e = e->a[0];
            }
            if (minus && e->k == Tree::Number && e->s == "1" && (f == "sin" || f == "cos" || f == "tan")) return finish("a" + f, base, nullptr);
            raised = minus ? tree(Tree::Neg, {}, {e}) : e;
        }
        return finish(f, base, raised);
    }

    T finish(const QString& f, const T& base, const T& raised) {
        QVector<T> a;
        if (op("(")) {
            ++i;
            a = arguments();
            if (a.isEmpty()) throw Fail{"Something is missing between the brackets"};
        } else if (op("[")) {
            a << primary();
        } else if (prefixFunction(f)) {
            a << functionArgument();
        } else {
            throw Fail{"This function needs brackets"};
        }
        T x;
        auto byName = [&](int k, const char* usual) {
            return k < a.size() ? a[k] : tree(Tree::Name, usual);
        };
        if (f == "int") {
            T v = byName(1, "x");
            QVector<T> l{a[0], v};
            if (a.size() == 4) l << a[2] << a[3];
            else if (a.size() == 3) {  // int(f, 0, 1)
                l = {a[0], tree(Tree::Name, "x"), a[1], a[2]};
                v = l[1];
            }
            if (l[1]->k != Tree::Name) throw Fail{"What it is integrated by has to be a letter"};
            r.names.remove(l[1]->s);
            x = tree(Tree::Integral, {}, l);
        } else if (f == "diff") {
            const T v = byName(1, "x");
            if (v->k != Tree::Name) throw Fail{"What it is derived by has to be a letter"};
            x = tree(Tree::Derivative, {}, {a[0], v});
            if (a.size() > 2 && a[2]->k == Tree::Number)
                for (int k = 1; k < std::min(12, a[2]->s.toInt()); ++k) x = tree(Tree::Derivative, {}, {x, v});
        } else if (f == "lim") {
            if (a.size() < 3 || a[1]->k != Tree::Name) throw Fail{"Write it as lim(f, x, 0)"};
            r.names.remove(a[1]->s);
            x = tree(Tree::Lim, {}, {a[0], a[1], a[2]});
        } else if ((f == "sum" || f == "product") && a.size() == 4 && a[1]->k == Tree::Name && a[2]->k != Tree::Rel) {
            r.names.remove(a[1]->s);
            x = tree(f == "sum" ? Tree::Sum : Tree::Product, {}, {a[0], a[1], a[2], a[3]});
        } else if (f == "abs" && a.size() == 1) {
            x = tree(Tree::Abs, {}, a);
        } else if (f == "sqrt" && a.size() == 1) {
            x = tree(Tree::Root, {}, a);
        } else if (f == "cbrt" && a.size() == 1) {
            x = tree(Tree::Root, {}, {a[0], tree(Tree::Number, "3")});
        } else if (f == "root" && a.size() == 2) {
            x = tree(Tree::Root, {}, {a[1], a[0]});
        } else if (f == "exp" && a.size() == 1) {
            x = tree(Tree::Pow, {}, {tree(Tree::Const, "e"), a[0]});
        } else if (f == "factorial" && a.size() == 1) {
            x = tree(Tree::Fact, {}, {a[0]->k == Tree::Number || a[0]->k == Tree::Name ? a[0] : tree(Tree::Paren, {}, a)});
        } else if (base) {
            x = tree(Tree::Fn, "log", {base, a[0]});
        } else {
            x = tree(Tree::Fn, f, a);
        }
        return raised ? tree(Tree::Pow, {}, {x, raised}) : x;
    }

    T unitHere() {  // km, m/s², kg m
        auto one = [&]() -> T {
            T u = tree(Tree::Unit, unitName(t[i++].s));
            if (op("^")) {
                ++i;
                const bool minus = take("-");
                T e;
                if (take("(")) {
                    const bool m2 = take("-");
                    e = primary();
                    if (m2) e = tree(Tree::Neg, {}, {e});
                    expect(")");
                } else {
                    e = primary();
                }
                u = tree(Tree::Pow, {}, {u, minus ? tree(Tree::Neg, {}, {e}) : e});
            }
            return u;
        };
        auto unitAt = [&](int n) { return next(n).k == Token::Id && isUnit(next(n).s) && !names.values.contains(next(n).s); };
        T u = one();
        while (true) {
            if ((op("/") || id("per")) && unitAt(1) && !(next(2).k == Token::Op && next(2).s == "(")) {
                ++i;
                u = tree(Tree::Div, {}, {u, one()});
            } else if (op("*") && unitAt(1)) {
                ++i;
                u = tree(Tree::Mul, {}, {u, one()}, true);
            } else if (cur().k == Token::Id && isUnit(cur().s) && !names.values.contains(cur().s) && cur().s != "in" && cur().s.size() <= 3 && startsFactor()) {
                u = tree(Tree::Mul, {}, {u, one()}, true);
            } else {
                return u;
            }
        }
    }

    T primary() {
        if (++depth > 90) throw Fail{"This is nested too deeply"};
        struct Up {
            int& d;
            ~Up() { --d; }
        } up{depth};
        const Token k = cur();
        if (k.k == Token::End) throw Fail{"Something is missing at the end"};
        if (k.k == Token::Num) {
            ++i;
            const T n = tree(Tree::Number, k.s);
            if (units && cur().k == Token::Id && isUnit(cur().s) && !names.values.contains(cur().s)) {
                const bool in = cur().s == "in";
                if (!in || !(next().k == Token::Num)) {
                    r.units = true;
                    const T u = unitHere();
                    return tree(Tree::Mul, "quantity", {n, u});
                }
            }
            return n;
        }
        if (k.k == Token::Op) {
            if (take("(")) {
                const T x = relation();
                if (op(",") || op(";")) {  // a list in brackets
                    QVector<T> l{x};
                    while (take(",") || take(";")) l << relation();
                    expect(")");
                    return tree(Tree::List, {}, l);
                }
                expect(")");
                return tree(Tree::Paren, {}, {x});
            }
            if (take("[")) {
                QVector<T> l;
                while (!op("]")) {
                    l << sum();
                    if (!take(",") && !take(";")) break;
                }
                expect("]");
                return tree(Tree::List, {}, l);
            }
            if (take("|")) {
                ++bars;
                const T x = sum();
                --bars;
                if (!take("|")) throw Fail{"The second bar is missing"};
                ++r.operators;
                return tree(Tree::Abs, {}, {x});
            }
            if (op("√") || op("∛")) {
                const bool cube = op("∛");
                ++i;
                ++r.operators;
                T x;
                if (op("(")) {
                    x = primary();
                    x = x->a[0];
                } else {
                    x = primary();
                }
                return cube ? tree(Tree::Root, {}, {x, tree(Tree::Number, "3")}) : tree(Tree::Root, {}, {x});
            }
            if (take("∫")) return integralHere();
            if (take("Σ") || take("∑")) return sumHere(false);
            if (take("∏")) return sumHere(true);
            throw Fail{"This can't be read"};
        }
        // a name
        const QString n = k.s;
        if (names.functions.contains(n) && (next().s == "(" || (next().s == "'" && next().k == Token::Op))) {
            ++i;
            int primes = 0;
            while (take("'")) ++primes;
            expect("(");
            const auto a = arguments();
            const auto& f = names.functions[n];
            if (a.size() != f.args.size()) throw Fail{"This function takes another number of values"};
            ++r.operators;
            if (!primes) return tree(Tree::Call, n, a);
            return tree(Tree::Call, n + QString(primes, '\''), a);
        }
        if (names.values.contains(n)) {
            ++i;
            return tree(Tree::Name, n);
        }
        // d/dx
        if (n == "d" && ((next().s == "/" && next(2).k == Token::Id && next(2).s.size() == 2 && next(2).s[0] == 'd') || (next().s == "^" && next(2).k == Token::Num && next(3).s == "/" && next(4).k == Token::Id && next(4).s.size() == 2 && next(4).s[0] == 'd'))) {
            const bool first = i == 0;
            int order = 1;
            if (next().s == "^") {
                order = next(2).s.toInt();
                i += 4;
            } else {
                i += 2;
            }
            const QString v = cur().s.mid(1);
            ++i;
            if (op("^")) i += 2;
            ++r.operators;
            T f = op("(") || !first ? power(primary()) : sum();
            if (f->k == Tree::Paren) f = f->a[0];
            for (int m = 0; m < qBound(1, order, 12); ++m) f = tree(Tree::Derivative, {}, {f, tree(Tree::Name, v)});
            return f;
        }
        ++i;
        const QString low = n.toLower();
        if (units == 2 && isUnit(n) && n.size() == 1) {
            --i;
            r.units = true;
            return unitHere();
        }
        if (n == "pi" || n == "Pi" || n == "PI" || n == "π") return tree(Tree::Const, "pi");
        if (n == "e") return tree(Tree::Const, "e");
        if (n == "i") return tree(Tree::Const, "i");
        if (low == "inf" || low == "infinity" || low == "oo") return tree(Tree::Const, "inf");
        if (units == 2 && isUnit(n) && next(0).s != "(") {
            --i;
            r.units = true;
            return unitHere();
        }
        if (isFunctionName(n)) return function(n);
        if (n.startsWith("arc") && isFunctionName("a" + n.mid(3))) return finish("a" + n.mid(3), nullptr, nullptr);
        static const QHash<QString, QString> greekNames = {{"theta", "θ"}, {"alpha", "α"}, {"beta", "β"}, {"gamma", "γ"}, {"delta", "δ"}, {"lambda", "λ"}, {"phi", "φ"}, {"omega", "ω"}, {"sigma", "σ"}, {"tau", "τ"}, {"mu", "μ"}, {"rho", "ρ"}, {"epsilon", "ε"}};
        if (greekNames.contains(n)) {
            r.names.insert(greekNames[n]);
            return tree(Tree::Name, greekNames[n]);
        }
        const bool sub = n.contains('_') || (n.size() > 1 && n[0].isLetter() && std::all_of(n.begin() + 1, n.end(), [](QChar c) { return c.isDigit(); }));
        if (n.size() == 1 || sub) {
            QString name = n;
            if (sub && !n.contains('_')) name = n.left(1) + "_" + n.mid(1);
            if (names.values.contains(name)) return tree(Tree::Name, name);
            r.names.insert(name);
            return tree(Tree::Name, name);
        }
        if (units && isUnit(n)) {  // a unit on its own: km/h
            --i;
            r.units = true;
            return unitHere();
        }
        // xe^x
        if (n.size() == 2 && n[1] == 'e' && op("^") && QString("xyzt").contains(n[0])) {
            r.names.insert(n.left(1));
            return tree(Tree::Mul, {}, {tree(Tree::Name, n.left(1)), power(tree(Tree::Const, "e"))});
        }
        // letters one after the other
        static const QString usual = "xyzabcnkt";
        if (n.size() <= 4 && std::all_of(n.begin(), n.end(), [&](QChar c) { return usual.contains(c); })) {
            static const QSet<QString> wordsNot = {"an", "by", "any", "can", "ban", "bay", "cab", "nay", "ant", "act", "cat", "bat", "back", "tab", "tax", "bank", "tank", "bat", "cabt", "at"};
            if (!wordsNot.contains(n)) {
                QVector<T> l;
                for (QChar c : n) {
                    l << tree(Tree::Name, QString(c));
                    r.names.insert(QString(c));
                }
                r.guessed = true;
                // the power goes with the last one
                if (op("^")) l.last() = power(l.last());
                return tree(Tree::Mul, {}, l);
            }
        }
        // sinx, lnx, 2pix
        for (int cut = int(n.size()) - 1; cut >= 2; --cut) {
            const QString f = n.left(cut), rest = n.mid(cut);
            if (isFunctionName(f) && prefixFunction(functionNames().value(f)) && rest.size() == 1 && QString("xyztuaθ").contains(rest)) {
                r.guessed = true;
                ++r.operators;
                r.names.insert(rest);
                T a = tree(Tree::Name, rest);
                return finishWith(functionNames().value(f), a);
            }
        }
        throw Fail{QString("“%1” isn't known").arg(n)};
    }

    static T finishWith(const QString& f, const T& a) {
        if (f == "sqrt") return cas::tree(Tree::Root, {}, {a});
        if (f == "abs") return cas::tree(Tree::Abs, {}, {a});
        return cas::tree(Tree::Fn, f, {a});
    }
};
}  // namespace

Reading parse(const QString& text, const Names& names, const Options& o, int unitsToo) {
    Reading r;
    if (text.size() > 4000) {
        r.error = "This is too long";
        return r;
    }
    QString s = text.contains('\\') || text.contains('$') || text.contains("^{") || text.contains("_{") ? fromLatex(text) : text;
    s = tidyInput(s).trimmed();
    if (s.isEmpty()) {
        r.error = "There is nothing to work out";
        return r;
    }
    Parser p{{}, 0, names, o, r, unitsToo};
    try {
        p.lex(s);
        r.tree = p.relation();
        if (p.cur().k != Token::End) throw Fail{p.op(")") ? "There is a bracket too many" : "This can't be read"};
        r.ok = true;
    } catch (const Fail& f) {
        r.error = f.text;
    } catch (const Stop&) {
        r.error = "This is too long";
    }
    return r;
}

// ---------------------------------------------------------------- to expressions
namespace {
bool mentions(const T& t, Tree::Kind k) {
    if (!t) return false;
    if (t->k == k) return true;
    for (auto& x : t->a)
        if (mentions(x, k)) return true;
    return false;
}

bool mentionsPi(const T& t) {
    if (!t) return false;
    if (t->k == Tree::Const && t->s == "pi") return true;
    for (auto& x : t->a)
        if (mentionsPi(x)) return true;
    return false;
}

Ex sumOf(const Ex& f, const QString& k, const Ex& from, const Ex& to, bool product) {
    if (isInt(from) && isInt(to) && from->q.num().fits() && to->q.num().fits()) {
        const qint64 a = from->q.num().toLong(), b = to->q.num().toLong();
        if (b < a) return num(product ? 1 : 0);
        if (b - a > 20000) throw Stop();
        Ex total = num(product ? 1 : 0);
        Exs l;
        for (qint64 n = a; n <= b; ++n) {
            l << subs(f, sym(k), num(n));
            if (l.size() >= 64) {
                l << total;
                total = product ? mul(l) : add(l);
                l.clear();
            }
        }
        l << total;
        return product ? mul(l) : add(l);
    }
    if (product) throw Error{"No formula was found for this"};
    // a polynomial: its sums are one as well, of one degree more
    Exs cs;
    if (isInt(from) && from->q.num().fits() && !isConst(to, "inf") && polynomial(f, k, &cs, 12)) {
        const int d = int(cs.size());
        const qint64 a = from->q.num().toLong();
        // through d + 1 points
        Exs values;
        Ex run = num(0);
        values << run;
        for (int n = 0; n < d; ++n) {
            run = add(run, subs(f, sym(k), num(a + n)));
            values << run;
        }
        Exs out;
        for (int i = 0; i <= d; ++i) {
            Exs l{values[i]};
            for (int j = 0; j <= d; ++j)
                if (j != i) l << mul(sub(to, num(a - 1 + j)), num(Rat(1, i - j)));
            out << mul(l);
        }
        return factor(expand(add(out)));
    }
    // geometric
    Ex c, rest;
    split(f, &c, &rest);
    const Ex ratio = simplify(div(subs(f, sym(k), add(sym(k), num(1))), f));
    if (!has(ratio, k)) {
        const Ex start = subs(f, sym(k), from);
        if (isConst(to, "inf")) {
            const double v = realValue(ratio);
            if (std::isfinite(v) && std::fabs(v) < 1) return simplify(div(start, sub(num(1), ratio)));
            if (std::isfinite(v)) throw Error{"This sum grows without end"};
        } else if (!isNum(ratio, 1)) {
            return simplify(mul(start, div(sub(num(1), pow(ratio, add(sub(to, from), num(1)))), sub(num(1), ratio))));
        }
    }
    if (isConst(to, "inf")) {
        // 1/k^2, 1/k^4, 1/k^6
        const Ex inv = simplify(pow(rest, num(-1)));
        if (inv->k == K::Pow && isSym(inv->a[0], k) && isInt(inv->a[1]) && isNum(from, 1)) {
            const qint64 p = inv->a[1]->q.num().toLong();
            if (p == 2) return mul({c, num(Rat(1, 6)), pow(konst("pi"), num(2))});
            if (p == 4) return mul({c, num(Rat(1, 90)), pow(konst("pi"), num(4))});
            if (p == 6) return mul({c, num(Rat(1, 945)), pow(konst("pi"), num(6))});
        }
        // 1/k!
        if (same(rest, pow(fn("factorial", {sym(k)}), num(-1))) && isInt(from)) {
            if (isNum(from, 0)) return mul(c, konst("e"));
            if (isNum(from, 1)) return mul(c, sub(konst("e"), num(1)));
        }
        // as a number, when it settles
        if (symbols(f).size() == 1 && isInt(from) && from->q.num().fits()) {
            const qint64 a = from->q.num().toLong();
            double s = 0, last = 0;
            QVector<double> at;
            for (qint64 n = 0; n < 4096; ++n) {
                last = realValue(f, {{k, double(a + n)}});
                if (!std::isfinite(last)) break;
                s += last;
                if (n && (n & (n + 1)) == 0) at << s;
                tick(2);
            }
            if (std::fabs(last) < 1e-15 * (1 + std::fabs(s))) return real(s);
            if (at.size() > 5) {
                const double d1 = at[at.size() - 1] - at[at.size() - 2], d2 = at[at.size() - 2] - at[at.size() - 3];
                if (std::fabs(d1) > .7 * std::fabs(d2) && std::fabs(d1) > 1e-3) throw Error{"This sum grows without end"};
            }
        }
    }
    throw Error{"No formula was found for this"};
}
}  // namespace

Ex toEx(const T& t, const Names& names, const Options& o) {
    tick();
    auto ex = [&](const T& x) { return toEx(x, names, o); };
    switch (t->k) {
    case Tree::Number: {
        bool ok = false;
        const Rat q = Rat::parse(t->s, &ok);
        if (!ok) throw Error{"This number can't be read"};
        return num(q);
    }
    case Tree::Name: {
        auto it = names.values.constFind(t->s);
        return it != names.values.constEnd() ? *it : sym(t->s);
    }
    case Tree::Const: return konst(t->s);
    case Tree::Unit: return unit(t->s);
    case Tree::Text: throw Error{"This can't be read"};
    case Tree::Add: {
        Ex s;
        for (auto& x : t->a) {
            // 80 + 15 %: fifteen per cent of what is there
            const T p = x->k == Tree::Neg ? x->a[0] : x;
            if (s && p->k == Tree::Percent && !(t->a.size() > 1 && mentions(t->a[0], Tree::Percent) && t->a[0]->k == Tree::Percent)) {
                const Ex q = mul(ex(p->a[0]), num(Rat(1, 100)));
                s = mul(s, x->k == Tree::Neg ? sub(num(1), q) : add(num(1), q));
                continue;
            }
            s = s ? add(s, ex(x)) : ex(x);
        }
        return s;
    }
    case Tree::Neg: return neg(ex(t->a[0]));
    case Tree::Mul: {
        Exs l;
        for (auto& x : t->a) l << ex(x);
        return mul(l);
    }
    case Tree::Div: {
        const Ex b = ex(t->a[1]);
        if (isNum(b, 0)) throw Error{"Division by zero"};
        return div(ex(t->a[0]), b);
    }
    case Tree::Pow: return pow(ex(t->a[0]), ex(t->a[1]));
    case Tree::Root: return pow(ex(t->a[0]), t->a.size() > 1 ? pow(ex(t->a[1]), num(-1)) : num(Rat(1, 2)));
    case Tree::Fact: return fn("factorial", {ex(t->a[0])});
    case Tree::Percent: return mul(ex(t->a[0]), num(Rat(1, 100)));
    case Tree::Degree: return mul({ex(t->a[0]), num(Rat(1, 180)), konst("pi")});
    case Tree::Abs: return fn("abs", {ex(t->a[0])});
    case Tree::Paren: return ex(t->a[0]);
    case Tree::Rel: return rel(t->s, ex(t->a[0]), ex(t->a[1]));
    case Tree::PlusMinus: {
        const Ex b = ex(t->a.last());
        if (t->a.size() == 1) return list({b, neg(b)});
        const Ex a = ex(t->a[0]);
        return list({add(a, b), sub(a, b)});
    }
    case Tree::List: {
        Exs l;
        for (auto& x : t->a) l << ex(x);
        return list(l);
    }
    case Tree::Fn: {
        Exs l;
        for (auto& x : t->a) l << ex(x);
        static const QSet<QString> angle = {"sin", "cos", "tan", "sec", "csc", "cot"}, inverse = {"asin", "acos", "atan"};
        if (o.degrees && angle.contains(t->s) && l.size() == 1 && !mentions(t->a[0], Tree::Degree) && !mentionsPi(t->a[0])) l[0] = mul({l[0], num(Rat(1, 180)), konst("pi")});
        const Ex r = fn(t->s, l);
        if (o.degrees && inverse.contains(t->s) && l.size() == 1) return mul({r, num(180), pow(konst("pi"), num(-1))});
        return r;
    }
    case Tree::Integral: {
        Names inner = names;
        inner.values.remove(t->a[1]->s);
        const Ex f = toEx(t->a[0], inner, o);
        if (t->a.size() == 4) {
            const Definite d = integral(f, t->a[1]->s, ex(t->a[2]), ex(t->a[3]));
            if (d.diverges) throw Error{"This integral has no finite value"};
            if (d.exact) return d.exact;
            if (d.known) return real(d.number);
            throw Error{"No formula was found for this"};
        }
        const Ex F = integral(f, t->a[1]->s);
        if (!F) throw Error{"No formula was found for this"};
        return F;
    }
    case Tree::Derivative: {
        Names inner = names;
        inner.values.remove(t->a[1]->s);
        return derivative(toEx(t->a[0], inner, o), t->a[1]->s);
    }
    case Tree::Sum:
    case Tree::Product: {
        Names inner = names;
        inner.values.remove(t->a[1]->s);
        return sumOf(toEx(t->a[0], inner, o), t->a[1]->s, ex(t->a[2]), ex(t->a[3]), t->k == Tree::Product);
    }
    case Tree::Lim: {
        Names inner = names;
        inner.values.remove(t->a[1]->s);
        const Limit l = limit(toEx(t->a[0], inner, o), t->a[1]->s, ex(t->a[2]), t->s == "+" ? 1 : t->s == "-" ? -1 : 0);
        if (l.none) throw Error{"There is no limit: it differs from the two sides"};
        if (!l.value) throw Error{"No limit was found"};
        return l.value;
    }
    case Tree::Call: {
        QString n = t->s;
        int primes = 0;
        while (n.endsWith('\'')) {
            n.chop(1);
            ++primes;
        }
        const auto f = names.functions.value(n);
        if (!f.body || f.args.size() != t->a.size()) throw Error{"This function isn't known"};
        Names inner = names;
        inner.functions.remove(n);  // it can't use itself
        for (auto& a : f.args) inner.values.remove(a);
        Ex body = toEx(f.body, inner, o);
        for (int k = 0; k < primes; ++k) body = derivative(body, f.args[0]);
        QMap<QString, Ex> with;
        for (int k = 0; k < f.args.size(); ++k) with.insert(f.args[k], ex(t->a[k]));
        return subs(body, with);
    }
    default: throw Error{"This can't be read"};
    }
}

// ---------------------------------------------------------------- from expressions
namespace {
T number(const Rat& q) {
    if (q.sign() < 0) return tree(Tree::Neg, {}, {number(-q)});
    if (q.isInt()) return tree(Tree::Number, q.num().toString());
    return tree(Tree::Div, {}, {tree(Tree::Number, q.num().toString()), tree(Tree::Number, q.den().toString())});
}

T realNumber(double v) {
    if (v < 0) return tree(Tree::Neg, {}, {realNumber(-v)});
    if (std::isinf(v)) return tree(Tree::Const, "inf");
    if (v != 0 && (v >= 1e15 || v < 1e-6)) {
        int e = int(std::floor(std::log10(v)));
        double m = v / std::pow(10.0, e);
        if (m >= 9.9999999995) {
            m /= 10;
            ++e;
        }
        const T p = tree(Tree::Pow, {}, {tree(Tree::Number, "10"), e < 0 ? tree(Tree::Neg, {}, {tree(Tree::Number, QString::number(-e))}) : tree(Tree::Number, QString::number(e))});
        QString ms = QString::number(m, 'g', 10);
        return ms == "1" ? p : tree(Tree::Mul, {}, {tree(Tree::Number, ms), p}, true);
    }
    QString s = QString::number(v, 'f', v >= 1e6 ? 4 : 10);
    if (s.contains('.')) {
        while (s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
    }
    return tree(Tree::Number, s);
}

double degreeOf(const Ex& e) {
    switch (e->k) {
    case K::Num:
    case K::Real:
    case K::Const: return 0;
    case K::Sym: return 1;
    case K::Unit: return 0;
    case K::Mul: {
        double d = 0;
        for (auto& x : e->a) d += degreeOf(x);
        return d;
    }
    case K::Pow: {
        if (e->a[1]->k == K::Num) return degreeOf(e->a[0]) * e->a[1]->q.toDouble();
        return has(e->a[1], [](const Ex& x) { return x->k == K::Sym; }) ? 50 : 0;
    }
    case K::Add: {
        double d = -1e9;
        for (auto& x : e->a) d = std::max(d, degreeOf(x));
        return d;
    }
    default: return symbols(e).isEmpty() ? 0 : .5;
    }
}

// how often which letter is in it, so that a³ comes before a²b
QVector<double> powersOf(const Ex& e) {
    QVector<double> v(52, 0);
    const Exs fs = e->k == K::Mul ? e->a : Exs{e};
    for (auto& f : fs) {
        const Ex b = f->k == K::Pow ? f->a[0] : f;
        if (b->k != K::Sym || b->name.isEmpty()) continue;
        const int c = b->name[0].toLower().unicode() - 'a';
        if (c >= 0 && c < 26) v[c] += f->k == K::Pow ? (f->a[1]->k == K::Num ? f->a[1]->q.toDouble() : 1) : 1;
    }
    return v;
}

int rank(const Ex& f) {  // the order within a product
    switch (f->k) {
    case K::Num:
    case K::Real: return 0;
    case K::Pow:
        if (f->a[0]->k == K::Num) return 1;
        if (f->a[0]->k == K::Const) return symbols(f->a[1]).isEmpty() ? 2 : 4;
        if (f->a[0]->k == K::Unit) return 9;
        return rank(f->a[0]) < 3 ? 3 : rank(f->a[0]);
    case K::Const: return f->name == "i" ? 4 : 2;
    case K::Sym: return 3;
    case K::Add: return 5;
    case K::Fn: return f->name == "abs" ? 5 : 6;
    case K::Unit: return 9;
    default: return 7;
    }
}

bool minusFirst(const Ex& e) {
    if (e->k == K::Num) return e->q.sign() < 0;
    if (e->k == K::Real) return e->d < 0;
    return e->k == K::Mul && (e->a[0]->k == K::Num || e->a[0]->k == K::Real) && minusFirst(e->a[0]);
}

T product(const Exs& fs) {
    QVector<T> l;
    Exs s = fs;
    std::stable_sort(s.begin(), s.end(), [](const Ex& a, const Ex& b) {
        const int x = rank(a), y = rank(b);
        if (x != y) return x < y;
        if (x == 3) {
            const QString p = a->k == K::Pow ? plain(a->a[0]) : a->name, q = b->k == K::Pow ? plain(b->a[0]) : b->name;
            return p < q;
        }
        return false;
    });
    for (auto& f : s)
        if (!(isNum(f, 1) && s.size() > 1)) l << fromEx(f);
    if (l.isEmpty()) return tree(Tree::Number, "1");
    if (l.size() == 1) return l[0];
    // two numbers next to each other need a sign
    bool dot = false;
    auto numberLike = [](const T& t) { return t->k == Tree::Number || (t->k == Tree::Pow && t->a[0]->k == Tree::Number) || (t->k == Tree::Mul && t->dot); };
    for (int i = 1; i < l.size(); ++i) dot = dot || (numberLike(l[i]) && (numberLike(l[i - 1]) || true) && l[i]->k != Tree::Root);
    return tree(Tree::Mul, {}, l, dot);
}
}  // namespace

T fromEx(const Ex& e) {
    switch (e->k) {
    case K::Num: return number(e->q);
    case K::Real: return realNumber(e->d);
    case K::Const: return tree(Tree::Const, e->name);
    case K::Sym: return tree(Tree::Name, e->name);
    case K::Unit: return tree(Tree::Unit, e->name);
    case K::Add: {
        Exs s = e->a;
        std::stable_sort(s.begin(), s.end(), [](const Ex& a, const Ex& b) {
            const double x = degreeOf(a), y = degreeOf(b);
            if (std::fabs(x - y) > 1e-9) return x > y;
            return powersOf(a) > powersOf(b);
        });
        if (minusFirst(s[0]))  // 1 - x rather than -x + 1
            for (int i = 1; i < s.size(); ++i)
                if (!minusFirst(s[i]) && s.size() <= 3) {
                    s.move(i, 0);
                    break;
                }
        // the imaginary part comes last
        std::stable_partition(s.begin(), s.end(), [](const Ex& x) { return !has(x, [](const Ex& y) { return isConst(y, "i"); }); });
        QVector<T> l;
        for (auto& x : s) l << fromEx(x);
        return tree(Tree::Add, {}, l);
    }
    case K::Mul: {
        if (minusFirst(e)) return tree(Tree::Neg, {}, {fromEx(neg(e))});
        // the ten's logarithm
        for (int i = 0; i < e->a.size(); ++i)
            if (e->a[i]->k == K::Pow && isNum(e->a[i]->a[1], -1) && same(e->a[i]->a[0], ln(num(10))))
                for (int k = 0; k < e->a.size(); ++k)
                    if (isFn(e->a[k], "ln")) {
                        Exs rest;
                        for (int j = 0; j < e->a.size(); ++j)
                            if (j != i && j != k) rest << e->a[j];
                        const T l = tree(Tree::Fn, "log", {fromEx(e->a[k]->a[0])});
                        if (rest.isEmpty()) return l;
                        const T r = fromEx(mul(rest));
                        return tree(Tree::Mul, {}, {r, l});
                    }
        Ex top, bottom;
        fraction(e, &top, &bottom);
        // measures stay on the line
        Exs ts = top->k == K::Mul ? top->a : Exs{top}, bs = bottom->k == K::Mul ? bottom->a : Exs{bottom}, us, uds;
        auto isU = [](const Ex& x) { return x->k == K::Unit || (x->k == K::Pow && x->a[0]->k == K::Unit); };
        for (int i = 0; i < ts.size();) {
            if (isU(ts[i])) us << ts.takeAt(i);
            else ++i;
        }
        for (int i = 0; i < bs.size();) {
            if (isU(bs[i])) uds << bs.takeAt(i);
            else ++i;
        }
        if (!us.isEmpty() || !uds.isEmpty()) {
            T u;
            if (!us.isEmpty()) u = product(us);
            else u = nullptr;
            if (!uds.isEmpty()) u = tree(Tree::Div, "units", {u ? u : tree(Tree::Number, "1"), product(uds)});
            Ex n = ts.isEmpty() && bs.isEmpty() ? num(1) : mul(mul(ts), pow(mul(bs), num(-1)));
            return tree(Tree::Mul, "quantity", {fromEx(n), u});
        }
        const bool whole = bs.isEmpty() || (bs.size() == 1 && isNum(bs[0], 1));
        if (whole) return product(ts);
        return tree(Tree::Div, {}, {product(ts), product(bs)});
    }
    case K::Pow: {
        const Ex &b = e->a[0], &n = e->a[1];
        if (n->k == K::Num) {
            if (n->q.sign() < 0 && !isConst(b, "e")) return tree(Tree::Div, {}, {tree(Tree::Number, "1"), fromEx(pow(b, num(-n->q)))});
            if (n->q.num().isOne() && !n->q.isInt()) return n->q.den() == Big(2) ? tree(Tree::Root, {}, {fromEx(b)}) : tree(Tree::Root, {}, {fromEx(b), tree(Tree::Number, n->q.den().toString())});
        }
        return tree(Tree::Pow, {}, {fromEx(b), fromEx(n)});
    }
    case K::Fn: {
        if (e->name == "abs" && e->a.size() == 1) return tree(Tree::Abs, {}, {fromEx(e->a[0])});
        if (e->name == "factorial" && e->a.size() == 1) {
            const T x = fromEx(e->a[0]);
            return tree(Tree::Fact, {}, {x->k == Tree::Number || x->k == Tree::Name ? x : tree(Tree::Paren, {}, {x})});
        }
        if (e->name == "integral") {
            QVector<T> l;
            for (auto& x : e->a) l << fromEx(x);
            return tree(Tree::Integral, {}, l);
        }
        if (e->name == "derivative") return tree(Tree::Derivative, {}, {fromEx(e->a[0]), fromEx(e->a[1])});
        if (e->name == "±") return tree(Tree::PlusMinus, {}, {fromEx(e->a[0])});
        QVector<T> l;
        for (auto& x : e->a) l << fromEx(x);
        return tree(Tree::Fn, e->name, l);
    }
    case K::Rel: return tree(Tree::Rel, e->name, {fromEx(e->a[0]), fromEx(e->a[1])});
    case K::List: {
        QVector<T> l;
        for (auto& x : e->a) l << fromEx(x);
        return tree(Tree::List, {}, l);
    }
    }
    return tree(Tree::Text, "?");
}

// ---------------------------------------------------------------- as text
namespace {
QString superscript(const QString& digits) {
    static const QString sup = QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹");
    QString o;
    for (QChar c : digits) o += c == '-' ? QChar(0x207b) : sup[c.digitValue()];
    return o;
}
bool allDigits(const QString& s) {
    return !s.isEmpty() && std::all_of(s.begin(), s.end(), [](QChar c) { return c.isDigit(); });
}
QString constant(const QString& s) { return s == "pi" ? QStringLiteral("π") : s == "inf" ? QStringLiteral("∞") : s; }

int level(const T& t) {
    switch (t->k) {
    case Tree::Rel: return 0;
    case Tree::Add:
    case Tree::PlusMinus: return 1;
    case Tree::Neg: return 1;
    case Tree::Mul: return t->a.size() == 1 ? level(t->a[0]) : 2;
    case Tree::Div: return 2;
    case Tree::Integral:
    case Tree::Derivative:
    case Tree::Sum:
    case Tree::Product:
    case Tree::Lim: return 2;
    case Tree::Pow:
    case Tree::Fact:
    case Tree::Percent: return 4;
    default: return 5;
    }
}

QString shownName(const QString& n) {
    const int u = int(n.indexOf('_'));
    if (u < 0) return n;
    const QString s = n.mid(u + 1);
    if (!allDigits(s)) return n;
    QString o = n.left(u);
    for (QChar c : s) o += QChar(0x2080 + c.digitValue());
    return o;
}

QString functionShown(const QString& f) {
    static const QHash<QString, QString> h = {{"asin", "arcsin"}, {"acos", "arccos"}, {"atan", "arctan"}, {"ncr", "nCr"}, {"npr", "nPr"}, {"log2", "log₂"}};
    return h.value(f, f);
}

struct Writer {
    const Options& o;
    QString at(const T& t, int least) {
        const QString s = write(t);
        return level(t) < least ? "(" + s + ")" : s;
    }
    QString write(const T& t) {
        switch (t->k) {
        case Tree::Number: {
            QString s = t->s;
            if (o.decimalComma) s.replace('.', ',');
            return s;
        }
        case Tree::Name: return shownName(t->s);
        case Tree::Const: return constant(t->s);
        case Tree::Unit:
        case Tree::Text: return t->s;
        case Tree::Add: {
            QString s;
            for (int i = 0; i < t->a.size(); ++i) {
                const T& x = t->a[i];
                if (x->k == Tree::Neg) s += (i ? QStringLiteral(" − ") : QStringLiteral("−")) + at(x->a[0], 2);
                else s += (i ? " + " : "") + at(x, i ? 2 : 1);
            }
            return s;
        }
        case Tree::PlusMinus: return t->a.size() == 1 ? QStringLiteral("±") + at(t->a[0], 2) : at(t->a[0], 1) + QStringLiteral(" ± ") + at(t->a[1], 2);
        case Tree::Neg: return QStringLiteral("−") + at(t->a[0], 2);
        case Tree::Mul: {
            if (t->s == "quantity") {
                const QString u = write(t->a[1]);
                return at(t->a[0], 2) + (u.startsWith(QChar(0xb0)) ? " " : " ") + u;
            }
            if (t->s == "of") return at(t->a[0], 2) + " of " + at(t->a[1], 2);
            QString s;
            for (int i = 0; i < t->a.size(); ++i) {
                const T& x = t->a[i];
                const QString p = x->k == Tree::Div && t->a.size() > 1 ? "(" + write(x) + ")" : at(x, i ? 3 : 2);
                if (i) {
                    const bool tight = !t->dot && !(s.back().isDigit() && p[0].isDigit());
                    // letters and functions next to each other need room
                    const bool words = s.back().isLetter() && p[0].isLetter() && (x->k == Tree::Fn || t->a[i - 1]->k == Tree::Fn || t->a[i - 1]->k == Tree::Unit || x->k == Tree::Unit);
                    const auto letter = [](QChar c) { return c.unicode() < 128 && c.isLetter(); };
                    static const QString together = "xyzabcnkt";
                    if (!t->dot && letter(s.back()) && letter(p[0]) && x->k != Tree::Fn && t->a[i - 1]->k != Tree::Fn && x->k != Tree::Unit && t->a[i - 1]->k != Tree::Unit) {
                        static const QSet<QString> words = {"an", "at", "by", "ab"};
                        const QString pair = QString(s.back()) + p[0];
                        if (!together.contains(s.back()) || !together.contains(p[0]) || words.contains(pair)) {  // e x would be read as one name
                            s += QStringLiteral("·") + p;
                            continue;
                        }
                    }
                    if (!t->dot && t->a[i - 1]->k == Tree::Pow && s.back() != ')' && QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹").indexOf(s.back()) < 0) {  // e^x · y
                        s += QStringLiteral("·") + p;
                        continue;
                    }
                    const bool afterRoot = t->a[i - 1]->k == Tree::Root && !s.endsWith(')');
                    s += t->dot ? QStringLiteral(" · ") : afterRoot ? QStringLiteral("·") : tight ? (words || t->a[i - 1]->k == Tree::Fn || (x->k == Tree::Fn && s.back().isLetter()) ? " " : "") : QStringLiteral("·");
                }
                s += p;
            }
            return s;
        }
        case Tree::Div:
            if (t->s == "units") return write(t->a[0]) + "/" + at(t->a[1], 3);
            return at(t->a[0], 2) + "/" + (level(t->a[1]) <= 2 ? "(" + write(t->a[1]) + ")" : write(t->a[1]));
        case Tree::Pow: {
            const T &b = t->a[0], &e = t->a[1];
            QString base = level(b) <= 4 || b->k == Tree::Root ? (b->k == Tree::Root ? "(" + write(b) + ")" : "(" + write(b) + ")") : write(b);
            if (b->k == Tree::Fn) base = write(b);
            if (e->k == Tree::Number && allDigits(e->s)) return base + superscript(e->s);
            if (e->k == Tree::Neg && e->a[0]->k == Tree::Number && allDigits(e->a[0]->s)) return base + superscript("-" + e->a[0]->s);
            return base + "^" + (level(e) < 5 || e->k == Tree::Fn ? "(" + write(e) + ")" : write(e));
        }
        case Tree::Root: {
            const QString x = write(t->a[0]);
            const bool simple = t->a[0]->k == Tree::Number || (t->a[0]->k == Tree::Name && x.size() == 1) || t->a[0]->k == Tree::Const;
            if (t->a.size() == 1) return QStringLiteral("√") + (simple ? x : "(" + x + ")");
            if (t->a[1]->k == Tree::Number && t->a[1]->s == "3") return QStringLiteral("∛") + (simple ? x : "(" + x + ")");
            return "root(" + write(t->a[1]) + "; " + x + ")";
        }
        case Tree::Fn:
        case Tree::Call: {
            QStringList l;
            for (auto& x : t->a) l << write(x);
            if (t->s == "log" && l.size() == 2) return "log_" + (t->a[0]->k == Tree::Number || t->a[0]->k == Tree::Name ? l[0] : "(" + l[0] + ")") + "(" + l[1] + ")";
            return functionShown(t->s) + "(" + l.join(o.decimalComma ? "; " : ", ") + ")";
        }
        case Tree::Fact: return at(t->a[0], 5) + "!";
        case Tree::Percent: return at(t->a[0], 4) + QStringLiteral(" %");
        case Tree::Degree: return at(t->a[0], 4) + QStringLiteral("°");
        case Tree::Abs: return "|" + write(t->a[0]) + "|";
        case Tree::Paren: return t->s == "quantity" ? write(t->a[0]) : "(" + write(t->a[0]) + ")";
        case Tree::Rel: {
            static const QHash<QString, QString> h = {{"<=", "≤"}, {">=", "≥"}, {"!=", "≠"}};
            return write(t->a[0]) + " " + h.value(t->s, t->s) + " " + write(t->a[1]);
        }
        case Tree::List: {
            QStringList l;
            for (auto& x : t->a) l << write(x);
            return l.join(o.decimalComma ? "; " : ", ");
        }
        case Tree::Matrix: {
            QStringList rows;
            for (auto& r : t->a) {
                QStringList l;
                for (auto& x : r->a) l << write(x);
                rows << l.join(", ");
            }
            return "[" + rows.join("; ") + "]";
        }
        case Tree::Integral: {
            QString s = QStringLiteral("∫");
            if (t->a.size() == 4) s += "_" + at(t->a[2], 5) + "^" + at(t->a[3], 5);
            return s + " " + at(t->a[0], 2) + " d" + write(t->a[1]);
        }
        case Tree::Derivative: return "d/d" + write(t->a[1]) + " " + (t->a[0]->k == Tree::Name || t->a[0]->k == Tree::Pow || t->a[0]->k == Tree::Fn ? write(t->a[0]) : "(" + write(t->a[0]) + ")");
        case Tree::Sum:
        case Tree::Product: return QString(t->k == Tree::Sum ? "Σ" : "Π") + "_(" + write(t->a[1]) + "=" + write(t->a[2]) + ")^" + at(t->a[3], 5) + " " + at(t->a[0], 2);
        case Tree::Lim: return "lim(" + write(t->a[1]) + " → " + write(t->a[2]) + t->s + ") " + at(t->a[0], 2);
        default: return "?";
        }
    }
};

struct LatexWriter {
    QString at(const T& t, int least) {
        const QString s = write(t);
        return level(t) < least && t->k != Tree::Div ? "\\left(" + s + "\\right)" : s;
    }
    static QString letter(const QString& n) {
        static const QHash<QString, QString> g = {{"θ", "\\theta"}, {"α", "\\alpha"}, {"β", "\\beta"}, {"γ", "\\gamma"}, {"δ", "\\delta"}, {"λ", "\\lambda"}, {"μ", "\\mu"}, {"φ", "\\varphi"}, {"ω", "\\omega"}, {"σ", "\\sigma"}, {"τ", "\\tau"}, {"ρ", "\\rho"}, {"ε", "\\varepsilon"}};
        const int u = int(n.indexOf('_'));
        if (u > 0) return letter(n.left(u)) + "_{" + n.mid(u + 1) + "}";
        if (g.contains(n)) return g[n];
        return n.size() > 1 ? "\\mathit{" + n + "}" : n;
    }
    QString write(const T& t) {
        switch (t->k) {
        case Tree::Number: return t->s;
        case Tree::Name: return letter(t->s);
        case Tree::Const: return t->s == "pi" ? "\\pi" : t->s == "inf" ? "\\infty" : t->s;
        case Tree::Unit: return "\\mathrm{" + QString(t->s).replace("°", "^{\\circ}").replace("µ", "\\mu ") + "}";
        case Tree::Text: return "\\text{" + t->s + "}";
        case Tree::Add: {
            QString s;
            for (int i = 0; i < t->a.size(); ++i) {
                const T& x = t->a[i];
                if (x->k == Tree::Neg) s += (i ? " - " : "-") + at(x->a[0], 2);
                else s += (i ? " + " : "") + at(x, i ? 2 : 1);
            }
            return s;
        }
        case Tree::PlusMinus: return t->a.size() == 1 ? "\\pm " + at(t->a[0], 2) : at(t->a[0], 1) + " \\pm " + at(t->a[1], 2);
        case Tree::Neg: return "-" + at(t->a[0], 2);
        case Tree::Mul: {
            if (t->s == "quantity") return at(t->a[0], 2) + "\\," + write(t->a[1]);
            if (t->s == "of") return at(t->a[0], 2) + " \\cdot " + at(t->a[1], 2);
            QString s;
            for (int i = 0; i < t->a.size(); ++i) {
                const QString p = at(t->a[i], i ? 3 : 2);
                if (i) s += t->dot || (s.back().isDigit() && p[0].isDigit()) ? " \\cdot " : s.back().isLetter() && p[0].isLetter() ? " " : "";
                s += p;
            }
            return s;
        }
        case Tree::Div: return "\\frac{" + write(t->a[0]) + "}{" + write(t->a[1]) + "}";
        case Tree::Pow: {
            const T& b = t->a[0];
            QString base = level(b) <= 4 || b->k == Tree::Root ? "\\left(" + write(b) + "\\right)" : write(b);
            if (b->k == Tree::Fn && b->a.size() == 1) return functionName(b->s) + "^{" + write(t->a[1]) + "}\\left(" + write(b->a[0]) + "\\right)";
            return base + "^{" + write(t->a[1]) + "}";
        }
        case Tree::Root: return t->a.size() == 1 ? "\\sqrt{" + write(t->a[0]) + "}" : "\\sqrt[" + write(t->a[1]) + "]{" + write(t->a[0]) + "}";
        case Tree::Fn:
        case Tree::Call: {
            QStringList l;
            for (auto& x : t->a) l << write(x);
            if (t->s == "log" && l.size() == 2) return "\\log_{" + l[0] + "}\\left(" + l[1] + "\\right)";
            if (t->s == "ncr" && l.size() == 2) return "\\binom{" + l[0] + "}{" + l[1] + "}";
            return (t->k == Tree::Call ? letter(t->s) : functionName(t->s)) + "\\left(" + l.join(", ") + "\\right)";
        }
        case Tree::Fact: return at(t->a[0], 5) + "!";
        case Tree::Percent: return at(t->a[0], 4) + "\\%";
        case Tree::Degree: return at(t->a[0], 4) + "^{\\circ}";
        case Tree::Abs: return "\\left|" + write(t->a[0]) + "\\right|";
        case Tree::Paren: return t->s == "quantity" ? write(t->a[0]) : "\\left(" + write(t->a[0]) + "\\right)";
        case Tree::Rel: {
            static const QHash<QString, QString> h = {{"<=", "\\le"}, {">=", "\\ge"}, {"!=", "\\ne"}};
            return write(t->a[0]) + " " + h.value(t->s, t->s) + " " + write(t->a[1]);
        }
        case Tree::List: {
            QStringList l;
            for (auto& x : t->a) l << write(x);
            return l.join(", \\; ");
        }
        case Tree::Matrix: {
            QStringList rows;
            for (auto& r : t->a) {
                QStringList l;
                for (auto& x : r->a) l << write(x);
                rows << l.join(" & ");
            }
            return "\\begin{pmatrix} " + rows.join(" \\\\ ") + " \\end{pmatrix}";
        }
        case Tree::Integral: {
            QString s = "\\int";
            if (t->a.size() == 4) s += "_{" + write(t->a[2]) + "}^{" + write(t->a[3]) + "}";
            return s + " " + at(t->a[0], 2) + "\\,d" + write(t->a[1]);
        }
        case Tree::Derivative: return "\\frac{d}{d" + write(t->a[1]) + "} " + at(t->a[0], 3);
        case Tree::Sum:
        case Tree::Product: return QString(t->k == Tree::Sum ? "\\sum" : "\\prod") + "_{" + write(t->a[1]) + "=" + write(t->a[2]) + "}^{" + write(t->a[3]) + "} " + at(t->a[0], 2);
        case Tree::Lim: return "\\lim_{" + write(t->a[1]) + " \\to " + write(t->a[2]) + (t->s.isEmpty() ? QString() : "^{" + t->s + "}") + "} " + at(t->a[0], 2);
        default: return "?";
        }
    }
    static QString functionName(const QString& f) {
        static const QSet<QString> own = {"sin", "cos", "tan", "sec", "csc", "cot", "sinh", "cosh", "tanh", "ln", "log", "min", "max", "gcd"};
        if (own.contains(f)) return "\\" + f;
        if (f == "asin" || f == "acos" || f == "atan") return "\\arc" + f.mid(1);
        return "\\operatorname{" + f + "}";
    }
};
}  // namespace

QString plain(const T& t, const Options& o) { return Writer{o}.write(t); }
QString latex(const T& t) { return LatexWriter().write(t); }
QString plain(const Ex& e, const Options& o) { return plain(fromEx(e), o); }
QString latex(const Ex& e) { return latex(fromEx(e)); }

QString decimal(double v, const Options& o) {
    QString s;
    if (v != 0 && (std::fabs(v) >= 1e15 || std::fabs(v) < 1e-6)) return plain(realNumber(v), o);
    const int whole = v == 0 ? 1 : std::max(1, int(std::floor(std::log10(std::fabs(v)))) + 1);
    s = QString::number(v, 'f', std::max(0, std::min(o.digits, 15 - whole)));
    if (s.contains('.')) {
        while (s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
    }
    if (s == "-0") s = "0";
    s.replace('-', QChar(0x2212));
    if (o.decimalComma) s.replace('.', ',');
    return s;
}

QString decimal(const Rat& q, const Options& o, bool* exact) {
    const double d = std::fabs(q.toDouble());
    if (!q.isInt() && d < 1e-6) {
        *exact = false;
        return decimal(q.toDouble(), o);
    }
    QString s = q.toDecimal(o.digits, exact);
    s.replace('-', QChar(0x2212));
    if (o.decimalComma) s.replace('.', ',');
    return s;
}
}  // namespace cas
