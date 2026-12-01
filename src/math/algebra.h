// Multiplying out, factoring, putting over one line; polynomials in one unknown.
#pragma once
#include "expr.h"

namespace cas {
Ex expand(const Ex& e);
Ex together(const Ex& e);   // one fraction, shortened
Ex simplify(const Ex& e, bool logarithms = true);   // the shortest of several ways to write it
Ex withoutBars(const Ex& e);  // where they change nothing
Ex factor(const Ex& e);
Ex doubleAngles(const Ex& e);  // sin u cos u = sin 2u / 2

// polynomials with whole-fraction coefficients, lowest power first
using Poly = QVector<Rat>;
bool polynomial(const Ex& e, const QString& x, Exs* coefficients, int most = 60);  // coefficients may hold other unknowns; lowest first
bool polynomial(const Ex& e, const QString& x, Poly* p, int most = 200);
Ex fromPoly(const Poly& p, const Ex& x);
int degree(const Poly& p);
Poly trim(Poly p);
Poly times(const Poly& a, const Poly& b);
Poly plus(const Poly& a, const Poly& b);
Poly scaled(const Poly& a, const Rat& k);
void divide(const Poly& a, const Poly& b, Poly* q, Poly* r);
Poly common(Poly a, Poly b);  // the greatest common divisor, leading 1
Poly derived(const Poly& p);
Rat at(const Poly& p, const Rat& x);
struct PolyFactor {
    Poly p;
    int times;
};
// constant * factors; each of them can't be taken further apart, as far as this can tell
QVector<PolyFactor> factored(const Poly& p, Rat* constant);
QVector<double> realRoots(const Poly& p);         // sorted, each once
QVector<Cx> allRoots(const Poly& p);              // as numbers
bool zero(const Ex& e);                           // is surely nothing
}  // namespace cas
