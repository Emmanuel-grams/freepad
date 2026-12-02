// Matrices: [1, 2; 3, 4] or [[1, 2], [3, 4]], added, multiplied, with powers, det, inv, rank, eigenvalues and the like.
#pragma once
#include "engine.h"

namespace cas {
namespace matrix {
using Rows = QVector<Exs>;
// whether a matrix may be in there; quick
bool looks(const QString& s, const Names& n);
// read as a problem with matrices; nothing when it isn't one
bool readable(const QString& s, const Names& n, const Options& o, bool* works = nullptr);  // works: there is something to work out
Answer answer(const QString& s, Engine* e);        // kind is empty when it isn't one
bool defines(const QString& line, QString* name, QString* right);
QString plain(const Rows& m, const Options& o);
T tree(const Rows& m);

Rows product(const Rows& a, const Rows& b);
Ex det(const Rows& a, Steps* steps = nullptr);
bool inverse(const Rows& a, Rows* out, Steps* steps = nullptr);
Rows reduced(Rows a, QVector<int>* pivots = nullptr);  // row echelon form with ones
Exs characteristic(const Rows& a);                     // its coefficients, the highest power first
}  // namespace matrix
}  // namespace cas
