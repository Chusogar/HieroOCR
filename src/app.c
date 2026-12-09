/*
 * Partes comunes a la versión de escritorio y a la de Android: localizar los
 * datos, cargar el modelo y las plantillas, abrir documentos y procesar páginas.
 */
#include "hieroocr.h"

#include <SDL.h>
#include <SDL_image.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static const char *font_paths[] = {
    "datos/NotoSansEgyptianHieroglyphs-Regular.ttf",
    "NotoSansEgyptianHieroglyphs-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSansEgyptianHieroglyphs-Regular.ttf",
    "/usr/share/fonts/noto/NotoSansEgyptianHieroglyphs-Regular.ttf",
    "/usr/share/fonts/google-noto/NotoSansEgyptianHieroglyphs-Regular.ttf",
    "/usr/local/share/fonts/NotoSansEgyptianHieroglyphs-Regular.ttf",
    "/system/fonts/NotoSansEgyptianHieroglyphs-Regular.ttf",   /* Android */
    NULL
};

static const char *unicode_paths[] = {
    "/usr/share/unicode/UnicodeData.txt",
    "/usr/share/unicode-data/UnicodeData.txt",
    "/usr/share/unidata/UnicodeData.txt",
    "UnicodeData.txt",
    "datos/UnicodeData.txt",
    NULL
};

static const char *model_paths[] = {
    "datos/modelo_fotos.hmod", "modelo_fotos.hmod",   /* fuente + fotografías, si se ha entrenado */
    "datos/modelo.hmod", "modelo.hmod", "/usr/local/share/hieroocr/modelo.hmod",
    "/usr/share/hieroocr/modelo.hmod", NULL
};

static const char *list_paths[] = {
    "datos/gardiner.tsv", "gardiner.tsv", "/usr/local/share/hieroocr/gardiner.tsv",
    "/usr/share/hieroocr/gardiner.tsv", NULL
};

/* Una ruta relativa se busca en la carpeta actual y, si no está, junto al
 * ejecutable (en Windows el programa suele abrirse con doble clic). */
static const char *locate(const char *rel)
{
    if (access(rel, R_OK) == 0)
        return rel;
    if (rel[0] == '/' || strchr(rel, ':'))
        return NULL;
    static char *base;
    static int tried;
    if (!tried) {
        tried = 1;
        base = SDL_GetBasePath();
    }
    if (!base)
        return NULL;
    char p[1200];
    snprintf(p, sizeof p, "%s%s", base, rel);
    return access(p, R_OK) == 0 ? strdup(p) : NULL;
}

static const char *first_existing(const char **list)
{
    for (; *list; list++) {
        const char *p = locate(*list);
        if (p)
            return p;
    }
    return NULL;
}

void app_find_data(Options *o)
{
    if (!o->font)
        o->font = first_existing(font_paths);
    if (!o->font_ext) {
        static const char *ext_paths[] = {"datos/NewGardiner.ttf", "NewGardiner.ttf",
                                          "/usr/local/share/hieroocr/NewGardiner.ttf", NULL};
        o->font_ext = first_existing(ext_paths);
    }
    if (!o->unicode)
        o->unicode = first_existing(unicode_paths);
    if (!o->data_dir) {
        static const char *dirs[] = {"datos", ".", "/usr/local/share/hieroocr", "/usr/share/hieroocr", NULL};
        for (const char **d = dirs; *d && !o->data_dir; d++) {
            char p[600];
            snprintf(p, sizeof p, "%s/openglyph_diccionario.tsv", *d);
            const char *f = locate(p);
            if (f) {   /* la carpeta del fichero encontrado */
                char *dd = strdup(f);
                char *slash = strrchr(dd, '/');
                char *bs = strrchr(dd, '\\');
                if (bs && (!slash || bs > slash))
                    slash = bs;
                if (slash)
                    *slash = 0;
                o->data_dir = dd;
            }
        }
    }
    if (o->data_dir && dict_load(o->data_dir, getenv("HIEROOCR_CORPUS_EXCLUIR")) > 0)
        fprintf(stderr, "OpenGlyph: %d entradas de diccionario, %d renglones de corpus\n",
                dict_count(), corpus_count());
    if (!o->list)
        o->list = first_existing(list_paths);
    if (o->list) {
        int ns = signs_load(o->list);
        if (ns > 0)
            fprintf(stderr, "Lista de Gardiner %s: %d signos\n", o->list, ns);
        else
            fprintf(stderr, "Aviso: no se puede leer la lista %s\n", o->list);
    }
}

/* Modelo entrenado (o, si no hay, la fuente) + plantillas aprendidas. */
/* Modelo propio en escritorio (.hmod soltado en la ventana): se guarda en la
 * carpeta de datos del usuario y tiene prioridad sobre los de datos/. NULL en
 * Android e iOS, donde el modelo importado va a datos/modelo_fotos.hmod. */
const char *app_user_model(void)
{
    static char *path;
    static int tried;
#if defined(__ANDROID__) || HIERO_IOS
    return NULL;
#endif
    if (!tried) {
        tried = 1;
        char *pref = SDL_GetPrefPath("HieroOCR", "HieroOCR");
        if (pref) {
            size_t n = strlen(pref) + 32;
            path = malloc(n);
            if (path)
                snprintf(path, n, "%smodelo_usuario.hmod", pref);
            SDL_free(pref);
        }
    }
    return path;
}

int app_has_user_model(void)
{
    const char *u = app_user_model();
    return u && access(u, R_OK) == 0;
}

int app_load_templates(Options *o, TemplateSet *ts, int model_from_search)
{
    ts_init(ts);
    if (!o->model || model_from_search)
        o->model = o->gui && app_has_user_model() ? app_user_model() : first_existing(model_paths);
    int have_model = 0;
    if (!o->no_font && o->model)
        have_model = ts_load_model(ts, o->model) > 0;
    if (!o->no_font && !have_model) {
        if (!o->font || !o->unicode)
            fprintf(stderr, "Aviso: falta la fuente jeroglífica o UnicodeData.txt; usa -f y -U.\n");
        else
            ts_load_font(ts, o->font, o->unicode);
    }
    ts_load_user(ts, o->tmpl_dir);
    return have_model;
}

/* HIEROOCR_DEPURAR=carpeta: guarda la imagen binarizada con los renglones (azul),
 * las columnas (verde), el sentido (rojo: de derecha a izquierda) y los signos. */
static void debug_dump(const Page *p)
{
    const char *dir = getenv("HIEROOCR_DEPURAR");
    struct stat st;
    if (!dir || stat(dir, &st) != 0 || !S_ISDIR(st.st_mode) || !p->bin.px)
        return;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, p->bin.w, p->bin.h, 32, SDL_PIXELFORMAT_RGBA32);
    if (!s)
        return;
    SDL_LockSurface(s);
    for (int y = 0; y < p->bin.h; y++) {
        uint32_t *row = (uint32_t *)((uint8_t *)s->pixels + (size_t)y * s->pitch);
        for (int x = 0; x < p->bin.w; x++) {
            int l = p->label ? p->label[(size_t)y * p->bin.w + x] : -1;
            int used = l >= 0 && p->comp_glyph[l] >= 0;
            uint8_t v = p->bin.px[(size_t)y * p->bin.w + x] ? (used ? 0 : 150) : 255;
            row[x] = SDL_MapRGBA(s->format, v, v, v, 255);
        }
    }
    SDL_UnlockSurface(s);
    for (int l = 0; l < p->nlines; l++) {
        const Line *ln = &p->lines[l];
        Uint32 c = ln->rtl ? SDL_MapRGBA(s->format, 220, 0, 0, 255)
                 : ln->vertical ? SDL_MapRGBA(s->format, 0, 160, 0, 255) : SDL_MapRGBA(s->format, 0, 0, 220, 255);
        SDL_Rect r = {ln->r.x0, ln->r.y0, ln->r.x1 - ln->r.x0 + 1, 2};
        SDL_FillRect(s, &r, c);
        r.y = ln->r.y1 - 1;
        SDL_FillRect(s, &r, c);
        r = (SDL_Rect){ln->r.x0, ln->r.y0, 2, ln->r.y1 - ln->r.y0 + 1};
        SDL_FillRect(s, &r, c);
        r.x = ln->r.x1 - 1;
        SDL_FillRect(s, &r, c);
    }
    const char *base = strrchr(p->path, '/');
    char out[1200];
    snprintf(out, sizeof out, "%s/%s-seg.png", dir, base ? base + 1 : p->path);
    IMG_SavePNG(s, out);
    SDL_FreeSurface(s);
}

/* HIEROOCR_EXPORTAR_SIGNOS=carpeta: guarda cada signo reconocido (su máscara de tinta,
 * su caja, renglón, código y candidatos) para preparar el entrenamiento con una
 * edición: <carpeta>/pNNNN.tsv y pNNNN.bin (por signo: ancho, alto y un byte por píxel). */
static void export_glyphs(const Page *p, const TemplateSet *ts)
{
    const char *dir = getenv("HIEROOCR_EXPORTAR_SIGNOS");
    struct stat st;
    if (!dir || stat(dir, &st) != 0 || !S_ISDIR(st.st_mode))
        return;
    char a[1200], b[1200];
    snprintf(a, sizeof a, "%s/p%04d.tsv", dir, p->pageno);
    snprintf(b, sizeof b, "%s/p%04d.bin", dir, p->pageno);
    FILE *ft = fopen(a, "w"), *fb = fopen(b, "wb");
    if (!ft || !fb) {
        if (ft) fclose(ft);
        if (fb) fclose(fb);
        return;
    }
    for (int i = 0; i < p->ng; i++) {
        const Glyph *g = &p->g[i];
        if (!g->alive)
            continue;
        uint8_t *m = NULL;
        int w = 0, h = 0;
        if (glyph_mask(p, i, &m, &w, &h) != 0 || !m)
            continue;
        int32_t wh[2] = {w, h};
        fwrite(wh, 4, 2, fb);
        fwrite(m, 1, (size_t)w * h, fb);
        free(m);
        const Line *ln = g->line >= 0 && g->line < p->nlines ? &p->lines[g->line] : NULL;
        fprintf(ft, "%d\t%d\t%d\t%d\t%d\t%d\t%d\t%.1f\t%s\t%.4f", p->pageno, i, g->line, g->r.x0, g->r.y0,
                g->r.x1, g->r.y1, ln ? ln->q : 0.0f, g->code[0] ? g->code : "-", g->score);
        for (int k = 0; k < g->ncand && k < 5; k++)
            fprintf(ft, "\t%s:%.4f", ts->t[g->cand[k]].code, g->cand_score[k]);
        fputc('\n', ft);
    }
    fclose(ft);
    fclose(fb);
}

int process_page(Page *p, const Options *o, const TemplateSet *ts)
{
    if (p->processed)
        return 0;
    gray_free(&p->gray);   /* (la interfaz puede haberla cargado sólo para mostrarla) */
    if (gray_load(p->path, &p->gray))
        return -1;
    if (p->photo || o->flatten)
        gray_flatten(&p->gray);
    page_segment(p, o);
    classify_page(p, ts, o->dir);
    if (!o->no_lm && lm_ready()) {
        int ch = lm_rerank_page(p, o, ts);
        if (ch)
            fprintf(stderr, "Página %d: el corpus ha cambiado %d signos\n", p->pageno, ch);
    }
    p->processed = 1;
    debug_dump(p);
    export_glyphs(p, ts);
    int ncol = 0;
    for (int l = 0; l < p->nlines; l++)
        ncol += p->lines[l].vertical;
    if (ncol)
        fprintf(stderr, "Página %d: %d renglones y %d columnas, %d signos%s\n", p->pageno,
                p->nlines - ncol, ncol, p->ng, p->nlines && p->lines[0].rtl ? " (de derecha a izquierda)" : "");
    else
        fprintf(stderr, "Página %d: %d renglones, %d signos%s\n", p->pageno, p->nlines, p->ng,
                p->nlines && p->lines[0].rtl ? " (de derecha a izquierda)" : "");
    return 0;
}

/* Documento hecho de imágenes ya preparadas (una por página). */
int doc_from_files(Doc *d, char **files, int n, int photo, int numbered)
{
    memset(d, 0, sizeof *d);
    if (n <= 0)
        return -1;
    d->pages = calloc((size_t)n, sizeof(Page));
    if (!d->pages)
        return -1;
    d->np = n;
    for (int i = 0; i < n; i++) {
        snprintf(d->pages[i].path, sizeof d->pages[i].path, "%s", files[i]);
        d->pages[i].photo = photo;
        d->pages[i].roi = (Rect){0, 0, -1, -1};
        d->pages[i].pageno = numbered ? page_number_from_path(files[i]) : 0;
        if (d->pages[i].pageno <= 0)
            d->pages[i].pageno = i + 1;
    }
    return 0;
}

/* Abre un PDF (rasterizándolo con pdftoppm) o una imagen. */
/* ¿Es un texto en MdC (.mdc, .gly, .txt)? */
int is_text_file(const char *path)
{
    const char *dot = path ? strrchr(path, '.') : NULL;
    return dot && (strcasecmp(dot, ".mdc") == 0 || strcasecmp(dot, ".gly") == 0 || strcasecmp(dot, ".txt") == 0);
}

/* Lee un texto en MdC y lo parte en renglones (por «!» y por saltos de línea). */
int mdc_file_lines(const char *path, char ***out)
{
    *out = NULL;
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 64L * 1024 * 1024) {
        fclose(f);
        return -1;
    }
    char *buf = malloc((size_t)sz + 1);
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[got] = 0;
    char *t = buf;
    if ((unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB && (unsigned char)t[2] == 0xBF)
        t += 3;   /* BOM */
    int n = 0, cap = 0;
    char **lines = NULL;
    while (*t) {
        size_t k = strcspn(t, "!\r\n");
        /* un comentario ++...+s puede contener «!»: no se corta dentro */
        char *cm = strstr(t, "++");
        if (cm && cm < t + k) {
            char *e = strstr(cm + 2, "+s");
            if (e && e + 2 > t + k)
                k = (size_t)(e + 2 - t) + strcspn(e + 2, "!\r\n");
        }
        char *l = malloc(k + 1);
        memcpy(l, t, k);
        l[k] = 0;
        char *a = l;
        while (*a == ' ' || *a == '\t' || *a == '-')
            a++;
        if (*a) {
            if (n == cap) {
                cap = cap ? 2 * cap : 64;
                lines = realloc(lines, sizeof(char *) * (size_t)cap);
            }
            memmove(l, a, strlen(a) + 1);
            lines[n++] = l;
        } else {
            free(l);
        }
        t += k;
        while (*t == '!' || *t == '\r' || *t == '\n')
            t++;
    }
    free(buf);
    *out = lines;
    return n;
}

int doc_open(Doc *d, const char *input, const Options *o)
{
    memset(d, 0, sizeof *d);
    const char *dot = strrchr(input, '.');
    if (dot && strcasecmp(dot, ".pdf") == 0) {
        char tmpdir[512] = "";
        char **files = NULL;
        int n = 0;
        if (pdf_render(input, o->dpi, o->pages, tmpdir, &files, &n) != 0)
            return -1;
        int rc = doc_from_files(d, files, n, 0, 1);   /* "p-071.png" -> página 71 */
        for (int i = 0; i < n; i++)
            free(files[i]);
        free(files);
        snprintf(d->tmpdir, sizeof d->tmpdir, "%s", tmpdir);
        return rc;
    }
    char *one = (char *)input;
    return doc_from_files(d, &one, 1, o->flatten, 0);
}

void doc_free(Doc *d)
{
    for (int i = 0; i < d->np; i++)
        page_free(&d->pages[i]);
    free(d->pages);
    if (d->tmpdir[0])
        tmpdir_remove(d->tmpdir);
    memset(d, 0, sizeof *d);
}

/* MdC de todo el documento (procesa las páginas que falten). */
int doc_to_mdc(Doc *d, const Options *o, const TemplateSet *ts, Str *out)
{
    int ok = 0;
    for (int i = 0; i < d->np; i++) {
        if (process_page(&d->pages[i], o, ts) != 0)
            continue;
        if (d->np > 1) {
            char hdr[64];
            snprintf(hdr, sizeof hdr, "++página %d+s-!\n", d->pages[i].pageno);
            str_puts(out, hdr);
        }
        page_to_mdc(&d->pages[i], o, out, i == d->np - 1);
        ok++;
    }
    return ok;
}

/* ======================================================================
 * Un texto en MdC (del corpus de OpenGlyph o de un archivo) convertido en un
 * documento como si fuera una página escaneada: se dibujan sus signos con la
 * fuente de jeroglíficos (respetando los cuadrados: «:» apila, «*» pone al
 * lado) y se crean los renglones y los signos con sus códigos ya puestos. Así
 * se puede usar con él todo lo de las páginas (Zona, Rodear, Palabras,
 * traducciones en la página, plantilla, proyecto...).
 * ====================================================================== */

#include <SDL_ttf.h>

#define TQ        72     /* lado del cuadrado, en píxeles */
#define TGAP      12     /* entre cuadrados */
#define TLINE     (TQ + 54)
#define TMARGIN   70
#define TMAXQ     30     /* cuadrados por renglón dibujado */
#define TLINES    26     /* renglones por página */

typedef struct { int id; int row, col, nrow, ncol[8]; } TSign;
typedef struct { TSign s[24]; int n, nrow; } TQuad;

/* Parte un renglón de MdC en cuadrados (con «:» y «*»). Devuelve cuántos. */
static int mdc_quadrats(const char *mdc, TQuad *q, int maxq)
{
    int nq = 0, row = 0, col = 0;
    TQuad *cur = NULL;
    const char *s = mdc;
    const char *endq = " -\t\r\n!,;";
    while (*s && nq <= maxq) {
        if (s[0] == '+' && s[1] == 's') { s += 2; continue; }
        if (s[0] == '+' && s[1]) {   /* comentarios y textos */
            const char *e = strstr(s + 2, "+s");
            s = e ? e + 2 : s + strlen(s);
            continue;
        }
        if (*s == '<') {
            s++;
            for (int k = 0; k < 2 && *s && strchr("SFHsfh0123", *s); k++)
                s++;
            continue;
        }
        if (strchr(endq, *s)) {   /* fin del cuadrado */
            cur = NULL;
            s++;
            continue;
        }
        if (*s == ':') { if (cur) { row++; col = 0; } s++; continue; }
        if (*s == '*' || *s == '&' || *s == '^') { if (cur) col++; s++; continue; }
        if (*s == '>' || strchr("()[]{}", *s)) { s++; continue; }
        char tok[64];
        int k = 0;
        while (*s && !strchr(endq, *s) && !strchr(":*&^()[]{}<>", *s) && k < (int)sizeof tok - 1)
            tok[k++] = *s++;
        tok[k] = 0;
        if (tok[0] == '$' || tok[0] == '|' || tok[0] == '#' || tok[0] == '"' || tok[0] == '\'' ||
            !strcmp(tok, "..") || !strcmp(tok, ".") || !strcmp(tok, "o") || !strcmp(tok, "O"))
            continue;
        char *cut = strpbrk(tok, "\\#");
        if (cut)
            *cut = 0;
        int id = -1, unk = 0;
        if (!tok[0] || mdc_to_ids(tok, &id, 1, &unk) != 1 || id < 0)
            continue;
        if (!cur) {
            if (nq == maxq)
                break;
            cur = &q[nq++];
            memset(cur, 0, sizeof *cur);
            row = col = 0;
        }
        if (cur->n < 24 && row < 8) {
            cur->s[cur->n++] = (TSign){id, row, col, 0, {0}};
            if (row + 1 > cur->nrow)
                cur->nrow = row + 1;
        }
    }
    return nq;
}

/* Máscaras de los signos ya dibujados con la fuente (se repiten mucho). */
typedef struct { uint32_t cp; uint8_t *m; int w, h; } MaskCache;
#define NMCACHE 4096

static const uint8_t *cached_glyph(MaskCache *mc, TTF_Font *font, uint32_t cp, int *w, int *h)
{
    unsigned i = (cp * 2654435761u) & (NMCACHE - 1);
    for (int k = 0; k < NMCACHE; k++, i = (i + 1) & (NMCACHE - 1)) {
        if (mc[i].cp == cp) {
            *w = mc[i].w;
            *h = mc[i].h;
            return mc[i].m;
        }
        if (!mc[i].cp) {
            mc[i].cp = cp;
            mc[i].m = render_glyph(font, cp, &mc[i].w, &mc[i].h);
            *w = mc[i].w;
            *h = mc[i].h;
            return mc[i].m;
        }
    }
    return NULL;
}

/* Dibuja una máscara (1 = tinta) reducida en la imagen gris, con suavizado. */
static void draw_mask(uint8_t *img, int W, int H, const uint8_t *m, int mw, int mh, int x0, int y0, int dw, int dh)
{
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++) {
            int sx0 = x * mw / dw, sx1 = (x + 1) * mw / dw, sy0 = y * mh / dh, sy1 = (y + 1) * mh / dh;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sy1 <= sy0) sy1 = sy0 + 1;
            int ink = 0, n = 0;
            for (int yy = sy0; yy < sy1 && yy < mh; yy++)
                for (int xx = sx0; xx < sx1 && xx < mw; xx++, n++)
                    ink += m[(size_t)yy * mw + xx];
            int X = x0 + x, Y = y0 + y;
            if (n && X >= 0 && Y >= 0 && X < W && Y < H) {
                int v = 255 - 255 * ink / n;
                uint8_t *d = &img[(size_t)Y * W + X];
                if (v < *d)
                    *d = (uint8_t)v;
            }
        }
}

int doc_from_mdc(Doc *d, const Options *o, const TemplateSet *ts, char **lines, int n, const char *title,
                 void (*progress)(void *ud, int i, int n), void *ud)
{
    memset(d, 0, sizeof *d);
    if (n <= 0 || !o->font || tmpdir_create(d->tmpdir) != 0)
        return -1;
    if (!TTF_WasInit() && TTF_Init() != 0)
        return -1;
    TTF_Font *font = TTF_OpenFont(o->font, 120);
    MaskCache *mc = calloc(NMCACHE, sizeof(MaskCache));
    if (!font || !mc) {
        if (font)
            TTF_CloseFont(font);
        free(mc);
        return -1;
    }
    snprintf(d->title, sizeof d->title, "%s", title ? title : "");
    /* escala común: un signo de cuadrado entero (A1) ocupa casi todo el cuadrado */
    float base = 0.9f * TQ / 100.0f;
    {
        int w = 0, h = 0;
        uint8_t *m = render_glyph(font, 0x13000, &w, &h);   /* A1 */
        if (m && h > 0)
            base = 0.9f * TQ / h;
        free(m);
    }
    /* renglones dibujados: los del texto, partidos si tienen más de TMAXQ cuadrados */
    typedef struct { TQuad *q; int nq; } Row;
    int caprow = 64, nrow = 0;
    Row *rows = malloc(sizeof(Row) * (size_t)caprow);
    static TQuad tmp[4096];
    for (int i = 0; i < n && rows; i++) {
        int nq = mdc_quadrats(lines[i] ? lines[i] : "", tmp, 4096);
        for (int a = 0; a < nq; a += TMAXQ) {
            if (nrow == caprow) {
                caprow *= 2;
                Row *nr = realloc(rows, sizeof(Row) * (size_t)caprow);
                if (!nr)
                    break;
                rows = nr;
            }
            int k = nq - a < TMAXQ ? nq - a : TMAXQ;
            rows[nrow].q = malloc(sizeof(TQuad) * (size_t)k);
            if (!rows[nrow].q)
                break;
            memcpy(rows[nrow].q, tmp + a, sizeof(TQuad) * (size_t)k);
            rows[nrow++].nq = k;
        }
    }
    int np = (nrow + TLINES - 1) / TLINES;
    d->pages = np ? calloc((size_t)np, sizeof(Page)) : NULL;
    int err = !d->pages;
    Options so = *o;   /* la segmentación de una página de libro, renglones de izquierda a derecha */
    so.kind = KIND_PAGE;
    so.layout = LAYOUT_ROWS;
    so.dir = DIR_LTR;
    so.flatten = 0;
    for (int pi = 0; pi < np && !err; pi++) {
        if (progress)
            progress(ud, pi, np);
        int r0 = pi * TLINES, r1 = r0 + TLINES < nrow ? r0 + TLINES : nrow;
        int maxq = 1;
        for (int r = r0; r < r1; r++)
            if (rows[r].nq > maxq)
                maxq = rows[r].nq;
        int W = 2 * TMARGIN + maxq * (TQ + TGAP), H = 2 * TMARGIN + (r1 - r0) * TLINE;
        uint8_t *img = malloc((size_t)W * H);
        Line *ln = calloc((size_t)(r1 - r0), sizeof(Line));
        int capg = 256, ng = 0;
        Glyph *gs = malloc(sizeof(Glyph) * (size_t)capg);
        if (!img || !ln || !gs) {
            free(img); free(ln); free(gs);
            err = 1;
            break;
        }
        memset(img, 255, (size_t)W * H);
        for (int r = r0; r < r1; r++) {
            int L = r - r0, ytop = TMARGIN + L * TLINE;
            Line *li = &ln[L];
            li->r = (Rect){1 << 30, 1 << 30, -1, -1};
            li->q = TQ;
            for (int k = 0; k < rows[r].nq; k++) {
                TQuad *q = &rows[r].q[k];
                int xq = TMARGIN + k * (TQ + TGAP);
                int ncol[8] = {0};
                for (int j = 0; j < q->n; j++)
                    if (q->s[j].col + 1 > ncol[q->s[j].row])
                        ncol[q->s[j].row] = q->s[j].col + 1;
                int nr = q->nrow ? q->nrow : 1;
                for (int j = 0; j < q->n; j++) {
                    const TSign *sg = &q->s[j];
                    const char *code = sign_code(sg->id);
                    uint32_t cp = ts_codepoint(ts, code);
                    int mw = 0, mh = 0;
                    const uint8_t *m = cp ? cached_glyph(mc, font, cp, &mw, &mh) : NULL;
                    if (!m || mw <= 0 || mh <= 0)
                        continue;
                    int cw = TQ / (ncol[sg->row] ? ncol[sg->row] : 1) - 4, ch = TQ / nr - 4;
                    float sc = base;
                    if (mw * sc > cw) sc = (float)cw / mw;
                    if (mh * sc > ch) sc = (float)ch / mh;
                    int dw = (int)(mw * sc + 0.5f), dh = (int)(mh * sc + 0.5f);
                    if (dw < 3) dw = 3;
                    if (dh < 3) dh = 3;
                    int cx = xq + (TQ * sg->col + TQ / 2) / (ncol[sg->row] ? ncol[sg->row] : 1) +
                             (ncol[sg->row] > 1 ? 0 : 0);
                    int cy = ytop + (TQ * sg->row + TQ / 2) / nr;
                    if (nr == 1)   /* un solo piso: los signos bajos, apoyados en la línea */
                        cy = ytop + TQ - dh / 2 - 2;
                    int x0 = cx - dw / 2, y0 = cy - dh / 2;
                    if (ncol[sg->row] > 1)   /* varios lado a lado: repartidos en su anchura */
                        x0 = xq + sg->col * TQ / ncol[sg->row] + (TQ / ncol[sg->row] - dw) / 2;
                    draw_mask(img, W, H, m, mw, mh, x0, y0, dw, dh);
                    if (ng == capg) {
                        capg *= 2;
                        Glyph *nn = realloc(gs, sizeof(Glyph) * (size_t)capg);
                        if (!nn)
                            break;
                        gs = nn;
                    }
                    Glyph *g = &gs[ng++];
                    memset(g, 0, sizeof *g);
                    g->r = (Rect){x0, y0, x0 + dw - 1, y0 + dh - 1};
                    g->line = L;
                    g->alive = 1;
                    g->manual = 1;   /* el código viene del texto */
                    snprintf(g->code, CODE_LEN, "%s", code);
                    if (g->r.x0 < li->r.x0) li->r.x0 = g->r.x0;
                    if (g->r.y0 < li->r.y0) li->r.y0 = g->r.y0;
                    if (g->r.x1 > li->r.x1) li->r.x1 = g->r.x1;
                    if (g->r.y1 > li->r.y1) li->r.y1 = g->r.y1;
                }
            }
            if (li->r.x1 < 0)   /* renglón vacío (sólo signos desconocidos) */
                li->r = (Rect){TMARGIN, ytop, TMARGIN + TQ, ytop + TQ};
        }
        Page *p = &d->pages[pi];
        p->pageno = pi + 1;
        snprintf(p->path, sizeof p->path, "%s/texto-%03d.png", d->tmpdir, pi + 1);
        /* en gris de 8 bits (paleta): el PNG se escribe tres veces más deprisa que en RGB */
        SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, W, H, 8, SDL_PIXELFORMAT_INDEX8);
        if (s && s->format->palette) {
            SDL_Color pal[256];
            for (int v = 0; v < 256; v++)
                pal[v] = (SDL_Color){(Uint8)v, (Uint8)v, (Uint8)v, 255};
            SDL_SetPaletteColors(s->format->palette, pal, 0, 256);
            for (int y = 0; y < H; y++)
                memcpy((uint8_t *)s->pixels + (size_t)y * s->pitch, img + (size_t)y * W, (size_t)W);
            if (IMG_SavePNG(s, p->path) != 0)
                err = 1;
            SDL_FreeSurface(s);
        } else {
            err = 1;
        }
        free(img);
        /* la tinta, segmentada como una página, y encima los renglones y signos de verdad */
        p->roi = (Rect){0, 0, W - 1, H - 1};
        if (err || gray_load(p->path, &p->gray) != 0) {
            free(ln); free(gs);
            err = 1;
            break;
        }
        page_segment(p, &so);
        free(p->lines);
        p->lines = ln;
        p->nlines = r1 - r0;
        free(p->g);
        p->g = gs;
        p->ng = p->capg = ng;
        p->nul = 0;
        p->insc = 0;
        p->skew = 0;
        p->zone = p->roi;
        page_map_components(p);
        /* (los candidatos de cada signo se calculan en la interfaz al elegirlo: con
         * textos largos, calcularlos todos aquí tarda demasiado) */
        p->processed = 1;
        d->np = pi + 1;
    }
    for (int r = 0; r < nrow; r++)
        free(rows[r].q);
    free(rows);
    TTF_CloseFont(font);
    for (int i = 0; i < NMCACHE; i++)
        free(mc[i].m);
    free(mc);
    if (err || d->np == 0) {
        doc_free(d);
        return -1;
    }
    return 0;
}
