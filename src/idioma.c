/*
 * Idioma de la interfaz: castellano (el de los textos del código), inglés,
 * francés y alemán. T("texto en castellano") devuelve su traducción al idioma
 * elegido, o el mismo texto si no la hay. Las traducciones están en
 * idiomas_tabla.h, que se genera desde herramientas/idiomas/traducciones.tsv.
 *
 * El idioma sale del sistema (SDL_GetPreferredLocales) la primera vez; si se
 * cambia en la aplicación, se guarda en la carpeta de datos del usuario.
 * HIEROOCR_IDIOMA=es|en|fr|de lo fuerza (pruebas).
 */
#include "hieroocr.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *t[NLANG]; } Trad;

static const Trad tabla[] = {
#include "idiomas_tabla.h"
};
#define NTAB ((int)(sizeof tabla / sizeof tabla[0]))

static const char *codes[NLANG] = {"es", "en", "fr", "de"};
static const char *names[NLANG] = {"Español", "English", "Français", "Deutsch"};

static int lang = -1;
static int *hidx;        /* tabla hash: índice en «tabla», o -1 */
static unsigned hsize;

static unsigned hash(const char *s)
{
    unsigned h = 2166136261u;
    for (; *s; s++)
        h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

static void build_hash(void)
{
    if (hidx)
        return;
    hsize = 1;
    while (hsize < (unsigned)NTAB * 2 + 16)
        hsize <<= 1;
    hidx = malloc(sizeof(int) * hsize);
    if (!hidx)
        return;
    for (unsigned i = 0; i < hsize; i++)
        hidx[i] = -1;
    for (int i = 0; i < NTAB; i++) {
        unsigned h = hash(tabla[i].t[LANG_ES]) & (hsize - 1);
        while (hidx[h] >= 0)
            h = (h + 1) & (hsize - 1);
        hidx[h] = i;
    }
}

static int code_to_lang(const char *c)
{
    for (int i = 0; i < NLANG; i++)
        if (c && !strncmp(c, codes[i], 2))
            return i;
    return -1;
}

static char *pref_file(void)
{
    static char path[1100];
    static int done;
    if (!done) {
        done = 1;
        char *pref = SDL_GetPrefPath("HieroOCR", "HieroOCR");
        if (pref) {
            snprintf(path, sizeof path, "%sidioma.txt", pref);
            SDL_free(pref);
        }
    }
    return path[0] ? path : NULL;
}

void lang_init(void)
{
    if (lang >= 0)
        return;
    build_hash();
    const char *env = getenv("HIEROOCR_IDIOMA");
    if (env && code_to_lang(env) >= 0) {
        lang = code_to_lang(env);
        return;
    }
    const char *pf = pref_file();
    FILE *f = pf ? fopen(pf, "r") : NULL;
    if (f) {
        char b[16] = "";
        if (fgets(b, sizeof b, f))
            lang = code_to_lang(b);
        fclose(f);
        if (lang >= 0)
            return;
    }
    lang = -1;
#if SDL_VERSION_ATLEAST(2, 0, 14)
    SDL_Locale *loc = SDL_GetPreferredLocales();
    for (int i = 0; loc && loc[i].language && lang < 0; i++)
        lang = code_to_lang(loc[i].language);
    SDL_free(loc);
#endif
    if (lang < 0) {   /* el idioma del sistema no está: inglés */
        const char *e = getenv("LANG");
        lang = code_to_lang(e);
        if (lang < 0)
            lang = LANG_EN;
    }
}

int lang_get(void)
{
    if (lang < 0)
        lang_init();
    return lang;
}

void lang_set(int l)
{
    if (l < 0 || l >= NLANG)
        return;
    lang = l;
    const char *pf = pref_file();
    FILE *f = pf ? fopen(pf, "w") : NULL;
    if (f) {
        fprintf(f, "%s\n", codes[l]);
        fclose(f);
    }
}

const char *lang_name(int l) { return l >= 0 && l < NLANG ? names[l] : ""; }
const char *lang_code(int l) { return l >= 0 && l < NLANG ? codes[l] : "es"; }

const char *T(const char *es)
{
    if (lang < 0)
        lang_init();
    if (lang == LANG_ES || !es || !hidx)
        return es;
    unsigned h = hash(es) & (hsize - 1);
    while (hidx[h] >= 0) {
        const Trad *t = &tabla[hidx[h]];
        if (!strcmp(t->t[LANG_ES], es))
            return t->t[lang] && t->t[lang][0] ? t->t[lang] : es;
        h = (h + 1) & (hsize - 1);
    }
    return es;
}
