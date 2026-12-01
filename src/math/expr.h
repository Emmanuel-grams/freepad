// Expressions. They are put in order and simplified as they are made, so the same thing is always written the same way.
#pragma once
#include <QMap>
#include <QString>
#include <QVector>
#include <complex>
#include <functional>
#include <memory>

#include "big.h"

namespace cas {
enum class K : quint8 { Num, Real, Const, Sym, Unit, Add, Mul, Pow, Fn, Rel, List };
struct Node;
using Ex = std::shared_ptr<const Node>;
using Exs = QVector<Ex>;

struct Node {
    K k;
    Rat q;         // Num
    double d = 0;  // Real
    QString name;  // Const ("pi", "e", "i", "inf"), Sym, Unit, Fn, Rel ("=", "<", "<=", ">", ">=", "!=")
    Exs a;
};

Ex num(const Rat& q);
Ex real(double d);
Ex konst(const QString& name);
Ex sym(const QString& name);
Ex unit(const QString& name);
Ex add(Exs terms);
Ex mul(Exs factors);
Ex pow(const Ex& b, const Ex& e);
Ex fn(const QString& name, const Exs& args);
Ex rel(const QString& op, const Ex& l, const Ex& r);
Ex list(const Exs& items);

inline Ex add(const Ex& a, const Ex& b) { return add(Exs{a, b}); }
inline Ex mul(const Ex& a, const Ex& b) { return mul(Exs{a, b}); }
Ex neg(const Ex& a);
Ex sub(const Ex& a, const Ex& b);
Ex div(const Ex& a, const Ex& b);
Ex sqrt(const Ex& a);
Ex exp(const Ex& a);
Ex ln(const Ex& a);

bool isNum(const Ex& e);                 // an exact number
bool isNum(const Ex& e, qint64 v);
bool isInt(const Ex& e);
bool isConst(const Ex& e, const char* name);
bool isFn(const Ex& e, const char* name);
bool isSym(const Ex& e, const QString& name);
int compare(const Ex& a, const Ex& b);   // an order of all expressions; 0: the same
inline bool same(const Ex& a, const Ex& b) { return compare(a, b) == 0; }
struct Less {
    bool operator()(const Ex& a, const Ex& b) const { return compare(a, b) < 0; }
};

bool has(const Ex& e, const std::function<bool(const Ex&)>& f);
bool has(const Ex& e, const QString& symbol);
bool hasReal(const Ex& e);
QVector<QString> symbols(const Ex& e);   // in order
Ex map(const Ex& e, const std::function<Ex(const Ex&)>& f);  // made again from its changed parts
Ex subs(const Ex& e, const Ex& what, const Ex& with);
Ex subs(const Ex& e, const QMap<QString, Ex>& with);
int size(const Ex& e);

// a term: its number, and the rest
void split(const Ex& term, Ex* number, Ex* rest);
// above and below the line
void fraction(const Ex& e, Ex* top, Ex* bottom);

using Cx = std::complex<double>;
Cx value(const Ex& e, const QMap<QString, Cx>& at = {});  // not a number where there is none
double realValue(const Ex& e, const QMap<QString, Cx>& at = {});  // not a number if it isn't real
}  // namespace cas
