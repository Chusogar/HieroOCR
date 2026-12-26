/*
 * hieroocr - OCR de jeroglíficos egipcios con salida en Manuel de Codage (MdC)
 * Cabecera común.
 */
#ifndef HIEROOCR_H
#define HIEROOCR_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir((p), 0755)
#endif

#define NORM      40   /* lado de la rejilla normalizada para comparar signos */
#define CODE_LEN  16   /* longitud máxima de un código Gardiner (p. ej. "Aa13", "N35A") */
#define NCAND      5   /* candidatos que se guardan por signo */

typedef struct { char *s; size_t n, cap; } Str;

/* Imagen en escala de grises (0 = negro, 255 = blanco). */
typedef struct { int w, h; uint8_t *px; } Gray;
/* Imagen binaria (1 = tinta). */
typedef struct { int w, h; uint8_t *px; } Bin;
/* Rectángulo con límites inclusivos. */
typedef struct { int x0, y0, x1, y1; } Rect;
/* Banda horizontal (un renglón de texto). */
typedef struct { int y0, y1; } Band;
/* Traducción puesta en la página: una palabra del diccionario aplicada a unos signos. */
typedef struct {
    Rect  r;                    /* caja que ocupan los signos */
    int   line;
    char  mdc[160];             /* transliteración en MdC (A, i, H, x...) */
    char  tr[160];              /* transliteración (Unicode) */
    char  trad[320];            /* traducción */
} Annot;
/* Renglón o columna de texto ya situado en la página. */
typedef struct {
    Rect  r;                    /* zona que ocupa */
    int   vertical;             /* 1: columna (se lee de arriba abajo) */
    int   rtl;                  /* 1: de derecha a izquierda (los signos miran a la derecha) */
    float q;                    /* lado del cuadrado: alto del renglón o ancho de la columna */
} Line;
/* Subrayado detectado (en Moldenke y otras ediciones marca la tinta roja). */
typedef struct { int line, x0, x1, y0, y1; } Underline;

typedef struct {
    Rect  r;
    int   line;                 /* renglón al que pertenece */
    int   alive;                /* 0 si el usuario lo ha borrado o fusionado */
    int   manual;               /* 1 si el código lo ha puesto el usuario */
    int   underlined;
    int   ncand;
    int   cand[NCAND];          /* índices de plantilla, de mejor a peor */
    float cand_score[NCAND];
    float score;                /* puntuación del mejor (menor = mejor) */
    char  code[CODE_LEN];       /* código Gardiner asignado */
} Glyph;

typedef struct {
    char      path[1024];       /* imagen de la página */
    int       pageno;           /* número de página en el documento original */
    int       processed;
    int       photo;            /* fotografía: corregir la iluminación antes de binarizar */
    Gray      gray;
    Bin       bin;
    int      *label;            /* componente conexa de cada píxel, -1 si no hay tinta */
    int       ncomp;
    int      *comp_glyph;       /* componente -> signo (-1 si se descartó) */
    Line     *lines;
    int       nlines;
    float     line_h;           /* lado típico del cuadrado en píxeles */
    Rect      roi;              /* zona elegida por el usuario (x1 < 0: toda la página) */
    Rect      zone;             /* la misma zona, en la imagen ya enderezada */
    float     skew;             /* grados que se ha girado la imagen para enderezarla */
    float     skew_cx, skew_cy; /* centro del giro */
    int       insc;             /* 1: se ha tratado como inscripción (umbral local, columnas) */
    int       inverted;         /* 1: signos claros sobre fondo oscuro */
    Annot    *an;               /* traducciones escritas bajo los jeroglíficos */
    int       nan;
    Underline *ul;
    int       nul, capul;
    Glyph    *g;
    int       ng, capg;
} Page;

typedef struct {
    char     code[CODE_LEN];
    uint32_t cp;                /* punto de código Unicode (0 si no se conoce) */
    int      user;              /* 1 si procede de una plantilla aprendida */
    int      common;            /* 1 si es un signo frecuente o con valor fonético */
    int      variant;           /* variante de entrenamiento (0 = dibujo original) */
    float    aspect;            /* ancho / alto */
    float    relh;              /* altura relativa al cuadrado (<=0 si se desconoce) */
    uint8_t  dt[NORM * NORM];   /* transformada de distancia x4, saturada en 255 */
    int16_t  blur[NORM * NORM]; /* imagen suavizada de norma 1, x32767 (correlación) */
    float    coarse[64];        /* resumen 8x8 para el filtro rápido */
    uint16_t *ink;              /* posiciones con tinta */
    int      nink;
} Template;

typedef struct { Template *t; int n, cap; int view; } TemplateSet;   /* view: no posee las tintas */

/* Ficha de un signo de la lista de Gardiner (datos/gardiner.tsv). */
typedef struct {
    char     code[CODE_LEN];
    uint32_t cp;
    char     section[4];
    char     phon[96];          /* valores fonéticos */
    char     desc[240];         /* descripción */
    char     group[8];          /* subgrupo de Unicode (kEH_Cat), p. ej. "A-01" */
    char     shape;             /* forma: 'v' alto y estrecho, 'h' bajo y ancho, 'c' cuadrado, 0 */
    char     size;              /* tamaño: 'p' pequeño, 'm' mediano, 'g' grande, 0 */
} SignInfo;

enum { DIR_AUTO, DIR_LTR, DIR_RTL };
enum { LAYOUT_AUTO, LAYOUT_ROWS, LAYOUT_COLS };
enum { KIND_AUTO, KIND_PAGE, KIND_INSC };

typedef struct {
    int         dpi;            /* resolución al rasterizar PDF */
    const char *pages;          /* rango de páginas del PDF, p. ej. "71-92" (NULL = todas) */
    int         join;           /* radio de unión de componentes (0 = automático) */
    int         min_area;       /* área mínima de un signo (0 = automática) */
    int         dir;            /* sentido: DIR_AUTO, DIR_LTR o DIR_RTL */
    int         layout;         /* LAYOUT_AUTO, LAYOUT_ROWS o LAYOUT_COLS */
    int         kind;           /* KIND_AUTO, KIND_PAGE (libro impreso) o KIND_INSC (inscripción) */
    const char *open_text;      /* texto en MdC que la interfaz abre al empezar */
    int         mark_uncertain; /* añadir ++?+s tras los signos dudosos */
    int         no_font;        /* no usar plantillas generadas desde la fuente */
    int         gui;
    int         all_signs;      /* no favorecer los signos frecuentes */
    int         flatten;        /* corregir la iluminación desigual (fotos de páginas) */
    float       uncertain_thr;
    const char *font;
    const char *font_ext;       /* fuente para los signos que no tiene «font» (NewGardiner) */
    const char *unicode;
    const char *tmpl_dir;
    const char *output;
    const char *screenshot;     /* sólo para pruebas: guarda un fotograma de la GUI y sale */
    const char *model;          /* modelo entrenado (.hmod) */
    const char *list;           /* lista de signos de Gardiner (gardiner.tsv) */
    int         train;          /* --entrenar */
    int         evaluate;       /* --evaluar */
    const char *dataset;        /* carpeta de fotos por código Gardiner (-D) */
    const char *printed;        /* carpeta de signos impresos de una edición, por código (-I) */
    int         no_lm;          /* no usar el corpus para reordenar candidatos */
    int         reading;        /* --lectura: añadir la lectura de cada renglón al MdC */
    const char *data_dir;       /* carpeta con el diccionario y el corpus de OpenGlyph */
    int         floating;       /* --flotante, o el botón «Flotante»: botón siempre encima */
    int         capture;        /* la interfaz muestra una foto de la pantalla para rodear */
    int         cap_rect[4];    /* la pantalla fotografiada: x, y, ancho, alto */
} Options;

/* Documento abierto: sus páginas y, si viene de un PDF, la carpeta temporal. */
typedef struct {
    Page *pages;
    int   np;
    char  tmpdir[512];
    char  src[1024];            /* proyecto (.hieroocr) del que viene, si es el caso */
    char  title[256];           /* nombre del texto (si se ha hecho a partir de un texto en MdC) */
} Doc;

/* Petición que llega a la interfaz desde fuera (selector de archivos, cámara...). */
enum { REQ_DOCUMENT, REQ_PHOTO, REQ_MODEL, REQ_STATUS, REQ_CAPTURE };   /* REQ_CAPTURE: foto de la pantalla (Android) */
typedef struct {
    int    kind;
    int    n;
    char **files;               /* imágenes ya preparadas, una por página */
    char   msg[256];
} Request;

/* image.c */
int  gray_load(const char *path, Gray *g);
void gray_free(Gray *g);
void binarize_otsu(const Gray *g, Bin *b);
int  binarize_local(const Gray *g, const Rect *roi, Bin *b);   /* devuelve 1 si ha invertido */
float gray_deskew(Gray *g, const Bin *b, Rect *roi, float *cx, float *cy);
void gray_flatten(Gray *g);
int  pdf_render(const char *pdf, int dpi, const char *pages, char tmpdir[512], char ***files, int *nfiles);
int  parse_page_ranges(const char *spec, int (*ranges)[2], int max);
int  page_number_from_path(const char *path);
void tmpdir_remove(const char *dir);
int  tmpdir_create(char tmpdir[512]);

/* segment.c */
int  page_segment(Page *p, const Options *o);
void page_free(Page *p);
int  glyph_mask(const Page *p, int gi, uint8_t **mask, int *w, int *h);
int  glyph_merge_next(Page *p, int gi);
int  page_mark_glyph(Page *p, Rect r);
float glyph_relh(const Page *p, int gi);
int  glyph_mask_mirror(const Page *p, int gi, int flip, uint8_t **mask, int *w, int *h);
void page_reorder_lines(Page *p);
/* layout.c */
int  layout_inscription(Page *p, const Options *o);

/* classify.c */
void     ts_init(TemplateSet *ts);
void     ts_free(TemplateSet *ts);
int      ts_load_font(TemplateSet *ts, const char *font, const char *unicode);
int      ts_load_user(TemplateSet *ts, const char *dir);
int      ts_learn(TemplateSet *ts, const char *dir, const char *code,
                  const uint8_t *mask, int w, int h, float relh);
uint32_t ts_codepoint(const TemplateSet *ts, const char *code);
void     classify_glyph(Page *p, int gi, const TemplateSet *ts);
void     classify_set_knn(int on);   /* 2 mejores plantillas por código (inscripciones) */
void     classify_set_options(const Options *o);
void     classify_page(Page *p, const TemplateSet *ts, int dir);
void     classify_mask(const uint8_t *mask, int w, int h, float relh,
                       const TemplateSet *ts, Glyph *g);
uint8_t *crop_mask(const uint8_t *m, int w, int h, int *cw, int *ch);
void     normalize_mask(const uint8_t *src, int w, int h, uint8_t *dst);
void     template_from_norm(Template *t, const uint8_t *norm0, float aspect);
Template *ts_add(TemplateSet *ts);
uint8_t *render_glyph(void *ttf_font, uint32_t cp, int *w, int *h);
int      is_common_code(const char *code);

/* Lista de signos y su información (classify.c) */
int             signs_load(const char *path);
int             signs_count(void);
const SignInfo *sign_at(int i);
const SignInfo *sign_find(const char *code);
const char     *sign_group_name(const char *group);   /* nombre del subgrupo, o "" */

/* dataset.c: conjuntos de fotos organizados por carpetas de código Gardiner */
typedef void (*DatasetCallback)(const char *code, int index, const uint8_t *mask,
                                int w, int h, float relh, void *ud);
uint8_t *photo_to_mask(const Gray *g, int *w, int *h);
int      code_from_folder(const char *name, char *code);
int      dataset_walk(const char *dir, DatasetCallback cb, void *ud, int printed);

/* train.c: entrenamiento con variantes y evaluación */
int ts_load_model(TemplateSet *ts, const char *path);
int train_model(const Options *o);
int evaluate_model(const Options *o, TemplateSet *ts);
int evaluate_photos(const Options *o, const TemplateSet *model);
int      valid_code(const char *s);

/* dict.c: diccionario y corpus de OpenGlyph */
typedef struct {
    int  *s, n;                 /* secuencia de signos (ids) */
    char *tr, *tr_u, *trad;     /* transliteración MdC, en Unicode, traducción */
    int   freq, is_sign;        /* apariciones en el corpus; 1 = ficha de signo */
    int   cat;                  /* GRAM_VERB, GRAM_START o GRAM_OTHER (grammar.c) */
} DictEntry;
enum { GRAM_OTHER, GRAM_VERB, GRAM_START };
int grammar_category(const DictEntry *e);
typedef struct {
    int   text, line;
    int  *s, n;
    char *mdc, *tr, *trad;
} CorpusLine;
typedef struct { int kind, idx, match, pos; } DictHit;   /* kind 0 = diccionario, 1 = corpus */
typedef struct { int start, len, entry; } DictWord;

int  dict_load(const char *dir, const char *exclude);
int  dict_loaded(void);
int  dict_count(void);
int  corpus_count(void);
const DictEntry  *dict_entry(int i);
const CorpusLine *corpus_line(int i);
const char *corpus_text_name(int t);
int  corpus_text_count(void);
int  corpus_text_nlines(int t);
int  corpus_text_line(int t, int k);
int  mdc_to_ids(const char *mdc, int *ids, int max, int *unknown);
int  is_text_file(const char *path);
int  mdc_file_lines(const char *path, char ***out);
const char *sign_code(int id);
int  sign_id_find(const char *code);
float lm_pair_cost(int a, int b);      /* -log P(b|a) del corpus (0 si no hay corpus) */
float lm_unigram_cost(int b);         /* -log P(b) */
void translit_unicode(const char *mdc, char *out, size_t n);
int  dict_parse_query(const char *q, int *ids, int max);
int  dict_search_signs(const int *q, int m, DictHit *hits, int max, int *ntotal);
int  dict_search_text(const char *q, DictHit *hits, int max, int *ntotal);
int  dict_search(const char *q, DictHit *hits, int max, int *ntotal);
int  dict_read(const int *s, int n, DictWord *w, int maxw);
int  corpus_best_line(const int *s, int n, float *ratio);
int  lm_ready(void);
int  lm_rerank_page(Page *p, const Options *o, const TemplateSet *ts);
int  line_sign_ids(const Page *p, int line, const Options *o, int *ids, int *glyphs, int max);
void line_reading(const Page *p, int line, const Options *o, Str *out);

/* mdc.c */
int  line_glyph_order(const Page *p, int line, const Options *o, int *out);
void str_puts(Str *s, const char *t);
void line_to_mdc(const Page *p, int line, const Options *o, Str *out);
void page_to_mdc(const Page *p, const Options *o, Str *out, int last_page);

/* project.c: proyectos .hieroocr (páginas, signos y traducciones) */
int  is_project_file(const char *path);
int  project_save(const Doc *d, const Options *o, const char *path);
int  project_load(Doc *d, Options *o, const TemplateSet *ts, const char *path,
                  void (*progress)(void *ud, int i, int n), void *ud);
void project_path(const Doc *d, const char *mdc_path, int mobile, char *out, size_t n);
void page_map_components(Page *p);   /* tinta -> signos, tras poner signos guardados */

/* idioma.c: idioma de la interfaz. T("texto en castellano") -> su traducción. */
enum { LANG_ES, LANG_EN, LANG_FR, LANG_DE, NLANG };
#if defined(__GNUC__) || defined(__clang__)
/* (format_arg: T("%d signos") se comprueba como formato, igual que el literal) */
const char *T(const char *es) __attribute__((format_arg(1)));
#else
const char *T(const char *es);
#endif
void lang_init(void);
int  lang_get(void);
void lang_set(int l);
const char *lang_name(int l);
const char *lang_code(int l);

/* plantilla.c: plantilla de lectura en HTML (imagen, transliteración, palabras, traducción) */
int  plantilla_html(const Doc *d, const Options *o, const char *path, const char *title, int *nlines);
int  plantilla_pdf(const Doc *d, const Options *o, const char *path, const char *title, int *nlines);

/* gui.c */
int      gui_run(Doc *doc, Options *o, TemplateSet *ts);   /* 2: se pidió la ventana flotante */
int      floating_run(Options *o, TemplateSet *ts);
void     platform_float(void);          /* Android: pone el botón flotante (permisos y servicio) */
void     platform_capture_done(void);   /* Android: terminada la búsqueda en una foto de la pantalla */
uint32_t gui_event_type(void);          /* evento SDL por el que llegan las peticiones */
void     request_free(Request *r);

/* app.c: partes comunes a escritorio y Android */
void app_find_data(Options *o);
int  app_load_templates(Options *o, TemplateSet *ts, int model_from_search);
const char *app_user_model(void);       /* modelo propio del escritorio (o NULL) */
int  app_has_user_model(void);
int  process_page(Page *p, const Options *o, const TemplateSet *ts);
int  doc_from_files(Doc *d, char **files, int n, int photo, int numbered);
int  doc_from_mdc(Doc *d, const Options *o, const TemplateSet *ts, char **lines, int n, const char *title,
                 void (*progress)(void *ud, int i, int n), void *ud);
int  doc_open(Doc *d, const char *input, const Options *o);
void doc_free(Doc *d);
int  doc_to_mdc(Doc *d, const Options *o, const TemplateSet *ts, Str *out);

/* Servicios de la plataforma (main.c en escritorio, android.c en Android,
 * apple.m en macOS e iOS) */
int  platform_is_mobile(void);          /* 1: pantalla táctil, selector de archivos y cámara */
int  platform_can_open(void);           /* 1: hay selector de archivos (botón «Abrir») */
void platform_insets(int *top, int *bottom);   /* zona segura (muesca, barra de inicio), en puntos */
void platform_pick_file(void);
void platform_take_photo(void);
void platform_share(const char *path, const char *text);
const char *platform_mdc_path(const Options *o);

#ifdef __APPLE__
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#define HIERO_IOS 1
#endif
/* apple.m: PDF con CoreGraphics (macOS e iOS) y arranque en macOS */
int  apple_pdf_render(const char *pdf, int dpi, int (*ranges)[2], int nr, const char *tmpdir);
void apple_startup(void);
#endif
#ifndef HIERO_IOS
#define HIERO_IOS 0
#endif

#endif
