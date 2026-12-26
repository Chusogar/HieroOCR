/*
 * hieroocr - OCR de jeroglíficos egipcios (PDF o imagen) con salida en MdC.
 */
#define SDL_MAIN_HANDLED
#include "hieroocr.h"

#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>
#include <getopt.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#if !defined(__ANDROID__) && !HIERO_IOS   /* en Android (android.c) e iOS (apple.m) el programa empieza allí */

#ifdef _WIN32
#include <windows.h>
#endif

/* Un texto en MdC en la terminal: por renglones, sus signos y su lectura por palabras. */
static int read_mdc_cli(const char *path)
{
    char **lines;
    int n = mdc_file_lines(path, &lines);
    if (n < 0) {
        perror(path);
        return 1;
    }
    for (int i = 0; i < n; i++) {
        int ids[1024], unk = 0, m = mdc_to_ids(lines[i], ids, 1024, &unk);
        printf("%d: %s\n", i + 1, lines[i]);
        if (m > 0) {
            printf("   signos:");
            for (int k = 0; k < m; k++)
                printf(" %s", ids[k] >= 0 ? sign_code(ids[k]) : "?");
            printf("%s\n", unk ? "   (? = no reconocido)" : "");
        }
        if (m > 0 && dict_loaded()) {
            DictWord w[256];
            int nw = dict_read(ids, m, w, 256);
            printf("   lectura:");
            for (int k = 0; k < nw; k++) {
                char u[256];
                translit_unicode(dict_entry(w[k].entry)->tr, u, sizeof u);
                printf("%s %s", k ? " ·" : "", u);
            }
            printf("\n");
        }
        free(lines[i]);
    }
    free(lines);
    return 0;
}

/* --buscar: diccionario de OpenGlyph en la terminal. */
static int search_cli(const char *q)
{
    if (!dict_loaded()) {
        fprintf(stderr, "No se encuentra el diccionario de OpenGlyph (datos/openglyph_diccionario.tsv).\n");
        return 1;
    }
    DictHit h[60];
    int total = 0, n = dict_search(q, h, 60, &total);
    printf("«%s»: %d resultados%s\n", q, total, total > n ? " (se muestran los primeros)" : "");
    int last = -1;
    for (int i = 0; i < n; i++) {
        char seq[512] = "", u[512];
        if (h[i].kind != last)
            printf("\n%s\n", h[i].kind == 0 ? "Diccionario:" : "Corpus:");
        last = h[i].kind;
        const int *s = h[i].kind == 0 ? dict_entry(h[i].idx)->s : corpus_line(h[i].idx)->s;
        int ns = h[i].kind == 0 ? dict_entry(h[i].idx)->n : corpus_line(h[i].idx)->n;
        for (int k = 0; k < ns && strlen(seq) < 400; k++) {
            strcat(seq, k ? "-" : "");
            strcat(seq, sign_code(s[k]));
        }
        if (h[i].kind == 0) {
            const DictEntry *e = dict_entry(h[i].idx);
            translit_unicode(e->tr, u, sizeof u);
            printf("  %-28s %-14s %s%s\n", seq, u, e->trad, e->freq ? "" : "");
        } else {
            const CorpusLine *c = corpus_line(h[i].idx);
            translit_unicode(c->tr, u, sizeof u);
            printf("  %s, %d: %.90s%s\n", corpus_text_name(c->text), c->line, seq, ns > 0 && strlen(seq) > 90 ? "…" : "");
            if (c->tr[0] || c->trad[0])
                printf("      %s%s%s\n", u, c->tr[0] && c->trad[0] ? " — " : "", c->trad);
        }
    }
    return 0;
}

static void usage(const char *prog)
{
    fprintf(stderr,
        "Uso: %s [opciones] entrada.(pdf|jpg|png|...|hieroocr)\n"
        "     %s --entrenar [-D carpeta_fotos] [-L lista.tsv] [-f fuente.ttf] [-m modelo.hmod]\n"
        "     %s --evaluar  [-m modelo.hmod]\n"
        "\n"
        "  -o FICHERO   escribe el MdC en FICHERO (por defecto, salida estándar;\n"
        "               en la interfaz gráfica, salida.mdc)\n"
        "  -g           abre la interfaz SDL2 para revisar, corregir y enseñar signos\n"
        "  -r PPP       resolución de rasterizado del PDF (por defecto 300)\n"
        "  -p PÁGINAS   páginas del PDF que se procesan: 71, 71-92, 71- (hasta el\n"
        "               final), -10 (desde el principio) o listas: 3,5,7-9\n"
        "  -f FUENTE    fuente jeroglífica TTF (Noto Sans Egyptian Hieroglyphs)\n"
        "  -U FICHERO   UnicodeData.txt (para saber el código Gardiner de cada signo)\n"
        "  -t CARPETA   plantillas aprendidas (por defecto ./plantillas)\n"
        "  -F           no usar las plantillas de la fuente, sólo las aprendidas\n"
        "  -A           tratar por igual todos los signos de la fuente (sin favorecer\n"
        "               los frecuentes)\n"
        "  -j PX        radio de unión de trazos en píxeles (automático)\n"
        "  -a PX        área mínima de un signo en píxeles (automática)\n"
        "  -R           el texto se lee de derecha a izquierda (como --sentido der-izq)\n"
        "  --sentido S  auto (por defecto: según hacia dónde miran los signos),\n"
        "               izq-der o der-izq\n"
        "  --columnas   el texto va en columnas (se leen de arriba abajo)\n"
        "  --renglones  el texto va en renglones horizontales\n"
        "  --inscripcion  trata la imagen como inscripción, estela, papiro o pared\n"
        "               (umbral local, filetes, renglones y columnas)\n"
        "  --pagina     trata la imagen como página de libro impresa\n"
        "  --zona X0,Y0,X1,Y1  reconoce sólo ese rectángulo de la imagen (en píxeles)\n"
        "  --flotante   botón siempre encima: pulsarlo fotografía la pantalla para rodear\n"
        "               jeroglíficos (de un PDF en Acrobat, por ejemplo) y buscarlos\n"
        "  -B           corrige la iluminación desigual (fotos de páginas hechas con\n"
        "               el móvil, sombras)\n"
        "  -u           marca los signos dudosos con ++?+s en el MdC\n"
        "  -T UMBRAL    puntuación a partir de la cual un signo es dudoso (0.11)\n"
        "  -m MODELO    modelo entrenado (por defecto datos/modelo_fotos.hmod si existe,\n"
        "               si no datos/modelo.hmod)\n"
        "  -L LISTA     lista de signos de Gardiner (por defecto datos/gardiner.tsv)\n"
        "  --entrenar   entrena el modelo con todos los signos de la lista y lo evalúa\n"
        "  -D CARPETA   añade al entrenamiento un conjunto de fotos organizado en\n"
        "               carpetas por código Gardiner (p. ej. EgyptianHieroglyphicText/dataset);\n"
        "               con --evaluar, mide el acierto con 1 de cada 5 fotos reservadas\n"
        "  -I CARPETA   añade al entrenamiento signos impresos de una edición, en\n"
        "               carpetas por código (CÓDIGO__altorel__*.png; p. ej. datos/ediciones/budge)\n"
        "  --evaluar    mide el acierto del modelo con muestras sintéticas nuevas\n"
        "  --buscar Q   busca en el diccionario de OpenGlyph: signos\n"
        "               (\"G17 D21\", \"nfr-f:r\", ? = cualquiera), transliteración o traducción\n"
        "  --lectura    añade al MdC la lectura de cada renglón según el diccionario\n"
        "  --sin-corpus no usa el corpus de OpenGlyph para elegir entre candidatos\n"
        "  -h           esta ayuda\n",
        prog, prog, prog);
}

/* Servicios de la plataforma en escritorio: no hay selector propio (se puede
 * soltar un archivo en la ventana) y el MdC se guarda en el fichero de -o. */
#ifndef __APPLE__   /* (en macOS están en apple.m: selector de archivos propio) */
int platform_is_mobile(void) { return getenv("HIEROOCR_SIMULAR_MOVIL") != NULL; }
int platform_can_open(void) { return platform_is_mobile(); }
void platform_insets(int *top, int *bottom) { *top = *bottom = 0; }
void platform_pick_file(void) { fprintf(stderr, "Arrastra una imagen o un PDF a la ventana.\n"); }
void platform_take_photo(void) { fprintf(stderr, "No hay cámara en la versión de escritorio.\n"); }
void platform_share(const char *path, const char *text) { (void)path; (void)text; }
const char *platform_mdc_path(const Options *o) { return o->output ? o->output : "salida.mdc"; }
#endif

int main(int argc, char **argv)
{
#ifdef __APPLE__
    apple_startup();   /* abierta desde el Finder: se trabaja en Documentos/HieroOCR */
#endif
    Options o = {
        .dpi = 300, .uncertain_thr = 0.11f, .tmpl_dir = "plantillas",
    };
    static const struct option longopts[] = {
        {"captura", required_argument, NULL, 1000},
        {"entrenar", no_argument, NULL, 1001},
        {"evaluar", no_argument, NULL, 1002},
        {"buscar", required_argument, NULL, 1003},
        {"lectura", no_argument, NULL, 1004},
        {"sin-corpus", no_argument, NULL, 1005},
        {"sentido", required_argument, NULL, 1006},
        {"columnas", no_argument, NULL, 1007},
        {"renglones", no_argument, NULL, 1008},
        {"inscripcion", no_argument, NULL, 1009},
        {"pagina", no_argument, NULL, 1010},
        {"zona", required_argument, NULL, 1011},
        {"flotante", no_argument, NULL, 1012},
        {"ayuda", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0}
    };
    const char *search = NULL;
    int float_only = 0;   /* --flotante: al cerrar el botón se sale */
    Rect zone = {0, 0, -1, -1};
    int c;
    while ((c = getopt_long(argc, argv, "o:gr:p:f:U:t:FAj:a:RBuT:m:L:D:I:h", longopts, NULL)) != -1) {
        switch (c) {
        case 'o': o.output = optarg; break;
        case 'g': o.gui = 1; break;
        case 'r': o.dpi = atoi(optarg); break;
        case 'p': o.pages = optarg; break;
        case 'f': o.font = optarg; break;
        case 'U': o.unicode = optarg; break;
        case 't': o.tmpl_dir = optarg; break;
        case 'F': o.no_font = 1; break;
        case 'A': o.all_signs = 1; break;
        case 'j': o.join = atoi(optarg); break;
        case 'a': o.min_area = atoi(optarg); break;
        case 'R': o.dir = DIR_RTL; break;
        case 'B': o.flatten = 1; break;
        case 'u': o.mark_uncertain = 1; break;
        case 'T': o.uncertain_thr = (float)atof(optarg); break;
        case 1000: o.screenshot = optarg; o.gui = 1; break;
        case 1001: o.train = 1; break;
        case 1002: o.evaluate = 1; break;
        case 1003: search = optarg; break;
        case 1004: o.reading = 1; break;
        case 1005: o.no_lm = 1; break;
        case 1006:
            if (strcasecmp(optarg, "auto") == 0) o.dir = DIR_AUTO;
            else if (strcasecmp(optarg, "izq-der") == 0) o.dir = DIR_LTR;
            else if (strcasecmp(optarg, "der-izq") == 0) o.dir = DIR_RTL;
            else { fprintf(stderr, "--sentido: auto, izq-der o der-izq\n"); return 2; }
            break;
        case 1007: o.layout = LAYOUT_COLS; break;
        case 1008: o.layout = LAYOUT_ROWS; break;
        case 1009: o.kind = KIND_INSC; break;
        case 1010: o.kind = KIND_PAGE; break;
        case 1012: o.floating = 1; o.gui = 1; float_only = 1; break;
        case 1011:
            if (sscanf(optarg, "%d,%d,%d,%d", &zone.x0, &zone.y0, &zone.x1, &zone.y1) != 4 ||
                zone.x1 <= zone.x0 || zone.y1 <= zone.y0) {
                fprintf(stderr, "--zona: X0,Y0,X1,Y1 (esquinas del rectángulo en píxeles)\n");
                return 2;
            }
            break;
        case 'm': o.model = optarg; break;
        case 'L': o.list = optarg; break;
        case 'D': o.dataset = optarg; break;
        case 'I': o.printed = optarg; break;
        case 'h': usage(argv[0]); return 0;
        default: usage(argv[0]); return 2;
        }
    }
#ifdef _WIN32
    /* Doble clic en hieroocr.exe: sin argumentos se abre la interfaz y se cierra la
     * consola que Windows crea para el programa (si no es la de un cmd abierto). */
    if (argc == 1) {
        DWORD procs[4];
        if (GetConsoleProcessList(procs, 4) <= 1)
            FreeConsole();
        o.gui = 1;
    }
#endif
    if (optind >= argc && !o.train && !o.evaluate && !o.gui && !search) {
        usage(argv[0]);
        return 2;
    }
    if (o.dpi < 72 || o.dpi > 1200)
        o.dpi = 300;
    const char *input = optind < argc ? argv[optind] : NULL;

    SDL_SetMainReady();
    if (SDL_Init(o.gui ? SDL_INIT_VIDEO : 0) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG | IMG_INIT_TIF);
    if (TTF_Init() != 0) {
        fprintf(stderr, "TTF_Init: %s\n", TTF_GetError());
        return 1;
    }

    app_find_data(&o);
    if (search)
        return search_cli(search);

    if (o.train) {
        int rc = train_model(&o);
        if (rc == 0) {
            if (!o.model)
                o.model = "datos/modelo.hmod";
            o.all_signs = 1;   /* la evaluación trata por igual todos los signos */
            classify_set_options(&o);
            TemplateSet tm;
            ts_init(&tm);
            if (ts_load_model(&tm, o.model) > 0) {
                rc = evaluate_model(&o, &tm);
                if (rc == 0 && o.dataset)
                    rc = evaluate_photos(&o, &tm);
            }
            ts_free(&tm);
        }
        TTF_Quit();
        SDL_Quit();
        return rc;
    }

    classify_set_options(&o);
    TemplateSet ts;
    int have_model = app_load_templates(&o, &ts, 0);
    if (o.evaluate) {
        if (!have_model) {
            fprintf(stderr, "No hay modelo que evaluar: ejecuta antes --entrenar.\n");
            return 1;
        }
        o.all_signs = 1;
        classify_set_options(&o);
        int rc = o.dataset ? evaluate_photos(&o, &ts) : evaluate_model(&o, &ts);
        ts_free(&ts);
        TTF_Quit();
        SDL_Quit();
        return rc;
    }
    if (ts.n == 0) {
        fprintf(stderr, "No hay plantillas con las que comparar. Indica la fuente (-f) y UnicodeData.txt (-U)\n"
                        "o una carpeta de plantillas aprendidas (-t).\n");
        if (!o.gui)
            return 1;
    }

    Doc doc = {0};
    if (input && is_text_file(input)) {   /* un texto en MdC: se lee, no se reconoce */
        if (o.gui) {
            o.open_text = input;
            input = NULL;
        } else {
            return read_mdc_cli(input);
        }
    }
    if (input && is_project_file(input)) {   /* proyecto .hieroocr: páginas, signos y traducciones */
        if (project_load(&doc, &o, &ts, input, NULL, NULL) != 0) {
            fprintf(stderr, "No se puede abrir el proyecto %s\n", input);
            return 1;
        }
    } else if (input && doc_open(&doc, input, &o) != 0) {
        return 1;
    }
    for (int i = 0; i < doc.np && zone.x1 >= 0; i++)
        doc.pages[i].roi = zone;

    int rc = 0;
    if (o.gui) {
        /* --flotante, o el botón «Flotante»: queda el botón y, al cerrarlo, vuelve la ventana */
        for (;;) {
            if (o.floating) {
                o.floating = 0;
                if (floating_run(&o, &ts) != 0 || float_only)
                    break;
            }
            rc = gui_run(&doc, &o, &ts);
            if (!o.floating)
                break;
        }
    } else {
        FILE *out = stdout;
        if (o.output && !(out = fopen(o.output, "w"))) {
            perror(o.output);
            rc = 1;
        } else {
            for (int i = 0; i < doc.np; i++) {
                Page *p = &doc.pages[i];
                if (process_page(p, &o, &ts) != 0) {
                    rc = 1;
                    continue;
                }
                Str s = {0};
                if (doc.np > 1) {
                    char hdr[64];
                    snprintf(hdr, sizeof hdr, "++página %d+s-!\n", p->pageno);
                    str_puts(&s, hdr);
                }
                page_to_mdc(p, &o, &s, i == doc.np - 1);
                if (s.s)
                    fputs(s.s, out);
                free(s.s);
                page_free(p);   /* libera memoria página a página */
            }
            if (out != stdout)
                fclose(out);
        }
    }
    doc_free(&doc);
    ts_free(&ts);
    TTF_Quit();
    IMG_Quit();
    SDL_Quit();
    return rc;
}

#endif /* __ANDROID__ */
