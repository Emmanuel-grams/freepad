import sys, os, time, math, random, ctypes
import numpy as np, torch, torch.nn as nn, torch.nn.functional as F
LOW = lambda: ctypes.windll.kernel32.SetPriorityClass(ctypes.c_void_p(-1), 0x4000)  # below normal: the PC stays usable
LOW()
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen
D = os.environ.get("READER_DATA", os.path.dirname(os.path.abspath(__file__))).replace(chr(92), "/") + "/"
torch.backends.cudnn.enabled = False  # it takes seconds to think about each new size
V = len(gen.TOK)
DM, CH, NB = 192, 64, 9

class LN2(nn.Module):
    def __init__(s, c): super().__init__(); s.n = nn.LayerNorm(c, eps=1e-6)
    def forward(s, x): return s.n(x.permute(0, 2, 3, 1)).permute(0, 3, 1, 2)
class Block(nn.Module):
    def __init__(s, c, m=3):
        super().__init__()
        s.dw = nn.Conv2d(c, c, 7, padding=3, groups=c); s.n = nn.LayerNorm(c, eps=1e-6); s.a = nn.Linear(c, c * m); s.b = nn.Linear(c * m, c)
        s.g = nn.Parameter(torch.full((c,), .1))
    def forward(s, x):
        y = s.dw(x).permute(0, 2, 3, 1)
        y = s.b(F.hardswish(s.a(s.n(y)))) * s.g
        return x + y.permute(0, 3, 1, 2)
class Enc(nn.Module):
    def __init__(s):
        super().__init__()
        s.s1 = nn.Conv2d(1, 24, 3, 2, 1); s.s2 = nn.Conv2d(24, CH, 3, 2, 1); s.n0 = LN2(CH)
        s.b1 = nn.ModuleList([Block(CH) for _ in range(2)]); s.n1 = LN2(CH); s.d = nn.Conv2d(CH, DM, 2, 2)
        s.b2 = nn.ModuleList([Block(DM) for _ in range(NB)]); s.n2 = nn.LayerNorm(DM, eps=1e-6)
    def forward(s, x):
        x = s.n0(s.s2(F.hardswish(s.s1(x))))
        for b in s.b1: x = b(x)
        x = s.d(s.n1(x))
        for b in s.b2: x = b(x)
        B, C, H, W = x.shape
        x = s.n2(x.permute(0, 2, 3, 1)) + pos2d(H, W, C, x.device)
        return x.reshape(B, H * W, C)
def pos1(n, c, dev):
    w = torch.exp(torch.arange(0, c, 2, device=dev) * (-math.log(10000.0) / c))
    p = torch.arange(n, device=dev)[:, None] * w[None]
    return torch.cat([p.sin(), p.cos()], 1)
def pos2d(H, W, C, dev):
    return torch.cat([pos1(H, C // 2, dev)[:, None].expand(H, W, C // 2), pos1(W, C // 2, dev)[None].expand(H, W, C // 2)], 2)
class Att(nn.Module):
    def __init__(s, d, h): super().__init__(); s.h = h; s.q, s.k, s.v, s.o = [nn.Linear(d, d) for _ in range(4)]
    def forward(s, x, m, mask=None, causal=False):
        B, N, C = x.shape
        sp = lambda t: t.reshape(B, -1, s.h, C // s.h).transpose(1, 2)
        y = F.scaled_dot_product_attention(sp(s.q(x)), sp(s.k(m)), sp(s.v(m)), attn_mask=mask, is_causal=causal)
        return s.o(y.transpose(1, 2).reshape(B, N, C))
class Layer(nn.Module):
    def __init__(s, d, h):
        super().__init__()
        s.n1, s.n2, s.n3 = [nn.LayerNorm(d, eps=1e-6) for _ in range(3)]
        s.sa, s.ca = Att(d, h), Att(d, h); s.f1, s.f2 = nn.Linear(d, 3 * d), nn.Linear(3 * d, d)
    def forward(s, x, m, mask, dr):
        y = s.n1(x); x = x + F.dropout(s.sa(y, y, None, True), dr, s.training)
        x = x + F.dropout(s.ca(s.n2(x), m, mask), dr, s.training)
        return x + F.dropout(s.f2(F.hardswish(s.f1(s.n3(x)))), dr, s.training)
class Net(nn.Module):
    def __init__(s):
        super().__init__()
        s.enc = Enc(); s.emb = nn.Embedding(V, DM); s.pos = nn.Embedding(100, DM)
        s.dec = nn.ModuleList([Layer(DM, 6) for _ in range(3)]); s.n = nn.LayerNorm(DM, eps=1e-6); s.bias = nn.Parameter(torch.zeros(V))
        nn.init.normal_(s.emb.weight, std=.02); nn.init.normal_(s.pos.weight, std=.02)
    def decode(s, t, m, mask):
        x = s.emb(t) + s.pos(torch.arange(t.shape[1], device=t.device))
        for l in s.dec: x = l(x, m, mask, .05)
        return F.linear(s.n(x), s.emb.weight, s.bias)
    def forward(s, im, size, t):
        m = s.enc(im)
        return s.decode(t, m, mask_of(im, size))
def mask_of(im, size):  # what of the picture is its own, at an eighth
    H, W = im.shape[2] // 8, im.shape[3] // 8
    h, w = (size[:, 0] + 7) // 8, (size[:, 1] + 7) // 8
    ok = (torch.arange(H, device=im.device)[None] < h[:, None])[:, :, None] & (torch.arange(W, device=im.device)[None] < w[:, None])[:, None]
    return ok.reshape(len(im), 1, 1, H * W)

HS = [32, 48, 64, 80, 96, 128, 160, 192]
def bucket(a):
    h, w = a.shape
    return next(x for x in HS if x >= h), (w + 63) // 64 * 64
def collate(l):
    H, W = max(bucket(a)[0] for a, _ in l), max(bucket(a)[1] for a, _ in l)
    im = np.zeros((len(l), 1, H, W), np.uint8); T = (max(len(t) for _, t in l) + 15) // 16 * 16 + 1; tk = np.zeros((len(l), T), np.int64); sz = np.zeros((len(l), 2), np.int64)
    for i, (a, t) in enumerate(l): im[i, 0, :a.shape[0], :a.shape[1]] = a; tk[i, :len(t)] = t; sz[i] = a.shape
    return torch.from_numpy(im), torch.from_numpy(sz), torch.from_numpy(tk)
class Made(torch.utils.data.IterableDataset):
    def __init__(s, area, seed): s.area, s.seed = area, seed
    def __iter__(s):
        i = torch.utils.data.get_worker_info().id
        LOW()
        random.seed(s.seed * 1000 + i); np.random.seed(s.seed * 1000 + i)
        import cv2; cv2.setNumThreads(1)
        held = {}
        while True:
            e = gen.example()
            k = bucket(e[0])
            held.setdefault(k, []).append(e)
            n = max(8, min(128, s.area // (k[0] * k[1])) // 8 * 8)
            if len(held[k]) >= n: yield collate(held.pop(k))
@torch.no_grad()
def greedy(net, im, sz, most=96):
    m = net.enc(im); mask = mask_of(im, sz)
    t = torch.ones((len(im), 1), dtype=torch.long, device=im.device); done = torch.zeros(len(im), dtype=torch.bool, device=im.device)
    for _ in range(most):
        n = net.decode(t, m, mask)[:, -1].argmax(-1); n[done] = 0
        t = torch.cat([t, n[:, None]], 1); done |= n == 2
        if done.all(): break
    return t.cpu().numpy()
def clean(r):
    r = list(r)
    return r[1:r.index(2)] if 2 in r else r[1:]
def evaluate(net, sets):
    net.eval(); out = []
    for name, l in sets.items():
        ok = 0
        for i in range(0, len(l), 100):
            im, sz, tk = collate(l[i:i + 100])
            with torch.autocast("cuda", torch.bfloat16): t = greedy(net, im.cuda().float() / 255, sz.cuda())
            ok += sum(clean(a) == clean(b) for a, b in zip(t, tk.numpy()))
        out.append("%s %.1f%%" % (name, 100 * ok / len(l)))
    net.train(); return "  ".join(out)
if __name__ == "__main__":
    steps, seed, start = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3] if len(sys.argv) > 3 else None
    workers = int(os.environ.get("WORKERS", 14)); lr0 = float(os.environ.get("LR", 8e-4)); area = int(os.environ.get("AREA", 3_200_000))
    random.seed(99); np.random.seed(99)
    sets = {"hand": [gen.example(True, True) for _ in range(600)], "print": [gen.example(False) for _ in range(600)]}
    net = Net().cuda(); ema = None
    print("%.2f million numbers, %d tokens" % (sum(p.numel() for p in net.parameters()) / 1e6, V), flush=True)
    if start: net.load_state_dict(torch.load(start, weights_only=True))
    opt = torch.optim.AdamW(net.parameters(), lr=lr0, weight_decay=.02, betas=(.9, .98))
    ema = {k: v.detach().clone() for k, v in net.state_dict().items()}
    dl = torch.utils.data.DataLoader(Made(area, seed), batch_size=None, num_workers=workers, prefetch_factor=4, pin_memory=True, persistent_workers=True)
    t0, seen, tot, n = time.time(), 0, 0.0, 0
    net.train()
    for step, (im, sz, tk) in enumerate(dl, 1):
        lr = lr0 * min(1, step / 1500) * (.02 + .98 * .5 * (1 + math.cos(math.pi * min(1, step / steps))))
        for g in opt.param_groups: g["lr"] = lr
        im, sz, tk = im.cuda(non_blocking=True).float() / 255, sz.cuda(non_blocking=True), tk.cuda(non_blocking=True)
        # white and grey alike
        im = im * (.6 + .4 * torch.rand(len(im), 1, 1, 1, device=im.device))
        with torch.autocast("cuda", torch.bfloat16):
            lo = net(im, sz, tk[:, :-1])
            loss = F.cross_entropy(lo.float().reshape(-1, V), tk[:, 1:].reshape(-1), ignore_index=0, label_smoothing=.06)
        opt.zero_grad(set_to_none=True); loss.backward(); nn.utils.clip_grad_norm_(net.parameters(), 1.0); opt.step()
        with torch.no_grad():
            d = min(.9995, step / (step + 200))
            for k, v in net.state_dict().items(): ema[k].lerp_(v, 1 - d)
        seen += len(im); tot += float(loss.detach()) if step % 20 == 0 else 0; n += step % 20 == 0
        if step in (20, 100, 200) or step % 500 == 0: print("step %d  %dk seen  loss %.3f  %.0f/s" % (step, seen // 1000, tot / max(1, n), seen / (time.time() - t0)), flush=True); tot = n = 0
        if step % 5000 == 0 or step == steps:
            keep = {k: v.clone() for k, v in net.state_dict().items()}
            net.load_state_dict(ema); print("   ", evaluate(net, sets), flush=True); torch.save(net.state_dict(), D + "net.pt"); net.load_state_dict(keep)
        if step >= steps: break
    os._exit(0)
