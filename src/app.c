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
