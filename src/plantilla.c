/*
 * Plantilla de lectura (como los cuadernos de ejercicios de estelas), en HTML
 * (se abre en cualquier navegador) o en PDF (A4, listo para imprimir). Cada
 * renglón reconocido es un recuadro con cuatro bandas:
 *
 *   1. la imagen del renglón (lo exportado de la zona),
 *   2. la transliteración, palabra a palabra,
 *   3. la traducción de cada palabra, debajo de la suya,
 *   4. la traducción del renglón entero.
 *
 * Las palabras salen de las traducciones puestas en la página (Diccionario →
 * «Poner en la página»); si el renglón no tiene ninguna, de la lectura
 * automática con el diccionario, marcada como tal. La traducción entera sale del
 * corpus de OpenGlyph cuando el renglón se parece mucho a uno traducido; si no,
 * la banda queda en blanco para escribirla.
 */
#include "hieroocr.h"

#include <SDL.h>
#include <SDL_image.h>
#include <stdlib.h>
#include <string.h>

#define MAXW 512

static void esc(FILE *f, const char *s)
{
    for (; s && *s; s++) {
        switch (*s) {
        case '&': fputs("&amp;", f); break;
        case '<': fputs("&lt;", f); break;
        case '>': fputs("&gt;", f); break;
        case '"': fputs("&quot;", f); break;
        default: fputc(*s, f);
        }
    }
}

static void base64(FILE *f, const unsigned char *b, size_t n)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned)b[i] << 16 | (i + 1 < n ? (unsigned)b[i + 1] << 8 : 0) | (i + 2 < n ? b[i + 2] : 0);
        fputc(t[v >> 18 & 63], f);
        fputc(t[v >> 12 & 63], f);
        fputc(i + 1 < n ? t[v >> 6 & 63] : '=', f);
        fputc(i + 2 < n ? t[v & 63] : '=', f);
    }
}

/* El renglón recortado de la imagen (ya enderezada), en PNG dentro del HTML. */
/* El renglón recortado de la imagen (ya enderezada), con el papel en blanco. */
static SDL_Surface *line_surface(const Page *p, const Line *ln)
{
    if (!p->gray.px)
        return NULL;
    int m = (int)(ln->q * 0.18f) + 4;
    int x0 = ln->r.x0 - m, y0 = ln->r.y0 - m, x1 = ln->r.x1 + m, y1 = ln->r.y1 + m;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= p->gray.w) x1 = p->gray.w - 1;
    if (y1 >= p->gray.h) y1 = p->gray.h - 1;
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (w <= 0 || h <= 0)
        return NULL;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_RGB24);
    if (!s)
        return NULL;
    /* fondo a blanco: el papel (tono más frecuente de lo claro) pasa a 255 */
    long hist[256] = {0};
    for (int y = 0; y < h; y++) {
        const uint8_t *src = p->gray.px + (size_t)(y0 + y) * p->gray.w + x0;
        for (int x = 0; x < w; x++)
            hist[p->inverted ? 255 - src[x] : src[x]]++;
    }
    int paper = 128;
    for (int v = 129; v < 256; v++)
        if (hist[v] > hist[paper])
            paper = v;
    for (int y = 0; y < h; y++) {
        uint8_t *d = (uint8_t *)s->pixels + (size_t)y * s->pitch;
        const uint8_t *src = p->gray.px + (size_t)(y0 + y) * p->gray.w + x0;
        for (int x = 0; x < w; x++) {
            int v = p->inverted ? 255 - src[x] : src[x];
            v = v >= paper - 6 ? 255 : v * 255 / (paper - 6 > 1 ? paper - 6 : 1);
            d[3 * x] = d[3 * x + 1] = d[3 * x + 2] = (uint8_t)(v > 255 ? 255 : v);
        }
    }
    return s;
}

/* PNG de una superficie, en memoria (hay que liberarlo). */
static unsigned char *png_bytes(SDL_Surface *s, size_t *n)
{
    size_t cap = (size_t)s->w * s->h * 4 + 65536;
    unsigned char *buf = malloc(cap);
    SDL_RWops *rw = buf ? SDL_RWFromMem(buf, (int)cap) : NULL;
    int ok = rw && IMG_SavePNG_RW(s, rw, 0) == 0;
    *n = ok ? (size_t)SDL_RWtell(rw) : 0;
    if (rw)
        SDL_RWclose(rw);
    if (!ok) {
        free(buf);
        return NULL;
    }
    return buf;
}

static int put_line_image(FILE *f, const Page *p, const Line *ln)
{
    SDL_Surface *s = line_surface(p, ln);
    if (!s)
        return 0;
    size_t n = 0;
    unsigned char *buf = png_bytes(s, &n);
    if (buf) {
        /* a tamaño de impresión: el alto del renglón, unos 9 mm por cuadrado */
        float mm = ln->vertical ? 0 : 9.0f * s->h / (ln->q > 1 ? ln->q : s->h);
        if (ln->vertical)
            fprintf(f, "<img class=\"col\" alt=\"\" src=\"data:image/png;base64,");
        else
            fprintf(f, "<img alt=\"\" style=\"height:%.1fmm\" src=\"data:image/png;base64,", mm);
        base64(f, buf, n);
        fputs("\">", f);
        free(buf);
    }
    SDL_FreeSurface(s);
    return buf != NULL;
}

/* Una palabra de la plantilla: puesta en la página por el usuario o leída
 * automáticamente con el diccionario. */
typedef struct { char tr[200], trad[340]; int automatic; } Word;

/* Glosa corta de la lectura automática: los dos primeros sentidos. */
static void short_gloss(const char *t, char *out, size_t n)
{
    int commas = 0;
    size_t k = 0;
    for (; t && *t && k + 1 < n; t++) {
        if ((*t == ',' || *t == ';') && ++commas == 2)
            break;
        out[k++] = *t;
    }
    out[k] = 0;
    if (k > 60) {   /* sin cortar un carácter UTF-8 por la mitad */
        k = 60;
        while (k > 0 && ((unsigned char)out[k] & 0xC0) == 0x80)
            k--;
        snprintf(out + k, n - k, "…");
    }
}

static void add_auto(const int *ids, int n, Word *w, int *nw, int max)
{
    if (n <= 0 || !dict_loaded())
        return;
    DictWord dw[MAXW];
    int m = dict_read(ids, n, dw, MAXW);
    for (int k = 0; k < m && *nw < max; k++) {
        const DictEntry *e = dict_entry(dw[k].entry);
        Word *x = &w[(*nw)++];
        translit_unicode(e->tr, x->tr, sizeof x->tr);
        if (!x->tr[0])
            snprintf(x->tr, sizeof x->tr, "?");
        short_gloss(e->trad, x->trad, sizeof x->trad);
        x->automatic = 1;
    }
}

/* Palabras del renglón en orden de lectura: las traducciones puestas en la
 * página donde las hay y, en los signos que no cubre ninguna, la lectura
 * automática. */
static int line_words(const Page *p, int l, const Options *o, Word *w, int max, int *ids, int *ns)
{
    int n = p->ng ? p->ng : 1;
    int *gl = malloc(sizeof(int) * (size_t)n), *an_of = malloc(sizeof(int) * (size_t)n);
    if (!gl || !an_of) {
        free(gl);
        free(an_of);
        *ns = 0;
        return 0;
    }
    *ns = line_sign_ids(p, l, o, ids, gl, 2048);
    for (int k = 0; k < *ns; k++) {   /* traducción puesta que contiene el centro del signo */
        const Rect *r = &p->g[gl[k]].r;
        int cx = (r->x0 + r->x1) / 2, cy = (r->y0 + r->y1) / 2;
        an_of[k] = -1;
        for (int i = 0; i < p->nan; i++) {
            const Annot *a = &p->an[i];
            if (a->line == l && cx >= a->r.x0 && cx <= a->r.x1 && cy >= a->r.y0 && cy <= a->r.y1) {
                an_of[k] = i;
                break;
            }
        }
    }
    int nw = 0, run = 0;
    for (int k = 0; k <= *ns && nw < max; k++) {
        if (k < *ns && an_of[k] < 0) {
            run++;
            continue;
        }
        add_auto(ids + k - run, run, w, &nw, max);
        run = 0;
        if (k == *ns || nw >= max)
            break;
        if (k > 0 && an_of[k - 1] == an_of[k])
            continue;   /* la misma palabra puesta */
        const Annot *a = &p->an[an_of[k]];
        Word *x = &w[nw++];
        snprintf(x->tr, sizeof x->tr, "%s", a->tr[0] ? a->tr : a->mdc);
        snprintf(x->trad, sizeof x->trad, "%s", a->trad);
        x->automatic = 0;
    }
    free(gl);
    free(an_of);
    return nw;
}

static int line_has_signs(const Page *p, int l)
{
    for (int i = 0; i < p->ng; i++)
        if (p->g[i].alive && p->g[i].line == l)
            return 1;
    return 0;
}

int plantilla_html(const Doc *d, const Options *o, const char *path, const char *title, int *nlines)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return -1;
    fprintf(f, "<!doctype html>\n<html lang=\"%s\"><head><meta charset=\"utf-8\">\n", lang_code(lang_get()));
    fputs("<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>", f);
    esc(f, title);
    fputs("</title>\n<style>\n"
          "@page { size: A4; margin: 16mm 14mm; }\n"
          "body { font-family: 'Book Antiqua', Palatino, 'Palatino Linotype', Georgia, serif; color: #111; "
          "background: #fff; margin: 0 auto; max-width: 190mm; padding: 8mm 4mm; }\n"
          "h1 { font-size: 17pt; font-weight: normal; text-align: center; margin: 0 0 2mm; }\n"
          "p.nota { font-size: 9pt; color: #555; text-align: center; margin: 0 0 8mm; }\n"
          "h2 { font-size: 11pt; font-weight: normal; color: #444; margin: 8mm 0 3mm; }\n"
          "table.r { width: 100%; border-collapse: collapse; border: 1px solid #333; margin: 0 0 7mm; "
          "break-inside: avoid; page-break-inside: avoid; }\n"
          "table.r td { border-left: 0; border-right: 0; border-top: 1px solid #666; padding: 1.5mm 2mm; "
          "text-align: center; vertical-align: top; font-size: 10.5pt; }\n"
          "td.b1 { padding: 3mm 2mm; } td.b1 img { max-width: 100%; } img.col { max-height: 120mm; }\n"
          "td.b2 { font-style: italic; } td.b3 { font-size: 9.5pt; color: #222; height: 6mm; }\n"
          "td.b4 { height: 12mm; text-align: left !important; }\n"
          "td.vacio { height: 9mm; }\n"
          "sup { font-style: normal; font-size: 7.5pt; margin-right: 1mm; }\n"
          "td.auto { color: #777; } .fuente { font-size: 8pt; color: #666; }\n"
          "@media print { body { padding: 0; max-width: none; } }\n"
          "</style></head><body>\n<h1>", f);
    esc(f, title);
    fputs("</h1>\n<p class=\"nota\">", f);
    esc(f, T("Por renglón: jeroglíficos · transliteración · traducción de cada palabra · "
             "traducción del renglón. En gris, lo leído automáticamente con el diccionario."));
    fputs("</p>\n", f);

    int num = 0, npag = 0;
    for (int i = 0; i < d->np; i++)
        npag += d->pages[i].processed;
    for (int pi = 0; pi < d->np; pi++) {
        const Page *p = &d->pages[pi];
        if (!p->processed)
            continue;
        if ((npag > 1 || d->np > 1) && !d->title[0])
            fprintf(f, "<h2>%s %d</h2>\n", T("Página"), p->pageno);
        for (int l = 0; l < p->nlines; l++) {
            if (!line_has_signs(p, l))
                continue;
            num++;
            static Word w[MAXW];
            int ids[2048], ns = 0;
            int nw = line_words(p, l, o, w, MAXW, ids, &ns);
            int ncol = nw > 0 ? nw : 1;

            fputs("<table class=\"r\">\n<tr><td class=\"b1\" colspan=\"", f);
            fprintf(f, "%d\">", ncol);
            if (!put_line_image(f, p, &p->lines[l]))
                fputs("&nbsp;", f);
            fputs("</td></tr>\n", f);

            /* bandas 2 y 3: una columna por palabra, para que cada traducción quede bajo la suya */
            for (int band = 0; band < 2; band++) {
                fputs("<tr>", f);
                for (int k = 0; k < ncol; k++) {
                    fprintf(f, "<td class=\"%s%s\">", band ? "b3" : "b2", !nw ? " vacio" : w[k].automatic ? " auto" : "");
                    if (!band && k == 0)
                        fprintf(f, "<sup>%d</sup>", num);
                    if (nw)
                        esc(f, band ? w[k].trad : w[k].tr);
                    fputs("</td>", f);
                }
                fputs("</tr>\n", f);
            }

            /* banda 4: el renglón entero, si el corpus tiene uno casi igual traducido */
            float r = 0;
            int c = ns >= 3 ? corpus_best_line(ids, ns, &r) : -1;
            const CorpusLine *cl = c >= 0 && r >= 0.8f ? corpus_line(c) : NULL;
            fprintf(f, "<tr><td class=\"b4\" colspan=\"%d\">", ncol);
            if (cl && cl->trad && cl->trad[0]) {
                esc(f, cl->trad);
                fputs(" <span class=\"fuente\">(", f);
                esc(f, corpus_text_name(cl->text));
                fprintf(f, ", %d; ", cl->line);
                fprintf(f, T("%.0f %% de coincidencia"), 100 * r);
                fputs(")</span>", f);
            }
            fputs("</td></tr>\n</table>\n", f);
        }
    }
    if (!num)
        fprintf(f, "<p class=\"nota\">%s</p>\n", T("No hay renglones reconocidos."));
    fputs("</body></html>\n", f);
    int ok = fclose(f) == 0;
    if (!ok || !num) {
        remove(tmp);
        return -1;
    }
    remove(path);   /* (en Windows rename no sustituye) */
    if (rename(tmp, path) != 0)
        return -1;
    if (nlines)
        *nlines = num;
    return 0;
}

/* ======================================================================
 * PDF: la misma plantilla dibujada en páginas A4 a 200 ppp (con SDL_ttf y la
 * fuente de la interfaz, con otras de respaldo para los caracteres que no
 * tenga) y guardada como imágenes en un PDF (PNG sin pérdida dentro del PDF).
 * ====================================================================== */

#include <SDL_ttf.h>

#define DPI   200
#define PW    1654                 /* A4 a 200 ppp */
#define PH    2339
#define MX    110                  /* márgenes (14 mm y 15 mm) */
#define MY    118
#define PT(x) ((int)((x) * DPI / 72.0f + 0.5f))
#define MM(x) ((int)((x) * DPI / 25.4f + 0.5f))

typedef struct { TTF_Font *f[6]; int n; } FontSet;

static const char *pdf_font_paths[] = {
    "datos/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    "/Library/Fonts/Arial Unicode.ttf",
    "/System/Library/Fonts/Supplemental/Arial.ttf",
    "/system/fonts/NotoSans-Regular.ttf",          /* Android */
    "/system/fonts/Roboto-Regular.ttf",
    "/system/fonts/DroidSans.ttf",
    "C:/Windows/Fonts/segoeui.ttf",
    "C:/Windows/Fonts/arial.ttf",
    "C:/Windows/Fonts/times.ttf",
    NULL
};

static void fontset_add(FontSet *fs, const char *path, int px, int style)
{
    if (fs->n >= 6 || !path)
        return;
    TTF_Font *f = TTF_OpenFont(path, px);
    if (!f)
        return;
    TTF_SetFontStyle(f, style);
    fs->f[fs->n++] = f;
}

static int fontset_open(FontSet *fs, const Options *o, int px, int style)
{
    memset(fs, 0, sizeof *fs);
    if (!TTF_WasInit() && TTF_Init() != 0)
        return -1;
    if (o->list) {   /* la que va con los datos (junto a gardiner.tsv) */
        char p[1100];
        const char *sl = strrchr(o->list, '/'), *bs = strrchr(o->list, '\\');
        if (bs && (!sl || bs > sl))
            sl = bs;
        if (sl) {
            snprintf(p, sizeof p, "%.*s/DejaVuSans.ttf", (int)(sl - o->list), o->list);
            fontset_add(fs, p, px, style);
        }
    }
    for (const char **p = pdf_font_paths; *p && fs->n < 6; p++)
        fontset_add(fs, *p, px, style);
    const char *win = getenv("WINDIR");
    if (win && fs->n < 6) {
        char p[600];
        snprintf(p, sizeof p, "%s\\Fonts\\segoeui.ttf", win);
        fontset_add(fs, p, px, style);
    }
    return fs->n ? 0 : -1;
}

static void fontset_close(FontSet *fs)
{
    for (int i = 0; i < fs->n; i++)
        TTF_CloseFont(fs->f[i]);
    fs->n = 0;
}

static uint32_t utf8_next(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p;
    int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (n > 1)
        c &= n == 2 ? 0x1F : n == 3 ? 0x0F : 0x07;
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) {
            *s += i;
            return 0xFFFD;
        }
        c = c << 6 | (p[i] & 0x3F);
    }
    *s += n;
    return c;
}

static int font_for(const FontSet *fs, uint32_t cp)
{
    if (cp < 0x80)
        return 0;
    for (int i = 0; i < fs->n; i++)
        if (TTF_GlyphIsProvided32(fs->f[i], cp))
            return i;
    return 0;
}

/* Mide (dst = NULL) o dibuja un texto, por tramos de la misma fuente. */
static int text_run(const FontSet *fs, SDL_Surface *dst, int x, int y, const char *s, SDL_Color col)
{
    int w = 0;
    char run[1024];
    while (*s) {
        const char *st = s;
        int fi = font_for(fs, utf8_next(&s)), n;
        for (;;) {
            const char *t = s;
            if (!*t || font_for(fs, utf8_next(&t)) != fi)
                break;
            s = t;
        }
        n = (int)(s - st) < (int)sizeof run - 1 ? (int)(s - st) : (int)sizeof run - 1;
        memcpy(run, st, (size_t)n);
        run[n] = 0;
        int rw = 0, rh = 0;
        TTF_SizeUTF8(fs->f[fi], run, &rw, &rh);
        if (dst) {
            SDL_Surface *t = TTF_RenderUTF8_Blended(fs->f[fi], run, col);
            if (t) {
                /* misma línea base en todas las fuentes */
                SDL_Rect r = {x + w, y + TTF_FontAscent(fs->f[0]) - TTF_FontAscent(fs->f[fi]), t->w, t->h};
                SDL_BlitSurface(t, NULL, dst, &r);
                SDL_FreeSurface(t);
            }
        }
        w += rw;
    }
    return w;
}

static int text_w(const FontSet *fs, const char *s) { return text_run(fs, NULL, 0, 0, s, (SDL_Color){0, 0, 0, 255}); }
static int skip(const FontSet *fs) { return TTF_FontLineSkip(fs->f[0]); }

/* Parte un texto en renglones de como mucho maxw píxeles (por los espacios). */
static int wrap(const FontSet *fs, const char *s, int maxw, char out[][400], int maxl)
{
    int n = 0;
    char line[400] = "";
    while (*s && n < maxl) {
        while (*s == ' ')
            s++;
        const char *e = s;
        while (*e && *e != ' ')
            e++;
        char word[400];
        snprintf(word, sizeof word, "%.*s", (int)(e - s), s);
        char cand[820];
        snprintf(cand, sizeof cand, "%s%s%s", line, line[0] ? " " : "", word);
        if (line[0] && text_w(fs, cand) > maxw) {
            snprintf(out[n++], 400, "%s", line);
            snprintf(line, sizeof line, "%s", word);
        } else {
            snprintf(line, sizeof line, "%.399s", cand);
        }
        s = e;
    }
    if (line[0] && n < maxl)
        snprintf(out[n++], 400, "%s", line);
    return n;
}

static void fill(SDL_Surface *s, int x, int y, int w, int h, int v)
{
    SDL_Rect r = {x, y, w, h};
    SDL_FillRect(s, &r, SDL_MapRGB(s->format, (Uint8)v, (Uint8)v, (Uint8)v));
}

/* Copia src (gris en RGB) reducida o ampliada a dw x dh, promediando. */
static void put_scaled(SDL_Surface *dst, int dx, int dy, int dw, int dh, SDL_Surface *src)
{
    if (dw <= 0 || dh <= 0)
        return;
    for (int y = 0; y < dh; y++) {
        int sy0 = (int)((long)y * src->h / dh), sy1 = (int)((long)(y + 1) * src->h / dh);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (dy + y < 0 || dy + y >= dst->h)
            continue;
        uint8_t *d = (uint8_t *)dst->pixels + (size_t)(dy + y) * dst->pitch;
        for (int x = 0; x < dw; x++) {
            int sx0 = (int)((long)x * src->w / dw), sx1 = (int)((long)(x + 1) * src->w / dw);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            long sum = 0, cnt = 0;
            for (int yy = sy0; yy < sy1 && yy < src->h; yy++) {
                const uint8_t *r = (const uint8_t *)src->pixels + (size_t)yy * src->pitch;
                for (int xx = sx0; xx < sx1 && xx < src->w; xx++, cnt++)
                    sum += r[3 * xx];
            }
            if (dx + x < 0 || dx + x >= dst->w || !cnt)
                continue;
            uint8_t v = (uint8_t)(sum / cnt);
            d[3 * (dx + x)] = d[3 * (dx + x) + 1] = d[3 * (dx + x) + 2] = v;
        }
    }
}

/* ---- el archivo PDF ---- */

typedef struct {
    FILE *f;
    long  off[4096];
    int   nobj;
    int   pages[1024], npages;
} Pdf;

static int pdf_obj(Pdf *p)
{
    if (p->nobj + 1 >= 4096)
        return -1;
    p->nobj++;
    p->off[p->nobj] = ftell(p->f);
    fprintf(p->f, "%d 0 obj\n", p->nobj);
    return p->nobj;
}

static uint32_t be32(const unsigned char *b) { return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }

/* Una página: la imagen entera, en PNG (sus datos IDAT van tal cual, con
 * predictor PNG) o, si el PNG no es RGB/gris de 8 bits, en JPEG. */
static int pdf_page(Pdf *p, SDL_Surface *page)
{
    size_t n = 0;
    unsigned char *png = png_bytes(page, &n), *idat = NULL;
    size_t ni = 0;
    int colors = 0, w = page->w, h = page->h;
    if (png && n > 33 && memcmp(png, "\x89PNG\r\n\x1a\n", 8) == 0) {
        size_t pos = 8;
        int ok = 1;
        idat = malloc(n);
        while (idat && pos + 12 <= n) {
            uint32_t len = be32(png + pos);
            const unsigned char *type = png + pos + 4, *data = png + pos + 8;
            if (pos + 12 + len > n)
                break;
            if (!memcmp(type, "IHDR", 4)) {
                w = (int)be32(data);
                h = (int)be32(data + 4);
                if (data[8] != 8 || data[12] != 0 || (data[9] != 2 && data[9] != 0))
                    ok = 0;
                colors = data[9] == 2 ? 3 : 1;
            } else if (!memcmp(type, "IDAT", 4)) {
                memcpy(idat + ni, data, len);
                ni += len;
            }
            pos += 12 + len;
        }
        if (!ok || !ni) {
            free(idat);
            idat = NULL;
        }
    }
    unsigned char *jpg = NULL;
    size_t nj = 0;
    if (!idat) {   /* JPEG de buena calidad */
        size_t cap = (size_t)page->w * page->h * 3 + 65536;
        jpg = malloc(cap);
        SDL_RWops *rw = jpg ? SDL_RWFromMem(jpg, (int)cap) : NULL;
        if (rw && IMG_SaveJPG_RW(page, rw, 0, 92) == 0)
            nj = (size_t)SDL_RWtell(rw);
        if (rw)
            SDL_RWclose(rw);
        if (!nj) {
            free(jpg);
            free(png);
            return -1;
        }
        w = page->w;
        h = page->h;
    }
    int img = pdf_obj(p);
    if (idat) {
        fprintf(p->f, "<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /%s "
                "/BitsPerComponent 8 /Filter /FlateDecode /DecodeParms << /Predictor 15 /Colors %d "
                "/BitsPerComponent 8 /Columns %d >> /Length %lu >>\nstream\n",
                w, h, colors == 3 ? "DeviceRGB" : "DeviceGray", colors, w, (unsigned long)ni);
        fwrite(idat, 1, ni, p->f);
    } else {
        fprintf(p->f, "<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /DeviceRGB "
                "/BitsPerComponent 8 /Filter /DCTDecode /Length %lu >>\nstream\n", w, h, (unsigned long)nj);
        fwrite(jpg, 1, nj, p->f);
    }
    fputs("\nendstream\nendobj\n", p->f);
    free(idat);
    free(jpg);
    free(png);
    char cont[128];
    int cl = snprintf(cont, sizeof cont, "q 595.28 0 0 841.89 0 0 cm /Im0 Do Q\n");
    int co = pdf_obj(p);
    fprintf(p->f, "<< /Length %d >>\nstream\n%sendstream\nendobj\n", cl, cont);
    int po = pdf_obj(p);
    /* el árbol de páginas es el objeto 2 */
    fprintf(p->f, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] /Contents %d 0 R "
            "/Resources << /XObject << /Im0 %d 0 R >> >> >>\nendobj\n", co, img);
    if (p->npages < 1024)
        p->pages[p->npages++] = po;
    return 0;
}

/* Cadena de texto PDF en UTF-16BE (para el título). */
static void pdf_utf16(FILE *f, const char *s)
{
    fputs("<FEFF", f);
    while (*s) {
        uint32_t c = utf8_next(&s);
        if (c >= 0x10000) {
            c -= 0x10000;
            fprintf(f, "%04X%04X", 0xD800 + (c >> 10), 0xDC00 + (c & 0x3FF));
        } else {
            fprintf(f, "%04X", c);
        }
    }
    fputs(">", f);
}

/* ---- maquetación ---- */

typedef struct {
    FontSet title, note, h2, tr, trad, sup, src;
    SDL_Surface *page;
    Pdf *pdf;
    int y, npage;
} Lay;

static SDL_Color GREY(int v) { return (SDL_Color){(Uint8)v, (Uint8)v, (Uint8)v, 255}; }

static int new_page(Lay *L)
{
    if (L->page) {
        if (pdf_page(L->pdf, L->page) != 0)
            return -1;
        SDL_FreeSurface(L->page);
    }
    L->page = SDL_CreateRGBSurfaceWithFormat(0, PW, PH, 24, SDL_PIXELFORMAT_RGB24);
    if (!L->page)
        return -1;
    fill(L->page, 0, 0, PW, PH, 255);
    L->y = MY;
    L->npage++;
    char num[32];   /* número de página abajo */
    snprintf(num, sizeof num, "%d", L->npage);
    text_run(&L->note, L->page, (PW - text_w(&L->note, num)) / 2, PH - MY / 2 - skip(&L->note) / 2, num, GREY(110));
    return 0;
}

#define CELLMAX 64
typedef struct { int x, w, ntr; char trad[6][400]; } Cell;

/* Alto (y, si draw, dibujo) del recuadro de un renglón a partir de y0. */
static int block(Lay *L, int draw, int y0, SDL_Surface *img, const Line *ln, const Word *w, int nw, int num,
                 const char *full, const char *fullsrc)
{
    const int BW = PW - 2 * MX, pad = MM(2), line = 2;
    int y = y0;
    SDL_Surface *pg = draw ? L->page : NULL;
    /* banda 1: la imagen, a unos 9 mm por cuadrado */
    int ih = 0, iw = 0;
    if (img) {
        float q = ln->q > 1 ? ln->q : (float)img->h;
        ih = (int)(MM(9) * img->h / q);
        if (ln->vertical && ih > MM(120))
            ih = MM(120);
        iw = (int)((long)img->w * ih / img->h);
        if (iw > BW - 2 * MM(3)) {
            iw = BW - 2 * MM(3);
            ih = (int)((long)img->h * iw / img->w);
        }
    }
    int b1 = (img ? ih : MM(10)) + 2 * MM(3);
    if (pg && img)
        put_scaled(pg, MX + (BW - iw) / 2, y + MM(3), iw, ih, img);
    y += b1;

    /* bandas 2 y 3: una casilla por palabra; si no caben en un renglón, siguen debajo */
    char nb[16];
    snprintf(nb, sizeof nb, "%d", num);
    int supw = text_w(&L->sup, nb) + MM(1);
    static Cell cell[MAXW];
    int nc = nw ? nw : 1;
    for (int k = 0; k < nc; k++) {
        int wt = nw ? text_w(&L->tr, w[k].tr) : MM(30);
        int wd = nw ? text_w(&L->trad, w[k].trad) : 0, lim = BW * 2 / 5;
        if (wd > lim)
            wd = lim;
        cell[k].w = (wt > wd ? wt : wd) + 2 * pad + (k == 0 ? supw : 0);
        if (cell[k].w > BW)
            cell[k].w = BW;
        cell[k].ntr = nw ? wrap(&L->trad, w[k].trad, cell[k].w - 2 * pad, cell[k].trad, 6) : 0;
    }
    for (int k = 0; k < nc;) {   /* una fila de casillas */
        int sum = 0, e = k, maxl = 1;
        while (e < nc && (e == k || sum + cell[e].w <= BW)) {
            sum += cell[e].w;
            if (cell[e].ntr > maxl)
                maxl = cell[e].ntr;
            e++;
        }
        int h2 = skip(&L->tr) + 2 * MM(1.5f), h3 = maxl * skip(&L->trad) + 2 * MM(1.5f);
        if (!nw) {
            h2 = MM(9);
            h3 = MM(6);
        }
        if (pg) {
            fill(pg, MX, y, BW, line, 102);                      /* raya sobre la transliteración */
            fill(pg, MX, y + h2, BW, line, 102);                 /* raya entre las dos bandas */
            int x = MX + (BW - sum) / 2;
            for (int c = k; c < e; c++) {
                SDL_Color col = nw && w[c].automatic ? GREY(119) : GREY(17);
                int tx = x + pad;
                if (c == 0) {
                    text_run(&L->sup, pg, tx, y + MM(1.5f), nb, GREY(17));
                    tx += supw;
                }
                if (nw) {
                    int tw = text_w(&L->tr, w[c].tr), cw = cell[c].w - 2 * pad - (c == 0 ? supw : 0);
                    text_run(&L->tr, pg, tx + (cw - tw) / 2, y + MM(1.5f), w[c].tr, col);
                    for (int i = 0; i < cell[c].ntr; i++) {
                        int lw = text_w(&L->trad, cell[c].trad[i]), aw = cell[c].w - 2 * pad;
                        text_run(&L->trad, pg, x + pad + (aw - lw) / 2, y + h2 + MM(1.5f) + i * skip(&L->trad),
                                 cell[c].trad[i], nw && w[c].automatic ? GREY(119) : GREY(34));
                    }
                }
                x += cell[c].w;
            }
        }
        y += h2 + h3;
        k = e;
    }

    /* banda 4: la traducción del renglón (o en blanco para escribirla) */
    char lines[12][400];
    int nl = 0;
    if (full && full[0]) {
        char t[1200];
        snprintf(t, sizeof t, "%s", full);
        nl = wrap(&L->trad, t, BW - 2 * pad, lines, 10);
    }
    int h4 = nl * skip(&L->trad) + (fullsrc ? skip(&L->src) : 0) + 2 * MM(1.5f);
    if (h4 < MM(12))
        h4 = MM(12);
    if (pg) {
        fill(pg, MX, y, BW, line, 102);
        for (int i = 0; i < nl; i++)
            text_run(&L->trad, pg, MX + pad, y + MM(1.5f) + i * skip(&L->trad), lines[i], GREY(17));
        if (fullsrc)
            text_run(&L->src, pg, MX + pad, y + MM(1.5f) + nl * skip(&L->trad), fullsrc, GREY(102));
    }
    y += h4;
    if (pg) {   /* el marco */
        fill(pg, MX, y0, BW, 3, 51);
        fill(pg, MX, y - 3, BW, 3, 51);
        fill(pg, MX, y0, 3, y - y0, 51);
        fill(pg, MX + BW - 3, y0, 3, y - y0, 51);
    }
    return y - y0;
}

int plantilla_pdf(const Doc *d, const Options *o, const char *path, const char *title, int *nlines)
{
    Lay L;
    memset(&L, 0, sizeof L);
    int err = fontset_open(&L.title, o, PT(17), TTF_STYLE_NORMAL) | fontset_open(&L.note, o, PT(9), TTF_STYLE_NORMAL) |
              fontset_open(&L.h2, o, PT(11), TTF_STYLE_NORMAL) | fontset_open(&L.tr, o, PT(10.5f), TTF_STYLE_ITALIC) |
              fontset_open(&L.trad, o, PT(9.5f), TTF_STYLE_NORMAL) | fontset_open(&L.sup, o, PT(7.5f), TTF_STYLE_NORMAL) |
              fontset_open(&L.src, o, PT(8), TTF_STYLE_NORMAL);
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    Pdf P;
    memset(&P, 0, sizeof P);
    P.f = err ? NULL : fopen(tmp, "wb");
    if (!P.f) {
        fontset_close(&L.title); fontset_close(&L.note); fontset_close(&L.h2); fontset_close(&L.tr);
        fontset_close(&L.trad); fontset_close(&L.sup); fontset_close(&L.src);
        return -1;
    }
    L.pdf = &P;
    fputs("%PDF-1.4\n%\xE2\xE3\xCF\xD3\n", P.f);
    pdf_obj(&P);                       /* 1: catálogo */
    fputs("<< /Type /Catalog /Pages 2 0 R >>\nendobj\n", P.f);
    P.nobj = 2;                        /* 2: el árbol de páginas, al final */

    int ok = new_page(&L) == 0, num = 0, npag = 0;
    for (int i = 0; i < d->np; i++)
        npag += d->pages[i].processed;
    if (ok) {   /* cabecera */
        text_run(&L.title, L.page, (PW - text_w(&L.title, title)) / 2, L.y, title, GREY(17));
        L.y += skip(&L.title) + MM(1);
        const char *nota = T("Por renglón: jeroglíficos · transliteración · traducción de cada palabra · "
                           "traducción del renglón. En gris, lo leído automáticamente con el diccionario.");
        char ln2[3][400];
        int n2 = wrap(&L.note, nota, PW - 2 * MX, ln2, 3);
        for (int i = 0; i < n2; i++) {
            text_run(&L.note, L.page, (PW - text_w(&L.note, ln2[i])) / 2, L.y, ln2[i], GREY(85));
            L.y += skip(&L.note);
        }
        L.y += MM(6);
    }
    for (int pi = 0; ok && pi < d->np; pi++) {
        const Page *p = &d->pages[pi];
        if (!p->processed)
            continue;
        int head = (npag > 1 || d->np > 1) && !d->title[0];
        for (int l = 0; ok && l < p->nlines; l++) {
            if (!line_has_signs(p, l))
                continue;
            num++;
            static Word w[MAXW];
            int ids[2048], ns = 0;
            int nw = line_words(p, l, o, w, MAXW, ids, &ns);
            float r = 0;
            int c = ns >= 3 ? corpus_best_line(ids, ns, &r) : -1;
            const CorpusLine *cl = c >= 0 && r >= 0.8f ? corpus_line(c) : NULL;
            char src[300] = "";
            if (cl && cl->trad && cl->trad[0])
            {
                char pc[80];
                snprintf(pc, sizeof pc, T("%.0f %% de coincidencia"), 100 * r);
                snprintf(src, sizeof src, "(%s, %d; %s)", corpus_text_name(cl->text), cl->line, pc);
            }
            else
                cl = NULL;
            SDL_Surface *img = line_surface(p, &p->lines[l]);
            int hh = head ? skip(&L.h2) + MM(2) : 0;
            int bh = block(&L, 0, 0, img, &p->lines[l], w, nw, num, cl ? cl->trad : NULL, cl ? src : NULL);
            if (L.y + hh + bh > PH - MY && L.y > MY)
                ok = new_page(&L) == 0;
            if (ok && head) {   /* «Página n» antes del primer renglón de cada página del documento */
                char h[48];
                snprintf(h, sizeof h, "%s %d", T("Página"), p->pageno);
                text_run(&L.h2, L.page, MX, L.y, h, GREY(68));
                L.y += hh;
                head = 0;
            }
            if (ok)
                L.y += block(&L, 1, L.y, img, &p->lines[l], w, nw, num, cl ? cl->trad : NULL, cl ? src : NULL) + MM(7);
            if (img)
                SDL_FreeSurface(img);
        }
    }
    if (ok && L.page)
        ok = pdf_page(&P, L.page) == 0;
    if (L.page)
        SDL_FreeSurface(L.page);
    if (ok) {
        P.off[2] = ftell(P.f);
        fputs("2 0 obj\n<< /Type /Pages /Kids [", P.f);
        for (int i = 0; i < P.npages; i++)
            fprintf(P.f, "%s%d 0 R", i ? " " : "", P.pages[i]);
        fprintf(P.f, "] /Count %d >>\nendobj\n", P.npages);
        int info = pdf_obj(&P);
        fputs("<< /Title ", P.f);
        pdf_utf16(P.f, title);
        fputs(" /Producer (HieroOCR) >>\nendobj\n", P.f);
        long xref = ftell(P.f);
        fprintf(P.f, "xref\n0 %d\n0000000000 65535 f \n", P.nobj + 1);
        for (int i = 1; i <= P.nobj; i++)
            fprintf(P.f, "%010ld 00000 n \n", P.off[i]);
        fprintf(P.f, "trailer\n<< /Size %d /Root 1 0 R /Info %d 0 R >>\nstartxref\n%ld\n%%%%EOF\n", P.nobj + 1, info, xref);
    }
    if (fclose(P.f) != 0)
        ok = 0;
    fontset_close(&L.title); fontset_close(&L.note); fontset_close(&L.h2); fontset_close(&L.tr);
    fontset_close(&L.trad); fontset_close(&L.sup); fontset_close(&L.src);
    if (!ok || !num) {
        remove(tmp);
        return -1;
    }
    remove(path);
    if (rename(tmp, path) != 0)
        return -1;
    if (nlines)
        *nlines = num;
    return 0;
}
