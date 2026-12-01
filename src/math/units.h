// Measures: how much of what each of them is.
#pragma once
#include "expr.h"

namespace cas {
struct Measure {
    Rat factor;   // times the base measures
    Ex base;      // m, kg, s, A, K, mol, cd, bit (as units), and powers of them
    int system;   // 0 metric, 1 imperial, 2 neither
    Rat offset;   // of temperatures: base = value * factor + offset
};
bool isUnit(const QString& name);
QString unitName(const QString& typed);  // how it is usually written: "kilometers" -> "km"
const Measure& measure(const QString& name);
Ex inBase(const Ex& e);                  // every measure in base measures
bool hasUnits(const Ex& e);
// an amount as people would give it, in the measures it was given in
Ex tidyUnits(const Ex& e, const QVector<QString>& used);
Ex convert(const Ex& e, const Ex& to);   // the number of them; an Error if it isn't the same kind
bool temperature(const QString& name);
Ex convertTemperature(const Ex& value, const QString& from, const QString& to);
}  // namespace cas
