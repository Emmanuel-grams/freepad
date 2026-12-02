// Derivatives, integrals, limits.
#pragma once
#include "expr.h"

namespace cas {
struct Tree;
struct Step {
    QString text;  // in English
    Ex math = {};  // may be nothing
    std::shared_ptr<const Tree> tree = {};  // what isn't an expression: a matrix
};
class Steps {
public:
    void say(const QString& text, const Ex& math = nullptr) {
        if (list.size() < 40 && !muted) list.append({text, math});
    }
    QVector<Step> list;
    bool muted = false;
};

Ex derivative(const Ex& e, const QString& x, Steps* steps = nullptr);
Ex integral(const Ex& e, const QString& x, Steps* steps = nullptr);  // nothing if none was found
struct Definite {
    Ex exact;        // or nothing
    double number = 0;
    bool diverges = false, known = false;
};
Definite integral(const Ex& e, const QString& x, const Ex& from, const Ex& to, Steps* steps = nullptr);
struct Limit {
    Ex value;         // or nothing
    bool number = false;  // found by coming closer
    bool none = false;    // there is none
    Ex left, right;       // when they differ
};
Limit limit(const Ex& e, const QString& x, const Ex& to, int side = 0, Steps* steps = nullptr);  // -1 from below, 1 from above
Ex taylor(const Ex& e, const QString& x, const Ex& at, int order);
double area(const std::function<double(double)>& f, double a, double b, bool* ok);  // also to infinity
}  // namespace cas
