/*
 * Proyectos de HieroOCR (.hieroocr): un solo archivo con las páginas (las
 * imágenes tal cual), los renglones y los signos con sus códigos y
 * correcciones, y las traducciones escritas bajo los jeroglíficos.
 *
 * Formato: líneas de texto UTF-8 y, tras cada «pagina», los bytes de su imagen.
 *
 *   HIEROOCR-PROYECTO 1
 *   opciones <sentido> <texto> <tipo>
 *   paginas <n>
 *   pagina <número> <foto> <procesada> <zona x0 y0 x1 y1> <extensión> <bytes>
 *   <bytes de la imagen>
 *   lineas <n>
 *   L <x0> <y0> <x1> <y1> <columna> <dcha-izda> <cuadrado>
 *   signos <n>
 *   G <x0> <y0> <x1> <y1> <renglón> <vivo> <manual> <subrayado> <puntuación> <código|->
 *   traducciones <n>
 *   T <x0> <y0> <x1> <y1> <renglón>\t<transliteración MdC>\t<transliteración>\t<traducción>
 *   fin
 *
 * Al abrirlo se vuelve a segmentar cada imagen (para tener la tinta de cada
 * signo) y se ponen encima los renglones y signos guardados.
 */
#include "hieroocr.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAGIC "HIEROOCR-PROYECTO"

int is_project_file(const char *path)
{
    if (!path)
        return 0;
    const char *dot = strrchr(path, '.');
    if (dot && strcasecmp(dot, ".hieroocr") == 0)
        return 1;
    FILE *f = fopen(path, "rb");   /* sin extensión (p. ej. lo que llega de otra aplicación) */
    if (!f)
        return 0;
    char b[sizeof MAGIC] = {0};
    size_t n = fread(b, 1, sizeof MAGIC - 1, f);
    fclose(f);
    return n == sizeof MAGIC - 1 && memcmp(b, MAGIC, n) == 0;
}

/* Texto en una sola línea y sin tabuladores. */
static void put_field(FILE *f, const char *s)
{
    for (; s && *s; s++)
        fputc(*s == '\t' || *s == '\n' || *s == '\r' ? ' ' : *s, f);
}

static const char *ext_of(const char *path)
{
    const char *dot = strrchr(path, '.'), *sl = strrchr(path, '/'), *bs = strrchr(path, '\\');
    if (!dot || (sl && sl > dot) || (bs && bs > dot) || strlen(dot + 1) > 8 || !dot[1])
        return "png";
    return dot + 1;
}

int project_save(const Doc *d, const Options *o, const char *path)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return -1;
    fprintf(f, MAGIC " 1\nopciones %d %d %d\npaginas %d\n", o->dir, o->layout, o->kind, d->np);
    int ok = 1;
    for (int i = 0; i < d->np && ok; i++) {
        const Page *p = &d->pages[i];
        FILE *im = fopen(p->path, "rb");
        if (!im) {
            ok = 0;
            break;
        }
        fseek(im, 0, SEEK_END);
        long sz = ftell(im);
        fseek(im, 0, SEEK_SET);
        char ext[16];
        snprintf(ext, sizeof ext, "%s", ext_of(p->path));
        for (char *e = ext; *e; e++)
            if (*e == ' ' || *e == '\t')
                *e = '_';
        fprintf(f, "pagina %d %d %d %d %d %d %d %s %ld\n", p->pageno, p->photo, p->processed,
                p->roi.x0, p->roi.y0, p->roi.x1, p->roi.y1, ext, sz);
        char buf[65536];
        long left = sz;
        while (left > 0) {
            size_t k = fread(buf, 1, left < (long)sizeof buf ? (size_t)left : sizeof buf, im);
            if (k == 0 || fwrite(buf, 1, k, f) != k) {
                ok = 0;
                break;
            }
            left -= (long)k;
        }
        fclose(im);
        fputc('\n', f);
        if (!p->processed)
            continue;
        fprintf(f, "lineas %d\n", p->nlines);
        for (int l = 0; l < p->nlines; l++) {
            const Line *ln = &p->lines[l];
            fprintf(f, "L %d %d %d %d %d %d %.3f\n", ln->r.x0, ln->r.y0, ln->r.x1, ln->r.y1,
                    ln->vertical, ln->rtl, ln->q);
        }
        fprintf(f, "signos %d\n", p->ng);
        for (int k = 0; k < p->ng; k++) {
            const Glyph *g = &p->g[k];
            fprintf(f, "G %d %d %d %d %d %d %d %d %.5f %s\n", g->r.x0, g->r.y0, g->r.x1, g->r.y1, g->line,
                    g->alive, g->manual, g->underlined, g->score, g->code[0] ? g->code : "-");
        }
        fprintf(f, "traducciones %d\n", p->nan);
        for (int k = 0; k < p->nan; k++) {
            const Annot *a = &p->an[k];
            fprintf(f, "T %d %d %d %d %d\t", a->r.x0, a->r.y0, a->r.x1, a->r.y1, a->line);
            put_field(f, a->mdc);
            fputc('\t', f);
            put_field(f, a->tr);
            fputc('\t', f);
            put_field(f, a->trad);
            fputc('\n', f);
        }
    }
    fputs("fin\n", f);
    if (fclose(f) != 0)
        ok = 0;
    if (!ok) {
        remove(tmp);
        return -1;
    }
    remove(path);   /* (en Windows rename no sustituye) */
    return rename(tmp, path) == 0 ? 0 : -1;
}

static int read_line(FILE *f, char *b, int n)
{
    if (!fgets(b, n, f))
        return -1;
    size_t k = strlen(b);
    while (k && (b[k - 1] == '\n' || b[k - 1] == '\r'))
        b[--k] = 0;
    return 0;
}

/* Cada componente de tinta pasa al signo guardado que lo contiene. */
void page_map_components(Page *p)
{
    if (!p->label || p->ncomp <= 0)
        return;
    int W = p->bin.w, H = p->bin.h, nc = p->ncomp;
    int *bx = malloc(sizeof(int) * 4 * (size_t)nc);
    if (!bx)
        return;
    for (int c = 0; c < nc; c++) {
        bx[4 * c] = bx[4 * c + 1] = 1 << 30;
        bx[4 * c + 2] = bx[4 * c + 3] = -1;
    }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int c = p->label[(size_t)y * W + x];
            if (c < 0 || c >= nc)
                continue;
            int *b = &bx[4 * c];
            if (x < b[0]) b[0] = x;
            if (y < b[1]) b[1] = y;
            if (x > b[2]) b[2] = x;
            if (y > b[3]) b[3] = y;
        }
    int *old = p->comp_glyph;
    int *cg = malloc(sizeof(int) * (size_t)nc);
    if (!cg) {
        free(bx);
        return;
    }
    for (int c = 0; c < nc; c++) {
        cg[c] = -1;
        if ((old && old[c] < 0) || bx[4 * c + 2] < 0)
            continue;   /* tinta que la segmentación ya había descartado */
        int cx = (bx[4 * c] + bx[4 * c + 2]) / 2, cy = (bx[4 * c + 1] + bx[4 * c + 3]) / 2;
        long long best = 0;
        for (int i = 0; i < p->ng; i++) {
            const Glyph *g = &p->g[i];
            if (!g->alive)
                continue;
            int ix = (bx[4 * c + 2] < g->r.x1 ? bx[4 * c + 2] : g->r.x1) - (bx[4 * c] > g->r.x0 ? bx[4 * c] : g->r.x0) + 1;
            int iy = (bx[4 * c + 3] < g->r.y1 ? bx[4 * c + 3] : g->r.y1) - (bx[4 * c + 1] > g->r.y0 ? bx[4 * c + 1] : g->r.y0) + 1;
            if (ix <= 0 || iy <= 0)
                continue;
            long long a = (long long)ix * iy;
            if (cx >= g->r.x0 && cx <= g->r.x1 && cy >= g->r.y0 && cy <= g->r.y1)
                a += 1LL << 40;   /* el que contiene su centro, antes que nada */
            if (a > best) {
                best = a;
                cg[c] = i;
            }
        }
    }
    free(old);
    p->comp_glyph = cg;
    free(bx);
}

int project_load(Doc *d, Options *o, const TemplateSet *ts, const char *path,
                 void (*progress)(void *ud, int i, int n), void *ud)
{
    memset(d, 0, sizeof *d);
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    char b[4096];
    int ver = 0, np = 0;
    if (read_line(f, b, sizeof b) || sscanf(b, MAGIC " %d", &ver) != 1 || ver != 1) {
        fclose(f);
        return -1;
    }
    int dir = o->dir, layout = o->layout, kind = o->kind;
    while (read_line(f, b, sizeof b) == 0) {
        if (sscanf(b, "opciones %d %d %d", &dir, &layout, &kind) == 3)
            continue;
        if (sscanf(b, "paginas %d", &np) == 1)
            break;
    }
    if (np <= 0 || np > 100000 || tmpdir_create(d->tmpdir) != 0) {
        fclose(f);
        return -1;
    }
    o->dir = dir;
    o->layout = layout;
    o->kind = kind;
    d->pages = calloc((size_t)np, sizeof(Page));
    if (!d->pages) {
        fclose(f);
        doc_free(d);
        return -1;
    }
    d->np = np;
    snprintf(d->src, sizeof d->src, "%s", path);
    int err = 0;
    for (int i = 0; i < np && !err; i++) {
        if (progress)
            progress(ud, i, np);
        Page *p = &d->pages[i];
        int processed = 0;
        long sz = 0;
        char ext[16] = "png";
        if (read_line(f, b, sizeof b) ||
            sscanf(b, "pagina %d %d %d %d %d %d %d %15s %ld", &p->pageno, &p->photo, &processed, &p->roi.x0,
                   &p->roi.y0, &p->roi.x1, &p->roi.y1, ext, &sz) != 9 || sz <= 0) {
            err = 1;
            break;
        }
        snprintf(p->path, sizeof p->path, "%s/pagina-%03d.%s", d->tmpdir, i + 1, ext);
        FILE *im = fopen(p->path, "wb");
        if (!im) {
            err = 1;
            break;
        }
        char buf[65536];
        for (long left = sz; left > 0;) {
            size_t k = fread(buf, 1, left < (long)sizeof buf ? (size_t)left : sizeof buf, f);
            if (k == 0 || fwrite(buf, 1, k, im) != k) {
                err = 1;
                break;
            }
            left -= (long)k;
        }
        fclose(im);
        if (err || fgetc(f) != '\n') {
            err = 1;
            break;
        }
        if (!processed)
            continue;
        int nl = 0, ng = 0, na = 0;
        if (read_line(f, b, sizeof b) || sscanf(b, "lineas %d", &nl) != 1 || nl < 0 || nl > 1000000) {
            err = 1;
            break;
        }
        Line *lines = calloc((size_t)(nl ? nl : 1), sizeof(Line));
        for (int l = 0; l < nl && !err; l++) {
            Line *ln = &lines[l];
            if (read_line(f, b, sizeof b) || sscanf(b, "L %d %d %d %d %d %d %f", &ln->r.x0, &ln->r.y0, &ln->r.x1,
                                                    &ln->r.y1, &ln->vertical, &ln->rtl, &ln->q) != 7)
                err = 1;
        }
        if (err || read_line(f, b, sizeof b) || sscanf(b, "signos %d", &ng) != 1 || ng < 0 || ng > 10000000) {
            free(lines);
            err = 1;
            break;
        }
        Glyph *gs = calloc((size_t)(ng ? ng : 1), sizeof(Glyph));
        for (int k = 0; k < ng && !err; k++) {
            Glyph *g = &gs[k];
            char code[64];
            if (read_line(f, b, sizeof b) ||
                sscanf(b, "G %d %d %d %d %d %d %d %d %f %63s", &g->r.x0, &g->r.y0, &g->r.x1, &g->r.y1, &g->line,
                       &g->alive, &g->manual, &g->underlined, &g->score, code) != 10 ||
                g->line < 0 || g->line >= nl) {
                err = 1;
                break;
            }
            snprintf(g->code, CODE_LEN, "%.15s", strcmp(code, "-") ? code : "");
        }
        if (err || read_line(f, b, sizeof b) || sscanf(b, "traducciones %d", &na) != 1 || na < 0 || na > 1000000) {
            free(lines);
            free(gs);
            err = 1;
            break;
        }
        Annot *an = calloc((size_t)(na ? na : 1), sizeof(Annot));
        for (int k = 0; k < na && !err; k++) {
            Annot *a = &an[k];
            if (read_line(f, b, sizeof b) ||
                sscanf(b, "T %d %d %d %d %d", &a->r.x0, &a->r.y0, &a->r.x1, &a->r.y1, &a->line) != 5) {
                err = 1;
                break;
            }
            char *fld[3] = {"", "", ""}, *t = strchr(b, '\t');
            for (int j = 0; j < 3 && t; j++) {
                *t++ = 0;
                fld[j] = t;
                t = strchr(t, '\t');
            }
            if (t)
                *t = 0;
            snprintf(a->mdc, sizeof a->mdc, "%s", fld[0]);
            snprintf(a->tr, sizeof a->tr, "%s", fld[1]);
            snprintf(a->trad, sizeof a->trad, "%s", fld[2]);
        }
        if (err) {
            free(lines);
            free(gs);
            free(an);
            break;
        }
        /* la tinta: misma imagen y mismas opciones, misma segmentación */
        if (gray_load(p->path, &p->gray) != 0) {
            free(lines);
            free(gs);
            free(an);
            err = 1;
            break;
        }
        if (p->photo || o->flatten)
            gray_flatten(&p->gray);
        page_segment(p, o);
        free(p->lines);
        p->lines = lines;
        p->nlines = nl;
        free(p->g);
        p->g = gs;
        p->ng = p->capg = ng;
        p->an = an;
        p->nan = na;
        int k = 0;   /* subrayados de renglones que ya no existen */
        for (int u = 0; u < p->nul; u++)
            if (p->ul[u].line < nl)
                p->ul[k++] = p->ul[u];
        p->nul = k;
        page_map_components(p);
        /* candidatos con el modelo de ahora; el código, el guardado */
        for (int gi = 0; gi < ng; gi++) {
            if (!gs[gi].alive)
                continue;
            Glyph sv = gs[gi];
            classify_glyph(p, gi, ts);
            Glyph *g = &p->g[gi];
            memcpy(g->code, sv.code, CODE_LEN);
            g->score = sv.score;
            g->manual = sv.manual;
        }
        p->processed = 1;
    }
    fclose(f);
    if (err) {
        doc_free(d);
        return -1;
    }
    return 0;
}

/* Nombre con el que se guarda el proyecto: el abierto o «proyecto.hieroocr»
 * junto al MdC. */
static const char *base_name(const char *path)
{
    const char *sl = strrchr(path, '/'), *bs = strrchr(path, '\\');
    if (bs && (!sl || bs > sl))
        sl = bs;
    return sl ? sl + 1 : path;
}

/* En el móvil, en la carpeta de la aplicación (desde donde se comparte), con el
 * nombre del abierto; en el escritorio, encima del abierto. */
void project_path(const Doc *d, const char *mdc_path, int mobile, char *out, size_t n)
{
    if (d->src[0] && !mobile) {
        snprintf(out, n, "%s", d->src);
        return;
    }
    char name[256];
    snprintf(name, sizeof name, "%s", d->src[0] ? base_name(d->src) : "proyecto.hieroocr");
    if (!strrchr(name, '.') || strcasecmp(strrchr(name, '.'), ".hieroocr"))
        snprintf(name + strlen(name), sizeof name - strlen(name), ".hieroocr");
    const char *b = base_name(mdc_path);
    snprintf(out, n, "%.*s%s", (int)(b - mdc_path), mdc_path, name);
}
