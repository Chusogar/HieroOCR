/*
 * Generación del texto en Manuel de Codage.
 *
 * Dentro de un renglón los signos se agrupan en "columnas" (cuadrados): los que
 * se solapan horizontalmente van apilados con ':' y, dentro de un mismo piso,
 * los que se solapan verticalmente van juntos con '*'. Las columnas se separan
 * con '-', cada renglón termina en '!' y cada página en '!!'.
 * Los tramos subrayados se envuelven en $r ... $b.
 */
#include "hieroocr.h"

#include <stdlib.h>
#include <string.h>

void str_puts(Str *s, const char *t)
{
    size_t l = strlen(t);
    if (s->n + l + 1 > s->cap) {
        size_t c = s->cap ? s->cap * 2 : 1024;
        while (c < s->n + l + 1)
            c *= 2;
        s->s = realloc(s->s, c);
        s->cap = c;
    }
    memcpy(s->s + s->n, t, l + 1);
    s->n += l;
}

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

typedef struct { int idx; float key; } Item;

static int cmp_item(const void *a, const void *b)
{
    const Item *x = a, *y = b;
    return (x->key > y->key) - (x->key < y->key);
}

static const Page *g_page;   /* para los comparadores de qsort */
static int g_rtl;

static int cmp_y(const void *a, const void *b)
{
    int ya = g_page->g[*(const int *)a].r.y0, yb = g_page->g[*(const int *)b].r.y0;
    return (ya > yb) - (ya < yb);
}

static int cmp_x(const void *a, const void *b)
{
    const Rect *ra = &g_page->g[*(const int *)a].r, *rb = &g_page->g[*(const int *)b].r;
    int xa = g_rtl ? -ra->x1 : ra->x0, xb = g_rtl ? -rb->x1 : rb->x0;
    return (xa > xb) - (xa < xb);
}

/*
 * Estructura de un renglón o de una columna en orden de lectura:
 *   ord[]   índices de los signos;
 *   quad[k] cuadrado al que pertenece ord[k];
 *   floor[k] piso dentro del cuadrado (pisos separados por ':', signos de un
 *           mismo piso por '*').
 * En un renglón, un cuadrado son los signos que se solapan en horizontal; en
 * una columna, los que se solapan en vertical (van uno al lado del otro).
 */
static int line_structure(const Page *p, int line, int *ord, int *quad, int *floor)
{
    const Line *ln = &p->lines[line];
    int vertical = ln->vertical, rtl = ln->rtl;
    Item *it = malloc(sizeof(Item) * (size_t)(p->ng ? p->ng : 1));
    int n = 0;
    for (int i = 0; i < p->ng; i++) {
        const Glyph *g = &p->g[i];
        if (!g->alive || g->line != line)
            continue;
        float key = vertical ? (g->r.y0 + g->r.y1) * 0.5f : (g->r.x0 + g->r.x1) * 0.5f * (rtl ? -1.0f : 1.0f);
        it[n++] = (Item){i, key};
    }
    qsort(it, (size_t)n, sizeof(Item), cmp_item);
    g_page = p;
    g_rtl = rtl;
    int k = 0, no = 0, nq = 0;
    while (k < n) {
        int s = k;
        Rect c = p->g[it[k].idx].r;
        k++;
        while (k < n) {
            Rect r = p->g[it[k].idx].r;
            int ov, mw;
            if (vertical) {
                ov = imin(r.y1, c.y1) - imax(r.y0, c.y0) + 1;
                mw = imin(r.y1 - r.y0 + 1, c.y1 - c.y0 + 1);
                if (ov <= 0.3f * mw)
                    break;
            } else {
                ov = imin(r.x1, c.x1) - imax(r.x0, c.x0) + 1;
                mw = imin(r.x1 - r.x0 + 1, c.x1 - c.x0 + 1);
                if (ov <= 0.45f * mw)
                    break;
            }
            c.x0 = imin(c.x0, r.x0);
            c.x1 = imax(c.x1, r.x1);
            c.y0 = imin(c.y0, r.y0);
            c.y1 = imax(c.y1, r.y1);
            k++;
        }
        int m = k - s, *mem = ord + no;
        for (int j = 0; j < m; j++)
            mem[j] = it[s + j].idx;
        int nf = 0;
        if (vertical) {
            qsort(mem, (size_t)m, sizeof(int), cmp_x);   /* un solo piso, uno al lado del otro */
            for (int j = 0; j < m; j++)
                floor[no + j] = 0;
        } else {
            qsort(mem, (size_t)m, sizeof(int), cmp_y);
            for (int a = 0; a < m;) {
                int rs = a, ry0 = p->g[mem[a]].r.y0, ry1 = p->g[mem[a]].r.y1;
                a++;
                while (a < m) {
                    Rect r = p->g[mem[a]].r;
                    int ov = imin(r.y1, ry1) - imax(r.y0, ry0) + 1;
                    int mh = imin(r.y1 - r.y0 + 1, ry1 - ry0 + 1);
                    if (ov <= 0.3f * mh)
                        break;
                    ry0 = imin(ry0, r.y0);
                    ry1 = imax(ry1, r.y1);
                    a++;
                }
                qsort(mem + rs, (size_t)(a - rs), sizeof(int), cmp_x);
                for (int j = rs; j < a; j++)
                    floor[no + j] = nf;
                nf++;
            }
        }
        for (int j = 0; j < m; j++)
            quad[no + j] = nq;
        nq++;
        no += m;
    }
    free(it);
    return no;
}

/* Texto dentro de +t...+s o +l...+s: sin lo que cortaría el MdC («+», «!», saltos). */
static void put_text(Str *out, const char *s)
{
    char b[512];
    size_t k = 0;
    for (; *s && k + 1 < sizeof b; s++)
        b[k++] = (*s == '+' || *s == '!' || *s == '\n' || *s == '\r' || *s == '\t') ? ' ' : *s;
    b[k] = 0;
    str_puts(out, b);
}

void line_to_mdc(const Page *p, int line, const Options *o, Str *out)
{
    int cap = p->ng ? p->ng : 1;
    int *ord = malloc(sizeof(int) * (size_t)cap), *quad = malloc(sizeof(int) * (size_t)cap);
    int *flo = malloc(sizeof(int) * (size_t)cap);
    int n = line_structure(p, line, ord, quad, flo);
    /* traducciones de la página en este renglón: van tras el último de sus signos */
    int *an_last = p->nan ? malloc(sizeof(int) * (size_t)p->nan) : NULL;
    for (int a = 0; a < p->nan; a++) {
        an_last[a] = -1;
        const Annot *an = &p->an[a];
        if (an->line != line)
            continue;
        for (int j = 0; j < n; j++) {
            Rect r = p->g[ord[j]].r;
            int cx = (r.x0 + r.x1) / 2, cy = (r.y0 + r.y1) / 2;
            if (cx >= an->r.x0 && cx <= an->r.x1 && cy >= an->r.y0 && cy <= an->r.y1)
                an_last[a] = j;
        }
    }
    int in_r = 0;
    for (int k = 0; k < n;) {
        int s = k;
        while (k < n && quad[k] == quad[s])
            k++;
        Str col = {0};
        int nul = 0, unc = 0;
        for (int j = s; j < k; j++) {
            const Glyph *g = &p->g[ord[j]];
            if (j > s)
                str_puts(&col, flo[j] != flo[j - 1] ? ":" : "*");
            str_puts(&col, g->code[0] ? g->code : "?");
            nul += g->underlined;
            if (!g->manual && g->score > o->uncertain_thr)
                unc++;
        }
        int ul = nul * 2 > k - s;
        if (ul && !in_r) {
            str_puts(out, "$r-");
            in_r = 1;
        } else if (!ul && in_r) {
            str_puts(out, "$b-");
            in_r = 0;
        }
        str_puts(out, col.s ? col.s : "");
        str_puts(out, "-");
        free(col.s);
        if (o->mark_uncertain && unc)
            str_puts(out, "++?+s-");
        for (int a = 0; a < p->nan; a++)
            if (an_last[a] >= s && an_last[a] < k) {
                str_puts(out, "+t");
                put_text(out, p->an[a].mdc[0] ? p->an[a].mdc : p->an[a].tr);
                str_puts(out, "+s-");
                if (p->an[a].trad[0]) {
                    str_puts(out, "+l");
                    put_text(out, p->an[a].trad);
                    str_puts(out, "+s-");
                }
            }
    }
    free(an_last);
    if (in_r)
        str_puts(out, "$b-");
    free(ord);
    free(quad);
    free(flo);
}

/* Índices de los signos del renglón (o de la columna) en el orden en que
 * aparecen en el MdC. */
int line_glyph_order(const Page *p, int line, const Options *o, int *out)
{
    (void)o;
    int cap = p->ng ? p->ng : 1;
    int *quad = malloc(sizeof(int) * (size_t)cap), *flo = malloc(sizeof(int) * (size_t)cap);
    int n = line_structure(p, line, out, quad, flo);
    free(quad);
    free(flo);
    return n;
}

void page_to_mdc(const Page *p, const Options *o, Str *out, int last_page)
{
    (void)last_page;
    Str pg = {0};
    for (int L = 0; L < p->nlines; L++) {
        size_t before = pg.n;
        line_to_mdc(p, L, o, &pg);
        if (pg.n > before) {
            str_puts(&pg, "!\n");
            if (o->reading && dict_loaded()) {
                Str r = {0};
                line_reading(p, L, o, &r);
                if (r.s) {
                    str_puts(&pg, "++");
                    str_puts(&pg, r.s);
                    str_puts(&pg, "+s\n");
                }
                free(r.s);
            }
        }
    }
    if (pg.n >= 2 && pg.s[pg.n - 2] == '!' && pg.s[pg.n - 1] == '\n') {
        pg.s[--pg.n] = 0;          /* "!\n" -> "!!\n" al final de la página */
        str_puts(&pg, "!\n");
    }
    if (pg.s)
        str_puts(out, pg.s);
    free(pg.s);
}
