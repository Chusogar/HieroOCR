"""Compara el informe de hierorecon con verdad.json (de fragmentar.py).

    python3 evaluar.py carpeta/verdad.json reconstruccion.txt

Para cada pareja de fragmentos colocados en la pieza, compara su posición relativa
con la real: error de giro (grados) y de posición del centro (px).
"""
import json, math, re, sys

v = json.load(open(sys.argv[1]))
txt = open(sys.argv[2], encoding="utf-8").read()
# fragmento -> original (punto p del archivo del fragmento a la imagen original)
def verdad(f):
    t = math.radians(f["giro"])
    c, s = math.cos(t), math.sin(t)
    def ap(x, y):
        # deshace el giro de PIL (antihorario en pantalla = horario en coordenadas y-abajo)
        dx, dy = x - f["cx_rot"], y - f["cy_rot"]
        rx = c * dx - s * dy + f["cx_rec"]
        ry = s * dx + c * dy + f["cy_rec"]
        return rx + f["x0"], ry + f["y0"]
    return ap
V = {f["archivo"]: verdad(f) for f in v["fragmentos"]}
rec = {}
cur = None
for ln in txt.splitlines():
    m = re.match(r"\s+(\d+)\s+(\S+)$", ln)
    if m:
        cur = m.group(2).split("/")[-1]
        continue
    m = re.search(r"(en la pieza|suelto[^·]*?)\s*· giro (-?[\d.]+)° · posición \((-?[\d.]+), (-?[\d.]+)\)", ln)
    if m and cur:
        rec[cur] = (m.group(1).startswith("en la"), math.radians(float(m.group(2))), float(m.group(3)), float(m.group(4)))
def recon(n):
    _, a, tx, ty = rec[n]
    c, s = math.cos(a), math.sin(a)
    return lambda x, y: (c * x - s * y + tx, s * x + c * y + ty)
puestos = [n for n in rec if rec[n][0] and n in V]
print(f"{len(puestos)} de {len(V)} fragmentos en la pieza")
errs = []
for i in range(len(puestos)):
    for j in range(i + 1, len(puestos)):
        a, b = puestos[i], puestos[j]
        # dos puntos de b: dónde caen respecto a a en la verdad y en la reconstrucción
        pts = [(100.0, 100.0), (300.0, 200.0)]
        ga, gb, ra, rb = V[a], V[b], recon(a), recon(b)
        # verdad: original <- b ; expresado en el marco de a: invertir ga numéricamente es costoso,
        # así que se comparan distancias y ángulos entre puntos de a y de b
        A = [ga(*p) for p in pts]; B = [gb(*p) for p in pts]
        Ar = [ra(*p) for p in pts]; Br = [rb(*p) for p in pts]
        dv = math.hypot(B[0][0] - A[0][0], B[0][1] - A[0][1]); dr = math.hypot(Br[0][0] - Ar[0][0], Br[0][1] - Ar[0][1])
        av = math.atan2(B[1][1] - B[0][1], B[1][0] - B[0][0]) - math.atan2(A[1][1] - A[0][1], A[1][0] - A[0][0])
        ar = math.atan2(Br[1][1] - Br[0][1], Br[1][0] - Br[0][0]) - math.atan2(Ar[1][1] - Ar[0][1], Ar[1][0] - Ar[0][0])
        ea = abs((math.degrees(av - ar) + 180) % 360 - 180)
        # posición: el vector A0->B0 visto desde el marco de a (ángulo respecto a A0->A1 y longitud)
        def rel(P, Q):
            base = math.atan2(P[1][1] - P[0][1], P[1][0] - P[0][0])
            ang = math.atan2(Q[0][1] - P[0][1], Q[0][0] - P[0][0]) - base
            return math.hypot(Q[0][0] - P[0][0], Q[0][1] - P[0][1]), ang
        (lv, gv), (lr, gr) = rel(A, B), rel(Ar, Br)
        pv = (lv * math.cos(gv), lv * math.sin(gv)); pr = (lr * math.cos(gr), lr * math.sin(gr))
        errs.append((a, b, ea, math.hypot(pv[0] - pr[0], pv[1] - pr[1])))
for a, b, ea, ed in errs:
    print(f"  {a} – {b}: error de giro {ea:.1f}°, de posición {ed:.1f} px")
if errs:
    print(f"error medio: giro {sum(e[2] for e in errs)/len(errs):.2f}°, posición {sum(e[3] for e in errs)/len(errs):.1f} px")
    bien = sum(1 for e in errs if e[2] < 3 and e[3] < 20)
    print(f"parejas bien colocadas (< 3° y < 20 px): {bien} de {len(errs)} ({100 * bien / len(errs):.0f} %)")
# cada encaje usado: ¿es correcto?
nombres = {}
for ln in txt.splitlines():
    m = re.match(r"\s+(\d+)\s+(\S+)$", ln)
    if m:
        nombres[int(m.group(1))] = m.group(2).split("/")[-1]
E = {(a, b): (ea, ed) for a, b, ea, ed in errs}
for ln in txt.splitlines():
    m = re.match(r"\s+(\d+) \+ (\d+): puntuación (\d+)", ln)
    if m:
        a, b = nombres[int(m.group(1))], nombres[int(m.group(2))]
        e = E.get((a, b)) or E.get((b, a))
        if e:
            print(f"  encaje {m.group(1)}+{m.group(2)} ({m.group(3)}): {'bien' if e[0] < 3 and e[1] < 20 else 'MAL'}")
