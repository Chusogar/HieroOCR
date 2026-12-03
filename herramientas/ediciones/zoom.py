"""Lámina ampliada de los racimos de un código propuesto (o de una lista de racimos):
por racimo, 4 ejemplos (los 2 más centrales y 2 alejados) a 110 px."""
import sys, pickle
import numpy as np
from PIL import Image, ImageDraw, ImageFont

base, out, sel = sys.argv[1], sys.argv[2], sys.argv[3]
D = pickle.load(open(base + "_clu.pkl", "rb"))
meta, masks = pickle.load(open(base + "_meta.pkl", "rb"))
cl = D["clusters"]
if sel[0].isdigit():
    ids = [int(v) for v in sel.split(",")]
    cl = [c for c in cl if c["id"] in ids]
else:
    cl = [c for c in cl if c["votes"][0][0] in sel.split(",")]
txt = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 15)
CW, CH, PER = 4 * 112 + 8, 150, 3
rows = (len(cl) + PER - 1) // PER
img = Image.new("L", (CW * PER, CH * max(rows, 1)), 255)
dr = ImageDraw.Draw(img)
for n, c in enumerate(cl):
    x0, y0 = (n % PER) * CW, (n // PER) * CH
    dr.rectangle([x0, y0, x0 + CW - 1, y0 + CH - 1], outline=170)
    dr.text((x0 + 4, y0 + 2), f"{c['id']} ({c['size']}) {c['votes'][0][0]}", font=txt, fill=0)
    mem = np.array(c["members"])
    o = np.argsort(c["dist"])
    pick = [o[0], o[min(1, len(o) - 1)], o[int(len(o) * 0.8)], o[-1]]
    for j, k in enumerate(pick):
        m = masks[int(mem[k])]
        im = Image.fromarray(255 - (m > 0).astype(np.uint8) * 255)
        s = min(108 / max(m.shape), 1.6)
        im = im.resize((max(1, int(m.shape[1] * s)), max(1, int(m.shape[0] * s))), Image.LANCZOS)
        img.paste(im, (x0 + 4 + j * 112, y0 + 22))
img.save(out)
print(len(cl), "racimos")
