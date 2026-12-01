# Handwritten symbols from HWRT (ODbL), UJI pen characters 2 (CC BY 4.0), Pendigits (CC BY 4.0) and EMNIST (NIST):
# each as a list of polylines in a box of height or width 1.
import csv, json, gzip, os, pickle, re, sys, random
import numpy as np
from concurrent.futures import ProcessPoolExecutor
D = os.environ.get("READER_DATA", os.path.dirname(os.path.abspath(__file__))).replace(chr(92), "/") + "/"
random.seed(1)
HW = {}
for c in "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ": HW[c] = c
for c in "alpha beta gamma delta theta lambda mu pi rho sigma tau phi omega Delta Sigma Omega Gamma Phi infty int pm times div cdot leq geq neq sum prod partial approx epsilon varphi Pi".split(): HW["\\" + c] = "\\" + c
HW.update({"\\varepsilon": "\\epsilon", "\\leqslant": "\\leq", "\\geqslant": "\\geq", "\\rightarrow": "\\to", "\\longrightarrow": "\\to", "<": "<", ">": ">", "-": "-", "+": "+", "/": "/", "[": "[", "]": "]", "|": "|", "\\{": "\\{", "\\}": "\\}", "\\%": "\\%", "\\sqrt{}": "\\sqrt", "\\degree": "\\degree", "\\circ": "\\degree", "\\ast": "*", "\\prime": "'", "\\mid": "|", "\\$": "\\$", "\\pounds": "£"})
MOST = 1400

def tidy(strokes):
    out = []
    for s in strokes:
        s = np.asarray(s, np.float32)
        if len(s) == 0: continue
        keep = [0]
        for i in range(1, len(s)):
            if np.abs(s[i] - s[keep[-1]]).max() > 0: keep.append(i)
        out.append(s[keep])
    if not out: return None
    a = np.concatenate(out)
    lo, hi = a.min(0), a.max(0)
    size = float(max(hi - lo))
    if size < 1: return None
    res = []
    for s in out:
        s = (s - lo) / size
        # fewer points: those that matter (Douglas-Peucker)
        res.append(dp(s, .012).astype(np.float32))
    n = sum(len(s) for s in res)
    if n > 160 or len(res) > 7: return None
    return res

def dp(s, eps):
    if len(s) < 3: return s
    a, b = s[0], s[-1]
    d = b - a
    L = np.hypot(*d)
    if L < 1e-9: dist = np.hypot(*(s - a).T)
    else: dist = np.abs(d[0] * (s[:, 1] - a[1]) - d[1] * (s[:, 0] - a[0])) / L
    i = int(dist.argmax())
    if dist[i] < eps: return np.stack([a, b])
    return np.concatenate([dp(s[:i + 1], eps)[:-1], dp(s[i:], eps)])

def hwrt():
    out, test = {}, {}
    csv.field_size_limit(10 ** 8)
    ids = {}
    for r in csv.DictReader(open(D + "hwrt/symbols.csv", encoding="utf8"), delimiter=";", quotechar="'"):
        if r["latex"] in HW: ids[r["symbol_id"]] = HW[r["latex"]]
    for name, into in (("train", out), ("test", test)):
        n = 0
        for r in csv.DictReader(open(D + "hwrt/%s-data.csv" % name, encoding="utf8"), delimiter=";", quotechar="'"):
            c = ids.get(r["symbol_id"])
            if c is None or len(into.get(c, [])) >= MOST: continue
            try: st = [[(p["x"], p["y"]) for p in s] for s in json.loads(r["data"])]
            except Exception: continue
            st = [s for s in st if s]
            g = tidy(st)
            # single dots somewhere are slips of the pen
            if g and len(g) > 1 and c not in ("i", "j", "!", "\\div", "\\%", "\\sum", "\\infty"):
                big = [s for s in g if np.ptp(s, axis=0).max() > .06]
                if big and len(big) < len(g): g = tidy([s * 1000 for s in big])
            if g: into.setdefault(c, []).append(g)
    return out, test

def uji():
    out, test = {}, {}
    cur, left, st, who = None, 0, [], ""
    for l in open(D + "uji/ujipenchars2.txt", encoding="latin1"):
        p = l.split()
        if not p: continue
        if p[0] == "WORD": cur, who, st = p[1], p[2], []
        elif p[0] == "NUMSTROKES": left = int(p[1])
        elif p[0] == "POINTS":
            v = np.array(p[3:], np.float32).reshape(-1, 2)
            st.append(v); left -= 1
            if left == 0 and cur:
                c = {"%": "\\%", "$": "\\$"}.get(cur, cur)
                if len(c) == 1 and (c.isascii() or c == "€") or c in ("\\%", "\\$"):
                    if c in "\"#&':;?@_`~": continue
                    g = tidy(st)
                    if g: (test if who.startswith("tst") and c.isdigit() is False and random.random() < .15 else out).setdefault(c, []).append(g)
    return out, test

def pendigits():
    out, test = {}, {}
    for f, into in (("orig.tra", out), ("orig.tes", test)):
        c, st, cur = None, [], None
        def done():
            if c is not None and st:
                g = tidy([[(x, -y) for x, y in s] for s in st])
                if g: into.setdefault(c, []).append(g)
        for l in open(D + "pendigits/" + f, encoding="latin1"):
            l = l.strip()
            if l.startswith(".SEGMENT"):
                done(); c = re.search(r'"(\d)"', l).group(1); st = []; cur = None
            elif l == ".PEN_DOWN": cur = []; st.append(cur)
            elif l == ".PEN_UP": cur = None
            elif l and l[0] != "." and cur is not None:
                x, y = l.split()[:2]; cur.append((int(x), int(y)))
        done()
    for c in out: random.shuffle(out[c]); out[c] = out[c][:MOST]
    for c in test: test[c] = test[c][:80]
    return out, test

def trace(img):
    """An image's lines, one pixel thin, as polylines."""
    import cv2
    from skimage.morphology import skeletonize
    big = cv2.GaussianBlur(cv2.resize(img, (112, 112), interpolation=cv2.INTER_CUBIC), (0, 0), 1.6)
    sk = skeletonize(big > 110)
    ys, xs = np.nonzero(sk)
    pts = set(zip(xs.tolist(), ys.tolist()))
    if len(pts) < 8: return None
    def nb(p): return [(p[0] + dx, p[1] + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)) if (p[0] + dx, p[1] + dy) in pts]
    deg = {p: len(nb(p)) for p in pts}
    used, lines = set(), []
    starts = [p for p in pts if deg[p] != 2] or [next(iter(pts))]
    def walk(p, q):
        line = [p, q]; used.add((p, q)); used.add((q, p))
        while deg[q] == 2:
            n = [r for r in nb(q) if r != p and (q, r) not in used]
            if not n: break
            p, q = q, n[0]
            line.append(q); used.add((p, q)); used.add((q, p))
        return line
    for s in starts:
        for q in nb(s):
            if (s, q) not in used: lines.append(walk(s, q))
    seen = {p for l in lines for p in l}
    for p in pts:
        if p not in seen and deg[p] == 2:
            l = walk(p, nb(p)[0]); lines.append(l); seen.update(l)
    lines = [l for l in lines if len(l) > 3]
    if not lines: return None
    sm = []
    for l in lines:
        a = np.array(l, np.float32)
        if len(a) > 8:
            k = np.ones(5) / 5
            b = a.copy()
            for j in (0, 1): b[2:-2, j] = np.convolve(a[:, j], k, "valid")
            a = b
        sm.append(a)
    g = tidy(sm)
    return g

def one(a): return trace(a[1]), a[0]

def emnist(pool):
    f = D + "emnist/gzip/emnist-byclass-train-"
    im = np.frombuffer(gzip.open(f + "images-idx3-ubyte.gz").read(), np.uint8, offset=16).reshape(-1, 28, 28).transpose(0, 2, 1)
    lb = np.frombuffer(gzip.open(f + "labels-idx1-ubyte.gz").read(), np.uint8, offset=8)
    names = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
    rng = np.random.default_rng(3)
    jobs = []
    for k, c in enumerate(names):
        idx = np.nonzero(lb == k)[0]
        rng.shuffle(idx)
        for i in idx[:900 if c.isdigit() else 700 if c.islower() else 400]: jobs.append((c, im[i]))
    out, test = {}, {}
    for n, (g, c) in enumerate(pool.map(one, jobs, chunksize=200)):
        if g: (test if n % 25 == 0 else out).setdefault(c, []).append(g)
    return out, test

if __name__ == "__main__":
    allg, allt = {}, {}
    with ProcessPoolExecutor(16) as pool:
        for name, (g, t) in (("hwrt", hwrt()), ("uji", uji()), ("pen", pendigits()), ("emnist", emnist(pool))):
            print(name, sum(map(len, g.values())), sum(map(len, t.values())), flush=True)
            for c, l in g.items(): allg.setdefault(c, []).extend(l)
            for c, l in t.items(): allt.setdefault(c, []).extend(l)
    print({c: len(l) for c, l in sorted(allg.items())})
    pickle.dump((allg, allt), open(D + "glyphs.pkl", "wb"), protocol=4)
