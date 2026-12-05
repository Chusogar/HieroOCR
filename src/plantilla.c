/*
 * Plantilla de lectura (como los cuadernos de ejercicios de estelas): un
 * archivo HTML que se abre en cualquier navegador y se imprime o se guarda en
 * PDF. Cada renglón reconocido es un recuadro con cuatro bandas:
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
static int put_line_image(FILE *f, const Page *p, const Line *ln)
{
    if (!p->gray.px)
        return 0;
    int m = (int)(ln->q * 0.18f) + 4;
    int x0 = ln->r.x0 - m, y0 = ln->r.y0 - m, x1 = ln->r.x1 + m, y1 = ln->r.y1 + m;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= p->gray.w) x1 = p->gray.w - 1;
    if (y1 >= p->gray.h) y1 = p->gray.h - 1;
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (w <= 0 || h <= 0)
        return 0;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_RGB24);
    if (!s)
        return 0;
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
    int ok = 0;
    size_t cap = (size_t)w * h * 3 + 4096;
    unsigned char *buf = malloc(cap);
    SDL_RWops *rw = buf ? SDL_RWFromMem(buf, (int)cap) : NULL;
    if (rw && IMG_SavePNG_RW(s, rw, 0) == 0) {
        size_t n = (size_t)SDL_RWtell(rw);
        /* a tamaño de impresión: el alto del renglón, unos 9 mm por cuadrado */
        float mm = ln->vertical ? 0 : 9.0f * h / (ln->q > 1 ? ln->q : h);
        if (ln->vertical)
            fprintf(f, "<img class=\"col\" alt=\"\" src=\"data:image/png;base64,");
        else
            fprintf(f, "<img alt=\"\" style=\"height:%.1fmm\" src=\"data:image/png;base64,", mm);
        base64(f, buf, n);
        fputs("\">", f);
        ok = 1;
    }
    if (rw)
        SDL_RWclose(rw);
    free(buf);
    SDL_FreeSurface(s);
    return ok;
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
    fputs("<!doctype html>\n<html lang=\"es\"><head><meta charset=\"utf-8\">\n"
          "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>", f);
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
    fputs("</h1>\n<p class=\"nota\">Por renglón: jeroglíficos · transliteración · traducción de cada palabra · "
          "traducción del renglón. En gris, lo leído automáticamente con el diccionario.</p>\n", f);

    int num = 0, npag = 0;
    for (int i = 0; i < d->np; i++)
        npag += d->pages[i].processed;
    for (int pi = 0; pi < d->np; pi++) {
        const Page *p = &d->pages[pi];
        if (!p->processed)
            continue;
        if (npag > 1 || d->np > 1)
            fprintf(f, "<h2>Página %d</h2>\n", p->pageno);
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
                fprintf(f, ", %d; %.0f %% de coincidencia)</span>", cl->line, 100 * r);
            }
            fputs("</td></tr>\n</table>\n", f);
        }
    }
    if (!num)
        fputs("<p class=\"nota\">No hay renglones reconocidos.</p>\n", f);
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
