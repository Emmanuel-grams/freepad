// Reading what people write, and writing it so people can read it.
#pragma once
#include <QMap>
#include <QSet>
#include <QString>
#include <QVector>
#include <memory>

#include "expr.h"

namespace cas {
// Mathematics as it is written: 3/4 stays 3/4 here.
struct Tree;
using T = std::shared_ptr<const Tree>;
struct Tree {
    enum Kind {
        Number,      // s
        Name,        // s: a variable, "x_1" too
        Const,       // s: "pi", "e", "i", "inf"
        Unit,        // s
        Text,        // s: upright words
        Add,         // a...; negative ones are Neg
        Neg,         // a[0]
        Mul,         // a...; dot: with a sign between them
        Div,         // a[0] / a[1]
        Pow,         // a[0] ^ a[1]
        Root,        // a[0]; a[1] its index
        Fn,          // s(a...)
        Fact,        // a[0]!
        Percent,     // a[0] %
        Degree,      // a[0] degrees
        Abs,         // |a[0]|
        Paren,       // (a[0])
        Rel,         // a[0] s a[1]
        PlusMinus,   // a[0] +- a[1], or +- a[0]
        List,        // a..., with commas
        Matrix,      // a...: its rows, each a List
        Integral,    // of a[0], by a[1], from a[2] to a[3]
        Derivative,  // of a[0], by a[1]
        Sum,         // of a[0], a[1] from a[2] to a[3]
        Product,
        Lim,         // of a[0], a[1] to a[2]
        Call         // of the person's own function: s(a...)
    };
    Kind k;
    QString s;
    QVector<T> a;
    bool dot = false;
    int deep = 1;  // how many are inside each other
};
T tree(Tree::Kind k, const QString& s = {}, const QVector<T>& a = {}, bool dot = false);

struct Names {  // what the person has given a name
    QMap<QString, Ex> values;
    QMap<QString, QVector<Exs>> matrices;
    struct Function {
        QVector<QString> args;
        T body;
    };
    QMap<QString, Function> functions;
    bool known(const QString& n) const { return values.contains(n) || functions.contains(n) || matrices.contains(n); }
};

struct Options {
    bool degrees = false;       // sin 30 is a half
    bool decimalComma = false;
    int digits = 10;            // after the point
};

struct Reading {
    T tree;
    bool ok = false;
    QString error;
    bool decimals = false;   // there were decimal fractions
    bool units = false;
    int operators = 0;
    QSet<QString> names;     // variables in it
    bool guessed = false;    // letters were taken apart: xy as x times y
};
Reading parse(const QString& text, const Names& names, const Options& o, int unitsToo = 1);  // 0 none, 1 after numbers, 2 wherever one could stand
Ex toEx(const T& t, const Names& names, const Options& o);
T fromEx(const Ex& e);

QString plain(const T& t, const Options& o = {});   // "x² + 3x", to be read and typed
QString latex(const T& t);
QString plain(const Ex& e, const Options& o = {});
QString latex(const Ex& e);
QString decimal(double v, const Options& o);
QString decimal(const Rat& q, const Options& o, bool* exact);
bool isFunctionName(const QString& n);
QString fromLatex(const QString& s);   // so far as it goes
QString tidyInput(const QString& s);   // superscripts, signs, fractions as one character
}  // namespace cas
