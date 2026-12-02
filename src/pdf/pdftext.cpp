#include "pdftext.h"

#include <QFontMetricsF>
#include <QRegularExpression>
#include <QtEndian>
#include <cmath>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace pdf {
// ---------------------------------------------------------------- what letters are called
namespace {
const QHash<QByteArray, QString>& names() {
    static const QHash<QByteArray, QString> all = [] {
        QHash<QByteArray, QString> h;
        // each one behind what it is called
        static const char16_t list[] =
            u"space=  exclam=! quotedbl=\" numbersign=# dollar=$ percent=% ampersand=& quotesingle=' quoteright=’ parenleft=( parenright=) asterisk=* plus=+ comma=, hyphen=- minus=− period=. slash=/ "
            u"zero=0 one=1 two=2 three=3 four=4 five=5 six=6 seven=7 eight=8 nine=9 colon=: semicolon=; less=< equal== greater=> question=? at=@ bracketleft=[ backslash=\\ bracketright=] asciicircum=^ underscore=_ "
            u"grave=` quoteleft=‘ braceleft={ bar=| braceright=} asciitilde=~ exclamdown=¡ cent=¢ sterling=£ currency=¤ yen=¥ brokenbar=¦ section=§ dieresis=¨ copyright=© "
            u"ordfeminine=ª guillemotleft=« logicalnot=¬ registered=® macron=¯ degree=° plusminus=± twosuperior=² threesuperior=³ acute=´ mu=µ paragraph=¶ "
            u"periodcentered=· cedilla=¸ onesuperior=¹ ordmasculine=º guillemotright=» onequarter=¼ onehalf=½ threequarters=¾ questiondown=¿ AE=Æ Eth=Ð multiply=× "
            u"Oslash=Ø Thorn=Þ germandbls=ß ae=æ eth=ð divide=÷ oslash=ø thorn=þ Dcroat=Đ dcroat=đ dotlessi=ı Lslash=Ł lslash=ł OE=Œ oe=œ Eng=Ŋ "
            u"eng=ŋ Hbar=Ħ hbar=ħ Tbar=Ŧ tbar=ŧ kgreenlandic=ĸ longs=ſ florin=ƒ circumflex=ˆ caron=ˇ breve=˘ dotaccent=˙ ring=˚ ogonek=˛ tilde=˜ "
            u"hungarumlaut=˝ endash=– emdash=— afii00208=― underscoredbl=‗ quotesinglbase=‚ quotedblleft=“ quotedblright=” quotedblbase=„ dagger=† daggerdbl=‡ bullet=• "
            u"ellipsis=… perthousand=‰ minute=′ second=″ guilsinglleft=‹ guilsinglright=› exclamdbl=‼ fraction=⁄ franc=₣ lira=₤ peseta=₧ Euro=€ trademark=™ "
            u"Omega=Ω estimated=℮ arrowleft=← arrowup=↑ arrowright=→ arrowdown=↓ arrowboth=↔ arrowupdn=↕ arrowdblleft=⇐ arrowdblup=⇑ arrowdblright=⇒ arrowdbldown=⇓ "
            u"arrowdblboth=⇔ universal=∀ partialdiff=∂ existential=∃ emptyset=∅ Delta=∆ gradient=∇ element=∈ notelement=∉ suchthat=∋ product=∏ summation=∑ "
            u"asteriskmath=∗ radical=√ proportional=∝ infinity=∞ angle=∠ logicaland=∧ logicalor=∨ intersection=∩ union=∪ integral=∫ therefore=∴ similar=∼ "
            u"congruent=≅ approxequal=≈ notequal=≠ equivalence=≡ lessequal=≤ greaterequal=≥ propersubset=⊂ propersuperset=⊃ notsubset=⊄ reflexsubset=⊆ reflexsuperset=⊇ "
            u"circleplus=⊕ circlemultiply=⊗ perpendicular=⊥ dotmath=⋅ angleleft=〈 angleright=〉 lozenge=◊ filledbox=■ H22073=□ triagup=▲ triagrt=► triagdn=▼ "
            u"triaglf=◄ circle=○ H18533=● smileface=☺ spade=♠ club=♣ heart=♥ diamond=♦ fi=fi fl=fl ff=ff ffi=ffi ffl=ffl nbspace=  nonbreakingspace=  sfthyphen=- softhyphen=- "
            u"Alpha=Α Beta=Β Gamma=Γ Epsilon=Ε Zeta=Ζ Eta=Η Theta=Θ Iota=Ι Kappa=Κ Lambda=Λ Mu=Μ Nu=Ν Xi=Ξ Omicron=Ο Pi=Π Rho=Ρ Sigma=Σ "
            u"Tau=Τ Upsilon=Υ Phi=Φ Chi=Χ Psi=Ψ alpha=α beta=β gamma=γ delta=δ epsilon=ε zeta=ζ eta=η theta=θ iota=ι kappa=κ lambda=λ nu=ν "
            u"xi=ξ omicron=ο pi=π rho=ρ sigma1=ς sigma=σ tau=τ upsilon=υ phi=φ chi=χ psi=ψ omega=ω theta1=ϑ phi1=ϕ omega1=ϖ Upsilon1=ϒ "
            u"aleph=ℵ Ifraktur=ℑ Rfraktur=ℜ weierstrass=℘ carriagereturn=↵ bullet1=• a1=✁ nacute=ń prime=′ arrownortheast=↗ epsilon1=ϵ "
            u"parenleftbig=( parenrightbig=) parenleftBig=( parenrightBig=) bracketleftbig=[ bracketrightbig=] braceleftbig={ bracerightbig=} summationdisplay=∑ summationtext=∑ integraldisplay=∫ integraltext=∫ "
            u"productdisplay=∏ producttext=∏ radicalbig=√ radicalBig=√ visiblespace=␣ negationslash≠ lessmuch=≪ greatermuch=≫ similarequal=≃ precedes=≺ follows=≻ ";
        const auto parts = QString::fromUtf16(list).split(' ', Qt::SkipEmptyParts);
        for (const QString& p : parts) {
            const int e = int(p.indexOf('='));
            if (e > 0 && e + 1 < p.size()) h.insert(p.left(e).toLatin1(), p.mid(e + 1));
        }
        h.insert("space", " ");
        // Cyrillic, as it is named by number
        for (int i = 0; i < 32; ++i) {
            h.insert("afii" + QByteArray::number(10017 + i + (i >= 6 ? 1 : 0)), QString(QChar(0x410 + i)));
            h.insert("afii" + QByteArray::number(10065 + i + (i >= 6 ? 1 : 0)), QString(QChar(0x430 + i)));
        }
        h.insert("afii10023", QString(QChar(0x401)));
        h.insert("afii10071", QString(QChar(0x451)));
        h.insert("afii61352", QString(QChar(0x2116)));
        return h;
    }();
    return all;
}

QString accented(const QByteArray& name) {
    static const QVector<QPair<QByteArray, char16_t>> marks = {{"grave", 0x300}, {"acute", 0x301}, {"circumflex", 0x302}, {"tilde", 0x303}, {"macron", 0x304}, {"breve", 0x306}, {"dotaccent", 0x307}, {"dieresis", 0x308},
                                                               {"ring", 0x30a}, {"hungarumlaut", 0x30b}, {"caron", 0x30c}, {"commaaccent", 0x327}, {"cedilla", 0x327}, {"ogonek", 0x328}, {"dot", 0x307}};
    for (auto& [m, c] : marks) {
        if (!name.endsWith(m)) continue;
        const QByteArray base = name.left(name.size() - m.size());
        QString b = base.size() == 1 ? QString::fromLatin1(base) : names().value(base);
        if (base == "dotlessi") b = "i";
        if (b.size() != 1) continue;
        const QString r = (b + QChar(c)).normalized(QString::NormalizationForm_C);
        return r;
    }
    return {};
}
}  // namespace

QString glyphText(const QByteArray& full) {
    QByteArray n = full;
    if (const int dot = int(n.indexOf('.')); dot > 0) n = n.left(dot);
    if (n.isEmpty() || n == ".notdef") return {};
    if (n.size() == 1 && ((n[0] >= 'a' && n[0] <= 'z') || (n[0] >= 'A' && n[0] <= 'Z'))) return QString::fromLatin1(n);
    if (const auto it = names().constFind(n); it != names().constEnd()) return *it;
    if (n.contains('_')) {
        QString r;
        for (const QByteArray& p : n.split('_')) r += glyphText(p);
        return r;
    }
    bool ok = false;
    if (n.startsWith("uni") && n.size() >= 7) {
        QString r;
        for (int i = 3; i + 4 <= n.size(); i += 4) {
            const uint u = n.mid(i, 4).toUInt(&ok, 16);
            if (!ok) return {};
            r += QChar(u);
        }
        return r;
    }
    if (n.startsWith('u') && n.size() >= 5 && n.size() <= 7) {
        const char32_t u = n.mid(1).toUInt(&ok, 16);
        if (ok && u < 0x110000) return QString::fromUcs4(&u, 1);
    }
    return accented(n);
}

namespace {
QString codePage(uint page, const QByteArray& b) {
    wchar_t w[16];
    const int n = MultiByteToWideChar(page, 0, b.constData(), int(b.size()), w, 16);
    return n > 0 ? QString::fromWCharArray(w, n) : QString();
}

// codes of one byte, in the ways they are used
QString standardCode(int c, char how) {
    if (how == 'W' || how == 'M') {
        if (c < 32) return {};
        return codePage(how == 'W' ? 1252 : 10000, QByteArray(1, char(c)));
    }
    if (c < 32) return {};
    if (c < 127) return c == 39 ? QString(QChar(0x2019)) : c == 96 ? QString(QChar(0x2018)) : QString(QChar(c));
    static const char* up[] = {"exclamdown", "cent", "sterling", "fraction", "yen", "florin", "section", "currency", "quotesingle", "quotedblleft", "guillemotleft", "guilsinglleft", "guilsinglright", "fi", "fl", "", "endash", "dagger", "daggerdbl", "periodcentered", "", "paragraph", "bullet", "quotesinglbase", "quotedblbase", "quotedblright", "guillemotright", "ellipsis", "perthousand", "", "questiondown", "", "grave", "acute", "circumflex", "tilde", "macron", "breve", "dotaccent", "dieresis", "", "ring", "cedilla", "", "hungarumlaut", "ogonek", "caron", "emdash"};
    if (c >= 161 && c < 161 + int(std::size(up))) return glyphText(up[c - 161]);
    switch (c) {
    case 225: return QString(QChar(0xc6));
    case 227: return QString(QChar(0xaa));
    case 232: return QString(QChar(0x141));
    case 233: return QString(QChar(0xd8));
    case 234: return QString(QChar(0x152));
    case 235: return QString(QChar(0xba));
    case 241: return QString(QChar(0xe6));
    case 245: return QString(QChar(0x131));
    case 248: return QString(QChar(0x142));
    case 249: return QString(QChar(0xf8));
    case 250: return QString(QChar(0x153));
    case 251: return QString(QChar(0xdf));
    default: return {};
    }
}

QString symbolCode(int c) {
    static const QString upper = QString::fromUtf16(u"ΑΒΧΔΕΦΓΗΙϑΚΛΜΝΟΠΘΡΣΤΥςΩΞΨΖ");
    static const QString lower = QString::fromUtf16(u"αβχδεφγηιϕκλμνοπθρστυϖωξψζ");
    if (c >= 'A' && c <= 'Z') return upper.mid(c - 'A', 1);
    if (c >= 'a' && c <= 'z') return lower.mid(c - 'a', 1);
    static const QHash<int, char16_t> more = {{0x22, 0x2200}, {0x24, 0x2203}, {0x2a, 0x2217}, {0x2d, 0x2212}, {0x40, 0x2245}, {0x5c, 0x2234}, {0xa3, 0x2264}, {0xa5, 0x221e}, {0xab, 0x2194}, {0xac, 0x2190}, {0xad, 0x2191}, {0xae, 0x2192}, {0xaf, 0x2193}, {0xb1, 0xb1}, {0xb3, 0x2265}, {0xb4, 0xd7}, {0xb6, 0x2202}, {0xb7, 0x2022}, {0xb8, 0xf7}, {0xb9, 0x2260}, {0xba, 0x2261}, {0xbb, 0x2248}, {0xbc, 0x2026}, {0xc5, 0x2295}, {0xc7, 0x2229}, {0xc8, 0x222a}, {0xce, 0x2208}, {0xd0, 0x2220}, {0xd1, 0x2207}, {0xd5, 0x220f}, {0xd6, 0x221a}, {0xd7, 0x22c5}, {0xd9, 0x2227}, {0xda, 0x2228}, {0xe5, 0x2211}, {0xf2, 0x222b}};
    if (more.contains(c)) return QString(QChar(more.value(c)));
    return c >= 32 && c < 127 ? QString(QChar(c)) : QString();
}

uint numOf(const QByteArray& b) {
    uint v = 0;
    for (char c : b.left(4)) v = v << 8 | uchar(c);
    return v;
}

// ---------------------------------------------------------------- fonts
struct Font {
    bool wide = false, vertical = false, type3 = false;
    uint page = 0;                     // codes of one of Windows' code pages
    bool utf16 = false;
    QVector<QPair<uint, uint>> space[5];  // which codes have how many bytes
    QHash<uint, QString> text;         // of a code
    struct Run {
        uint from, to, cid;
    };
    QVector<Run> runs;                 // from codes to what the font calls them
    QHash<uint, QString> cidText;      // of that
    QHash<uint, float> width;          // in letters' thousands
    float normal = 1000;
    QString code[256];
    double up = .75, down = -.22, unit = .001;
    QString name;
    bool bold = false, italic = false;

    uint cid(uint c) const {
        for (const Run& r : runs)
            if (c >= r.from && c <= r.to) return r.cid + (c - r.from);
        return c;
    }
};

void readCMap(const File& f, const Obj& st, Font* font, bool unicode, int depth = 0) {
    if (depth > 4) return;
    if (const Obj use = f.get(st, "UseCMap"); use.t == Obj::Stream) readCMap(f, use, font, unicode, depth + 1);
    const QByteArray b = f.decoded(st);
    Lexer l(b);
    QVector<Obj> had;
    Obj o;
    QByteArray w;
    qint64 budget = 2'000'000;
    auto uni = [](const QByteArray& s) {
        QString r;
        if (s.size() == 1) return QString(QChar(uchar(s[0])));
        for (qsizetype i = 0; i + 1 < s.size(); i += 2) r += QChar(uchar(s[i]) << 8 | uchar(s[i + 1]));
        return r;
    };
    while (--budget > 0 && l.next(&o, &w, false)) {
        if (w.isEmpty()) {
            had << o;
            if (had.size() > 100000) had.clear();
            continue;
        }
        if (w == "endcodespacerange") {
            for (int i = 0; i + 1 < had.size(); i += 2)
                if (had[i].t == Obj::String && !unicode) font->space[qBound(1, int(had[i].s.size()), 4)].append({numOf(had[i].s), numOf(had[i + 1].s)});
        } else if (w == "endbfchar" && unicode) {
            for (int i = 0; i + 1 < had.size(); i += 2) font->text.insert(numOf(had[i].s), had[i + 1].t == Obj::Name ? glyphText(had[i + 1].s) : uni(had[i + 1].s));
        } else if (w == "endbfrange" && unicode) {
            for (int i = 0; i + 2 < had.size(); i += 3) {
                const uint from = numOf(had[i].s), to = qMin(numOf(had[i + 1].s), from + 65535);
                if (had[i + 2].t == Obj::Arr) {
                    const Array& a = had[i + 2].arr();
                    for (uint c = from; c <= to && int(c - from) < a.size(); ++c) font->text.insert(c, uni(a[int(c - from)].s));
                } else {
                    QString s = uni(had[i + 2].s);
                    for (uint c = from; c <= to && c >= from; ++c) {
                        font->text.insert(c, s);
                        if (!s.isEmpty()) s[s.size() - 1] = QChar(s.back().unicode() + 1);
                    }
                }
            }
        } else if (w == "endcidrange" && !unicode) {
            for (int i = 0; i + 2 < had.size(); i += 3) font->runs.append({numOf(had[i].s), numOf(had[i + 1].s), uint(had[i + 2].toInt())});
        } else if (w == "endcidchar" && !unicode) {
            for (int i = 0; i + 1 < had.size(); i += 2) font->runs.append({numOf(had[i].s), numOf(had[i].s), uint(had[i + 1].toInt())});
        }
        had.clear();
    }
}

// what the letters of a TrueType font stand for, by their number in it
QHash<uint, QString> trueTypeLetters(const QByteArray& b) {
    QHash<uint, QString> out;
    auto u16 = [&](qint64 p) { return p >= 0 && p + 2 <= b.size() ? qFromBigEndian<quint16>(b.constData() + p) : 0; };
    auto u32 = [&](qint64 p) { return p >= 0 && p + 4 <= b.size() ? qFromBigEndian<quint32>(b.constData() + p) : 0; };
    const int n = u16(4);
    qint64 cmap = 0;
    for (int i = 0; i < n && i < 100; ++i)
        if (b.mid(12 + i * 16, 4) == "cmap") cmap = u32(12 + i * 16 + 8);
    if (!cmap) return out;
    for (int i = 0; i < u16(cmap + 2) && i < 40; ++i) {
        const int plat = u16(cmap + 4 + i * 8), enc = u16(cmap + 4 + i * 8 + 2);
        if (!(plat == 0 || (plat == 3 && (enc == 1 || enc == 10)))) continue;
        const qint64 t = cmap + u32(cmap + 4 + i * 8 + 4);
        const int format = u16(t);
        auto put = [&](uint gid, char32_t c) {
            if (gid && !out.contains(gid) && c >= 32 && c < 0x110000) out.insert(gid, QString::fromUcs4(&c, 1));
        };
        if (format == 4) {
            const int seg = u16(t + 6) / 2;
            for (int s = 0; s < seg; ++s) {
                const uint end = u16(t + 14 + 2 * s), start = u16(t + 16 + 2 * seg + 2 * s), delta = u16(t + 16 + 4 * seg + 2 * s), off = u16(t + 16 + 6 * seg + 2 * s);
                for (uint c = start; c <= end && c < 0xffff; ++c) {
                    uint g = off ? u16(t + 16 + 6 * seg + 2 * s + off + 2 * (c - start)) : c;
                    if (g || !off) g = (g + delta) & 0xffff;
                    put(g, c);
                }
            }
        } else if (format == 12) {
            const quint32 groups = qMin<quint32>(u32(t + 12), 20000);
            for (quint32 k = 0; k < groups; ++k) {
                const quint32 from = u32(t + 16 + k * 12), to = u32(t + 20 + k * 12), g = u32(t + 24 + k * 12);
                for (quint32 c = from; c <= to && c - from < 70000; ++c) put(g + (c - from), c);
            }
        }
    }
    return out;
}

std::shared_ptr<Font> readFont(const File& f, const Obj& d) {
    auto font = std::make_shared<Font>();
    const QByteArray sub = f.get(d, "Subtype").s;
    const Obj kid = sub == "Type0" ? f.resolve(f.get(d, "DescendantFonts").arr().value(0)) : d;
    const Obj desc = f.get(kid, "FontDescriptor");
    QByteArray base = f.get(d, "BaseFont").s;
    if (base.size() > 7 && base[6] == '+') base = base.mid(7);
    font->name = QString::fromLatin1(base);
    const QByteArray low = base.toLower();
    const qint64 flags = f.get(desc, "Flags").toInt();
    font->bold = low.contains("bold") || low.contains("black") || low.contains("heavy") || flags >> 18 & 1;
    font->italic = low.contains("italic") || low.contains("oblique") || flags >> 6 & 1;
    if (desc.hasDict()) {
        const double up = f.get(desc, "Ascent").num() / 1000, down = f.get(desc, "Descent").num() / 1000;
        if (up > .3 && up < 1.3) font->up = up;
        if (down < -.02 && down > -.6) font->down = down;
    }
    const Obj uni = f.get(d, "ToUnicode");
    if (sub == "Type0") {
        font->wide = true;
        const Obj enc = f.get(d, "Encoding");
        if (enc.t == Obj::Stream) {
            readCMap(f, enc, font.get(), false);
            font->vertical = f.get(enc, "WMode").toInt() == 1;
        } else {
            const QByteArray e = enc.s;
            font->vertical = e.endsWith("-V") || e == "V";
            if (e.contains("UCS2") || e.contains("UTF16")) font->utf16 = true;
            else if (e.contains("RKSJ")) font->page = 932;
            else if (e.contains("GBK") || e.contains("GBpc") || e.startsWith("GB-EUC")) font->page = 936;
            else if (e.contains("B5")) font->page = 950;
            else if (e.contains("KSC")) font->page = 949;
        }
        font->normal = float(f.get(kid, "DW").num(1000));
        const Array ws = f.get(kid, "W").arr();
        for (int i = 0; i < ws.size();) {
            const qint64 from = f.resolve(ws[i]).toInt();
            if (i + 1 >= ws.size()) break;
            const Obj second = f.resolve(ws[i + 1]);
            if (second.t == Obj::Arr) {
                for (int k = 0; k < second.arr().size(); ++k) font->width.insert(uint(from + k), float(f.resolve(second.arr()[k]).num()));
                i += 2;
            } else {
                if (i + 2 >= ws.size()) break;
                const float w = float(f.resolve(ws[i + 2]).num());
                for (qint64 c = from; c <= second.toInt() && c - from < 70000; ++c) font->width.insert(uint(c), w);
                i += 3;
            }
        }
        if (uni.t == Obj::Stream) {
            readCMap(f, uni, font.get(), true);
        } else if (!font->utf16 && !font->page) {
            const Obj ff = f.get(desc, "FontFile2");
            if (ff.t == Obj::Stream) {
                const auto letters = trueTypeLetters(f.decoded(ff));
                const Obj map = f.get(kid, "CIDToGIDMap");
                if (map.t == Obj::Stream) {
                    const QByteArray m = f.decoded(map);
                    for (qsizetype c = 0; c * 2 + 1 < m.size(); ++c)
                        if (const auto it = letters.constFind(uint(uchar(m[2 * c]) << 8 | uchar(m[2 * c + 1]))); it != letters.constEnd()) font->cidText.insert(uint(c), *it);
                } else {
                    font->cidText = letters;
                }
            }
        }
        return font;
    }
    font->type3 = sub == "Type3";
    if (font->type3) {
        const Array m = f.get(d, "FontMatrix").arr();
        if (m.size() >= 4) font->unit = qAbs(f.resolve(m[0]).num(.001));
        if (font->unit <= 0) font->unit = .001;
        const Array bb = f.get(d, "FontBBox").arr();
        if (bb.size() == 4) {
            const double top = f.resolve(bb[3]).num() * font->unit, bottom = f.resolve(bb[1]).num() * font->unit;
            if (top > .2 && top < 2) font->up = top;
            if (bottom <= 0 && bottom > -1) font->down = bottom;
        }
    }
    const bool symbol = low == "symbol" || low.startsWith("symbol,") || low.contains("symbolmt"), dingbats = low.contains("zapfdingbats") || low.contains("wingdings");
    char how = sub == "TrueType" ? 'W' : 'S';
    const Obj enc = f.get(d, "Encoding");
    const QByteArray en = enc.t == Obj::Name ? enc.s : f.get(enc, "BaseEncoding").s;
    if (en == "WinAnsiEncoding") how = 'W';
    if (en == "MacRomanEncoding") how = 'M';
    const bool said = !en.isEmpty();
    for (int c = 0; c < 256; ++c) font->code[c] = symbol && !said ? symbolCode(c) : dingbats && !said ? QString(c > 32 ? QChar(0x2022) : QChar(' ')) : standardCode(c, how);
    if (sub == "Type1" && !said && !symbol) {
        // a font may have its own order
        const Obj ff = f.get(desc, "FontFile");
        if (ff.t == Obj::Stream) {
            const QByteArray head = f.decoded(ff).left(20000);
            static const QRegularExpression re("dup\\s+(\\d+)\\s*/([A-Za-z0-9._]+)\\s+put");
            auto it = re.globalMatch(QString::fromLatin1(head));
            while (it.hasNext()) {
                const auto m = it.next();
                const int c = m.captured(1).toInt();
                if (c >= 0 && c < 256) font->code[c] = glyphText(m.captured(2).toLatin1());
            }
        }
    }
    int at = 0;
    for (const Obj& x : f.get(enc, "Differences").arr()) {
        const Obj v = f.resolve(x);
        if (v.isNum()) at = int(v.toInt());
        else if (v.t == Obj::Name && at >= 0 && at < 256) {
            const QString t = glyphText(v.s);
            if (!t.isEmpty()) font->code[at] = t;
            ++at;
        }
    }
    if (uni.t == Obj::Stream) readCMap(f, uni, font.get(), true);
    const Array ws = f.get(d, "Widths").arr();
    const int firstChar = int(f.get(d, "FirstChar").toInt());
    font->normal = float(f.get(desc, "MissingWidth").num(0));
    if (!ws.isEmpty()) {
        for (int i = 0; i < ws.size() && i < 256; ++i) font->width.insert(uint(firstChar + i), float(f.resolve(ws[i]).num()));
    } else if (!font->type3) {
        // one of the fourteen that every reader has
        QFont q(low.contains("cour") ? "Courier New" : low.contains("times") ? "Times New Roman" : "Arial");
        q.setPixelSize(1000);
        q.setBold(font->bold);
        q.setItalic(font->italic);
        q.setHintingPreference(QFont::PreferNoHinting);
        const QFontMetricsF fm(q);
        for (int c = 32; c < 256; ++c)
            if (!font->code[c].isEmpty()) font->width.insert(uint(c), float(fm.horizontalAdvance(font->code[c])));
        font->normal = 500;
    }
    return font;
}

// ---------------------------------------------------------------- what is on a page
class Reader {
public:
    Reader(const File& f, const Sheet* sh, const std::atomic<bool>* stop) : f(f), sh(sh), stop(stop) {}
    PageText out;
    QHash<int, QSizeF>* sizes = nullptr;

    void page(const Obj& dict, const Obj& resources) {
        QByteArray c;
        const Obj r = f.get(dict, "Contents");
        if (r.t == Obj::Stream) c = f.decoded(r);
        for (const Obj& p : r.arr()) {
            c += f.decoded(f.resolve(p));
            c += '\n';
            if (c.size() > 150'000'000) break;
        }
        run(c, resources, QTransform(), 0);
        endLine();
    }

private:
    struct G {
        QTransform ctm;
        double tc = 0, tw = 0, th = 1, tl = 0, ts = 0, fs = 0;
        std::shared_ptr<Font> font;
        QColor fill = Qt::black;
        int mode = 0;
    };
    const File& f;
    const Sheet* sh;
    const std::atomic<bool>* stop;
    QHash<int, std::shared_ptr<Font>> fonts;
    qint64 budget = 6'000'000;
    QTransform tm, tlm;
    // the line that is being read
    int lineFrom = 0;
    bool open = false;
    QPointF lastEnd, dir;
    double lastSize = 0;
    PageText::Line line;
    // put there for what is drawn
    bool actual = false;
    QString actualText;
    QRectF actualBox;
    int actualDepth = 0, depthNow = 0;

    void endLine() {
        if (!open) return;
        open = false;
        line.to = int(out.text.size());
        if (line.to > line.from) {
            out.lines << line;
            out.text += '\n';
            out.boxes << QRectF(out.boxes.last().topRight(), QSizeF(0, out.boxes.last().height()));
        }
    }

    void put(const QString& s, const QRectF& box) {
        // more than one letter in one: each gets a part
        const int n = int(s.size());
        for (int i = 0; i < n; ++i) {
            out.text += s[i];
            QRectF b = box;
            if (n > 1) {
                if (line.turn % 180 == 0) {
                    const double w = box.width() / n;
                    b = QRectF(line.turn ? box.right() - w * (i + 1) : box.left() + w * i, box.top(), w, box.height());
                } else {
                    const double h = box.height() / n;
                    b = QRectF(box.left(), line.turn == 90 ? box.top() + h * i : box.bottom() - h * (i + 1), box.width(), h);
                }
            }
            out.boxes << b;
        }
    }

    void letter(const G& g, const QString& text, double advance, double width) {
        // where it stands, in the page's measure
        const QTransform trm = QTransform(g.fs * g.th, 0, 0, g.fs, 0, g.ts) * tm * g.ctm;
        const Font& ft = *g.font;
        auto pt = [&](double x, double y) {
            const QPointF u = trm.map(QPointF(x, y));
            return sh->in(qBound(-1e6, u.x(), 1e6), qBound(-1e6, u.y(), 1e6));
        };
        QPointF a, b, c, d, start, end;
        if (ft.vertical) {
            a = pt(-.5, -1), b = pt(.5, -1), c = pt(.5, 0), d = pt(-.5, 0);
            start = pt(0, 0);
            end = pt(0, -qMax(.5, advance));
        } else {
            a = pt(0, ft.down), b = pt(width, ft.down), c = pt(width, ft.up), d = pt(0, ft.up);
            start = pt(0, 0);
            end = pt(width, 0);
        }
        Q_UNUSED(advance);
        const QRectF box = QPolygonF{a, b, c, d}.boundingRect();
        if (!std::isfinite(box.left()) || !std::isfinite(box.width())) return;
        if (actual) {
            actualBox = actualBox.isNull() ? box : actualBox.united(box);
            return;
        }
        add(text, box, start, end, pt(0, 1) - pt(0, 0), g);
    }

    void add(const QString& text, const QRectF& box, QPointF start, QPointF end, QPointF up, const G& g) {
        if (text.isEmpty()) return;
        const double size = std::hypot(up.x(), up.y());
        QPointF way = end - start;
        double len = std::hypot(way.x(), way.y());
        if (len < 1e-9) way = QPointF(-up.y(), up.x()), len = std::hypot(way.x(), way.y());
        way = len > 1e-9 ? way / len : QPointF(1, 0);
        if (open) {
            const QPointF jump = start - lastEnd;
            const double along = QPointF::dotProduct(jump, dir), across = qAbs(jump.x() * -dir.y() + jump.y() * dir.x());
            const double s = qMax(size, lastSize);
            const bool turned = QPointF::dotProduct(way, dir) < .9;
            if (turned || across > s * .45 || along > s * 12 || along < -s * .6) {
                // on it goes in the next line, or somewhere else
                endLine();
            } else if (along > s * .17 && !out.text.isEmpty() && out.text.back() != ' ' && !text.startsWith(' ')) {
                out.text += ' ';
                const QRectF p = out.boxes.last();
                out.boxes << (line.turn == 0 ? QRectF(QPointF(p.right(), p.top()), QPointF(qMax(p.right(), box.left()), p.bottom())) : QRectF(p.center(), QSizeF(0, 0)));
            }
        }
        if (!open) {
            open = true;
            line = {};
            line.from = int(out.text.size());
            dir = way;
            const double deg = std::atan2(way.y(), way.x()) * 180 / M_PI;
            line.turn = ((int(std::lround(deg / 90)) * 90) % 360 + 360) % 360;
            line.size = size;
            line.font = g.font ? g.font->name + (g.font->bold && !g.font->name.contains("bold", Qt::CaseInsensitive) ? ",Bold" : "") : QString();
            line.color = g.fill;
            line.box = box;
        }
        if (text == " " && (out.text.isEmpty() || out.text.back() == ' ' || out.text.back() == '\n')) {
            lastEnd = end;
            return;
        }
        line.box = line.box.united(box);
        put(text, box);
        lastEnd = end;
        lastSize = size;
    }

    void show(G& g, const QByteArray& s) {
        if (!g.font) return;
        const Font& ft = *g.font;
        for (qsizetype i = 0; i < s.size();) {
            uint code = uchar(s[i]);
            int n = 1;
            if (ft.wide) {
                if (ft.page) {
                    n = IsDBCSLeadByteEx(ft.page, BYTE(s[i])) ? 2 : 1;
                } else {
                    n = 2;
                    bool any = false;
                    for (int k = 1; k <= 4; ++k) any = any || !ft.space[k].isEmpty();
                    if (any) {
                        for (int k = 1; k <= 4; ++k) {
                            const uint v = numOf(s.mid(i, k));
                            bool in = false;
                            for (auto& r : ft.space[k]) in = in || (v >= r.first && v <= r.second);
                            if (in && i + k <= s.size()) {
                                n = k;
                                break;
                            }
                        }
                    }
                }
                code = numOf(s.mid(i, n));
            }
            const uint cid = ft.wide ? ft.cid(code) : code;
            QString t;
            if (const auto it = ft.text.constFind(code); it != ft.text.constEnd()) t = *it;
            else if (ft.utf16) t = QString(QChar(code));
            else if (ft.page) t = codePage(ft.page, s.mid(i, n));
            else if (ft.wide) t = ft.cidText.value(cid);
            else t = ft.code[code & 255];
            if (!t.isEmpty() && t[0].unicode() == 0) t.clear();
            if (t == QChar(0xa0)) t = " ";
            const double w = ft.width.value(cid, ft.normal) * (ft.type3 ? ft.unit : .001);
            const bool blank = n == 1 && s[i] == ' ';
            letter(g, t, 1, w > 0 ? w : .0001);
            if (ft.vertical) {
                tm = QTransform(1, 0, 0, 1, 0, -g.fs + -g.tc - (blank ? g.tw : 0)) * tm;
            } else {
                tm = QTransform(1, 0, 0, 1, (w * g.fs + g.tc + (blank ? g.tw : 0)) * g.th, 0) * tm;
            }
            i += n;
            if (--budget < 0) return;
        }
    }

    void run(const QByteArray& c, const Obj& res, const QTransform& base, int depth) {
        G g;
        g.ctm = base;
        QVector<G> stack;
        Lexer l(c);
        QVector<Obj> a;
        Obj o;
        QByteArray w;
        auto num = [&](int back) { return a.size() >= back ? a[a.size() - back].num() : 0; };
        while (l.next(&o, &w, false)) {
            if (--budget < 0 || (stop && (budget & 255) == 0 && *stop)) return;
            if (w.isEmpty()) {
                if (a.size() < 400) a << o;
                continue;
            }
            const int n = int(a.size());
            if (w == "q") {
                if (stack.size() < 2000) stack << g;
            } else if (w == "Q") {
                if (!stack.isEmpty()) g = stack.takeLast();
            } else if (w == "cm" && n >= 6) {
                g.ctm = QTransform(num(6), num(5), num(4), num(3), num(2), num(1)) * g.ctm;
            } else if (w == "BT") {
                tm = tlm = QTransform();
            } else if (w == "Tf" && n >= 2) {
                g.fs = num(1);
                const Obj ref = f.get(res, "Font").get(a[n - 2].s.constData());
                const int key = ref.t == Obj::Ref ? int(ref.i) : 0;
                if (key && fonts.contains(key)) {
                    g.font = fonts.value(key);
                } else {
                    const Obj d = f.resolve(ref);
                    g.font = d.hasDict() ? readFont(f, d) : std::make_shared<Font>();
                    if (key) fonts.insert(key, g.font);
                }
            } else if (w == "Td" && n >= 2) {
                tm = tlm = QTransform(1, 0, 0, 1, num(2), num(1)) * tlm;
            } else if (w == "TD" && n >= 2) {
                g.tl = -num(1);
                tm = tlm = QTransform(1, 0, 0, 1, num(2), num(1)) * tlm;
            } else if (w == "Tm" && n >= 6) {
                tm = tlm = QTransform(num(6), num(5), num(4), num(3), num(2), num(1));
            } else if (w == "T*") {
                tm = tlm = QTransform(1, 0, 0, 1, 0, -g.tl) * tlm;
            } else if (w == "Tj" && n) {
                show(g, a.last().s);
            } else if (w == "'" && n) {
                tm = tlm = QTransform(1, 0, 0, 1, 0, -g.tl) * tlm;
                show(g, a.last().s);
            } else if (w == "\"" && n >= 3) {
                g.tw = num(3);
                g.tc = num(2);
                tm = tlm = QTransform(1, 0, 0, 1, 0, -g.tl) * tlm;
                show(g, a.last().s);
            } else if (w == "TJ" && n) {
                for (const Obj& x : a.last().arr()) {
                    if (x.t == Obj::String) show(g, x.s);
                    else if (x.isNum()) tm = (g.font && g.font->vertical ? QTransform(1, 0, 0, 1, 0, -x.num() / 1000 * g.fs) : QTransform(1, 0, 0, 1, -x.num() / 1000 * g.fs * g.th, 0)) * tm;
                }
            } else if (w == "Tc" && n) g.tc = num(1);
            else if (w == "Tw" && n) g.tw = num(1);
            else if (w == "Tz" && n) g.th = num(1) / 100;
            else if (w == "TL" && n) g.tl = num(1);
            else if (w == "Ts" && n) g.ts = num(1);
            else if (w == "Tr" && n) g.mode = int(num(1));
            else if ((w == "g" || w == "rg" || w == "k" || w == "sc" || w == "scn") && n >= 1) {
                int k = 0;
                while (k < n && k < 4 && a[n - 1 - k].isNum()) ++k;
                auto v = [&](int back) { return float(qBound(0., num(back), 1.)); };
                if (k == 1) g.fill = QColor::fromRgbF(v(1), v(1), v(1));
                else if (k == 3) g.fill = QColor::fromRgbF(v(3), v(2), v(1));
                else if (k == 4) g.fill = QColor::fromRgbF((1 - v(4)) * (1 - v(1)), (1 - v(3)) * (1 - v(1)), (1 - v(2)) * (1 - v(1)));
            } else if (w == "BDC" || w == "BMC") {
                ++depthNow;
                if (w == "BDC" && !actual && n >= 2) {
                    Obj p = a.last();
                    if (p.t == Obj::Name) p = f.resolve(f.get(res, "Properties").get(p.s.constData()));
                    if (const Obj t = f.get(p, "ActualText"); t.t == Obj::String) {
                        actual = true;
                        actualText = t.str();
                        actualText.remove(QChar(0xad));
                        actualBox = {};
                        actualDepth = depthNow;
                    }
                }
            } else if (w == "EMC") {
                if (actual && depthNow == actualDepth) {
                    actual = false;
                    if (!actualText.isEmpty() && !actualBox.isNull()) {
                        const QPointF y(0, -qMax(1., actualBox.height()));
                        add(actualText, actualBox, QPointF(actualBox.left(), actualBox.bottom() + actualBox.height() * -.22), QPointF(actualBox.right(), actualBox.bottom() + actualBox.height() * -.22), y, g);
                    }
                }
                --depthNow;
            } else if (w == "ID") {
                l.skipInline();
            } else if (w == "Do" && n) {
                const Obj ref = f.get(res, "XObject").get(a.last().s.constData());
                const Obj x = f.resolve(ref);
                const Obj sub = f.get(x, "Subtype");
                if (sub.isName("Form") && depth < 12) {
                    QTransform m;
                    const Array ma = f.get(x, "Matrix").arr();
                    if (ma.size() >= 6) m = QTransform(f.resolve(ma[0]).num(), f.resolve(ma[1]).num(), f.resolve(ma[2]).num(), f.resolve(ma[3]).num(), f.resolve(ma[4]).num(), f.resolve(ma[5]).num());
                    const Obj own = f.get(x, "Resources");
                    const QTransform keepTm = tm, keepTlm = tlm;
                    run(f.decoded(x), own.hasDict() ? own : res, m * g.ctm, depth + 1);
                    tm = keepTm;
                    tlm = keepTlm;
                } else if (sub.isName("Image")) {
                    const QRectF r = g.ctm.mapRect(QRectF(0, 0, 1, 1));
                    const double wide = std::hypot(g.ctm.m11(), g.ctm.m12()), high = std::hypot(g.ctm.m21(), g.ctm.m22());
                    if (out.pictures.size() < 2000 && std::isfinite(r.width())) out.pictures << sh->in(r);
                    if (sizes && ref.t == Obj::Ref) {
                        QSizeF& s = (*sizes)[int(ref.i)];
                        s = QSizeF(qMax(s.width(), wide), qMax(s.height(), high));
                    }
                }
            }
            a.clear();
        }
    }
};

Obj resourcesOf(const File& f, const Obj& page) {
    Obj p = page;
    for (int k = 0; k < 60 && p.hasDict(); ++k) {
        const Obj r = f.get(p, "Resources");
        if (r.hasDict()) return r;
        p = f.get(p, "Parent");
    }
    return {};
}
}  // namespace

PageText textOfPage(const File& f, const Sheet& sh, const std::atomic<bool>* stop) {
    Reader r(f, &sh, stop);
    const Obj page = f.load(sh.num);
    r.page(page, resourcesOf(f, page));
    return r.out;
}

QHash<int, QSizeF> pictureSizes(const File& f, const QVector<Sheet>& sheets) {
    QHash<int, QSizeF> s;
    for (const Sheet& sh : sheets) {
        Reader r(f, &sh, nullptr);
        r.sizes = &s;
        const Obj page = f.load(sh.num);
        r.page(page, resourcesOf(f, page));
        f.keepOnly(16'000'000);
    }
    return s;
}

// ---------------------------------------------------------------- choosing
int PageText::lineOf(int i) const {
    for (int k = 0; k < lines.size(); ++k)
        if (i >= lines[k].from && i <= lines[k].to) return k;
    return -1;
}

int PageText::at(QPointF p, bool* inside) const {
    if (inside) *inside = false;
    int best = -1;
    double least = 1e18;
    for (int k = 0; k < lines.size(); ++k) {
        const QRectF& b = lines[k].box;
        const double dx = qMax(0., qMax(b.left() - p.x(), p.x() - b.right())), dy = qMax(0., qMax(b.top() - p.y(), p.y() - b.bottom()));
        const double d = lines[k].turn % 180 == 0 ? dx + dy * 10 : dx * 10 + dy;  // beside a line is nearer to it than the one above
        if (d < least) {
            least = d;
            best = k;
        }
    }
    if (best < 0) return -1;
    const Line& l = lines[best];
    if (inside) *inside = least <= 0;
    for (int i = l.from; i < l.to; ++i) {
        const QRectF& b = boxes[i];
        const QPointF c = b.center();
        const bool before = l.turn == 0 ? p.x() < c.x() : l.turn == 180 ? p.x() > c.x() : l.turn == 90 ? p.y() < c.y() : p.y() > c.y();
        if (before) return i;
    }
    return l.to;
}

void PageText::word(int i, int* from, int* to) const {
    auto part = [&](int k) { return k >= 0 && k < text.size() && (text[k].isLetterOrNumber() || text[k] == '_' || text[k] == '\'' || text[k].isMark()); };
    int a = i;
    if (!part(a) && part(a - 1)) --a;
    int b = a;
    while (part(a - 1)) --a;
    while (part(b)) ++b;
    if (b == a) ++b;
    *from = a;
    *to = qMin(b, int(text.size()));
}

QVector<QPolygonF> PageText::quads(int from, int to) const {
    QVector<QPolygonF> out;
    if (from > to) std::swap(from, to);
    for (const Line& l : lines) {
        const int a = qMax(from, l.from), b = qMin(to, l.to);
        if (a >= b) continue;
        QRectF r = boxes[a];
        for (int i = a + 1; i < b; ++i)
            if (!boxes[i].isEmpty()) r = r.united(boxes[i]);
        switch (l.turn) {
        case 90: out << QPolygonF{r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft()}; break;
        case 180: out << QPolygonF{r.bottomRight(), r.bottomLeft(), r.topLeft(), r.topRight()}; break;
        case 270: out << QPolygonF{r.bottomLeft(), r.topLeft(), r.topRight(), r.bottomRight()}; break;
        default: out << QPolygonF{r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft()}; break;
        }
    }
    return out;
}

QVector<QPair<int, int>> PageText::find(const QString& what, bool cased, bool words) const {
    QVector<QPair<int, int>> out;
    const QString w = what.simplified();
    if (w.isEmpty()) return out;
    QString t = text;
    t.replace('\n', ' ');
    for (qsizetype i = 0; (i = t.indexOf(w, i, cased ? Qt::CaseSensitive : Qt::CaseInsensitive)) >= 0; i += w.size()) {
        auto part = [&](qsizetype k) { return k >= 0 && k < t.size() && (t[k].isLetterOrNumber() || t[k] == '_'); };
        if (words && (part(i - 1) || part(i + w.size()))) continue;
        out.append({int(i), int(i + w.size())});
        if (out.size() > 5000) break;
    }
    return out;
}

void PageText::setWords(const QVector<Word>& words) {
    *this = {};
    read = true;
    for (const Word& w : words) {
        const bool side = w.turn % 180;
        const QPointF c = w.box.center();
        bool same = false;
        if (!lines.isEmpty()) {
            const QRectF& b = lines.last().box;
            same = side ? qAbs(c.x() - b.center().x()) < b.width() * .5 : qAbs(c.y() - b.center().y()) < b.height() * .5;
        }
        const int letters = int(w.text.size());
        if (!letters) continue;
        if (same) {
            lines.last().box = lines.last().box.united(w.box);
            text += ' ';
            boxes << QRectF(w.box.topLeft(), QSizeF(0, w.box.height()));
        } else {
            if (!lines.isEmpty()) {
                text += '\n';
                boxes << QRectF(boxes.last().topRight(), QSizeF(0, boxes.last().height()));
            }
            Line l;
            l.from = int(text.size());
            l.box = w.box;
            l.turn = (360 - w.turn) % 360;
            l.size = side ? w.box.width() : w.box.height();
            lines << l;
        }
        for (int i = 0; i < letters; ++i) {
            text += w.text[i];
            const double t = double(i) / letters, n = 1. / letters;
            QRectF b = w.box;
            switch (w.turn) {
            case 90: b = QRectF(w.box.left(), w.box.bottom() - w.box.height() * (t + n), w.box.width(), w.box.height() * n); break;
            case 180: b = QRectF(w.box.right() - w.box.width() * (t + n), w.box.top(), w.box.width() * n, w.box.height()); break;
            case 270: b = QRectF(w.box.left(), w.box.top() + w.box.height() * t, w.box.width(), w.box.height() * n); break;
            default: b = QRectF(w.box.left() + w.box.width() * t, w.box.top(), w.box.width() * n, w.box.height()); break;
            }
            boxes << b;
        }
        lines.last().to = int(text.size());
    }
}

// ---------------------------------------------------------------- beside the window
TextReader::TextReader(QObject* parent) : QObject(parent) { qRegisterMetaType<std::shared_ptr<pdf::PageText>>("std::shared_ptr<pdf::PageText>"); }

TextReader::~TextReader() {
    stop_ = true;
    {
        QMutexLocker l(&m_);
        todo_.clear();
        more_.wakeAll();
    }
    if (thread_) {
        thread_->wait();
        delete thread_;
    }
}

void TextReader::setSources(const QVector<std::shared_ptr<Doc::Source>>& s) {
    QMutexLocker l(&m_);
    sources_.clear();
    for (auto& x : s) sources_ << Src{x->bytes, x->password, x->sheets};
}

void TextReader::want(int src, int sheet, bool first) {
    QMutexLocker l(&m_);
    todo_.removeAll({src, sheet});
    if (first) todo_.prepend({src, sheet});
    else todo_ << QPair<int, int>{src, sheet};
    if (!thread_) {
        thread_ = QThread::create([this] { run(); });
        thread_->setStackSize(8 * 1024 * 1024);
        thread_->start(QThread::LowPriority);
    }
    more_.wakeAll();
}

void TextReader::forget() {
    QMutexLocker l(&m_);
    todo_.clear();
}

void TextReader::run() {
    QHash<int, std::shared_ptr<File>> files;
    while (!stop_) {
        QPair<int, int> job;
        Src src;
        {
            QMutexLocker l(&m_);
            if (todo_.isEmpty() && !stop_) {
                // nothing to read for a while: what was read goes
                if (!more_.wait(&m_, 20000)) files.clear();
                if (todo_.isEmpty()) continue;
            }
            if (stop_ || todo_.isEmpty()) continue;
            job = todo_.takeFirst();
            src = sources_.value(job.first);
        }
        auto text = std::make_shared<PageText>();
        if (src.bytes && job.second >= 0 && job.second < src.sheets.size()) {
            auto& file = files[job.first];
            if (!file || file->bytes() != src.bytes) {
                file = std::make_shared<File>();
                file->open(src.bytes, src.password);
            }
            *text = textOfPage(*file, src.sheets[job.second], &stop_);
            file->keepOnly(6'000'000);
        }
        if (!stop_) emit ready(job.first, job.second, text);
    }
}
}  // namespace pdf
