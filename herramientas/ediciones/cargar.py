"""Carga los signos exportados por hieroocr (HIEROOCR_EXPORTAR_SIGNOS) y calcula rasgos."""
import glob, os, sys, struct
import numpy as np
from PIL import Image

S = 32

def cargar(d):
    meta, masks = [], []
    for tsv in sorted(glob.glob(os.path.join(d, "p*.tsv"))):
        binf = tsv[:-4] + ".bin"
        data = open(binf, "rb").read()
        off = 0
        for ln in open(tsv, encoding="utf-8"):
            f = ln.rstrip("\n").split("\t")
            w, h = struct.unpack_from("<ii", data, off); off += 8
            m = np.frombuffer(data, np.uint8, w * h, off).reshape(h, w); off += w * h
            cands = [(c.rsplit(":", 1)[0], float(c.rsplit(":", 1)[1])) for c in f[10:]]
            meta.append(dict(page=int(f[0]), gi=int(f[1]), line=int(f[2]), x0=int(f[3]), y0=int(f[4]),
                             x1=int(f[5]), y1=int(f[6]), q=float(f[7]), code=f[8], score=float(f[9]),
                             cands=cands, w=w, h=h))
            masks.append(m.copy())
    return meta, masks

def norm(m, s=S):
    """Máscara centrada en un cuadrado (sin deformar) y reducida a s×s (gris 0..1)."""
    h, w = m.shape
    side = max(h, w)
    sq = np.zeros((side, side), np.uint8)
    sq[(side - h) // 2:(side - h) // 2 + h, (side - w) // 2:(side - w) // 2 + w] = (m > 0) * 255
    return np.asarray(Image.fromarray(sq).resize((s, s), Image.BILINEAR), np.float32) / 255.0

def rasgos(meta, masks):
    X = np.zeros((len(masks), S * S + 3), np.float32)
    for i, (md, m) in enumerate(zip(meta, masks)):
        X[i, :S * S] = norm(m).ravel()
        q = md["q"] or 80.0
        X[i, S * S] = md["w"] / q * 4
        X[i, S * S + 1] = md["h"] / q * 4
        X[i, S * S + 2] = (m > 0).mean() * 2
    return X

if __name__ == "__main__":
    meta, masks = cargar(sys.argv[1])
    X = rasgos(meta, masks)
    np.save(sys.argv[2] + "_X.npy", X)
    import pickle
    pickle.dump((meta, masks), open(sys.argv[2] + "_meta.pkl", "wb"))
    print(len(meta), "signos")
