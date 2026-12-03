/*
 * Segmentación de la página.
 *
 * Páginas de libro (escaneadas o fotografiadas):
 *   1. renglones por perfil de proyección horizontal;
 *   2. eliminación de subrayados (se recuerdan para marcar $r ... $b);
 *   3. componentes conexas con un radio de unión pequeño (une trazos rotos);
 *   4. cada componente que sobrevive a los filtros es un signo.
 * Si así no sale un texto creíble (o se pide), la imagen se trata como una
 * inscripción: umbral local, filetes, renglones y columnas (layout.c).
 */
#include "hieroocr.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

static int cmp_int(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

static int find_lines(Page *p)
{
    int W = p->bin.w, H = p->bin.h;
    int *prof = calloc((size_t)H, sizeof(int));
    for (int y = 0; y < H; y++) {
        const uint8_t *row = p->bin.px + (size_t)y * W;
        for (int x = 0; x < W; x++)
            prof[y] += row[x];
    }
    int thr = W / 400;
    if (thr < 2)
        thr = 2;

    Band *raw = malloc(sizeof(Band) * (size_t)(H / 2 + 2));
    int nr = 0;
    for (int y = 0; y < H;) {
        if (prof[y] >= thr) {
            int s = y;
            while (y < H && prof[y] >= thr)
                y++;
            if (y - s >= 2)
                raw[nr++] = (Band){s, y - 1};
        } else {
            y++;
        }
    }
    free(prof);
    if (nr == 0) {
        free(raw);
        p->lines = NULL;
        p->nlines = 0;
        p->line_h = 0;
        return 0;
    }

    /* Altura de referencia: percentil 75 de las bandas brutas. */
    int *hs = malloc(sizeof(int) * (size_t)nr);
    for (int i = 0; i < nr; i++)
        hs[i] = raw[i].y1 - raw[i].y0 + 1;
    qsort(hs, (size_t)nr, sizeof(int), cmp_int);
    float ref = (float)hs[(nr * 3) / 4];
    free(hs);

    /* Une fragmentos de un mismo renglón (signos apilados con hueco entre medias). */
    Band *m = malloc(sizeof(Band) * (size_t)nr);
    int nm = 0;
    for (int i = 0; i < nr; i++) {
        if (nm > 0) {
            Band *c = &m[nm - 1];
            int gap = raw[i].y0 - c->y1 - 1;
            int tot = raw[i].y1 - c->y0 + 1;
            if (gap < 0.35f * ref && tot < 1.6f * ref) {
                c->y1 = raw[i].y1;
                continue;
            }
        }
        m[nm++] = raw[i];
    }
    free(raw);

    hs = malloc(sizeof(int) * (size_t)nm);
    int k = 0;
    for (int i = 0; i < nm; i++) {
        int h = m[i].y1 - m[i].y0 + 1;
        if (h >= 0.5f * ref)
            hs[k++] = h;
    }
    qsort(hs, (size_t)k, sizeof(int), cmp_int);
    float lh = k ? (float)hs[k / 2] : ref;
    free(hs);

    /* Descarta bandas muy bajas (números de página, manchas). */
    p->lines = malloc(sizeof(Line) * (size_t)nm);
    p->nlines = 0;
    int rx0 = p->zone.x1 >= 0 ? imax(0, p->zone.x0) : 0, rx1 = p->zone.x1 >= 0 ? imin(W - 1, p->zone.x1) : W - 1;
    for (int i = 0; i < nm; i++)
        if (m[i].y1 - m[i].y0 + 1 >= 0.45f * lh)
            p->lines[p->nlines++] = (Line){{rx0, m[i].y0, rx1, m[i].y1}, 0, 0, lh};
    free(m);
    p->line_h = lh;
    return p->nlines;
}

static void add_underline(Page *p, int line, int x0, int x1, int y)
{
    for (int i = 0; i < p->nul; i++) {
        Underline *u = &p->ul[i];
        if (u->line != line || y > u->y1 + 4 || y < u->y0 - 4)
            continue;
        int ov = imin(x1, u->x1) - imax(x0, u->x0);
        if (ov > 0.5f * (x1 - x0)) {
            u->x0 = imin(u->x0, x0);
            u->x1 = imax(u->x1, x1);
            u->y0 = imin(u->y0, y);
            u->y1 = imax(u->y1, y);
            return;
        }
    }
    if (p->nul == p->capul) {
        p->capul = p->capul ? p->capul * 2 : 32;
        p->ul = realloc(p->ul, sizeof(Underline) * (size_t)p->capul);
    }
    p->ul[p->nul++] = (Underline){line, x0, x1, y, y};
}

/* Un trazo horizontal más largo que 1,2 renglones no es un signo: es un subrayado. */
static void remove_underlines(Page *p)
{
    int W = p->bin.w;
    int minrun = (int)(1.2f * p->line_h);
    if (minrun < 20)
        minrun = 20;
    for (int L = 0; L < p->nlines; L++) {
        const Line *ln = &p->lines[L];
        if (ln->vertical)
            continue;
        for (int y = ln->r.y0; y <= ln->r.y1; y++) {
            uint8_t *row = p->bin.px + (size_t)y * W;
            for (int x = ln->r.x0; x <= ln->r.x1;) {
                if (!row[x]) {
                    x++;
                    continue;
                }
                int s = x;
                while (x <= ln->r.x1 && row[x])
                    x++;
                if (x - s >= minrun) {
                    /* borra el trazo y sus bordes (filas vecinas más cortas) */
                    for (int yy = y - 2; yy <= y + 2; yy++) {
                        if (yy < 0 || yy >= p->bin.h)
                            continue;
                        uint8_t *rr = p->bin.px + (size_t)yy * W;
                        if (yy == y) {
                            memset(rr + s, 0, (size_t)(x - s));
                            continue;
                        }
                        /* en las vecinas sólo se borran tramos horizontales largos */
                        for (int xx = s; xx < x;) {
                            if (!rr[xx]) { xx++; continue; }
                            int s2 = xx;
                            while (xx < x && rr[xx]) xx++;
                            if (xx - s2 >= minrun / 4)
                                memset(rr + s2, 0, (size_t)(xx - s2));
                        }
                    }
                    add_underline(p, L, s, x - 1, y);
                }
            }
        }
    }
}

static int uf_find(int *par, int x)
{
    while (par[x] != x) {
        par[x] = par[par[x]];
        x = par[x];
    }
    return x;
}

/* Componentes conexas: dos píxeles de tinta a distancia <= R (Chebyshev) quedan unidos. */
static void label_components(Page *p, int R, Rect **rects, int **areas)
{
    int W = p->bin.w, H = p->bin.h;
    size_t N = (size_t)W * H;
    const uint8_t *b = p->bin.px;
    int *par = malloc(N * sizeof(int));
    for (size_t i = 0; i < N; i++)
        par[i] = b[i] ? (int)i : -1;

    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            size_t i = (size_t)y * W + x;
            if (!b[i])
                continue;
            for (int dy = 0; dy <= R; dy++) {
                int ny = y + dy;
                if (ny >= H)
                    break;
                for (int dx = -R; dx <= R; dx++) {
                    if (dy == 0 && dx <= 0)
                        continue;
                    int nx = x + dx;
                    if (nx < 0 || nx >= W)
                        continue;
                    size_t j = (size_t)ny * W + nx;
                    if (!b[j])
                        continue;
                    int ra = uf_find(par, (int)i), rb = uf_find(par, (int)j);
                    if (ra != rb) {
                        /* la raíz es siempre el índice menor del conjunto */
                        if (ra < rb) par[rb] = ra;
                        else         par[ra] = rb;
                    }
                }
            }
        }
    }

    int *lab = malloc(N * sizeof(int));
    int nc = 0;
    for (size_t i = 0; i < N; i++) {
        if (par[i] < 0) {
            lab[i] = -1;
            continue;
        }
        int r = uf_find(par, (int)i);
        lab[i] = (r == (int)i) ? nc++ : lab[r];
    }
    free(par);

    Rect *rc = malloc(sizeof(Rect) * (size_t)(nc ? nc : 1));
    int *ar = calloc((size_t)(nc ? nc : 1), sizeof(int));
    for (int c = 0; c < nc; c++)
        rc[c] = (Rect){W, H, -1, -1};
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int c = lab[(size_t)y * W + x];
            if (c < 0)
                continue;
            Rect *r = &rc[c];
            if (x < r->x0) r->x0 = x;
            if (y < r->y0) r->y0 = y;
            if (x > r->x1) r->x1 = x;
            if (y > r->y1) r->y1 = y;
            ar[c]++;
        }
    }
    p->label = lab;
    p->ncomp = nc;
    *rects = rc;
    *areas = ar;
}

typedef struct { int comp, line; float key; } GTmp;

static int cmp_gtmp(const void *a, const void *b)
{
    const GTmp *x = a, *y = b;
    if (x->line != y->line)
        return x->line - y->line;
    return (x->key > y->key) - (x->key < y->key);
}

/* Renglón o columna que contiene el punto (-1 si ninguno). */
static int line_at(const Page *p, int x, int y)
{
    for (int l = 0; l < p->nlines; l++) {
        Rect r = p->lines[l].r;
        if (x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1)
            return l;
    }
    return -1;
}

static void build_glyphs(Page *p, const Rect *rc, const int *ar, int min_area)
{
    GTmp *tmp = malloc(sizeof(GTmp) * (size_t)(p->ncomp ? p->ncomp : 1));
    int nt = 0;
    for (int c = 0; c < p->ncomp; c++) {
        Rect r = rc[c];
        int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
        if (ar[c] < min_area)
            continue;
        int L = line_at(p, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2);
        if (L < 0)
            continue;
        const Line *ln = &p->lines[L];
        float q = ln->q;
        /* a lo ancho del renglón (o de la columna) y a lo largo */
        int across = ln->vertical ? w : h, along = ln->vertical ? h : w;
        if (across > 1.7f * q || along > 3.0f * q)      /* marcas de lápiz, viñetas, figuras... */
            continue;
        if (w < 0.05f * q && h < 0.05f * q)             /* motas */
            continue;
        if (!ln->vertical && h <= 3 && h < 0.05f * q && w > 4 * h)  /* restos de subrayado o de pauta */
            continue;
        if (p->insc) {
            /* en piedra o papiro hay mucho más ruido que en una página impresa */
            if (ar[c] < 0.004f * q * q || (w < 0.12f * q && h < 0.12f * q))
                continue;
        }
        float key = ln->vertical ? (r.y0 + r.y1) * 0.5f : (r.x0 + r.x1) * 0.5f;
        tmp[nt++] = (GTmp){c, L, key};
    }
    qsort(tmp, (size_t)nt, sizeof(GTmp), cmp_gtmp);

    p->comp_glyph = malloc(sizeof(int) * (size_t)(p->ncomp ? p->ncomp : 1));
    for (int c = 0; c < p->ncomp; c++)
        p->comp_glyph[c] = -1;
    p->capg = nt ? nt : 1;
    p->g = calloc((size_t)p->capg, sizeof(Glyph));
    p->ng = nt;
    for (int i = 0; i < nt; i++) {
        Glyph *g = &p->g[i];
        g->r = rc[tmp[i].comp];
        g->line = tmp[i].line;
        g->alive = 1;
        g->score = 1.0f;
        p->comp_glyph[tmp[i].comp] = i;
    }
    free(tmp);
}

/* Borra la tinta fuera de la zona elegida. */
static void apply_roi(Page *p)
{
    if (p->zone.x1 < 0)
        return;
    int W = p->bin.w, H = p->bin.h;
    for (int y = 0; y < H; y++) {
        uint8_t *row = p->bin.px + (size_t)y * W;
        if (y < p->zone.y0 || y > p->zone.y1) {
            memset(row, 0, (size_t)W);
            continue;
        }
        for (int x = 0; x < W; x++)
            if (x < p->zone.x0 || x > p->zone.x1)
                row[x] = 0;
    }
}

static void extract_glyphs(Page *p, const Options *o)
{
    int R = o->join > 0 ? o->join : (int)lroundf(p->line_h * (p->insc ? 0.025f : 0.02f));
    if (R < 1)
        R = 1;
    int min_area = o->min_area > 0 ? o->min_area : (int)(p->line_h * p->line_h * 0.0008f);
    if (min_area < 4)
        min_area = 4;
    Rect *rc;
    int *ar;
    label_components(p, R, &rc, &ar);
    build_glyphs(p, rc, ar, min_area);
    free(rc);
    free(ar);
}

static void clear_segmentation(Page *p)
{
    free(p->bin.px);
    p->bin.px = NULL;
    free(p->label);
    p->label = NULL;
    free(p->comp_glyph);
    p->comp_glyph = NULL;
    free(p->lines);
    p->lines = NULL;
    p->nlines = 0;
    free(p->ul);
    p->ul = NULL;
    p->nul = p->capul = 0;
    free(p->g);
    p->g = NULL;
    p->ng = p->capg = 0;
    p->ncomp = 0;
}

/*
 * En una inscripción, las escenas (figuras, mesas de ofrendas) también dan
 * bandas con el grosor de un renglón. Se quitan los renglones y columnas con
 * pocos signos para su longitud o cuya tinta es casi toda de piezas demasiado
 * grandes para ser signos.
 */
static void prune_lines(Page *p)
{
    int n = p->nlines, W = p->bin.w;
    if (n == 0)
        return;
    int *keep = malloc(sizeof(int) * (size_t)n), *ng = calloc((size_t)n, sizeof(int));
    for (int i = 0; i < p->ng; i++)
        ng[p->g[i].line]++;
    int nk = 0;
    for (int l = 0; l < n; l++) {
        const Line *ln = &p->lines[l];
        long tot = 0, used = 0;
        for (int y = ln->r.y0; y <= ln->r.y1; y++)
            for (int x = ln->r.x0; x <= ln->r.x1; x++) {
                int c = p->label[(size_t)y * W + x];
                if (c < 0)
                    continue;
                tot++;
                if (p->comp_glyph[c] >= 0)
                    used++;
            }
        /* longitud cubierta por signos (sin los huecos en blanco), en cuadrados */
        int a0 = ln->vertical ? ln->r.y0 : ln->r.x0, a1 = ln->vertical ? ln->r.y1 : ln->r.x1;
        uint8_t *cov = calloc((size_t)(a1 - a0 + 1), 1);
        for (int i = 0; i < p->ng; i++) {
            if (p->g[i].line != l)
                continue;
            Rect r = p->g[i].r;
            int b0 = ln->vertical ? r.y0 : r.x0, b1 = ln->vertical ? r.y1 : r.x1;
            for (int a = imax(a0, b0); a <= imin(a1, b1); a++)
                cov[a - a0] = 1;
        }
        int c = 0;
        for (int a = 0; a <= a1 - a0; a++)
            c += cov[a];
        free(cov);
        float len = c / (ln->q > 0 ? ln->q : 1);
        int ok = ng[l] > 0 && (ng[l] >= 1.0f * len || len <= 2.0f) &&
                 (used >= 0.75f * tot || (used >= 0.6f * tot && ng[l] >= 3.0f * len));
        if (getenv("HIEROOCR_DEPURAR"))
            fprintf(stderr, "%s %d: %d signos en %.1f cuadrados, tinta en signos %.0f%%%s\n",
                    ln->vertical ? "columna" : "renglón", l + 1, ng[l], len, tot ? 100.0 * used / tot : 0,
                    ok ? "" : " -> descartado");
        keep[l] = ok ? nk++ : -1;
    }
    if (nk < n) {
        for (int l = 0; l < n; l++)
            if (keep[l] >= 0)
                p->lines[keep[l]] = p->lines[l];
        p->nlines = nk;
        int *gmap = malloc(sizeof(int) * (size_t)(p->ng ? p->ng : 1)), k = 0;
        for (int i = 0; i < p->ng; i++) {
            int L = keep[p->g[i].line];
            if (L < 0) {
                gmap[i] = -1;
                continue;
            }
            p->g[k] = p->g[i];
            p->g[k].line = L;
            gmap[i] = k++;
        }
        p->ng = k;
        for (int c = 0; c < p->ncomp; c++)
            if (p->comp_glyph[c] >= 0)
                p->comp_glyph[c] = gmap[p->comp_glyph[c]];
        free(gmap);
    }
    free(keep);
    free(ng);
}

int page_segment(Page *p, const Options *o)
{
    p->insc = 0;
    p->inverted = 0;
    p->skew = 0;
    p->zone = p->roi;
    if (o->kind != KIND_INSC && o->layout != LAYOUT_COLS) {
        /* página de libro: renglones horizontales y umbral global */
        binarize_otsu(&p->gray, &p->bin);
        apply_roi(p);
        if (find_lines(p) > 0) {
            remove_underlines(p);
            extract_glyphs(p, o);
        } else {
            p->ng = 0;
        }
        /* ¿Es un texto creíble? Si no, se prueba como inscripción. */
        if (o->kind == KIND_PAGE || (p->nlines >= 3 && p->ng >= 30)) {
            for (int i = 0; i < p->ng; i++) {
                Glyph *g = &p->g[i];
                int cx = (g->r.x0 + g->r.x1) / 2;
                for (int u = 0; u < p->nul; u++)
                    if (p->ul[u].line == g->line && cx >= p->ul[u].x0 && cx <= p->ul[u].x1)
                        g->underlined = 1;
            }
            if (p->nlines == 0)
                fprintf(stderr, "%s: no se han encontrado renglones de texto\n", p->path);
            return p->ng;
        }
        clear_segmentation(p);
    }

    /* inscripción, papiro, foto de una pared... */
    p->insc = 1;
    p->inverted = binarize_local(&p->gray, &p->zone, &p->bin);
    p->skew = gray_deskew(&p->gray, &p->bin, &p->zone, &p->skew_cx, &p->skew_cy);
    if (p->skew != 0) {
        free(p->bin.px);
        p->inverted = binarize_local(&p->gray, &p->zone, &p->bin);
        fprintf(stderr, "Página %d: enderezada %.1f grados\n", p->pageno, p->skew);
    }
    if (layout_inscription(p, o) == 0) {
        fprintf(stderr, "%s: no se han encontrado renglones ni columnas de texto\n", p->path);
        p->comp_glyph = NULL;
        p->g = NULL;
        p->ng = 0;
        return 0;
    }
    extract_glyphs(p, o);
    prune_lines(p);
    return p->ng;
}

void page_free(Page *p)
{
    gray_free(&p->gray);
    free(p->bin.px);
    free(p->label);
    free(p->comp_glyph);
    free(p->lines);
    free(p->ul);
    free(p->g);
    free(p->an);
    char path[sizeof p->path];
    memcpy(path, p->path, sizeof path);
    int pageno = p->pageno, photo = p->photo;
    Rect roi = p->roi;
    memset(p, 0, sizeof *p);
    memcpy(p->path, path, sizeof path);
    p->pageno = pageno;
    p->photo = photo;
    p->roi = roi;
}

/* Máscara del signo; si flip, reflejada (izquierda <-> derecha). */
static int glyph_mask_flip(const Page *p, int gi, int flip, uint8_t **mask, int *w, int *h)
{
    const Glyph *g = &p->g[gi];
    int W = p->bin.w;
    *w = g->r.x1 - g->r.x0 + 1;
    *h = g->r.y1 - g->r.y0 + 1;
    if (*w <= 0 || *h <= 0)
        return -1;
    *mask = calloc((size_t)(*w) * (*h), 1);
    if (!*mask)
        return -1;
    for (int y = 0; y < *h; y++)
        for (int x = 0; x < *w; x++) {
            int l = p->label[(size_t)(g->r.y0 + y) * W + g->r.x0 + x];
            if (l >= 0 && p->comp_glyph[l] == gi)
                (*mask)[(size_t)y * (*w) + (flip ? *w - 1 - x : x)] = 1;
        }
    return 0;
}

/* Máscara del signo tal como se compara con las plantillas: si el texto va de
 * derecha a izquierda, los signos miran a la derecha y se reflejan. */
int glyph_mask(const Page *p, int gi, uint8_t **mask, int *w, int *h)
{
    int L = p->g[gi].line;
    int flip = L >= 0 && L < p->nlines && p->lines[L].rtl;
    return glyph_mask_flip(p, gi, flip, mask, w, h);
}

int glyph_mask_mirror(const Page *p, int gi, int flip, uint8_t **mask, int *w, int *h)
{
    return glyph_mask_flip(p, gi, flip, mask, w, h);
}

/* Altura del signo respecto al cuadrado del renglón o de la columna. */
float glyph_relh(const Page *p, int gi)
{
    int L = p->g[gi].line;
    float q = (L >= 0 && L < p->nlines && p->lines[L].q > 0) ? p->lines[L].q : p->line_h;
    return q > 0 ? (p->g[gi].r.y1 - p->g[gi].r.y0 + 1) / q : -1.0f;
}

/* Posición del signo a lo largo de su renglón, en el sentido de lectura. */
static int reading_pos(const Page *p, const Glyph *g)
{
    const Line *ln = &p->lines[g->line];
    if (ln->vertical)
        return g->r.y0;
    return ln->rtl ? -g->r.x1 : g->r.x0;
}

/* Une el signo gi con el siguiente del mismo renglón (para corregir signos partidos). */
int glyph_merge_next(Page *p, int gi)
{
    Glyph *a = &p->g[gi];
    int best = -1, bx = 0, ax = reading_pos(p, a);
    for (int j = 0; j < p->ng; j++) {
        Glyph *b = &p->g[j];
        if (j == gi || !b->alive || b->line != a->line)
            continue;
        int bp = reading_pos(p, b);
        if (bp < ax)
            continue;
        if (best < 0 || bp < bx) {
            best = j;
            bx = bp;
        }
    }
    if (best < 0)
        return -1;
    Glyph *b = &p->g[best];
    a->r.x0 = imin(a->r.x0, b->r.x0);
    a->r.y0 = imin(a->r.y0, b->r.y0);
    a->r.x1 = imax(a->r.x1, b->r.x1);
    a->r.y1 = imax(a->r.y1, b->r.y1);
    a->underlined |= b->underlined;
    for (int c = 0; c < p->ncomp; c++)
        if (p->comp_glyph[c] == best)
            p->comp_glyph[c] = gi;
    b->alive = 0;
    return best;
}

/*
 * Signo marcado a mano: toda la tinta del rectángulo r (en coordenadas de la
 * página) pasa a ser un solo signo. Los signos que ya tenían su centro dentro
 * se unen en él, y los trozos de tinta que la segmentación había descartado
 * (más de la mitad de sus píxeles dentro) se le añaden. Devuelve el índice del
 * signo, o -1 si no hay tinta o la página no está reconocida.
 */
int page_mark_glyph(Page *p, Rect r)
{
    if (!p->processed || !p->label || p->nlines <= 0)
        return -1;
    int W = p->bin.w, H = p->bin.h;
    if (r.x0 < 0) r.x0 = 0;
    if (r.y0 < 0) r.y0 = 0;
    if (r.x1 >= W) r.x1 = W - 1;
    if (r.y1 >= H) r.y1 = H - 1;
    if (r.x1 < r.x0 || r.y1 < r.y0)
        return -1;
    int nc = p->ncomp;
    int *tot = calloc((size_t)(nc ? nc : 1), sizeof(int)), *in = calloc((size_t)(nc ? nc : 1), sizeof(int));
    int *bb = malloc(sizeof(int) * 4 * (size_t)(nc ? nc : 1));
    for (int c = 0; c < nc; c++) {
        bb[4 * c] = bb[4 * c + 1] = 1 << 30;
        bb[4 * c + 2] = bb[4 * c + 3] = -1;
    }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int c = p->label[(size_t)y * W + x];
            if (c < 0 || c >= nc)
                continue;
            tot[c]++;
            if (x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1)
                in[c]++;
            int *b = &bb[4 * c];
            if (x < b[0]) b[0] = x;
            if (y < b[1]) b[1] = y;
            if (x > b[2]) b[2] = x;
            if (y > b[3]) b[3] = y;
        }
    /* signos que ya estaban dentro */
    int target = -1;
    Rect box = {1 << 30, 1 << 30, -1, -1};
    for (int i = 0; i < p->ng; i++) {
        Glyph *q = &p->g[i];
        int cx = (q->r.x0 + q->r.x1) / 2, cy = (q->r.y0 + q->r.y1) / 2;
        if (!q->alive || cx < r.x0 || cx > r.x1 || cy < r.y0 || cy > r.y1)
            continue;
        if (target < 0)
            target = i;
        else
            q->alive = 0;
        box.x0 = imin(box.x0, q->r.x0);
        box.y0 = imin(box.y0, q->r.y0);
        box.x1 = imax(box.x1, q->r.x1);
        box.y1 = imax(box.y1, q->r.y1);
    }
    if (target < 0) {   /* un signo nuevo */
        if (p->ng >= p->capg) {
            int cap = p->capg ? 2 * p->capg : 64;
            Glyph *ng = realloc(p->g, sizeof(Glyph) * (size_t)cap);
            if (!ng) {
                free(tot); free(in); free(bb);
                return -1;
            }
            p->g = ng;
            p->capg = cap;
        }
        target = p->ng++;
        memset(&p->g[target], 0, sizeof(Glyph));
        p->g[target].alive = 1;
        p->g[target].score = 1.0f;
        p->g[target].line = -1;
    }
    int any = box.x1 >= 0;
    for (int c = 0; c < nc; c++) {
        int was = p->comp_glyph[c];
        int mine = was >= 0 && was < p->ng && (was == target || (!p->g[was].alive && in[c] > 0 &&
                   2 * in[c] >= tot[c]));
        if (!mine && !(in[c] > 0 && 2 * in[c] >= tot[c]))
            continue;
        if (was >= 0 && was != target && p->g[was].alive)
            continue;   /* tinta de otro signo que sigue vivo */
        p->comp_glyph[c] = target;
        box.x0 = imin(box.x0, bb[4 * c]);
        box.y0 = imin(box.y0, bb[4 * c + 1]);
        box.x1 = imax(box.x1, bb[4 * c + 2]);
        box.y1 = imax(box.y1, bb[4 * c + 3]);
        any = 1;
    }
    free(tot);
    free(in);
    free(bb);
    Glyph *g = &p->g[target];
    if (!any) {
        if (target == p->ng - 1 && g->line < 0)
            p->ng--;
        return -1;
    }
    g->r = box;
    g->manual = 0;
    if (g->line < 0) {   /* el renglón o la columna que lo contiene, o el más cercano */
        int cx = (box.x0 + box.x1) / 2, cy = (box.y0 + box.y1) / 2, best = 0;
        long bd = -1;
        for (int l = 0; l < p->nlines; l++) {
            Rect lr = p->lines[l].r;
            long dx = cx < lr.x0 ? lr.x0 - cx : cx > lr.x1 ? cx - lr.x1 : 0;
            long dy = cy < lr.y0 ? lr.y0 - cy : cy > lr.y1 ? cy - lr.y1 : 0;
            long d = dx * dx + dy * dy;
            if (bd < 0 || d < bd) {
                bd = d;
                best = l;
            }
        }
        g->line = best;
    }
    return target;
}

/*
 * Una vez decidido el sentido de cada renglón o columna: las columnas
 * contiguas que se leen de derecha a izquierda se recorren de derecha a
 * izquierda, y los signos quedan ordenados en el sentido de lectura.
 */
static const Page *g_rp;
static int *g_rkey;

static int cmp_glyph_order(const void *a, const void *b)
{
    int i = *(const int *)a, j = *(const int *)b;
    const Glyph *x = &g_rp->g[i], *y = &g_rp->g[j];
    if (x->line != y->line)
        return x->line - y->line;
    int kx = g_rkey[i], ky = g_rkey[j];
    if (kx != ky)
        return (kx > ky) - (kx < ky);
    return i - j;
}

void page_reorder_lines(Page *p)
{
    int n = p->nlines;
    if (n == 0)
        return;
    int *ord = malloc(sizeof(int) * (size_t)n), *inv = malloc(sizeof(int) * (size_t)n);
    for (int i = 0; i < n; i++)
        ord[i] = i;
    /* grupos de columnas contiguas en la misma franja */
    for (int i = 0; i < n;) {
        if (!p->lines[i].vertical) {
            i++;
            continue;
        }
        int j = i + 1, nr = p->lines[i].rtl;
        while (j < n && p->lines[j].vertical) {
            Rect a = p->lines[j - 1].r, b = p->lines[j].r;
            int ov = imin(a.y1, b.y1) - imax(a.y0, b.y0);
            if (ov < 0.3f * imin(a.y1 - a.y0, b.y1 - b.y0) || b.x0 < a.x0)
                break;
            nr += p->lines[j].rtl;
            j++;
        }
        if (2 * nr > j - i)
            for (int k = 0; k < (j - i) / 2; k++) {
                int t = ord[i + k];
                ord[i + k] = ord[j - 1 - k];
                ord[j - 1 - k] = t;
            }
        i = j;
    }
    Line *nl = malloc(sizeof(Line) * (size_t)n);
    for (int i = 0; i < n; i++) {
        nl[i] = p->lines[ord[i]];
        inv[ord[i]] = i;
    }
    free(p->lines);
    p->lines = nl;
    for (int i = 0; i < p->ng; i++)
        p->g[i].line = inv[p->g[i].line];
    for (int u = 0; u < p->nul; u++)
        p->ul[u].line = inv[p->ul[u].line];

    /* signos en orden de lectura */
    if (p->ng > 0) {
        int *idx = malloc(sizeof(int) * (size_t)p->ng), *key = malloc(sizeof(int) * (size_t)p->ng);
        int *newpos = malloc(sizeof(int) * (size_t)p->ng);
        for (int i = 0; i < p->ng; i++) {
            idx[i] = i;
            const Glyph *g = &p->g[i];
            const Line *ln = &p->lines[g->line];
            key[i] = ln->vertical ? g->r.y0 + g->r.y1 : (ln->rtl ? -(g->r.x0 + g->r.x1) : g->r.x0 + g->r.x1);
        }
        g_rp = p;
        g_rkey = key;
        qsort(idx, (size_t)p->ng, sizeof(int), cmp_glyph_order);
        Glyph *ng = malloc(sizeof(Glyph) * (size_t)p->capg);
        for (int i = 0; i < p->ng; i++) {
            ng[i] = p->g[idx[i]];
            newpos[idx[i]] = i;
        }
        free(p->g);
        p->g = ng;
        for (int c = 0; c < p->ncomp; c++)
            if (p->comp_glyph[c] >= 0)
                p->comp_glyph[c] = newpos[p->comp_glyph[c]];
        free(idx);
        free(key);
        free(newpos);
    }
    free(ord);
    free(inv);
}
