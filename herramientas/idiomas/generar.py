"""traducciones.tsv -> src/idiomas_tabla.h (la tabla que usa src/idioma.c).
Comprueba que cada traducción tenga los mismos %s/%d... en el mismo orden.

Uso: python3 herramientas/idiomas/generar.py      (desde la raíz del repositorio)"""
import re, sys

TSV = "herramientas/idiomas/traducciones.tsv"
OUT = "src/idiomas_tabla.h"
FMT = re.compile(r'%[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|z|j|t)?[diouxXeEfgGcsp%]')

filas = [l.split("\t") for l in open(TSV, encoding="utf-8").read().split("\n")[1:] if l.strip()]
errores, faltan = 0, [0, 0, 0]
with open(OUT, "w", encoding="utf-8") as f:
    f.write("/* Generado por herramientas/idiomas/generar.py a partir de traducciones.tsv: no editar a mano. */\n")
    for p in filas:
        p = (p + ["", "", "", ""])[:4]
        es = p[0]
        for k in range(1, 4):
            if not p[k]:
                faltan[k - 1] += 1
            elif FMT.findall(p[k]) != FMT.findall(es) and not ("%@" in es):
                print(f"formato distinto ({['en','fr','de'][k-1]}): {es!r} -> {p[k]!r}", file=sys.stderr)
                errores += 1
        f.write("{{" + ", ".join(f'"{x}"' if x else "NULL" for x in p) + "}},\n")
print(f"{len(filas)} textos; sin traducir: en {faltan[0]}, fr {faltan[1]}, de {faltan[2]}; errores {errores}", file=sys.stderr)
sys.exit(1 if errores else 0)
