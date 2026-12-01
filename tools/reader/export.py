# The trained numbers as Freepad reads them: whole bytes with a factor for each row, or halves of floats.
import os, sys, struct, numpy as np, torch
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen, train
src, dst = sys.argv[1], sys.argv[2]
sd = {k: v.float().cpu().numpy() for k, v in torch.load(src, weights_only=True, map_location="cpu").items()}
out = []
def add(name, a, kind):
    a = np.ascontiguousarray(a, np.float32)
    b = struct.pack("<H", len(name)) + name.encode() + struct.pack("<BB", kind, a.ndim) + b"".join(struct.pack("<i", d) for d in a.shape)
    if kind == 0: b += a.tobytes()
    elif kind == 2: b += a.astype(np.float16).tobytes()
    else:
        r = a.reshape(-1, a.shape[-1])
        f = np.maximum(np.abs(r).max(1), 1e-9) / 127
        b += f.astype(np.float32).tobytes() + np.clip(np.round(r / f[:, None]), -127, 127).astype(np.int8).tobytes()
    out.append(b)
for k, v in sd.items():
    if k == "emb.weight":
        add("emb", v, 2); add("out", v.T, 2)
    elif k == "pos.weight": add("pos", v, 2)
    elif v.ndim == 4 and v.shape[1] == 1 and v.shape[2] == 7: add(k, v.reshape(v.shape[0], 49).T, 2)      # [49][c]
    elif v.ndim == 4: add(k, v.transpose(2, 3, 1, 0).reshape(-1, v.shape[1], v.shape[0]), 2)               # [k*k][in][out]
    elif v.ndim == 2: add(k, v.T, 1)                                                                       # [in][out]
    else: add(k, v, 2 if v.size > 8 else 0)
t = gen.TOK
with open(dst, "wb") as f:
    f.write(b"FPMR" + struct.pack("<I5iI", 1, train.DM, train.CH, train.NB, 3, 6, len(t)))
    for x in t: e = x.encode(); f.write(struct.pack("<H", len(e)) + e)
    f.write(struct.pack("<I", len(out))); f.write(b"".join(out))
print(os.path.getsize(dst) / 1e6, "MB")
