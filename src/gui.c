/*
 * Interfaz SDL2 para revisar el reconocimiento, corregir signos y enseñar al
 * programa la tipografía de la edición (cada corrección se guarda como
 * plantilla y mejora las siguientes páginas).
 *
 * Funciona con ratón y teclado (escritorio) y con pantalla táctil (Android):
 * toque = seleccionar, arrastrar = mover la página, pellizcar = zoom, y todas
 * las órdenes tienen botón. El tamaño de letra y botones se ajusta a la
 * densidad de la pantalla.
 */
#include "hieroocr.h"

#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define NCACHE  4096
#define MAXBTN  1600
#define MAXSEL  64
#define MAXCHIP 1024
#define MAXHITS 120

enum {
    A_NONE, A_OPEN, A_CAMERA, A_PREV_PAGE, A_NEXT_PAGE, A_FIT, A_LEARN, A_RECLASS, A_SAVE, A_SAVE_PROJ,
    A_PREV_SIGN, A_NEXT_SIGN, A_EDIT, A_DELETE, A_MERGE, A_EDIT_OK, A_EDIT_CANCEL,
    A_DICT, A_DICT_CLOSE, A_DICT_EDIT, A_DICT_GO, A_EXTEND, A_SEARCH_SEL,
    A_DIR, A_LAYOUT, A_ZONE, A_ZONE_ALL, A_ZONE_DEL,
    A_MULTI, A_SEL_BACK, A_SEL_CLEAR, A_WORDS, A_LINE_PREV, A_LINE_NEXT, A_LINE_DIR,
    A_COPY_CODES, A_COPY_UNI,
    A_CAND,                         /* A_CAND + k: candidato k */
    A_HIT = A_CAND + 16,            /* A_HIT + i: resultado i del diccionario */
    A_CHIP = A_HIT + MAXHITS,       /* A_CHIP + k: signo k del renglón */
    A_WORD = A_CHIP + MAXCHIP,      /* A_WORD + k: palabra k del renglón */
    A_PICK = A_WORD + MAXCHIP,      /* A_PICK + i: signo i de la lista de Gardiner */
    A_PICK_SEC = A_PICK + 8192,     /* A_PICK_SEC + k: sección k (0: todas) */
    A_PICK_OPEN = A_PICK_SEC + 64, A_PICK_CLOSE, A_PICK_FILTER,
    A_PICK_SHAPE,                   /* A_PICK_SHAPE + k: forma k (0: todas) */
    A_PICK_SIZE = A_PICK_SHAPE + 4, /* A_PICK_SIZE + k: tamaño k (0: todos) */
    A_PICK_END = A_PICK_SIZE + 4,
    A_CORPUS, A_CORPUS_CLOSE, A_CFILTER, A_READ_BACK, A_RWORDS, A_RQ_SEARCH, A_RQ_BACK, A_RQ_CLEAR,
    A_OPEN_TEXT, A_GRAM, A_LASSO, A_FLOAT, A_ANNOT_DEL, A_MARK, A_MODEL_RESET, A_UNDO, A_REDO, A_TEMPLATE, A_TEMPLATE_HTML, A_TEMPLATE_PDF, A_READ_PAGE, A_LANG,
    A_CTEXT,                        /* A_CTEXT + t: texto t del corpus */
    A_RLINE = A_CTEXT + 8192,       /* A_RLINE + i: renglón i del lector */
    A_RSIGN = A_RLINE + 65536       /* A_RSIGN + i * 1024 + k: signo k del renglón i */
};
static int annot_at(Page *p, int gi);

enum { B_NORMAL, B_PRIMARY, B_ON, B_LABEL, B_OFF };

typedef struct { char key[CODE_LEN + 4]; SDL_Texture *t; int w, h; SDL_Rect src; } CacheEntry;
typedef struct { SDL_Rect r; int action; } Button;
typedef struct { const char *label; int action; int style; } BtnSpec;
typedef struct { SDL_FingerID id; float x, y; } Finger;
/* Renglón del lector de textos (corpus de OpenGlyph o archivo MdC). */
typedef struct {
    int  *s, n;                 /* signos (-1: no reconocido) */
    const char *mdc, *tr, *trad;
    char *own;                  /* MdC leído de un archivo (si no, es del corpus) */
    int   hc, hw, hwords;       /* alto calculado, para qué ancho y con o sin palabras */
} RLine;

/* Estado editable de una página, para deshacer y rehacer. */
typedef struct { int page; size_t n; unsigned char *b; } Snap;
#define MAXUNDO 40

typedef struct {
    SDL_Window   *win;
    SDL_Renderer *ren;
    SDL_Texture  *tex;
    int           tex_w, tex_h;
    TTF_Font     *ui, *small, *hiero, *hiero_ext;   /* hiero_ext: signos que no tiene hiero */
    Doc          *doc;
    int           cur;
    Options      *o;
    TemplateSet  *ts;
    float         u;                      /* escala de la interfaz (1 = 96 ppp) */
    int           mobile, can_open;
    float         ratio;                  /* píxeles por punto (Retina) */
    int           inset_top, inset_bot;   /* zona segura, en píxeles */
    float         scale, offx, offy;
    int           sel, editing, dragging, learn, running;
    int           zoning, zdrag;          /* marcando la zona que se reconoce */
    int           zx0, zy0, zx1, zy1;     /* en pantalla */
    int           top_h, panel_h;         /* alto de la barra superior y del panel inferior */
    char          buf[CODE_LEN];
    char          status[256];
    Button        btn[MAXBTN];
    int           nbtn;
    /* gestos */
    int           press, moved, press_action, press_in_page;
    int           press_x, press_y;
    Finger        fing[2];
    int           nfing, ntouch, pinch;
    /* OpenGlyph: selección de varios signos, buscador y lectura */
    int           msel[MAXSEL], nmsel;    /* signos seleccionados, en orden de lectura */
    int           multi;                  /* modo «Varios»: tocar añade o quita signos */
    int           words;                  /* el renglón se muestra por palabras */
    int           rdrag, rx0, ry0, rx1, ry1;   /* rectángulo de selección (modo Varios) */
    int           chip_g[MAXCHIP], nchip; /* signos de las casillas del renglón */
    int           wseg_s[MAXCHIP], wseg_n[MAXCHIP], nwseg;   /* palabras del renglón (en chip_g) */
    float         pscroll;                /* desplazamiento del panel inferior */
    int           picker;                 /* lista de Gardiner abierta (dentro de «Escribir código») */
    int           corpus_ui;              /* 1: lista de textos de OpenGlyph, 2: lector de un texto */
    int           dict_on_top;            /* el diccionario se ha abierto encima de la lista o del lector */
    char          cfilt[64];
    int           cedit;
    int           rtext;                  /* texto del corpus en el lector (-1: un archivo MdC) */
    char          rtitle[300];
    RLine        *rl;
    int           nrl, runk, rwords, rgoto;
    int           rq_line[MAXSEL], rq_pos[MAXSEL], nrq;   /* signos del lector elegidos para buscar */
    float         rd_scroll, cl_scroll;
    int           gram;                   /* marcar inicios de frase (barra roja) y verbos (círculo rojo) */
    int           lasso, ldrag, nlp, caplp;   /* «Rodear»: trazo a mano alzada alrededor de signos */
    int           marking, sdrag;             /* «Marcar signo»: rectángulo de un signo completo */
    SDL_FPoint   *lp;
    int           hits_inside;            /* los resultados son palabras dentro de lo rodeado */
    int           pick_sec;               /* sección elegida (0: todas) */
    int           pick_shape, pick_size;  /* forma y tamaño elegidos (0: todos) */
    int           cap_panel;              /* foto de la pantalla: la ventana ya es el panel del diccionario */
    int           panel_full, press_in_panel;
    int           bclip_on;
    SDL_Rect      bclip;                  /* zona visible donde se registran botones */
    int           overlay;                /* buscador abierto */
    int           sedit;                  /* escribiendo en el buscador */
    char          query[160];
    int           q_from_sel;             /* la consulta viene de la selección */
    DictHit       hits[MAXHITS];
    int           nhits, ntotal;
    float         ov_scroll;
    int           ov_y0, ov_y1;
    unsigned      rd_key;                 /* lectura del renglón en caché */
    char          rd_text[1200], rd_word[400];
    CacheEntry    cache[NCACHE];
    int           ncache;
    /* deshacer / rehacer */
    Snap          undo[MAXUNDO], redo[MAXUNDO];
    int           nundo, nredo;
    int           hist_skip;              /* lo que acaba de pasar es deshacer o rehacer */
    int           tpl_pick;               /* eligiendo el formato de la plantilla (HTML o PDF) */
    unsigned      docgen;                 /* cambia al abrir otro documento */
} Gui;

static Uint32 g_event_type = (Uint32)-1;

uint32_t gui_event_type(void)
{
    if (g_event_type == (Uint32)-1)
        g_event_type = SDL_RegisterEvents(1);
    return g_event_type;
}

void request_free(Request *r)
{
    if (!r)
        return;
    for (int i = 0; i < r->n; i++)
        free(r->files[i]);
    free(r->files);
    free(r);
}

static const char *ui_font_paths[] = {
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
    "/system/fonts/Roboto-Regular.ttf",          /* Android */
    "/system/fonts/NotoSans-Regular.ttf",
    "/system/fonts/DroidSans.ttf",
    "/System/Library/Fonts/Supplemental/Arial.ttf",
    "C:/Windows/Fonts/segoeui.ttf",
    "C:/Windows/Fonts/arial.ttf",
    "datos/DejaVuSans.ttf",                       /* iOS: la lleva la aplicación */
    NULL
};

static TTF_Font *open_ui_font(int size)
{
    const char *env = getenv("HIEROOCR_UI_FONT");
    if (env) {
        TTF_Font *f = TTF_OpenFont(env, size);
        if (f)
            return f;
    }
    for (const char **p = ui_font_paths; *p; p++) {
        TTF_Font *f = TTF_OpenFont(*p, size);
        if (f)
            return f;
    }
    const char *win = getenv("WINDIR");   /* Windows instalado fuera de C: */
    if (win) {
        char p[600];
        snprintf(p, sizeof p, "%s\\Fonts\\segoeui.ttf", win);
        TTF_Font *f = TTF_OpenFont(p, size);
        if (!f) {
            snprintf(p, sizeof p, "%s\\Fonts\\arial.ttf", win);
            f = TTF_OpenFont(p, size);
        }
        return f;
    }
    return NULL;
}

static float ui_scale(void)
{
    float u = 1.0f;
    const char *e = getenv("HIEROOCR_UI_SCALE");
    if (e) {
        u = (float)atof(e);
    } else {
#ifdef __ANDROID__
        float ddpi = 0;
        if (SDL_GetDisplayDPI(0, &ddpi, NULL, NULL) == 0 && ddpi > 0)
            u = ddpi / 160.0f;
        else
            u = 2.0f;
#endif
    }
    if (u < 0.75f) u = 0.75f;
    if (u > 4.0f) u = 4.0f;
    return u;
}

#define U(v) ((int)lroundf((v) * g->u))

static int has_doc(Gui *g) { return g->doc && g->doc->np > 0; }
static Page *cur_page(Gui *g) { return has_doc(g) ? &g->doc->pages[g->cur] : NULL; }

/* ---------- texto ---------- */

static SDL_Texture *make_text(Gui *g, TTF_Font *f, const char *s, SDL_Color c, int *w, int *h)
{
    if (!f || !s || !*s)
        return NULL;
    SDL_Surface *sf = TTF_RenderUTF8_Blended(f, s, c);
    if (!sf)
        return NULL;
    SDL_Texture *t = SDL_CreateTextureFromSurface(g->ren, sf);
    *w = sf->w;
    *h = sf->h;
    SDL_FreeSurface(sf);
    return t;
}

static int text_w(TTF_Font *f, const char *s)
{
    int w = 0, h = 0;
    if (f && s && *s)
        TTF_SizeUTF8(f, s, &w, &h);
    return w;
}

static int line_h(TTF_Font *f) { return f ? TTF_FontLineSkip(f) : 16; }

static int draw_text(Gui *g, TTF_Font *f, int x, int y, const char *s, SDL_Color c, int maxw)
{
    int w, h;
    SDL_Texture *t = make_text(g, f, s, c, &w, &h);
    if (!t)
        return 0;
    SDL_Rect src = {0, 0, (maxw > 0 && w > maxw) ? maxw : w, h};
    SDL_Rect dst = {x, y, src.w, h};
    SDL_RenderCopy(g->ren, t, &src, &dst);
    SDL_DestroyTexture(t);
    return src.w;
}

/* Texto partido en renglones por los espacios; devuelve el alto ocupado. */
static int draw_wrapped(Gui *g, TTF_Font *f, int x, int y, const char *s, SDL_Color c,
                        int maxw, int maxlines, int draw)
{
    if (!f || !s || !*s)
        return 0;
    int lh = line_h(f), nl = 0;
    char line[1024];
    const char *p = s;
    while (*p && nl < maxlines) {
        size_t best = 0, i = 0;
        for (;;) {
            size_t j = i;
            while (p[j] && p[j] != ' ')
                j++;
            if (j >= sizeof line)
                break;
            memcpy(line, p, j);
            line[j] = 0;
            int w = text_w(f, line);
            if (w > maxw && best > 0)
                break;
            best = j;
            if (!p[j] || w > maxw)
                break;
            i = j + 1;
        }
        size_t take = (nl == maxlines - 1) ? strlen(p) : best;
        if (take == 0)
            take = strlen(p);
        if (take >= sizeof line)
            take = sizeof line - 1;
        memcpy(line, p, take);
        line[take] = 0;
        if (draw)
            draw_text(g, f, x, y + nl * lh, line, c, maxw);
        nl++;
        p += take;
        while (*p == ' ')
            p++;
    }
    return nl * lh;
}

/* Etiquetas de código y dibujos de jeroglíficos, en caché (hay cientos por página). */
static CacheEntry *cached(Gui *g, const char *code, char kind, SDL_Color c)
{
    char key[CODE_LEN + 4];
    snprintf(key, sizeof key, "%c%s", kind, code);
    for (int i = 0; i < g->ncache; i++)
        if (strcmp(g->cache[i].key, key) == 0)
            return &g->cache[i];
    if (g->ncache >= NCACHE)
        return NULL;
    CacheEntry *e = &g->cache[g->ncache];
    e->t = NULL;
    if (kind == 'H') {
        uint32_t cp = ts_codepoint(g->ts, code);
        if (!cp) {   /* signos de la lista que no están en el modelo (lista extendida) */
            const SignInfo *si = sign_find(code);
            cp = si ? si->cp : 0;
        }
        TTF_Font *hf = g->hiero;
        if (cp && hf && !TTF_GlyphIsProvided32(hf, cp) && g->hiero_ext && TTF_GlyphIsProvided32(g->hiero_ext, cp))
            hf = g->hiero_ext;
        if (cp && hf) {
            SDL_Surface *s0 = TTF_RenderGlyph32_Blended(hf, cp, c);
            SDL_Surface *sf = s0 ? SDL_ConvertSurfaceFormat(s0, SDL_PIXELFORMAT_RGBA32, 0) : NULL;
            if (s0)
                SDL_FreeSurface(s0);
            if (sf) {
                /* recorta el margen que deja la fuente alrededor del signo */
                int x0 = sf->w, y0 = sf->h, x1 = -1, y1 = -1;
                SDL_LockSurface(sf);
                for (int y = 0; y < sf->h; y++) {
                    const uint8_t *row = (const uint8_t *)sf->pixels + (size_t)y * sf->pitch;
                    for (int x = 0; x < sf->w; x++)
                        if (row[4 * x + 3] > 24) {
                            if (x < x0) x0 = x;
                            if (x > x1) x1 = x;
                            if (y < y0) y0 = y;
                            if (y > y1) y1 = y;
                        }
                }
                SDL_UnlockSurface(sf);
                e->t = SDL_CreateTextureFromSurface(g->ren, sf);
                if (x1 >= x0)
                    e->src = (SDL_Rect){x0, y0, x1 - x0 + 1, y1 - y0 + 1};
                else
                    e->src = (SDL_Rect){0, 0, sf->w, sf->h};
                e->w = e->src.w;
                e->h = e->src.h;
                SDL_FreeSurface(sf);
            }
        }
    } else {
        e->t = make_text(g, g->small, code, c, &e->w, &e->h);
        e->src = (SDL_Rect){0, 0, e->w, e->h};
    }
    if (!e->t)
        return NULL;
    snprintf(e->key, sizeof e->key, "%s", key);
    g->ncache++;
    return e;
}

static int selection(Gui *g, int *out, int max);
static int in_selection(Gui *g, int gi);
static void sel_single(Gui *g, int gi);
static void red(Gui *g);
static void mark_grammar(Gui *g, const int *ids, int n, const SDL_Rect *rc, const char *starts,
                         int vertical, int rtl);
static void update_reading(Gui *g);
static int draw_signs(Gui *g, int x, int y, int h, const int *ids, int n, int maxw, int draw);
static void draw_button(Gui *g, SDL_Rect r, const char *label, int style);

/* ---------- botones ---------- */

static void set_rgb(Gui *g, int r, int gg, int b) { SDL_SetRenderDrawColor(g->ren, (Uint8)r, (Uint8)gg, (Uint8)b, 255); }

static void draw_button(Gui *g, SDL_Rect r, const char *label, int style)
{
    SDL_Color fg = {25, 25, 25, 255};
    if (style == B_PRIMARY) {
        set_rgb(g, 38, 84, 160);
        fg = (SDL_Color){255, 255, 255, 255};
    } else if (style == B_ON) {
        set_rgb(g, 205, 232, 205);
    } else if (style == B_LABEL) {
        set_rgb(g, 236, 234, 228);
    } else if (style == B_OFF) {   /* no se puede usar ahora (p. ej. nada que deshacer) */
        set_rgb(g, 244, 243, 239);
        fg = (SDL_Color){160, 160, 160, 255};
    } else {
        set_rgb(g, 252, 251, 248);
    }
    SDL_RenderFillRect(g->ren, &r);
    if (style != B_LABEL) {
        set_rgb(g, 150, 150, 150);
        SDL_RenderDrawRect(g->ren, &r);
    }
    int tw = text_w(g->ui, label), th = line_h(g->ui);
    draw_text(g, g->ui, r.x + (r.w - tw) / 2, r.y + (r.h - th) / 2, label, fg, r.w - 4);
}

static void add_button(Gui *g, SDL_Rect r, int action)
{
    if (g->bclip_on) {   /* panel desplazado: sólo cuenta la parte visible */
        SDL_Rect v;
        if (!SDL_IntersectRect(&r, &g->bclip, &v))
            return;
        r = v;
    }
    if (action != A_NONE && g->nbtn < MAXBTN)
        g->btn[g->nbtn++] = (Button){r, action};
}

static int button_at(Gui *g, int x, int y)
{
    for (int i = g->nbtn - 1; i >= 0; i--) {
        SDL_Rect *r = &g->btn[i].r;
        if (x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h)
            return g->btn[i].action;
    }
    return A_NONE;
}

/* Coloca botones de izquierda a derecha, pasando a otra fila si no caben. */
static int flow_buttons(Gui *g, int x0, int y0, int maxw, const BtnSpec *b, int n, int draw)
{
    int bh = U(34), gap = U(6), padx = U(12);
    int x = x0, y = y0;
    for (int i = 0; i < n; i++) {
        int w = text_w(g->ui, b[i].label) + 2 * padx;
        if (w > maxw)
            w = maxw;
        if (x > x0 && x + w > x0 + maxw) {
            x = x0;
            y += bh + gap;
        }
        SDL_Rect r = {x, y, w, bh};
        if (draw) {
            draw_button(g, r, b[i].label, b[i].style);
            add_button(g, r, b[i].action);
        }
        x += w + gap;
    }
    return n ? y + bh - y0 : 0;
}

/* ---------- disposición ---------- */

static int toolbar(Gui *g, int ww, int draw)
{
    BtnSpec b[28];
    int n = 0;
    char pg[48], sdir[48];
    if (g->o->capture)   /* foto de la pantalla: sólo la página, sin barra */
        return 0;
    if (g->can_open)
        b[n++] = (BtnSpec){T("Abrir"), A_OPEN, B_PRIMARY};
    if (!HIERO_IOS)
        b[n++] = (BtnSpec){T("Flotante"), A_FLOAT, B_NORMAL};
    if (g->mobile)
        b[n++] = (BtnSpec){T("Cámara"), A_CAMERA, B_PRIMARY};
    if (dict_loaded())
    {
        int dict_on = g->overlay && !g->picker && (!g->corpus_ui || g->dict_on_top);
        b[n++] = (BtnSpec){T("Diccionario"), dict_on ? A_DICT_CLOSE : A_DICT, dict_on ? B_ON : B_NORMAL};
        int txt_on = g->corpus_ui && !g->dict_on_top;
        b[n++] = (BtnSpec){T("Textos"), txt_on ? A_CORPUS_CLOSE : A_CORPUS, txt_on ? B_ON : B_NORMAL};
        if (has_doc(g) || g->corpus_ui)
            b[n++] = (BtnSpec){T("Frases y verbos"), A_GRAM, g->gram ? B_ON : B_NORMAL};
    }
    if (has_doc(g)) {
        if (g->doc->np > 1) {
            snprintf(pg, sizeof pg, T("Pág. %d (%d/%d)"), cur_page(g)->pageno, g->cur + 1, g->doc->np);
            b[n++] = (BtnSpec){"<", A_PREV_PAGE, B_NORMAL};
            b[n++] = (BtnSpec){pg, A_NONE, B_LABEL};
            b[n++] = (BtnSpec){">", A_NEXT_PAGE, B_NORMAL};
        }
        b[n++] = (BtnSpec){T("Deshacer"), A_UNDO, g->nundo ? B_NORMAL : B_OFF};
        b[n++] = (BtnSpec){T("Rehacer"), A_REDO, g->nredo ? B_NORMAL : B_OFF};
        b[n++] = (BtnSpec){T("Ajustar"), A_FIT, B_NORMAL};
        Page *cp = cur_page(g);
        int nrtl = 0;
        for (int l = 0; cp && l < cp->nlines; l++)
            nrtl += cp->lines[l].rtl;
        const char *det = cp && cp->nlines ? (2 * nrtl > cp->nlines ? " (<<)" : " (>>)") : "";
        snprintf(sdir, sizeof sdir, T("Sentido: %s%s"), g->o->dir == DIR_LTR ? ">>" : g->o->dir == DIR_RTL ? "<<" : T("auto"),
                 g->o->dir == DIR_AUTO ? det : "");
        b[n++] = (BtnSpec){sdir, A_DIR, g->o->dir != DIR_AUTO ? B_ON : B_NORMAL};
        b[n++] = (BtnSpec){g->o->layout == LAYOUT_ROWS ? T("Texto: renglones")
                           : g->o->layout == LAYOUT_COLS ? T("Texto: columnas") : T("Texto: auto"),
                           A_LAYOUT, g->o->layout != LAYOUT_AUTO ? B_ON : B_NORMAL};
        b[n++] = (BtnSpec){g->zoning ? T("Marca la zona…") : cp && cp->roi.x1 >= 0 ? T("Otra zona") : T("Zona"),
                           A_ZONE, g->zoning || (cp && !cp->processed) ? B_ON : B_NORMAL};
        if (g->zoning)
            b[n++] = (BtnSpec){T("Toda la página"), A_ZONE_ALL, B_NORMAL};
        else if (cp && cp->roi.x1 >= 0)
            b[n++] = (BtnSpec){T("Quitar zona"), A_ZONE_DEL, B_NORMAL};
        b[n++] = (BtnSpec){g->lasso ? T("Rodear: sí") : T("Rodear"), A_LASSO, g->lasso ? B_ON : B_NORMAL};
        b[n++] = (BtnSpec){g->marking ? T("Marca el signo…") : T("Marcar signo"), A_MARK, g->marking ? B_ON : B_NORMAL};
        b[n++] = (BtnSpec){g->learn ? T("Aprender: sí") : T("Aprender: no"), A_LEARN, g->learn ? B_ON : B_NORMAL};
        b[n++] = (BtnSpec){T("Reclasificar"), A_RECLASS, B_NORMAL};
        b[n++] = (BtnSpec){g->mobile ? T("Compartir proyecto") : T("Guardar proyecto"), A_SAVE_PROJ, B_NORMAL};
        b[n++] = (BtnSpec){g->mobile ? T("Compartir MdC") : T("Exportar MdC"), A_SAVE, B_NORMAL};
        b[n++] = (BtnSpec){g->mobile ? T("Compartir plantilla") : T("Exportar plantilla"), A_TEMPLATE,
                           g->tpl_pick ? B_ON : B_NORMAL};
        if (g->tpl_pick) {
            b[n++] = (BtnSpec){T("PDF"), A_TEMPLATE_PDF, B_PRIMARY};
            b[n++] = (BtnSpec){T("HTML"), A_TEMPLATE_HTML, B_PRIMARY};
        }
        static char lang_lbl[64];   /* el idioma, también con un documento abierto */
        snprintf(lang_lbl, sizeof lang_lbl, "%s: %s", T("Idioma"), lang_code(lang_get()));
        for (char *c = lang_lbl + strlen(lang_lbl) - 2; *c; c++)
            *c = (char)(*c - 32 * (*c >= 'a' && *c <= 'z'));
        b[n++] = (BtnSpec){lang_lbl, A_LANG, B_NORMAL};
    }
    int pad = U(6), top = g->inset_top;
    int h = n ? flow_buttons(g, pad, pad + top, ww - 2 * pad, b, n, 0) + 2 * pad + top : top;
    if (draw && n) {
        SDL_Rect bar = {0, 0, ww, h};
        set_rgb(g, 236, 234, 228);
        SDL_RenderFillRect(g->ren, &bar);
        set_rgb(g, 150, 150, 150);
        SDL_RenderDrawLine(g->ren, 0, h - 1, ww, h - 1);
        flow_buttons(g, pad, pad + top, ww - 2 * pad, b, n, 1);
    }
    return h;
}


/* UTF-8 de un punto de código. */
static int utf8_put(char *o, uint32_t c)
{
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | (c >> 6)); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) {
        o[0] = (char)(0xE0 | (c >> 12)); o[1] = (char)(0x80 | ((c >> 6) & 63)); o[2] = (char)(0x80 | (c & 63));
        return 3;
    }
    o[0] = (char)(0xF0 | (c >> 18)); o[1] = (char)(0x80 | ((c >> 12) & 63));
    o[2] = (char)(0x80 | ((c >> 6) & 63)); o[3] = (char)(0x80 | (c & 63));
    return 4;
}

/* Barra con los signos seleccionados dibujados y lo que se puede hacer con ellos. */
static int query_bar(Gui *g, int x, int y0, int maxw, int draw)
{
    Page *p = cur_page(g);
    const SDL_Color black = {20, 20, 20, 255}, grey = {95, 95, 95, 255};
    int s[MAXSEL], n = selection(g, s, MAXSEL), y = y0;
    int bh = U(44), padi = U(8);
    SDL_Rect box = {x, y, maxw, bh};
    if (draw) {
        set_rgb(g, 255, 255, 255);
        SDL_RenderFillRect(g->ren, &box);
        set_rgb(g, 120, 140, 190);
        SDL_RenderDrawRect(g->ren, &box);
    }
    int ids[MAXSEL], ni = 0;
    char codes[MAXSEL * (CODE_LEN + 1)] = "";
    for (int i = 0; i < n; i++) {
        const char *c = p->g[s[i]].code;
        int id = c[0] ? sign_id_find(c) : -1;
        if (id >= 0)
            ids[ni++] = id;
        strcat(codes, i ? " " : "");
        strcat(codes, c[0] ? c : "?");
    }
    int wsig = draw_signs(g, box.x + padi, box.y + U(6), bh - U(12), ids, ni, maxw / 2, draw);
    if (draw)
        draw_text(g, g->small, box.x + padi + wsig + U(10), box.y + (bh - line_h(g->small)) / 2, codes, grey,
                  maxw - wsig - 2 * padi - U(10));
    y += bh + U(6);
    char lbl[48];
    snprintf(lbl, sizeof lbl, n > 1 ? T("Buscar %d signos") : T("Buscar en el diccionario"), n);
    BtnSpec b[5];
    int nb = 0;
    if (dict_loaded())
        b[nb++] = (BtnSpec){lbl, A_SEARCH_SEL, B_PRIMARY};
    b[nb++] = (BtnSpec){g->multi ? T("Varios: sí") : T("Varios"), A_MULTI, g->multi ? B_ON : B_NORMAL};
    b[nb++] = (BtnSpec){T("Añadir el siguiente"), A_EXTEND, B_NORMAL};
    if (n > 1)
        b[nb++] = (BtnSpec){T("Quitar el último"), A_SEL_BACK, B_NORMAL};
    b[nb++] = (BtnSpec){T("Limpiar"), A_SEL_CLEAR, B_NORMAL};
    y += flow_buttons(g, x, y, maxw, b, nb, draw);
    if (g->multi) {
        y += U(4);
        y += draw_wrapped(g, g->small, x, y,
                          g->mobile ? T("Varios: toca signos para añadirlos o quitarlos, o arrastra un rectángulo sobre ellos.")
                                    : T("Varios: haz clic en signos para añadirlos o quitarlos, o arrastra un rectángulo."),
                          black, maxw, 2, draw);
    }
    return y - y0;
}

/* Casilla de una palabra o de un tramo sin palabra: códigos, lectura y traducción. */
static int word_card(Gui *g, int x, int y, int w, const char *codes, const char *tr, const char *trad,
                     int known, int on, int action, int draw)
{
    const SDL_Color black = {20, 20, 20, 255}, grey = {110, 110, 110, 255}, blue = {30, 70, 200, 255};
    int pad = U(6), h = pad;
    h += draw_wrapped(g, g->small, x + pad, y + h, codes, grey, w - 2 * pad, 2, 0);
    if (tr[0])
        h += draw_wrapped(g, g->ui, x + pad, y + h, tr, blue, w - 2 * pad, 1, 0);
    if (trad[0])
        h += draw_wrapped(g, g->small, x + pad, y + h, trad, black, w - 2 * pad, 2, 0);
    h += pad;
    if (draw) {
        SDL_Rect r = {x, y, w, h};
        if (on) set_rgb(g, 222, 232, 250); else set_rgb(g, 252, 251, 248);
        SDL_RenderFillRect(g->ren, &r);
        set_rgb(g, known ? 150 : 185, known ? 150 : 185, known ? 150 : 185);
        if (known) {
            SDL_RenderDrawRect(g->ren, &r);
        } else {   /* sin palabra en el diccionario: borde discontinuo */
            for (int k = 0; k < w; k += U(8)) {
                SDL_RenderDrawLine(g->ren, x + k, y, x + k + U(4), y);
                SDL_RenderDrawLine(g->ren, x + k, y + h - 1, x + k + U(4), y + h - 1);
            }
            for (int k = 0; k < h; k += U(8)) {
                SDL_RenderDrawLine(g->ren, x, y + k, x, y + k + U(4));
                SDL_RenderDrawLine(g->ren, x + w - 1, y + k, x + w - 1, y + k + U(4));
            }
        }
        add_button(g, r, action);
        int hh = pad;
        hh += draw_wrapped(g, g->small, x + pad, y + hh, codes, grey, w - 2 * pad, 2, 1);
        if (tr[0])
            hh += draw_wrapped(g, g->ui, x + pad, y + hh, tr, blue, w - 2 * pad, 1, 1);
        if (trad[0])
            draw_wrapped(g, g->small, x + pad, y + hh, trad, black, w - 2 * pad, 2, 1);
    }
    return h;
}

/* El renglón del signo activo: navegación, sentido, sus signos como casillas
 * que se tocan o, con «Palabras», dividido en palabras del diccionario. */
static int line_section(Gui *g, int x, int y0, int maxw, int draw)
{
    Page *p = cur_page(g);
    const SDL_Color black = {20, 20, 20, 255}, blue = {30, 70, 200, 255};
    int L = p->g[g->sel].line, y = y0;
    const Line *ln = &p->lines[L];
    char lbl[64];
    snprintf(lbl, sizeof lbl, "%s %d / %d", ln->vertical ? T("Columna") : T("Renglón"), L + 1, p->nlines);
    BtnSpec h[] = {
        {"<", A_LINE_PREV, B_NORMAL}, {lbl, A_NONE, B_LABEL}, {">", A_LINE_NEXT, B_NORMAL},
        {ln->rtl ? "<<" : ">>", A_LINE_DIR, B_NORMAL},
        {T("Palabras"), A_WORDS, g->words ? B_ON : B_NORMAL},
    };
    y += flow_buttons(g, x, y, maxw, h, dict_loaded() ? 5 : 4, draw) + U(6);

    /* signos del renglón en orden de lectura */
    int ids[MAXCHIP], gls[MAXCHIP];
    int n = line_sign_ids(p, L, g->o, ids, gls, MAXCHIP);
    if (n <= 0) {   /* sin diccionario: el orden del MdC */
        n = line_glyph_order(p, L, g->o, gls);
        for (int i = 0; i < n; i++)
            ids[i] = -1;
    }
    if (n > MAXCHIP)
        n = MAXCHIP;
    g->nchip = n;
    memcpy(g->chip_g, gls, sizeof(int) * (size_t)n);

    if (!g->words || !dict_loaded()) {
        int cx = x, bh = U(32), gap = U(4);
        for (int i = 0; i < n; i++) {
            const Glyph *q = &p->g[gls[i]];
            const char *c = q->code[0] ? q->code : "?";
            int w = text_w(g->ui, c) + U(14);
            if (cx > x && cx + w > x + maxw) {
                cx = x;
                y += bh + gap;
            }
            if (draw) {
                SDL_Rect r = {cx, y, w, bh};
                int style = gls[i] == g->sel ? B_PRIMARY : in_selection(g, gls[i]) ? B_ON : B_LABEL;
                draw_button(g, r, c, style);
                add_button(g, r, A_CHIP + i);
            }
            cx += w + gap;
        }
        y += bh + U(4);
    } else {
        DictWord w[256];
        int nw = dict_read(ids, n, w, 256), pos = 0, k = 0, cx = x, rowh = 0;
        int cwmax = maxw < U(520) ? maxw : U(260);
        g->nwseg = 0;
        while (pos < n && g->nwseg < MAXCHIP) {
            int start = pos, len, entry = -1;
            if (k < nw && w[k].start == pos) {
                len = w[k].len;
                entry = w[k].entry;
                k++;
            } else {
                int nextw = k < nw ? w[k].start : n;
                len = nextw - pos;
            }
            pos += len;
            char codes[400] = "", tr[256] = "", trad[256] = "";
            for (int j = start; j < start + len && strlen(codes) < 360; j++) {
                const Glyph *q = &p->g[gls[j]];
                strcat(codes, j > start ? " " : "");
                strcat(codes, q->code[0] ? q->code : "?");
            }
            int cat = GRAM_OTHER;
            if (entry >= 0) {
                const DictEntry *e = dict_entry(entry);
                translit_unicode(e->tr, tr, sizeof tr);
                snprintf(trad, sizeof trad, "%.250s", e->trad);
                cat = e->cat;
                if (g->gram && cat == GRAM_VERB && strlen(tr) + 10 < sizeof tr)
                    strcat(tr, T("  · verbo"));
            }
            int on = 0;
            for (int j = start; j < start + len; j++)
                on |= in_selection(g, gls[j]);
            int seg = g->nwseg++;
            g->wseg_s[seg] = start;
            g->wseg_n[seg] = len;
            int cw = text_w(g->small, codes) + U(14);
            int tw = text_w(g->ui, tr) + U(14), dw = text_w(g->small, trad) + U(14);
            if (tw > cw) cw = tw;
            if (dw > cw) cw = dw;
            if (cw > cwmax) cw = cwmax;
            if (cw < U(60)) cw = U(60);
            if (cx > x && cx + cw > x + maxw) {
                cx = x;
                y += rowh + U(6);
                rowh = 0;
            }
            int hgt = word_card(g, cx, y, cw, codes, tr, trad, entry >= 0, on, A_WORD + seg, draw);
            if (draw && g->gram && cat != GRAM_OTHER) {   /* inicio de frase: barra roja; verbo: borde rojo */
                red(g);
                if (cat == GRAM_START) {
                    SDL_Rect bar = {cx, y, U(4), hgt};
                    SDL_RenderFillRect(g->ren, &bar);
                } else {
                    SDL_Rect bo = {cx, y, cw, hgt}, bi = {cx + 1, y + 1, cw - 2, hgt - 2};
                    SDL_RenderDrawRect(g->ren, &bo);
                    SDL_RenderDrawRect(g->ren, &bi);
                }
            }
            if (hgt > rowh)
                rowh = hgt;
            cx += cw + U(6);
        }
        y += rowh + U(4);
        y += draw_wrapped(g, g->small, x, y,
                          T("Palabras: la lectura más frecuente de cada grafía en el diccionario y el corpus de "
                          "OpenGlyph; es una propuesta, no una traducción. Toca una palabra para seleccionarla."),
                          (SDL_Color){110, 110, 110, 255}, maxw, 3, draw) + U(2);
    }

    if (!g->editing) {
        Str s = {0};
        line_to_mdc(p, L, g->o, &s);
        char line[600];
        snprintf(line, sizeof line, T("MdC: %.580s!"), s.s ? s.s : "");
        free(s.s);
        y += draw_wrapped(g, g->small, x, y, line, blue, maxw, 2, draw) + U(4);
    }
    if (g->gram && dict_loaded())
        y += draw_wrapped(g, g->small, x, y,
                          T("En rojo: una barra marca el inicio de una frase y un círculo, un verbo. Es una "
                          "aproximación a partir del diccionario de OpenGlyph (palabras de dos o más signos)."),
                          (SDL_Color){180, 20, 20, 255}, maxw, 3, draw) + U(4);
    BtnSpec c[] = {{T("Copiar códigos"), A_COPY_CODES, B_NORMAL}, {T("Copiar Unicode"), A_COPY_UNI, B_NORMAL}};
    y += flow_buttons(g, x, y, maxw, c, 2, draw);
    (void)black;
    return y - y0;
}

static int panel(Gui *g, int ww, int y0, int draw)
{
    if (g->o->capture)
        return 0;
    Page *p = cur_page(g);
    const SDL_Color black = {20, 20, 20, 255}, grey = {90, 90, 90, 255};
    int pad = U(8), maxw = ww - 2 * pad, y = y0 + U(6);
    char line[800];

    if (!p) {
        if (!g->status[0])
            return 0;
        y += draw_wrapped(g, g->small, pad, y, g->status, grey, maxw, 2, draw);
        return y + U(6) - y0;
    }

    snprintf(line, sizeof line, T("Página %d · %d signos · %s"), p->pageno, p->ng, g->status);
    y += draw_wrapped(g, g->small, pad, y, line, grey, maxw, 2, draw) + U(4);

    if (g->sel >= 0) {
        Glyph *gl = &p->g[g->sel];
        const SignInfo *si = gl->code[0] ? sign_find(gl->code) : NULL;
        char info[360] = "";
        if (si && (si->phon[0] || si->desc[0]))
            snprintf(info, sizeof info, " · %s%s%s%s", si->desc,
                     si->phon[0] ? " [" : "", si->phon, si->phon[0] ? "]" : "");
        int vert = gl->line >= 0 && gl->line < p->nlines && p->lines[gl->line].vertical;
        snprintf(line, sizeof line, T("Signo %d · %s %d · %s%s · puntuación %.3f%s%s"),
                 g->sel, vert ? T("columna") : T("renglón"), gl->line + 1, gl->code[0] ? gl->code : "?", info, gl->score,
                 gl->manual ? T(" · corregido") : "", gl->underlined ? T(" · subrayado") : "");
        y += draw_wrapped(g, g->ui, pad, y, line, black, maxw, 2, draw) + U(4);

        int ai = annot_at(p, g->sel);
        if (ai >= 0) {   /* la traducción puesta en la página para este signo */
            snprintf(line, sizeof line, T("En la página: %s — %s"), p->an[ai].tr, p->an[ai].trad);
            y += draw_wrapped(g, g->small, pad, y, line, (SDL_Color){20, 60, 190, 255}, maxw, 2, draw) + U(4);
            BtnSpec qa[] = {{T("Quitar la traducción de la página"), A_ANNOT_DEL, B_NORMAL}};
            y += flow_buttons(g, pad, y, maxw, qa, 1, draw) + U(6);
        }
        /* barra de búsqueda: los signos seleccionados, dibujados, como en hieroglyphs.ai */
        y += query_bar(g, pad, y, maxw, draw) + U(6);

        if (dict_loaded()) {   /* OpenGlyph: palabra del signo y lectura del renglón */
            const SDL_Color brown = {120, 60, 10, 255};
            update_reading(g);
            if (g->nmsel <= 1 && g->rd_word[0]) {
                snprintf(line, sizeof line, T("Palabra: %s"), g->rd_word);
                y += draw_wrapped(g, g->ui, pad, y, line, brown, maxw, 2, draw) + U(2);
            }
            if (g->rd_text[0] && !g->words) {
                snprintf(line, sizeof line, T("Lectura: %.400s"), g->rd_text);
                y += draw_wrapped(g, g->small, pad, y, line, brown, maxw, 2, draw) + U(4);
            }
        }

        /* candidatos: casillas que se pueden tocar */
        int gap = U(6), cw = (maxw - (NCAND - 1) * gap) / NCAND;
        if (cw > U(190))
            cw = U(190);
        int hh = U(44), sl = line_h(g->small), ch = U(6) + hh + 2 * sl + U(4);
        if (draw) {
            for (int k = 0; k < gl->ncand; k++) {
                const char *code = g->ts->t[gl->cand[k]].code;
                SDL_Rect r = {pad + k * (cw + gap), y, cw, ch};
                int chosen = strcmp(code, gl->code) == 0;
                if (chosen) set_rgb(g, 222, 232, 250); else set_rgb(g, 252, 251, 248);
                SDL_RenderFillRect(g->ren, &r);
                set_rgb(g, 150, 150, 150);
                SDL_RenderDrawRect(g->ren, &r);
                add_button(g, r, A_CAND + k);
                CacheEntry *h = cached(g, code, 'H', black);
                if (h) {   /* el signo, tan grande como quepa en la casilla */
                    float k1 = (float)hh / (h->h ? h->h : 1), k2 = (float)(cw - U(8)) / (h->w ? h->w : 1);
                    float kk = k1 < k2 ? k1 : k2;
                    int hw = (int)(h->w * kk), hgt = (int)(h->h * kk);
                    SDL_Rect d = {r.x + (cw - hw) / 2, r.y + U(4) + (hh - hgt) / 2, hw, hgt};
                    SDL_RenderCopy(g->ren, h->t, &h->src, &d);
                }
                snprintf(line, sizeof line, "%d · %s", k + 1, code);
                int tw = text_w(g->small, line);
                draw_text(g, g->small, r.x + (tw < cw ? (cw - tw) / 2 : 2), r.y + U(6) + hh, line, black, cw - 4);
                const SignInfo *ci = sign_find(code);
                char ph[24] = "";
                if (ci && ci->phon[0]) {
                    snprintf(ph, sizeof ph, "%.23s", ci->phon);
                    char *semi = strchr(ph, ';');
                    if (semi) *semi = 0;   /* sólo el primer valor fonético */
                }
                snprintf(line, sizeof line, "%s%s%s %.3f", ph[0] ? "[" : "", ph, ph[0] ? "]" : "", gl->cand_score[k]);
                tw = text_w(g->small, line);
                draw_text(g, g->small, r.x + (tw < cw ? (cw - tw) / 2 : 2), r.y + U(6) + hh + sl, line, grey, cw - 4);
            }
        }
        y += ch + U(6);

        BtnSpec b[] = {
            {T("< Anterior"), A_PREV_SIGN, B_NORMAL}, {T("Siguiente >"), A_NEXT_SIGN, B_NORMAL},
            {T("Escribir código"), A_EDIT, B_NORMAL}, {T("No es un signo"), A_DELETE, B_NORMAL},
            {T("Unir con el siguiente"), A_MERGE, B_NORMAL},
        };
        y += flow_buttons(g, pad, y, maxw, b, 5, draw) + U(8);

        /* el renglón (o la columna): sus signos, o sus palabras */
        y += line_section(g, pad, y, maxw, draw) + U(6);
    } else {
        y += draw_wrapped(g, g->ui, pad, y,
                          g->mobile ? T("Toca un signo para corregirlo o buscarlo en el diccionario. Arrastra para mover "
                                      "la página y pellizca para ampliarla.")
                                    : T("Haz clic en un signo (o pulsa Tab) para seleccionarlo; Ctrl+clic añade otro y "
                                      "Mayús+clic, un tramo del renglón."),
                          black, maxw, 2, draw) + U(6);
    }
    if (!g->mobile)
        y += draw_wrapped(g, g->small, pad, y,
                          T("Clic: seleccionar · Tab: siguiente · 1-5: candidato · Intro: escribir código · Supr: borrar · "
                          "M: unir con el siguiente · R: reclasificar · L: aprendizaje · S: guardar MdC · "
                          "E: ampliar selección · V: varios · B: buscar la selección · D: diccionario · "
                          "AvPág/RePág: página · rueda/+/-: zoom · F: ajustar · arrastrar: mover · Q: salir"),
                          grey, maxw, 3, draw) + U(4);
    return y - y0;
}

static void measure(Gui *g, int *ww, int *wh)
{
    SDL_GetRendererOutputSize(g->ren, ww, wh);
    int it = 0, ib = 0;
    platform_insets(&it, &ib);
    g->inset_top = (int)(it * g->ratio);
    g->inset_bot = (int)(ib * g->ratio);
    g->top_h = toolbar(g, *ww, 0);
    g->panel_h = g->overlay ? 0 : panel(g, *ww, 0, 0);
    if (g->panel_h > 0 || g->inset_bot)
        g->panel_h += g->inset_bot;
    g->panel_full = g->panel_h;
    if (g->panel_h > *wh / 2)
        g->panel_h = *wh / 2;
    /* el panel se desplaza si no cabe */
    float maxs = (float)(g->panel_full - g->panel_h);
    if (g->pscroll > maxs) g->pscroll = maxs;
    if (g->pscroll < 0) g->pscroll = 0;
}

/* ---------- página ---------- */

static void fit_page(Gui *g)
{
    int ww, wh;
    measure(g, &ww, &wh);
    if (!g->tex_w || !g->tex_h)
        return;
    int ah = wh - g->top_h - g->panel_h;
    float sx = (float)ww / g->tex_w, sy = (float)ah / g->tex_h;
    g->scale = sx < sy ? sx : sy;
    g->offx = (ww - g->tex_w * g->scale) / 2;
    g->offy = g->top_h + (ah - g->tex_h * g->scale) / 2;
    if (g->offy > g->top_h && sx < sy)
        g->offy = (float)g->top_h;   /* página alargada: empezar por arriba */
}

static void render(Gui *g, const char *busy);

static int load_page(Gui *g, int i)
{
    if (!g->doc || i < 0 || i >= g->doc->np)
        return -1;
    Page *p = &g->doc->pages[i];
    /* Al abrir sólo se muestra la imagen: se reconoce lo que se marque con «Zona»
     * (en las capturas de prueba, la página entera, como antes). */
    int recognize = p->roi.x1 >= 0 || (g->o->screenshot && !getenv("HIEROOCR_SIN_RECONOCER"));
    if (!p->processed && !recognize) {
        if (i != g->cur)
            sel_single(g, -1);
        if (!p->gray.px) {
            if (gray_load(p->path, &p->gray) != 0) {
                snprintf(g->status, sizeof g->status, T("No se puede leer la página %d."), p->pageno);
                return -1;
            }
            if (p->photo || g->o->flatten)
                gray_flatten(&p->gray);
        }
    } else if (!p->processed) {
        if (i != g->cur)
            sel_single(g, -1);   /* la selección es de otra página */
        char msg[96];
        snprintf(msg, sizeof msg, T("Reconociendo la página %d..."), p->pageno);
        render(g, msg);
        if (process_page(p, g->o, g->ts) != 0) {
            snprintf(g->status, sizeof g->status, T("No se puede leer la página %d."), p->pageno);
            return -1;
        }
    }
    if (g->tex)
        SDL_DestroyTexture(g->tex);
    g->tex = NULL;
    g->tex_w = g->tex_h = 0;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, p->gray.w, p->gray.h, 24, SDL_PIXELFORMAT_RGB24);
    if (!s)
        return -1;
    SDL_LockSurface(s);
    for (int y = 0; y < p->gray.h; y++) {
        uint8_t *row = (uint8_t *)s->pixels + (size_t)y * s->pitch;
        const uint8_t *src = p->gray.px + (size_t)y * p->gray.w;
        for (int x = 0; x < p->gray.w; x++)
            row[3 * x] = row[3 * x + 1] = row[3 * x + 2] = src[x];
    }
    SDL_UnlockSurface(s);
    g->tex = SDL_CreateTextureFromSurface(g->ren, s);
    g->tex_w = s->w;
    g->tex_h = s->h;
    SDL_FreeSurface(s);
    if (!g->tex) {
        snprintf(g->status, sizeof g->status, T("No se puede mostrar la página: %s"), SDL_GetError());
        g->tex_w = g->tex_h = 0;
        return -1;
    }
    g->cur = i;
    sel_single(g, -1);
    g->editing = 0;
    int ncol = 0, nrtl = 0;
    for (int l = 0; l < p->nlines; l++) {
        ncol += p->lines[l].vertical;
        nrtl += p->lines[l].rtl;
    }
    if (!p->processed) {
        snprintf(g->status, sizeof g->status, T("Sin reconocer: pulsa «Zona» y marca el texto que quieres "
                 "reconocer (o «Toda la página»)."));
        fit_page(g);
        return 0;
    }
    char what[96];
    if (ncol && ncol < p->nlines)
        snprintf(what, sizeof what, T("%d renglones y %d columnas"), p->nlines - ncol, ncol);
    else if (ncol)
        snprintf(what, sizeof what, T("%d columnas"), ncol);
    else
        snprintf(what, sizeof what, T("%d renglones"), p->nlines);
    snprintf(g->status, sizeof g->status, T("%s reconocidos%s%s."), what,
             p->nlines && 2 * nrtl > p->nlines ? T(", de derecha a izquierda") : "",
             p->skew != 0 ? T(" (imagen enderezada)") : "");
    fit_page(g);
    return 0;
}

static void hist_clear(Gui *g);

/* Sustituye el documento abierto por otro. */
/* Android: una foto de la pantalla, hecha por el botón flotante, sustituye un rato
 * al documento abierto; al terminar la búsqueda se vuelve a él. */
static Doc cap_saved;
static int cap_saved_cur, cap_active;
static void hist_clear(Gui *g);
static int load_page(Gui *g, int idx);

static void capture_begin(Gui *g, Doc *nd)
{
    hist_clear(g);
    g->docgen++;
    if (cap_active)
        doc_free(g->doc);   /* otra foto sin haber terminado la anterior */
    else
        cap_saved = *g->doc, cap_saved_cur = g->cur;
    cap_active = 1;
    *g->doc = *nd;
    g->cur = 0;
    g->sel = -1;
    g->editing = g->overlay = g->picker = g->corpus_ui = 0;
    g->zoning = g->marking = g->multi = 0;
    SDL_StopTextInput();
    if (g->tex)
        SDL_DestroyTexture(g->tex);
    g->tex = NULL;
    g->tex_w = g->tex_h = 0;
    g->o->capture = 1;
    g->lasso = 1;
    g->ldrag = g->nlp = 0;
    if (has_doc(g))
        load_page(g, 0);
    g->status[0] = 0;   /* (load_page avisa de que la página no está reconocida) */
}

static void capture_finish(Gui *g)
{
    if (!g->mobile) {   /* escritorio: gui_run termina y vuelve el botón */
        g->running = 0;
        return;
    }
    if (!cap_active)
        return;
    hist_clear(g);
    g->docgen++;
    doc_free(g->doc);
    *g->doc = cap_saved;
    memset(&cap_saved, 0, sizeof cap_saved);
    cap_active = 0;
    g->cur = cap_saved_cur < g->doc->np ? cap_saved_cur : 0;
    g->sel = -1;
    g->overlay = g->editing = 0;
    g->o->capture = 0;
    g->lasso = 0;
    g->ldrag = g->nlp = 0;
    g->status[0] = 0;
    if (g->tex)
        SDL_DestroyTexture(g->tex);
    g->tex = NULL;
    g->tex_w = g->tex_h = 0;
    if (has_doc(g))
        load_page(g, g->cur);
    platform_capture_done();
}

static void replace_doc(Gui *g, Doc *nd)
{
    hist_clear(g);
    g->docgen++;
    doc_free(g->doc);
    *g->doc = *nd;
    g->cur = 0;
    g->sel = -1;
    g->editing = 0;
    SDL_StopTextInput();
    if (g->tex)
        SDL_DestroyTexture(g->tex);
    g->tex = NULL;
    g->tex_w = g->tex_h = 0;
    if (has_doc(g))
        load_page(g, 0);
}

/* Vuelve a reconocer la página actual (otras opciones de lectura o de zona). */
static void reprocess(Gui *g)
{
    Page *p = cur_page(g);
    if (!p)
        return;
    /* la selección apunta a signos de la página que se va a liberar: fuera antes
     * de nada (load_page dibuja el aviso «Reconociendo...» con el panel) */
    sel_single(g, -1);
    g->multi = 0;
    g->rdrag = 0;
    g->marking = g->sdrag = 0;
    g->editing = 0;
    g->nchip = g->nwseg = 0;
    page_free(p);
    p->processed = 0;
    load_page(g, g->cur);
}

/* ---------- deshacer / rehacer ----------
 * Antes de cada pulsación, clic o tecla se guarda el estado editable de la página
 * actual (renglones, signos y sus códigos, traducciones puestas, zona y opciones
 * de lectura); si al terminar ha cambiado, esa copia es un paso que se puede
 * deshacer. La tinta (imagen, componentes) no se copia: si el paso cambia la
 * zona o las opciones, al deshacerlo se vuelve a reconocer la página como estaba
 * y se ponen encima los signos guardados. */

typedef struct { unsigned char *b; size_t n, cap; } Buf;

static void bput(Buf *b, const void *p, size_t n)
{
    if (!b->b && b->cap == (size_t)-1)
        return;
    if (b->n + n > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < b->n + n)
            c *= 2;
        unsigned char *nb = realloc(b->b, c);
        if (!nb) {
            free(b->b);
            b->b = NULL;
            b->cap = (size_t)-1;
            return;
        }
        b->b = nb;
        b->cap = c;
    }
    if (n)
        memcpy(b->b + b->n, p, n);
    b->n += n;
}

typedef struct {
    int dir, layout, kind, processed;
    Rect roi, zone;
    float skew, skew_cx, skew_cy, line_h;
    int insc, inverted, nlines, ng, nan, nul, ncomp;
} SnapHead;

static int snap_take(Gui *g, int pi, Snap *sn)
{
    memset(sn, 0, sizeof *sn);
    if (!g->doc || pi < 0 || pi >= g->doc->np)
        return -1;
    const Page *p = &g->doc->pages[pi];
    SnapHead h;
    memset(&h, 0, sizeof h);
    h.dir = g->o->dir;
    h.layout = g->o->layout;
    h.kind = g->o->kind;
    h.processed = p->processed;
    h.roi = p->roi;
    if (p->processed) {
        h.zone = p->zone;
        h.skew = p->skew;
        h.skew_cx = p->skew_cx;
        h.skew_cy = p->skew_cy;
        h.line_h = p->line_h;
        h.insc = p->insc;
        h.inverted = p->inverted;
        h.nlines = p->nlines;
        h.ng = p->ng;
        h.nan = p->nan;
        h.nul = p->nul;
        h.ncomp = p->comp_glyph ? p->ncomp : 0;
    }
    Buf b = {0};
    bput(&b, &h, sizeof h);
    if (p->processed) {
        bput(&b, p->lines, sizeof(Line) * (size_t)h.nlines);
        bput(&b, p->g, sizeof(Glyph) * (size_t)h.ng);
        bput(&b, p->an, sizeof(Annot) * (size_t)h.nan);
        bput(&b, p->ul, sizeof(Underline) * (size_t)h.nul);
        bput(&b, p->comp_glyph, sizeof(int) * (size_t)h.ncomp);
    }
    if (!b.b)
        return -1;
    sn->page = pi;
    sn->b = b.b;
    sn->n = b.n;
    return 0;
}

static void snap_free(Snap *sn)
{
    free(sn->b);
    sn->b = NULL;
    sn->n = 0;
}

static void hist_clear(Gui *g)
{
    for (int i = 0; i < g->nundo; i++)
        snap_free(&g->undo[i]);
    for (int i = 0; i < g->nredo; i++)
        snap_free(&g->redo[i]);
    g->nundo = g->nredo = 0;
}

static void hist_push(Snap *st, int *n, Snap *sn)
{
    if (*n == MAXUNDO) {   /* se olvida el paso más antiguo */
        snap_free(&st[0]);
        memmove(st, st + 1, sizeof(Snap) * (MAXUNDO - 1));
        (*n)--;
    }
    st[(*n)++] = *sn;
}

/* Copia de la página actual antes de algo que puede cambiarla. */
static int hist_begin(Gui *g, Snap *before, unsigned *gen)
{
    *gen = g->docgen;
    g->hist_skip = 0;
    if (!has_doc(g))
        return -1;
    return snap_take(g, g->cur, before);
}

/* Si la página ha cambiado, «before» pasa a ser un paso que se puede deshacer. */
static void hist_end(Gui *g, Snap *before, unsigned gen)
{
    if (!before->b)
        return;
    if (g->hist_skip || gen != g->docgen) {
        snap_free(before);
        return;
    }
    Snap after;
    if (snap_take(g, before->page, &after) != 0) {
        snap_free(before);
        return;
    }
    int changed = after.n != before->n || memcmp(after.b, before->b, after.n) != 0;
    snap_free(&after);
    if (!changed) {
        snap_free(before);
        return;
    }
    hist_push(g->undo, &g->nundo, before);
    for (int i = 0; i < g->nredo; i++)
        snap_free(&g->redo[i]);
    g->nredo = 0;
}

static void *dup_bytes(const unsigned char *src, size_t n)
{
    void *d = malloc(n ? n : 1);
    if (d && n)
        memcpy(d, src, n);
    return d;
}

/* Vuelve a poner la página como estaba en sn. */
static int snap_apply(Gui *g, const Snap *sn)
{
    if (!g->doc || sn->page < 0 || sn->page >= g->doc->np || sn->n < sizeof(SnapHead))
        return -1;
    Page *p = &g->doc->pages[sn->page];
    SnapHead h;
    memcpy(&h, sn->b, sizeof h);
    const unsigned char *q = sn->b + sizeof h;

    sel_single(g, -1);
    g->multi = g->rdrag = 0;
    g->marking = g->sdrag = 0;
    g->zoning = g->zdrag = 0;
    g->lasso = g->ldrag = 0;
    g->editing = 0;
    g->nchip = g->nwseg = 0;
    g->rd_key = 0;

    int same_seg = p->processed == h.processed && memcmp(&p->roi, &h.roi, sizeof h.roi) == 0 &&
                   g->o->dir == h.dir && g->o->layout == h.layout && g->o->kind == h.kind;
    g->o->dir = h.dir;
    g->o->layout = h.layout;
    g->o->kind = h.kind;
    if (!same_seg) {   /* otra zona u otras opciones: se reconoce como estaba */
        page_free(p);
        p->processed = 0;
        p->roi = h.roi;
        if (!h.processed) {
            gray_free(&p->gray);
            return load_page(g, sn->page);
        }
        if (load_page(g, sn->page) != 0 || !p->processed)
            return -1;
    } else if (sn->page != g->cur) {
        load_page(g, sn->page);
    }
    if (!h.processed)
        return 0;

    Line *lines = dup_bytes(q, sizeof(Line) * (size_t)h.nlines);
    q += sizeof(Line) * (size_t)h.nlines;
    Glyph *gs = dup_bytes(q, sizeof(Glyph) * (size_t)h.ng);
    q += sizeof(Glyph) * (size_t)h.ng;
    Annot *an = dup_bytes(q, sizeof(Annot) * (size_t)h.nan);
    q += sizeof(Annot) * (size_t)h.nan;
    Underline *ul = dup_bytes(q, sizeof(Underline) * (size_t)h.nul);
    q += sizeof(Underline) * (size_t)h.nul;
    if (!lines || !gs || !an || !ul) {
        free(lines);
        free(gs);
        free(an);
        free(ul);
        return -1;
    }
    free(p->lines);
    p->lines = lines;
    p->nlines = h.nlines;
    free(p->g);
    p->g = gs;
    p->ng = p->capg = h.ng;
    free(p->an);
    p->an = an;
    p->nan = h.nan;
    free(p->ul);
    p->ul = ul;
    p->nul = p->capul = h.nul;
    p->zone = h.zone;
    p->skew = h.skew;
    p->skew_cx = h.skew_cx;
    p->skew_cy = h.skew_cy;
    p->line_h = h.line_h;
    p->insc = h.insc;
    p->inverted = h.inverted;
    if (h.ncomp && h.ncomp == p->ncomp && p->comp_glyph)
        memcpy(p->comp_glyph, q, sizeof(int) * (size_t)h.ncomp);
    else
        page_map_components(p);   /* (la tinta ha salido distinta: se reparte por cajas) */
    return 0;
}

static void undo_redo(Gui *g, int redo)
{
    Snap *from = redo ? g->redo : g->undo, *to = redo ? g->undo : g->redo;
    int *nfrom = redo ? &g->nredo : &g->nundo, *nto = redo ? &g->nundo : &g->nredo;
    g->hist_skip = 1;   /* esto no es un paso nuevo */
    if (*nfrom == 0) {
        snprintf(g->status, sizeof g->status, "%s", redo ? T("No hay nada que rehacer.") : T("No hay nada que deshacer."));
        return;
    }
    Snap sn = from[--*nfrom], now;
    if (snap_take(g, sn.page, &now) == 0)
        hist_push(to, nto, &now);
    int ok = snap_apply(g, &sn) == 0;
    snap_free(&sn);
    snprintf(g->status, sizeof g->status, "%s%s", redo ? T("Rehecho") : T("Deshecho"),
             !ok ? T(", pero la página no se ha podido reconstruir del todo.") :
             *nfrom ? "." : redo ? T(". No queda nada que rehacer.") : T(". No queda nada que deshacer."));
}

/* Rectángulo marcado en pantalla -> zona en la imagen original (deshace el
 * enderezado, que es un giro alrededor de (skew_cx, skew_cy)). */
static void set_zone_from_screen(Gui *g)
{
    Page *p = cur_page(g);
    if (!p)
        return;
    float sx[4] = {(float)g->zx0, (float)g->zx1, (float)g->zx0, (float)g->zx1};
    float sy[4] = {(float)g->zy0, (float)g->zy0, (float)g->zy1, (float)g->zy1};
    double a = p->skew * M_PI / 180.0, c = cos(a), s = sin(a);
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < 4; i++) {
        double x = (sx[i] - g->offx) / g->scale, y = (sy[i] - g->offy) / g->scale;
        if (p->skew != 0) {
            double dx = x - p->skew_cx, dy = y - p->skew_cy;
            x = dx * c - dy * s + p->skew_cx;
            y = dx * s + dy * c + p->skew_cy;
        }
        if (x < x0) x0 = (float)x;
        if (x > x1) x1 = (float)x;
        if (y < y0) y0 = (float)y;
        if (y > y1) y1 = (float)y;
    }
    p->roi = (Rect){(int)x0, (int)y0, (int)x1, (int)y1};
    if (p->roi.x0 < 0) p->roi.x0 = 0;
    if (p->roi.y0 < 0) p->roi.y0 = 0;
}

/* Rectángulo de zona ya marcado en pantalla: se aplica y se reconoce de nuevo. */
static void finish_zone(Gui *g)
{
    if (g->zx1 - g->zx0 > U(20) && g->zy1 - g->zy0 > U(20)) {
        set_zone_from_screen(g);
        reprocess(g);
    } else {
        snprintf(g->status, sizeof g->status, T("Zona demasiado pequeña: vuelve a pulsar «Zona»."));
    }
}

static int next_glyph(Page *p, int from, int dir)
{
    if (!p || p->ng == 0)
        return -1;
    int i = from;
    for (int k = 0; k < p->ng; k++) {
        i = (i + dir + p->ng) % p->ng;
        if (from < 0 && k == 0)
            i = dir > 0 ? 0 : p->ng - 1;
        if (p->g[i].alive)
            return i;
    }
    return -1;
}

static int hit_test(Gui *g, int mx, int my)
{
    Page *p = cur_page(g);
    if (!p)
        return -1;
    float px = (mx - g->offx) / g->scale, py = (my - g->offy) / g->scale;
    float tol = U(g->mobile ? 10 : 2) / g->scale;   /* el dedo es menos preciso que el ratón */
    int best = -1;
    float bd = 0;
    for (int i = 0; i < p->ng; i++) {
        Glyph *gl = &p->g[i];
        if (!gl->alive)
            continue;
        if (px >= gl->r.x0 - tol && px <= gl->r.x1 + tol && py >= gl->r.y0 - tol && py <= gl->r.y1 + tol) {
            float cx = (gl->r.x0 + gl->r.x1) / 2.0f, cy = (gl->r.y0 + gl->r.y1) / 2.0f;
            float area = (float)(gl->r.x1 - gl->r.x0 + 1) * (gl->r.y1 - gl->r.y0 + 1);
            float d = (px - cx) * (px - cx) + (py - cy) * (py - cy) + area * 0.05f;
            if (best < 0 || d < bd) {
                best = i;
                bd = d;
            }
        }
    }
    return best;
}

/* Posición de un signo en el orden de lectura de la página. */
static long reading_rank(Gui *g, int gi)
{
    Page *p = cur_page(g);
    int *ord = malloc(sizeof(int) * (size_t)(p->ng ? p->ng : 1));
    int L = p->g[gi].line, m = line_glyph_order(p, L, g->o, ord), k = 0;
    while (k < m && ord[k] != gi)
        k++;
    free(ord);
    return (long)L * 100000 + k;
}

static void sel_sort(Gui *g)
{
    long rk[MAXSEL];
    for (int i = 0; i < g->nmsel; i++)
        rk[i] = reading_rank(g, g->msel[i]);
    for (int i = 1; i < g->nmsel; i++)
        for (int j = i; j > 0 && rk[j] < rk[j - 1]; j--) {
            long t = rk[j]; rk[j] = rk[j - 1]; rk[j - 1] = t;
            int u = g->msel[j]; g->msel[j] = g->msel[j - 1]; g->msel[j - 1] = u;
        }
}

static int sel_has(Gui *g, int gi)
{
    for (int i = 0; i < g->nmsel; i++)
        if (g->msel[i] == gi)
            return 1;
    return 0;
}

static void sel_single(Gui *g, int gi)
{
    Page *p = cur_page(g);
    if (p && gi >= 0 && gi < p->ng && p->g[gi].ncand == 0 && p->g[gi].manual && p->g[gi].code[0]) {
        /* signos de un texto abierto como página: los candidatos se calculan al elegirlos */
        char keep[CODE_LEN];
        memcpy(keep, p->g[gi].code, CODE_LEN);
        classify_glyph(p, gi, g->ts);
        memcpy(p->g[gi].code, keep, CODE_LEN);
        p->g[gi].manual = 1;
        p->g[gi].score = 0;
    }
    g->sel = gi;
    g->nmsel = gi >= 0;
    g->msel[0] = gi;
}

static void sel_add(Gui *g, int gi)
{
    if (gi < 0 || sel_has(g, gi) || g->nmsel >= MAXSEL)
        return;
    if (g->nmsel == 0 && g->sel >= 0 && g->sel != gi)
        g->msel[g->nmsel++] = g->sel;
    g->msel[g->nmsel++] = gi;
    g->sel = gi;
    sel_sort(g);
}

static void sel_toggle(Gui *g, int gi)
{
    if (gi < 0)
        return;
    if (!sel_has(g, gi)) {
        sel_add(g, gi);
        return;
    }
    int k = 0;
    for (int i = 0; i < g->nmsel; i++)
        if (g->msel[i] != gi)
            g->msel[k++] = g->msel[i];
    g->nmsel = k;
    if (g->sel == gi)
        g->sel = k ? g->msel[k - 1] : -1;
}

/* Signos seleccionados, en orden de lectura (al menos el signo activo). */
static int selection(Gui *g, int *out, int max)
{
    if (g->sel < 0)
        return 0;
    if (g->nmsel == 0) {
        out[0] = g->sel;
        return 1;
    }
    int n = 0;
    for (int i = 0; i < g->nmsel && n < max; i++)
        out[n++] = g->msel[i];
    return n;
}

static int in_selection(Gui *g, int gi)
{
    return gi == g->sel || sel_has(g, gi);
}

/* El signo siguiente al último seleccionado, en su renglón. */
static int next_in_line(Gui *g)
{
    Page *p = cur_page(g);
    int s[MAXSEL], n = selection(g, s, MAXSEL);
    if (!p || n == 0)
        return -1;
    int last = s[n - 1];
    int *ord = malloc(sizeof(int) * (size_t)p->ng);
    int m = line_glyph_order(p, p->g[last].line, g->o, ord), k = 0, r = -1;
    while (k < m && ord[k] != last)
        k++;
    if (k + 1 < m)
        r = ord[k + 1];
    free(ord);
    return r;
}

/* Lectura del renglón del signo seleccionado (se recalcula sólo si cambian los signos). */
static void update_reading(Gui *g)
{
    Page *p = cur_page(g);
    g->rd_text[0] = g->rd_word[0] = 0;
    if (!p || g->sel < 0 || !dict_loaded())
        return;
    int ids[1024], gl[1024];
    int n = line_sign_ids(p, p->g[g->sel].line, g->o, ids, gl, 1024);
    unsigned key = 2166136261u ^ (unsigned)g->sel;
    for (int i = 0; i < n; i++)
        key = (key ^ (unsigned)ids[i]) * 16777619u;
    if (key == g->rd_key && g->rd_text[0])
        return;
    g->rd_key = key;
    DictWord w[256];
    int nw = dict_read(ids, n, w, 256);
    size_t len = 0;
    char u[256];
    for (int k = 0; k < nw; k++) {
        const DictEntry *e = dict_entry(w[k].entry);
        translit_unicode(e->tr, u, sizeof u);
        int here = 0;
        for (int j = w[k].start; j < w[k].start + w[k].len; j++)
            here |= gl[j] == g->sel;
        if (here)
            snprintf(g->rd_word, sizeof g->rd_word, "%.200s%s%.150s%s", u, e->trad[0] ? " «" : "", e->trad,
                     e->trad[0] ? "»" : "");
        if (len < sizeof g->rd_text - 1)
            len += (size_t)snprintf(g->rd_text + len, sizeof g->rd_text - len, "%s%s%s%s", k ? " · " : "",
                                    here ? "[" : "", u, here ? "]" : "");
    }
    float r = 0;
    int c = corpus_best_line(ids, n, &r);
    if (c >= 0 && r >= 0.5f && len < sizeof g->rd_text - 1) {
        const CorpusLine *cl = corpus_line(c);
        snprintf(g->rd_text + len, sizeof g->rd_text - len, T("%sparecido a %s, %d (%.0f %%)%s%.200s"),
                 len ? " · " : "", corpus_text_name(cl->text), cl->line, 100 * r, cl->trad[0] ? ": " : "", cl->trad);
    }
}

static void run_query(Gui *g)
{
    g->hits_inside = 0;
    g->nhits = g->ntotal = 0;
    g->ov_scroll = 0;
    if (g->query[0])
        g->nhits = dict_search(g->query, g->hits, MAXHITS, &g->ntotal);
}

static void open_search(Gui *g, int from_sel)
{
    g->overlay = 1;
    g->q_from_sel = 0;
    if (from_sel) {
        int s[64], n = selection(g, s, 64);
        Page *p = cur_page(g);
        g->query[0] = 0;
        for (int i = 0; i < n; i++) {
            const char *c = p->g[s[i]].code[0] ? p->g[s[i]].code : "?";
            if (strlen(g->query) + strlen(c) + 2 < sizeof g->query) {
                if (i)
                    strcat(g->query, " ");
                strcat(g->query, c);
            }
        }
        g->q_from_sel = n;
        g->sedit = 0;
    } else {
        g->sedit = 1;
        SDL_StartTextInput();
    }
    run_query(g);
}

static void close_search(Gui *g)
{
    if (g->dict_on_top) {   /* vuelve a la lista de textos o al lector */
        g->dict_on_top = 0;
        g->sedit = 0;
        SDL_StopTextInput();
        g->ov_scroll = g->corpus_ui == 2 ? g->rd_scroll : g->cl_scroll;
        return;
    }
    g->overlay = 0;
    g->sedit = 0;
    SDL_StopTextInput();
    if (g->o->capture)   /* foto de la pantalla: al cerrar el diccionario vuelve el botón flotante */
        capture_finish(g);
}


/* ---------- «Rodear»: seleccionar signos dibujando un lazo ---------- */

static void lasso_add(Gui *g, float x, float y)
{
    if (g->nlp > 0) {
        float dx = x - g->lp[g->nlp - 1].x, dy = y - g->lp[g->nlp - 1].y;
        if (dx * dx + dy * dy < (float)(U(3) * U(3)))
            return;
    }
    if (g->nlp == g->caplp) {
        if (g->caplp >= 8192)
            return;
        g->caplp = g->caplp ? 2 * g->caplp : 256;
        g->lp = realloc(g->lp, sizeof(SDL_FPoint) * (size_t)g->caplp);
    }
    g->lp[g->nlp++] = (SDL_FPoint){x, y};
}

/* ¿Está (x, y) dentro del polígono (cerrado entre el último punto y el primero)? */
static int poly_inside(const SDL_FPoint *lp, int n, float x, float y)
{
    int in = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        SDL_FPoint a = lp[i], b = lp[j];
        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x)
            in = !in;
    }
    return in;
}

/* Los signos de la página dentro del lazo (en coordenadas de la imagen): el
 * centro de la caja, o la mayor parte de ella. */
static void lasso_select(Gui *g, Page *p, const SDL_FPoint *ip, int n)
{
    g->nmsel = 0;
    g->sel = -1;
    for (int i = 0; i < p->ng; i++) {
        const Glyph *q = &p->g[i];
        if (!q->alive)
            continue;
        float x0 = (float)q->r.x0, x1 = (float)q->r.x1 + 1, y0 = (float)q->r.y0, y1 = (float)q->r.y1 + 1;
        int in = 0;
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++)
                in += poly_inside(ip, n, x0 + (x1 - x0) * (0.2f + 0.3f * a), y0 + (y1 - y0) * (0.2f + 0.3f * b));
        if (poly_inside(ip, n, (x0 + x1) / 2, (y0 + y1) / 2) || in >= 5)
            sel_add(g, i);
    }
}

/* Termina el lazo: se seleccionan los signos que quedan dentro (el centro, o la
 * mayor parte de la caja) y se buscan en el diccionario, en orden de lectura. */
static void start_edit(Gui *g);

static void reprocess(Gui *g);
static void set_zone_from_screen(Gui *g);

/* Reconoce, como con «Zona», el rectángulo de pantalla (bx0,by0)-(bx1,by1) más un
 * margen, y pasa los puntos pt (en coordenadas de la imagen de antes) a las de la
 * imagen reconocida (que puede haberse enderezado). Devuelve 0 si la página ha
 * quedado reconocida. */
static int recognize_around(Gui *g, float bx0, float by0, float bx1, float by1, int margin, SDL_FPoint *pt, int n)
{
    Page *p = cur_page(g);
    if (!p)
        return -1;
    float skew0 = p->processed ? p->skew : 0, cx0 = p->skew_cx, cy0 = p->skew_cy;
    g->zx0 = (int)bx0 - margin; g->zy0 = (int)by0 - margin;
    g->zx1 = (int)bx1 + margin; g->zy1 = (int)by1 + margin;
    set_zone_from_screen(g);
    reprocess(g);
    p = cur_page(g);
    if (!p || !p->processed)
        return -1;
    double a0 = skew0 * M_PI / 180.0, a1 = -p->skew * M_PI / 180.0;
    for (int i = 0; i < n; i++) {   /* imagen de antes (enderezada con skew0, o no) -> la de ahora */
        double x = pt[i].x, y = pt[i].y;
        if (skew0 != 0) {
            double dx = x - cx0, dy = y - cy0;
            x = dx * cos(a0) - dy * sin(a0) + cx0;
            y = dx * sin(a0) + dy * cos(a0) + cy0;
        }
        if (p->skew != 0) {
            double dx = x - p->skew_cx, dy = y - p->skew_cy;
            x = dx * cos(a1) - dy * sin(a1) + p->skew_cx;
            y = dx * sin(a1) + dy * cos(a1) + p->skew_cy;
        }
        pt[i] = (SDL_FPoint){(float)x, (float)y};
    }
    return 0;
}

/* ¿Cae el punto (de la imagen) fuera de lo reconocido? (página sin reconocer, o fuera de la zona) */
static int outside_recognized(const Page *p, float x, float y)
{
    if (!p->processed)
        return 1;
    const Rect *z = &p->zone;
    if (z->x1 <= z->x0 || z->y1 <= z->y0)
        return 0;   /* (zona desconocida: la página entera) */
    return x < z->x0 || x > z->x1 || y < z->y0 || y > z->y1;
}

/* «Marcar signo»: el rectángulo (en pantalla) pasa a ser un solo signo y se pide su código. */
static void mark_sign(Gui *g, int sx0, int sy0, int sx1, int sy1)
{
    Page *p = cur_page(g);
    g->marking = 0;
    if (!p)
        return;
    float ax = fminf(sx0, sx1), ay = fminf(sy0, sy1), bx = fmaxf(sx0, sx1), by = fmaxf(sy0, sy1);
    if (bx - ax < 3 || by - ay < 3) {
        snprintf(g->status, sizeof g->status, T("Rectángulo demasiado pequeño: arrástralo alrededor del signo."));
        return;
    }
    /* las cuatro esquinas, en la imagen */
    SDL_FPoint c[4] = {{(ax - g->offx) / g->scale, (ay - g->offy) / g->scale},
                       {(bx - g->offx) / g->scale, (ay - g->offy) / g->scale},
                       {(ax - g->offx) / g->scale, (by - g->offy) / g->scale},
                       {(bx - g->offx) / g->scale, (by - g->offy) / g->scale}};
    g->nmsel = 0;
    g->sel = -1;
    int gi = p->processed ? page_mark_glyph(p, (Rect){(int)floorf(c[0].x), (int)floorf(c[0].y),
                                                     (int)ceilf(c[3].x), (int)ceilf(c[3].y)}) : -1;
    if (gi < 0 && outside_recognized(p, (c[0].x + c[3].x) / 2, (c[0].y + c[3].y) / 2)) {
        /* sin reconocer (o fuera de la zona): se reconoce alrededor del signo, como
         * con «Zona» (el signo y un buen margen, para que haya renglón), y se marca */
        float m = fmaxf(bx - ax, by - ay) * 1.5f + U(20);
        if (recognize_around(g, ax, ay, bx, by, (int)m, c, 4) == 0) {
            p = cur_page(g);
            float x0 = c[0].x, y0 = c[0].y, x1 = c[0].x, y1 = c[0].y;
            for (int i = 1; i < 4; i++) {
                x0 = fminf(x0, c[i].x); y0 = fminf(y0, c[i].y);
                x1 = fmaxf(x1, c[i].x); y1 = fmaxf(y1, c[i].y);
            }
            gi = page_mark_glyph(p, (Rect){(int)floorf(x0), (int)floorf(y0), (int)ceilf(x1), (int)ceilf(y1)});
        }
    }
    if (gi < 0) {
        snprintf(g->status, sizeof g->status, T("No hay tinta dentro del rectángulo."));
        return;
    }
    classify_glyph(p, gi, g->ts);   /* candidatos para elegir; el código lo escribes tú */
    sel_single(g, gi);
    start_edit(g);
    snprintf(g->status, sizeof g->status, T("Signo marcado (candidato: %s). Escribe su código o elige en la "
             "«Lista de Gardiner», y Aceptar."), p->g[gi].code[0] ? p->g[gi].code : "?");
}

static void finish_lasso(Gui *g)
{
    g->ldrag = 0;
    Page *p = cur_page(g);
    if (!p || g->nlp < 3) {
        g->nlp = 0;
        if (p)
            snprintf(g->status, sizeof g->status, T("Trazo demasiado corto: rodea los signos con un círculo."));
        return;
    }
    int keep_multi = g->multi, n = g->nlp;
    /* el lazo en coordenadas de la imagen (la de la pantalla cambia si se reconoce) */
    SDL_FPoint *ip = malloc(sizeof(SDL_FPoint) * (size_t)n);
    if (!ip) {
        g->nlp = 0;
        return;
    }
    float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
    for (int i = 0; i < n; i++) {
        ip[i] = (SDL_FPoint){(g->lp[i].x - g->offx) / g->scale, (g->lp[i].y - g->offy) / g->scale};
        bx0 = fminf(bx0, g->lp[i].x); bx1 = fmaxf(bx1, g->lp[i].x);
        by0 = fminf(by0, g->lp[i].y); by1 = fmaxf(by1, g->lp[i].y);
    }
    g->nlp = 0;
    if (p->processed)
        lasso_select(g, p, ip, n);
    else
        g->nmsel = 0;
    float mx = 0, my = 0;
    for (int i = 0; i < n; i++) {
        mx += ip[i].x / n;
        my += ip[i].y / n;
    }
    if (g->nmsel == 0 && bx1 - bx0 > U(20) && by1 - by0 > U(20) && outside_recognized(p, mx, my)) {
        /* nada reconocido dentro (la página está sin reconocer, o el lazo cae fuera
         * de la zona): se reconoce lo rodeado, como con «Zona», y se busca */
        if (recognize_around(g, bx0, by0, bx1, by1, U(6), ip, n) == 0) {
            p = cur_page(g);
            lasso_select(g, p, ip, n);
        }
    }
    free(ip);
    g->multi = keep_multi;
    if (!p || g->nmsel == 0) {
        snprintf(g->status, sizeof g->status, T("No hay ningún signo dentro del trazo: rodéalos del todo."));
        return;
    }
    g->sel = g->msel[0];
    if (dict_loaded()) {
        open_search(g, 1);
        snprintf(g->status, sizeof g->status, T("%d signos rodeados: buscándolos en el diccionario."), g->nmsel);
        if (g->nhits == 0 && g->nmsel > 1) {
            /* ninguna palabra tiene justo esos signos: las palabras que hay dentro */
            int ids[MAXSEL], n = 0;
            for (int i = 0; i < g->nmsel; i++)
                ids[n++] = p->g[g->msel[i]].code[0] ? sign_id_find(p->g[g->msel[i]].code) : -1;
            DictWord w[MAXSEL];
            int nw = dict_read(ids, n, w, MAXSEL);
            for (int k = 0; k < nw && g->nhits < MAXHITS; k++)
                g->hits[g->nhits++] = (DictHit){0, w[k].entry, 0, w[k].start};
            g->ntotal = g->nhits;
            g->hits_inside = g->nhits > 0;
        }
        if (g->nhits == 0 && g->nmsel > 2) {
            /* ni eso: el tramo seguido más largo que sí aparece en el diccionario o en el corpus */
            int s[MAXSEL], n = selection(g, s, MAXSEL);
            for (int len = n - 1; len >= 2; len--)
                for (int st = 0; st + len <= n; st++) {
                    char q[512] = "";
                    for (int k = st; k < st + len; k++) {
                        const char *c = p->g[s[k]].code[0] ? p->g[s[k]].code : "?";
                        if (strlen(q) + strlen(c) + 2 < sizeof q) {
                            if (k > st)
                                strcat(q, " ");
                            strcat(q, c);
                        }
                    }
                    int tot = 0;
                    DictHit tmp[4];
                    if (dict_search(q, tmp, 4, &tot) > 0) {
                        g->nmsel = 0;
                        g->sel = -1;
                        for (int k = st; k < st + len; k++)
                            sel_add(g, s[k]);
                        g->sel = g->msel[0];
                        open_search(g, 1);
                        snprintf(g->status, sizeof g->status, T("Nada con los %d signos rodeados: se busca el "
                                 "tramo %s (%d signos)."), n, q, len);
                        return;
                    }
                }
        }
    } else {
        snprintf(g->status, sizeof g->status, T("%d signos rodeados."), g->nmsel);
    }
}

/* ---------- textos: corpus de OpenGlyph y archivos MdC ---------- */

static void reader_free(Gui *g)
{
    for (int i = 0; i < g->nrl; i++) {
        if (g->rl[i].own) {
            free(g->rl[i].own);
            free(g->rl[i].s);
        }
    }
    free(g->rl);
    g->rl = NULL;
    g->nrl = g->nrq = g->runk = 0;
}

static void corpus_list_open(Gui *g)
{
    if (g->picker)
        return;
    g->overlay = 1;
    g->corpus_ui = 1;
    g->dict_on_top = 0;
    g->ov_scroll = g->cl_scroll;
    g->sedit = 0;
}

static void corpus_close(Gui *g)
{
    g->corpus_ui = 0;
    g->dict_on_top = 0;
    g->overlay = 0;
    g->cedit = 0;
    SDL_StopTextInput();
}

/* Abre el texto t del corpus; goto_k: renglón al que saltar (-1: el principio). */
static void reader_open_corpus(Gui *g, int t, int goto_k)
{
    reader_free(g);
    int n = corpus_text_nlines(t);
    g->rl = calloc((size_t)(n ? n : 1), sizeof(RLine));
    for (int k = 0; k < n; k++) {
        const CorpusLine *c = corpus_line(corpus_text_line(t, k));
        if (!c)
            continue;
        RLine *l = &g->rl[g->nrl++];
        l->s = c->s;
        l->n = c->n;
        l->mdc = c->mdc;
        l->tr = c->tr;
        l->trad = c->trad;
    }
    g->rtext = t;
    snprintf(g->rtitle, sizeof g->rtitle, "%s", corpus_text_name(t));
    g->corpus_ui = 2;
    g->overlay = 1;
    g->dict_on_top = 0;
    g->cedit = 0;
    SDL_StopTextInput();
    g->ov_scroll = g->rd_scroll = 0;
    g->rgoto = goto_k;
}

/* Abre un texto en MdC (JSesh, OpenGlyph, a mano...). */
static int reader_open_file(Gui *g, const char *path)
{
    char **lines;
    int n = mdc_file_lines(path, &lines);
    if (n < 0) {
        snprintf(g->status, sizeof g->status, T("No se puede leer %s"), path);
        return -1;
    }
    reader_free(g);
    g->rl = calloc((size_t)(n ? n : 1), sizeof(RLine));
    int ns = 0;
    for (int i = 0; i < n; i++) {
        int tmp[2048], unk = 0, m = mdc_to_ids(lines[i], tmp, 2048, &unk);
        if (m == 0 && strncmp(lines[i], "++", 2) != 0) {   /* nada que mostrar */
            free(lines[i]);
            continue;
        }
        RLine *l = &g->rl[g->nrl++];
        l->own = lines[i];
        l->mdc = lines[i];
        l->tr = l->trad = "";
        l->s = malloc(sizeof(int) * (size_t)(m ? m : 1));
        memcpy(l->s, tmp, sizeof(int) * (size_t)m);
        l->n = m;
        g->runk += unk;
        ns += m;
    }
    free(lines);
    const char *base = strrchr(path, '/');
#ifdef _WIN32
    const char *b2 = strrchr(path, '\\');
    if (b2 && (!base || b2 > base))
        base = b2;
#endif
    snprintf(g->rtitle, sizeof g->rtitle, "%s", base ? base + 1 : path);
    g->rtext = -1;
    g->corpus_ui = 2;
    g->overlay = 1;
    g->dict_on_top = 0;
    g->picker = 0;
    g->ov_scroll = g->rd_scroll = 0;
    g->rgoto = -1;
    snprintf(g->status, sizeof g->status, T("%s: %d renglones, %d signos%s."), g->rtitle, g->nrl, ns,
             g->runk ? T(" (algunos códigos no se han reconocido: salen como ?)") : "");
    return 0;
}

static int rq_has(Gui *g, int line, int pos)
{
    for (int i = 0; i < g->nrq; i++)
        if (g->rq_line[i] == line && g->rq_pos[i] == pos)
            return 1;
    return 0;
}

/* Añade o quita un signo del lector a la búsqueda (en orden de lectura). */
static void rq_toggle(Gui *g, int line, int pos)
{
    for (int i = 0; i < g->nrq; i++)
        if (g->rq_line[i] == line && g->rq_pos[i] == pos) {
            for (int j = i + 1; j < g->nrq; j++) {
                g->rq_line[j - 1] = g->rq_line[j];
                g->rq_pos[j - 1] = g->rq_pos[j];
            }
            g->nrq--;
            return;
        }
    if (g->nrq >= MAXSEL)
        return;
    int k = g->nrq++;
    while (k > 0 && (g->rq_line[k - 1] > line || (g->rq_line[k - 1] == line && g->rq_pos[k - 1] > pos))) {
        g->rq_line[k] = g->rq_line[k - 1];
        g->rq_pos[k] = g->rq_pos[k - 1];
        k--;
    }
    g->rq_line[k] = line;
    g->rq_pos[k] = pos;
}

static void run_query(Gui *g);

/* Busca en el diccionario los signos elegidos en el lector. */
static void rq_search(Gui *g)
{
    if (g->nrq == 0)
        return;
    g->query[0] = 0;
    for (int i = 0; i < g->nrq; i++) {
        int id = g->rl[g->rq_line[i]].s[g->rq_pos[i]];
        const char *c = id >= 0 ? sign_code(id) : "?";
        if (strlen(g->query) + strlen(c) + 2 < sizeof g->query) {
            if (i)
                strcat(g->query, " ");
            strcat(g->query, c);
        }
    }
    g->rd_scroll = g->ov_scroll;
    g->ov_scroll = 0;
    g->dict_on_top = 1;
    g->q_from_sel = 0;
    g->sedit = 0;
    run_query(g);
}

/* Desplaza la vista para que el signo seleccionado quede a la vista. */
static void ensure_visible(Gui *g)
{
    Page *p = cur_page(g);
    if (!p || g->sel < 0)
        return;
    int ww, wh;
    measure(g, &ww, &wh);
    Glyph *gl = &p->g[g->sel];
    float x0 = g->offx + gl->r.x0 * g->scale, x1 = g->offx + gl->r.x1 * g->scale;
    float y0 = g->offy + gl->r.y0 * g->scale, y1 = g->offy + gl->r.y1 * g->scale;
    int top = g->top_h, bot = wh - g->panel_h;
    if (x0 < 0 || x1 > ww || y0 < top || y1 > bot) {
        g->offx += ww / 2.0f - (x0 + x1) / 2;
        g->offy += (top + bot) / 2.0f - (y0 + y1) / 2;
    }
}

/* ---------- acciones ---------- */

static void select_glyph(Gui *g, int i)
{
    sel_single(g, i);
    ensure_visible(g);
}

/* Aplica a la selección los signos de una palabra del diccionario. */
static void assign(Gui *g, int gi, const char *code);
static void apply_hit(Gui *g, int i)
{
    if (i < 0 || i >= g->nhits || g->hits[i].kind != 0)
        return;
    const DictEntry *e = dict_entry(g->hits[i].idx);
    int s[MAXSEL], n = selection(g, s, MAXSEL);
    if (n != e->n || n != g->q_from_sel) {
        snprintf(g->status, sizeof g->status, T("Para aplicar una palabra, selecciona tantos signos como tiene (%d)."), e->n);
        return;
    }
    int learn = g->learn;
    for (int k = 0; k < n; k++)
        assign(g, s[k], sign_code(e->s[k]));
    g->learn = learn;
    char u[256];
    translit_unicode(e->tr, u, sizeof u);
    snprintf(g->status, sizeof g->status, T("Aplicada la palabra %.200s (%d signos)."), u, n);
    /* y se escribe en la página, bajo los jeroglíficos: transliteración y traducción */
    Page *p = cur_page(g);
    Rect r = p->g[s[0]].r;
    for (int k = 1; k < n; k++) {
        Rect q = p->g[s[k]].r;
        if (q.x0 < r.x0) r.x0 = q.x0;
        if (q.y0 < r.y0) r.y0 = q.y0;
        if (q.x1 > r.x1) r.x1 = q.x1;
        if (q.y1 > r.y1) r.y1 = q.y1;
    }
    int k = 0;   /* la nueva sustituye a las que tapaba */
    for (int i = 0; i < p->nan; i++) {
        Rect a = p->an[i].r;
        int ix = (r.x1 < a.x1 ? r.x1 : a.x1) - (r.x0 > a.x0 ? r.x0 : a.x0);
        int iy = (r.y1 < a.y1 ? r.y1 : a.y1) - (r.y0 > a.y0 ? r.y0 : a.y0);
        long inter = ix > 0 && iy > 0 ? (long)ix * iy : 0;
        long sa = (long)(a.x1 - a.x0 + 1) * (a.y1 - a.y0 + 1), sr = (long)(r.x1 - r.x0 + 1) * (r.y1 - r.y0 + 1);
        if (inter * 10 <= 3 * (sa < sr ? sa : sr))
            p->an[k++] = p->an[i];
    }
    p->nan = k;
    Annot *na = realloc(p->an, sizeof(Annot) * (size_t)(p->nan + 1));
    if (na) {
        p->an = na;
        Annot *an = &p->an[p->nan++];
        an->r = r;
        an->line = p->g[s[0]].line;
        snprintf(an->mdc, sizeof an->mdc, "%.159s", e->tr);
        snprintf(an->tr, sizeof an->tr, "%.159s", u);
        snprintf(an->trad, sizeof an->trad, "%s", e->trad);
    }
    close_search(g);
    g->nmsel = 0;
    g->sel = -1;   /* assign() ha avanzado al signo siguiente: que no entre en la selección */
    for (int k = 0; k < n; k++)
        sel_add(g, s[k]);
}

static void assign(Gui *g, int gi, const char *code)
{
    Page *p = cur_page(g);
    Glyph *gl = &p->g[gi];
    snprintf(gl->code, CODE_LEN, "%s", code);
    gl->manual = 1;
    int learned = 0;
    if (g->learn) {
        uint8_t *m;
        int w, h;
        if (glyph_mask(p, gi, &m, &w, &h) == 0) {
            learned = ts_learn(g->ts, g->o->tmpl_dir, code, m, w, h, glyph_relh(p, gi)) == 0;
            free(m);
        }
    }
    snprintf(g->status, sizeof g->status, T("Signo %d = %s%s"), gi, code,
             learned ? T(" (plantilla guardada; «Reclasificar» la aplica al resto)") : "");
    select_glyph(g, next_glyph(p, gi, 1));
}

static void reclassify(Gui *g)
{
    Page *p = cur_page(g);
    if (!p)
        return;
    int changed = 0;
    for (int i = 0; i < p->ng; i++) {
        if (!p->g[i].alive || p->g[i].manual)
            continue;
        char old[CODE_LEN];
        memcpy(old, p->g[i].code, CODE_LEN);
        classify_glyph(p, i, g->ts);
        changed += strcmp(old, p->g[i].code) != 0;
    }
    snprintf(g->status, sizeof g->status, T("Reclasificado: %d signos han cambiado."), changed);
}

static void save_mdc(Gui *g)
{
    if (!has_doc(g))
        return;
    const char *path = platform_mdc_path(g->o);
    render(g, T("Generando el MdC..."));
    Str out = {0};
    int np = 0;   /* sólo lo reconocido (con «Zona»); el resto de páginas no se toca */
    int last = -1;
    for (int i = 0; i < g->doc->np; i++)
        if (g->doc->pages[i].processed) {
            np++;
            last = i;
        }
    for (int i = 0; i < g->doc->np; i++) {
        Page *pg = &g->doc->pages[i];
        if (!pg->processed)
            continue;
        if (np > 1 || g->doc->np > 1) {
            char hdr[64];
            snprintf(hdr, sizeof hdr, "++página %d+s-!\n", pg->pageno);
            str_puts(&out, hdr);
        }
        page_to_mdc(pg, g->o, &out, i == last);
    }
    if (!np) {
        snprintf(g->status, sizeof g->status, T("No hay nada reconocido: marca antes una zona con «Zona»."));
        return;
    }
    FILE *f = fopen(path, "w");
    if (!f) {
        snprintf(g->status, sizeof g->status, T("No se puede escribir %s"), path);
    } else {
        fputs(out.s ? out.s : "", f);
        fclose(f);
        int nt = 0;
        for (int i = 0; i < g->doc->np; i++)
            nt += g->doc->pages[i].nan;
        snprintf(g->status, sizeof g->status, T("MdC guardado en %s (%zu bytes%s)."), path, out.n,
                 nt ? T(", con transliteraciones (+t) y traducciones (+l)") : "");
        platform_share(path, out.s ? out.s : "");
    }
    free(out.s);
}

/* Todo en un archivo .hieroocr: páginas, signos corregidos y traducciones. */
static void save_project(Gui *g)
{
    if (!has_doc(g))
        return;
    char path[1100];
    project_path(g->doc, platform_mdc_path(g->o), g->mobile, path, sizeof path);
    render(g, T("Guardando el proyecto..."));
    if (project_save(g->doc, g->o, path) != 0) {
        snprintf(g->status, sizeof g->status, T("No se puede guardar el proyecto en %.400s"), path);
        return;
    }
    if (!g->mobile)
        snprintf(g->doc->src, sizeof g->doc->src, "%s", path);
    snprintf(g->status, sizeof g->status, T("Proyecto guardado en %.400s"), path);
    platform_share(path, NULL);
}

/* Plantilla de lectura (HTML) junto al MdC: por renglón, la imagen, la
 * transliteración, la traducción de cada palabra y la del renglón. */
static void save_template(Gui *g, int pdf)
{
    if (!has_doc(g))
        return;
    const char *mdc = platform_mdc_path(g->o);
    char path[1100], title[300];
    const char *dot = strrchr(mdc, '.'), *sl = strrchr(mdc, '/'), *bs = strrchr(mdc, '\\');
    if (bs && (!sl || bs > sl))
        sl = bs;
    int keep = dot && (!sl || dot > sl) ? (int)(dot - mdc) : (int)strlen(mdc);
    snprintf(path, sizeof path, "%.*s-plantilla.%s", keep, mdc, pdf ? "pdf" : "html");
    /* título: el nombre del proyecto o de la primera página, sin carpeta ni extensión */
    const char *src = g->doc->src[0] ? g->doc->src : g->doc->pages[0].path;
    const char *b = src, *s1 = strrchr(src, '/'), *s2 = strrchr(src, '\\');
    if (s1 && (!s2 || s1 > s2))
        b = s1 + 1;
    else if (s2)
        b = s2 + 1;
    const char *e = strrchr(b, '.');
    if (g->doc->src[0] || g->doc->np == 1)
        snprintf(title, sizeof title, "%.*s", e ? (int)(e - b) : (int)strlen(b), b);
    else
        snprintf(title, sizeof title, T("Plantilla de lectura"));
    if (!title[0] || !strncmp(title, "pagina-", 7) || !strncmp(title, "p-", 2))
        snprintf(title, sizeof title, T("Plantilla de lectura"));
    if (g->doc->title[0])   /* un texto del corpus o un archivo MdC abierto como página */
        snprintf(title, sizeof title, "%s", g->doc->title);
    render(g, T("Generando la plantilla..."));
    int n = 0;
    int np = 0;
    for (int i = 0; i < g->doc->np; i++)
        np += g->doc->pages[i].processed;
    if (!np) {
        snprintf(g->status, sizeof g->status, T("No hay nada reconocido: marca antes una zona con «Zona»."));
        return;
    }
    if ((pdf ? plantilla_pdf : plantilla_html)(g->doc, g->o, path, title, &n) != 0) {
        snprintf(g->status, sizeof g->status, T("No se puede escribir la plantilla en %.150s"), path);
        return;
    }
    if (pdf)
        snprintf(g->status, sizeof g->status, T("Plantilla en PDF guardada en %.150s (%d renglones)."), path, n);
    else
        snprintf(g->status, sizeof g->status, T("Plantilla guardada en %.140s (%d renglones). Ábrela en el navegador "
                 "para imprimirla o guardarla en PDF."), path, n);
    platform_share(path, NULL);
}

static void text_page_progress(void *ud, int i, int n)
{
    char msg[96];
    snprintf(msg, sizeof msg, T("Preparando el texto como página: %d de %d..."), i + 1, n);
    render((Gui *)ud, msg);
}

/* El texto del lector pasa a ser el documento abierto: una o varias páginas con
 * sus signos dibujados y los códigos ya puestos. */
static void reader_to_page(Gui *g)
{
    if (!g->nrl || !g->doc)
        return;
    char **lines = malloc(sizeof(char *) * (size_t)g->nrl);
    if (!lines)
        return;
    for (int i = 0; i < g->nrl; i++)
        lines[i] = (char *)(g->rl[i].mdc ? g->rl[i].mdc : "");
    char title[300];
    snprintf(title, sizeof title, "%s", g->rtitle);
    Doc nd;
    render(g, T("Preparando el texto como página..."));
    int r = doc_from_mdc(&nd, g->o, g->ts, lines, g->nrl, title, text_page_progress, g);
    free(lines);
    if (r != 0) {
        snprintf(g->status, sizeof g->status, T("No se ha podido convertir el texto en página."));
        return;
    }
    int ng = 0;
    for (int i = 0; i < nd.np; i++)
        ng += nd.pages[i].ng;
    corpus_close(g);
    g->o->dir = DIR_LTR;
    g->o->layout = LAYOUT_ROWS;
    replace_doc(g, &nd);
    snprintf(g->status, sizeof g->status, T("%.120s como página: %d %s, %d signos con su código. Ya puedes usar "
             "Rodear, Palabras, poner traducciones, Exportar plantilla..."), title, nd.np,
             nd.np == 1 ? T("página") : T("páginas"), ng);
}

static void project_progress(void *ud, int i, int n)
{
    char msg[96];
    snprintf(msg, sizeof msg, T("Abriendo el proyecto: página %d de %d..."), i + 1, n);
    render((Gui *)ud, msg);
}

static void open_project(Gui *g, const char *path)
{
    Doc nd;
    render(g, T("Abriendo el proyecto..."));
    if (project_load(&nd, g->o, g->ts, path, project_progress, g) != 0) {
        snprintf(g->status, sizeof g->status, T("No se puede abrir el proyecto %.400s"), path);
        return;
    }
    replace_doc(g, &nd);
    int nt = 0;
    for (int i = 0; i < g->doc->np; i++)
        nt += g->doc->pages[i].nan;
    snprintf(g->status, sizeof g->status, T("Proyecto abierto: %d páginas, %d traducciones."), g->doc->np, nt);
}

/* Tras cambiar de modelo los índices de los candidatos ya no valen: se reclasifica
 * todo, conservando los códigos que el usuario haya corregido. */
static void reload_model(Gui *g)
{
    render(g, T("Cargando el modelo..."));
    ts_free(g->ts);
    app_load_templates(g->o, g->ts, 1);
    for (int pi = 0; g->doc && pi < g->doc->np; pi++) {
        Page *p = &g->doc->pages[pi];
        if (!p->processed)
            continue;
        for (int i = 0; i < p->ng; i++) {
            char keep[CODE_LEN];
            memcpy(keep, p->g[i].code, CODE_LEN);
            classify_glyph(p, i, g->ts);
            if (p->g[i].manual)
                memcpy(p->g[i].code, keep, CODE_LEN);
        }
    }
    snprintf(g->status, sizeof g->status, T("Modelo %s cargado: %d plantillas."),
             g->o->model ? g->o->model : T("(fuente)"), g->ts->n);
}

#if !defined(__ANDROID__) && !HIERO_IOS
static int is_model_file(const char *path)
{
    size_t n = strlen(path);
    return n > 5 && strcasecmp(path + n - 5, ".hmod") == 0;
}

/* Escritorio: un modelo .hmod soltado en la ventana (o elegido con «Abrir» en
 * macOS) se comprueba, se copia a la carpeta de datos del usuario y se usa
 * desde ya y en los próximos arranques. */
static void load_user_model(Gui *g, const char *path)
{
    const char *dst = app_user_model();
    TemplateSet t;
    ts_init(&t);
    int ok = ts_load_model(&t, path) > 0;
    ts_free(&t);
    if (!ok) {
        snprintf(g->status, sizeof g->status, T("%s no es un modelo de HieroOCR válido."), path);
        return;
    }
    if (!dst) {
        snprintf(g->status, sizeof g->status, T("No hay carpeta de datos del usuario donde guardar el modelo."));
        return;
    }
    render(g, T("Copiando el modelo..."));
    FILE *in = fopen(path, "rb"), *out = in ? fopen(dst, "wb") : NULL;
    char buf[65536];
    size_t n;
    ok = in && out;
    while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0)
        ok = fwrite(buf, 1, n, out) == n;
    if (in)
        fclose(in);
    if (out && fclose(out) != 0)
        ok = 0;
    if (!ok) {
        remove(dst);
        snprintf(g->status, sizeof g->status, T("No se ha podido copiar el modelo a %s."), dst);
        return;
    }
    g->o->model = dst;
    render(g, T("Cargando el modelo..."));
    ts_free(g->ts);
    app_load_templates(g->o, g->ts, 0);
    for (int pi = 0; g->doc && pi < g->doc->np; pi++) {
        Page *p = &g->doc->pages[pi];
        for (int i = 0; p->processed && i < p->ng; i++) {
            char keep[CODE_LEN];
            memcpy(keep, p->g[i].code, CODE_LEN);
            classify_glyph(p, i, g->ts);
            if (p->g[i].manual)
                memcpy(p->g[i].code, keep, CODE_LEN);
        }
    }
    snprintf(g->status, sizeof g->status, T("Modelo propio cargado (%d plantillas); se usará también al volver a abrir HieroOCR."),
             g->ts->n);
}
#endif

/* Quita el modelo propio del escritorio y vuelve al que trae la aplicación. */
static void reset_user_model(Gui *g)
{
    const char *u = app_user_model();
    if (!u || remove(u) != 0) {
        snprintf(g->status, sizeof g->status, T("No hay ningún modelo propio que quitar."));
        return;
    }
    reload_model(g);
    snprintf(g->status, sizeof g->status, T("Modelo propio quitado: se usa de nuevo %s (%d plantillas)."),
             g->o->model ? g->o->model : T("la fuente"), g->ts->n);
}

static void start_edit(Gui *g)
{
    if (g->sel < 0)
        return;
    g->editing = 1;
    g->buf[0] = 0;
    SDL_StartTextInput();
}

static void finish_edit(Gui *g, int accept)
{
    if (accept && g->buf[0]) {
        char code[CODE_LEN];
        if (code_from_folder(g->buf, code) == 0)      /* "g17" -> "G17", "aa15" -> "Aa15" */
            assign(g, g->sel, code);
        else if (valid_code(g->buf))
            assign(g, g->sel, g->buf);
        else
            snprintf(g->status, sizeof g->status, T("«%s» no es un código Gardiner válido."), g->buf);
    }
    g->editing = 0;
    SDL_StopTextInput();
}

static void zoom_at(Gui *g, float f, float mx, float my)
{
    float ns = g->scale * f;
    if (ns < 0.03f || ns > 16.0f)
        return;
    g->offx = mx - (mx - g->offx) * f;
    g->offy = my - (my - g->offy) * f;
    g->scale = ns;
}

static void do_action(Gui *g, int a)
{
    Page *p = cur_page(g);
    switch (a) {
    case A_OPEN: platform_pick_file(); break;
    case A_MODEL_RESET: reset_user_model(g); break;
    case A_UNDO: undo_redo(g, 0); break;
    case A_REDO: undo_redo(g, 1); break;
    case A_READ_PAGE: reader_to_page(g); break;
    case A_LANG:
        lang_set((lang_get() + 1) % NLANG);
        snprintf(g->status, sizeof g->status, "%s: %s", T("Idioma"), lang_name(lang_get()));
        break;
    case A_TEMPLATE:
        g->tpl_pick = !g->tpl_pick;
        snprintf(g->status, sizeof g->status, "%s", g->tpl_pick
                 ? T("Plantilla de lectura: elige PDF (A4, listo para imprimir) o HTML (para abrir en el navegador).")
                 : T("Plantilla cancelada."));
        break;
    case A_TEMPLATE_HTML:
    case A_TEMPLATE_PDF:
        g->tpl_pick = 0;
        save_template(g, a == A_TEMPLATE_PDF);
        break;
    case A_CAMERA: platform_take_photo(); break;
    case A_CORPUS:
        if (g->picker) {
            g->picker = 0;
            g->overlay = 0;
            finish_edit(g, 0);
        }
        if (g->corpus_ui && g->dict_on_top)
            close_search(g);
        else if (g->corpus_ui == 0)
            corpus_list_open(g);
        break;
    case A_CORPUS_CLOSE: corpus_close(g); break;
    case A_CFILTER:
        g->cedit = 1;
        SDL_StartTextInput();
        break;
    case A_READ_BACK:
        g->rd_scroll = 0;
        corpus_list_open(g);
        break;
    case A_RWORDS: g->rwords = !g->rwords; break;
    case A_MARK:
        g->marking = !g->marking;
        g->sdrag = 0;
        if (g->marking) {
            g->zoning = 0;
            g->multi = 0;
            g->lasso = 0;
        }
        snprintf(g->status, sizeof g->status, "%s", !g->marking ? T("Marcar signo desactivado.")
                 : T("Marcar signo: arrastra un rectángulo alrededor del signo completo; toda la tinta de "
                   "dentro será un solo signo y después escribes su código."));
        break;
    case A_FLOAT:   /* se cierra esta ventana y queda el botón flotante */
        if (g->mobile) {   /* Android: permisos y servicio en Java */
            platform_float();
            break;
        }
        g->o->floating = 1;
        g->running = 0;
        break;
    case A_LASSO:
        g->lasso = !g->lasso;
        g->ldrag = g->nlp = 0;
        if (g->lasso) {
            g->zoning = 0;
            g->multi = 0;
            g->marking = 0;
        }
        snprintf(g->status, sizeof g->status, "%s", g->lasso
                 ? T("Rodear: dibuja con el dedo, el ratón o el lápiz un círculo alrededor de los signos que "
                   "quieras buscar en el diccionario. Con dos dedos se sigue moviendo y ampliando la página.")
                 : T("Rodear desactivado: arrastrar vuelve a mover la página."));
        break;
    case A_ANNOT_DEL:
        if (p && g->sel >= 0) {
            int ai = annot_at(p, g->sel);
            if (ai >= 0) {
                p->an[ai] = p->an[--p->nan];
                snprintf(g->status, sizeof g->status, T("Traducción quitada de la página."));
            }
        }
        break;
    case A_GRAM:
        g->gram = !g->gram;
        snprintf(g->status, sizeof g->status, "%s", g->gram
                 ? T("En rojo: una barra marca el inicio de una frase y un círculo, un verbo (aproximado).")
                 : T("Sin marcas de frases ni verbos."));
        break;
    case A_RQ_SEARCH: rq_search(g); break;
    case A_RQ_BACK: if (g->nrq) g->nrq--; break;
    case A_RQ_CLEAR: g->nrq = 0; break;
    case A_OPEN_TEXT: platform_pick_file(); break;
    case A_DICT:
        if (g->corpus_ui && !g->dict_on_top) {   /* el diccionario, encima de la lista o del lector */
            if (g->corpus_ui == 2)
                g->rd_scroll = g->ov_scroll;
            else
                g->cl_scroll = g->ov_scroll;
            g->ov_scroll = 0;
            g->dict_on_top = 1;
            g->q_from_sel = 0;
            g->sedit = 1;
            SDL_StartTextInput();
            run_query(g);
            break;
        }
        if (g->picker) {   /* desde la lista de Gardiner: se cierra y se cancela la edición */
            g->picker = 0;
            g->overlay = 0;
            finish_edit(g, 0);
        }
        open_search(g, 0);
        break;
    case A_DICT_CLOSE: close_search(g); break;
    case A_DICT_EDIT: g->sedit = 1; SDL_StartTextInput(); break;
    case A_DICT_GO: run_query(g); g->sedit = 0; SDL_StopTextInput(); break;
    case A_SEARCH_SEL: if (g->sel >= 0) open_search(g, 1); break;
    case A_EXTEND:
        if (p && g->sel >= 0) {
            int nx = next_in_line(g);
            if (nx < 0) {
                snprintf(g->status, sizeof g->status, T("La selección ya llega al final del renglón."));
            } else {
                int keep = g->sel;
                sel_add(g, nx);
                g->sel = keep;
            }
        }
        break;
    case A_PREV_PAGE: if (g->cur > 0) load_page(g, g->cur - 1); break;
    case A_NEXT_PAGE: if (g->doc && g->cur + 1 < g->doc->np) load_page(g, g->cur + 1); break;
    case A_FIT: fit_page(g); break;
    case A_MULTI:
        g->multi = !g->multi;
        if (g->multi && g->nmsel == 0 && g->sel >= 0)
            sel_single(g, g->sel);
        snprintf(g->status, sizeof g->status, "%s", g->multi
                 ? T("Varios: toca signos para añadirlos a la búsqueda (o arrastra un rectángulo).")
                 : T("Varios desactivado: arrastrar vuelve a mover la página."));
        break;
    case A_SEL_BACK:
        if (g->nmsel > 1) {
            int last = g->msel[g->nmsel - 1];
            sel_toggle(g, last);
            if (g->sel < 0)
                g->sel = g->msel[g->nmsel - 1];
            if (g->overlay && g->q_from_sel)
                open_search(g, 1);   /* la búsqueda sigue a la selección */
        }
        break;
    case A_SEL_CLEAR:
        if (g->sel >= 0)
            sel_single(g, g->sel);
        else
            sel_single(g, -1);
        g->multi = 0;
        break;
    case A_WORDS:
        g->words = !g->words;
        break;
    case A_LINE_PREV:
    case A_LINE_NEXT:
        if (p && g->sel >= 0) {
            int L = p->g[g->sel].line + (a == A_LINE_NEXT ? 1 : -1);
            for (; L >= 0 && L < p->nlines; L += a == A_LINE_NEXT ? 1 : -1) {
                int *ord = malloc(sizeof(int) * (size_t)p->ng);
                int m = line_glyph_order(p, L, g->o, ord), first = m ? ord[0] : -1;
                free(ord);
                if (first >= 0) {
                    select_glyph(g, first);
                    break;
                }
            }
        }
        break;
    case A_LINE_DIR:
        if (p && g->sel >= 0) {
            /* el usuario corrige el sentido de este renglón: se reconoce reflejado */
            Rect keep = p->g[g->sel].r;
            int L = p->g[g->sel].line;
            p->lines[L].rtl = !p->lines[L].rtl;
            for (int i = 0; i < p->ng; i++)
                if (p->g[i].alive && p->g[i].line == L)
                    classify_glyph(p, i, g->ts);
            page_reorder_lines(p);
            for (int i = 0; i < p->ng; i++)
                if (memcmp(&p->g[i].r, &keep, sizeof keep) == 0)
                    sel_single(g, i);
            snprintf(g->status, sizeof g->status, T("Este %s se lee ahora %s."),
                     p->lines[p->g[g->sel].line].vertical ? T("columna") : T("renglón"),
                     p->lines[p->g[g->sel].line].rtl ? T("de derecha a izquierda") : T("de izquierda a derecha"));
        }
        break;
    case A_COPY_CODES:
    case A_COPY_UNI:
        if (p && g->sel >= 0) {
            int s[MAXSEL], n = selection(g, s, MAXSEL);
            Str out = {0};
            if (a == A_COPY_CODES && n <= 1) {
                line_to_mdc(p, p->g[g->sel].line, g->o, &out);
                str_puts(&out, "!");
            } else {
                int *ord = NULL, m = n;
                if (n <= 1) {   /* el renglón entero */
                    ord = malloc(sizeof(int) * (size_t)p->ng);
                    m = line_glyph_order(p, p->g[g->sel].line, g->o, ord);
                }
                for (int k = 0; k < m; k++) {
                    const char *c = p->g[ord ? ord[k] : s[k]].code;
                    if (a == A_COPY_CODES) {
                        if (k) str_puts(&out, "-");
                        str_puts(&out, c[0] ? c : "?");
                    } else {
                        uint32_t cp = c[0] ? ts_codepoint(g->ts, c) : 0;
                        char u[8] = {0};
                        if (cp)
                            u[utf8_put(u, cp)] = 0;
                        str_puts(&out, cp ? u : "?");
                    }
                }
                free(ord);
            }
            if (out.s && SDL_SetClipboardText(out.s) == 0)
                snprintf(g->status, sizeof g->status, T("Copiado %s: %.120s%s"), a == A_COPY_CODES ? T("el MdC") : T("en Unicode"),
                         out.s, strlen(out.s) > 120 ? "…" : "");
            else
                snprintf(g->status, sizeof g->status, T("No se ha podido copiar: %s"), SDL_GetError());
            free(out.s);
        }
        break;
    case A_DIR:
        g->o->dir = g->o->dir == DIR_AUTO ? DIR_LTR : g->o->dir == DIR_LTR ? DIR_RTL : DIR_AUTO;
        reprocess(g);
        break;
    case A_LAYOUT:
        g->o->layout = g->o->layout == LAYOUT_AUTO ? LAYOUT_ROWS : g->o->layout == LAYOUT_ROWS ? LAYOUT_COLS : LAYOUT_AUTO;
        reprocess(g);
        break;
    case A_ZONE_ALL:   /* la página entera, sin recortar */
        if (p) {
            g->zoning = g->zdrag = 0;
            p->roi = (Rect){0, 0, p->gray.w > 0 ? p->gray.w - 1 : 1 << 20, p->gray.h > 0 ? p->gray.h - 1 : 1 << 20};
            reprocess(g);
        }
        break;
    case A_ZONE_DEL:   /* sin zona, la página queda sin reconocer */
        if (p) {
            p->roi = (Rect){0, 0, -1, -1};
            g->zoning = 0;
            reprocess(g);
        }
        break;
    case A_ZONE:
        if (p) {
            g->zoning = !g->zoning;
            g->zdrag = 0;
            snprintf(g->status, sizeof g->status, "%s", g->zoning
                     ? T("Arrastra sobre la imagen para marcar la zona con el texto (lo demás se ignora).")
                     : T("Zona cancelada."));
        }
        break;
    case A_LEARN:
        g->learn = !g->learn;
        snprintf(g->status, sizeof g->status, T("Aprendizaje %s."), g->learn ? T("activado") : T("desactivado"));
        break;
    case A_RECLASS: reclassify(g); break;
    case A_SAVE: save_mdc(g); break;
    case A_SAVE_PROJ: save_project(g); break;
    case A_PREV_SIGN: select_glyph(g, next_glyph(p, g->sel, -1)); break;
    case A_NEXT_SIGN: select_glyph(g, next_glyph(p, g->sel, 1)); break;
    case A_EDIT: start_edit(g); break;
    case A_EDIT_OK: finish_edit(g, 1); break;
    case A_EDIT_CANCEL: finish_edit(g, 0); break;
    case A_PICK_OPEN:
        if (g->sel >= 0) {
            if (!g->editing)
                start_edit(g);
            g->picker = 1;
            g->overlay = 1;
            g->ov_scroll = 0;
            if (g->mobile)
                SDL_StopTextInput();   /* el teclado taparía la lista; se abre al tocar el filtro */
        }
        break;
    case A_PICK_FILTER:
        SDL_StartTextInput();
        break;
    case A_PICK_CLOSE:
        g->picker = 0;
        g->overlay = 0;
        if (g->editing && g->mobile)
            SDL_StartTextInput();
        break;
    case A_DELETE:
        if (p && g->sel >= 0) {
            p->g[g->sel].alive = 0;
            snprintf(g->status, sizeof g->status, T("Signo %d eliminado."), g->sel);
            select_glyph(g, next_glyph(p, g->sel, 1));
        }
        break;
    case A_MERGE:
        if (p && g->sel >= 0) {
            if (glyph_merge_next(p, g->sel) >= 0) {
                classify_glyph(p, g->sel, g->ts);
                snprintf(g->status, sizeof g->status, T("Unido con el siguiente: ahora %s."), p->g[g->sel].code);
            } else {
                snprintf(g->status, sizeof g->status, T("No hay signo siguiente en el renglón."));
            }
        }
        break;
    default:
        if (a >= A_RSIGN) {   /* signo del lector: a la búsqueda */
            int i = (a - A_RSIGN) / 1024, k = (a - A_RSIGN) % 1024;
            if (i < g->nrl && k < g->rl[i].n && g->rl[i].s[k] >= 0)
                rq_toggle(g, i, k);
            break;
        }
        if (a >= A_RLINE) {   /* número de renglón: el renglón entero */
            int i = a - A_RLINE;
            if (i < g->nrl) {
                g->nrq = 0;
                for (int k = 0; k < g->rl[i].n && g->nrq < MAXSEL; k++)
                    if (g->rl[i].s[k] >= 0)
                        rq_toggle(g, i, k);
            }
            break;
        }
        if (a >= A_CTEXT) {
            g->cl_scroll = g->ov_scroll;
            reader_open_corpus(g, a - A_CTEXT, -1);
            break;
        }
        if (a >= A_PICK_SEC && a < A_PICK_OPEN) {
            g->pick_sec = a - A_PICK_SEC;
            g->ov_scroll = 0;
        } else if (a >= A_PICK_SHAPE && a < A_PICK_SIZE) {
            g->pick_shape = a - A_PICK_SHAPE;
            g->ov_scroll = 0;
        } else if (a >= A_PICK_SIZE && a < A_PICK_END) {
            g->pick_size = a - A_PICK_SIZE;
            g->ov_scroll = 0;
        } else if (a >= A_PICK && a < A_PICK_SEC) {   /* signo elegido en la lista */
            const SignInfo *si = sign_at(a - A_PICK);
            if (si && g->sel >= 0) {
                char code[CODE_LEN];
                snprintf(code, sizeof code, "%s", si->code);
                g->picker = 0;
                g->overlay = 0;
                g->buf[0] = 0;
                finish_edit(g, 0);
                assign(g, g->sel, code);
            }
        } else if (a >= A_WORD) {   /* palabra del renglón: se seleccionan sus signos */
            int k = a - A_WORD;
            if (p && k < g->nwseg) {
                g->nmsel = 0;
                g->sel = -1;
                for (int j = g->wseg_s[k]; j < g->wseg_s[k] + g->wseg_n[k] && j < g->nchip; j++)
                    sel_add(g, g->chip_g[j]);
                g->sel = g->nmsel ? g->msel[0] : -1;
            }
        } else if (a >= A_CHIP) {   /* signo del renglón */
            int k = a - A_CHIP;
            if (p && k < g->nchip) {
                if (g->multi)
                    sel_toggle(g, g->chip_g[k]);
                else
                    sel_single(g, g->chip_g[k]);
                ensure_visible(g);
            }
        } else if (a >= A_HIT) {
            int i = a - A_HIT;
            if (i < g->nhits && g->hits[i].kind == 1) {   /* renglón del corpus: se abre el texto */
                const CorpusLine *c = corpus_line(g->hits[i].idx);
                int t = c->text, k = 0, n = corpus_text_nlines(t);
                while (k < n && corpus_text_line(t, k) != g->hits[i].idx)
                    k++;
                g->sedit = 0;
                SDL_StopTextInput();
                reader_open_corpus(g, t, k < n ? k : -1);
            } else if (g->hits_inside && i < g->nhits) {   /* una palabra de dentro del lazo */
                int s[MAXSEL], n = selection(g, s, MAXSEL), st = g->hits[i].pos;
                const DictEntry *e = dict_entry(g->hits[i].idx);
                g->nmsel = 0;
                g->sel = -1;
                for (int k = st; k < st + e->n && k < n; k++)
                    sel_add(g, s[k]);
                if (g->nmsel)
                    g->sel = g->msel[0];
                open_search(g, 1);
            } else {
                apply_hit(g, i);
            }
        } else if (a >= A_CAND && a < A_CAND + NCAND && p && g->sel >= 0) {
            int k = a - A_CAND;
            if (k < p->g[g->sel].ncand)
                assign(g, g->sel, g->ts->t[p->g[g->sel].cand[k]].code);
        }
        break;
    }
}

static void handle_key(Gui *g, SDL_Keysym ks)
{
    int ww, wh;
    measure(g, &ww, &wh);
    float cy = (g->top_h + wh - g->panel_h) / 2.0f;

    if ((ks.mod & (KMOD_CTRL | KMOD_GUI)) && (ks.sym == SDLK_z || ks.sym == SDLK_y) && has_doc(g) &&
        !g->picker && !g->editing && !g->sedit && !g->cedit && !(g->corpus_ui && !g->dict_on_top)) {
        /* Ctrl+Z (Cmd+Z): deshacer; Ctrl+Y o Ctrl+Mayús+Z: rehacer */
        do_action(g, ks.sym == SDLK_y || (ks.mod & KMOD_SHIFT) ? A_REDO : A_UNDO);
        return;
    }

    if (g->o->capture && g->mobile && !g->overlay && (ks.sym == SDLK_ESCAPE || ks.sym == SDLK_AC_BACK)) {
        capture_finish(g);   /* «Atrás» en la foto de la pantalla: vuelve el botón flotante */
        return;
    }
    if (g->picker) {   /* lista de Gardiner: se escribe en el filtro */
        size_t n = strlen(g->buf);
        if (ks.sym == SDLK_ESCAPE || ks.sym == SDLK_AC_BACK)
            do_action(g, A_PICK_CLOSE);
        else if (ks.sym == SDLK_BACKSPACE && n)
            g->buf[n - 1] = 0, g->ov_scroll = 0;
        else if (ks.sym == SDLK_RETURN || ks.sym == SDLK_KP_ENTER) {
            g->picker = 0;
            g->overlay = 0;
            finish_edit(g, 1);
        } else if (ks.sym == SDLK_UP)
            g->ov_scroll -= U(60);
        else if (ks.sym == SDLK_DOWN)
            g->ov_scroll += U(60);
        return;
    }
    if (g->corpus_ui && !g->dict_on_top) {   /* lista de textos o lector */
        size_t n = strlen(g->cfilt);
        if (ks.sym == SDLK_ESCAPE || ks.sym == SDLK_AC_BACK) {
            if (g->cedit && g->mobile) { g->cedit = 0; SDL_StopTextInput(); }
            else if (g->corpus_ui == 2 && g->rtext >= 0) do_action(g, A_READ_BACK);
            else corpus_close(g);
        } else if (g->corpus_ui == 1 && g->cedit && ks.sym == SDLK_BACKSPACE && n) {
            while (n > 0 && ((unsigned char)g->cfilt[n - 1] & 0xC0) == 0x80)
                n--;
            g->cfilt[n ? n - 1 : 0] = 0;
            g->ov_scroll = 0;
        } else if (ks.sym == SDLK_UP) {
            g->ov_scroll -= U(60);
        } else if (ks.sym == SDLK_DOWN) {
            g->ov_scroll += U(60);
        } else if (ks.sym == SDLK_PAGEUP) {
            g->ov_scroll -= U(400);
        } else if (ks.sym == SDLK_PAGEDOWN) {
            g->ov_scroll += U(400);
        }
        return;
    }
    if (g->overlay) {
        size_t n = strlen(g->query);
        if (ks.sym == SDLK_RETURN || ks.sym == SDLK_KP_ENTER) {
            do_action(g, A_DICT_GO);
        } else if (ks.sym == SDLK_ESCAPE || ks.sym == SDLK_AC_BACK) {
            if (g->sedit && g->mobile) { g->sedit = 0; SDL_StopTextInput(); }
            else close_search(g);
        } else if (ks.sym == SDLK_BACKSPACE && n && g->sedit) {
            while (n > 0 && ((unsigned char)g->query[n - 1] & 0xC0) == 0x80)
                n--;                       /* borra un carácter UTF-8 entero */
            g->query[n ? n - 1 : 0] = 0;
            run_query(g);
        } else if (ks.sym == SDLK_UP) {
            g->ov_scroll -= U(60);
        } else if (ks.sym == SDLK_DOWN) {
            g->ov_scroll += U(60);
        } else if (!g->sedit && ks.sym == SDLK_d) {
            close_search(g);
        }
        return;
    }
    if (g->editing) {
        size_t n = strlen(g->buf);
        if (ks.sym == SDLK_RETURN || ks.sym == SDLK_KP_ENTER)
            finish_edit(g, 1);
        else if (ks.sym == SDLK_ESCAPE || ks.sym == SDLK_AC_BACK)
            finish_edit(g, 0);
        else if (ks.sym == SDLK_BACKSPACE && n)
            g->buf[n - 1] = 0;
        return;
    }

    switch (ks.sym) {
    case SDLK_q:
        g->running = 0;
        break;
    case SDLK_ESCAPE:
    case SDLK_AC_BACK:
        if (g->sel >= 0) { sel_single(g, -1); g->multi = 0; }
        else g->running = 0;
        break;
    case SDLK_TAB: select_glyph(g, next_glyph(cur_page(g), g->sel, (ks.mod & KMOD_SHIFT) ? -1 : 1)); break;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: start_edit(g); break;
    case SDLK_1: case SDLK_2: case SDLK_3: case SDLK_4: case SDLK_5:
        do_action(g, A_CAND + (ks.sym - SDLK_1));
        break;
    case SDLK_DELETE:
    case SDLK_BACKSPACE: do_action(g, A_DELETE); break;
    case SDLK_m: do_action(g, A_MERGE); break;
    case SDLK_d: if (dict_loaded()) do_action(g, A_DICT); break;
    case SDLK_e: do_action(g, A_EXTEND); break;
    case SDLK_v: do_action(g, A_MULTI); break;
    case SDLK_k: do_action(g, A_MARK); break;
    case SDLK_w: if (dict_loaded()) do_action(g, A_WORDS); break;
    case SDLK_b: if (dict_loaded()) do_action(g, A_SEARCH_SEL); break;
    case SDLK_r: do_action(g, A_RECLASS); break;
    case SDLK_s: do_action(g, A_SAVE); break;
    case SDLK_g: do_action(g, A_SAVE_PROJ); break;
    case SDLK_f: do_action(g, A_FIT); break;
    case SDLK_l: do_action(g, A_LEARN); break;
    case SDLK_o: if (g->can_open) do_action(g, A_OPEN); break;
    case SDLK_PAGEDOWN: do_action(g, A_NEXT_PAGE); break;
    case SDLK_PAGEUP: do_action(g, A_PREV_PAGE); break;
    case SDLK_LEFT:  g->offx += U(80); break;
    case SDLK_RIGHT: g->offx -= U(80); break;
    case SDLK_UP:    g->offy += U(80); break;
    case SDLK_DOWN:  g->offy -= U(80); break;
    case SDLK_PLUS: case SDLK_KP_PLUS: case SDLK_EQUALS:
        zoom_at(g, 1.25f, ww / 2.0f, cy);
        break;
    case SDLK_MINUS: case SDLK_KP_MINUS:
        zoom_at(g, 0.8f, ww / 2.0f, cy);
        break;
    default:
        break;
    }
}

static void handle_request(Gui *g, Request *r)
{
    switch (r->kind) {
    case REQ_DOCUMENT:
    case REQ_PHOTO: {
        Doc nd;
        if (r->kind == REQ_DOCUMENT && r->n == 1 && is_project_file(r->files[0])) {
            open_project(g, r->files[0]);
            break;
        }
        if (r->kind == REQ_DOCUMENT && r->n == 1 && is_text_file(r->files[0])) {
            reader_open_file(g, r->files[0]);
            break;
        }
        int numbered = r->kind == REQ_DOCUMENT && r->n > 0 && strstr(r->files[0], "/p-") != NULL;
        if (doc_from_files(&nd, r->files, r->n, r->kind == REQ_PHOTO, numbered) == 0)
            replace_doc(g, &nd);
        else
            snprintf(g->status, sizeof g->status, T("No se ha podido abrir el documento."));
        break;
    }
    case REQ_CAPTURE: {   /* Android: foto de la pantalla del botón flotante */
        Doc nd;
        if (r->n == 1 && doc_from_files(&nd, r->files, 1, 0, 0) == 0)
            capture_begin(g, &nd);
        else
            platform_capture_done();
        break;
    }
    case REQ_MODEL:
        reload_model(g);
        break;
    case REQ_STATUS:
        snprintf(g->status, sizeof g->status, "%s", r->msg);
        break;
    }
}

/* Dedos sobre la pantalla: con dos, pellizco (zoom) y desplazamiento. */
static int finger_index(Gui *g, SDL_FingerID id)
{
    for (int i = 0; i < g->nfing; i++)
        if (g->fing[i].id == id)
            return i;
    return -1;
}

static void handle_finger(Gui *g, SDL_Event *e)
{
    int ww, wh;
    SDL_GetRendererOutputSize(g->ren, &ww, &wh);
    float x = e->tfinger.x * ww, y = e->tfinger.y * wh;
    int i = finger_index(g, e->tfinger.fingerId);
    if (e->type == SDL_FINGERDOWN) {
        g->ntouch++;
        if (i < 0 && g->nfing < 2) {
            g->fing[g->nfing++] = (Finger){e->tfinger.fingerId, x, y};
        }
        if (g->ntouch >= 2) {
            g->pinch = 1;
            g->ldrag = g->nlp = 0;   /* dos dedos: se mueve la página, no se dibuja */
            g->moved = 1;   /* ya no es un toque */
        }
    } else if (e->type == SDL_FINGERUP) {
        if (g->ntouch > 0)
            g->ntouch--;
        if (i >= 0) {
            g->fing[i] = g->fing[g->nfing - 1];
            g->nfing--;
        }
        if (g->ntouch == 0) {
            g->pinch = 0;
            g->nfing = 0;
        }
    } else if (i >= 0) {
        Finger old[2] = {g->fing[0], g->fing[1]};
        g->fing[i].x = x;
        g->fing[i].y = y;
        if (g->pinch && g->nfing == 2 && !g->overlay) {
            float d0 = hypotf(old[0].x - old[1].x, old[0].y - old[1].y);
            float d1 = hypotf(g->fing[0].x - g->fing[1].x, g->fing[0].y - g->fing[1].y);
            float c0x = (old[0].x + old[1].x) / 2, c0y = (old[0].y + old[1].y) / 2;
            float c1x = (g->fing[0].x + g->fing[1].x) / 2, c1y = (g->fing[0].y + g->fing[1].y) / 2;
            if (d0 > 4 && d1 > 4)
                zoom_at(g, d1 / d0, c1x, c1y);
            g->offx += c1x - c0x;
            g->offy += c1y - c0y;
        }
    }
}

/* El ratón llega en puntos de la ventana y se dibuja en píxeles (Retina):
 * todo se pasa a píxeles. */
static void to_pixels(Gui *g, SDL_Event *e)
{
    float k = g->ratio;
    if (k == 1.0f)
        return;
    if (e->type == SDL_MOUSEBUTTONDOWN || e->type == SDL_MOUSEBUTTONUP) {
        e->button.x = (Sint32)(e->button.x * k);
        e->button.y = (Sint32)(e->button.y * k);
    } else if (e->type == SDL_MOUSEMOTION) {
        e->motion.x = (Sint32)(e->motion.x * k);
        e->motion.y = (Sint32)(e->motion.y * k);
        e->motion.xrel = (Sint32)(e->motion.xrel * k);
        e->motion.yrel = (Sint32)(e->motion.yrel * k);
    }
}

static void handle_event(Gui *g, SDL_Event *e)
{
    to_pixels(g, e);
    if (e->type == g_event_type) {
        Request *r = e->user.data1;
        if (r)
            handle_request(g, r);
        request_free(r);
        return;
    }
    switch (e->type) {
    case SDL_QUIT:
        g->running = 0;
        break;
    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
            fit_page(g);
        break;
#if !defined(__ANDROID__) && !HIERO_IOS   /* en Android e iOS los archivos llegan como Request */
    case SDL_DROPFILE: {   /* escritorio: soltar un archivo en la ventana */
        Doc nd;
        char msg[160];
        snprintf(msg, sizeof msg, T("Abriendo %s..."), e->drop.file);
        render(g, msg);
        if (is_model_file(e->drop.file))
            load_user_model(g, e->drop.file);
        else if (is_project_file(e->drop.file))
            open_project(g, e->drop.file);
        else if (is_text_file(e->drop.file))
            reader_open_file(g, e->drop.file);
        else if (doc_open(&nd, e->drop.file, g->o) == 0)
            replace_doc(g, &nd);
        else
            snprintf(g->status, sizeof g->status, T("No se puede abrir %s"), e->drop.file);
        SDL_free(e->drop.file);
        break;
    }
#endif
    case SDL_MOUSEWHEEL: {
        int mx, my;
        SDL_GetMouseState(&mx, &my);
        mx = (int)(mx * g->ratio);
        my = (int)(my * g->ratio);
        int ww2, wh2;
        SDL_GetRendererOutputSize(g->ren, &ww2, &wh2);
        if (g->overlay)
            g->ov_scroll -= e->wheel.y * U(60);
        else if (my >= wh2 - g->panel_h)
            g->pscroll -= e->wheel.y * U(60);
        else
            zoom_at(g, e->wheel.y > 0 ? 1.15f : 1 / 1.15f, (float)mx, (float)my);
        break;
    }
    case SDL_FINGERDOWN:
    case SDL_FINGERUP:
    case SDL_FINGERMOTION:
        handle_finger(g, e);
        break;
    case SDL_MOUSEBUTTONDOWN:
        if (e->button.button == SDL_BUTTON_LEFT) {
            int ww, wh;
            SDL_GetRendererOutputSize(g->ren, &ww, &wh);
            g->press = 1;
            g->moved = g->ntouch >= 2;
            g->press_x = e->button.x;
            g->press_y = e->button.y;
            g->press_action = button_at(g, e->button.x, e->button.y);
            g->press_in_page = g->press_action == A_NONE && e->button.y >= g->top_h &&
                               e->button.y < wh - g->panel_h;
            g->press_in_panel = !g->overlay && e->button.y >= wh - g->panel_h;
        } else {
            g->dragging = 1;
        }
        break;
    case SDL_MOUSEBUTTONUP:
        if (e->button.button != SDL_BUTTON_LEFT) {
            g->dragging = 0;
        } else if (g->press) {
            g->press = 0;
            if (g->press_action != A_NONE) {
                if (button_at(g, e->button.x, e->button.y) == g->press_action &&
                    !(g->press_in_panel && g->moved))   /* deslizar el panel no pulsa botones */
                    do_action(g, g->press_action);
            } else if (g->ldrag) {   /* Rodear: el lazo se ha cerrado */
                finish_lasso(g);
            } else if (g->sdrag) {   /* Marcar signo */
                g->sdrag = 0;
                mark_sign(g, g->rx0, g->ry0, g->rx1, g->ry1);
            } else if (g->rdrag) {   /* Varios: rectángulo de selección */
                g->rdrag = 0;
                Page *pp = cur_page(g);
                float ax = (fminf(g->rx0, g->rx1) - g->offx) / g->scale, bx = (fmaxf(g->rx0, g->rx1) - g->offx) / g->scale;
                float ay = (fminf(g->ry0, g->ry1) - g->offy) / g->scale, by = (fmaxf(g->ry0, g->ry1) - g->offy) / g->scale;
                int added = 0, keep = g->sel;
                for (int i = 0; pp && i < pp->ng; i++) {
                    Glyph *q = &pp->g[i];
                    float cx = (q->r.x0 + q->r.x1) / 2.0f, cy = (q->r.y0 + q->r.y1) / 2.0f;
                    if (q->alive && cx >= ax && cx <= bx && cy >= ay && cy <= by && !sel_has(g, i)) {
                        sel_add(g, i);
                        added++;
                    }
                }
                if (keep >= 0)
                    g->sel = keep;
                else if (g->nmsel)
                    g->sel = g->msel[0];
                snprintf(g->status, sizeof g->status, T("%d signos añadidos a la selección (%d en total)."), added, g->nmsel);
            } else if (g->zoning && g->zdrag) {
                g->zdrag = 0;
                g->zoning = 0;
                if (g->zx0 > g->zx1) { int t = g->zx0; g->zx0 = g->zx1; g->zx1 = t; }
                if (g->zy0 > g->zy1) { int t = g->zy0; g->zy0 = g->zy1; g->zy1 = t; }
                finish_zone(g);
            } else if (g->press_in_page && !g->moved && !g->editing && !g->overlay) {
                int hit = hit_test(g, e->button.x, e->button.y);
                SDL_Keymod km = SDL_GetModState();
                if (hit >= 0 && (g->multi || (km & KMOD_CTRL) || (km & KMOD_GUI))) {
                    sel_toggle(g, hit);          /* Varios (o Ctrl+clic): añade o quita */
                } else if (hit >= 0 && (km & KMOD_SHIFT) && g->sel >= 0 &&
                           cur_page(g)->g[g->sel].line == cur_page(g)->g[hit].line) {
                    /* Mayús+clic: todo el tramo del renglón */
                    Page *pp = cur_page(g);
                    int *ord = malloc(sizeof(int) * (size_t)pp->ng);
                    int m = line_glyph_order(pp, pp->g[hit].line, g->o, ord), a = -1, b = -1;
                    for (int k = 0; k < m; k++) {
                        if (ord[k] == g->sel) a = k;
                        if (ord[k] == hit) b = k;
                    }
                    if (a > b) { int t = a; a = b; b = t; }
                    for (int k = a; k >= 0 && k <= b; k++)
                        sel_add(g, ord[k]);
                    free(ord);
                } else if (!g->multi) {
                    sel_single(g, hit);
                }
            }
        }
        break;
    case SDL_MOUSEMOTION:
        if (g->pinch || g->ntouch >= 2)
            break;
        if (g->press && g->press_in_panel) {
            int dx = e->motion.x - g->press_x, dy = e->motion.y - g->press_y;
            if (!g->moved && dx * dx + dy * dy > U(8) * U(8))
                g->moved = 1;
            if (g->moved)
                g->pscroll -= e->motion.yrel;
        } else if (g->press && g->press_in_page) {
            int dx = e->motion.x - g->press_x, dy = e->motion.y - g->press_y;
            if (!g->moved && dx * dx + dy * dy > U(8) * U(8))
                g->moved = 1;
            if (g->moved && g->overlay) {
                g->ov_scroll -= e->motion.yrel;
            } else if (g->moved && g->lasso && !g->zoning) {
                if (!g->ldrag) {
                    g->ldrag = 1;
                    g->nlp = 0;
                    lasso_add(g, (float)g->press_x, (float)g->press_y);
                }
                lasso_add(g, (float)e->motion.x, (float)e->motion.y);
            } else if (g->moved && g->marking && !g->zoning) {
                if (!g->sdrag) {
                    g->sdrag = 1;
                    g->rx0 = g->press_x;
                    g->ry0 = g->press_y;
                }
                g->rx1 = e->motion.x;
                g->ry1 = e->motion.y;
            } else if (g->moved && g->multi && !g->zoning) {
                if (!g->rdrag) {
                    g->rdrag = 1;
                    g->rx0 = g->press_x;
                    g->ry0 = g->press_y;
                }
                g->rx1 = e->motion.x;
                g->ry1 = e->motion.y;
            } else if (g->moved && g->zoning) {
                if (!g->zdrag) {
                    g->zdrag = 1;
                    g->zx0 = g->press_x;
                    g->zy0 = g->press_y;
                }
                g->zx1 = e->motion.x;
                g->zy1 = e->motion.y;
            } else if (g->moved) {
                g->offx += e->motion.xrel;
                g->offy += e->motion.yrel;
            }
        } else if (g->dragging) {
            g->offx += e->motion.xrel;
            g->offy += e->motion.yrel;
        }
        break;
    case SDL_TEXTINPUT:
        if (g->corpus_ui == 1 && !g->dict_on_top && g->cedit) {
            size_t n = strlen(g->cfilt), l = strlen(e->text.text);
            if (n + l + 1 < sizeof g->cfilt) {
                memcpy(g->cfilt + n, e->text.text, l + 1);
                g->ov_scroll = 0;
            }
        } else if (g->overlay && g->sedit) {
            size_t n = strlen(g->query), l = strlen(e->text.text);
            if (n + l + 1 < sizeof g->query) {
                memcpy(g->query + n, e->text.text, l + 1);
                run_query(g);
            }
        } else if (g->editing)
            for (const char *c = e->text.text; *c; c++) {
                size_t n = strlen(g->buf);
                if (isalnum((unsigned char)*c) && n + 1 < CODE_LEN) {
                    g->buf[n] = *c;
                    g->buf[n + 1] = 0;
                    g->ov_scroll = 0;
                }
            }
        break;
    case SDL_KEYDOWN:
        handle_key(g, e->key.keysym);
        break;
    default:
        break;
    }
}

/* Lo que puede cambiar la página (clic, toque, tecla, archivo soltado...) pasa
 * por aquí para poder deshacerlo. */
static void handle_event_hist(Gui *g, SDL_Event *e)
{
    int t = e->type;
    if (!(t == SDL_MOUSEBUTTONDOWN || t == SDL_MOUSEBUTTONUP || t == SDL_FINGERDOWN || t == SDL_FINGERUP ||
          t == SDL_KEYDOWN || t == SDL_DROPFILE || (Uint32)t == gui_event_type()) || !has_doc(g)) {
        handle_event(g, e);
        return;
    }
    Snap before;
    unsigned gen;
    hist_begin(g, &before, &gen);
    handle_event(g, e);
    hist_end(g, &before, gen);
}

/* ---------- dibujo ---------- */

static void set_color(Gui *g, SDL_Color c) { SDL_SetRenderDrawColor(g->ren, c.r, c.g, c.b, c.a); }


/* ---------- frases y verbos ---------- */

static void red(Gui *g) { SDL_SetRenderDrawColor(g->ren, 220, 20, 20, 255); }

/* Elipse roja alrededor de r (de dos píxeles de grosor, o tres en pantallas grandes). */
static void red_ellipse(Gui *g, SDL_Rect r)
{
    red(g);
    float cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f;
    float rx = r.w / 2.0f + U(5), ry = r.h / 2.0f + U(5);
    int th = U(2) > 2 ? U(2) : 2;
    for (int t = 0; t < th; t++) {
        SDL_FPoint pts[73];
        for (int k = 0; k <= 72; k++) {
            float a = (float)k * 6.2831853f / 72;
            pts[k] = (SDL_FPoint){cx + (rx + t) * cosf(a), cy + (ry + t) * sinf(a)};
        }
        SDL_RenderDrawLinesF(g->ren, pts, 73);
    }
}

/* Barra roja delante de r: vertical en un renglón (a la izquierda, o a la derecha si
 * se lee de derecha a izquierda), horizontal encima en una columna. */
static void red_bar(Gui *g, SDL_Rect r, int vertical, int rtl)
{
    red(g);
    int th = U(3) > 3 ? U(3) : 3, m = U(5);
    SDL_Rect b;
    if (vertical)
        b = (SDL_Rect){r.x - m, r.y - m - th, r.w + 2 * m, th};
    else
        b = (SDL_Rect){rtl ? r.x + r.w + m : r.x - m - th, r.y - m, th, r.h + 2 * m};
    SDL_RenderFillRect(g->ren, &b);
}

static SDL_Rect rect_union(SDL_Rect a, SDL_Rect b)
{
    if (a.w <= 0) return b;
    SDL_Rect u;
    SDL_UnionRect(&a, &b, &u);
    return u;
}

/* Lee la secuencia con el diccionario y marca, sobre los rectángulos de sus signos,
 * los verbos (círculo; uno por fila si la palabra salta de fila) y las palabras que
 * abren frase (barra). starts[k] = 1 fuerza una barra delante del signo k. */
static void mark_grammar(Gui *g, const int *ids, int n, const SDL_Rect *rc, const char *starts,
                         int vertical, int rtl)
{
    if (!g->gram || !dict_loaded() || n <= 0)
        return;
    DictWord w[512];
    int nw = dict_read(ids, n, w, 512);
    char *bar = calloc((size_t)n, 1);
    if (starts)
        memcpy(bar, starts, (size_t)n);
    for (int k = 0; k < nw; k++) {
        const DictEntry *e = dict_entry(w[k].entry);
        if (e->cat == GRAM_START)
            bar[w[k].start] = 1;
        if (e->cat != GRAM_VERB)
            continue;
        SDL_Rect u = {0, 0, 0, 0};
        int row_y = rc[w[k].start].y;
        for (int j = w[k].start; j < w[k].start + w[k].len && j < n; j++) {
            if (!vertical && abs(rc[j].y - row_y) > rc[j].h) {   /* la palabra sigue en otra fila */
                red_ellipse(g, u);
                u = (SDL_Rect){0, 0, 0, 0};
                row_y = rc[j].y;
            }
            u = rect_union(u, rc[j]);
        }
        if (u.w > 0)
            red_ellipse(g, u);
    }
    for (int k = 0; k < n; k++) {
        if (!bar[k])
            continue;
        /* la barra, de la altura de la palabra que empieza ahí */
        SDL_Rect u = rc[k];
        for (int q = 0; q < nw; q++)
            if (w[q].start == k)
                for (int j = k; j < k + w[q].len && j < n; j++)
                    if (vertical || abs(rc[j].y - rc[k].y) <= rc[k].h)
                        u = rect_union(u, rc[j]);
        if (!vertical) {   /* en el renglón, la barra empieza donde empieza el signo */
            if (rtl) { u.w = rc[k].x + rc[k].w - u.x; }
            else { u.w = u.x + u.w - rc[k].x; u.x = rc[k].x; }
        }
        red_bar(g, u, vertical, rtl);
    }
    free(bar);
}

/* Las marcas sobre la página reconocida. */
static void page_grammar(Gui *g, Page *p)
{
    if (!g->gram || !dict_loaded())
        return;
    int *ids = malloc(sizeof(int) * (size_t)(p->ng ? p->ng : 1)), *gl = malloc(sizeof(int) * (size_t)(p->ng ? p->ng : 1));
    SDL_Rect *rc = malloc(sizeof(SDL_Rect) * (size_t)(p->ng ? p->ng : 1));
    char *st = malloc((size_t)(p->ng ? p->ng : 1));
    for (int L = 0; L < p->nlines; L++) {
        int n = line_sign_ids(p, L, g->o, ids, gl, p->ng);
        for (int k = 0; k < n; k++) {
            const Glyph *q = &p->g[gl[k]];
            rc[k] = (SDL_Rect){(int)(g->offx + q->r.x0 * g->scale), (int)(g->offy + q->r.y0 * g->scale),
                               (int)((q->r.x1 - q->r.x0 + 1) * g->scale), (int)((q->r.y1 - q->r.y0 + 1) * g->scale)};
            /* una rúbrica (texto en rojo, subrayado en la edición) empieza sección */
            st[k] = q->underlined && (k == 0 || !p->g[gl[k - 1]].underlined);
        }
        mark_grammar(g, ids, n, rc, st, p->lines[L].vertical, p->lines[L].rtl);
    }
    free(ids);
    free(gl);
    free(rc);
    free(st);
}


/* Traducciones escritas en la página: bajo la palabra (o a su lado, en columnas), la
 * transliteración y debajo la traducción, sobre un fondo claro para que se lean. */
static void draw_annots(Gui *g, Page *p)
{
    const SDL_Color blue = {20, 60, 190, 255}, black = {20, 20, 20, 255};
    SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < p->nan; i++) {
        const Annot *a = &p->an[i];
        SDL_Rect sr = {(int)(g->offx + a->r.x0 * g->scale), (int)(g->offy + a->r.y0 * g->scale),
                       (int)((a->r.x1 - a->r.x0 + 1) * g->scale), (int)((a->r.y1 - a->r.y0 + 1) * g->scale)};
        const Line *ln = a->line >= 0 && a->line < p->nlines ? &p->lines[a->line] : NULL;
        int vertical = ln && ln->vertical, rtl = ln && ln->rtl;
        int w = sr.w > U(170) ? sr.w : U(170), pad = U(4);
        int h1 = draw_wrapped(g, g->ui, 0, 0, a->tr, blue, w, 2, 0);
        int h2 = a->trad[0] ? draw_wrapped(g, g->small, 0, 0, a->trad, black, w, 3, 0) : 0;
        int x, y;
        if (vertical) {
            x = sr.x + sr.w + U(8);
            y = sr.y;
        } else {
            x = rtl ? sr.x + sr.w - w : sr.x;
            y = sr.y + sr.h + U(6);
        }
        SDL_Rect box = {x - pad, y - pad, w + 2 * pad, h1 + h2 + 2 * pad};
        SDL_SetRenderDrawColor(g->ren, 255, 255, 250, 225);
        SDL_RenderFillRect(g->ren, &box);
        SDL_SetRenderDrawColor(g->ren, 90, 120, 200, 255);
        SDL_RenderDrawRect(g->ren, &box);
        /* una llave bajo los signos que traduce */
        if (vertical) {
            SDL_RenderDrawLine(g->ren, sr.x + sr.w + U(3), sr.y, sr.x + sr.w + U(3), sr.y + sr.h);
        } else {
            int yb = sr.y + sr.h + U(2);
            SDL_RenderDrawLine(g->ren, sr.x, yb, sr.x + sr.w, yb);
            SDL_RenderDrawLine(g->ren, sr.x, yb, sr.x, yb - U(4));
            SDL_RenderDrawLine(g->ren, sr.x + sr.w, yb, sr.x + sr.w, yb - U(4));
        }
        draw_wrapped(g, g->ui, x, y, a->tr, blue, w, 2, 1);
        if (h2)
            draw_wrapped(g, g->small, x, y + h1, a->trad, black, w, 3, 1);
    }
    SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_NONE);
}

/* Traducción puesta en la página que contiene el signo (-1 si ninguna). */
static int annot_at(Page *p, int gi)
{
    int cx = (p->g[gi].r.x0 + p->g[gi].r.x1) / 2, cy = (p->g[gi].r.y0 + p->g[gi].r.y1) / 2;
    for (int i = p->nan - 1; i >= 0; i--) {
        Rect r = p->an[i].r;
        if (cx >= r.x0 && cx <= r.x1 && cy >= r.y0 && cy <= r.y1)
            return i;
    }
    return -1;
}

static void draw_page(Gui *g, int ww, int y0, int y1)
{
    Page *p = cur_page(g);
    SDL_Rect clip = {0, y0, ww, y1 - y0};
    SDL_RenderSetClipRect(g->ren, &clip);
    if (g->tex) {
        SDL_Rect dst = {(int)g->offx, (int)g->offy, (int)(g->tex_w * g->scale), (int)(g->tex_h * g->scale)};
        SDL_RenderCopy(g->ren, g->tex, NULL, &dst);
    }
    const SDL_Color c_ok = {0, 150, 60, 255}, c_mid = {200, 140, 0, 255}, c_bad = {210, 30, 30, 255},
                    c_man = {40, 90, 230, 255}, c_ul = {200, 0, 200, 255}, c_sel = {255, 0, 255, 255};
    /* renglones y columnas, con una flecha en el sentido de lectura */
    SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_BLEND);
    for (int l = 0; l < p->nlines && (p->insc || p->lines[l].rtl); l++) {
        const Line *ln = &p->lines[l];
        SDL_Rect r = {(int)(g->offx + ln->r.x0 * g->scale), (int)(g->offy + ln->r.y0 * g->scale),
                      (int)((ln->r.x1 - ln->r.x0 + 1) * g->scale), (int)((ln->r.y1 - ln->r.y0 + 1) * g->scale)};
        SDL_SetRenderDrawColor(g->ren, 40, 120, 230, 110);
        SDL_RenderDrawRect(g->ren, &r);
        int a = U(9);
        SDL_SetRenderDrawColor(g->ren, 40, 120, 230, 220);
        if (ln->vertical) {          /* flecha hacia abajo, arriba de la columna */
            int x = r.x + r.w / 2, y = r.y - U(4);
            SDL_RenderDrawLine(g->ren, x, y - 2 * a, x, y);
            SDL_RenderDrawLine(g->ren, x - a / 2, y - a / 2, x, y);
            SDL_RenderDrawLine(g->ren, x + a / 2, y - a / 2, x, y);
        } else {                     /* flecha hacia donde se lee, al principio del renglón */
            int y = r.y + r.h / 2, x = ln->rtl ? r.x + r.w + U(4) : r.x - U(4), d = ln->rtl ? -1 : 1;
            SDL_RenderDrawLine(g->ren, x - d * 2 * a, y, x, y);
            SDL_RenderDrawLine(g->ren, x - d * a / 2, y - a / 2, x, y);
            SDL_RenderDrawLine(g->ren, x - d * a / 2, y + a / 2, x, y);
        }
    }
    draw_annots(g, p);
    if (g->ldrag && g->nlp > 1) {   /* el trazo de «Rodear», y su cierre punteado */
        SDL_SetRenderDrawColor(g->ren, 220, 20, 20, 255);
        for (int t = -1; t <= 1; t++) {
            SDL_FPoint *q = malloc(sizeof(SDL_FPoint) * (size_t)g->nlp);
            for (int k = 0; k < g->nlp; k++)
                q[k] = (SDL_FPoint){g->lp[k].x + t * 0.7f, g->lp[k].y + t * 0.7f};
            SDL_RenderDrawLinesF(g->ren, q, g->nlp);
            free(q);
        }
        SDL_FPoint a = g->lp[g->nlp - 1], b = g->lp[0];
        float len = sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
        for (float d = 0; d < len; d += U(10)) {
            float t0 = d / len, t1 = fminf(1.0f, (d + U(5)) / len);
            SDL_RenderDrawLineF(g->ren, a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0,
                                a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1);
        }
    }
    if (g->sdrag) {   /* Marcar signo: azul */
        SDL_Rect z = {g->rx0 < g->rx1 ? g->rx0 : g->rx1, g->ry0 < g->ry1 ? g->ry0 : g->ry1,
                      abs(g->rx1 - g->rx0), abs(g->ry1 - g->ry0)};
        SDL_SetRenderDrawColor(g->ren, 30, 90, 230, 40);
        SDL_RenderFillRect(g->ren, &z);
        SDL_SetRenderDrawColor(g->ren, 30, 90, 230, 255);
        SDL_RenderDrawRect(g->ren, &z);
    }
    if (g->rdrag) {
        SDL_Rect z = {g->rx0 < g->rx1 ? g->rx0 : g->rx1, g->ry0 < g->ry1 ? g->ry0 : g->ry1,
                      abs(g->rx1 - g->rx0), abs(g->ry1 - g->ry0)};
        SDL_SetRenderDrawColor(g->ren, 255, 0, 255, 40);
        SDL_RenderFillRect(g->ren, &z);
        SDL_SetRenderDrawColor(g->ren, 255, 0, 255, 255);
        SDL_RenderDrawRect(g->ren, &z);
    }
    if (g->zoning && g->zdrag) {
        SDL_Rect z = {g->zx0 < g->zx1 ? g->zx0 : g->zx1, g->zy0 < g->zy1 ? g->zy0 : g->zy1,
                      abs(g->zx1 - g->zx0), abs(g->zy1 - g->zy0)};
        SDL_SetRenderDrawColor(g->ren, 255, 140, 0, 60);
        SDL_RenderFillRect(g->ren, &z);
        SDL_SetRenderDrawColor(g->ren, 255, 140, 0, 255);
        SDL_RenderDrawRect(g->ren, &z);
    } else if (p->zone.x1 >= 0) {
        SDL_Rect z = {(int)(g->offx + p->zone.x0 * g->scale), (int)(g->offy + p->zone.y0 * g->scale),
                      (int)((p->zone.x1 - p->zone.x0 + 1) * g->scale), (int)((p->zone.y1 - p->zone.y0 + 1) * g->scale)};
        SDL_SetRenderDrawColor(g->ren, 255, 140, 0, 255);
        SDL_RenderDrawRect(g->ren, &z);
    }
    SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_NONE);
    page_grammar(g, p);
    set_color(g, c_ul);
    for (int u = 0; u < p->nul; u++) {
        int y = (int)(g->offy + p->ul[u].y1 * g->scale) + 1;
        SDL_RenderDrawLine(g->ren, (int)(g->offx + p->ul[u].x0 * g->scale), y,
                           (int)(g->offx + p->ul[u].x1 * g->scale), y);
    }
    int lab_h = line_h(g->small);
    for (int i = 0; i < p->ng; i++) {
        Glyph *gl = &p->g[i];
        if (!gl->alive)
            continue;
        SDL_Rect r = {(int)(g->offx + gl->r.x0 * g->scale) - 1, (int)(g->offy + gl->r.y0 * g->scale) - 1,
                      (int)((gl->r.x1 - gl->r.x0 + 1) * g->scale) + 2, (int)((gl->r.y1 - gl->r.y0 + 1) * g->scale) + 2};
        if (r.x > ww || r.y > y1 || r.x + r.w < 0 || r.y + r.h < y0)
            continue;
        SDL_Color c = gl->manual ? c_man
                    : gl->score <= g->o->uncertain_thr * 0.75f ? c_ok
                    : gl->score <= g->o->uncertain_thr ? c_mid : c_bad;
        int insel = in_selection(g, i);
        set_color(g, insel ? c_sel : c);
        SDL_RenderDrawRect(g->ren, &r);
        if (insel) {
            for (int k = 1; k <= U(2) + 1; k++) {
                SDL_Rect r2 = {r.x - k, r.y - k, r.w + 2 * k, r.h + 2 * k};
                SDL_RenderDrawRect(g->ren, &r2);
            }
        }
        /* etiquetas sólo si hay sitio (con la página reducida tapan el texto) */
        if (gl->code[0] && p->line_h * g->scale >= 1.6f * lab_h) {
            CacheEntry *e = cached(g, gl->code, gl->manual ? 'M' : (c.r == c_ok.r ? 'G' : c.r == c_mid.r ? 'Y' : 'R'), c);
            if (e) {
                SDL_Rect d = {r.x, r.y - e->h, e->w, e->h};
                SDL_RenderCopy(g->ren, e->t, &e->src, &d);
            }
        }
    }
    SDL_RenderSetClipRect(g->ren, NULL);
}

static void draw_empty(Gui *g, int ww, int y0, int y1)
{
    const SDL_Color white = {235, 235, 235, 255};
    int maxw = ww - U(40);
    const char *t1 = T("HieroOCR · jeroglíficos egipcios a MdC");
    const char *t2 = g->mobile
        ? T("Abre una imagen o un PDF, o haz una foto de la página con la cámara.")
        : g->can_open ? T("Abre una imagen o un PDF, o arrástralo a esta ventana. Para usar otro modelo, "
                        "arrastra aquí su archivo .hmod.")
                      : T("Arrastra a esta ventana una imagen o un PDF (o pásalo como argumento). Para usar "
                        "otro modelo, arrastra aquí su archivo .hmod.");
    int h = line_h(g->ui) * 2 + U(16) + draw_wrapped(g, g->ui, 0, 0, t2, white, maxw, 4, 0);
    int y = y0 + (y1 - y0 - h) / 2 - (g->mobile ? U(40) : 0);
    int tw = text_w(g->ui, t1);
    draw_text(g, g->ui, (ww - (tw < maxw ? tw : maxw)) / 2, y, t1, white, maxw);
    y += line_h(g->ui) * 2;
    draw_wrapped(g, g->ui, U(20), y, t2, white, maxw, 4, 1);
    y += draw_wrapped(g, g->ui, U(20), y, t2, white, maxw, 4, 0) + U(24);
    if (g->can_open) {
        int bw = ww - U(80) < U(360) ? ww - U(80) : U(360), bh = U(52);
        SDL_Rect r1 = {(ww - bw) / 2, y, bw, bh}, r2 = {(ww - bw) / 2, y + bh + U(14), bw, bh};
        draw_button(g, r1, T("Abrir imagen o PDF"), B_PRIMARY);
        add_button(g, r1, A_OPEN);
        if (g->mobile) {
            draw_button(g, r2, T("Hacer una foto"), B_PRIMARY);
            add_button(g, r2, A_CAMERA);
        }
        y = r2.y + (g->mobile ? bh + U(14) : 0);
    }
    if (dict_loaded()) {   /* leer un texto del corpus o un archivo MdC */
        int bw = ww - U(80) < U(360) ? ww - U(80) : U(360), bh = U(52);
        SDL_Rect r3 = {(ww - bw) / 2, y, bw, bh};
        draw_button(g, r3, T("Textos de OpenGlyph y MdC"), B_NORMAL);
        add_button(g, r3, A_CORPUS);
        y += bh + U(14);
    }
    {   /* idioma de la interfaz */
        int bw = ww - U(80) < U(360) ? ww - U(80) : U(360), bh = U(52);
        char lbl[96];
        snprintf(lbl, sizeof lbl, "%s: %s", T("Idioma"), lang_name(lang_get()));
        SDL_Rect r5 = {(ww - bw) / 2, y, bw, bh};
        draw_button(g, r5, lbl, B_NORMAL);
        add_button(g, r5, A_LANG);
        y += bh + U(14);
    }
    if (!g->mobile && app_has_user_model()) {   /* modelo propio: se puede volver al original */
        int bw = ww - U(80) < U(360) ? ww - U(80) : U(360), bh = U(52);
        const char *t3 = T("Se está usando un modelo propio.");
        int tw3 = text_w(g->ui, t3);
        y += U(10);
        draw_text(g, g->ui, (ww - (tw3 < maxw ? tw3 : maxw)) / 2, y, t3, white, maxw);
        y += line_h(g->ui) + U(8);
        SDL_Rect r4 = {(ww - bw) / 2, y, bw, bh};
        draw_button(g, r4, T("Volver al modelo original"), B_NORMAL);
        add_button(g, r4, A_MODEL_RESET);
    }
}

static void draw_editor(Gui *g, int ww, int y0)
{
    int pad = U(10), bh = U(40);
    char line[96];
    snprintf(line, sizeof line, T("Código Gardiner: %s_"), g->buf);
    BtnSpec bm[] = {{T("Aceptar"), A_EDIT_OK, B_PRIMARY}, {T("Lista de Gardiner"), A_PICK_OPEN, B_NORMAL},
                    {T("Cancelar"), A_EDIT_CANCEL, B_NORMAL}};
    int fb = flow_buttons(g, 0, 0, ww - 4 * pad, bm, 3, 0);
    SDL_Rect box = {pad, y0 + pad, ww - 2 * pad, line_h(g->ui) + (fb > bh ? fb : bh) + 3 * pad};
    set_rgb(g, 255, 255, 240);
    SDL_RenderFillRect(g->ren, &box);
    set_rgb(g, 30, 70, 200);
    SDL_RenderDrawRect(g->ren, &box);
    const SDL_Color blue = {30, 70, 200, 255};
    draw_text(g, g->ui, box.x + pad, box.y + pad, line, blue, box.w - 2 * pad);
    BtnSpec b[] = {{T("Aceptar"), A_EDIT_OK, B_PRIMARY}, {T("Lista de Gardiner"), A_PICK_OPEN, B_NORMAL},
                   {T("Cancelar"), A_EDIT_CANCEL, B_NORMAL}};
    flow_buttons(g, box.x + pad, box.y + 2 * pad + line_h(g->ui), box.w - 2 * pad, b, 3, 1);
}

/* Fila de jeroglíficos de alto h; devuelve el ancho usado. */
static int draw_signs(Gui *g, int x, int y, int h, const int *ids, int n, int maxw, int draw)
{
    const SDL_Color black = {20, 20, 20, 255};
    int x0 = x, gap = U(3);
    for (int k = 0; k < n; k++) {
        CacheEntry *e = cached(g, sign_code(ids[k]), 'H', black);
        int w, hh = h;
        if (e) {
            float kk = (float)h / (e->h > 0 ? e->h : 1);
            if (e->w * kk > 1.6f * h)
                kk = 1.6f * h / e->w;
            w = (int)(e->w * kk);
            hh = (int)(e->h * kk);
        } else {
            w = text_w(g->small, sign_code(ids[k]));
        }
        if (x + w - x0 > maxw) {
            if (draw)
                draw_text(g, g->small, x, y + h / 3, "…", black, 0);
            return x - x0 + U(12);
        }
        if (draw) {
            if (e) {
                SDL_Rect d = {x, y + (h - hh), w, hh};
                SDL_RenderCopy(g->ren, e->t, &e->src, &d);
            } else {
                draw_text(g, g->small, x, y + h / 3, sign_code(ids[k]), black, 0);
            }
        }
        x += w + gap;
    }
    return x - x0;
}

/* Buscador de OpenGlyph: diccionario y corpus. */
/* Secciones de la lista de Gardiner, en el orden del archivo (A, B, ... Aa). */
static int pick_sections(char sec[][4], int max)
{
    int n = 0;
    for (int i = 0; i < signs_count(); i++) {
        const SignInfo *si = sign_at(i);
        int k = 0;
        while (k < n && strcmp(sec[k], si->section) != 0)
            k++;
        if (k == n && n < max && si->section[0])
            snprintf(sec[n++], 4, "%s", si->section);
    }
    return n;
}

static int ci_contains(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    for (const char *h = hay; *h; h++)
        if (strncasecmp(h, needle, n) == 0)
            return 1;
    return 0;
}

/* ¿Entra el signo en la sección y en el filtro escrito? */
static int pick_match(Gui *g, const SignInfo *si, const char *sec)
{
    if (sec && strcmp(si->section, sec) != 0)
        return 0;
    static const char shapes[] = {0, 'v', 'h', 'c'}, sizes[] = {0, 'p', 'm', 'g'};
    if (g->pick_shape > 0 && g->pick_shape < 4 && si->shape != shapes[g->pick_shape])
        return 0;
    if (g->pick_size > 0 && g->pick_size < 4 && si->size != sizes[g->pick_size])
        return 0;
    const char *f = g->buf;
    if (!f[0])
        return 1;
    if (strncasecmp(si->code, f, strlen(f)) == 0)
        return 1;
    return strlen(f) >= 2 && (ci_contains(si->phon, f) || ci_contains(si->desc, f) ||
                              ci_contains(sign_group_name(si->group), f) || strcasecmp(si->group, f) == 0);
}

/* Orden de la rejilla: por subgrupo de Unicode (A-01, A-02... A-10) y, dentro,
 * en el orden de la lista. */
static int group_cmp(const char *a, const char *b)
{
    if (!a[0] || !b[0])
        return !a[0] - !b[0];
    const char *da = strchr(a, '-'), *db = strchr(b, '-');
    size_t la = da ? (size_t)(da - a) : strlen(a), lb = db ? (size_t)(db - b) : strlen(b);
    int c = strncmp(a, b, la < lb ? la : lb);
    if (c || la != lb)
        return c ? c : (int)la - (int)lb;
    return (da ? atoi(da + 1) : 0) - (db ? atoi(db + 1) : 0);
}

static int pick_order_cmp(const void *x, const void *y)
{
    int i = *(const int *)x, j = *(const int *)y;
    int c = group_cmp(sign_at(i)->group, sign_at(j)->group);
    return c ? c : i - j;
}

/* La lista completa de Gardiner: secciones, filtro y una rejilla de signos que se tocan. */
static void draw_picker(Gui *g, int ww, int y0, int y1)
{
    const SDL_Color black = {20, 20, 20, 255}, grey = {95, 95, 95, 255}, blue = {30, 70, 200, 255};
    int pad = U(10), maxw = ww - 2 * pad;
    SDL_Rect bg = {0, y0, ww, y1 - y0};
    set_rgb(g, 250, 248, 242);
    SDL_RenderFillRect(g->ren, &bg);
    Page *p = cur_page(g);
    const char *cur = p && g->sel >= 0 ? p->g[g->sel].code : "";
    char line[200];
    int y = y0 + pad;
    snprintf(line, sizeof line, T("Lista de Gardiner · signo %d (ahora %s)"), g->sel, cur[0] ? cur : "?");
    y += draw_wrapped(g, g->ui, pad, y, line, black, maxw, 2, 1) + U(4);

    /* filtro: lo que se escribe en «Escribir código» */
    int qh = line_h(g->ui) + U(14);
    SDL_Rect qb = {pad, y, maxw, qh};
    set_rgb(g, 255, 255, 255);
    SDL_RenderFillRect(g->ren, &qb);
    set_rgb(g, 30, 70, 200);
    SDL_RenderDrawRect(g->ren, &qb);
    if (g->buf[0])
        snprintf(line, sizeof line, T("Filtro: %s_"), g->buf);
    else
        snprintf(line, sizeof line, T("Escribe un código, un valor fonético o parte de la descripción…"));
    draw_text(g, g->ui, qb.x + U(8), qb.y + U(7), line, g->buf[0] ? blue : grey, qb.w - U(16));
    add_button(g, qb, A_PICK_FILTER);
    y += qh + U(6);

    char sec[64][4];
    int ns = pick_sections(sec, 64);
    BtnSpec b[70];
    int nb = 0;
    b[nb++] = (BtnSpec){T("Todas"), A_PICK_SEC, g->pick_sec == 0 ? B_ON : B_NORMAL};
    for (int k = 0; k < ns; k++)
        b[nb++] = (BtnSpec){sec[k], A_PICK_SEC + k + 1, g->pick_sec == k + 1 ? B_ON : B_NORMAL};
    b[nb++] = (BtnSpec){T("Cerrar"), A_PICK_CLOSE, B_PRIMARY};
    y += flow_buttons(g, pad, y, maxw, b, nb, 1) + U(4);

    /* forma y tamaño del signo dentro del cuadrado */
    const char *shapes[] = {T("Todas"), T("Alto y estrecho"), T("Bajo y ancho"), T("Cuadrado")};
    const char *sizes[] = {T("Todos"), T("Pequeño"), T("Mediano"), T("Grande")};
    BtnSpec fb[10];
    int nf = 0;
    fb[nf++] = (BtnSpec){T("Forma:"), A_NONE, B_LABEL};
    for (int k = 0; k < 4; k++)
        fb[nf++] = (BtnSpec){shapes[k], A_PICK_SHAPE + k, g->pick_shape == k ? B_ON : B_NORMAL};
    y += flow_buttons(g, pad, y, maxw, fb, nf, 1) + U(4);
    nf = 0;
    fb[nf++] = (BtnSpec){T("Tamaño:"), A_NONE, B_LABEL};
    for (int k = 0; k < 4; k++)
        fb[nf++] = (BtnSpec){sizes[k], A_PICK_SIZE + k, g->pick_size == k ? B_ON : B_NORMAL};
    y += flow_buttons(g, pad, y, maxw, fb, nf, 1) + U(8);

    /* rejilla, agrupada por subgrupos de Unicode (con su nombre como cabecera) */
    const char *only = g->pick_sec > 0 && g->pick_sec <= ns ? sec[g->pick_sec - 1] : NULL;
    int tw = U(74), th = U(46), lh = line_h(g->small), gap = U(5);
    int cols = (maxw + gap) / (tw + gap);
    if (cols < 1)
        cols = 1;
    tw = (maxw - (cols - 1) * gap) / cols;
    int top = y, cellh = th + 2 * lh + U(8), headh = line_h(g->small) + U(10);
    SDL_Rect clip = {0, top, ww, y1 - top};
    SDL_RenderSetClipRect(g->ren, &clip);
    g->bclip = clip;
    g->bclip_on = 1;
    int n = signs_count(), k = 0;
    int *ord = malloc(sizeof(int) * (size_t)(n ? n : 1));
    for (int i = 0; ord && i < n; i++)
        if (pick_match(g, sign_at(i), only))
            ord[k++] = i;
    if (ord)
        qsort(ord, (size_t)k, sizeof(int), pick_order_cmp);
    int cy = top - (int)g->ov_scroll, col = 0;
    const char *prev = NULL;
    for (int j = 0; ord && j < k; j++) {
        const SignInfo *si = sign_at(ord[j]);
        int i = ord[j];
        if (!prev || strcmp(prev, si->group) != 0) {   /* cabecera del subgrupo */
            if (col > 0) {
                cy += cellh + gap;
                col = 0;
            }
            if (prev)
                cy += U(4);
            if (cy + headh >= top && cy <= y1) {
                const char *gn = sign_group_name(si->group);
                char hd[120];
                snprintf(hd, sizeof hd, "%s%s%s", si->group[0] ? si->group : T("Sin grupo"), gn[0] ? " · " : "", gn);
                draw_text(g, g->small, pad, cy + U(4), hd, blue, maxw);
                set_rgb(g, 200, 205, 220);
                SDL_RenderDrawLine(g->ren, pad, cy + headh - U(2), pad + maxw, cy + headh - U(2));
            }
            cy += headh;
            prev = si->group;
        }
        int cx = pad + col * (tw + gap);
        int ry = cy;
        if (++col == cols) {
            col = 0;
            cy += cellh + gap;
        }
        if (ry + cellh < top || ry > y1)
            continue;
        SDL_Rect r = {cx, ry, tw, cellh};
        int now = strcmp(si->code, cur) == 0;
        if (now) set_rgb(g, 222, 232, 250); else set_rgb(g, 255, 255, 255);
        SDL_RenderFillRect(g->ren, &r);
        set_rgb(g, 170, 170, 170);
        SDL_RenderDrawRect(g->ren, &r);
        add_button(g, r, A_PICK + i);
        CacheEntry *h = cached(g, si->code, 'H', black);
        if (h) {
            float k1 = (float)th / (h->h ? h->h : 1), k2 = (float)(tw - U(8)) / (h->w ? h->w : 1);
            float kk = k1 < k2 ? k1 : k2;
            int hw = (int)(h->w * kk), hh = (int)(h->h * kk);
            SDL_Rect d = {r.x + (tw - hw) / 2, r.y + U(4) + (th - hh) / 2, hw, hh};
            SDL_RenderCopy(g->ren, h->t, &h->src, &d);
        }
        int w = text_w(g->small, si->code);
        draw_text(g, g->small, r.x + (w < tw ? (tw - w) / 2 : 2), r.y + U(6) + th, si->code, black, tw - 4);
        if (si->phon[0]) {
            char ph[24];
            snprintf(ph, sizeof ph, "%.23s", si->phon);
            char *semi = strchr(ph, ';');
            if (semi) *semi = 0;
            w = text_w(g->small, ph);
            draw_text(g, g->small, r.x + (w < tw ? (tw - w) / 2 : 2), r.y + U(6) + th + lh, ph, grey, tw - 4);
        }
    }
    free(ord);
    if (col > 0)
        cy += cellh + gap;
    g->bclip_on = 0;
    SDL_RenderSetClipRect(g->ren, NULL);
    int total = cy + (int)g->ov_scroll - top;
    float maxs = (float)(total - (y1 - top) + U(20));
    if (maxs < 0) maxs = 0;
    if (g->ov_scroll > maxs) g->ov_scroll = maxs;
    if (g->ov_scroll < 0) g->ov_scroll = 0;
    if (k == 0)
        draw_text(g, g->ui, pad, top + U(10), T("Ningún signo coincide con el filtro."), grey, maxw);
}


/* Lista de los textos del corpus de OpenGlyph. */
static void draw_corpus_list(Gui *g, int ww, int y0, int y1)
{
    const SDL_Color black = {20, 20, 20, 255}, grey = {95, 95, 95, 255}, blue = {30, 70, 200, 255};
    int pad = U(10), maxw = ww - 2 * pad;
    SDL_Rect bg = {0, y0, ww, y1 - y0};
    set_rgb(g, 250, 248, 242);
    SDL_RenderFillRect(g->ren, &bg);
    static int *ntrad, nt_done;
    int nt = corpus_text_count();
    if (!nt_done) {   /* renglones con traducción de cada texto (una vez) */
        nt_done = 1;
        ntrad = calloc((size_t)(nt ? nt : 1), sizeof(int));
        for (int i = 0; i < corpus_count(); i++) {
            const CorpusLine *c = corpus_line(i);
            if (c->text >= 0 && c->text < nt && c->trad[0])
                ntrad[c->text]++;
        }
    }
    char line[300];
    int y = y0 + pad;
    snprintf(line, sizeof line, T("Textos del corpus de OpenGlyph · %d textos, %d renglones"), nt, corpus_count());
    y += draw_wrapped(g, g->ui, pad, y, line, black, maxw, 2, 1) + U(4);
    int qh = line_h(g->ui) + U(14);
    SDL_Rect qb = {pad, y, maxw, qh};
    set_rgb(g, 255, 255, 255);
    SDL_RenderFillRect(g->ren, &qb);
    set_rgb(g, g->cedit ? 30 : 150, g->cedit ? 70 : 150, g->cedit ? 200 : 150);
    SDL_RenderDrawRect(g->ren, &qb);
    if (g->cfilt[0] || g->cedit)
        snprintf(line, sizeof line, T("Buscar texto: %s%s"), g->cfilt, g->cedit ? "_" : "");
    else
        snprintf(line, sizeof line, T("Toca aquí para buscar un texto por su nombre…"));
    draw_text(g, g->ui, qb.x + U(8), qb.y + U(7), line, g->cfilt[0] || g->cedit ? blue : grey, qb.w - U(16));
    add_button(g, qb, A_CFILTER);
    y += qh + U(6);
    BtnSpec b[] = {{T("Abrir un archivo MdC"), A_OPEN_TEXT, B_PRIMARY}, {T("Cerrar"), A_CORPUS_CLOSE, B_NORMAL}};
    y += flow_buttons(g, pad, y, maxw, g->can_open ? b : b + 1, g->can_open ? 2 : 1, 1) + U(4);
    if (!g->can_open)
        y += draw_wrapped(g, g->small, pad, y, T("Para leer un texto tuyo en MdC (.mdc, .gly o .txt), arrástralo a "
                          "esta ventana o pásalo como argumento."), grey, maxw, 2, 1) + U(4);
    set_rgb(g, 190, 190, 190);
    SDL_RenderDrawLine(g->ren, 0, y, ww, y);
    int top = y + 1, rh = line_h(g->ui) + line_h(g->small) + U(12), k = 0;
    SDL_Rect clip = {0, top, ww, y1 - top};
    SDL_RenderSetClipRect(g->ren, &clip);
    g->bclip = clip;
    g->bclip_on = 1;
    for (int t = 0; t < nt; t++) {
        const char *name = corpus_text_name(t);
        int nl = corpus_text_nlines(t);
        if (nl == 0 || (g->cfilt[0] && !ci_contains(name, g->cfilt)))
            continue;
        int yy = top + U(4) + k * rh - (int)g->ov_scroll;
        k++;
        if (yy + rh < top || yy > y1)
            continue;
        SDL_Rect r = {pad, yy, maxw, rh - U(4)};
        set_rgb(g, 255, 255, 255);
        SDL_RenderFillRect(g->ren, &r);
        set_rgb(g, 215, 212, 204);
        SDL_RenderDrawRect(g->ren, &r);
        add_button(g, r, A_CTEXT + t);
        draw_text(g, g->ui, r.x + U(8), r.y + U(4), name, black, r.w - U(16));
        snprintf(line, sizeof line, T("%d renglones%s"), nl, "");
        if (ntrad && ntrad[t])
            snprintf(line, sizeof line, T("%d renglones · %d con traducción"), nl, ntrad[t]);
        draw_text(g, g->small, r.x + U(8), r.y + U(4) + line_h(g->ui), line, grey, r.w - U(16));
    }
    g->bclip_on = 0;
    SDL_RenderSetClipRect(g->ren, NULL);
    float maxs = (float)(k * rh - (y1 - top) + U(20));
    if (maxs < 0) maxs = 0;
    if (g->ov_scroll > maxs) g->ov_scroll = maxs;
    if (g->ov_scroll < 0) g->ov_scroll = 0;
    if (k == 0)
        draw_text(g, g->ui, pad, top + U(10), T("Ningún texto coincide."), grey, maxw);
}

/* Un renglón del lector; devuelve su alto. */
static int reader_line(Gui *g, int i, int x, int y, int maxw, int draw)
{
    RLine *l = &g->rl[i];
    if (!draw && l->hc > 0 && l->hw == maxw && l->hwords == g->rwords)
        return l->hc;
    const SDL_Color black = {20, 20, 20, 255}, grey = {110, 110, 110, 255}, blue = {30, 70, 200, 255},
                    brown = {120, 60, 10, 255};
    int numw = U(46), sh = U(38), gap = g->gram ? U(9) : U(4), yy = y + U(10);
    char num[16];
    snprintf(num, sizeof num, "%d", i + 1);
    int x0 = x + numw, cx = x0, rows = 1;
    SDL_Rect *rc = draw && l->n ? malloc(sizeof(SDL_Rect) * (size_t)l->n) : NULL;
    for (int k = 0; k < l->n; k++) {
        int id = l->s[k], w;
        CacheEntry *e = id >= 0 ? cached(g, sign_code(id), 'H', black) : NULL;
        int hh = sh;
        if (e) {
            float kk = (float)sh / (e->h > 0 ? e->h : 1);
            if (e->w * kk > 1.6f * sh)
                kk = 1.6f * sh / e->w;
            w = (int)(e->w * kk);
            hh = (int)(e->h * kk);
        } else {
            w = text_w(g->ui, "?") + U(6);
        }
        if (cx > x0 && cx + w > x + maxw) {
            cx = x0;
            yy += sh + gap;
            rows++;
        }
        if (draw) {
            SDL_Rect cell = {cx - 1, yy - 1, w + 2, sh + 2};
            if (rq_has(g, i, k)) {
                set_rgb(g, 200, 220, 255);
                SDL_RenderFillRect(g->ren, &cell);
            }
            if (e) {
                SDL_Rect d = {cx, yy + (sh - hh), w, hh};
                SDL_RenderCopy(g->ren, e->t, &e->src, &d);
            } else {
                draw_text(g, g->ui, cx + U(3), yy + (sh - line_h(g->ui)) / 2, "?", (SDL_Color){200, 30, 30, 255}, 0);
            }
            if (k < 1024)
                add_button(g, cell, A_RSIGN + i * 1024 + k);
            if (rc)
                rc[k] = (SDL_Rect){cx, yy + (e ? sh - hh : 0), w, e ? hh : sh};
        }
        cx += w + gap;
    }
    if (rc) {   /* frases y verbos */
        mark_grammar(g, l->s, l->n, rc, NULL, 0, 0);
        free(rc);
    }
    if (draw) {
        SDL_Rect nr = {x, y + U(6), numw - U(8), sh};
        draw_button(g, nr, num, B_LABEL);
        add_button(g, nr, A_RLINE + i);
    }
    yy += (l->n ? sh : 0) + U(4);
    int tw = maxw - numw;
    if (g->rwords && dict_loaded() && l->n > 0) {
        DictWord w[256];
        int nw = dict_read(l->s, l->n, w, 256);
        char txt[1200] = "";
        for (int k = 0; k < nw && strlen(txt) < 1000; k++) {
            char u[256];
            translit_unicode(dict_entry(w[k].entry)->tr, u, sizeof u);
            strcat(txt, k ? " · " : T("Palabras: "));
            strncat(txt, u, sizeof txt - strlen(txt) - 1);
        }
        if (txt[0])
            yy += draw_wrapped(g, g->small, x0, yy, txt, brown, tw, 3, draw) + U(2);
    }
    if (l->mdc && l->mdc[0])
        yy += draw_wrapped(g, g->small, x0, yy, l->mdc, grey, tw, 3, draw) + U(2);
    if (l->tr && l->tr[0]) {
        char u[1200];
        translit_unicode(l->tr, u, sizeof u);
        yy += draw_wrapped(g, g->ui, x0, yy, u, blue, tw, 3, draw) + U(2);
    }
    if (l->trad && l->trad[0])
        yy += draw_wrapped(g, g->small, x0, yy, l->trad, black, tw, 6, draw) + U(2);
    int h = yy - y + U(8);
    if (h < sh + U(16))   /* que el número del renglón no se monte en el siguiente */
        h = sh + U(16);
    (void)rows;
    if (!draw) {
        l->hc = h;
        l->hw = maxw;
        l->hwords = g->rwords;
    }
    return h;
}

/* Lector de un texto: renglón a renglón, con los signos que se tocan para buscarlos. */
static void draw_reader(Gui *g, int ww, int y0, int y1)
{
    const SDL_Color black = {20, 20, 20, 255}, grey = {95, 95, 95, 255};
    int pad = U(10), maxw = ww - 2 * pad;
    SDL_Rect bg = {0, y0, ww, y1 - y0};
    set_rgb(g, 250, 248, 242);
    SDL_RenderFillRect(g->ren, &bg);
    char line[400];
    int y = y0 + pad;
    y += draw_wrapped(g, g->ui, pad, y, g->rtitle, black, maxw, 2, 1) + U(2);
    if (g->rtext >= 0)
        snprintf(line, sizeof line, T("Corpus de OpenGlyph · %d renglones"), g->nrl);
    else
        snprintf(line, sizeof line, T("Texto en MdC · %d renglones%s"), g->nrl,
                 g->runk ? T(" · los códigos que no se reconocen salen como ?") : "");
    y += draw_wrapped(g, g->small, pad, y, line, grey, maxw, 2, 1) + U(4);
    BtnSpec b[5];
    int nb = 0;
    if (g->rtext >= 0)
        b[nb++] = (BtnSpec){T("< Textos"), A_READ_BACK, B_NORMAL};
    if (dict_loaded())
        b[nb++] = (BtnSpec){T("Palabras"), A_RWORDS, g->rwords ? B_ON : B_NORMAL};
    if (g->o->font && g->nrl > 0)   /* Zona, Rodear, traducciones, plantilla... como en una página */
        b[nb++] = (BtnSpec){T("Abrir como página"), A_READ_PAGE, B_PRIMARY};
    b[nb++] = (BtnSpec){T("Cerrar"), A_CORPUS_CLOSE, B_NORMAL};
    y += flow_buttons(g, pad, y, maxw, b, nb, 1) + U(6);

    /* barra de búsqueda con los signos elegidos */
    if (g->nrq > 0) {
        int ids[MAXSEL], bh = U(44);
        for (int i = 0; i < g->nrq; i++)
            ids[i] = g->rl[g->rq_line[i]].s[g->rq_pos[i]];
        SDL_Rect box = {pad, y, maxw, bh};
        set_rgb(g, 255, 255, 255);
        SDL_RenderFillRect(g->ren, &box);
        set_rgb(g, 120, 140, 190);
        SDL_RenderDrawRect(g->ren, &box);
        char codes[MAXSEL * (CODE_LEN + 1)] = "";
        for (int i = 0; i < g->nrq; i++) {
            strcat(codes, i ? " " : "");
            strcat(codes, sign_code(ids[i]));
        }
        int w = draw_signs(g, box.x + U(8), box.y + U(6), bh - U(12), ids, g->nrq, maxw / 2, 1);
        draw_text(g, g->small, box.x + U(18) + w, box.y + (bh - line_h(g->small)) / 2, codes, grey,
                  maxw - w - U(26));
        y += bh + U(6);
        char lbl[48];
        snprintf(lbl, sizeof lbl, g->nrq > 1 ? T("Buscar %d signos") : T("Buscar en el diccionario"), g->nrq);
        BtnSpec q[] = {{lbl, A_RQ_SEARCH, B_PRIMARY}, {T("Quitar el último"), A_RQ_BACK, B_NORMAL},
                       {T("Limpiar"), A_RQ_CLEAR, B_NORMAL}};
        y += flow_buttons(g, pad, y, maxw, q, dict_loaded() ? 3 : 2, 1) + U(6);
    } else {
        y += draw_wrapped(g, g->small, pad, y,
                          g->gram ? T("Toca signos para buscarlos en el diccionario, o el número de un renglón para "
                                    "elegirlo entero. En rojo: barra = inicio de frase, círculo = verbo (aproximado).")
                                  : T("Toca signos para buscarlos en el diccionario, o el número de un renglón para "
                                    "elegirlo entero."), grey, maxw, 3, 1) + U(6);
    }
    set_rgb(g, 190, 190, 190);
    SDL_RenderDrawLine(g->ren, 0, y, ww, y);
    int top = y + 1;

    /* alturas (guardadas) para desplazarse y saltar a un renglón */
    int total = 0, goto_y = -1;
    for (int i = 0; i < g->nrl; i++) {
        if (i == g->rgoto)
            goto_y = total;
        total += reader_line(g, i, pad, 0, maxw, 0);
    }
    if (goto_y >= 0) {
        g->ov_scroll = (float)goto_y;
        g->rgoto = -1;
    }
    float maxs = (float)(total - (y1 - top) + U(20));
    if (maxs < 0) maxs = 0;
    if (g->ov_scroll > maxs) g->ov_scroll = maxs;
    if (g->ov_scroll < 0) g->ov_scroll = 0;
    SDL_Rect clip = {0, top, ww, y1 - top};
    SDL_RenderSetClipRect(g->ren, &clip);
    g->bclip = clip;
    g->bclip_on = 1;
    int yy = top - (int)g->ov_scroll;
    for (int i = 0; i < g->nrl && yy < y1; i++) {
        int h = g->rl[i].hc;
        if (yy + h > top) {
            reader_line(g, i, pad, yy, maxw, 1);
            set_rgb(g, 225, 222, 214);
            SDL_RenderDrawLine(g->ren, pad, yy + h - U(3), ww - pad, yy + h - U(3));
        }
        yy += h;
    }
    g->bclip_on = 0;
    SDL_RenderSetClipRect(g->ren, NULL);
    if (g->nrl == 0)
        draw_text(g, g->ui, pad, top + U(10), T("El texto está vacío."), grey, maxw);
}

static void draw_overlay(Gui *g, int ww, int y0, int y1)
{
    if (g->picker) {
        draw_picker(g, ww, y0, y1);
        return;
    }
    if (g->corpus_ui && !g->dict_on_top) {
        if (g->corpus_ui == 1)
            draw_corpus_list(g, ww, y0, y1);
        else
            draw_reader(g, ww, y0, y1);
        return;
    }
    const SDL_Color black = {20, 20, 20, 255}, grey = {95, 95, 95, 255}, blue = {30, 70, 200, 255},
                    brown = {120, 60, 10, 255};
    int pad = U(10), maxw = ww - 2 * pad;
    SDL_Rect bg = {0, y0, ww, y1 - y0};
    set_rgb(g, 250, 248, 242);
    SDL_RenderFillRect(g->ren, &bg);

    /* cabecera: consulta y botones */
    char line[400];
    snprintf(line, sizeof line, T("Buscar: %s%s"), g->query, g->sedit ? "_" : "");
    int y = y0 + pad;
    int qh = line_h(g->ui) + U(14);
    if (g->q_from_sel && !g->sedit && qh < U(48))
        qh = U(48);
    SDL_Rect qb = {pad, y, maxw, qh};
    set_rgb(g, 255, 255, 255);
    SDL_RenderFillRect(g->ren, &qb);
    set_rgb(g, g->sedit ? 30 : 150, g->sedit ? 70 : 150, g->sedit ? 200 : 150);
    SDL_RenderDrawRect(g->ren, &qb);
    if (g->q_from_sel && !g->sedit) {   /* la consulta son signos de la página: se dibujan */
        int ids[MAXSEL], ni = 0, s[MAXSEL], n = selection(g, s, MAXSEL);
        Page *p = cur_page(g);
        for (int i = 0; p && i < n; i++) {
            int id = p->g[s[i]].code[0] ? sign_id_find(p->g[s[i]].code) : -1;
            if (id >= 0)
                ids[ni++] = id;
        }
        int w = draw_signs(g, qb.x + U(8), qb.y + U(4), qh - U(8), ids, ni, qb.w / 2, 1);
        draw_text(g, g->small, qb.x + U(16) + w, qb.y + (qh - line_h(g->small)) / 2, g->query, grey,
                  qb.w - w - U(24));
    } else {
        draw_text(g, g->ui, qb.x + U(8), qb.y + U(7), line, blue, qb.w - U(16));
    }
    add_button(g, qb, A_DICT_EDIT);
    y += qh + U(6);
    BtnSpec b[] = {{T("Buscar"), A_DICT_GO, B_PRIMARY}, {T("Cerrar"), A_DICT_CLOSE, B_NORMAL},
                   {T("Quitar el último signo"), A_SEL_BACK, B_NORMAL}};
    y += flow_buttons(g, pad, y, maxw, b, g->q_from_sel > 1 && !g->sedit ? 3 : 2, 1) + U(6);
    if (g->hits_inside)
        snprintf(line, sizeof line, T("Ninguna palabra tiene exactamente estos %d signos. Estas %d palabras están "
                 "dentro de lo rodeado: toca una para quedarte sólo con sus signos."), g->q_from_sel, g->nhits);
    else if (g->q_from_sel)
        snprintf(line, sizeof line, T("%d resultados. Toca una palabra de %d signos para aplicarla a la selección."),
                 g->ntotal, g->q_from_sel);
    else if (g->query[0])
        snprintf(line, sizeof line, T("%d resultados%s"), g->ntotal, g->ntotal > g->nhits ? T(" (se muestran los primeros)") : "");
    else
        snprintf(line, sizeof line, T("Escribe códigos Gardiner o MdC (G17 D21, nfr-f:r; ? = cualquier signo), "
                 "una transliteración (nfr, Htp) o una palabra de la traducción (horizon)."));
    y += draw_wrapped(g, g->small, pad, y, line, grey, maxw, 3, 1) + U(6);
    set_rgb(g, 190, 190, 190);
    SDL_RenderDrawLine(g->ren, 0, y, ww, y);
    int top = y + 1;

    /* resultados con desplazamiento */
    SDL_Rect clip = {0, top, ww, y1 - top};
    SDL_RenderSetClipRect(g->ren, &clip);
    int sh = U(34), sl = line_h(g->small), uh = line_h(g->ui);
    int total_h = 0;
    for (int pass = 0; pass < 2; pass++) {   /* 0: medir, 1: dibujar */
        if (pass == 1) {
            float maxs = (float)(total_h - (y1 - top) + U(20));
            if (g->ov_scroll > maxs) g->ov_scroll = maxs;
            if (g->ov_scroll < 0) g->ov_scroll = 0;
        }
        int yy = top + U(6) - (pass ? (int)g->ov_scroll : 0), last = -1;
        for (int i = 0; i < g->nhits; i++) {
            DictHit *h = &g->hits[i];
            int vis = pass && yy < y1 && yy + 4 * sl + sh > top;
            if (h->kind != last) {
                if (vis)
                    draw_text(g, g->ui, pad, yy, h->kind == 0 ? T("Diccionario de OpenGlyph") : T("Corpus de OpenGlyph"), brown, maxw);
                yy += uh + U(4);
                last = h->kind;
            }
            int y_start = yy;
            char u[600];
            if (h->kind == 0) {
                const DictEntry *e = dict_entry(h->idx);
                int wsig = draw_signs(g, pad, yy, sh, e->s, e->n, maxw / 2, vis);
                translit_unicode(e->tr, u, sizeof u);
                if (vis)
                    draw_text(g, g->ui, pad + wsig + U(10), yy + sh - uh, u[0] ? u : "—", blue, maxw - wsig - U(10));
                yy += sh + U(4);
                char t[600];
                snprintf(t, sizeof t, "%s%s", e->trad[0] ? e->trad : T("(sin traducción)"),
                         e->freq ? "" : "");
                yy += draw_wrapped(g, g->small, pad + U(6), yy, t, black, maxw - U(6), 2, vis);
                if (e->freq) {
                    snprintf(t, sizeof t, T("%d apariciones en el corpus"), e->freq);
                    yy += draw_wrapped(g, g->small, pad + U(6), yy, t, grey, maxw - U(6), 1, vis);
                }
                if (pass && g->q_from_sel == e->n) {
                    SDL_Rect r = {0, y_start - U(3), ww, yy - y_start + U(6)};
                    if (r.y + r.h > top && r.y < y1)
                        add_button(g, r, A_HIT + i);
                }
            } else {
                const CorpusLine *c = corpus_line(h->idx);
                snprintf(u, sizeof u, T("%s, renglón %d"), corpus_text_name(c->text), c->line);
                yy += draw_wrapped(g, g->small, pad, yy, u, grey, maxw, 1, vis) + U(2);
                /* los signos alrededor de la coincidencia */
                int from = h->pos > 3 ? h->pos - 3 : 0, cnt = c->n - from;
                draw_signs(g, pad, yy, sh, c->s + from, cnt, maxw, vis);
                yy += sh + U(4);
                if (c->tr[0]) {
                    translit_unicode(c->tr, u, sizeof u);
                    yy += draw_wrapped(g, g->small, pad + U(6), yy, u, blue, maxw - U(6), 2, vis);
                }
                if (c->trad[0])
                    yy += draw_wrapped(g, g->small, pad + U(6), yy, c->trad, black, maxw - U(6), 2, vis);
                if (pass) {   /* tocar el renglón abre el texto */
                    SDL_Rect r = {0, y_start - U(3), ww, yy - y_start + U(6)};
                    if (r.y + r.h > top && r.y < y1)
                        add_button(g, r, A_HIT + i);
                }
            }
            yy += U(10);
            if (vis) {
                set_rgb(g, 225, 222, 214);
                SDL_RenderDrawLine(g->ren, pad, yy - U(5), ww - pad, yy - U(5));
            }
        }
        total_h = yy - (top + U(6)) + (pass ? (int)g->ov_scroll : 0);
    }
    SDL_RenderSetClipRect(g->ren, NULL);
}

static void render(Gui *g, const char *busy)
{
    int ww, wh;
    measure(g, &ww, &wh);
    g->nbtn = 0;
    if (g->ncache > NCACHE - 512) {   /* la lista completa llena la caché: se vacía entre fotogramas */
        for (int i = 0; i < g->ncache; i++)
            SDL_DestroyTexture(g->cache[i].t);
        g->ncache = 0;
    }
    SDL_SetRenderDrawColor(g->ren, 70, 70, 74, 255);
    SDL_RenderClear(g->ren);

    int y0 = g->top_h, y1 = wh - g->panel_h;
    if (has_doc(g) && g->tex)
        draw_page(g, ww, y0, y1);
    else if (!busy)
        draw_empty(g, ww, y0, y1);

    if (g->overlay)
        draw_overlay(g, ww, y0, wh);
    else if (g->o->capture) {   /* foto de la pantalla: qué hacer */
        const char *msg = g->status[0] ? g->status : g->mobile
            ? T("Rodea con el dedo los jeroglíficos que quieras buscar en el diccionario. Atrás: salir.")
            : T("Rodea con el ratón los jeroglíficos que quieras buscar en el diccionario. Esc: salir.");
        int maxw = (ww < U(900) ? ww : U(900)) - U(40), tw = text_w(g->ui, msg);
        if (tw > maxw) tw = maxw;
        int th = draw_wrapped(g, g->ui, 0, 0, msg, (SDL_Color){0, 0, 0, 0}, tw, 4, 0);
        SDL_Rect r = {(ww - tw) / 2 - U(16), U(14), tw + U(32), th + U(20)};
        SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(g->ren, 28, 52, 96, 230);
        SDL_RenderFillRect(g->ren, &r);
        SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_NONE);
        const SDL_Color white = {255, 255, 255, 255};
        draw_wrapped(g, g->ui, r.x + U(16), r.y + U(10), msg, white, tw, 4, 1);
    }
    toolbar(g, ww, 1);
    if (g->panel_h > 0) {
        SDL_Rect pr = {0, y1, ww, g->panel_h};
        set_rgb(g, 236, 234, 228);
        SDL_RenderFillRect(g->ren, &pr);
        set_rgb(g, 150, 150, 150);
        SDL_RenderDrawLine(g->ren, 0, y1, ww, y1);
        SDL_RenderSetClipRect(g->ren, &pr);
        g->bclip = pr;
        g->bclip_on = 1;
        panel(g, ww, y1 - (int)g->pscroll, 1);
        g->bclip_on = 0;
        SDL_RenderSetClipRect(g->ren, NULL);
        if (g->panel_full > g->panel_h) {   /* barra de desplazamiento */
            int th = g->panel_h * g->panel_h / g->panel_full;
            int ty = y1 + (int)((g->panel_h - th) * g->pscroll / (g->panel_full - g->panel_h));
            SDL_Rect sb = {ww - U(5), ty, U(4), th};
            set_rgb(g, 150, 150, 150);
            SDL_RenderFillRect(g->ren, &sb);
        }
    }
    if (g->editing && !g->picker)
        draw_editor(g, ww, y0);

    if (busy) {   /* aviso mientras se trabaja (el bucle de eventos está parado) */
        int tw = text_w(g->ui, busy), bw = tw + U(40), bh = line_h(g->ui) + U(30);
        if (bw > ww - U(20)) bw = ww - U(20);
        SDL_Rect r = {(ww - bw) / 2, (y0 + y1 - bh) / 2, bw, bh};
        set_rgb(g, 30, 30, 34);
        SDL_RenderFillRect(g->ren, &r);
        const SDL_Color white = {255, 255, 255, 255};
        draw_text(g, g->ui, r.x + U(20), r.y + U(15), busy, white, bw - U(40));
    }
    SDL_RenderPresent(g->ren);
}

static void screenshot(Gui *g, const char *path)
{
    int ww, wh;
    SDL_GetRendererOutputSize(g->ren, &ww, &wh);
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, ww, wh, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!s)
        return;
    if (SDL_RenderReadPixels(g->ren, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) == 0)
        IMG_SavePNG(s, path);
    SDL_FreeSurface(s);
}

int gui_run(Doc *doc, Options *o, TemplateSet *ts)
{
    static Gui gs;   /* la caché es grande */
    Gui *g = &gs;
    memset(g, 0, sizeof *g);
    g->doc = doc;
    g->o = o;
    g->ts = ts;
    g->learn = 1;
    g->sel = -1;
    g->running = 1;
    g->gram = 1;
    g->mobile = platform_is_mobile();
    g->can_open = platform_can_open();
    g->ratio = 1.0f;
    gui_event_type();

    int W = 1280, H = 920;
    const char *ven = getenv("HIEROOCR_VENTANA");   /* p. ej. 1080x2200, para probar */
    if (ven)
        sscanf(ven, "%dx%d", &W, &H);
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait PortraitUpsideDown LandscapeLeft LandscapeRight");
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    if (o->capture)   /* foto de la pantalla: encima de todo y del mismo tamaño */
        g->win = SDL_CreateWindow("HieroOCR", o->cap_rect[0], o->cap_rect[1], o->cap_rect[2], o->cap_rect[3],
                                  SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP
#ifdef __APPLE__
                                  | SDL_WINDOW_ALLOW_HIGHDPI
#endif
                                  );
    else
    g->win = SDL_CreateWindow(T("hieroocr — OCR de jeroglíficos a MdC"), SDL_WINDOWPOS_CENTERED,
                             SDL_WINDOWPOS_CENTERED, W, H, SDL_WINDOW_RESIZABLE
#ifdef __APPLE__
                             | SDL_WINDOW_ALLOW_HIGHDPI   /* Retina: se dibuja en píxeles */
#endif
                             );
    if (!g->win) {
        fprintf(stderr, "No se puede crear la ventana: %s\n", SDL_GetError());
        return 1;
    }
    g->ren = SDL_CreateRenderer(g->win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!g->ren)
        g->ren = SDL_CreateRenderer(g->win, -1, SDL_RENDERER_SOFTWARE);
    if (!g->ren) {
        fprintf(stderr, "No se puede crear el renderizador: %s\n", SDL_GetError());
        SDL_DestroyWindow(g->win);
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_StopTextInput();

    {
        int pw, ph, lw, lh;
        SDL_GetRendererOutputSize(g->ren, &pw, &ph);
        SDL_GetWindowSize(g->win, &lw, &lh);
        if (lw > 0 && pw > lw)
            g->ratio = (float)pw / lw;
    }
    g->u = ui_scale() * g->ratio;
    g->ui = open_ui_font(U(16));
    g->small = open_ui_font(U(13));
    if (!g->ui || !g->small)
        fprintf(stderr, "Aviso: no se encontró una fuente para la interfaz (define HIEROOCR_UI_FONT).\n");
    if (o->font)
        g->hiero = TTF_OpenFont(o->font, U(44));
    if (o->font_ext)
        g->hiero_ext = TTF_OpenFont(o->font_ext, U(44));

    if (has_doc(g) && load_page(g, 0) != 0)
        fprintf(stderr, "No se puede cargar la primera página.\n");
    if (o->capture) {
        g->lasso = 1;   /* se empieza rodeando */
        g->status[0] = 0;
        SDL_RaiseWindow(g->win);
    }
    if (o->open_text)   /* hieroocr -g texto.mdc */
        reader_open_file(g, o->open_text);
#if !defined(__ANDROID__) && !HIERO_IOS
    if (o->screenshot && getenv("HIEROOCR_PRUEBA_MODELO") && !strcmp(getenv("HIEROOCR_PRUEBA_MODELO"), "-"))
        do_action(g, A_MODEL_RESET);   /* prueba: «Volver al modelo original» */
    else if (o->screenshot && getenv("HIEROOCR_PRUEBA_MODELO")) {   /* prueba: soltar un .hmod en la ventana */
        SDL_Event de;
        SDL_zero(de);
        de.type = SDL_DROPFILE;
        de.drop.file = SDL_strdup(getenv("HIEROOCR_PRUEBA_MODELO"));
        if (SDL_PushEvent(&de) != 1)
            SDL_free(de.drop.file);
    }
#endif

    while (g->running) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 100)) {
            do
                handle_event_hist(g, &e);
            while (g->running && SDL_PollEvent(&e));
        }
        if (!g->running)
            break;
        if (o->capture && !g->mobile && g->overlay && !g->cap_panel) {
            /* el diccionario, en una columna al lado contrario de lo rodeado: se vuelve a
             * ver la pantalla de verdad (el PDF) y la foto congelada desaparece */
            g->cap_panel = 1;
            int mx = 0, lw, lh;
            SDL_GetMouseState(&mx, NULL);
            SDL_GetWindowSize(g->win, &lw, &lh);
            int pw = lw * 2 / 5;
            if (pw < 420) pw = lw < 420 ? lw : 420;
            if (pw > 720) pw = 720;
            int px = o->cap_rect[0] + (mx < lw / 2 ? lw - pw : 0);
            SDL_SetWindowSize(g->win, pw, lh);
            SDL_SetWindowPosition(g->win, px, o->cap_rect[1]);
            if (g->tex) {
                SDL_DestroyTexture(g->tex);
                g->tex = NULL;
            }
        }
        if (o->screenshot && has_doc(g) && g->sel < 0 && !getenv("HIEROOCR_SIN_SELECCION")) {
            g->sel = next_glyph(cur_page(g), 0, 1);   /* modo de prueba: zoom sobre el primer renglón */
            const char *z = getenv("HIEROOCR_ZOOM");
            if (z && g->sel >= 0) {
                Glyph *s0 = &cur_page(g)->g[g->sel];
                measure(g, &W, &H);
                g->scale = (float)atof(z);
                g->offx = U(20) - s0->r.x0 * g->scale;
                g->offy = g->top_h + U(40) - s0->r.y0 * g->scale;
            }
        }
        if (o->screenshot && cur_page(g) && cur_page(g)->processed) {   /* prueba de «Marcar signo» */
            static int marcar_hecho;
            const char *mz = getenv("HIEROOCR_PRUEBA_MARCAR");   /* «x0,y0,x1,y1» en la página */
            int a0, b0, a1, b1;
            if (mz && !marcar_hecho && sscanf(mz, "%d,%d,%d,%d", &a0, &b0, &a1, &b1) == 4) {
                marcar_hecho = 1;
                do_action(g, A_MARK);
                mark_sign(g, (int)(g->offx + a0 * g->scale), (int)(g->offy + b0 * g->scale),
                          (int)(g->offx + a1 * g->scale), (int)(g->offy + b1 * g->scale));
                const char *mc = getenv("HIEROOCR_PRUEBA_MARCAR_CODIGO");
                if (mc && g->editing) {
                    snprintf(g->buf, sizeof g->buf, "%s", mc);
                    finish_edit(g, 1);
                }
            }
        }
        if (o->screenshot && cur_page(g) && cur_page(g)->processed) {   /* prueba de «Rodear» */
            static int rodear_hecho;
            const char *rz = getenv("HIEROOCR_PRUEBA_RODEAR");   /* «cx,cy,rx,ry» en pantalla */
            float cx, cy, rx, ry;
            if (rz && !rodear_hecho && sscanf(rz, "%f,%f,%f,%f", &cx, &cy, &rx, &ry) == 4) {
                rodear_hecho = 1;
                do_action(g, A_LASSO);
                g->ldrag = 1;
                g->nlp = 0;
                for (int k = 0; k < 60; k++) {   /* un círculo a mano: algo irregular y sin cerrar del todo */
                    float a = 0.3f + k * 6.0f / 60, w = 1.0f + 0.08f * sinf(k * 0.9f);
                    lasso_add(g, cx + rx * w * cosf(a), cy + ry * w * sinf(a));
                }
                if (getenv("HIEROOCR_PRUEBA_RODEAR_FIN"))
                    finish_lasso(g);
            }
        }
        if (o->screenshot) {   /* modo de prueba de los textos: lista, lector y búsqueda */
            static int textos_hecho;
            const char *tl = getenv("HIEROOCR_PRUEBA_TEXTOS"), *tt = getenv("HIEROOCR_PRUEBA_TEXTO");
            const char *tq = getenv("HIEROOCR_PRUEBA_TEXTO_BUSCAR");
            if (!textos_hecho && (tl || tt || tq || o->open_text)) {
                textos_hecho = 1;
                if (tl) {
                    corpus_list_open(g);
                    snprintf(g->cfilt, sizeof g->cfilt, "%s", tl[0] == '-' ? "" : tl);
                }
                if (tt)
                    reader_open_corpus(g, atoi(tt), -1);
                if (getenv("HIEROOCR_PRUEBA_TEXTO_PAGINA"))   /* «Abrir como página» */
                    reader_to_page(g);
                if (getenv("HIEROOCR_PRUEBA_PALABRAS"))
                    g->rwords = 1;
                if (tq && g->nrl > 0) {   /* «L,K,N»: N signos del renglón L desde el K */
                    int L = 0, K = 0, N = 2;
                    sscanf(tq, "%d,%d,%d", &L, &K, &N);
                    for (int k = K; k < K + N && L < g->nrl && k < g->rl[L].n; k++)
                        rq_toggle(g, L, k);
                    if (getenv("HIEROOCR_PRUEBA_TEXTO_DICC"))
                        rq_search(g);
                }
            }
        }
        if (o->screenshot) {   /* modo de prueba del buscador y de la selección múltiple */
            const char *ns = getenv("HIEROOCR_PRUEBA_SELECCION"), *q = getenv("HIEROOCR_PRUEBA_BUSCAR");
            if ((ns || getenv("HIEROOCR_PRUEBA_TRADUCCION")) && g->sel < 0 && cur_page(g) && cur_page(g)->processed)
                g->sel = next_glyph(cur_page(g), 0, 1);   /* sin selección: el primer signo */
            if (ns && g->sel >= 0 && g->nmsel <= 1) {
                g->nmsel = 0;
                g->msel[g->nmsel++] = g->sel;
                for (int k = 1; k < atoi(ns); k++) {
                    int nx = next_in_line(g);
                    if (nx >= 0) {
                        int keep = g->sel;
                        sel_add(g, nx);
                        g->sel = keep;
                    }
                }
            }
            static int toda_hecha;   /* «Zona» y «Toda la página» en una página sin reconocer */
            if (getenv("HIEROOCR_PRUEBA_TODA") && !toda_hecha && cur_page(g) && !cur_page(g)->processed) {
                toda_hecha = 1;
                do_action(g, A_ZONE);
                do_action(g, A_ZONE_ALL);
            }
            const char *zp = getenv("HIEROOCR_PRUEBA_ZONA");
            static int zona_hecha;
            if (zp && !zona_hecha && g->sel >= 0) {   /* como si se marcara una zona con un signo seleccionado */
                zona_hecha = 1;
                do_action(g, A_ZONE);
                if (sscanf(zp, "%d,%d,%d,%d", &g->zx0, &g->zy0, &g->zx1, &g->zy1) == 4)
                    finish_zone(g);
            }
            static int otras_hechas;
            if (!otras_hechas && g->sel >= 0 && getenv("HIEROOCR_PRUEBA_REPROCESAR")) {
                otras_hechas = 1;   /* Sentido y Texto también vuelven a reconocer la página */
                g->multi = 1;
                sel_add(g, next_glyph(cur_page(g), g->sel, 1));
                do_action(g, A_DIR);
                g->sel = next_glyph(cur_page(g), 0, 1);
                sel_add(g, next_glyph(cur_page(g), g->sel, 1));
                do_action(g, A_LAYOUT);
            }
            const char *pk = getenv("HIEROOCR_PRUEBA_LISTA");
            static int lista_hecha;
            if (pk && !lista_hecha && g->sel >= 0) {
                lista_hecha = 1;
                do_action(g, A_PICK_OPEN);
                snprintf(g->buf, sizeof g->buf, "%s", pk[0] == '-' ? "" : pk);
                const char *ev;   /* filtros: HIEROOCR_PRUEBA_LISTA_FILTROS=sección,forma,tamaño */
                if ((ev = getenv("HIEROOCR_PRUEBA_LISTA_FILTROS"))) {
                    int fs = 0, ff = 0, ft = 0;
                    sscanf(ev, "%d,%d,%d", &fs, &ff, &ft);
                    do_action(g, A_PICK_SEC + fs);
                    do_action(g, A_PICK_SHAPE + ff);
                    do_action(g, A_PICK_SIZE + ft);
                }
                if ((ev = getenv("HIEROOCR_PRUEBA_LISTA_DESPLAZAR")))
                    g->ov_scroll = (float)atof(ev);
            }
            const char *pe = getenv("HIEROOCR_PRUEBA_LISTA_ELEGIR");
            static int elegido;
            if (pe && lista_hecha && !elegido) {
                elegido = 1;
                for (int i = 0; i < signs_count(); i++)
                    if (strcmp(sign_at(i)->code, pe) == 0)
                        do_action(g, A_PICK + i);
            }
            if (getenv("HIEROOCR_PRUEBA_PALABRAS"))
                g->words = 1;
            if (getenv("HIEROOCR_PRUEBA_VARIOS"))
                g->multi = 1;
            if (q && !g->overlay) {
                if (strcmp(q, "seleccion") == 0) {
                    open_search(g, 1);
                } else {
                    open_search(g, 0);
                    snprintf(g->query, sizeof g->query, "%s", q);
                    run_query(g);
                    g->sedit = 0;
                }
            }
            static int trad_hecha;   /* elegir la primera palabra que encaja: se escribe en la página */
            const char *tp = getenv("HIEROOCR_PRUEBA_TRADUCCION");
            if (tp && !trad_hecha && g->sel >= 0) {   /* p. ej. "M17 N35": esos códigos en la selección */
                trad_hecha = 1;
                int s[MAXSEL], n = selection(g, s, MAXSEL), k = 0;
                char cp[128], *sv = NULL;
                snprintf(cp, sizeof cp, "%s", tp);
                for (char *t = strtok_r(cp, " ", &sv); t && k < n; t = strtok_r(NULL, " ", &sv))
                    snprintf(cur_page(g)->g[s[k++]].code, CODE_LEN, "%s", t);
                open_search(g, 1);
                for (int i = 0; i < g->nhits; i++)
                    if (g->hits[i].kind == 0 && dict_entry(g->hits[i].idx)->n == g->q_from_sel) {
                        apply_hit(g, i);
                        break;
                    }
            }
            const char *pa = getenv("HIEROOCR_PRUEBA_ACCIONES");   /* «borrar,deshacer,rehacer,...» */
            static int acciones_hechas;
            if (pa && !acciones_hechas && cur_page(g) && cur_page(g)->processed) {
                acciones_hechas = 1;
                static const struct { const char *n; int a; } tab[] = {
                    {"borrar", A_DELETE}, {"unir", A_MERGE}, {"deshacer", A_UNDO}, {"rehacer", A_REDO},
                    {"quitar-zona", A_ZONE_DEL}, {"toda", A_ZONE_ALL}, {"sentido", A_DIR},
                    {"quitar-traduccion", A_ANNOT_DEL}, {"plantilla", A_TEMPLATE_HTML}, {"plantilla-pdf", A_TEMPLATE_PDF},
                    {"candidato", A_CAND + 1}};
                char cp[512], *sv = NULL;
                snprintf(cp, sizeof cp, "%s", pa);
                for (char *t = strtok_r(cp, ",", &sv); t; t = strtok_r(NULL, ",", &sv)) {
                    int a = A_NONE;
                    for (size_t k = 0; k < sizeof tab / sizeof tab[0]; k++)
                        if (!strcmp(t, tab[k].n))
                            a = tab[k].a;
                    if (g->sel < 0 && cur_page(g) && cur_page(g)->processed)
                        g->sel = next_glyph(cur_page(g), 0, 1);
                    Snap before;
                    unsigned gen;
                    hist_begin(g, &before, &gen);
                    do_action(g, a);
                    hist_end(g, &before, gen);
                    Page *cp2 = cur_page(g);
                    int vivos = 0;
                    for (int i = 0; cp2 && i < cp2->ng; i++)
                        vivos += cp2->g[i].alive;
                    fprintf(stderr, "prueba %s: procesada %d, signos %d, traducciones %d, deshacer %d, rehacer %d | %s\n", t,
                            cp2 ? cp2->processed : -1, vivos, cp2 ? cp2->nan : -1, g->nundo, g->nredo, g->status);
                }
            }
            const char *gp = getenv("HIEROOCR_PRUEBA_GUARDAR");   /* guardar el proyecto ahí */
            static int guardado;
            if (gp && !guardado && has_doc(g)) {
                guardado = 1;
                if (project_save(g->doc, g->o, gp) != 0)
                    fprintf(stderr, "No se puede guardar %s\n", gp);
            }
        }
        if (o->screenshot && has_doc(g) && getenv("HIEROOCR_PRUEBA_RODEAR_EVENTOS")) {
            /* «Rodear» con eventos de verdad: pulsar el botón y dibujar un óvalo («cx,cy,rx,ry» en
             * pantalla); con HIEROOCR_PRUEBA_TACTIL, también los del dedo, como en el móvil */
            static int ev_hecho;
            float cx, cy, rx, ry;
            if (!ev_hecho && sscanf(getenv("HIEROOCR_PRUEBA_RODEAR_EVENTOS"), "%f,%f,%f,%f", &cx, &cy, &rx, &ry) == 4) {
                ev_hecho = 1;
                render(g, NULL);
                int bx = -1, by = -1, ww, wh, touch = getenv("HIEROOCR_PRUEBA_TACTIL") != NULL;
                SDL_GetRendererOutputSize(g->ren, &ww, &wh);
                for (int i = 0; i < g->nbtn; i++)
                    if (g->btn[i].action == A_LASSO) {
                        bx = g->btn[i].r.x + g->btn[i].r.w / 2;
                        by = g->btn[i].r.y + g->btn[i].r.h / 2;
                    }
                for (int k = -2; k <= 66; k++) {
                    SDL_Event e, f;
                    SDL_zero(e);
                    SDL_zero(f);
                    float a = k * 6.4f / 64;
                    int x = k < 0 ? bx : (int)(cx + rx * cosf(a)), y = k < 0 ? by : (int)(cy + ry * sinf(a));
                    int down = k == -2 || k == 0, up = k == -1 || k == 66;
                    e.type = down ? SDL_MOUSEBUTTONDOWN : up ? SDL_MOUSEBUTTONUP : SDL_MOUSEMOTION;
                    f.type = down ? SDL_FINGERDOWN : up ? SDL_FINGERUP : SDL_FINGERMOTION;
                    if (down || up) {
                        e.button.button = SDL_BUTTON_LEFT;
                        e.button.x = x;
                        e.button.y = y;
                    } else {
                        e.motion.x = x;
                        e.motion.y = y;
                        e.motion.state = SDL_BUTTON_LMASK;
                    }
                    f.tfinger.fingerId = 7;
                    f.tfinger.x = (float)x / ww;
                    f.tfinger.y = (float)y / wh;
                    if (touch)
                        handle_event_hist(g, &f);
                    handle_event_hist(g, &e);
                    if (k == -1)
                        render(g, NULL);
                }
                fprintf(stderr, "rodear: %d signos seleccionados, diccionario %s | %s\n", g->nmsel,
                        g->overlay ? "abierto" : "cerrado", g->status);
            }
        }
        if (o->screenshot && has_doc(g) && getenv("HIEROOCR_PRUEBA_MARCAR_EVENTOS")) {
            /* «Marcar signo» con eventos de ratón de verdad: el botón y un rectángulo «x0,y0,x1,y1» */
            static int mk_hecho;
            int x0, y0, x1, y1;
            if (!mk_hecho && sscanf(getenv("HIEROOCR_PRUEBA_MARCAR_EVENTOS"), "%d,%d,%d,%d", &x0, &y0, &x1, &y1) == 4) {
                mk_hecho = 1;
                render(g, NULL);
                int bx = -1, by = -1;
                for (int i = 0; i < g->nbtn; i++)
                    if (g->btn[i].action == A_MARK) {
                        bx = g->btn[i].r.x + g->btn[i].r.w / 2;
                        by = g->btn[i].r.y + g->btn[i].r.h / 2;
                    }
                for (int k = -2; k <= 21; k++) {
                    SDL_Event e;
                    SDL_zero(e);
                    int x = k < 0 ? bx : x0 + (x1 - x0) * (k > 20 ? 20 : k) / 20;
                    int y = k < 0 ? by : y0 + (y1 - y0) * (k > 20 ? 20 : k) / 20;
                    int down = k == -2 || k == 0, up = k == -1 || k == 21;
                    e.type = down ? SDL_MOUSEBUTTONDOWN : up ? SDL_MOUSEBUTTONUP : SDL_MOUSEMOTION;
                    if (down || up) {
                        e.button.button = SDL_BUTTON_LEFT;
                        e.button.x = x;
                        e.button.y = y;
                    } else {
                        e.motion.x = x;
                        e.motion.y = y;
                        e.motion.state = SDL_BUTTON_LMASK;
                    }
                    handle_event_hist(g, &e);
                    if (k == -1)
                        render(g, NULL);
                }
                Page *mp = cur_page(g);
                fprintf(stderr, "marcar: seleccionado %d (%s), editando %d | %s\n", g->sel,
                        mp && g->sel >= 0 ? mp->g[g->sel].code : "-", g->editing, g->status);
            }
        }
        render(g, NULL);
        if (o->screenshot) {
            render(g, NULL);   /* el segundo fotograma ya tiene la disposición definitiva */
            screenshot(g, o->screenshot);
            break;
        }
    }

    for (int i = 0; i < g->ncache; i++)
        SDL_DestroyTexture(g->cache[i].t);
    if (g->tex) SDL_DestroyTexture(g->tex);
    if (g->ui) TTF_CloseFont(g->ui);
    if (g->small) TTF_CloseFont(g->small);
    if (g->hiero) TTF_CloseFont(g->hiero);
    if (g->hiero_ext) TTF_CloseFont(g->hiero_ext);
    SDL_DestroyRenderer(g->ren);
    SDL_DestroyWindow(g->win);
    return 0;
}
