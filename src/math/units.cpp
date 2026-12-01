#include "units.h"

#include <QHash>
#include <algorithm>

#include "algebra.h"

namespace cas {
namespace {
struct Table {
    QHash<QString, Measure> by;
    QHash<QString, QString> names;  // other ways to write them

    void put(const char* name, const Rat& f, const Ex& base, int system, const char* also, const Rat& offset = Rat(0)) {
        const QString n = QString::fromUtf8(name);
        by.insert(n, {f, base, system, offset});
        names.insert(n, n);
        for (const QString& a : QString::fromUtf8(also).split(' ', Qt::SkipEmptyParts)) names.insert(a, n);
    }

    Table() {
        const Ex m = unit("m"), kg = unit("kg"), s = unit("s"), A = unit("A"), K_ = unit("K"), mol = unit("mol"), cd = unit("cd"), bit = unit("bit");
        auto p = [](const Ex& u, int n) { return pow(u, num(n)); };
        // length
        put("m", 1, m, 0, "meter meters metre metres");
        put("km", 1000, m, 0, "kilometer kilometers kilometre kilometres");
        put("cm", Rat(1, 100), m, 0, "centimeter centimeters centimetre centimetres");
        put("mm", Rat(1, 1000), m, 0, "millimeter millimeters millimetre millimetres");
        put("dm", Rat(1, 10), m, 0, "decimeter decimeters");
        put("µm", Rat(1, 1'000'000), m, 0, "um micrometer micrometers micron microns μm");
        put("nm", Rat(1, 1'000'000'000), m, 0, "nanometer nanometers");
        put("mi", Rat(1'609'344, 1000), m, 1, "mile miles");
        put("yd", Rat(9144, 10000), m, 1, "yard yards");
        put("ft", Rat(3048, 10000), m, 1, "foot feet");
        put("in", Rat(254, 10000), m, 1, "inch inches");
        put("nmi", 1852, m, 2, "nauticalmile");
        put("ly", Rat(Big::parse("9460730472580800")), m, 2, "lightyear lightyears");
        put("au", Rat(Big::parse("149597870700")), m, 2, "AU");
        // weight
        put("kg", 1, kg, 0, "kilogram kilograms kilo kilos");
        put("g", Rat(1, 1000), kg, 0, "gram grams");
        put("mg", Rat(1, 1'000'000), kg, 0, "milligram milligrams");
        put("µg", Rat(1, 1'000'000'000), kg, 0, "ug microgram micrograms μg");
        put("t", 1000, kg, 0, "ton tons tonne tonnes");
        put("lb", Rat(45359237, 100000000), kg, 1, "lbs pound pounds");
        put("oz", Rat(45359237, 1600000000), kg, 1, "ounce ounces");
        put("st", Rat(635029318, 100000000), kg, 1, "stone stones");
        // time
        put("s", 1, s, 2, "sec secs second seconds");
        put("ms", Rat(1, 1000), s, 2, "millisecond milliseconds");
        put("µs", Rat(1, 1'000'000), s, 2, "us microsecond microseconds μs");
        put("min", 60, s, 2, "mins minute minutes");
        put("h", 3600, s, 2, "hr hrs hour hours");
        put("day", 86400, s, 2, "days d");
        put("week", 604800, s, 2, "weeks wk");
        put("month", 2629800, s, 2, "months");
        put("year", 31557600, s, 2, "years yr yrs");
        // area and volume
        put("ha", 10000, p(m, 2), 0, "hectare hectares");
        put("acre", Rat(Big::parse("40468564224"), Big::parse("10000000")), p(m, 2), 1, "acres");
        put("sqft", Rat(Big(9290304), Big(100000000)), p(m, 2), 1, "");
        put("L", Rat(1, 1000), p(m, 3), 0, "l liter liters litre litres");
        put("mL", Rat(1, 1'000'000), p(m, 3), 0, "ml milliliter milliliters millilitre millilitres");
        put("cL", Rat(1, 100'000), p(m, 3), 0, "cl centiliter centiliters");
        put("dL", Rat(1, 10'000), p(m, 3), 0, "dl");
        put("gal", Rat(Big::parse("3785411784"), Big::parse("1000000000000")), p(m, 3), 1, "gallon gallons");
        put("qt", Rat(Big::parse("946352946"), Big::parse("1000000000000")), p(m, 3), 1, "quart quarts");
        put("pt", Rat(Big::parse("473176473"), Big::parse("1000000000000")), p(m, 3), 1, "pint pints");
        put("cup", Rat(Big::parse("2365882365"), Big::parse("10000000000000")), p(m, 3), 1, "cups");
        put("floz", Rat(Big::parse("295735295625"), Big::parse("10000000000000000")), p(m, 3), 1, "");
        put("tbsp", Rat(Big::parse("147867647812500"), Big::parse("10000000000000000000")), p(m, 3), 1, "tablespoon tablespoons");
        put("tsp", Rat(Big::parse("49289215937500"), Big::parse("10000000000000000000")), p(m, 3), 1, "teaspoon teaspoons");
        // speed
        put("km/h", Rat(5, 18), mul(m, p(s, -1)), 0, "kmh kph");
        put("mph", Rat(44704, 100000), mul(m, p(s, -1)), 1, "");
        put("kn", Rat(1852, 3600), mul(m, p(s, -1)), 2, "knot knots");
        // force, pressure, energy, power
        put("N", 1, mul({kg, m, p(s, -2)}), 0, "newton newtons");
        put("kN", 1000, mul({kg, m, p(s, -2)}), 0, "");
        put("lbf", Rat(Big::parse("44482216152605"), Big::parse("10000000000000")), mul({kg, m, p(s, -2)}), 1, "");
        put("Pa", 1, mul({kg, p(m, -1), p(s, -2)}), 0, "pascal pascals");
        put("kPa", 1000, mul({kg, p(m, -1), p(s, -2)}), 0, "");
        put("hPa", 100, mul({kg, p(m, -1), p(s, -2)}), 0, "mbar");
        put("MPa", 1'000'000, mul({kg, p(m, -1), p(s, -2)}), 0, "");
        put("bar", 100'000, mul({kg, p(m, -1), p(s, -2)}), 0, "");
        put("atm", 101'325, mul({kg, p(m, -1), p(s, -2)}), 2, "");
        put("psi", Rat(Big::parse("6894757293168"), Big::parse("1000000000")), mul({kg, p(m, -1), p(s, -2)}), 1, "");
        put("J", 1, mul({kg, p(m, 2), p(s, -2)}), 0, "joule joules");
        put("kJ", 1000, mul({kg, p(m, 2), p(s, -2)}), 0, "");
        put("MJ", 1'000'000, mul({kg, p(m, 2), p(s, -2)}), 0, "");
        put("cal", Rat(4184, 1000), mul({kg, p(m, 2), p(s, -2)}), 2, "calorie calories");
        put("kcal", 4184, mul({kg, p(m, 2), p(s, -2)}), 2, "");
        put("Wh", 3600, mul({kg, p(m, 2), p(s, -2)}), 0, "");
        put("kWh", 3'600'000, mul({kg, p(m, 2), p(s, -2)}), 0, "kwh");
        put("eV", Rat(Big::parse("1602176634"), Big(10).pow(28)), mul({kg, p(m, 2), p(s, -2)}), 2, "");
        put("W", 1, mul({kg, p(m, 2), p(s, -3)}), 0, "watt watts");
        put("kW", 1000, mul({kg, p(m, 2), p(s, -3)}), 0, "kw kilowatt kilowatts");
        put("MW", 1'000'000, mul({kg, p(m, 2), p(s, -3)}), 0, "megawatt megawatts");
        put("hp", Rat(Big::parse("7456998715822702"), Big::parse("10000000000000")), mul({kg, p(m, 2), p(s, -3)}), 1, "horsepower");
        // electricity
        put("A", 1, A, 0, "amp amps ampere amperes");
        put("mA", Rat(1, 1000), A, 0, "");
        put("V", 1, mul({kg, p(m, 2), p(s, -3), p(A, -1)}), 0, "volt volts");
        put("kV", 1000, mul({kg, p(m, 2), p(s, -3), p(A, -1)}), 0, "");
        put("mV", Rat(1, 1000), mul({kg, p(m, 2), p(s, -3), p(A, -1)}), 0, "");
        put("Ω", 1, mul({kg, p(m, 2), p(s, -3), p(A, -2)}), 0, "ohm ohms Ω");
        put("kΩ", 1000, mul({kg, p(m, 2), p(s, -3), p(A, -2)}), 0, "kohm");
        put("C", 1, mul(A, s), 0, "coulomb coulombs");
        put("F", 1, mul({p(A, 2), p(s, 4), p(kg, -1), p(m, -2)}), 0, "farad farads");
        put("Hz", 1, p(s, -1), 0, "hertz");
        put("kHz", 1000, p(s, -1), 0, "");
        put("MHz", 1'000'000, p(s, -1), 0, "");
        put("GHz", 1'000'000'000, p(s, -1), 0, "");
        put("mol", 1, mol, 0, "mole moles");
        put("cd", 1, cd, 0, "candela");
        // temperature
        put("K", 1, K_, 0, "kelvin");
        put("°C", 1, K_, 0, "celsius degC", Rat(27315, 100));
        put("°F", Rat(5, 9), K_, 1, "fahrenheit degF", Rat(45967, 180));
        // data
        put("bit", 1, bit, 2, "bits");
        put("B", 8, bit, 2, "byte bytes");
        put("kB", 8000, bit, 2, "KB kilobyte kilobytes");
        put("MB", 8'000'000, bit, 2, "megabyte megabytes");
        put("GB", qint64(8'000'000'000), bit, 2, "gigabyte gigabytes");
        put("TB", qint64(8'000'000'000'000), bit, 2, "terabyte terabytes");
        put("KiB", 8192, bit, 2, "");
        put("MiB", 8'388'608, bit, 2, "");
        put("GiB", qint64(8'589'934'592), bit, 2, "");
        put("TiB", qint64(8'796'093'022'208), bit, 2, "");
        put("kbit", 1000, bit, 2, "");
        put("Mbit", 1'000'000, bit, 2, "");
        put("Gbit", 1'000'000'000, bit, 2, "");
        put("Mbps", 1'000'000, mul(bit, p(s, -1)), 2, "");
    }
};
const Table& table() {
    static const Table t;
    return t;
}

// base measures of an amount and its number
bool takeApart(const Ex& e, Ex* number, Ex* dims) {
    Exs n, u;
    const Exs fs = e->k == K::Mul ? e->a : Exs{e};
    for (auto& f : fs) (hasUnits(f) ? u : n) << f;
    for (auto& f : u)
        if (!(f->k == K::Unit || (f->k == K::Pow && f->a[0]->k == K::Unit && f->a[1]->k == K::Num))) return false;
    *number = mul(n);
    *dims = mul(u);
    return true;
}
}  // namespace

bool isUnit(const QString& n) { return table().names.contains(n); }
QString unitName(const QString& n) { return table().names.value(n, n); }

const Measure& measure(const QString& n) {
    static const Measure none{Rat(1), num(1), 2, Rat(0)};
    auto it = table().by.constFind(n);
    return it == table().by.constEnd() ? none : *it;
}

bool hasUnits(const Ex& e) {
    return has(e, [](const Ex& x) { return x->k == K::Unit; });
}

bool temperature(const QString& n) { return n == "K" || n == "°C" || n == "°F"; }

Ex convertTemperature(const Ex& v, const QString& from, const QString& to) {
    const Measure &a = measure(from), &b = measure(to);
    const Ex kelvin = add(mul(v, num(a.factor)), num(a.offset));
    return expand(mul(sub(kelvin, num(b.offset)), num(b.factor.inv())));
}

Ex inBase(const Ex& e) {
    return expand(map(e, [](const Ex& x) {
        if (x->k != K::Unit) return x;
        const Measure& m = measure(x->name);
        return mul(num(m.factor), m.base);
    }));
}

Ex convert(const Ex& e, const Ex& to) {
    const Ex a = inBase(e), b = inBase(to);
    const Ex r = simplify(mul(a, pow(b, num(-1))));
    if (hasUnits(r)) throw Error{"These measures don't go together"};
    return r;
}

Ex tidyUnits(const Ex& in, const QVector<QString>& used) {
    const Ex e = expand(in);
    if (!hasUnits(e)) {
        // km / m is a number
        return e;
    }
    if (e->k == K::Rel || e->k == K::List) return e;
    auto isOne = [](const Ex& x) {
        Ex n, d;
        return x->k != K::Add && takeApart(x, &n, &d);
    };
    // each kind of measure only once: it can stay as it is
    QVector<QString> here;
    std::function<void(const Ex&)> look = [&](const Ex& x) {
        if (x->k == K::Unit && !here.contains(x->name)) here << x->name;
        for (auto& y : x->a) look(y);
    };
    look(e);
    auto basesOf = [](const QString& u) {
        QVector<QString> b;
        std::function<void(const Ex&)> go = [&](const Ex& x) {
            if (x->k == K::Unit) b << x->name;
            for (auto& y : x->a) go(y);
        };
        go(measure(u).base);
        return b;
    };
    bool apart = true;
    for (int i = 0; i < here.size(); ++i)
        for (int k = i + 1; k < here.size(); ++k)
            for (auto& b : basesOf(here[i])) apart = apart && !basesOf(here[k]).contains(b);
    const Ex base = inBase(e);
    if (apart && isOne(e)) {
        if (here.size() >= 3) {  // kg m/s² has a name
            for (const char* u : {"N", "J", "W", "Pa", "V"}) {
                const Ex q = simplify(mul(base, pow(inBase(unit(u)), num(-1))));
                if (!hasUnits(q)) return mul(q, unit(u));
            }
        }
        return e;
    }
    if (!isOne(base)) throw Error{"These measures don't go together"};
    if (!hasUnits(base)) return base;
    Ex n, d;
    takeApart(base, &n, &d);
    // one of those that were used
    for (auto& u : used) {
        const Ex q = simplify(mul(base, pow(inBase(unit(u)), num(-1))));
        if (!hasUnits(q)) return mul(q, unit(u));
    }
    // powers of one of them: m^2 from m and km
    for (auto& u : used)
        for (int k : {2, 3, -1, -2}) {
            const Ex q = simplify(mul(base, pow(inBase(unit(u)), num(-k))));
            if (!hasUnits(q)) return mul(q, pow(unit(u), num(k)));
        }
    // two of them
    for (auto& u : used)
        for (auto& w : used)
            for (int k : {-1, 1, -2}) {
                if (u == w) continue;
                bool overlap = false;  // 150 mph h says nothing
                for (auto& b : basesOf(u)) overlap = overlap || basesOf(w).contains(b);
                if (overlap) continue;
                const Ex q = simplify(mul({base, pow(inBase(unit(u)), num(-1)), pow(inBase(unit(w)), num(-k))}));
                if (!hasUnits(q)) return mul({q, unit(u), pow(unit(w), num(k))});
            }
    // one that has a name of its own, of the same system
    int imperial = 0;
    for (auto& u : used) imperial += measure(u).system == 1;
    static const QVector<QString> metric = {"km", "m", "kg", "h", "s", "L", "N", "J", "W", "Pa", "V", "Ω", "Hz", "A", "C", "km/h", "B"}, other = {"mi", "ft", "lb", "h", "s", "gal", "mph", "hp", "psi", "B"};
    QVector<QPair<double, Ex>> offers;
    for (auto& u : imperial ? other + metric : metric) {
        const Ex q = simplify(mul(base, pow(inBase(unit(u)), num(-1))));
        if (hasUnits(q)) continue;
        const double v = std::abs(value(q));
        offers.append({v >= 1 && v < 10000 ? 0 : 1 + std::fabs(std::log10(v + 1e-300)), mul(q, unit(u))});
    }
    if (!offers.isEmpty()) {
        std::stable_sort(offers.begin(), offers.end(), [](auto& a, auto& b) { return a.first < b.first; });
        return offers[0].second;
    }
    return base;
}
}  // namespace cas
