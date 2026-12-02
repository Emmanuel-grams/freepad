#include "pdfobj.h"

#include <QCryptographicHash>
#include <QStringDecoder>
#include <QtEndian>
#include <QtZlib/zlib.h>
#include <cmath>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

namespace pdf {
Bytes::~Bytes() {
    data.clear();
    if (map_) f_.unmap(map_);
    f_.close();
    if (remove_) QFile::remove(path);
}
std::shared_ptr<Bytes> Bytes::of(const QByteArray& b) {
    auto r = std::make_shared<Bytes>();
    r->data = b;
    return r;
}
std::shared_ptr<Bytes> Bytes::file(const QString& path, bool removeAfter) {
    auto r = std::make_shared<Bytes>();
    r->path = path;
    r->f_.setFileName(path);
    if (!r->f_.open(QIODevice::ReadOnly)) return nullptr;
    r->remove_ = removeAfter;
    r->map_ = r->f_.size() ? r->f_.map(0, r->f_.size()) : nullptr;
    if (r->map_) r->data = QByteArray::fromRawData(reinterpret_cast<const char*>(r->map_), r->f_.size());
    else r->data = r->f_.readAll();
    return r;
}

// ---------------------------------------------------------------- objects
Obj Obj::boolean(bool b) {
    Obj o;
    o.t = Bool;
    o.i = b;
    return o;
}
Obj Obj::integer(qint64 v) {
    Obj o;
    o.t = Int;
    o.i = v;
    return o;
}
Obj Obj::real(double v) {
    Obj o;
    o.t = Real;
    o.d = std::isfinite(v) ? v : 0;
    return o;
}
Obj Obj::string(const QByteArray& v) {
    Obj o;
    o.t = String;
    o.s = v;
    return o;
}
Obj Obj::text(const QString& v) {
    bool plain = true;
    for (QChar c : v) plain = plain && c.unicode() < 127 && (c.unicode() >= 32 || c == '\n' || c == '\r' || c == '\t');
    if (plain) return string(v.toLatin1());
    QByteArray b("\xfe\xff");
    for (QChar c : v) {
        b += char(c.unicode() >> 8);
        b += char(c.unicode() & 255);
    }
    return string(b);
}
Obj Obj::name(const QByteArray& v) {
    Obj o;
    o.t = Name;
    o.s = v;
    return o;
}
Obj Obj::array(const Array& v) {
    Obj o;
    o.t = Arr;
    o.a = std::make_shared<Array>(v);
    return o;
}
Obj Obj::dict(const Dict& v) {
    Obj o;
    o.t = Dic;
    o.m = std::make_shared<Dict>(v);
    return o;
}
Obj Obj::stream(const Dict& d, const QByteArray& raw) {
    Obj o;
    o.t = Stream;
    o.m = std::make_shared<Dict>(d);
    o.s = raw;
    return o;
}
Obj Obj::ref(int num) {
    Obj o;
    o.t = Ref;
    o.i = num;
    return o;
}
Obj Obj::numbers(const QVector<double>& v) {
    Array a;
    for (double x : v) a << real(x);
    return array(a);
}

const Array& Obj::arr() const {
    static const Array none;
    return t == Arr && a ? *a : none;
}
const Dict& Obj::dic() const {
    static const Dict none;
    return hasDict() ? *m : none;
}
Obj Obj::get(const char* key) const { return hasDict() ? m->value(key) : Obj(); }

// changed in a copy of their own
void Obj::set(const QByteArray& key, const Obj& v) {
    if (t != Dic && t != Stream) t = Dic;
    m = m ? std::make_shared<Dict>(*m) : std::make_shared<Dict>();
    m->insert(key, v);
}
void Obj::remove(const QByteArray& key) {
    if (!m) return;
    m = std::make_shared<Dict>(*m);
    m->remove(key);
}
void Obj::append(const Obj& v) {
    if (t != Arr) t = Arr;
    a = a ? std::make_shared<Array>(*a) : std::make_shared<Array>();
    a->append(v);
}

QString textOf(const QByteArray& s) {
    if (s.startsWith("\xfe\xff")) {
        QString o;
        for (qsizetype k = 2; k + 1 < s.size(); k += 2) o += QChar(uchar(s[k]) << 8 | uchar(s[k + 1]));
        return o;
    }
    if (s.startsWith("\xff\xfe")) {
        QString o;
        for (qsizetype k = 2; k + 1 < s.size(); k += 2) o += QChar(uchar(s[k + 1]) << 8 | uchar(s[k]));
        return o;
    }
    if (s.startsWith("\xef\xbb\xbf")) return QString::fromUtf8(s.mid(3));
    // PDFDocEncoding: Latin-1 but for some
    static const ushort odd[] = {0x2022, 0x2020, 0x2021, 0x2026, 0x2014, 0x2013, 0x0192, 0x2044, 0x2039, 0x203a, 0x2212, 0x2030, 0x201e, 0x201c, 0x201d, 0x2018, 0x2019, 0x201a, 0x2122, 0xfb01, 0xfb02, 0x0141, 0x0152, 0x0160, 0x0178, 0x017d, 0x0131, 0x0142, 0x0153, 0x0161, 0x017e, 0xfffd, 0x20ac};
    QString o;
    o.reserve(s.size());
    for (char c : s) {
        const uchar u = uchar(c);
        o += u >= 0x80 && u <= 0xa0 ? QChar(odd[u - 0x80]) : QChar(u);
    }
    return o;
}
QString Obj::str() const { return t == String ? textOf(s) : t == Name ? QString::fromLatin1(s) : QString(); }

// ---------------------------------------------------------------- reading
namespace {
qint64 within(qint64 least, qint64 v, qint64 most) { return v < least ? least : v > most ? most : v; }
bool white(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0'; }
bool delim(char c) { return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' || c == '{' || c == '}' || c == '/' || c == '%'; }
int hexOf(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
}  // namespace

void Lexer::space() {
    while (p_ < end_) {
        if (white(b_[p_])) ++p_;
        else if (b_[p_] == '%') {
            while (p_ < end_ && b_[p_] != '\n' && b_[p_] != '\r') ++p_;
        } else {
            return;
        }
    }
}
bool Lexer::atEnd() {
    space();
    return p_ >= end_;
}

bool Lexer::next(Obj* o, QByteArray* word, bool refs, int depth) {
    space();
    word->clear();
    if (p_ >= end_ || depth > 120) return false;
    const char c = b_[p_];
    if (c == '/') {
        ++p_;
        QByteArray n;
        while (p_ < end_ && !white(b_[p_]) && !delim(b_[p_])) {
            if (b_[p_] == '#' && p_ + 2 < end_ && hexOf(b_[p_ + 1]) >= 0 && hexOf(b_[p_ + 2]) >= 0) {
                n += char(hexOf(b_[p_ + 1]) << 4 | hexOf(b_[p_ + 2]));
                p_ += 3;
            } else {
                n += b_[p_++];
            }
        }
        *o = Obj::name(n);
        return true;
    }
    if (c == '(') {
        ++p_;
        QByteArray s;
        int in = 1;
        while (p_ < end_) {
            char x = b_[p_++];
            if (x == '\\' && p_ < end_) {
                x = b_[p_++];
                switch (x) {
                case 'n': s += '\n'; break;
                case 'r': s += '\r'; break;
                case 't': s += '\t'; break;
                case 'b': s += '\b'; break;
                case 'f': s += '\f'; break;
                case '\r':
                    if (p_ < end_ && b_[p_] == '\n') ++p_;
                    break;
                case '\n': break;
                default:
                    if (x >= '0' && x <= '7') {
                        int v = x - '0';
                        for (int k = 0; k < 2 && p_ < end_ && b_[p_] >= '0' && b_[p_] <= '7'; ++k) v = v * 8 + (b_[p_++] - '0');
                        s += char(v & 255);
                    } else {
                        s += x;
                    }
                }
                continue;
            }
            if (x == '(') ++in;
            if (x == ')' && --in == 0) break;
            if (x == '\r') {  // line ends are all the same
                if (p_ < end_ && b_[p_] == '\n') ++p_;
                x = '\n';
            }
            s += x;
        }
        *o = Obj::string(s);
        return true;
    }
    if (c == '<' && p_ + 1 < end_ && b_[p_ + 1] == '<') {
        p_ += 2;
        Dict d;
        for (;;) {
            space();
            if (p_ >= end_) break;
            if (b_[p_] == '>') {
                p_ += p_ + 1 < end_ && b_[p_ + 1] == '>' ? 2 : 1;
                break;
            }
            Obj k, v;
            QByteArray w;
            const qint64 was = p_;
            if (!next(&k, &w, false, depth + 1)) break;
            if (!w.isEmpty() && (w == "endobj" || w == "stream" || w == "endstream")) {
                p_ = was;
                break;
            }
            if (k.t != Obj::Name) continue;
            space();
            if (p_ < end_ && b_[p_] == '>') {
                d.insert(k.s, Obj());
                continue;
            }
            const qint64 at = p_;
            if (!next(&v, &w, refs, depth + 1)) break;
            if (!w.isEmpty()) {
                if (w == "endobj" || w == "endstream") {
                    p_ = at;
                    break;
                }
                v = Obj();
            }
            d.insert(k.s, v);
        }
        *o = Obj::dict(d);
        return true;
    }
    if (c == '<') {
        ++p_;
        QByteArray s;
        int hi = -1;
        while (p_ < end_ && b_[p_] != '>') {
            const int h = hexOf(b_[p_++]);
            if (h < 0) continue;
            if (hi < 0) hi = h;
            else {
                s += char(hi << 4 | h);
                hi = -1;
            }
        }
        if (hi >= 0) s += char(hi << 4);
        if (p_ < end_) ++p_;
        *o = Obj::string(s);
        return true;
    }
    if (c == '[') {
        ++p_;
        Array a;
        for (;;) {
            space();
            if (p_ >= end_) break;
            if (b_[p_] == ']') {
                ++p_;
                break;
            }
            Obj v;
            QByteArray w;
            const qint64 at = p_;
            if (!next(&v, &w, refs, depth + 1)) break;
            if (w == "endobj" || w == "endstream" || w == "stream") {
                p_ = at;
                break;
            }
            if (w.isEmpty() || w == "null") a << v;
            if (a.size() > 3'000'000) break;
        }
        *o = Obj::array(a);
        return true;
    }
    if (c == ']' || c == '>' || c == '{' || c == '}' || c == ')') {
        ++p_;
        *word = QByteArray(1, c);
        return true;
    }
    // a number or a word
    const qint64 from = p_;
    while (p_ < end_ && !white(b_[p_]) && !delim(b_[p_])) ++p_;
    if (p_ == from) {
        ++p_;
        return true;
    }
    const QByteArray w = b_.mid(from, p_ - from);
    const char f = w[0];
    if ((f >= '0' && f <= '9') || f == '+' || f == '-' || f == '.') {
        bool ok = true, dot = false;
        int at = 0, digits = 0;
        bool minus = false;
        while (at < w.size() && (w[at] == '+' || w[at] == '-')) minus = minus || w[at++] == '-';
        double v = 0, place = 1;
        qint64 n = 0;
        for (; at < w.size(); ++at) {
            if (w[at] >= '0' && w[at] <= '9') {
                ++digits;
                if (dot) {
                    place /= 10;
                    v += (w[at] - '0') * place;
                } else {
                    v = v * 10 + (w[at] - '0');
                    if (n < (qint64(1) << 52)) n = n * 10 + (w[at] - '0');
                }
            } else if (w[at] == '.' && !dot) {
                dot = true;
            } else if (w[at] == '-') {
                break;  // "12-34" is written by some
            } else {
                ok = false;
                break;
            }
        }
        if (ok && (digits || dot)) {
            *o = dot ? Obj::real(minus ? -v : v) : Obj::integer(minus ? -n : n);
            if (refs && !dot && !minus && n >= 0) {  // "12 0 R"
                const qint64 was = p_;
                qint64 q = p_;
                while (q < end_ && white(b_[q])) ++q;
                const qint64 g = q;
                while (q < end_ && b_[q] >= '0' && b_[q] <= '9') ++q;
                if (q > g && q - g < 7) {
                    qint64 k = q;
                    while (k < end_ && white(b_[k])) ++k;
                    if (k > q && k < end_ && b_[k] == 'R' && (k + 1 >= end_ || white(b_[k + 1]) || delim(b_[k + 1]))) {
                        p_ = k + 1;
                        *o = n > 0 && n < 20'000'000 ? Obj::ref(int(n)) : Obj();
                        return true;
                    }
                }
                p_ = was;
            }
            return true;
        }
    }
    if (w == "true" || w == "false") {
        *o = Obj::boolean(w == "true");
        return true;
    }
    if (w == "null") {
        *o = Obj();
        return true;
    }
    *word = w;
    return true;
}

void Lexer::skipInline() {
    // a picture in the page itself: up to EI between spaces
    if (p_ < end_) ++p_;
    while (p_ + 1 < end_) {
        if (b_[p_] == 'E' && b_[p_ + 1] == 'I' && (p_ == 0 || white(b_[p_ - 1])) && (p_ + 2 >= end_ || white(b_[p_ + 2]) || delim(b_[p_ + 2]))) {
            p_ += 2;
            return;
        }
        ++p_;
    }
    p_ = end_;
}

// ---------------------------------------------------------------- filters
QByteArray deflated(const QByteArray& in) { return qCompress(in, 9).mid(4); }

// as far as it can be read: the end may be damaged
QByteArray unpacked(const QByteArray& in, qint64 most) {
    QByteArray out;
    z_stream z{};
    if (in.isEmpty() || inflateInit(&z) != Z_OK) return out;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.constData()));
    z.avail_in = uInt(qMin<qint64>(in.size(), 0x7fffffff));
    qsizetype have = 0;
    bool raw = false;
    out.resize(qBound(qsizetype(1024), in.size() * 4, qsizetype(qMin<qint64>(most, 64'000'000)) + 1024));
    for (;;) {
        z.next_out = reinterpret_cast<Bytef*>(out.data() + have);
        z.avail_out = uInt(out.size() - have);
        const int r = inflate(&z, Z_NO_FLUSH);
        have = out.size() - qsizetype(z.avail_out);
        if (r == Z_DATA_ERROR && have == 0 && !raw && in.size() > 2) {
            // without the two bytes it should begin with, or with wrong ones
            raw = true;
            inflateEnd(&z);
            z = {};
            if (inflateInit2(&z, -15) != Z_OK) return {};
            z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.constData() + 2));
            z.avail_in = uInt(in.size() - 2);
            continue;
        }
        if (r != Z_OK || (z.avail_out > 0 && z.avail_in == 0)) break;
        if (have > most) {
            inflateEnd(&z);
            return {};
        }
        if (z.avail_out == 0) out.resize(out.size() * 2);
    }
    inflateEnd(&z);
    out.resize(have);
    return have > most ? QByteArray() : out;
}

namespace {
QByteArray predicted(const QByteArray& in, const Dict& parms) {
    const int p = int(parms.value("Predictor").toInt(1));
    if (p < 2) return in;
    const qint64 colors = within(1, parms.value("Colors").toInt(1), 64), bits = within(1, parms.value("BitsPerComponent").toInt(8), 16), cols = within(1, parms.value("Columns").toInt(1), 1'000'000);
    const int bpp = int(qMax<qint64>(1, (colors * bits + 7) / 8));
    const qint64 row = (colors * bits * cols + 7) / 8;
    if (row > 32'000'000) return in;
    QByteArray out;
    if (p == 2) {  // TIFF
        if (bits != 8) return in;
        out = in;
        for (qint64 r = 0; r + row <= out.size(); r += row)
            for (qint64 x = bpp; x < row; ++x) out[r + x] = char(uchar(out[r + x]) + uchar(out[r + x - bpp]));
        return out;
    }
    out.reserve(in.size());
    QByteArray prev(row, '\0'), cur(row, '\0');
    for (qint64 at = 0; at < in.size(); at += row + 1) {
        const int kind = uchar(in[at]);
        const qint64 n = qMin(row, qint64(in.size()) - at - 1);
        if (n <= 0) break;
        for (qint64 x = 0; x < n; ++x) {
            const int raw = uchar(in[at + 1 + x]), left = x >= bpp ? uchar(cur[x - bpp]) : 0, up = uchar(prev[x]), ul = x >= bpp ? uchar(prev[x - bpp]) : 0;
            int v = raw;
            switch (kind) {
            case 1: v += left; break;
            case 2: v += up; break;
            case 3: v += (left + up) / 2; break;
            case 4: {
                const int q = left + up - ul, a = qAbs(q - left), b = qAbs(q - up), c = qAbs(q - ul);
                v += a <= b && a <= c ? left : b <= c ? up : ul;
                break;
            }
            default: break;
            }
            cur[x] = char(v);
        }
        out += cur.left(n);
        prev = cur;
    }
    return out;
}

QByteArray lzw(const QByteArray& in, bool early, qint64 most) {
    QByteArray out;
    QVector<QPair<int, char>> table(4097);  // what came before, and the last byte
    QVector<int> len(4097, 0);
    int next = 258, width = 9, last = -1;
    quint32 acc = 0;
    int have = 0;
    QByteArray word;
    auto spell = [&](int code) {
        word.clear();
        int guard = 0;
        while (code >= 258 && guard++ < 4200) {
            word.prepend(table[code].second);
            code = table[code].first;
        }
        if (code >= 0 && code < 256) word.prepend(char(code));
    };
    for (char c : in) {
        acc = (acc << 8) | uchar(c);
        have += 8;
        while (have >= width) {
            const int code = int((acc >> (have - width)) & ((1u << width) - 1));
            have -= width;
            if (code == 256) {
                next = 258;
                width = 9;
                last = -1;
                continue;
            }
            if (code == 257) return out;
            if (last < 0) {
                if (code > 255) return out;
                out += char(code);
                last = code;
                continue;
            }
            if (code < next) {
                spell(code);
                if (word.isEmpty()) return out;
                if (next < 4096) table[next++] = {last, word[0]};
            } else {
                spell(last);
                if (word.isEmpty()) return out;
                word += word[0];
                if (next < 4096) table[next++] = {last, word[0]};
            }
            out += word;
            if (out.size() > most) return {};
            last = code;
            const int n = next + (early ? 1 : 0);
            width = n >= 2048 ? 12 : n >= 1024 ? 11 : n >= 512 ? 10 : 9;
        }
    }
    return out;
}

QByteArray ascii85(const QByteArray& in) {
    QByteArray out;
    quint32 v = 0;
    int n = 0;
    for (char c : in) {
        if (white(c)) continue;
        if (c == '~') break;
        if (c == 'z' && n == 0) {
            out += QByteArray(4, '\0');
            continue;
        }
        if (c < '!' || c > 'u') continue;
        v = v * 85 + quint32(c - '!');
        if (++n == 5) {
            for (int k = 3; k >= 0; --k) out += char(v >> (8 * k));
            v = 0;
            n = 0;
        }
    }
    if (n > 1) {
        for (int k = n; k < 5; ++k) v = v * 85 + 84;
        for (int k = 0; k < n - 1; ++k) out += char(v >> (24 - 8 * k));
    }
    return out;
}

QByteArray asciiHex(const QByteArray& in) {
    QByteArray out;
    int hi = -1;
    for (char c : in) {
        if (c == '>') break;
        const int h = hexOf(c);
        if (h < 0) continue;
        if (hi < 0) hi = h;
        else {
            out += char(hi << 4 | h);
            hi = -1;
        }
    }
    if (hi >= 0) out += char(hi << 4);
    return out;
}

QByteArray runLength(const QByteArray& in, qint64 most) {
    QByteArray out;
    for (qsizetype i = 0; i < in.size();) {
        const int n = uchar(in[i++]);
        if (n == 128) break;
        if (n < 128) {
            out += in.mid(i, n + 1);
            i += n + 1;
        } else if (i < in.size()) {
            out += QByteArray(257 - n, in[i++]);
        }
        if (out.size() > most) return {};
    }
    return out;
}

// ---------------------------------------------------------------- passwords
QByteArray rc4(const QByteArray& key, const QByteArray& in) {
    if (key.isEmpty()) return in;
    uchar s[256];
    for (int i = 0; i < 256; ++i) s[i] = uchar(i);
    for (int i = 0, j = 0; i < 256; ++i) {
        j = (j + s[i] + uchar(key[i % key.size()])) & 255;
        std::swap(s[i], s[j]);
    }
    QByteArray out(in.size(), Qt::Uninitialized);
    int a = 0, b = 0;
    for (qsizetype k = 0; k < in.size(); ++k) {
        a = (a + 1) & 255;
        b = (b + s[a]) & 255;
        std::swap(s[a], s[b]);
        out[k] = char(uchar(in[k]) ^ s[(s[a] + s[b]) & 255]);
    }
    return out;
}

QByteArray aes(const QByteArray& key, const QByteArray& iv, const QByteArray& in, bool encrypt, bool padded) {
    if (in.isEmpty() || in.size() % 16 || iv.size() != 16) return {};
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE h = nullptr;
    QByteArray out;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) return {};
    if (BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_CBC)), sizeof(BCRYPT_CHAIN_MODE_CBC), 0) >= 0 &&
        BCryptGenerateSymmetricKey(alg, &h, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(key.constData())), ULONG(key.size()), 0) >= 0) {
        QByteArray v = iv;
        out.resize(in.size());
        ULONG n = 0;
        auto f = encrypt ? BCryptEncrypt : BCryptDecrypt;
        if (f(h, reinterpret_cast<PUCHAR>(const_cast<char*>(in.constData())), ULONG(in.size()), nullptr, reinterpret_cast<PUCHAR>(v.data()), 16, reinterpret_cast<PUCHAR>(out.data()), ULONG(out.size()), &n, 0) < 0) out.clear();
        else out.resize(qsizetype(n));
        BCryptDestroyKey(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    if (padded && !out.isEmpty()) {
        const int p = uchar(out.back());
        if (p >= 1 && p <= 16 && p <= out.size()) out.chop(p);
    }
    return out;
}

QByteArray sealed(const QByteArray& key, const QByteArray& in) {
    QByteArray iv(16, Qt::Uninitialized);
    BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(iv.data()), 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    const int pad = 16 - int(in.size() % 16);
    return iv + aes(key, iv, in + QByteArray(pad, char(pad)), true, false);
}

QByteArray md5(const QByteArray& b) { return QCryptographicHash::hash(b, QCryptographicHash::Md5); }
const QByteArray PAD = QByteArray::fromHex("28BF4E5E4E758A4164004E56FFFA01082E2E00B6D0683E802F0CA9FE6453697A");

// the hash of revision 6
QByteArray hash6(const QByteArray& password, const QByteArray& salt, const QByteArray& u, int r) {
    QByteArray k = QCryptographicHash::hash(password + salt + u, QCryptographicHash::Sha256);
    if (r < 6) return k;
    for (int round = 0; round < 2000; ++round) {
        QByteArray one = password + k + u, k1;
        for (int i = 0; i < 64; ++i) k1 += one;
        const QByteArray e = aes(k.left(16), k.mid(16, 16), k1, true, false);
        if (e.size() < 16) return {};
        int sum = 0;
        for (int i = 0; i < 16; ++i) sum += uchar(e[i]);
        k = QCryptographicHash::hash(e, sum % 3 == 0 ? QCryptographicHash::Sha256 : sum % 3 == 1 ? QCryptographicHash::Sha384 : QCryptographicHash::Sha512);
        if (round >= 63 && uchar(e.back()) <= round - 31) break;
    }
    return k.left(32);
}
}  // namespace

bool File::unlock(const QString& password) {
    const Obj e = resolve(trailer_.value("Encrypt"));
    if (!e.hasDict()) return true;
    encrypted_ = true;
    if (!get(e, "Filter").isName("Standard")) {
        error_ = Unknown;
        return false;
    }
    v_ = int(get(e, "V").toInt());
    r_ = int(get(e, "R").toInt());
    perms_ = int(get(e, "P").toInt());
    const QByteArray O = get(e, "O").s, U = get(e, "U").s;
    int bytes = v_ == 1 ? 5 : int(within(5, get(e, "Length").toInt(40) / 8, 32));
    encryptMeta_ = !(get(e, "EncryptMetadata").t == Obj::Bool && !get(e, "EncryptMetadata").i);
    if (v_ >= 4) {
        auto method = [&](const char* which, bool* useAes, bool* ident) {
            const Obj n = get(e, which);
            if (n.t != Obj::Name || n.s == "Identity") {
                *ident = true;
                return;
            }
            const Obj cf = resolve(get(e, "CF").get(n.s.constData()));
            const Obj m = get(cf, "CFM");
            if (m.isName("None")) *ident = true;
            *useAes = m.isName("AESV2") || m.isName("AESV3");
            if (v_ == 4) bytes = 16;
        };
        method("StmF", &aes_, &identity_);
        method("StrF", &aesStrings_, &identityStrings_);
    }
    if (v_ < 1 || v_ > 5 || v_ == 3 || O.size() < 32 || U.size() < 32) {
        error_ = Unknown;
        return false;
    }
    if (v_ == 5) {
        const QByteArray pw = password.toUtf8().left(127), OE = get(e, "OE").s, UE = get(e, "UE").s;
        if (O.size() < 48 || U.size() < 48) return error_ = Unknown, false;
        if (hash6(pw, O.mid(32, 8), U.left(48), r_) == O.left(32)) {
            owner_ = true;
            key_ = aes(hash6(pw, O.mid(40, 8), U.left(48), r_), QByteArray(16, '\0'), OE.left(32), false, false);
        } else if (hash6(pw, U.mid(32, 8), {}, r_) == U.left(32)) {
            key_ = aes(hash6(pw, U.mid(40, 8), {}, r_), QByteArray(16, '\0'), UE.left(32), false, false);
        }
        if (key_.size() != 32) return error_ = NeedsPassword, false;
        return true;
    }
    QByteArray id0;
    if (const Obj id = resolve(trailer_.value("ID")); id.arr().size()) id0 = resolve(id.arr()[0]).s;
    auto keyFor = [&](const QByteArray& pw) {
        QByteArray b = (pw + PAD).left(32) + O.left(32);
        const quint32 p = quint32(perms_);
        for (int k = 0; k < 4; ++k) b += char(p >> (8 * k));
        b += id0;
        if (r_ >= 4 && !encryptMeta_) b += QByteArray(4, '\xff');
        QByteArray k = md5(b);
        if (r_ >= 3)
            for (int i = 0; i < 50; ++i) k = md5(k.left(bytes));
        return k.left(bytes);
    };
    auto fits = [&](const QByteArray& key) {
        if (r_ == 2) return rc4(key, PAD) == U.left(32);
        QByteArray x = rc4(key, md5(PAD + id0));
        for (int i = 1; i <= 19; ++i) {
            QByteArray k = key;
            for (char& c : k) c = char(c ^ i);
            x = rc4(k, x);
        }
        return x.left(16) == U.left(16);
    };
    const QByteArray pw = password.toLatin1();
    // the owner's?
    {
        QByteArray k = md5((pw + PAD).left(32));
        if (r_ >= 3)
            for (int i = 0; i < 50; ++i) k = md5(k.left(bytes));
        k = k.left(bytes);
        QByteArray u = O.left(32);
        if (r_ == 2) u = rc4(k, u);
        else
            for (int i = 19; i >= 0; --i) {
                QByteArray x = k;
                for (char& c : x) c = char(c ^ i);
                u = rc4(x, u);
            }
        const QByteArray key = keyFor(u);
        if (!pw.isEmpty() && fits(key)) {
            key_ = key;
            owner_ = true;
            return true;
        }
    }
    const QByteArray key = keyFor(pw);
    if (!fits(key)) return error_ = NeedsPassword, false;
    key_ = key;
    return true;
}

QByteArray File::decryptBytes(const QByteArray& in, int num, int gen, bool stream) const {
    if (stream ? identity_ : identityStrings_) return in;
    const bool useAes = stream ? aes_ : aesStrings_;
    QByteArray k = key_;
    if (v_ < 5) {
        k += char(num & 255);
        k += char((num >> 8) & 255);
        k += char((num >> 16) & 255);
        k += char(gen & 255);
        k += char((gen >> 8) & 255);
        if (useAes) k += "sAlT";
        k = md5(k).left(qMin<qsizetype>(16, key_.size() + 5));
    }
    if (!useAes) return rc4(k, in);
    if (in.size() < 32) return {};
    return aes(k, in.left(16), in.mid(16, (in.size() - 16) / 16 * 16), false, true);
}

void File::decrypt(Obj* o, int num, int gen, int depth) const {
    if (depth > 120) return;
    if (o->t == Obj::String) o->s = decryptBytes(o->s, num, gen, false);
    else if (o->t == Obj::Arr) {
        for (auto& x : *o->a) decrypt(&x, num, gen, depth + 1);
    } else if (o->hasDict()) {
        for (auto it = o->m->begin(); it != o->m->end(); ++it) decrypt(&it.value(), num, gen, depth + 1);
        if (o->t == Obj::Stream) {
            const Obj type = o->get("Type");
            if (type.isName("XRef") || (type.isName("Metadata") && !encryptMeta_)) return;
            // a filter of its own may say that it isn't encrypted
            const Obj f = o->get("Filter");
            if (f.isName("Crypt") || (f.t == Obj::Arr && f.arr().size() && f.arr()[0].isName("Crypt"))) return;
            o->s = decryptBytes(o->s, num, gen, true);
        }
    }
}

QByteArray File::encryptBytes(const QByteArray& in, int num, bool stream) const {
    if (!encrypted_ || (stream ? identity_ : identityStrings_)) return in;
    const bool useAes = stream ? aes_ : aesStrings_;
    QByteArray k = key_;
    if (v_ < 5) {
        k += char(num & 255);
        k += char((num >> 8) & 255);
        k += char((num >> 16) & 255);
        k += QByteArray(2, '\0');
        if (useAes) k += "sAlT";
        k = md5(k).left(qMin<qsizetype>(16, key_.size() + 5));
    }
    if (!useAes) return rc4(k, in);
    return sealed(k, in);
}

void File::encrypt(Obj* o, int num, int depth) const {
    if (!encrypted_ || depth > 120) return;
    if (o->t == Obj::String) o->s = encryptBytes(o->s, num, false);
    else if (o->t == Obj::Arr) {
        auto a = std::make_shared<Array>(o->arr());
        for (auto& x : *a) encrypt(&x, num, depth + 1);
        o->a = a;
    } else if (o->hasDict()) {
        auto m = std::make_shared<Dict>(o->dic());
        for (auto it = m->begin(); it != m->end(); ++it) encrypt(&it.value(), num, depth + 1);
        o->m = m;
        if (o->t == Obj::Stream) {
            const Obj type = o->get("Type");
            if (type.isName("XRef") || (type.isName("Metadata") && !encryptMeta_)) return;
            const Obj f = o->get("Filter");
            if (f.isName("Crypt") || (f.t == Obj::Arr && f.arr().size() && f.arr()[0].isName("Crypt"))) return;
            o->s = encryptBytes(o->s, num, true);
        }
    }
}

Lock Lock::make(const QString& user, const QString& owner, int permissions) {
    auto some = [](int n) {
        QByteArray b(n, Qt::Uninitialized);
        BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(b.data()), ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        return b;
    };
    Lock l;
    l.key = some(32);
    const QByteArray none(16, '\0'), u = user.toUtf8().left(127), o = (owner.isEmpty() ? user : owner).toUtf8().left(127);
    const QByteArray us = some(16), os = some(16);
    const QByteArray U = hash6(u, us.left(8), {}, 6) + us;
    const QByteArray UE = aes(hash6(u, us.mid(8), {}, 6), none, l.key, true, false);
    const QByteArray O = hash6(o, os.left(8), U, 6) + os;
    const QByteArray OE = aes(hash6(o, os.mid(8), U, 6), none, l.key, true, false);
    QByteArray p;
    for (int k = 0; k < 4; ++k) p += char(quint32(permissions) >> (8 * k));
    p += QByteArray(4, '\xff') + "Tadb" + some(4);
    l.dict = Obj::dict({{"Filter", Obj::name("Standard")}, {"V", Obj::integer(5)}, {"R", Obj::integer(6)}, {"Length", Obj::integer(256)}, {"P", Obj::integer(permissions)},
                        {"U", Obj::string(U)}, {"UE", Obj::string(UE)}, {"O", Obj::string(O)}, {"OE", Obj::string(OE)}, {"Perms", Obj::string(aes(l.key, none, p, true, false))},
                        {"StmF", Obj::name("StdCF")}, {"StrF", Obj::name("StdCF")},
                        {"CF", Obj::dict({{"StdCF", Obj::dict({{"AuthEvent", Obj::name("DocOpen")}, {"CFM", Obj::name("AESV3")}, {"Length", Obj::integer(32)}})}})}});
    return l;
}
Lock Lock::older(const QByteArray& password, const QByteArray& id) {
    Lock l;
    l.v = 4;
    const QByteArray padded = (password + PAD).left(32);
    QByteArray k = md5(padded);
    for (int i = 0; i < 50; ++i) k = md5(k);
    QByteArray O = padded;
    for (int i = 0; i <= 19; ++i) {
        QByteArray x = k;
        for (char& c : x) c = char(c ^ i);
        O = rc4(x, O);
    }
    k = md5(padded + O + QByteArray("\xfc\xff\xff\xff", 4) + id);
    for (int i = 0; i < 50; ++i) k = md5(k);
    l.key = k;
    QByteArray U = md5(PAD + id);
    for (int i = 0; i <= 19; ++i) {
        QByteArray x = k;
        for (char& c : x) c = char(c ^ i);
        U = rc4(x, U);
    }
    U += QByteArray(16, '\0');
    l.dict = Obj::dict({{"Filter", Obj::name("Standard")}, {"V", Obj::integer(4)}, {"R", Obj::integer(4)}, {"Length", Obj::integer(128)}, {"P", Obj::integer(-4)}, {"U", Obj::string(U)}, {"O", Obj::string(O)},
                        {"StmF", Obj::name("StdCF")}, {"StrF", Obj::name("StdCF")},
                        {"CF", Obj::dict({{"StdCF", Obj::dict({{"AuthEvent", Obj::name("DocOpen")}, {"CFM", Obj::name("AESV2")}, {"Length", Obj::integer(16)}})}})}});
    return l;
}
QByteArray Lock::seal(const QByteArray& in, int num) const {
    if (v == 5) return sealed(key, in);
    QByteArray k = key;
    for (int i = 0; i < 3; ++i) k += char(num >> (8 * i));
    return sealed(md5(k + QByteArray(2, '\0') + "sAlT"), in);
}

// ---------------------------------------------------------------- the file
Obj File::readAt(qint64 at, int num, int* gen) const {
    if (at < 0 || at >= data_.size()) return {};
    Lexer l(data_, at);
    Obj n, g, o;
    QByteArray w;
    if (!l.next(&n, &w, false) || n.t != Obj::Int || (num > 0 && n.i != num)) return {};
    if (!l.next(&g, &w, false) || g.t != Obj::Int) return {};
    if (!l.next(&o, &w, false) || w != "obj") return {};
    if (gen) *gen = int(g.i);
    if (!l.next(&o, &w, true) || !w.isEmpty()) return {};
    if (o.t != Obj::Dic) return o;
    const qint64 after = l.pos();
    Obj x;
    if (!l.next(&x, &w, false) || w != "stream") {
        l.seek(after);
        return o;
    }
    qint64 from = l.pos();
    if (from < data_.size() && data_[from] == '\r') ++from;
    if (from < data_.size() && data_[from] == '\n') ++from;
    qint64 len = -1;
    const Obj want = o.get("Length");
    if (want.t == Obj::Int) len = want.i;
    else if (want.t == Obj::Ref && want.i != num) len = resolve(want).toInt(-1);
    bool good = len >= 0 && from + len <= data_.size();
    if (good) {  // "endstream" has to follow
        qint64 e = from + len;
        while (e < data_.size() && white(data_[e])) ++e;
        good = data_.mid(e, 9) == "endstream";
    }
    if (!good) {
        qint64 e = data_.indexOf("endstream", from);
        if (e < 0) e = data_.indexOf("endobj", from);
        if (e < 0) e = data_.size();
        len = e - from;
        if (len > 0 && data_[from + len - 1] == '\n') --len;
        if (len > 0 && data_[from + len - 1] == '\r') --len;
    }
    return Obj::stream(o.dic(), data_.mid(from, qMax<qint64>(0, len)));
}

Obj File::load(int num) const {
    if (const auto c = cache_.constFind(num); c != cache_.constEnd()) return *c;
    const auto it = xref_.constFind(num);
    if (it == xref_.constEnd() || loading_.contains(num) || loading_.size() > 200) return {};
    loading_.insert(num);
    Obj o;
    if (it->type == 1) {
        int gen = 0;
        o = readAt(it->where, num, &gen);
        if (encrypted_ && !key_.isEmpty()) {
            const Obj enc = trailer_.value("Encrypt");
            if (!(enc.t == Obj::Ref && enc.i == num)) decrypt(&o, num, gen);
        }
    } else if (it->type == 2) {
        const int sn = int(it->where);
        auto& s = objStreams_[sn];
        if (!s) {
            s = std::make_shared<QPair<QByteArray, QVector<QPair<int, int>>>>();
            const Obj st = load(sn);
            if (st.t == Obj::Stream) {
                const QByteArray body = decoded(st);
                const int n = int(within(0, get(st, "N").toInt(), 200000)), first = int(get(st, "First").toInt());
                Lexer l(body);
                Obj a, b;
                QByteArray w;
                for (int k = 0; k < n; ++k) {
                    if (!l.next(&a, &w, false) || !l.next(&b, &w, false) || a.t != Obj::Int || b.t != Obj::Int) break;
                    s->second.append({int(a.i), first + int(b.i)});
                }
                s->first = body;
            }
        }
        int at = -1;
        if (it->index >= 0 && it->index < s->second.size() && s->second[it->index].first == num) at = s->second[it->index].second;
        else
            for (auto& p : std::as_const(s->second))
                if (p.first == num) at = p.second;
        if (at >= 0 && at < s->first.size()) {
            Lexer l(s->first, at);
            QByteArray w;
            if (!l.next(&o, &w, true) || !w.isEmpty()) o = Obj();
        }
    }
    loading_.remove(num);
    if (o.t == Obj::Stream && o.s.size() > 32768) return o;  // pictures and fonts are read again
    if (cache_.size() > 60000 || cached_ > 24'000'000) {
        cache_.clear();
        cached_ = 0;
    }
    cached_ += 200 + o.s.size();
    cache_.insert(num, o);
    return o;
}

Obj File::resolve(const Obj& o) const {
    Obj x = o;
    for (int k = 0; x.t == Obj::Ref; ++k) {
        if (k > 30) return {};
        x = load(int(x.i));
    }
    return x;
}

QByteArray File::decoded(const Obj& st, bool* picture) const {
    if (picture) *picture = false;
    if (st.t != Obj::Stream) return {};
    QByteArray b = st.s;
    Array filters, parms;
    const Obj f = get(st, st.dic().contains("Filter") ? "Filter" : "F"), p = get(st, st.dic().contains("DecodeParms") ? "DecodeParms" : "DP");
    if (f.t == Obj::Name) filters << f;
    else filters = f.arr();
    if (p.hasDict()) parms << p;
    else parms = p.arr();
    for (int k = 0; k < filters.size() && k < 12; ++k) {
        const QByteArray n = resolve(filters[k]).s;
        Dict dp;
        if (k < parms.size()) {
            const Obj raw = resolve(parms[k]);
            for (auto it = raw.dic().begin(); it != raw.dic().end(); ++it) dp.insert(it.key(), resolve(it.value()));
        }
        const qint64 most = 300'000'000;
        if (n == "FlateDecode" || n == "Fl") {
            b = predicted(unpacked(b, most), dp);
        } else if (n == "LZWDecode" || n == "LZW") {
            b = predicted(lzw(b, dp.value("EarlyChange").toInt(1) != 0, most), dp);
        } else if (n == "ASCII85Decode" || n == "A85") b = ascii85(b);
        else if (n == "ASCIIHexDecode" || n == "AHx") b = asciiHex(b);
        else if (n == "RunLengthDecode" || n == "RL") b = runLength(b, most);
        else if (n == "Crypt") continue;
        else {
            if (picture) *picture = true;
            return b;
        }
    }
    return b;
}

bool File::readXref(qint64 at, QSet<qint64>* seen) {
    if (at < 0 || at >= data_.size() || seen->contains(at) || seen->size() > 2000) return false;
    seen->insert(at);
    Lexer l(data_, at);
    Obj o;
    QByteArray w;
    if (!l.next(&o, &w, false)) return false;
    if (w == "xref") {
        for (;;) {
            const qint64 was = l.pos();
            Obj a, b;
            if (!l.next(&a, &w, false)) return false;
            if (w == "trailer") break;
            if (a.t != Obj::Int || !l.next(&b, &w, false) || b.t != Obj::Int || b.i < 0 || b.i > 20'000'000) return false;
            Q_UNUSED(was);
            int first = int(a.i);
            for (qint64 k = 0; k < b.i; ++k) {
                Obj off, gen;
                QByteArray t;
                if (!l.next(&off, &w, false) || off.t != Obj::Int || !l.next(&gen, &w, false) || !l.next(&o, &t, false)) return false;
                if (k == 0 && first == 1 && t == "f" && gen.i == 65535) first = 0;  // a mistake some make
                const int num = int(first + k);
                if (!xref_.contains(num)) {
                    At e;
                    e.type = t == "n" ? 1 : 0;
                    e.where = off.i;
                    e.gen = int(gen.i);
                    xref_.insert(num, e);
                }
            }
        }
        if (!l.next(&o, &w, true) || o.t != Obj::Dic) return false;
        if (trailer_.isEmpty()) trailer_ = o.dic();
        const Obj hybrid = o.get("XRefStm");
        if (hybrid.t == Obj::Int) readXref(hybrid.i, seen);
        if (const Obj prev = o.get("Prev"); prev.isNum()) readXref(prev.toInt(), seen);
        return true;
    }
    // a stream
    const Obj st = readAt(at, 0, nullptr);
    if (st.t != Obj::Stream || !st.get("Type").isName("XRef")) return false;
    if (trailer_.isEmpty()) {
        trailer_ = st.dic();
        for (const char* k : {"Filter", "DecodeParms", "Length", "W", "Index", "Type"}) trailer_.remove(k);
        xrefStream_ = true;
    }
    const QByteArray b = decoded(st);
    int width[3] = {0, 0, 0};
    const Array ws = resolve(st.get("W")).arr();
    for (int k = 0; k < 3 && k < ws.size(); ++k) width[k] = int(within(0, ws[k].toInt(), 8));
    const int row = width[0] + width[1] + width[2];
    if (row < 1) return false;
    Array index = resolve(st.get("Index")).arr();
    if (index.isEmpty()) index = {Obj::integer(0), st.get("Size")};
    qint64 p = 0;
    for (int k = 0; k + 1 < index.size(); k += 2) {
        const qint64 first = index[k].toInt(), n = index[k + 1].toInt();
        if (first < 0 || first > 20'000'000) return false;
        for (qint64 j = 0; j < n && p + row <= b.size(); ++j, p += row) {
            quint64 v[3] = {1, 0, 0};
            qint64 q = p;
            for (int c = 0; c < 3; ++c) {
                if (!width[c]) continue;
                v[c] = 0;
                for (int x = 0; x < width[c]; ++x) v[c] = v[c] << 8 | uchar(b[q++]);
            }
            const int num = int(first + j);
            if (xref_.contains(num)) continue;
            At e;
            e.type = v[0] > 2 ? 0 : int(v[0]);
            e.where = qint64(v[1]);
            e.index = int(v[2]);
            xref_.insert(num, e);
        }
    }
    if (const Obj prev = st.get("Prev"); prev.isNum()) readXref(prev.toInt(), seen);
    return true;
}

// the table is missing or wrong: every "12 0 obj" is looked for
void File::rebuild() {
    repaired_ = true;
    xref_.clear();
    cache_.clear();
    objStreams_.clear();
    Dict found;
    for (qint64 at = 0; at < data_.size();) {
        const qint64 o = data_.indexOf("obj", at);
        if (o < 0) break;
        at = o + 3;
        if (o >= 3 && data_.mid(o - 3, 3) == "end") continue;
        qint64 k = o - 1;
        while (k >= 0 && white(data_[k])) --k;
        qint64 e = k;
        while (k >= 0 && data_[k] >= '0' && data_[k] <= '9') --k;
        if (k == e || k < 0 || !white(data_[k])) continue;
        const int gen = data_.mid(k + 1, e - k).toInt();
        while (k >= 0 && white(data_[k])) --k;
        e = k;
        while (k >= 0 && data_[k] >= '0' && data_[k] <= '9') --k;
        if (k == e || e - k > 8) continue;
        const int num = data_.mid(k + 1, e - k).toInt();
        if (num < 1) continue;
        At x;
        x.type = 1;
        x.where = k + 1;
        x.gen = gen;
        xref_.insert(num, x);  // the last one counts
    }
    for (qint64 at = data_.indexOf("trailer"); at >= 0; at = data_.indexOf("trailer", at + 7)) {
        Lexer l(data_, at + 7);
        Obj o;
        QByteArray w;
        if (l.next(&o, &w, true) && o.t == Obj::Dic)
            for (auto it = o.dic().begin(); it != o.dic().end(); ++it) found.insert(it.key(), it.value());
    }
    trailer_ = found;
    trailer_.remove("Prev");
    trailer_.remove("XRefStm");
    // where it begins
    const QList<int> nums = xref_.keys();
    for (int n : nums) {
        const Obj o = load(n);
        if (o.t == Obj::Stream && o.get("Type").isName("XRef") && !trailer_.contains("Root"))
            for (auto it = o.dic().begin(); it != o.dic().end(); ++it)
                if (it.key() == "Root" || it.key() == "Info" || it.key() == "ID" || it.key() == "Encrypt") trailer_.insert(it.key(), it.value());
        if (o.t == Obj::Dic && o.get("Type").isName("Catalog") && !trailer_.contains("Root")) trailer_.insert("Root", Obj::ref(n));
    }
}

// what is in object streams; they can be read once it is unlocked
void File::gather() {
    cache_.clear();
    objStreams_.clear();
    const QList<int> nums = xref_.keys();
    for (int n : nums) {
        const Obj o = load(n);
        if (o.t != Obj::Stream || !o.get("Type").isName("ObjStm")) continue;
        const QByteArray body = decoded(o);
        Lexer l(body);
        Obj a, b;
        QByteArray w;
        const int count = int(within(0, get(o, "N").toInt(), 200000));
        for (int k = 0; k < count; ++k) {
            if (!l.next(&a, &w, false) || !l.next(&b, &w, false) || a.t != Obj::Int) break;
            if (xref_.contains(int(a.i))) continue;
            At x;
            x.type = 2;
            x.where = n;
            x.index = k;
            xref_.insert(int(a.i), x);
        }
    }
}

bool File::open(std::shared_ptr<Bytes> bytes, const QString& password) {
    *this = File();
    if (!bytes) return error_ = NotPdf, false;
    bytes_ = std::move(bytes);
    data_ = bytes_->data;
    head_ = data_.left(2048).indexOf("%PDF-");
    if (head_ < 0) return error_ = NotPdf, false;
    if (head_ > 0) data_ = QByteArray::fromRawData(data_.constData() + head_, data_.size() - head_);
    const qint64 at = data_.lastIndexOf("startxref");
    bool ok = false;
    if (at >= 0) {
        Lexer l(data_, at + 9);
        Obj o;
        QByteArray w;
        if (l.next(&o, &w, false) && o.t == Obj::Int) {
            startXref_ = o.i;
            QSet<qint64> seen;
            ok = readXref(o.i, &seen);
        }
    }
    auto pagesThere = [&] {
        const Obj root = resolve(trailer_.value("Root"));
        if (!root.hasDict() || !get(root, "Pages").hasDict()) return false;
        // the first of them can be read?
        Obj n = get(root, "Pages");
        for (int k = 0; k < 40 && n.hasDict(); ++k) {
            const Obj kids = get(n, "Kids");
            if (kids.t != Obj::Arr || kids.arr().isEmpty()) return true;
            n = resolve(kids.arr()[0]);
        }
        return false;
    };
    if (!ok || trailer_.value("Root").t != Obj::Ref) rebuild();
    if (!unlock(password)) return false;
    if (repaired_) gather();
    if (!pagesThere() && !repaired_) {
        rebuild();
        if (trailer_.contains("Encrypt") && !unlock(password)) return false;
        gather();
    }
    if (!resolve(trailer_.value("Root")).hasDict())
        for (auto it = xref_.begin(); it != xref_.end(); ++it)
            if (load(it.key()).get("Type").isName("Catalog")) trailer_.insert("Root", Obj::ref(it.key()));
    const Obj root = resolve(trailer_.value("Root"));
    if (trailer_.value("Root").t != Obj::Ref || !root.hasDict() || !get(root, "Pages").hasDict()) return error_ = Broken, false;
    for (auto it = xref_.begin(); it != xref_.end(); ++it) {
        size_ = qMax(size_, it.key() + 1);
        oldNumbers_ = oldNumbers_ || (it->type == 1 && it->gen > 0);
    }
    size_ = int(qMax<qint64>(size_, qMin<qint64>(trailer_.value("Size").toInt(), 20'000'000)));
    return true;
}

void File::keepOnly(qint64 bytes) const {
    if (cached_ <= bytes) return;
    cache_.clear();
    objStreams_.clear();
    cached_ = 0;
}

QByteArray File::id() const {
    const Obj o = resolve(trailer_.value("ID"));
    return o.arr().size() ? resolve(o.arr()[0]).s : QByteArray();
}

// ---------------------------------------------------------------- writing
QByteArray number(double v) {
    if (!std::isfinite(v)) return "0";
    if (qAbs(v - std::round(v)) < 1e-6 && qAbs(v) < 1e15) return QByteArray::number(qint64(std::round(v)));
    QByteArray b = QByteArray::number(v, 'f', qAbs(v) < .01 ? 6 : 4);
    while (b.endsWith('0')) b.chop(1);
    if (b.endsWith('.')) b.chop(1);
    return b.isEmpty() || b == "-" || b == "-0" ? QByteArray("0") : b;
}

void write(const Obj& o, QByteArray* out, const QHash<int, int>* renumber) {
    switch (o.t) {
    case Obj::Null: *out += "null"; break;
    case Obj::Bool: *out += o.i ? "true" : "false"; break;
    case Obj::Int: *out += QByteArray::number(o.i); break;
    case Obj::Real: *out += number(o.d); break;
    case Obj::String: {
        bool binary = false;
        for (char c : o.s) binary = binary || uchar(c) < 9 || uchar(c) > 126;
        if (binary) {
            *out += '<' + o.s.toHex() + '>';
        } else {
            *out += '(';
            for (char c : o.s) {
                if (c == '(' || c == ')' || c == '\\') *out += '\\';
                if (c == '\r') *out += "\\r";
                else *out += c;
            }
            *out += ')';
        }
        break;
    }
    case Obj::Name: {
        *out += '/';
        for (char c : o.s) {
            if (uchar(c) < 33 || uchar(c) > 126 || delim(c) || c == '#') *out += '#' + QByteArray(1, c).toHex();
            else *out += c;
        }
        break;
    }
    case Obj::Arr: {
        *out += '[';
        bool first = true;
        for (auto& x : o.arr()) {
            if (!first) *out += ' ';
            first = false;
            write(x, out, renumber);
        }
        *out += ']';
        break;
    }
    case Obj::Dic:
    case Obj::Stream: {
        *out += "<<";
        for (auto it = o.dic().begin(); it != o.dic().end(); ++it) {
            if (o.t == Obj::Stream && it.key() == "Length") continue;
            write(Obj::name(it.key()), out);
            *out += ' ';
            write(it.value(), out, renumber);
        }
        if (o.t == Obj::Stream) {
            *out += "/Length " + QByteArray::number(o.s.size()) + ">>\nstream\n" + o.s + "\nendstream";
        } else {
            *out += ">>";
        }
        break;
    }
    case Obj::Ref: {
        int n = int(o.i);
        if (renumber) n = renumber->value(n, 0);
        *out += n > 0 ? QByteArray::number(n) + " 0 R" : QByteArray("null");
        break;
    }
    }
}
}  // namespace pdf
