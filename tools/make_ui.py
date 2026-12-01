"""Draws the few small pictures the style sheet needs (src/ui/*.png). No other packages needed."""
import os, struct, zlib

HERE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src", "ui")
SHAPES = {
    "down": ([(.14, .33), (.5, .69), (.86, .33)], .12),
    "left": ([(.64, .14), (.3, .5), (.64, .86)], .12),
    "right": ([(.36, .14), (.7, .5), (.36, .86)], .12),
    "check": ([(.16, .52), (.41, .76), (.85, .26)], .15),
}


def dist(p, a, b):
    (px, py), (ax, ay), (bx, by) = p, a, b
    dx, dy = bx - ax, by - ay
    u = max(0, min(1, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)))
    return ((px - ax - u * dx) ** 2 + (py - ay - u * dy) ** 2) ** .5


def draw(name, kind, color, size):
    pts, width = SHAPES[kind]
    rgb = bytes.fromhex(color[1:])
    rows = b""
    for y in range(size):
        rows += b"\0"
        for x in range(size):
            p = ((x + .5) / size, (y + .5) / size)
            d = min(dist(p, pts[i], pts[i + 1]) for i in range(len(pts) - 1))
            rows += rgb + bytes([int(255 * max(0, min(1, (width / 2 - d) * size + .5)))])

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))

    with open(os.path.join(HERE, name), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))
    return name


os.makedirs(HERE, exist_ok=True)
files = []
for tone, grey, on in (("dark", "#a0a0ab", "#17120f"), ("light", "#5a5a64", "#ffffff")):
    for kind in SHAPES:
        base = 12 if kind == "check" else 10
        for suffix, k in (("", 1), ("@2x", 2)):
            files.append(draw(f"{kind}-{tone}{suffix}.png", kind, on if kind == "check" else grey, base * k))
with open(os.path.join(HERE, "ui.qrc"), "w", newline="\n") as f:
    f.write('<RCC>\n  <qresource prefix="/ui">\n' + "".join(f"    <file>{n}</file>\n" for n in files) + "  </qresource>\n</RCC>\n")
