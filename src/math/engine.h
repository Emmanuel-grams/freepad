// From a problem as somebody wrote it to its answer, and finding such problems in text.
#pragma once
#include "calculus.h"
#include "syntax.h"

namespace cas {
struct Curve {
    Ex f;         // of x
    QString label;
};

struct Answer {
    bool ok = false;
    QString error;
    QString kind;     // "value", "solve", "system", "inequality", "derivative", "integral", "limit", "simplify", "factor", "expand", "graph", "definition", "check", "convert", "list"
    T problem;        // as it was understood
    QString text;     // in one line: "x = 6", "√2 ≈ 1.4142135624"
    QString fill;     // what to write behind the equals sign
    struct Result {
        QString label;  // in English
        T math;
    };
    QVector<Result> results;
    QVector<Step> steps;
    QVector<Curve> curves;
    double from = 0, to = 0;  // of the picture, if they were given
    QString name;     // what it defines
    Ex value;         // if it is one
    bool exact = true;
};

class Engine {
public:
    Options options;
    Names names;

    Answer answer(const QString& problem);               // and remembers what it defines
    Answer system(const QStringList& equations, const QVector<QString>& unknowns = {});
    qint64 budget = 1'500'000;

private:
    Answer run(const QString& problem);
    Answer expression(const QString& s, bool command = false);
    Answer equation(const QString& s, const QString& unknown = {});
    Answer inequalities(const T& t, const Ex& e);
    Answer graph(const QString& s);
    Answer number(const Ex& r, const Reading& in, const T& problem);
    Answer definition(const QString& name, const QString& right);
    Reading read(const QString& s, int units) const;
    Ex ex(const T& t) const { return toEx(t, names, options); }
    QString show(const Ex& e) const { return plain(e, options); }
};

// where in a line there is something to work out
struct Found {
    bool found = false;
    int start = 0, length = 0;
    QString problem;
    bool asks = false;      // it ends with an equals sign: the answer belongs right behind it
    bool defines = false;   // it only gives something a name
    bool equation = false;  // one with several unknowns, which may belong to others
    QVector<QString> unknowns;
    QString currency;
    bool currencyFirst = false;
    bool total = false;     // "total =": of what stands above
    QString totalKind;      // "sum", "mean"
};
Found find(const QString& line, const Engine& e);
bool lastNumber(const QString& line, const Options& o, Rat* q);  // "Milk 3.50"

// a whole text, line by line
struct LineAnswer {
    int line;
    Found found;
    Answer answer;
    QString shown;   // what stands behind it
};
QVector<LineAnswer> answers(const QStringList& lines, const Options& o, bool everything, const std::function<bool()>& cancelled = {}, Names* after = nullptr);
QString withCurrency(const QString& number, const Found& f, const Options& o);
}  // namespace cas
