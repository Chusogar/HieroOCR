"""Láminas para revisar los racimos: por código propuesto, el dibujo Noto del código y,
a su lado, un ejemplo de cada racimo (con su número) para ver de un vistazo cuál no encaja."""
import sys, pickle, collections, os
import numpy as np
from PIL import Image, ImageDraw, ImageFont

base, out = sys.argv[1], sys.argv[2]
etiquetas = sys.argv[3] if len(sys.argv) > 3 else None   # racimo -> código ya revisado
D = pickle.load(open(base + "_clu.pkl", "rb"))
meta, masks = pickle.load(open(base + "_meta.pkl", "rb"))
clusters = D["clusters"]
cp = {}
for ln in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "datos", "gardiner.tsv"), encoding="utf-8"):
    if ln.startswith("#"):
        continue
    f = ln.rstrip("\n").split("\t")
    if len(f) > 1 and f[1]:
        try:
            cp[f[0]] = int(f[1].replace("U+", ""), 16)
        except ValueError:
            pass
noto = ImageFont.truetype("/usr/share/fonts/truetype/noto/NotoSansEgyptianHieroglyphs-Regular.ttf", 54)
txt = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 13)
big = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 16)

def thumb(i, side=62):
    m = masks[i]
    im = Image.fromarray(255 - (m > 0).astype(np.uint8) * 255)
    s = side / max(m.shape)
    if s < 1:
        im = im.resize((max(1, int(m.shape[1] * s)), max(1, int(m.shape[0] * s))), Image.LANCZOS)
    return im

por = collections.defaultdict(list)
for c in clusters:
    por[c["votes"][0][0]].append(c)
codes = sorted(por, key=lambda k: -sum(c["size"] for c in por[k]))
W, ROWH, PER_ROW = 1500, 84, 20
rows = []
for code in codes:
    cl = sorted(por[code], key=lambda c: -c["size"])
    for j in range(0, len(cl), PER_ROW):
        rows.append((code, cl[j:j + PER_ROW], j == 0))
os.makedirs(out, exist_ok=True)
PAGE = 22
for p in range(0, len(rows), PAGE):
    chunk = rows[p:p + PAGE]
    img = Image.new("L", (W, ROWH * len(chunk)), 255)
    dr = ImageDraw.Draw(img)
    for r, (code, cl, first) in enumerate(chunk):
        y = r * ROWH
        dr.line([(0, y), (W, y)], fill=160)
        if first:
            dr.text((4, y + 4), code, font=big, fill=0)
            if code in cp:
                dr.text((4, y + 20), chr(cp[code]), font=noto, fill=0)
        for j, c in enumerate(cl):
            x = 100 + j * 70
            mem = np.array(c["members"])
            rep = mem[np.argsort(c["dist"])[0]]
            img.paste(thumb(int(rep)), (x, y + 18))
            dr.text((x, y + 2), f"{c['id']}·{c['size']}", font=txt, fill=0)
    img.save(os.path.join(out, f"lamina{p // PAGE:03d}.png"))
print(len(rows), "filas,", (len(rows) + PAGE - 1) // PAGE, "láminas,", len(codes), "códigos")
