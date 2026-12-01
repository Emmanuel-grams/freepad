# Formulas, made up: written by hand out of single symbols, or printed.
import pickle, random, math, os
import numpy as np, cv2
from PIL import Image, ImageDraw, ImageFont
D = os.environ.get("READER_DATA", os.path.dirname(os.path.abspath(__file__))).replace(chr(92), "/") + "/"
R = random

FUNCS = "sin cos tan cot sec csc ln log exp arcsin arccos arctan sinh cosh tanh lim max min".split()
TOK = ["<pad>", "<s>", "</s>", "{", "}", "^", "_", "\\frac", "\\sqrt", "\\root", "\\caret"] + list("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") + \
      ["\\" + g for g in "alpha beta gamma delta epsilon theta lambda mu pi rho sigma tau phi omega Delta Sigma Omega Gamma Phi Pi".split()] + \
      list("+-=<>()[]|/*!,.':;?") + ["\\{", "\\}", "\\%", "\\times", "\\div", "\\cdot", "\\pm", "\\leq", "\\geq", "\\neq", "\\approx", "\\infty", "\\to", "\\degree", "\\partial", "\\int", "\\sum", "\\prod", "\\$", "€", "£"] + ["\\" + f for f in FUNCS]
IDX = {t: i for i, t in enumerate(TOK)}
UNI = {"\\$": "$", "-": "−", "\\times": "×", "\\div": "÷", "\\cdot": "·", "\\pm": "±", "\\leq": "≤", "\\geq": "≥", "\\neq": "≠", "\\approx": "≈", "\\infty": "∞", "\\to": "→", "\\degree": "°", "\\partial": "∂", "\\int": "∫", "\\sum": "∑", "\\prod": "∏", "\\{": "{", "\\}": "}", "\\%": "%", "\\caret": "^", "'": "′",
       "\\alpha": "α", "\\beta": "β", "\\gamma": "γ", "\\delta": "δ", "\\epsilon": "ε", "\\theta": "θ", "\\lambda": "λ", "\\mu": "μ", "\\pi": "π", "\\rho": "ρ", "\\sigma": "σ", "\\tau": "τ", "\\phi": "φ", "\\omega": "ω", "\\Delta": "Δ", "\\Sigma": "Σ", "\\Omega": "Ω", "\\Gamma": "Γ", "\\Phi": "Φ", "\\Pi": "Π"}

# ------------------------------------------------------------------ what is written
def S(t): return ("s", t)
def row(*a): return ("row", [x for x in a if x is not None])
def word(s): return ("row", [S(c) for c in s])
def toks(n):
    k = n[0]
    if k == "s": return [n[1]]
    if k == "row": return [t for x in n[1] for t in toks(x)]
    g = lambda x: ["{"] + toks(x) + ["}"]
    if k == "frac": return ["\\frac"] + g(n[1]) + g(n[2])
    if k == "sup": return toks(n[1]) + ["^"] + g(n[2])
    if k == "sub": return toks(n[1]) + ["_"] + g(n[2])
    if k == "subsup": return toks(n[1]) + ["_"] + g(n[2]) + ["^"] + g(n[3])
    if k == "sqrt": return ["\\sqrt"] + g(n[1])
    if k == "root": return ["\\root"] + g(n[1]) + g(n[2])
    if k == "fn": return ["\\" + n[1]]
    if k == "up": return list(n[1])
    if k == "paren": return [n[1]] + toks(n[3]) + [n[2]]
    if k == "lim": return ["\\lim", "_"] + g(n[1])
    raise ValueError(k)

VARS = "xxxxxxxxyyyztnabcuvmkpqrsxxy"
def num(big=False):
    r = R.random()
    if r < .55: return word(str(R.randint(0, 9)))
    if r < .82: return word(str(R.randint(10, 99)))
    if r < .9: return word(str(R.randint(100, 99999 if big else 999)))
    s = "%.*f" % (R.choice([1, 1, 2, 2, 3]), R.uniform(0, R.choice([1, 10, 100])))
    if R.random() < .12: s = s.replace(".", ",")
    return word(s)
def var():
    r = R.random()
    if r < .72: return S(R.choice(VARS))
    if r < .84: return S(R.choice(["\\alpha", "\\beta", "\\theta", "\\pi", "\\lambda", "\\mu", "\\omega", "\\phi", "\\sigma", "\\gamma", "\\delta", "\\epsilon", "\\rho", "\\tau", "\\Delta", "\\Omega", "\\Sigma", "\\Phi", "\\Gamma", "\\Pi"]))
    if r < .95: return S(R.choice("ABCDEFGHIJKLMNOPQRSTUVWXYZ"))
    if r < .985: return ("sub", S(R.choice("xyzabcvtpqnTVPEAFGXR")), word(R.choice(["0", "1", "2", "3", "n", "k", "i", "n", "a", "b", "m", "ab", "12", "xy", "max", "4", "5", "j"])))
    return S(R.choice("abcdefghijklmnopqrstuvwxyz"))
def paren(x):
    r = R.random()
    if r < .86: return ("paren", "(", ")", x)
    if r < .95: return ("paren", "[", "]", x)
    return ("paren", "\\{", "\\}", x)
def mulop(): return S(R.choice(["\\cdot", "\\cdot", "\\times", "\\times", "*", "/", "\\div"]))
def atom(d):
    r = R.random()
    if d <= 0: return num() if r < .5 else var()
    if r < .27: return num()
    if r < .5: return var()
    if r < .64: return ("sup", R.choice([var, var, var, num])() if R.random() < .85 else paren(expr(d - 1)), power(d))
    if r < .75: return ("frac", expr(d - 1, 2), expr(d - 1, 2)) if R.random() < .6 else ("frac", num() if R.random() < .7 else var(), num() if R.random() < .7 else var())
    if r < .82: return ("sqrt", expr(d - 1, 2)) if R.random() < .88 else ("root", word(R.choice("3345n")), expr(d - 1, 2))
    if r < .92: return func(d)
    if r < .97: return paren(expr(d - 1))
    if r < .99: return ("paren", "|", "|", expr(d - 1, 2))
    return row(R.choice([var, num])(), S("!"))
def power(d):
    r = R.random()
    if r < .62: return word(R.choice(["2", "2", "2", "2", "3", "3", "4", "5", "6", "n", "x", "k", "10"]))
    if r < .75: return row(S("-"), word(R.choice(["1", "1", "2", "x", "3", "n", "t"])))
    if r < .83: return ("frac", word(R.choice("123")), word(R.choice("2345")))
    return expr(d - 1, 2)
def func(d):
    f = R.choice(["sin", "cos", "tan", "ln", "log", "sin", "cos", "ln", "exp", "arctan", "arcsin", "arccos", "cot", "sec", "csc", "sinh", "cosh", "tanh"])
    head = ("fn", f)
    if f == "log" and R.random() < .4: head = ("sub", head, word(R.choice(["2", "10", "3", "a", "b", "5"])))
    elif f in ("sin", "cos", "tan") and R.random() < .2: head = ("sup", head, word(R.choice(["2", "2", "3"])))
    r = R.random()
    if r < .62: return row(head, ("paren", "(", ")", expr(d - 1, 2)))
    if r < .75 and f in ("sin", "cos", "tan"):
        a = row(word(R.choice(["30", "45", "60", "90", "120"])), S("\\degree"))
        return row(head, ("paren", "(", ")", a) if R.random() < .5 else a)
    return row(head, R.choice([var, lambda: row(num(), var())])())
def term(d):
    r = R.random()
    if r < .45: return atom(d)
    if r < .72: return row(num(), R.choice([var, lambda: atom(d)])() if R.random() < .6 else ("sup", var(), power(0)))
    if r < .86: return row(atom(d), mulop(), atom(d))
    if r < .95: return row(var(), atom(d) if R.random() < .5 else var())
    return row(num(), S("\\%"))
def expr(d, most=4):
    n = min(most, R.choice([1, 1, 1, 2, 2, 2, 3, 3, 4]))
    out = []
    if R.random() < .12: out.append(S("-"))
    for i in range(n):
        if i: out.append(S(R.choice(["+", "+", "+", "-", "-", "-", "\\pm"] if R.random() < .25 else ["+", "-"])))
        out.append(term(d))
    return row(*out)
REL = ["=", "=", "=", "=", "=", "=", "<", ">", "\\leq", "\\geq", "\\neq", "\\approx"]
def poly():
    v = S(R.choice("xxxxxyztn"))
    n = R.choice([1, 2, 2, 2, 3, 4])
    out = []
    for k in range(n, -1, -1):
        if k < n and R.random() < .25: continue
        if out: out.append(S(R.choice("+-")))
        elif R.random() < .1: out.append(S("-"))
        if k == 0: out.append(num())
        else:
            if R.random() < .65: out.append(num())
            out.append(v if k == 1 else ("sup", v, word(str(k))))
    return row(*out)
def integral(d):
    s = S("\\int")
    if R.random() < .5:
        lim = lambda: word(R.choice(["0", "1", "2", "a", "b", "3", "5", "10", "-1", "e"])) if R.random() < .75 else R.choice([S("\\pi"), S("\\infty"), row(S("-"), S("\\infty")), ("frac", S("\\pi"), word("2"))])
        s = ("subsup", s, lim(), lim())
    v = R.choice("xxxxxtyu")
    body = expr(d, 2) if R.random() < .7 else poly()
    if R.random() < .25: body = paren(body)
    return row(s, body, S("d"), S(v))
def bigop(d):
    k = R.choice("kkinj")
    return row(("subsup", S(R.choice(["\\sum", "\\sum", "\\prod"])), row(S(k), S("="), word(R.choice(["0", "1", "1", "1", "2"]))), R.choice([lambda: S("n"), lambda: S("\\infty"), num])()), atom(d) if R.random() < .6 else expr(d - 1, 2))
def limit(d):
    to = R.choice([lambda: word(R.choice(["0", "0", "0", "1", "2", "a"])), lambda: S("\\infty"), lambda: row(S("-"), S("\\infty")), lambda: row(word("0"), S("+"))])
    return row(("lim", row(S(R.choice("xxxxnth")), S("\\to"), to())), ("frac", expr(d - 1, 2), expr(d - 1, 2)) if R.random() < .5 else expr(d, 2))
def deriv(d):
    v = R.choice("xxxxtyu")
    r = R.random()
    if r < .5: return row(("frac", S("d"), row(S("d"), S(v))), paren(expr(d - 1, 2)) if R.random() < .6 else atom(d))
    if r < .75: return row(("frac", row(S("d"), S(R.choice("yfus"))), row(S("d"), S(v))), S("="), expr(d, 2))
    if r < .9: return row(S(R.choice("fgyu")), S("'"), ("paren", "(", ")", S(v)), S("="), expr(d, 2))
    return row(("frac", row(("sup", S("d"), word("2")), S("y")), row(S("d"), ("sup", S(v), word("2")))), S(R.choice("+=")), expr(d, 2))
UNITS = "km m cm mm kg g h min s mph km/h m/s L ml lb ft in mi".split()
def money(x): return row(S(R.choice(["\\$", "\\$", "€", "£"])), x) if R.random() < .6 else row(x, S("€"))
def arith():
    if R.random() < .07: return row(num(), S("\\%"), ("up", "of"), num(True), S("=") if R.random() < .6 else None)
    n = R.choice([2, 2, 2, 3, 3, 4, 5])
    out = []
    for i in range(n):
        if i: out.append(S(R.choice(["+", "+", "-", "-", "\\times", "\\times", "*", "\\div", "/", "\\cdot"])))
        x = num(True)
        r = R.random()
        if r < .05: x = word(format(R.randint(1000, 99999), ","))
        elif r < .16: x = money(num(True))
        elif r < .22: x = row(x, ("up", R.choice(UNITS)))
        if R.random() < .08: x = row(x, S("\\%"))
        if R.random() < .1: x = ("paren", "(", ")", row(num(), S(R.choice("+-")), num()))
        if R.random() < .08: x = ("sup", x, word(R.choice("234")))
        if R.random() < .08: x = ("frac", num(), num())
        if R.random() < .05: x = ("sqrt", num(True))
        out.append(x)
    if R.random() < .6: out.append(S("="))
    if R.random() < .1: out += [num(True)]
    return row(*out)
def fdef(): return row(S(R.choice("fghy")), ("paren", "(", ")", S(R.choice("xxxt"))), S("="), R.choice([poly, lambda: expr(2, 3)])())
def listing(): return row(S(R.choice("fgFPx")), paren(row(var(), *[y for _ in range(R.choice([1, 1, 2])) for y in (S(","), R.choice([var, num])())])), S("="), expr(1, 2)) if R.random() < .6 else row(*[y for k in range(R.choice([2, 3])) for y in ((S(","),) if k else ()) + (R.choice([var, num])(),)])
def indices():
    v = R.choice("xyzabe")
    return row(*[y for k in range(R.choice([2, 3, 3, 4])) for y in ((S(R.choice("++-")),) if k else ()) + (("subsup", S(v), word(str(k + 1)), word("2")) if R.random() < .4 else ("sub", S(v), word(str(k + 1))),)], S("="), R.choice([num, var])())
def junk():
    out = []
    for _ in range(R.randint(1, 10)):
        r = R.random()
        t = R.choice([x for x in TOK[11:] if x[1:] not in FUNCS])
        out.append(("sup", S(R.choice(VARS)), S(R.choice(TOK[11:40]))) if r < .08 else ("sub", S(R.choice(VARS)), S(R.choice(TOK[11:40]))) if r < .14 else S(t))
    return row(*out)
def system(): return row(R.choice([poly, lambda: row(num(), S("x"), S(R.choice("+-")), num(), S("y"))])(), S("="), num())
def problem():
    r = R.random()
    if r < .2: return arith()
    if r < .33: return row(poly(), S("="), R.choice([lambda: word("0"), num, poly])())
    if r < .47: return row(expr(2, 3), S(R.choice(REL)), expr(1, 2))
    if r < .62: return expr(R.choice([1, 2, 2, 3]))
    if r < .68: return integral(R.choice([1, 2]))
    if r < .72: return limit(2)
    if r < .76: return deriv(2)
    if r < .79: return bigop(2)
    if r < .83: return fdef()
    if r < .86: return system()
    if r < .89: return func(2)
    if r < .91: return row(S(R.choice("abxykmn")), S("="), R.choice([num, lambda: expr(2, 2)])())
    if r < .915: return ("frac", expr(2, 3), expr(2, 3))
    if r < .925: return listing()
    if r < .935: return indices()
    if r < .945: return row(S(R.choice("yfxgu")), S("'"), S("="), expr(1, 3))
    if r < .95: return row(atom(2), S("="))
    if r < .96: return row(num(), ("up", R.choice(UNITS)), ("up", "in"), ("up", R.choice(UNITS)))
    return junk()

# typed in one line: x^2, sqrt(2), 3/4
def typed(n):
    k = n[0]
    if k == "s": return [n[1]]
    if k == "row": return [t for x in n[1] for t in typed(x)]
    def group(x):
        t = typed(x)
        return t if len(t) == 1 or (x[0] == "paren") or (all(len(c) == 1 and (c.isdigit() or c == ".") for c in t)) else ["("] + t + [")"]
    if k == "frac": return group(n[1]) + ["/"] + group(n[2])
    if k == "sup": return typed(n[1]) + ["\\caret"] + group(n[2])
    if k in ("sub",): return typed(n[1]) + ["_"] + typed(n[2]) if False else typed(n[1]) + typed(n[2])
    if k == "subsup": return typed(n[1]) + typed(n[2]) + typed(n[3])
    if k == "sqrt": return list("sqrt") + ["("] + typed(n[1]) + [")"]
    if k == "root": return list("root") + ["("] + typed(n[2]) + [",", ] + typed(n[1]) + [")"]
    if k == "fn": return ["\\" + n[1]]
    if k == "up": return list(n[1])
    if k == "paren": return [n[1]] + typed(n[3]) + [n[2]]
    if k == "lim": return ["\\lim"] + typed(n[1])
def has(n, kinds):
    if n[0] in kinds: return True
    return any(has(x, kinds) for x in (n[1] if n[0] == "row" else [y for y in n[1:] if isinstance(y, tuple)]))

# ------------------------------------------------------------------ boxes: width, up, down, what is drawn
class Box:
    __slots__ = ("w", "up", "down", "it")
    def __init__(s, w=0, up=0, down=0, it=None): s.w, s.up, s.down, s.it = w, up, down, it or []
    def put(s, b, x, y): s.it += [(k, px + x, py + y, d) for k, px, py, d in b.it]

# ------------------------------------------------------------------ by hand
GL = None
def glyphs():
    global GL
    if GL is None: GL = pickle.load(open(D + "glyphs.pkl", "rb"))
    return GL
DESC = set("gjpqy")
SMALL = set("acemnorsuvwxz") | {"\\alpha", "\\epsilon", "\\pi", "\\sigma", "\\omega", "\\tau"}
TALL = {"\\beta", "\\theta", "\\lambda", "\\delta", "\\Delta", "\\Omega", "\\Gamma", "\\Phi", "\\Pi", "\\Sigma", "\\partial"}
MID = {"+": (.5, -.3), "-": (.5, -.3), "\\times": (.4, -.28), "\\div": (.48, -.3), "\\cdot": (.1, -.3), "\\pm": (.55, -.28), "<": (.45, -.3), ">": (.45, -.3), "\\leq": (.5, -.25), "\\geq": (.5, -.25), "\\neq": (.5, -.3), "\\approx": (.5, -.3), "\\infty": (.6, -.28), "\\to": (.7, -.3), "*": (.35, -.35)}
class Hand:
    def __init__(s, test=False):
        s.g = glyphs()[1 if test else 0]
        s.all = glyphs()[0]
        s.same = {}
        s.keep = R.random() * .8
        s.gap = R.choice([R.uniform(.0, .12), R.uniform(.02, .22), R.uniform(.1, .5)])
        s.op = R.choice([.1, .25, .55])
        s.tiltx = R.random() < .3
        s.curlx = R.random() < .35
        s.warp = R.choice([0, .02, .04])
        s.wob = R.uniform(.0, .09)
        s.sizes = R.uniform(.03, .16)
        s.rot = R.uniform(0, .12)
        s.slant = R.gauss(.03, .17)
        s.sq = R.uniform(.8, 1.15)
    def sample(s, t):
        if t in s.same and R.random() < s.keep: return s.same[t]
        l = s.g.get(t) or s.all.get(t)
        if not l:
            l = [[np.array([[0, 0], [.02, .02]], np.float32)]]
        g = R.choice(l)
        s.same[t] = g
        return g
    def place(s, g, h, w=None, wide=False):
        """strokes with height h (or width w), lower left corner at 0,0 (y grows downward, so from -h to 0)"""
        a = np.concatenate(g)
        lo, hi = a.min(0), a.max(0)
        size = np.maximum(hi - lo, 1e-3)
        th = R.gauss(0, s.rot)
        c, sn = math.cos(th), math.sin(th)
        out = []
        kx = ky = (h / size[1]) if not wide else (w / size[0])
        if not wide and size[0] * kx > 1.6 * h: kx = 1.6 * h / size[0]
        kx *= s.sq * R.uniform(.82, 1.22)
        mid = (lo + hi) / 2
        for q in g:
            p = (q - mid) * (kx, ky)
            p = np.stack([p[:, 0] * c - p[:, 1] * sn - s.slant * p[:, 1], p[:, 0] * sn + p[:, 1] * c], 1)
            if s.warp:
                a1, a2, f1, f2 = R.uniform(0, 6.3), R.uniform(0, 6.3), R.uniform(2, 7), R.uniform(2, 7)
                p = p + s.warp * np.stack([np.sin(f1 * p[:, 1] + a1), np.sin(f2 * p[:, 0] + a2)], 1)
            out.append(p)
        a = np.concatenate(out)
        lo, hi = a.min(0), a.max(0)
        out = [p - (lo[0], hi[1]) for p in out]
        return Box(float(hi[0] - lo[0]), float(hi[1] - lo[1]), 0, [("h", 0, 0, q) for q in out])
    def sym(s, t):
        j = 1 + R.gauss(0, s.sizes)
        j = min(1.4, max(.65, j))
        if t == "x" and s.curlx and R.random() < .85:  # two arcs, back to back
            h = .5 * j; w = h * R.uniform(.28, .5)
            u = np.linspace(-1, 1, 11)
            bow = R.uniform(.5, 1.0)
            l = np.stack([w * (1 - bow * u * u) - R.uniform(0, .04), h * (u - 1) / 2], 1)
            r = np.stack([w * (1 + bow * u * u) + R.uniform(0, .04), h * (u - 1) / 2], 1)
            if R.random() < .4: l = np.concatenate([[[l[0, 0] - .05, l[0, 1] + .06]], l])
            if R.random() < .4: r = np.concatenate([r, [[r[-1, 0] + .05, r[-1, 1] - .06]]])
            return s.place([l.astype(np.float32), r.astype(np.float32)], h)
        if t == "=":
            b = Box()
            w = .5 * j * R.uniform(.8, 1.2)
            for y in (-.39, -.21):
                g = s.place(s.sample("-"), 0, w * R.uniform(.85, 1.15), True)
                b.put(g, R.uniform(-.04, .04), y + R.uniform(-.03, .03)); b.w = max(b.w, g.w)
            b.up, b.down = .48, -.15
            return b
        if t in (".", "\\cdot"):
            y = -.02 if t == "." else -.3
            k = R.uniform(.0, .06)
            p = np.array([[0, 0], [k, R.uniform(-.03, .03)]], np.float32)
            return Box(.08, .08 - y, 0, [("h", .03, y, p)])
        if t == ":":
            b = Box(.08, .45, 0)
            for y in (-.08, -.4): b.it.append(("h", .03, y, np.array([[0, 0], [R.uniform(0, .05), 0]], np.float32)))
            return b
        if t in ("!", "?", ";"):
            if t != "!": return s.sym(".")
        if t == ",":
            b = s.place(s.sample(","), .2 * j); b.it = [(k, x, y + .13, d) for k, x, y, d in b.it]; b.down = .13; b.up = .08
            return b
        if t == "'":
            b = s.place(s.sample("'"), .22 * j); b.it = [(k, x, y - .55, d) for k, x, y, d in b.it]; b.up = .78
            return b
        if t == "\\degree":
            b = s.place(s.sample(t), .2 * j); b.it = [(k, x, y - .5, d) for k, x, y, d in b.it]; b.up = .72
            return b
        if t in MID:
            w, mid = MID[t]
            b = s.place(s.sample(t), 0, w * j, True)
            if b.up > .75:
                k = .75 / b.up
                b = Box(b.w * k, .75, 0, [(q, x * k, y * k, d * k) for q, x, y, d in b.it])
            sh = mid + b.up / 2
            b.it = [(k, x, y + sh, d) for k, x, y, d in b.it]; b.up, b.down = b.up - sh, sh
            return b
        if t in "()[]|/" or t in ("\\{", "\\}"):
            return s.tall(t, .75, .12)
        if t == "\\int": return s.tall(t, 1.0, .35)
        if t in ("\\sum", "\\prod"): return s.tall(t, .85, .2)
        if t == "\\caret":
            p = np.array([[0, .2], [.15, 0], [.3, .22]], np.float32) * R.uniform(.7, 1.2)
            return Box(.32, .75, 0, [("h", 0, -.75, p)])
        if len(t) == 1 and t in DESC or t in ("\\mu", "\\rho", "\\gamma", "\\phi"):
            h = .74 * j
            b = s.place(s.sample(t), h); sh = .25 * j
            b.it = [(k, x, y + sh, d) for k, x, y, d in b.it]; b.up, b.down = h - sh, sh
            return b
        h = (.48 if t in SMALL else .72) * j
        if t == "f" and R.random() < .5:
            b = s.place(s.sample(t), .9 * j); b.it = [(k, x, y + .18, d) for k, x, y, d in b.it]; b.down = .18; b.up = .72
            return b
        return s.place(s.sample(t), h)
    def tall(s, t, up, down):
        h = (up + down) * R.uniform(.92, 1.12)
        g = s.sample(t)
        b = s.place(g, h)
        most = {"\\int": .55, "\\sum": .9, "\\prod": .9, "/": .5}.get(t, .16 + .12 * h)
        if b.w > most: b = Box(most, b.up, 0, [(k, x * most / b.w, y, d * (most / b.w, 1)) for k, x, y, d in b.it])
        b.it = [(k, x, y + down, d) for k, x, y, d in b.it]; b.up, b.down = h - down, down
        return b
    def line(s, w):
        n = max(2, int(w * 3))
        xs = np.linspace(0, w, n + 1)
        ys = np.cumsum(np.random.normal(0, .012, n + 1)) + xs * R.gauss(0, .02)
        return Box(w, .02, .02, [("h", 0, 0, np.stack([xs, ys - ys.mean()], 1).astype(np.float32))])
    def radical(s, b):
        pad = R.uniform(.04, .12)
        top = -b.up - pad - .04
        bot = max(b.down, .02) + R.uniform(-.05, .06)
        hook = R.uniform(.2, .4)
        w = hook + b.w + R.uniform(0, .18)
        p = [[-.12 * R.random(), -.2 * R.random() - .05], [hook * .35, bot - (bot - top) * R.uniform(.25, .45)] if R.random() < .6 else [hook * .2, bot - .25], [hook * .55, bot], [hook * .95, top], [w, top + R.gauss(0, .03)]]
        if R.random() < .4: p.append([w, top + R.uniform(.03, .15)])
        it = [("h", 0, 0, np.array(p, np.float32))]
        out = Box(w + .05, -top + .02, max(b.down, bot, 0), it)
        out.put(b, hook + R.uniform(0, .06), 0)
        return out, hook
    def fn(s, name):
        b = Box()
        for c in name:
            g = s.sym(c)
            b.put(g, b.w, R.gauss(0, s.wob) * .5); b.w += g.w + R.uniform(.0, .08); b.up = max(b.up, g.up); b.down = max(b.down, g.down)
        return b
    def space(s): return max(0, R.gauss(s.gap, .05))

# ------------------------------------------------------------------ printed
W = "C:/Windows/Fonts/"
K = D + "fonts/"
_fonts = {}
def font(path, px):
    px = max(4, round(px * 2) / 2)
    k = (path, px)
    if k not in _fonts:
        if len(_fonts) > 900: _fonts.clear()
        idx = 1 if path.endswith("cambria.ttc") else 0
        _fonts[k] = ImageFont.truetype(path, px, index=idx)
    return _fonts[k]
_cov = {}
def covers(path, ch):
    if path not in _cov:
        from fontTools.ttLib import TTFont
        f = TTFont(path, fontNumber=1 if path.endswith(".ttc") else -1, lazy=True)
        _cov[path] = set(f.getBestCmap().keys())
        f.close()
    return ord(ch) in _cov[path]
CM = W + "cambria.ttc"
FACES = [  # upright, italic, big operators, weight
    (K + "KaTeX_Main-Regular.ttf", K + "KaTeX_Math-Italic.ttf", K + "KaTeX_Size2-Regular.ttf", 6),
    (K + "latinmodern-math.otf", K + "KaTeX_Math-Italic.ttf", K + "KaTeX_Size2-Regular.ttf", 2),
    (CM, W + "cambriai.ttf", CM, 4), (W + "times.ttf", W + "timesi.ttf", CM, 3), (W + "segoeui.ttf", W + "segoeuii.ttf", CM, 3), (W + "segoeui.ttf", W + "segoeui.ttf", CM, 2),
    (W + "arial.ttf", W + "ariali.ttf", CM, 2), (W + "arial.ttf", W + "arial.ttf", CM, 2), (W + "calibri.ttf", W + "calibrii.ttf", CM, 1), (W + "consola.ttf", W + "consola.ttf", CM, 2), (W + "cour.ttf", W + "couri.ttf", CM, 1),
    (W + "georgia.ttf", W + "georgiai.ttf", CM, 1), (W + "verdana.ttf", W + "verdana.ttf", CM, 1), (W + "tahoma.ttf", W + "tahoma.ttf", CM, 1), (W + "constan.ttf", W + "constani.ttf", CM, 1), (W + "pala.ttf", W + "palai.ttf", CM, 1),
    (W + "trebuc.ttf", W + "trebucit.ttf", CM, 1), (K + "FiraMath.otf", K + "FiraMath.otf", K + "FiraMath.otf", 1), (W + "comic.ttf", W + "comici.ttf", CM, 2), (W + "segoepr.ttf", W + "segoepr.ttf", CM, 1), (W + "segoesc.ttf", W + "segoesc.ttf", CM, 1)]
UNIT = 100.0
class Print:
    def __init__(s):
        f = R.choices(FACES, [x[3] for x in FACES])[0]
        s.up, s.it, s.big = f[:3]
        if R.random() < .06 and s.up.endswith("arial.ttf"): s.up = W + "arialbd.ttf"
        s.hy = R.random()
        s.oper = R.uniform(.16, .28)
        s.same = {}
        s.star = R.random() < .5
    def glyph(s, path, ch, size=1.0):
        if not covers(path, ch):
            path = next((p for p in (s.up, CM, W + "segoeui.ttf", W + "seguisym.ttf") if covers(p, ch)), CM)
        k = (path, ch)
        if k not in s.same:
            f = font(path, UNIT)
            s.same[k] = (f.getlength(ch) / UNIT, f.getbbox(ch, anchor="ls"))
        adv, (x0, y0, x1, y1) = s.same[k]
        # the box is the advance wide, but at least as wide as the ink
        return Box(max(adv, x1 / UNIT) * size, -y0 / UNIT * size, y1 / UNIT * size, [("t", 0, 0, (path, ch, size))])
    def sym(s, t):
        ch = UNI.get(t, t)
        if t == "-" and s.hy < .25: ch = "-" if s.hy < .15 else "–"
        if t == "*" and s.star: ch = "∗" if covers(s.up, "∗") else "*"
        if t == "'" and s.hy < .4: ch = "'"
        if t == "\\cdot" and R.random() < .2: ch = "⋅"
        if len(t) == 1 and t.isalpha(): return s.glyph(s.it, ch)
        if t in ("\\alpha", "\\beta", "\\gamma", "\\delta", "\\epsilon", "\\theta", "\\lambda", "\\mu", "\\pi", "\\rho", "\\sigma", "\\tau", "\\phi", "\\omega"):
            return s.glyph(s.it, ch)
        if t == "\\degree" and R.random() < .45:
            b = s.glyph(CM if not "KaTeX" in s.up else s.up, "∘", .75)
            b.it = [(k, x, y - .34, d) for k, x, y, d in b.it]; b.up += .34; b.down -= .34
            return b
        if t in ("\\int", "\\sum", "\\prod"):
            return s.tall(t, .95 if t == "\\int" else .75, .4 if t == "\\int" else .25)
        b = s.glyph(s.up, ch)
        if t in "+-=<>" or t in ("\\times", "\\div", "\\cdot", "\\pm", "\\leq", "\\geq", "\\neq", "\\approx", "\\to"):
            pad = s.oper * R.uniform(.5, 1.1)
            b.it = [(k, x + pad, y, d) for k, x, y, d in b.it]; b.w += 2 * pad
        return b
    def tall(s, t, up, down):
        ch = UNI.get(t, t)
        path = s.big if t in ("\\int", "\\sum", "\\prod") else s.up
        if t in "()[]|" or t in ("\\{", "\\}"):
            if up + down < 1.25: return s.glyph(s.up, ch)
            path = K + "KaTeX_Size%d-Regular.ttf" % (2 if up + down < 2.1 else 4) if "KaTeX" in s.up else CM
            if t == "|": path = s.up
        b = s.glyph(path, ch)
        h = b.up + b.down
        k = (up + down) / max(h, .1)
        b = s.glyph(path, ch, k) if t != "|" else s.glyph(path, ch, min(k, 2.2))
        sh = down - b.down
        b.it = [(q, x, y + sh, d) for q, x, y, d in b.it]; b.up -= sh; b.down += sh
        if b.w > .75 and t in "()[]":
            f = .6 / b.w
            b = Box(b.w * f, b.up, b.down, [("T", x * f, y, (d[0], d[1], d[2], f)) for q, x, y, d in b.it])
        return b
    def line(s, w): return Box(w, .02, .02, [("r", 0, 0, (w, R.uniform(.035, .06)))])
    def radical(s, b):
        if R.random() < .75:
            return s.surd(b)
        th = R.uniform(.035, .055)
        pad = R.uniform(.06, .14)
        top, bot = -b.up - pad, max(b.down, 0) + R.uniform(.0, .06)
        hook = R.uniform(.42, .6)
        w = hook + b.w + R.uniform(.02, .1)
        p = np.array([[0, -.22 + min(0, top + .7) * 0], [hook * .22, -.3], [hook * .5, bot], [hook * .95, top], [w, top]], np.float32)
        out = Box(w + .04, -top + th, bot, [("p", 0, 0, (p, th))])
        out.put(b, hook, 0)
        return out, hook
    def surd(s, b):
        th = R.uniform(.03, .05)
        pad = R.uniform(.05, .16)
        top, bot = -b.up - pad, max(b.down, 0) + R.uniform(.02, .12)
        h = bot - top
        tex = "KaTeX" in s.up
        path = (s.up if h < 1.15 else K + "KaTeX_Size%d-Regular.ttf" % (1 if h < 1.5 else 2 if h < 2.1 else 3 if h < 2.8 else 4)) if tex else CM
        g = s.glyph(path, "√")
        k = h / max(.1, g.up + g.down)
        # as wide as it is drawn, whatever its height
        squeeze = 1.0 if k < 1.25 else max(.45, 1.2 / k)
        it = [("T", 0, bot - g.down * k, (path, "√", k, squeeze))]
        f = font(path, UNIT); x0, y0, x1, y1 = f.getbbox("√", anchor="ls")
        hook = x1 / UNIT * k * squeeze - .02
        w = hook + b.w + R.uniform(.02, .1)
        it.append(("r", hook - .01, top + th / 2, (w - hook + .01, th)))
        out = Box(w + .04, -top + th, bot, it)
        out.put(b, hook + R.uniform(0, .06), 0)
        return out, hook
    def fn(s, name):
        b = Box()
        for c in name:
            g = s.glyph(s.up, c); b.put(g, b.w, 0); b.w += g.w; b.up = max(b.up, g.up); b.down = max(b.down, g.down)
        return b
    def space(s): return .03

# ------------------------------------------------------------------ how they stand to each other
def scaled(b, k):
    it = []
    for q, x, y, d in b.it:
        if q == "h": d = d * k
        elif q == "t": d = (d[0], d[1], d[2] * k)
        elif q == "T": d = (d[0], d[1], d[2] * k, d[3])
        elif q == "r": d = (d[0] * k, d[1] * max(k, .75))
        elif q == "p": d = (d[0] * k, d[1] * max(k, .75))
        it.append((q, x * k, y * k, d))
    return Box(b.w * k, b.up * k, b.down * k, it)

class Layout:
    def __init__(s, st, hand):
        s.st, s.hand = st, hand
        s.ss = R.uniform(.5, .78) if hand else R.uniform(.6, .75)
        s.display = R.random() < .6
    def box(s, n, depth=0):
        k, st = n[0], s.st
        if k == "s": return st.sym(n[1])
        if k in ("fn", "up"): return st.fn(n[1])
        if k == "row":
            b = Box()
            prev = None
            for x in n[1]:
                g = s.box(x, depth)
                gap = st.space() if prev is not None else 0
                if s.hand:
                    if x[0] == "s" and x[1] in "+-=<>" or prev is not None and prev[0] == "s" and prev[1] in "+-=<>": gap += R.uniform(0, st.op)
                    dy = R.gauss(0, st.wob) * .6
                else:
                    dy = 0
                    if prev is not None and (x[0] == "fn" or prev[0] == "fn" or x == ("s", "d")): gap += R.uniform(.04, .2)
                b.put(g, b.w + gap, dy)
                b.w += gap + g.w; b.up = max(b.up, g.up - dy); b.down = max(b.down, g.down + dy)
                prev = x
            return b
        if k == "frac":
            small = R.uniform(.65, .85) if depth or (not s.hand and not s.display) else R.uniform(.85, 1.0)
            a, c = scaled(s.box(n[1], depth + 1), small), scaled(s.box(n[2], depth + 1), small)
            w = max(a.w, c.w) + R.uniform(.05, .25)
            axis = -.3 if s.hand else -.27
            g1, g2 = (R.uniform(.08, .3), R.uniform(.08, .3)) if s.hand else (R.uniform(.08, .16), R.uniform(.1, .18))
            b = Box(w, 0, 0)
            b.put(st.line(w), 0, axis)
            off = (lambda: R.gauss(0, .06)) if s.hand else (lambda: 0)
            b.put(a, (w - a.w) / 2 + off(), axis - g1 - max(a.down, 0)); b.put(c, (w - c.w) / 2 + off(), axis + g2 + c.up)
            b.up = -axis + g1 + max(a.down, 0) + a.up; b.down = axis + g2 + c.up + c.down
            b.w = w + .06
            return b
        if k in ("sup", "sub", "subsup"):
            base = s.box(n[1], depth)
            big = n[1][0] == "s" and n[1][1] in ("\\sum", "\\prod")
            ss = s.ss * (R.uniform(.9, 1.1) if s.hand else 1)
            sub = scaled(s.box(n[2], depth + 1), ss) if k in ("sub", "subsup") else None
            sup = scaled(s.box(n[-1], depth + 1), ss) if k in ("sup", "subsup") else None
            b = Box(base.w, base.up, base.down, list(base.it))
            if big and sub and sup and (s.display or s.hand):
                w = max(base.w, sub.w, sup.w)
                b = Box(w, base.up, base.down); b.put(base, (w - base.w) / 2, 0)
                y = -base.up - R.uniform(.06, .18) - sup.down
                b.put(sup, (w - sup.w) / 2, y); b.up = -y + sup.up
                y = base.down + R.uniform(.06, .18) + sub.up
                b.put(sub, (w - sub.w) / 2, y); b.down = y + sub.down
                b.w += .05
                return b
            gap = R.uniform(.0, .12) if s.hand else R.uniform(.02, .06)
            w = 0
            if sup:
                rise = max(.36, base.up - .34) if not s.hand else max(.3, base.up - R.uniform(.15, .45))
                if s.hand: rise += R.uniform(-.04, .1)
                b.put(sup, base.w + gap, -rise); b.up = max(b.up, rise + sup.up); w = sup.w
            if sub:
                drop = max(.15, base.down + (.05 if base.down > .2 else .12)) if not s.hand else max(.12, base.down) + R.uniform(.0, .15)
                x = base.w + gap - (.15 if n[1] == ("s", "\\int") else 0)
                b.put(sub, x, drop); b.down = max(b.down, drop + sub.down); w = max(w, sub.w)
            b.w = base.w + gap + w + (.02 if not s.hand else R.uniform(0, .06))
            return b
        if k == "lim":
            a, u = st.fn("lim"), scaled(s.box(n[1], depth + 1), s.ss)
            if not s.display and not s.hand:
                b = Box(a.w + u.w + .05, a.up, u.up + .1, list(a.it)); b.put(u, a.w + .03, .18); b.down = .18 + u.down; return b
            w = max(a.w, u.w)
            b = Box(w + .1, a.up, 0); b.put(a, (w - a.w) / 2, 0)
            y = max(a.down, 0) + R.uniform(.06, .16) + u.up
            b.put(u, (w - u.w) / 2, y); b.down = y + u.down
            return b
        if k == "paren":
            a = s.box(n[3], depth)
            up, down = max(a.up, .6) + .06, max(a.down, .1) + .06
            if s.hand and R.random() < .25: up, down = .75, .15
            l, r = st.tall(n[1], up, down), st.tall(n[2], up, down)
            b = Box(); g = st.space() * .5
            for x in (l, a, r):
                b.put(x, b.w, 0); b.w += x.w + g; b.up = max(b.up, x.up); b.down = max(b.down, x.down)
            return b
        if k == "sqrt": return st.radical(s.box(n[1], depth))[0]
        if k == "root":
            r, hook = st.radical(s.box(n[2], depth))
            i = scaled(s.box(n[1], depth + 1), .5)
            b = Box(); lead = max(0, i.w - hook * .45)
            b.put(r, lead, 0); b.put(i, max(0, hook * .45 - i.w) * R.random(), -max(.3, r.up * .45)); b.w = lead + r.w; b.up = max(r.up, max(.3, r.up * .45) + i.up); b.down = r.down
            return b
        raise ValueError(k)

# ------------------------------------------------------------------ pictures: white on black
def draw_hand(b, em):
    SS = 3
    m = 8
    w, h = int(b.w * em) + 2 * m + 2, int((b.up + b.down) * em) + 2 * m + 2
    if w > 1600 or h > 500: return None
    img = np.zeros((h * SS, w * SS), np.uint8)
    tilt, bend = R.gauss(0, R.choice([.02, .05, .11])), R.gauss(0, .025)
    grow = int(abs(tilt) * w + abs(bend) * w) + 1
    img = np.zeros(((h + 2 * grow) * SS, w * SS), np.uint8)
    th = max(1, int(round(R.uniform(1.1, R.choice([2.4, 2.4, 3.4])) * SS * (em / 34) ** .5)))
    for k, x, y, d in b.it:
        p = (d + (x, y + b.up)) * em + m
        u = p[:, 0] / max(w, 1) - .5
        p = np.stack([p[:, 0], p[:, 1] + grow + tilt * w * u + bend * w * (u * u * 4 - .5)], 1) * SS
        if len(p) < 2 or np.ptp(p, axis=0).max() < th * .5: cv2.circle(img, (int(p[0, 0]), int(p[0, 1])), max(1, int(th * R.uniform(.5, .85))), 255, -1)
        else: cv2.polylines(img, [np.round(p * 8).astype(np.int32)], False, 255, th, cv2.LINE_8, 3)
    # what lies outside is lost, so leave room
    img = cv2.resize(img, (w, h + 2 * grow), interpolation=cv2.INTER_AREA)
    if R.random() < .25: img = cv2.GaussianBlur(img, (0, 0), R.uniform(.3, .8))
    return img
def draw_print(b, em):
    m = 8
    w, h = int(b.w * em) + 2 * m + 2, int((b.up + b.down) * em) + 2 * m + 2
    if w > 1600 or h > 500: return None
    im = Image.new("L", (w, h), 0)
    dr = ImageDraw.Draw(im)
    for k, x, y, d in b.it:
        X, Y = x * em + m, (y + b.up) * em + m
        if k == "t": dr.text((X, Y), d[1], fill=255, font=font(d[0], d[2] * em), anchor="ls")
        elif k == "T":
            f = font(d[0], d[2] * em); x0, y0, x1, y1 = f.getbbox(d[1], anchor="ls")
            g = Image.new("L", (max(1, int(x1 - x0) + 2), max(1, int(y1 - y0) + 2)), 0)
            ImageDraw.Draw(g).text((-x0, -y0), d[1], fill=255, font=f, anchor="ls")
            g = g.resize((max(2, int(g.width * d[3])), g.height), Image.BILINEAR); im.paste(255, (int(X + x0 * d[3]), int(Y + y0)), g)
        elif k == "r":
            t = max(1, d[1] * em)
            dr.rectangle((X, Y - t / 2, X + d[0] * em, Y - t / 2 + max(0, t - 1)), fill=255)
        elif k == "p":
            p, t = d
            q = (p + (x, y + b.up)) * em + m
            SS = 4
            g = np.zeros((h * SS, w * SS), np.uint8)
            cv2.polylines(g, [np.round(q * SS * 8).astype(np.int32)], False, 255, max(1, int(t * em * SS)), cv2.LINE_8, 3)
            g = cv2.resize(g, (w, h), interpolation=cv2.INTER_AREA)
            im.paste(255, (0, 0), Image.fromarray(g))
    a = np.asarray(im).copy()
    r = R.random()
    if r < .12: a = cv2.GaussianBlur(a, (0, 0), R.uniform(.3, .9))
    elif r < .5:  # seen at another size first
        k = R.choice([R.uniform(.3, .6), R.uniform(.34, 1.5)])
        a = cv2.resize(cv2.resize(a, None, fx=k, fy=k, interpolation=cv2.INTER_AREA if k < 1 else cv2.INTER_LINEAR), (a.shape[1], a.shape[0]), interpolation=R.choice([cv2.INTER_LINEAR, cv2.INTER_LINEAR, cv2.INTER_CUBIC]))
    return a
def noise(a):
    r = R.random()
    if r < .3: a = np.clip(a.astype(np.float32) * R.uniform(.55, 1) , 0, 255)
    if r < .2: a = np.clip(a + np.random.normal(0, R.uniform(1, 9), a.shape), 0, 255)
    a = a.astype(np.uint8)
    if .2 < r < .28:
        a = cv2.imdecode(cv2.imencode(".jpg", a, [cv2.IMWRITE_JPEG_QUALITY, R.randint(35, 85)])[1], 0)
    if .3 < r < .4:  # something of the neighbours
        h, w = a.shape
        x = R.choice([0, w - 1]); y0 = R.randint(0, h - 1)
        cv2.line(a, (x, y0), (x + R.randint(-3, 3), min(h - 1, y0 + R.randint(2, 12))), 200, 1)
    return a
MAXW, MAXH = 896, 192
def example(hand=None, test=False):
    while True:
        if hand is None: hand = R.random() < .52
        n = problem()
        if R.random() < .05: n = row(n, S(R.choice(".,,")))
        t = toks(n)
        flat = False
        if not hand and R.random() < .25 and not has(n, ("lim", "subsup")):
            t = typed(n); n = row(*[("fn", x[1:]) if x[1:] in FUNCS else S(x) for x in t]); flat = True
        if len(t) > 92: continue
        st = Hand(test) if hand else Print()
        try: b = Layout(st, hand).box(n)
        except Exception: raise
        if b.w < .05: continue
        em = R.uniform(24, 46)
        # to what can be seen: their corners
        a = draw_hand(b, em) if hand else draw_print(b, em)
        if a is None: continue
        # cut to what is drawn
        ys, xs = np.nonzero(a > 40)
        if len(ys) < 3: continue
        p = [R.randint(2, 10) for _ in range(4)]
        y0, y1, x0, x1 = max(0, ys.min() - p[0]), min(a.shape[0], ys.max() + 1 + p[1]), max(0, xs.min() - p[2]), min(a.shape[1], xs.max() + 1 + p[3])
        a = a[y0:y1, x0:x1]
        k = min(1, MAXW / a.shape[1], MAXH / a.shape[0])
        if k < .55: continue
        if k < 1: a = cv2.resize(a, (max(8, int(a.shape[1] * k)), max(8, int(a.shape[0] * k))), interpolation=cv2.INTER_AREA)
        return noise(a), [1] + [IDX[x] for x in t] + [2]
if __name__ == "__main__":
    import sys, time
    R.seed(int(sys.argv[1]) if len(sys.argv) > 1 else 0); np.random.seed(0)
    t0 = time.time()
    ims = []
    for i in range(48):
        a, t = example(hand=i % 2 == 0)
        c = np.zeros((a.shape[0] + 16, max(a.shape[1], 400)), np.uint8); c[16:, :a.shape[1]] = a
        cv2.putText(c, " ".join(TOK[k] for k in t[1:-1])[:110], (2, 11), cv2.FONT_HERSHEY_SIMPLEX, .32, 150, 1)
        ims.append(c)
    print((time.time() - t0) / 48 * 1000, "ms each; vocabulary", len(TOK))
    cols = [ims[0::2], ims[1::2]]
    H = max(sum(i.shape[0] + 6 for i in c) for c in cols); W_ = [max(i.shape[1] for i in c) for c in cols]
    out = np.zeros((H, sum(W_) + 20), np.uint8)
    x = 0
    for c, w in zip(cols, W_):
        y = 0
        for i in c: out[y:y + i.shape[0], x:x + i.shape[1]] = i; y += i.shape[0] + 6
        x += w + 20
    cv2.imwrite(D + "sample.png", 255 - out)
