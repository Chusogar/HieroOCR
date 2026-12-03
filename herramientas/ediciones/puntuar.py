"""Acierto en las páginas reservadas: compara el código que da hieroocr con el revisado."""
import sys, glob, os, collections

prueba, dirs = sys.argv[1], sys.argv[2:]
gt = {}
for ln in open(prueba):
    p, x0, y0, x1, y1, c = ln.split()
    gt[(int(p), int(x0), int(y0), int(x1), int(y1))] = c

def cargar(d):
    r = {}
    for f in glob.glob(os.path.join(d, "p*.tsv")):
        for ln in open(f, encoding="utf-8"):
            v = ln.rstrip("\n").split("\t")
            k = (int(v[0]), int(v[3]), int(v[4]), int(v[5]), int(v[6]))
            if k in gt:
                r[k] = (v[8], [c.rsplit(":", 1)[0] for c in v[10:]])
    return r

for d in dirs:
    r = cargar(d)
    n = ok = ok1 = ok5 = 0
    fal = collections.Counter()
    por = collections.defaultdict(lambda: [0, 0])
    for k, c in gt.items():
        if k not in r:
            continue
        code, cands = r[k]
        n += 1
        ok += code == c
        ok1 += bool(cands) and cands[0] == c
        ok5 += c in cands[:5]
        por[c][0] += 1
        por[c][1] += code == c
        if code != c:
            fal[(c, code)] += 1
    print(f"{os.path.basename(d.rstrip('/'))}: {n} signos · código final {ok / n:.1%} · "
          f"1er candidato {ok1 / n:.1%} · entre 5 {ok5 / n:.1%}")
    print("   peores:", ", ".join(f"{c} {v[1]}/{v[0]}" for c, v in sorted(por.items(), key=lambda t: t[1][1] / t[1][0])[:12] if v[0] >= 10))
    print("   confusiones:", ", ".join(f"{a}→{b} {k}" for (a, b), k in fal.most_common(12)))
