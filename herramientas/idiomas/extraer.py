"""Saca los textos de la interfaz marcados con T("...") (C), TR("...") (Objective-C) y
t("...") (Java) y añade a traducciones.tsv los que falten. Los textos se guardan como
en el código (con sus secuencias de escape: \\n, \\", ...).

Uso: python3 herramientas/idiomas/extraer.py      (desde la raíz del repositorio)"""
import re, os, sys

FUENTES = ["src/gui.c", "src/flotante.c", "src/plantilla.c", "src/app.c", "src/apple.m",
           "android/app/src/main/java/org/hieroocr/app/HieroActivity.java",
           "android/app/src/main/java/org/hieroocr/app/FlotanteService.java"]
TSV = "herramientas/idiomas/traducciones.tsv"
LIT = r'"((?:[^"\\\n]|\\.)*)"'

def claves(texto):
    out = []
    for m in re.finditer(r'(?<![\w.])(?:T|TR|t)\(\s*' + LIT, texto):
        j = m.start(1) - 1
        partes = []
        while True:
            mm = re.match(LIT, texto[j:])
            if not mm:
                break
            partes.append(mm.group(1))
            j += len(mm.group(0))
            k = j
            while k < len(texto) and texto[k] in " \t\r\n":
                k += 1
            if texto[k:k + 1] == '"':
                j = k
                continue
            break
        out.append("".join(partes))
    return out

vistas, orden = set(), []
for f in FUENTES:
    for c in claves(open(f, encoding="utf-8").read()):
        if c not in vistas:
            vistas.add(c)
            orden.append(c)

filas = {}
cab = ["es", "en", "fr", "de"]
if os.path.exists(TSV):
    for ln in open(TSV, encoding="utf-8").read().split("\n")[1:]:
        if ln.strip():
            p = ln.split("\t")
            filas[p[0]] = (p + ["", "", ""])[1:4]
nuevas = [c for c in orden if c not in filas]
sobran = [c for c in filas if c not in vistas]
with open(TSV, "w", encoding="utf-8") as f:
    f.write("\t".join(cab) + "\n")
    for c in orden:
        f.write("\t".join([c] + list(filas.get(c, ("", "", "")))) + "\n")
print(f"{len(orden)} textos; {len(nuevas)} nuevos; {len(sobran)} ya no se usan (quitados)", file=sys.stderr)
