/*
 * Maquetación de inscripciones, estelas, papiros y paredes:
 *
 *   1. filetes: trazos rectos, finos y largos que separan registros o columnas
 *      (se detectan y se borran, para que no se peguen a los signos);
 *   2. celdas: la zona se corta recursivamente por los filetes que la cruzan
 *      casi de lado a lado (primero los horizontales, luego los verticales);
 *   3. en cada celda se decide si el texto va en renglones o en columnas (por
 *      su forma y por dónde hay huecos en los perfiles de proyección) y se
 *      separan los renglones o las columnas;
 *   4. se descartan las bandas que no tienen el grosor de un texto (figuras,
 *      escenas, ofrendas) comparándolas con el cuadrado típico de la página.
 *
 * El sentido de lectura (y por tanto el orden de las columnas) se decide más
 * tarde, al clasificar, mirando hacia dónde miran los signos.
 */
#include "hieroocr.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

/* Filete: a lo largo [a0, a1], de grosor [c0, c1]. */
typedef struct { int a0, a1, c0, c1; } Rule;
typedef struct { Rule *r; int n, cap; } Rules;

static void rules_add(Rules *R, int a0, int a1, int c)
{
    for (int i = R->n - 1; i >= 0; i--) {
        Rule *u = &R->r[i];
        if (u->c1 < c - 4)
            continue;
        if (imin(a1, u->a1) - imax(a0, u->a0) > 0) {
            u->a0 = imin(u->a0, a0);
            u->a1 = imax(u->a1, a1);
            u->c1 = imax(u->c1, c);
            return;
        }
    }
    if (R->n == R->cap) {
        R->cap = R->cap ? 2 * R->cap : 64;
        R->r = realloc(R->r, sizeof(Rule) * (size_t)R->cap);
    }
    R->r[R->n++] = (Rule){a0, a1, c, c};
}

/* Tinta en (x, y) o en sus vecinos a lo ancho del filete (tolera grosor e inclinación). */
static int ink3(const Bin *b, int x, int y, int vertical)
{
    const uint8_t *px = b->px;
    int W = b->w, H = b->h;
    if (vertical) {
        if (px[(size_t)y * W + x]) return 1;
        if (x > 0 && px[(size_t)y * W + x - 1]) return 1;
        if (x + 1 < W && px[(size_t)y * W + x + 1]) return 1;
    } else {
        if (px[(size_t)y * W + x]) return 1;
        if (y > 0 && px[(size_t)(y - 1) * W + x]) return 1;
        if (y + 1 < H && px[(size_t)(y + 1) * W + x]) return 1;
    }
    return 0;
}

static void find_rules(const Bin *b, Rect z, int vertical, int minlen, Rules *R)
{
    int c0 = vertical ? z.x0 : z.y0, c1 = vertical ? z.x1 : z.y1;
    int a0 = vertical ? z.y0 : z.x0, a1 = vertical ? z.y1 : z.x1;
    for (int c = c0; c <= c1; c++) {
        int start = -1, last = -1;
        for (int a = a0; a <= a1 + 4; a++) {
            int ink = a <= a1 && (vertical ? ink3(b, c, a, 1) : ink3(b, a, c, 0));
            if (ink) {
                if (start < 0)
                    start = a;
                last = a;
            } else if (start >= 0 && a - last > 3) {   /* huecos de hasta 3 píxeles */
                if (last - start + 1 >= imax(20, minlen / 3))   /* tramos: se unen después */
                    rules_add(R, start, last, c);
                start = -1;
            }
        }
    }
    /* tramos del mismo filete separados por un desconchón o por un signo que lo toca */
    int gapmax = imax(12, (a1 - a0) / 30);
    for (int again = 1; again;) {
        again = 0;
        for (int i = 0; i < R->n; i++)
            for (int j = i + 1; j < R->n; j++) {
                Rule *u = &R->r[i], *v = &R->r[j];
                if (imin(u->c1, v->c1) - imax(u->c0, v->c0) < -3)
                    continue;
                int gap = imax(u->a0, v->a0) - imin(u->a1, v->a1);
                if (gap > gapmax)
                    continue;
                u->a0 = imin(u->a0, v->a0);
                u->a1 = imax(u->a1, v->a1);
                u->c0 = imin(u->c0, v->c0);
                u->c1 = imax(u->c1, v->c1);
                R->r[j] = R->r[--R->n];
                again = 1;
                j--;
            }
    }
    /* un filete es mucho más largo que grueso (si no, es un signo: N35, Y1...) */
    int k = 0;
    for (int i = 0; i < R->n; i++) {
        Rule u = R->r[i];
        int thick = u.c1 - u.c0 + 1 - 2;
        if (thick < 1)
            thick = 1;
        if (u.a1 - u.a0 + 1 >= minlen && u.a1 - u.a0 + 1 >= 12 * thick)
            R->r[k++] = u;
    }
    R->n = k;
}

static void erase_rules(Bin *b, const Rules *R, int vertical)
{
    int W = b->w, H = b->h;
    for (int i = 0; i < R->n; i++) {
        Rule u = R->r[i];
        for (int a = u.a0; a <= u.a1; a++)
            for (int c = u.c0 - 1; c <= u.c1 + 1; c++) {
                int x = vertical ? c : a, y = vertical ? a : c;
                if (x >= 0 && y >= 0 && x < W && y < H)
                    b->px[(size_t)y * W + x] = 0;
            }
    }
}

typedef struct { Rect r; int lo, hi; } Cell;   /* lo/hi: cerrada por filetes a ambos lados (bits 1: arriba/izq, 2: abajo/der) */
typedef struct { Cell *c; int n, cap; } Cells;

static void cells_add(Cells *C, Rect r, int bounds)
{
    if (r.x1 - r.x0 < 4 || r.y1 - r.y0 < 4)
        return;
    if (C->n == C->cap) {
        C->cap = C->cap ? 2 * C->cap : 64;
        C->c = realloc(C->c, sizeof(Cell) * (size_t)C->cap);
    }
    C->c[C->n++] = (Cell){r, bounds & 3, bounds >> 2};
}

static int cmp_rule(const void *a, const void *b)
{
    const Rule *x = a, *y = b;
    return (x->c0 > y->c0) - (x->c0 < y->c0);
}

/* bounds: bit0 arriba, bit1 abajo, bit2 izquierda, bit3 derecha */
static void split(Rect r, int bounds, const Rules *Hr, const Rules *Vr, Cells *C, int depth)
{
    for (int pass = 0; pass < 2 && depth < 8; pass++) {
        const Rules *R = pass == 0 ? Hr : Vr;
        int vertical = pass == 1;
        int lo = vertical ? r.x0 : r.y0, hi = vertical ? r.x1 : r.y1;
        int alo = vertical ? r.y0 : r.x0, ahi = vertical ? r.y1 : r.x1;
        Rule *sel = malloc(sizeof(Rule) * (size_t)(R->n ? R->n : 1));
        int ns = 0;
        for (int i = 0; i < R->n; i++) {
            Rule u = R->r[i];
            if (u.c0 <= lo + 2 || u.c1 >= hi - 2)
                continue;
            int ov = imin(u.a1, ahi) - imax(u.a0, alo) + 1;
            if (ov >= 0.5f * (ahi - alo + 1))
                sel[ns++] = u;
        }
        if (ns == 0) {
            free(sel);
            continue;
        }
        qsort(sel, (size_t)ns, sizeof(Rule), cmp_rule);
        int from = lo, from_rule = vertical ? (bounds >> 2) & 1 : bounds & 1;
        for (int i = 0; i <= ns; i++) {
            int to = i < ns ? sel[i].c0 - 2 : hi;
            int to_rule = i < ns ? 1 : (vertical ? (bounds >> 3) & 1 : (bounds >> 1) & 1);
            if (to - from >= 4) {
                Rect s = r;
                int nb = bounds;
                if (vertical) {
                    s.x0 = from;
                    s.x1 = to;
                    nb = (bounds & 3) | (from_rule << 2) | (to_rule << 3);
                } else {
                    s.y0 = from;
                    s.y1 = to;
                    nb = (bounds & 12) | from_rule | (to_rule << 1);
                }
                split(s, nb, Hr, Vr, C, depth + 1);
            }
            if (i < ns) {
                from = sel[i].c1 + 2;
                from_rule = 1;
            }
        }
        free(sel);
        return;
    }
    cells_add(C, r, bounds);
}

typedef struct {
    Rect  r;
    int   vertical;
    float thick;
    int   cell;
    float cellq;     /* ancho (o alto) interior de la celda si está cerrada por filetes */
} BandC;
typedef struct { BandC *b; int n, cap; } Bands;

static int cmp_int(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

static int cmp_float(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

static void bands_add(Bands *B, BandC b)
{
    if (B->n == B->cap) {
        B->cap = B->cap ? 2 * B->cap : 64;
        B->b = realloc(B->b, sizeof(BandC) * (size_t)B->cap);
    }
    B->b[B->n++] = b;
}

/* Fracción del perfil (dentro de la tinta) sin apenas tinta: cuanto mayor, más
 * claramente separados están los renglones (o las columnas) en ese eje. */
static float emptiness(const int *prof, int n, int thr)
{
    int e = 0;
    for (int i = 0; i < n; i++)
        e += prof[i] <= thr;
    return n ? (float)e / n : 0;
}

static void analyze_cell(const Page *p, const Cell *c, int ci, int layout, Bands *B)
{
    const Bin *b = &p->bin;
    int W = b->w;
    Rect r = c->r, k = {r.x1, r.y1, r.x0 - 1, r.y0 - 1};
    long cnt = 0;
    for (int y = r.y0; y <= r.y1; y++)
        for (int x = r.x0; x <= r.x1; x++)
            if (b->px[(size_t)y * W + x]) {
                cnt++;
                if (x < k.x0) k.x0 = x;
                if (x > k.x1) k.x1 = x;
                if (y < k.y0) k.y0 = y;
                if (y > k.y1) k.y1 = y;
            }
    if (cnt < 30)
        return;
    int bw = k.x1 - k.x0 + 1, bh = k.y1 - k.y0 + 1;
    int *px = calloc((size_t)bw, sizeof(int)), *py = calloc((size_t)bh, sizeof(int));
    for (int y = k.y0; y <= k.y1; y++)
        for (int x = k.x0; x <= k.x1; x++)
            if (b->px[(size_t)y * W + x]) {
                px[x - k.x0]++;
                py[y - k.y0]++;
            }

    int vertical;
    if (layout == LAYOUT_ROWS)
        vertical = 0;
    else if (layout == LAYOUT_COLS)
        vertical = 1;
    else if (bh >= 2.5f * bw)
        vertical = 1;
    else if (bw >= 2.5f * bh)
        vertical = 0;
    else {
        float ey = emptiness(py, bh, imax(1, bw / 100));
        float ex = emptiness(px, bw, imax(1, bh / 100));
        vertical = ex > ey;
    }

    /* bandas a lo ancho: renglones (perfil en y) o columnas (perfil en x) */
    int n = vertical ? bw : bh, along = vertical ? bh : bw;
    int *prof = vertical ? px : py;
    int thr = imax(2, along / 200);
    typedef struct { int a, b; } Seg;
    Seg *raw = malloc(sizeof(Seg) * (size_t)(n / 2 + 2));
    int nr = 0;
    for (int i = 0; i < n;) {
        if (prof[i] >= thr) {
            int s = i;
            while (i < n && prof[i] >= thr)
                i++;
            if (i - s >= 2)
                raw[nr++] = (Seg){s, i - 1};
        } else {
            i++;
        }
    }
    if (nr > 0) {
        int *hs = malloc(sizeof(int) * (size_t)nr);
        for (int i = 0; i < nr; i++)
            hs[i] = raw[i].b - raw[i].a + 1;
        qsort(hs, (size_t)nr, sizeof(int), cmp_int);
        float ref = (float)hs[(nr * 3) / 4];
        free(hs);
        int nm = 0;
        for (int i = 0; i < nr; i++) {   /* une signos apilados con hueco entre medias */
            if (nm > 0) {
                int gap = raw[i].a - raw[nm - 1].b - 1, tot = raw[i].b - raw[nm - 1].a + 1;
                if (gap < 0.35f * ref && tot < 1.6f * ref) {
                    raw[nm - 1].b = raw[i].b;
                    continue;
                }
            }
            raw[nm++] = raw[i];
        }
        /* la celda cerrada por filetes a ambos lados da el ancho de la columna */
        int closed = vertical ? (c->hi & 1) && (c->hi & 2) : (c->lo & 1) && (c->lo & 2);
        float inner = vertical ? (float)(r.x1 - r.x0 + 1) : (float)(r.y1 - r.y0 + 1);
        for (int i = 0; i < nm; i++) {
            BandC bc;
            bc.vertical = vertical;
            bc.thick = (float)(raw[i].b - raw[i].a + 1);
            bc.cell = ci;
            bc.cellq = (closed && nm == 1) ? inner : 0;
            /* extensión de la tinta a lo largo de la banda */
            int lo = INT32_MAX, hi = -1;
            for (int t = raw[i].a; t <= raw[i].b; t++)
                for (int a = 0; a < along; a++) {
                    int x = vertical ? k.x0 + t : k.x0 + a, y = vertical ? k.y0 + a : k.y0 + t;
                    if (b->px[(size_t)y * W + x]) {
                        if (a < lo) lo = a;
                        if (a > hi) hi = a;
                    }
                }
            if (hi < 0)
                continue;
            if (vertical)
                bc.r = (Rect){k.x0 + raw[i].a, k.y0 + lo, k.x0 + raw[i].b, k.y0 + hi};
            else
                bc.r = (Rect){k.x0 + lo, k.y0 + raw[i].a, k.x0 + hi, k.y0 + raw[i].b};
            bands_add(B, bc);
        }
    }
    free(raw);
    free(px);
    free(py);
}

/* Banda demasiado gruesa para ser un renglón (texto pegado a manchas, a la
 * escena o a otro renglón): se vuelve a cortar por los valles del perfil, con
 * un umbral relativo, y se quedan los trozos que tienen grosor de texto. */
static void resplit(const Page *p, const BandC *bc, float qg, Bands *out)
{
    const Bin *b = &p->bin;
    int W = b->w;
    Rect r = bc->r;
    int vertical = bc->vertical;
    int n = vertical ? r.x1 - r.x0 + 1 : r.y1 - r.y0 + 1;
    int *prof = calloc((size_t)n, sizeof(int)), mx = 0;
    for (int y = r.y0; y <= r.y1; y++)
        for (int x = r.x0; x <= r.x1; x++)
            if (b->px[(size_t)y * W + x])
                prof[vertical ? x - r.x0 : y - r.y0]++;
    for (int i = 0; i < n; i++)
        if (prof[i] > mx)
            mx = prof[i];
    int thr = imax(2, mx / 8);
    for (int i = 0; i < n;) {
        if (prof[i] < thr) {
            i++;
            continue;
        }
        int s0 = i;
        while (i < n && prof[i] >= thr)
            i++;
        int t = i - s0;
        if (t < 0.5f * qg || t > 1.6f * qg)
            continue;
        BandC nb = *bc;
        nb.thick = (float)t;
        nb.cellq = 0;
        if (vertical) {
            nb.r.x0 = r.x0 + s0;
            nb.r.x1 = r.x0 + i - 1;
        } else {
            nb.r.y0 = r.y0 + s0;
            nb.r.y1 = r.y0 + i - 1;
        }
        bands_add(out, nb);
    }
    free(prof);
}

int layout_inscription(Page *p, const Options *o)
{
    Bin *b = &p->bin;
    int W = b->w, H = b->h;
    Rect z = {0, 0, W - 1, H - 1};
    if (p->zone.x1 >= 0)
        z = (Rect){imax(0, p->zone.x0), imax(0, p->zone.y0), imin(W - 1, p->zone.x1), imin(H - 1, p->zone.y1)};
    int zw = z.x1 - z.x0 + 1, zh = z.y1 - z.y0 + 1;

    Rules Hr = {0}, Vr = {0};
    find_rules(b, z, 0, imax(40, (int)(0.3f * zw)), &Hr);
    find_rules(b, z, 1, imax(40, (int)(0.3f * zh)), &Vr);
    erase_rules(b, &Hr, 0);
    erase_rules(b, &Vr, 1);

    Cells C = {0};
    split(z, 0, &Hr, &Vr, &C, 0);
    int nh = Hr.n, nv = Vr.n;
    if (getenv("HIEROOCR_DEPURAR")) {
        for (int i = 0; i < Hr.n; i++)
            fprintf(stderr, "filete H y=%d-%d x=%d-%d\n", Hr.r[i].c0, Hr.r[i].c1, Hr.r[i].a0, Hr.r[i].a1);
        for (int i = 0; i < Vr.n; i++)
            fprintf(stderr, "filete V x=%d-%d y=%d-%d\n", Vr.r[i].c0, Vr.r[i].c1, Vr.r[i].a0, Vr.r[i].a1);
    }
    free(Hr.r);
    free(Vr.r);

    Bands B = {0};
    const char *dbg = getenv("HIEROOCR_DEPURAR");
    for (int i = 0; i < C.n; i++) {
        int before = B.n;
        analyze_cell(p, &C.c[i], i, o->layout, &B);
        if (dbg) {
            Rect r = C.c[i].r;
            fprintf(stderr, "celda %d: (%d,%d)-(%d,%d) filetes %d%d, %d bandas:", i, r.x0, r.y0, r.x1, r.y1,
                    C.c[i].lo, C.c[i].hi, B.n - before);
            for (int k = before; k < B.n; k++)
                fprintf(stderr, " %s(%d,%d)-(%d,%d)/%.0f", B.b[k].vertical ? "C" : "R", B.b[k].r.x0, B.b[k].r.y0,
                        B.b[k].r.x1, B.b[k].r.y1, B.b[k].thick);
            fprintf(stderr, "\n");
        }
    }
    free(C.c);
    if (B.n == 0) {
        p->lines = NULL;
        p->nlines = 0;
        p->line_h = 0;
        return 0;
    }

    /* cuadrado típico: el grosor de las bandas alargadas (renglones o columnas de
     * verdad), con la mediana ponderada por su longitud para que no pesen los restos */
    typedef struct { float t, w; } TW;
    TW *ts = malloc(sizeof(TW) * (size_t)B.n);
    int nt = 0;
    double wsum = 0;
    for (int pass = 0; pass < 2 && nt == 0; pass++)
        for (int i = 0; i < B.n; i++) {
            BandC *bc = &B.b[i];
            float len = bc->vertical ? bc->r.y1 - bc->r.y0 + 1 : bc->r.x1 - bc->r.x0 + 1;
            if (pass == 0 && len < 2.0f * bc->thick)
                continue;
            float t = bc->cellq > 0 ? fmaxf(bc->thick, fminf(bc->cellq, 1.25f * bc->thick)) : bc->thick;
            ts[nt++] = (TW){t, len};
            wsum += len;
        }
    qsort(ts, (size_t)nt, sizeof(TW), cmp_float);   /* t es el primer campo */
    float qg = ts[nt - 1].t;
    double acc = 0;
    for (int i = 0; i < nt; i++) {
        acc += ts[i].w;
        if (acc >= 0.5 * wsum) {
            qg = ts[i].t;
            break;
        }
    }
    free(ts);
    if (dbg)
        fprintf(stderr, "cuadrado típico: %.1f px; filetes: %d horizontales, %d verticales\n", qg, nh, nv);

    /* bandas demasiado gruesas: otra oportunidad */
    Bands B2 = {0};
    for (int i = 0; i < B.n; i++) {
        BandC *bc = &B.b[i];
        float q = bc->cellq > 0 ? fmaxf(bc->thick, fminf(bc->cellq, 1.25f * bc->thick)) : bc->thick;
        if (q > 2.2f * qg && q < 12.0f * qg)
            resplit(p, bc, qg, &B2);
        else
            bands_add(&B2, *bc);
    }
    free(B.b);
    B = B2;

    p->lines = malloc(sizeof(Line) * (size_t)(B.n ? B.n : 1));
    p->nlines = 0;
    for (int i = 0; i < B.n; i++) {
        BandC *bc = &B.b[i];
        float q = bc->cellq > 0 ? fmaxf(bc->thick, fminf(bc->cellq, 1.25f * bc->thick)) : bc->thick;
        if (q < 0.4f * qg || q > 2.2f * qg)        /* figuras, escenas, restos */
            continue;
        float len = bc->vertical ? bc->r.y1 - bc->r.y0 + 1 : bc->r.x1 - bc->r.x0 + 1;
        if (len < 0.5f * qg)
            continue;
        if (q < 0.8f * qg)   /* banda de signos bajos o estrechos: el cuadrado sigue siendo el de la página */
            q = 0.8f * qg;
        Rect r = bc->r;
        r.x0 = imax(z.x0, r.x0 - 2);
        r.y0 = imax(z.y0, r.y0 - 2);
        r.x1 = imin(z.x1, r.x1 + 2);
        r.y1 = imin(z.y1, r.y1 + 2);
        p->lines[p->nlines++] = (Line){r, bc->vertical, 0, q};
    }
    free(B.b);
    p->line_h = qg;
    return p->nlines;
}
