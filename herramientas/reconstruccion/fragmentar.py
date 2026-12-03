"""Rompe una imagen en fragmentos irregulares para probar hierorecon.

    python3 fragmentar.py pieza.jpg carpeta [-n 6] [--semilla 1] [--max 1400]

Cada fragmento sale girado al azar, sobre un fondo liso con algo de ruido (como una
foto sobre una mesa), en carpeta/fragmento_XX.jpg; carpeta/verdad.json guarda, para
cada uno, la transformación que lleva sus píxeles a la imagen original.
"""
import argparse, json, math, os, random
import numpy as np
from PIL import Image

ap = argparse.ArgumentParser()
ap.add_argument("imagen")
ap.add_argument("carpeta")
ap.add_argument("-n", type=int, default=6)
ap.add_argument("--semilla", type=int, default=1)
ap.add_argument("--max", type=int, default=1400)
ap.add_argument("--fondo", default="70,74,80")
ap.add_argument("--sin-giro", action="store_true")
ap.add_argument("--desgaste", type=float, default=0, help="px de borde perdidos (al azar, hasta este valor)")
a = ap.parse_args()
rng = np.random.default_rng(a.semilla)
random.seed(a.semilla)
im = Image.open(a.imagen).convert("RGB")
s = min(1.0, a.max / max(im.size))
if s < 1:
    im = im.resize((int(im.size[0] * s), int(im.size[1] * s)), Image.LANCZOS)
W, H = im.size
arr = np.asarray(im)

# Voronoi con distancias alteradas por ruido suave (bordes de rotura irregulares)
def ruido(W, H, oct=5):
    r = np.zeros((H, W), np.float32)
    amp = 1.0
    for o in range(oct):
        g = 3 * 2 ** o
        base = rng.standard_normal((g + 1, g + 1)).astype(np.float32)
        up = np.asarray(Image.fromarray(base).resize((W, H), Image.BICUBIC))
        r += amp * up
        amp *= 0.55
    return r / np.abs(r).max()

seeds = np.column_stack([rng.uniform(0.1, 0.9, a.n) * W, rng.uniform(0.1, 0.9, a.n) * H])
yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
esc = 0.10 * max(W, H)
d = np.stack([np.hypot(xx - sx, yy - sy) + esc * ruido(W, H) for sx, sy in seeds])
lab = d.argmin(0)
os.makedirs(a.carpeta, exist_ok=True)
fondo = tuple(int(v) for v in a.fondo.split(","))
verdad = []
orden = list(range(a.n))
random.shuffle(orden)
for k, i in enumerate(orden):
    m = lab == i
    ys, xs = np.nonzero(m)
    if len(xs) < 500:
        continue
    x0, x1, y0, y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
    rgba = np.zeros((y1 - y0, x1 - x0, 4), np.uint8)
    rgba[..., :3] = arr[y0:y1, x0:x1]
    mm = m[y0:y1, x0:x1]
    if a.desgaste > 0:   # bordes mellados: se pierde una franja irregular de cada rotura
        from scipy import ndimage   # (sólo en las roturas: el borde original de la pieza no se toca)
        dist = ndimage.distance_transform_edt(m)[y0:y1, x0:x1]   # distancia al fragmento vecino más cercano
        r = (ruido(mm.shape[1], mm.shape[0], 4) + 1) / 2
        mm = mm & (dist > a.desgaste * r)
    rgba[..., 3] = mm * 255
    frag = Image.fromarray(rgba, "RGBA")
    ang = 0.0 if a.sin_giro else random.uniform(0, 360)
    rot = frag.rotate(ang, resample=Image.BICUBIC, expand=True)
    pad = 40
    out = Image.new("RGB", (rot.size[0] + 2 * pad, rot.size[1] + 2 * pad), fondo)
    nz = rng.normal(0, 4, (out.size[1], out.size[0], 3))
    out = Image.fromarray(np.clip(np.asarray(out, np.float32) + nz, 0, 255).astype(np.uint8))
    out.paste(rot, (pad, pad), rot)
    nombre = f"fragmento_{k + 1:02d}.jpg"
    out.save(os.path.join(a.carpeta, nombre), quality=92)
    # transformación fragmento -> original: PIL gira ang grados en sentido antihorario
    # alrededor del centro del recorte, con la imagen ampliada (expand).
    cw, ch = frag.size
    rw, rh = rot.size
    t = math.radians(ang)
    verdad.append(dict(archivo=nombre, giro=ang, cx_rec=cw / 2, cy_rec=ch / 2, cx_rot=rw / 2 + pad,
                       cy_rot=rh / 2 + pad, x0=int(x0), y0=int(y0)))
json.dump(dict(imagen=a.imagen, ancho=W, alto=H, fragmentos=verdad), open(os.path.join(a.carpeta, "verdad.json"), "w"),
          indent=1)
print(len(verdad), "fragmentos en", a.carpeta)
