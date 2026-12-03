"""Agrupa los signos exportados en racimos de formas casi iguales y propone un código por racimo."""
import sys, pickle, collections
import numpy as np
from sklearn.decomposition import PCA
from sklearn.cluster import MiniBatchKMeans

base = sys.argv[1]
k = int(sys.argv[2]) if len(sys.argv) > 2 and sys.argv[2] != "0" else 0
X = np.load(base + "_X.npy")
meta, masks = pickle.load(open(base + "_meta.pkl", "rb"))
n = len(meta)
# fuera motas y rayas minúsculas
# fuera los renglones de letras (transliteración, notas): su p90 de altura es < 45 px
alt = collections.defaultdict(list)
for m in meta:
    alt[(m["page"], m["line"])].append(m["h"])
p90 = {k: np.percentile(v, 90) for k, v in alt.items()}
keep = np.array([m["w"] * m["h"] >= 60 and max(m["w"], m["h"]) >= 10 and p90[(m["page"], m["line"])] >= 45
                 for m in meta])
# fuera las letras: cajas de palabras latinas de la capa de texto del PDF (OCR de Internet Archive)
import re, os
lat = collections.defaultdict(list)
html = sys.argv[3] if len(sys.argv) > 3 else ""   # pdftotext -bbox del libro (opcional)
pg = int(os.environ.get("PRIMERA_PAGINA", "63")) - 1   # 1ª página del -bbox
for ln in (open(html, encoding="utf-8") if html else ()):
    if "<page" in ln:
        pg += 1
        continue
    mm = re.search(r'xMin="([\d.]+)" yMin="([\d.]+)" xMax="([\d.]+)" yMax="([\d.]+)">(.*)</word>', ln)
    if not mm:
        continue
    x0, y0, x1, y1 = (float(v) * 300 / 72 for v in mm.groups()[:4])
    w = mm.group(5)
    letras = sum(ch.isalpha() for ch in w)
    if (y1 - y0) < 50 and ((len(w) >= 2 and letras >= 0.6 * len(w)) or re.fullmatch(r"[0-9IVXL]+\.?", w)):
        lat[pg].append((x0 - 4, y0 - 4, x1 + 4, y1 + 4))
def latina(m):
    cx, cy = (m["x0"] + m["x1"]) / 2, (m["y0"] + m["y1"]) / 2
    return any(a <= cx <= c and b <= cy <= d for a, b, c, d in lat.get(m["page"], ()))
nl = 0
for i, m in enumerate(meta):
    if keep[i] and latina(m):
        keep[i] = False
        nl += 1
print("letras quitadas por la capa de texto:", nl)
idx = np.nonzero(keep)[0]
Xs = X[idx]
pca = PCA(64, random_state=0).fit(Xs[:: max(1, len(Xs) // 40000)])
Z = pca.transform(Xs)
if not k:
    k = max(50, len(idx) // 30)
km = MiniBatchKMeans(k, random_state=0, batch_size=4096, n_init=3, max_iter=200).fit(Z)
lab = km.labels_
d = np.linalg.norm(Z - km.cluster_centers_[lab], axis=1)
clusters = []
for c in range(k):
    mem = idx[lab == c]
    if len(mem) == 0:
        continue
    votes = collections.Counter()
    for i in mem:
        cs = meta[i]["cands"]
        if meta[i]["code"] != "-":
            votes[meta[i]["code"]] += 1.0
        for r, (code, sc) in enumerate(cs[:3]):
            votes[code] += 0.5 / (r + 1)
    top = votes.most_common(4)
    dd = d[lab == c]
    clusters.append(dict(id=c, members=mem.tolist(), dist=dd.tolist(), size=len(mem),
                         spread=float(np.median(dd)), votes=top))
clusters.sort(key=lambda c: -c["size"])
pickle.dump(dict(clusters=clusters, pca=pca, km=km, keep=idx), open(base + "_clu.pkl", "wb"))
sizes = np.array([c["size"] for c in clusters])
print(n, "signos,", len(idx), "agrupados en", len(clusters), "racimos")
for t in (100, 300, 600, 1000):
    print(f"  los {t} mayores cubren {sizes[:t].sum() / len(idx):.1%}")
