"""Aplica la revisión de los racimos y escribe:
- out/entreno/<código>/<código>__<relh>__c<racimo>_<n>.png  (páginas de entrenamiento)
- out/prueba.tsv: página, x0, y0, x1, y1, código       (páginas reservadas: nº % 5 == 0)"""
import sys, pickle, collections, os, random
import numpy as np
from PIL import Image

base, rev, out = sys.argv[1], sys.argv[2], sys.argv[3]
POR_RACIMO = int(sys.argv[4]) if len(sys.argv) > 4 else 6
D = pickle.load(open(base + "_clu.pkl", "rb"))
meta, masks = pickle.load(open(base + "_meta.pkl", "rb"))
R = {}
for ln in open(rev, encoding="utf-8"):
    f = ln.split()
    if f and not f[0].startswith("#"):
        R[int(f[0])] = f[1]
# códigos de las últimas láminas (9-11): sólo lo que se ha aceptado expresamente (líneas «racimo código +»)
aceptados_tarde = {}
for ln in open(rev, encoding="utf-8"):
    f = ln.split()
    if len(f) == 3 and f[2] == "+":
        aceptados_tarde[int(f[0])] = f[1]
por = collections.defaultdict(list)
for c in D["clusters"]:
    por[c["votes"][0][0]].append(c)
codes = sorted(por, key=lambda k: -sum(c["size"] for c in por[k]))
filas, tarde = 0, set()
for code in codes:
    n = (len(por[code]) + 19) // 20
    if filas >= 9 * 22:
        tarde.add(code)
    filas += n
random.seed(1)
# cuántos racimos acaba teniendo cada código, para no pasar de ~150 plantillas por signo
def codigo(c):
    cid, top = c["id"], c["votes"][0][0]
    if cid in aceptados_tarde:
        return aceptados_tarde[cid]
    if cid in R:
        return R[cid]
    return "x" if top in tarde else top
nrac = collections.Counter(codigo(c) for c in D["clusters"])
os.makedirs(os.path.join(out, "entreno"), exist_ok=True)
prueba = open(os.path.join(out, "prueba.tsv"), "w")
cuenta = collections.Counter()
nt = np_ = 0
for c in D["clusters"]:
    cid, top = c["id"], c["votes"][0][0]
    if cid in aceptados_tarde:
        code = aceptados_tarde[cid]
    elif cid in R:
        code = R[cid]
    elif top in tarde:
        code = "x"
    else:
        code = top
    if code == "x":
        continue
    mem = np.array(c["members"])
    d = np.array(c["dist"])
    ok = d <= 1.5 * np.median(d) + 1e-6
    mem, d = mem[ok], d[ok]
    tr = [(i, dd) for i, dd in zip(mem, d) if meta[i]["page"] % 5 != 0]
    te = [i for i in mem if meta[i]["page"] % 5 == 0]
    for i in te:
        m = meta[i]
        prueba.write(f"{m['page']}\t{m['x0']}\t{m['y0']}\t{m['x1']}\t{m['y1']}\t{code}\n")
        np_ += 1
    tr.sort(key=lambda t: t[1])
    POR = max(2, min(POR_RACIMO, 150 // nrac[code]))
    pick = [t[0] for t in tr[:(POR + 1) // 2]]
    resto = [t[0] for t in tr[(POR + 1) // 2:]]
    pick += random.sample(resto, min(len(resto), POR - len(pick)))
    dd = os.path.join(out, "entreno", code)
    os.makedirs(dd, exist_ok=True)
    for n, i in enumerate(pick):
        m = meta[i]
        im = Image.fromarray(255 - (masks[i] > 0).astype(np.uint8) * 255)
        im = Image.new("L", (m["w"] + 4, m["h"] + 4), 255)
        im.paste(Image.fromarray(255 - (masks[i] > 0).astype(np.uint8) * 255), (2, 2))
        relh = m["h"] / m["q"] if m["q"] > 0 else -1
        im.save(os.path.join(dd, f"{code}__{relh:.3f}__c{cid}_{n}.png"))
        cuenta[code] += 1
        nt += 1
prueba.close()
print(nt, "plantillas de", len(cuenta), "signos;", np_, "signos de prueba")
print(" ".join(f"{k}:{v}" for k, v in cuenta.most_common()))
