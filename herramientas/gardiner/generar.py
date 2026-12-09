#!/usr/bin/env python3
"""
Completa datos/gardiner.tsv con la lista extendida de Unicode 16 y añade a cada
signo su grupo, su forma y su tamaño.

  python3 herramientas/gardiner/generar.py Unikemet.txt NewGardiner.ttf

- Unikemet.txt (Unicode Character Database, licencia de Unicode): categoría y
  subgrupo de cada signo (kEH_Cat, p. ej. A-01-003), descripción, valores
  fonéticos y código de JSesh. Se añaden los signos «core» del bloque Egyptian
  Hieroglyphs Extended-A (U+13460-U+143FF); los «non-core» no tienen
  descripción ni dibujo verificados.
- NewGardiner.ttf (M.-J. Nederhof, OFL 1.1): la caja de cada signo, con la que
  se calculan la forma (alto y estrecho / bajo y ancho / cuadrado) y el tamaño
  (pequeño / mediano / grande) dentro del cuadrado.

Las filas de los 1072 signos básicos se conservan tal cual (código, sección,
valores fonéticos y descripción); sólo se les añaden las columnas nuevas.
El nombre de cada subgrupo sale de lo que tienen en común las descripciones de
sus signos y se guarda en líneas «#grupo».
"""
import collections
import re
import sys

from fontTools.ttLib import TTFont

LISTA = "datos/gardiner.tsv"


def leer_unikemet(path):
    d = collections.defaultdict(dict)
    for l in open(path, encoding="utf-8"):
        if l.startswith("#") or not l.strip():
            continue
        cp, k, v = l.rstrip("\n").split("\t")
        d[int(cp[2:], 16)][k] = v
    return d


def cajas(path):
    f = TTFont(path)
    cmap, glyf = f.getBestCmap(), f["glyf"]
    up = f["head"].unitsPerEm
    out = {}
    for cp, name in cmap.items():
        g = glyf[name]
        if 0x13000 <= cp < 0x14400 and getattr(g, "numberOfContours", 0) and hasattr(g, "xMax"):
            out[cp] = ((g.xMax - g.xMin) / up, (g.yMax - g.yMin) / up)
    return out


def forma(w, h):
    r = h / w if w else 9
    return "alto" if r >= 1.6 else "ancho" if r <= 0.6 else "cuadrado"


def tamano(w, h):
    m = max(w, h)
    return "pequeño" if m < 0.62 else "mediano" if m < 0.85 else "grande"


def grupo(cat):            # "A-01-003" -> "A-01"; "AA-22-001" -> "Aa-22"
    g = cat.rsplit("-", 1)[0]
    return "Aa" + g[2:] if g.startswith("AA") else g


def seccion(cat):
    s = cat.split("-")[0]
    return "Aa" if s == "AA" else s


def nombre_grupo(descs):
    """Las primeras partes (separadas por comas) en las que coincide la mayoría."""
    if not descs:
        return ""
    ds = [re.split(r"\s*,\s*", re.sub(r"\s*\([^)]*\)", "", x).strip().rstrip(".")) for x in descs]
    pre, cur = [], ds
    for lvl in range(3):
        cnt = collections.Counter(p[lvl].lower() for p in cur if len(p) > lvl)
        if not cnt:
            break
        w, n = cnt.most_common(1)[0]
        if n < len(ds) * 0.5 or len(w) > 48:
            break
        pre.append(next(p[lvl] for p in cur if len(p) > lvl and p[lvl].lower() == w))
        cur = [p for p in cur if len(p) > lvl and p[lvl].lower() == w]
    if not pre:
        pre = [collections.Counter(p[0] for p in ds).most_common(1)[0][0]]
    s = re.sub(r"^(A|An|The)\s+", "", ", ".join(pre))
    if len(s) > 48:
        s = s[:48].rsplit(" ", 1)[0] + "…"
    return s[:1].upper() + s[1:]


def codigo_unik(u):         # "HJ A124" -> "A124"; "A001F" -> "A1F"; "AA013" -> "Aa13"
    u = u.split()[-1]
    m = re.match(r"^([A-Z]{1,2})0*(\d+)([A-Za-z]*)$", u)
    if not m:
        return re.sub(r"[^A-Za-z0-9]", "", u)
    pre = "Aa" if m.group(1) == "AA" else m.group(1)
    return pre + m.group(2) + m.group(3)


def fonetica(v):
    return "; ".join(x.strip() for x in re.split(r"[/|]", v.replace("ꞽ", "j")) if x.strip())


def main():
    uk, caja = leer_unikemet(sys.argv[1]), cajas(sys.argv[2])
    cab, filas = [], []
    for l in open(LISTA, encoding="utf-8"):
        l = l.rstrip("\n")
        if l.startswith("#grupo"):
            continue
        if l.startswith("#"):
            cab.append(l)
        elif l:
            filas.append(l.split("\t")[:6])
    usados = {f[0] for f in filas}

    def extra(cp):
        v = uk.get(cp, {})
        w, h = caja.get(cp, (0, 0))
        return [grupo(v["kEH_Cat"]) if "kEH_Cat" in v else "",
                forma(w, h) if w else "", tamano(w, h) if w else ""]

    salida = [f + [""] * (6 - len(f)) + extra(int(f[1][2:], 16)) for f in filas]
    nuevos = []
    for cp in sorted(uk, key=lambda c: uk[c]["kEH_Cat"]):
        v = uk[cp]
        if cp < 0x13460 or v.get("kEH_Core") != "C" or "kEH_Desc" not in v:
            continue
        cod = v.get("kEH_JSesh") or codigo_unik(v["kEH_UniK"])
        if cod in usados or not re.match(r"^[A-Za-z][A-Za-z0-9]{0,14}$", cod):
            cod = codigo_unik(v["kEH_UniK"])
        if cod in usados:
            cod = "U%X" % cp
        usados.add(cod)
        nuevos.append([cod, "U+%04X" % cp, seccion(v["kEH_Cat"]), fonetica(v.get("kEH_FVal", "")),
                       v["kEH_Desc"].rstrip("."), "unikemet"] + extra(cp))
    salida += nuevos

    descs = collections.defaultdict(list)
    for cp, v in uk.items():
        if "kEH_Desc" in v:
            descs[grupo(v["kEH_Cat"])].append(v["kEH_Desc"])
    usados_g = sorted({r[6] for r in salida if r[6]},
                      key=lambda g: (g.split("-")[0], int(g.split("-")[1])))

    cab = [c for c in cab if not c.startswith("#codigo")]
    cab = [c for c in cab if "Unikemet" not in c and "NewGardiner" not in c and "grupo:" not in c]
    nombres = {g: nombre_grupo(descs[g]) for g in usados_g}
    with open(LISTA, "w", encoding="utf-8") as f:
        for c in cab:
            f.write(c + "\n")
        f.write("# Unikemet.txt de Unicode 17 (licencia de Unicode): signos de Egyptian Hieroglyphs Extended-A\n"
                "# (sólo los «core»), su grupo (kEH_Cat), descripción, valores fonéticos y código de JSesh.\n"
                "# Forma y tamaño: calculados con la caja de cada signo en NewGardiner (M.-J. Nederhof, OFL 1.1).\n"
                "# Se genera con herramientas/gardiner/generar.py.\n")
        for g in usados_g:
            f.write("#grupo\t%s\t%s\n" % (g, nombres[g]))
        f.write("#codigo\tunicode\tseccion\tfonetica\tdescripcion\torigen\tgrupo\tforma\ttamano\n")
        for r in salida:
            f.write("\t".join(r) + "\n")
    print("%d signos básicos + %d de la lista extendida; %d grupos" % (len(filas), len(nuevos), len(usados_g)))
    print("formas:", collections.Counter(r[7] for r in salida))
    print("tamaños:", collections.Counter(r[8] for r in salida))


if __name__ == "__main__":
    main()
