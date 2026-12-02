#include "matrix.h"

#include <QRegularExpression>

#include "algebra.h"
#include "solve.h"

namespace cas {
namespace matrix {
namespace {
const QSet<QString>& functions() {
    static const QSet<QString> f{"det", "determinant", "inv", "inverse", "transpose", "trace", "tr", "rank", "rref", "eigenvalues", "eigenvectors", "eig", "identity", "dot", "cross", "norm", "adj", "linsolve"};
    return f;
}

Ex clean(const Ex& e) { return isNum(e) || e->k == K::Real ? e : simplify(e); }

bool isZero(const Ex& e) {
    if (isNum(e)) return isNum(e, 0);
    if (e->k == K::Real) return std::fabs(e->d) < 1e-11;
    const Ex s = simplify(e);
    if (isNum(s)) return isNum(s, 0);
    if (symbols(s).isEmpty()) return std::abs(value(s)) < 1e-11;
    return false;
}

Rows make(int r, int c) { return Rows(r, Exs(c, num(0))); }
int rowsOf(const Rows& m) { return int(m.size()); }
int colsOf(const Rows& m) { return m.isEmpty() ? 0 : int(m[0].size()); }
bool square(const Rows& m) { return rowsOf(m) == colsOf(m); }
[[noreturn]] void fail(const char* why) { throw Error{QString::fromLatin1(why)}; }

Rows unitMatrix(int n) {
    Rows m = make(n, n);
    for (int i = 0; i < n; ++i) m[i][i] = num(1);
    return m;
}

Rows transposed(const Rows& a) {
    Rows m = make(colsOf(a), rowsOf(a));
    for (int i = 0; i < rowsOf(a); ++i)
        for (int j = 0; j < colsOf(a); ++j) m[j][i] = a[i][j];
    return m;
}

Rows scaled(const Rows& a, const Ex& k) {
    Rows m = a;
    for (auto& r : m)
        for (auto& x : r) x = clean(mul(x, k));
    return m;
}

Rows sum(const Rows& a, const Rows& b) {
    if (rowsOf(a) != rowsOf(b) || colsOf(a) != colsOf(b)) fail("These matrices aren't of the same size");
    Rows m = a;
    for (int i = 0; i < rowsOf(a); ++i)
        for (int j = 0; j < colsOf(a); ++j) m[i][j] = clean(add(a[i][j], b[i][j]));
    return m;
}

Rows beside(const Rows& a, const Rows& b) {
    Rows m = a;
    for (int i = 0; i < rowsOf(a); ++i) m[i] += b[i];
    return m;
}

// \begin{pmatrix} 1 & 2 \\ 3 & 4 \end{pmatrix}
QString withoutLatex(const QString& in) {
    static const QRegularExpression env(R"(\\begin\{([pbvVB]?)matrix\}(.*?)\\end\{\1matrix\})", QRegularExpression::DotMatchesEverythingOption);
    QString s = in;
    for (auto m = env.match(s); m.hasMatch(); m = env.match(s)) {
        QStringList rows;
        for (auto& r : m.captured(2).split("\\\\")) {
            QStringList cells;
            for (auto& c : r.split('&')) cells << c.trimmed();
            if (!(cells.size() == 1 && cells[0].isEmpty())) rows << cells.join(", ");
        }
        const QString lit = "[" + rows.join("; ") + (rows.size() == 1 ? ";]" : "]");
        s.replace(m.capturedStart(), m.capturedLength(), m.captured(1).compare("v", Qt::CaseInsensitive) == 0 ? "det(" + lit + ")" : lit);
    }
    s.replace("\\cdot", "*").replace("\\times", "*").replace("\\left", "").replace("\\right", "").replace("^{-1}", "^(-1)").replace("^{T}", "^T").replace("^\\top", "^T").replace("\\det", "det");
    return s;
}

struct Val {
    bool m = false, flat = false;  // flat: [1, 2, 3], which may stand or lie
    Rows rows;
    Ex s;
    T t;
};

class Reader {
public:
    Reader(const QString& text, const Names& n, const Options& o) : s_(text), n_(n), o_(o) {}
    bool works = false;

    Val all() {
        Val v = expr();
        space();
        if (i_ < s_.size()) throw Error{"This can't be read"};
        return v;
    }
    bool sawMatrix = false;

private:
    void space() {
        while (i_ < s_.size() && s_[i_].isSpace()) ++i_;
    }
    QChar cur() {
        space();
        return i_ < s_.size() ? s_[i_] : QChar();
    }

    Val expr() {
        bool minus = false;
        if (cur() == '-' || cur() == QChar(0x2212)) {
            minus = true;
            ++i_;
        } else if (cur() == '+') {
            ++i_;
        }
        Val v = term();
        if (minus) {
            if (v.m) v.rows = scaled(v.rows, num(-1));
            else v.s = neg(v.s);
            v.t = cas::tree(Tree::Neg, {}, {v.t});
        }
        while (cur() == '+' || cur() == '-' || cur() == QChar(0x2212)) {
            const bool less = s_[i_] != '+';
            ++i_;
            works = true;
            Val b = term();
            if (v.m != b.m) throw Error{"A number can't be added to a matrix"};
            if (v.m) v.rows = sum(v.rows, less ? scaled(b.rows, num(-1)) : b.rows);
            else v.s = less ? sub(v.s, b.s) : add(v.s, b.s);
            v.flat = v.flat && b.flat;
            v.t = cas::tree(Tree::Add, {}, {v.t, less ? cas::tree(Tree::Neg, {}, {b.t}) : b.t});
        }
        return v;
    }

    static Val times(Val a, Val b) {
        Val r;
        r.t = cas::tree(Tree::Mul, {}, {a.t, b.t}, true);
        r.m = a.m || b.m;
        if (a.m && b.m) {
            // a list of numbers stands or lies as it fits
            if (colsOf(a.rows) != rowsOf(b.rows) && b.flat && rowsOf(b.rows) == 1 && colsOf(b.rows) == colsOf(a.rows)) b.rows = transposed(b.rows);
            else if (colsOf(a.rows) != rowsOf(b.rows) && a.flat && rowsOf(a.rows) == 1 && colsOf(a.rows) == 1) a.rows = transposed(a.rows);
            if (colsOf(a.rows) != rowsOf(b.rows)) fail("The first one needs as many columns as the second one has rows");
            r.rows = product(a.rows, b.rows);
        } else if (r.m) {
            r.rows = scaled(a.m ? a.rows : b.rows, a.m ? b.s : a.s);
            r.flat = a.m ? a.flat : b.flat;
        } else {
            r.s = mul(a.s, b.s);
        }
        return r;
    }

    Val term() {
        Val v = factor();
        for (;;) {
            const QChar c = cur();
            if (c == '*' || c == QChar(0xB7) || c == QChar(0xD7) || c == QChar(0x22C5)) {
                ++i_;
                works = true;
                v = times(v, factor());
            } else if (c == '/' || c == QChar(0xF7)) {
                ++i_;
                works = true;
                Val b = factor();
                if (b.m) throw Error{"Dividing by a matrix isn't possible; multiply by its inverse"};
                if (isZero(b.s)) throw Error{"Dividing by zero isn't possible"};
                Val r = v;
                if (v.m) r.rows = scaled(v.rows, pow(b.s, num(-1)));
                else r.s = div(v.s, b.s);
                r.t = cas::tree(Tree::Div, {}, {v.t, b.t});
                v = r;
            } else if (!c.isNull() && (c == '[' || c == '(' || c.isLetterOrNumber() || c == QChar(0x221A))) {
                works = true;
                v = times(v, factor());
            } else {
                return v;
            }
        }
    }

    Val factor() {
        Val v = primary();
        for (;;) {
            const QChar c = cur();
            if ((c == '\'' || c == QChar(0x1D40)) && v.m) {
                ++i_;
                works = true;
                v.rows = transposed(v.rows);
                v.flat = false;
                v.t = cas::tree(Tree::Pow, {}, {v.t, cas::tree(Tree::Text, "T")});
            } else if (c == '^') {
                ++i_;
                works = true;
                if (v.m && cur() == 'T' && (i_ + 1 >= s_.size() || !s_[i_ + 1].isLetterOrNumber())) {
                    ++i_;
                    v.rows = transposed(v.rows);
                    v.flat = false;
                    v.t = cas::tree(Tree::Pow, {}, {v.t, cas::tree(Tree::Text, "T")});
                    continue;
                }
                bool minus = false;
                if (cur() == '-' || cur() == QChar(0x2212)) {
                    minus = true;
                    ++i_;
                }
                Val e = primary();
                if (e.m) throw Error{"A matrix can't be an exponent"};
                if (minus) e.s = neg(e.s);
                const T shown = minus ? cas::tree(Tree::Neg, {}, {e.t}) : e.t;
                if (!v.m) {
                    v.s = pow(v.s, e.s);
                } else {
                    const Ex k = clean(e.s);
                    if (!isInt(k) || !k->q.num().fits() || qAbs(k->q.num().toLong()) > 200) throw Error{"The exponent of a matrix has to be a whole number"};
                    v.rows = powered(v.rows, int(k->q.num().toLong()));
                    v.flat = false;
                }
                v.t = cas::tree(Tree::Pow, {}, {v.t, shown});
            } else {
                return v;
            }
        }
    }

    static Rows powered(const Rows& a, int n) {
        if (!square(a)) fail("Only a square matrix has powers");
        Rows b = a;
        if (n < 0 && !inverse(a, &b)) fail("This matrix has no inverse: its determinant is zero");
        Rows r = unitMatrix(rowsOf(a));
        for (int k = std::abs(n); k; k >>= 1) {
            if (k & 1) r = product(r, b);
            if (k > 1) b = product(b, b);
        }
        return r;
    }

    Val scalar(const QString& text) {
        const Reading r = parse(text, n_, o_, 0);
        if (!r.ok) throw Error{r.error.isEmpty() ? QString("This can't be read") : r.error};
        Val v;
        v.s = toEx(r.tree, n_, o_);
        v.t = r.tree;
        if (v.s->k == K::List || v.s->k == K::Rel) throw Error{"This can't be read"};
        return v;
    }

    int close(int from) const {  // of the bracket there
        static const QString open = "([{", shut = ")]}";
        int d = 0;
        for (int k = from; k < s_.size(); ++k) {
            if (open.contains(s_[k])) ++d;
            if (shut.contains(s_[k]) && --d == 0) return k;
        }
        throw Error{"A bracket is missing"};
    }

    QStringList parts(const QString& in, const QString& at) const {  // at commas or semicolons that aren't inside anything
        QStringList l{QString()};
        int d = 0;
        for (int k = 0; k < in.size(); ++k) {
            const QChar c = in[k];
            if (c == '(' || c == '[' || c == '{') ++d;
            if (c == ')' || c == ']' || c == '}') --d;
            const bool decimal = c == ',' && o_.decimalComma && k > 0 && in[k - 1].isDigit() && k + 1 < in.size() && in[k + 1].isDigit();
            if (d == 0 && at.contains(c) && !decimal) l << QString();
            else l.last() += c;
        }
        return l;
    }

    Val literal() {
        const int e = close(i_);
        const QString in = s_.mid(i_ + 1, e - i_ - 1).trimmed();
        i_ = e + 1;
        sawMatrix = true;
        Val v;
        v.m = true;
        QStringList rows = parts(in, ";");
        if (rows.size() > 1 && rows.last().trimmed().isEmpty()) rows.removeLast();
        const QStringList inner = parts(in, ",");
        if (rows.size() == 1 && !inner.isEmpty() && inner[0].trimmed().startsWith('[')) {  // [[1, 2], [3, 4]]
            rows.clear();
            for (auto& r : inner) {
                const QString x = r.trimmed();
                if (!x.startsWith('[') || !x.endsWith(']')) throw Error{"This can't be read"};
                rows << x.mid(1, x.size() - 2);
            }
        } else if (rows.size() == 1 && !in.endsWith(';')) {
            v.flat = true;
        }
        QVector<T> shown;
        for (auto& r : std::as_const(rows)) {
            QStringList cells = parts(r, ",");
            if (cells.size() == 1) {  // [1 2; 3 4]
                static const QRegularExpression gap("\\s+");
                const QStringList w = r.trimmed().split(gap);
                static const QRegularExpression one(R"(^[-+]?[\w.,/]+$)");
                bool all = w.size() > 1;
                for (auto& x : w) all = all && one.match(x).hasMatch();
                if (all) cells = w;
            }
            Exs l;
            QVector<T> ts;
            for (auto& c : std::as_const(cells)) {
                if (c.trimmed().isEmpty()) throw Error{"Something is missing in the matrix"};
                const Val x = scalar(c.trimmed());
                l << clean(x.s);
                ts << x.t;
            }
            if (!v.rows.isEmpty() && l.size() != colsOf(v.rows)) throw Error{"The rows of the matrix aren't equally long"};
            v.rows << l;
            shown << cas::tree(Tree::List, {}, ts);
        }
        if (v.rows.isEmpty()) throw Error{"Something is missing in the matrix"};
        if (rowsOf(v.rows) > 40 || colsOf(v.rows) > 40) throw Error{"This is too much to work out here"};
        v.t = cas::tree(Tree::Matrix, {}, shown);
        return v;
    }

    Val primary() {
        const QChar c = cur();
        if (c.isNull()) throw Error{"Something is missing at the end"};
        if (c == '[') return literal();
        if (c == '(') {
            const int e = close(i_);
            const QString in = s_.mid(i_ + 1, e - i_ - 1);
            i_ = e + 1;
            Reader r(in, n_, o_);
            Val v = r.all();
            works = works || r.works;
            sawMatrix = sawMatrix || r.sawMatrix;
            v.t = cas::tree(Tree::Paren, {}, {v.t});
            return v;
        }
        static const QRegularExpression number(R"(\G(?:\d+(?:[.]\d+)?(?:[eE][-+]?\d+)?))"), numberC(R"(\G(?:\d+(?:[.,]\d+)?))"), word(R"(\G[\p{L}][\p{L}\d_]*)", QRegularExpression::UseUnicodePropertiesOption);
        if (c.isDigit() || c == '.') {
            const auto m = (o_.decimalComma ? numberC : number).match(s_, i_);
            if (!m.hasMatch()) throw Error{"This can't be read"};
            i_ = int(m.capturedEnd());
            return scalar(m.captured());
        }
        if (c == QChar(0x221A)) {
            const int from = i_++;
            if (cur() == '(') i_ = close(i_) + 1;
            else primary();
            return scalar(s_.mid(from, i_ - from));
        }
        const auto m = word.match(s_, i_);
        if (!m.hasMatch()) throw Error{"This can't be read"};
        const QString w = m.captured(), low = w.toLower();
        const int from = i_;
        i_ = int(m.capturedEnd());
        const bool bracket = i_ < s_.size() && s_[i_] == '(';
        if (functions().contains(low) && !n_.matrices.contains(w) && (bracket || (i_ < s_.size() && cur() == '['))) {
            QVector<Val> args;
            if (bracket) {
                const int e = close(i_);
                const QString in = s_.mid(i_ + 1, e - i_ - 1);
                i_ = e + 1;
                for (auto& p : parts(in, ",;")) {
                    Reader r(p, n_, o_);
                    args << r.all();
                    sawMatrix = sawMatrix || r.sawMatrix;
                }
            } else {
                args << literal();
            }
            works = true;
            return call(low, args);
        }
        if (n_.matrices.contains(w)) {
            sawMatrix = true;
            Val v;
            v.m = true;
            v.rows = n_.matrices[w];
            v.t = cas::tree(Tree::Name, w);
            return v;
        }
        if (bracket) i_ = close(i_) + 1;  // sin(2), or the person's own
        return scalar(s_.mid(from, i_ - from));
    }

public:
    QVector<Step> steps;
    QString kind;
    QVector<Answer::Result> extra;

private:
    static const Rows& need(const QVector<Val>& a, int k) {
        if (k >= a.size() || !a[k].m) fail("This function needs a matrix");
        return a[k].rows;
    }
    Exs vectorOf(const Val& v) const {
        if (!v.m || (rowsOf(v.rows) != 1 && colsOf(v.rows) != 1)) fail("This function needs vectors");
        Exs l;
        for (auto& r : v.rows) l += r;
        return l;
    }

    Val call(const QString& f, const QVector<Val>& a) {
        Val v;
        QVector<T> ts;
        for (auto& x : a) ts << x.t;
        v.t = cas::tree(Tree::Fn, f == "determinant" ? "det" : f == "inverse" ? "inv" : f == "tr" ? "trace" : f == "eig" ? "eigenvalues" : f, ts);
        Steps st;
        if (f == "det" || f == "determinant") {
            v.s = det(need(a, 0), &st);
        } else if (f == "inv" || f == "inverse") {
            v.m = true;
            if (!inverse(need(a, 0), &v.rows, &st)) fail("This matrix has no inverse: its determinant is zero");
        } else if (f == "transpose") {
            v.m = true;
            v.rows = transposed(need(a, 0));
        } else if (f == "trace" || f == "tr") {
            const Rows& m = need(a, 0);
            if (!square(m)) fail("Only a square matrix has a trace");
            Exs l;
            for (int i = 0; i < rowsOf(m); ++i) l << m[i][i];
            v.s = clean(add(l));
        } else if (f == "rank") {
            QVector<int> p;
            const Rows r = reduced(need(a, 0), &p);
            st.list.append({"Rows are combined until each one begins further to the right", nullptr, tree(r)});
            st.list.append({"The rows that aren't zero are counted", nullptr});
            v.s = num(p.size());
        } else if (f == "rref") {
            v.m = true;
            v.rows = reduced(need(a, 0));
        } else if (f == "adj") {
            const Rows& m = need(a, 0);
            if (!square(m)) fail("Only a square matrix has an adjugate");
            v.m = true;
            v.rows = make(rowsOf(m), rowsOf(m));
            for (int i = 0; i < rowsOf(m); ++i)
                for (int j = 0; j < rowsOf(m); ++j) {
                    Rows k;
                    for (int r = 0; r < rowsOf(m); ++r)
                        if (r != i) {
                            Exs l;
                            for (int c = 0; c < rowsOf(m); ++c)
                                if (c != j) l << m[r][c];
                            k << l;
                        }
                    const Ex d = k.isEmpty() ? num(1) : det(k);
                    v.rows[j][i] = (i + j) % 2 ? clean(neg(d)) : d;
                }
        } else if (f == "identity") {
            if (a.size() != 1 || a[0].m || !isInt(clean(a[0].s)) || !clean(a[0].s)->q.num().fits()) fail("This function needs a whole number");
            const qint64 n = clean(a[0].s)->q.num().toLong();
            if (n < 1 || n > 12) fail("This function needs a whole number");
            v.m = true;
            v.rows = unitMatrix(int(n));
        } else if (f == "norm") {
            Exs l;
            for (auto& r : need(a, 0))
                for (auto& x : r) l << pow(x, num(2));
            v.s = clean(sqrt(clean(add(l))));
        } else if (f == "dot" || f == "cross") {
            if (a.size() != 2) fail("This function needs vectors");
            const Exs x = vectorOf(a[0]), y = vectorOf(a[1]);
            if (x.size() != y.size()) fail("These vectors aren't equally long");
            if (f == "dot") {
                Exs l;
                for (int i = 0; i < x.size(); ++i) l << mul(x[i], y[i]);
                v.s = clean(add(l));
            } else {
                if (x.size() != 3) fail("The cross product is for vectors with three numbers");
                auto c = [&](int i, int j) { return clean(sub(mul(x[i], y[j]), mul(x[j], y[i]))); };
                v.m = true;
                v.rows = {{c(1, 2), c(2, 0), c(0, 1)}};
                v.flat = true;
            }
        } else if (f == "linsolve") {
            v = solved(need(a, 0), a.size() > 1 ? a[1] : Val(), &st);
        } else {  // eigenvalues and eigenvectors
            const Rows& m = need(a, 0);
            if (!square(m) || rowsOf(m) > 8) fail("Only a square matrix has eigenvalues");
            const Exs p = characteristic(m);
            const Ex x = sym("λ");
            Exs terms;
            for (int i = 0; i < p.size(); ++i) terms << mul(p[i], pow(x, num(int(p.size()) - 1 - i)));
            const Ex poly = add(terms);
            st.say("The determinant of the matrix without λ on its diagonal has to be zero", rel("=", poly, num(0)));
            const Solution s = cas::solve(rel("=", poly, num(0)), "λ");
            if (s.values.isEmpty()) fail("The eigenvalues aren't found");
            v.m = true;
            v.flat = true;
            v.rows = {s.values};
            kind = "eigen";
            for (auto& k : s.values) {
                if (hasReal(k)) continue;
                Rows n = m;
                for (int i = 0; i < rowsOf(n); ++i) n[i][i] = clean(sub(n[i][i], k));
                QVector<int> piv;
                const Rows r = reduced(n, &piv);
                for (int free = 0; free < colsOf(n); ++free) {
                    if (piv.contains(free)) continue;
                    Rows vec = make(rowsOf(n), 1);
                    vec[free][0] = num(1);
                    for (int i = 0; i < piv.size(); ++i) vec[piv[i]][0] = clean(neg(r[i][free]));
                    extra.append({"Eigenvector", cas::tree(Tree::Rel, "→", {fromEx(k), tree(vec)})});
                }
            }
        }
        steps = st.list;
        return v;
    }

public:
    Val solved(const Rows& a, Val b, Steps* st) {
        if (!b.m) fail("This function needs a matrix");
        if (b.flat && rowsOf(b.rows) == 1 && rowsOf(a) != 1) b.rows = transposed(b.rows);
        if (rowsOf(a) != rowsOf(b.rows)) fail("Both sides need the same number of rows");
        const Rows both = beside(a, b.rows);
        QVector<int> p;
        const Rows r = reduced(both, &p);
        st->list.append({"Both sides beside each other", nullptr, tree(both)});
        st->list.append({"Rows are combined until the left side is done", nullptr, tree(r)});
        const int n = colsOf(a);
        for (int k : p)
            if (k >= n) fail("There is no solution");
        if (p.size() < n) fail("There are many solutions");
        Val v;
        v.m = true;
        v.rows = make(n, colsOf(b.rows));
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < colsOf(b.rows); ++j) v.rows[i][j] = r[i][n + j];
        v.t = tree(v.rows);
        return v;
    }

private:
    QString s_;
    const Names& n_;
    const Options& o_;
    int i_ = 0;
};

QString input(const QString& s) { return tidyInput(withoutLatex(s)).replace(QChar(0x2212), '-'); }
}  // namespace

bool looks(const QString& s, const Names& n) {
    if (s.size() > 4000) return false;
    if (s.contains("matrix}")) return true;
    static const QRegularExpression lit(R"(\[[^\[\]]*[;][^\[\]]*\]|\[\s*\[[^\[\]]+\]\s*(?:,\s*\[[^\[\]]+\]\s*)*\])");
    static const QRegularExpression call(R"(\b(?:det|determinant|inv|inverse|transpose|trace|tr|rank|rref|eigenvalues|eigenvectors|eig|identity|dot|cross|norm|adj|linsolve)\s*[(\[])", QRegularExpression::CaseInsensitiveOption);
    if (s.contains('[') && (lit.match(s).hasMatch() || call.match(s).hasMatch())) return true;
    if (call.match(s).hasMatch() && s.contains("identity")) return true;
    if (n.matrices.isEmpty()) return false;
    static const QRegularExpression word(R"([\p{L}][\p{L}\d_]*)", QRegularExpression::UseUnicodePropertiesOption);
    for (auto it = word.globalMatch(s); it.hasNext();)
        if (n.matrices.contains(it.next().captured())) return true;
    return false;
}

bool readable(const QString& s, const Names& n, const Options& o, bool* works) {
    if (!looks(s, n)) return false;
    try {
        Reader r(input(s), n, o);
        r.all();
        if (works) *works = r.works;
        return r.sawMatrix || r.works;
    } catch (const Error& e) {  // read, but it can't be done: that should be said
        static const QSet<QString> unread{"This can't be read", "A bracket is missing", "Something is missing at the end", "Something is missing in the matrix"};
        if (works) *works = true;
        return !unread.contains(e.text) && !e.text.contains("isn't known");
    }
}

bool defines(const QString& line, QString* name, QString* right) {
    static const QRegularExpression re(R"(^\s*([\p{L}][\p{L}\d_]*)\s*:?=\s*(\S.*?)\s*$)", QRegularExpression::UseUnicodePropertiesOption);
    const auto m = re.match(line);
    if (!m.hasMatch() || m.captured(2).contains('=')) return false;
    *name = m.captured(1);
    *right = m.captured(2);
    return true;
}

T tree(const Rows& m) {
    QVector<T> rows;
    for (auto& r : m) {
        QVector<T> l;
        for (auto& x : r) l << fromEx(x);
        rows << cas::tree(Tree::List, {}, l);
    }
    return cas::tree(Tree::Matrix, {}, rows);
}

QString plain(const Rows& m, const Options& o) { return cas::plain(tree(m), o); }

Rows product(const Rows& a, const Rows& b) {
    Rows m = make(rowsOf(a), colsOf(b));
    for (int i = 0; i < rowsOf(a); ++i)
        for (int j = 0; j < colsOf(b); ++j) {
            Exs l;
            for (int k = 0; k < colsOf(a); ++k) l << mul(a[i][k], b[k][j]);
            tick(colsOf(a));
            m[i][j] = clean(add(l));
        }
    return m;
}

Ex det(const Rows& a, Steps* steps) {
    const int n = rowsOf(a);
    if (!square(a)) fail("Only a square matrix has a determinant");
    if (n == 1) return a[0][0];
    if (n == 2) {
        const Ex d = clean(sub(mul(a[0][0], a[1][1]), mul(a[0][1], a[1][0])));
        if (steps) steps->say("One diagonal multiplied, less the other one", d);
        return d;
    }
    bool numbers = true;
    for (auto& r : a)
        for (auto& x : r) numbers = numbers && symbols(x).isEmpty();
    if (!numbers && n > 6) throw Error{"This is too much to work out here"};
    if (!numbers) {  // along the first row
        Exs l;
        for (int c = 0; c < n; ++c) {
            if (isZero(a[0][c])) continue;
            Rows k;
            for (int r = 1; r < n; ++r) {
                Exs x;
                for (int j = 0; j < n; ++j)
                    if (j != c) x << a[r][j];
                k << x;
            }
            const Ex d = det(k);
            l << (c % 2 ? neg(mul(a[0][c], d)) : mul(a[0][c], d));
        }
        const Ex d = clean(expand(add(l)));
        if (steps) steps->say("Along the first row: each entry times the determinant of what is left without its row and column", d);
        return d;
    }
    Rows m = a;
    bool minus = false;
    for (int c = 0; c < n; ++c) {
        int p = c;
        while (p < n && isZero(m[p][c])) ++p;
        if (p == n) {
            if (steps) steps->list.append({"Rows are combined until there are only zeros below the diagonal", nullptr, tree(m)});
            if (steps) steps->say("One of the numbers on the diagonal is zero", num(0));
            return num(0);
        }
        if (p != c) {
            m.swapItemsAt(p, c);
            minus = !minus;
        }
        for (int r = c + 1; r < n; ++r) {
            if (isZero(m[r][c])) continue;
            const Ex k = clean(div(m[r][c], m[c][c]));
            for (int j = c; j < n; ++j) m[r][j] = clean(sub(m[r][j], mul(k, m[c][j])));
            tick(n);
        }
    }
    Exs d{num(minus ? -1 : 1)};
    for (int i = 0; i < n; ++i) d << m[i][i];
    const Ex r = clean(mul(d));
    if (steps) {
        steps->list.append({"Rows are combined until there are only zeros below the diagonal", nullptr, tree(m)});
        steps->say(minus ? "The numbers on the diagonal multiplied; the sign changes because rows changed places" : "The numbers on the diagonal multiplied", r);
    }
    return r;
}

Rows reduced(Rows m, QVector<int>* pivots) {
    const int n = rowsOf(m), w = colsOf(m);
    int row = 0;
    for (int c = 0; c < w && row < n; ++c) {
        int p = row;
        while (p < n && isZero(m[p][c])) ++p;
        if (p == n) continue;
        if (p != row) m.swapItemsAt(p, row);
        const Ex k = m[row][c];
        for (int j = c; j < w; ++j) m[row][j] = clean(div(m[row][j], k));
        for (int r = 0; r < n; ++r) {
            if (r == row || isZero(m[r][c])) continue;
            const Ex f = m[r][c];
            for (int j = c; j < w; ++j) m[r][j] = clean(sub(m[r][j], mul(f, m[row][j])));
            tick(w);
        }
        if (pivots) pivots->append(c);
        ++row;
    }
    return m;
}

bool inverse(const Rows& a, Rows* out, Steps* steps) {
    const int n = rowsOf(a);
    if (!square(a)) fail("Only a square matrix has an inverse");
    const Rows both = beside(a, unitMatrix(n));
    QVector<int> p;
    const Rows r = reduced(both, &p);
    for (int i = 0; i < n; ++i)
        if (i >= p.size() || p[i] != i) return false;
    *out = make(n, n);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) (*out)[i][j] = r[i][n + j];
    if (steps) {
        steps->list.append({"The identity matrix beside it", nullptr, tree(both)});
        steps->list.append({"Rows are combined until the left side is the identity matrix; then the inverse stands on the right", nullptr, tree(r)});
    }
    return true;
}

Exs characteristic(const Rows& a) {  // Faddeev and LeVerrier
    const int n = rowsOf(a);
    Exs c{num(1)};
    Rows m = make(n, n);
    for (int k = 1; k <= n; ++k) {
        Rows next = product(a, m);
        for (int i = 0; i < n; ++i) next[i][i] = clean(add(next[i][i], c.last()));
        m = next;
        const Rows am = product(a, m);
        Exs tr;
        for (int i = 0; i < n; ++i) tr << am[i][i];
        c << clean(mul(num(Rat(-1, k)), add(tr)));
    }
    return c;
}

Answer answer(const QString& problem, Engine* e) {
    Answer a;
    if (!looks(problem, e->names)) return a;
    const QString s = input(problem);
    auto finish = [&](const Rows& m, const T& shown, bool flat) {
        a.ok = true;
        a.kind = "matrix";
        a.problem = shown;
        a.results.append({"", tree(m)});
        a.text = a.fill = plain(m, e->options);
        // with decimals, where that says more
        bool whole = true, can = true;
        Rows d = m;
        for (auto& r : d)
            for (auto& x : r) {
                whole = whole && (isInt(x) || x->k == K::Real);
                if (!symbols(x).isEmpty()) can = false;
                else {
                    const double v = realValue(x);
                    if (!std::isfinite(v)) can = false;
                    else if (!isInt(x)) x = real(std::round(v * 1e6) / 1e6);
                }
            }
        if (!whole && can) a.results.append({"About", tree(d)});
        Q_UNUSED(flat);
    };
    try {
        // A x = b
        static const QRegularExpression ax(R"(^(?:solve\s+)?(.+?)\s*\*?\s*([\p{Ll}])\s*=\s*(.+)$)", QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::CaseInsensitiveOption);
        if (const auto m = ax.match(s); m.hasMatch() && !e->names.known(m.captured(2)) && looks(m.captured(1), e->names) && m.captured(2)[0].isLower()) {
            try {
                Reader l(m.captured(1), e->names, e->options), r(m.captured(3), e->names, e->options);
                const Val x = l.all(), y = r.all();
                if (x.m && y.m) {
                    Steps st;
                    Reader w(QString(), e->names, e->options);
                    const Val v = w.solved(x.rows, y, &st);
                    finish(v.rows, cas::tree(Tree::Rel, "=", {cas::tree(Tree::Mul, {}, {x.t, cas::tree(Tree::Name, m.captured(2))}), y.t}), false);
                    a.text = m.captured(2) + " = " + a.text;
                    a.results[0].math = cas::tree(Tree::Rel, "=", {cas::tree(Tree::Name, m.captured(2)), a.results[0].math});
                    a.steps = st.list;
                    return a;
                }
            } catch (const Error& x) {
                if (x.text != "This can't be read") throw;
            }
        }
        // A = [...]
        QString name, right = s;
        const bool defining = defines(s, &name, &right);
        Reader r(right, e->names, e->options);
        const Val v = r.all();
        if (!r.sawMatrix && !r.works) return Answer();
        if (!v.m) {
            if (!r.sawMatrix && !looks(right, e->names)) return Answer();
            Engine plainly = *e;
            a = plainly.answer(cas::plain(v.s, e->options));
            a.problem = v.t;
            a.steps = r.steps;
            if (defining && a.ok && a.value) {
                e->names.values.insert(name, a.value);
                a.name = name;
            }
            return a;
        }
        finish(v.rows, v.t, v.flat);
        a.steps = r.steps;
        if (r.kind == "eigen") {
            QStringList l;
            for (auto& x : v.rows[0]) l << cas::plain(x, e->options);
            a.kind = "list";
            QVector<T> ts;
            for (auto& x : v.rows[0]) ts << fromEx(x);
            a.results = {{"Eigenvalues", cas::tree(Tree::List, {}, ts)}};
            a.text = a.fill = l.join(e->options.decimalComma ? "; " : ", ");
            a.results += r.extra;
        }
        if (defining) {
            e->names.values.remove(name);
            e->names.matrices.insert(name, v.rows);
            a.name = name;
            a.problem = cas::tree(Tree::Rel, "=", {cas::tree(Tree::Name, name), v.t});
            if (!r.works) a.kind = "definition";
        }
        return a;
    } catch (const Error& x) {
        if (x.text == "This can't be read" || x.text.contains("isn't known")) return Answer();
        a = Answer();
        a.kind = "matrix";
        a.error = x.text;
        return a;
    }
}
}  // namespace matrix
}  // namespace cas
