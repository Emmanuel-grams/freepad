// Equations, inequalities and systems of equations.
#pragma once
#include "calculus.h"

namespace cas {
struct Solution {
    Exs values;             // of the unknown
    bool everything = false;  // any value does
    bool numeric = false;   // found by trying, and perhaps not all
    Ex period = {};         // and those so far away, again and again
    QVector<QPair<Ex, int>> several;  // a root and how often it is one
};
Solution solve(const Ex& equation, const QString& x, Steps* steps = nullptr);

struct Interval {
    Ex from, to;  // nothing: without end
    bool withFrom = false, withTo = false;
};
struct Range {
    QVector<Interval> parts;
    bool everything = false;
    bool known = true;
};
Range inequality(const Ex& relation, const QString& x, Steps* steps = nullptr);

struct SystemSolution {
    QVector<QMap<QString, Ex>> ways;
    bool none = false, many = false, known = true;
};
SystemSolution solve(const Exs& equations, const QVector<QString>& unknowns, Steps* steps = nullptr);
}  // namespace cas
