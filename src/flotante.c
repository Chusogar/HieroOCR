/*
 * Ventana flotante (Windows, macOS y Linux): un botón redondo, siempre encima de
 * las demás ventanas. Al pulsarlo se fotografía la pantalla (por ejemplo, un PDF
 * abierto en Adobe Acrobat) y se muestra entera, congelada, para rodear con el
 * ratón los jeroglíficos que se quieren buscar: se reconocen y se buscan en el
 * diccionario. Al cerrar el diccionario (o con Esc) vuelve el botón.
 *
 *   hieroocr --flotante        o el botón «Flotante» de la barra de la aplicación
 *
 * Arrastrar el botón lo mueve (la posición se guarda); clic derecho lo cierra.
 */
#include "hieroocr.h"

#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#if defined(__ANDROID__) || HIERO_IOS

/* En Android el botón flotante es un servicio de Java (FlotanteService.java) que
 * fotografía la pantalla y la entrega a la interfaz (REQ_CAPTURE). */
int floating_run(Options *o, TemplateSet *ts)
{
    (void)o; (void)ts;
    return 0;
}
#if HIERO_IOS
void platform_float(void) {}
void platform_capture_done(void) {}
#endif

#else

void platform_float(void) {}           /* en el escritorio lo hace floating_run() */
void platform_capture_done(void) {}

/* ---------- foto de la pantalla ---------- */

#ifdef _WIN32
static int capture_screen(SDL_Rect b, const char *png)
{
    HDC scr = GetDC(NULL);
    if (!scr)
        return -1;
    HDC mem = CreateCompatibleDC(scr);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = b.w;
    bi.bmiHeader.biHeight = -b.h;   /* de arriba abajo */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    int rc = -1;
    if (mem && bmp && bits) {
        HGDIOBJ old = SelectObject(mem, bmp);
        if (BitBlt(mem, 0, 0, b.w, b.h, scr, b.x, b.y, SRCCOPY | CAPTUREBLT)) {
            SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(bits, b.w, b.h, 32, b.w * 4,
                                                                SDL_PIXELFORMAT_BGRA32);
            if (s) {
                rc = IMG_SavePNG(s, png) == 0 ? 0 : -1;
                SDL_FreeSurface(s);
            }
        }
        SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    if (mem) DeleteDC(mem);
    ReleaseDC(NULL, scr);
    return rc;
}
#else
/* Recorta la imagen a la pantalla b (las órdenes de Linux fotografían todas). */
static int crop_png(const char *png, SDL_Rect b)
{
    SDL_Surface *s = IMG_Load(png);
    if (!s)
        return -1;
    int rc = 0;
    if (s->w > b.w || s->h > b.h) {
        SDL_Rect src = {b.x, b.y, b.w, b.h};
        if (src.x + src.w > s->w) src.x = s->w - src.w;
        if (src.y + src.h > s->h) src.y = s->h - src.h;
        if (src.x < 0) src.x = 0;
        if (src.y < 0) src.y = 0;
        SDL_Surface *c = SDL_CreateRGBSurfaceWithFormat(0, src.w, src.h, 32, SDL_PIXELFORMAT_RGBA32);
        rc = -1;
        if (c) {
            SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
            SDL_BlitSurface(s, &src, c, NULL);
            rc = IMG_SavePNG(c, png) == 0 ? 0 : -1;
            SDL_FreeSurface(c);
        }
    }
    SDL_FreeSurface(s);
    return rc;
}

static int file_ok(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n > 100;
}

static int capture_screen(SDL_Rect b, const char *png)
{
    char cmd[1400];
    remove(png);
#ifdef __APPLE__
    /* macOS pide una vez el permiso de «Grabación de pantalla» para HieroOCR */
    snprintf(cmd, sizeof cmd, "/usr/sbin/screencapture -x -R%d,%d,%d,%d '%s'", b.x, b.y, b.w, b.h, png);
    if (system(cmd) == 0 && file_ok(png))
        return 0;
    return -1;
#else
    const char *env = getenv("HIEROOCR_CAPTURA");   /* orden propia: %s es el archivo */
    if (env && *env) {
        snprintf(cmd, sizeof cmd, env, png);
        if (system(cmd) == 0 && file_ok(png))
            return crop_png(png, b);
    }
    const char *wl = getenv("WAYLAND_DISPLAY");
    const char *cmds[] = {
        wl ? "grim '%s' 2>/dev/null" : NULL,
        "gnome-screenshot -f '%s' 2>/dev/null",
        "spectacle -b -n -f -o '%s' 2>/dev/null",
        "scrot -o '%s' 2>/dev/null",
        "import -window root '%s' 2>/dev/null",
        "xwd -root -silent | convert xwd:- '%s' 2>/dev/null",
    };
    for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
        if (!cmds[i])
            continue;
        snprintf(cmd, sizeof cmd, cmds[i], png);
        if (system(cmd) == 0 && file_ok(png))
            return crop_png(png, b);
    }
    return -1;
#endif
}
#endif

/* ---------- el botón ---------- */

static char *pos_file(void)
{
    static char path[1100];
    if (!path[0]) {
        char *pref = SDL_GetPrefPath("HieroOCR", "HieroOCR");
        if (pref) {
            snprintf(path, sizeof path, "%sflotante.txt", pref);
            SDL_free(pref);
        }
    }
    return path[0] ? path : NULL;
}

static SDL_Surface *circle_shape(int d)
{
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, d, d, 32, SDL_PIXELFORMAT_RGBA32);
    if (!s)
        return NULL;
    float r = d / 2.0f;
    for (int y = 0; y < d; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)s->pixels + (size_t)y * s->pitch);
        for (int x = 0; x < d; x++) {
            float dx = x + 0.5f - r, dy = y + 0.5f - r;
            row[x] = SDL_MapRGBA(s->format, 255, 255, 255, dx * dx + dy * dy <= r * r ? 255 : 0);
        }
    }
    return s;
}

static void fill_circle(SDL_Renderer *ren, int cx, int cy, int r)
{
    for (int dy = -r; dy <= r; dy++) {
        int dx = (int)sqrtf((float)(r * r - dy * dy));
        SDL_RenderDrawLine(ren, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

static void draw_bubble(SDL_Renderer *ren, SDL_Texture *eye, int busy)
{
    int w, h;
    SDL_GetRendererOutputSize(ren, &w, &h);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
    SDL_RenderClear(ren);
    int r = (w < h ? w : h) / 2;
    SDL_SetRenderDrawColor(ren, 214, 168, 64, 255);           /* aro dorado */
    fill_circle(ren, w / 2, h / 2, r - 1);
    SDL_SetRenderDrawColor(ren, busy ? 90 : 28, busy ? 70 : 52, busy ? 40 : 96, 255);   /* azul lapislázuli */
    fill_circle(ren, w / 2, h / 2, r - r / 7);
    if (eye) {
        int tw, th;
        SDL_QueryTexture(eye, NULL, NULL, &tw, &th);
        float k = (float)(r * 1.2f) / (tw > th ? tw : th);
        SDL_Rect d = {w / 2 - (int)(tw * k) / 2, h / 2 - (int)(th * k) / 2, (int)(tw * k), (int)(th * k)};
        SDL_RenderCopy(ren, eye, NULL, &d);
    }
    SDL_RenderPresent(ren);
}

/* Fotografía la pantalla en la que está el botón y abre la captura para rodear. */
static void capture_and_search(SDL_Window *win, Options *o, TemplateSet *ts)
{
    int di = SDL_GetWindowDisplayIndex(win);
    SDL_Rect b;
    if (di < 0 || SDL_GetDisplayBounds(di, &b) != 0)
        return;
    SDL_HideWindow(win);
    for (int i = 0; i < 6; i++) {   /* que el sistema quite el botón de la pantalla */
        SDL_PumpEvents();
        SDL_Delay(50);
    }
    char *pref = SDL_GetPrefPath("HieroOCR", "HieroOCR");
    char png[1100];
    snprintf(png, sizeof png, "%scaptura-pantalla.png", pref ? pref : "");
    SDL_free(pref);
    int ok = capture_screen(b, png) == 0;
    if (ok) {
        Doc doc = {0};
        if (doc_open(&doc, png, o) == 0 && doc.np > 0) {
            o->capture = 1;
            o->cap_rect[0] = b.x; o->cap_rect[1] = b.y; o->cap_rect[2] = b.w; o->cap_rect[3] = b.h;
            gui_run(&doc, o, ts);
            o->capture = 0;
        }
        doc_free(&doc);
        remove(png);
    }
    SDL_ShowWindow(win);
    SDL_RaiseWindow(win);
    if (!ok)
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "HieroOCR",
#ifdef __APPLE__
            T("No se ha podido fotografiar la pantalla. Da permiso a HieroOCR en Ajustes del Sistema → "
              "Privacidad y seguridad → Grabación de pantalla, y vuelve a abrirlo."),
#else
            T("No se ha podido fotografiar la pantalla."),
#endif
            win);
}

int floating_run(Options *o, TemplateSet *ts)
{
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");   /* el primer clic ya cuenta */
    float dpi = 96;
    if (SDL_GetDisplayDPI(0, NULL, &dpi, NULL) != 0 || dpi < 50)
        dpi = 96;
    int d = 64;
#ifndef __APPLE__
    if (dpi > 110)
        d = (int)(64 * dpi / 96);
#endif
    int x = -1, y = -1;
    const char *pf = pos_file();
    FILE *f = pf ? fopen(pf, "r") : NULL;
    if (f) {
        if (fscanf(f, "%d %d", &x, &y) != 2)
            x = y = -1;
        fclose(f);
    }
    SDL_Rect db;
    if (SDL_GetDisplayUsableBounds(0, &db) != 0)
        db = (SDL_Rect){0, 0, 1280, 800};
    int visible = 0;
    for (int i = 0; i < SDL_GetNumVideoDisplays() && x >= 0; i++) {
        SDL_Rect r;
        if (SDL_GetDisplayBounds(i, &r) == 0 && x >= r.x && y >= r.y && x + d <= r.x + r.w && y + d <= r.y + r.h)
            visible = 1;
    }
    if (!visible) {   /* abajo a la derecha */
        x = db.x + db.w - d - 24;
        y = db.y + db.h - d - 24;
    }
    Uint32 fl = SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP;
    SDL_Window *win = SDL_CreateShapedWindow("HieroOCR", (unsigned)x, (unsigned)y, (unsigned)d, (unsigned)d, fl);
    SDL_Surface *shape = circle_shape(d);
    if (win && shape) {
        SDL_WindowShapeMode mode;
        mode.mode = ShapeModeBinarizeAlpha;
        mode.parameters.binarizationCutoff = 128;
        if (SDL_SetWindowShape(win, shape, &mode) != 0) {
            SDL_DestroyWindow(win);
            win = NULL;
        }
    }
    if (!win)   /* sin ventanas con forma: cuadrada */
        win = SDL_CreateWindow("HieroOCR", x, y, d, d, fl);
    SDL_FreeSurface(shape);
    if (!win) {
        fprintf(stderr, "No se puede crear la ventana flotante: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    if (!ren)
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) {
        SDL_DestroyWindow(win);
        return 1;
    }
    /* el ojo de Horus (D10), en blanco */
    SDL_Texture *eye = NULL;
    int rw = d, rh = d;
    SDL_GetRendererOutputSize(ren, &rw, &rh);   /* en píxeles (Retina) */
    TTF_Font *hf = o->font ? TTF_OpenFont(o->font, rw * 7 / 10) : NULL;
    if (hf) {
        SDL_Surface *s0 = TTF_RenderGlyph32_Blended(hf, 0x13080, (SDL_Color){255, 255, 255, 255});
        SDL_Surface *s = s0 ? SDL_ConvertSurfaceFormat(s0, SDL_PIXELFORMAT_RGBA32, 0) : NULL;
        if (s) {   /* sólo la tinta, sin el margen de la línea de texto */
            int x0 = s->w, y0 = s->h, x1 = -1, y1 = -1;
            for (int yy = 0; yy < s->h; yy++)
                for (int xx = 0; xx < s->w; xx++)
                    if (((Uint8 *)s->pixels)[(size_t)yy * s->pitch + (size_t)xx * 4 + 3] > 40) {
                        if (xx < x0) x0 = xx;
                        if (xx > x1) x1 = xx;
                        if (yy < y0) y0 = yy;
                        if (yy > y1) y1 = yy;
                    }
            if (x1 >= x0) {
                SDL_Surface *c = SDL_CreateRGBSurfaceWithFormat(0, x1 - x0 + 1, y1 - y0 + 1, 32, SDL_PIXELFORMAT_RGBA32);
                if (c) {
                    SDL_Rect src = {x0, y0, x1 - x0 + 1, y1 - y0 + 1};
                    SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
                    SDL_BlitSurface(s, &src, c, NULL);
                    eye = SDL_CreateTextureFromSurface(ren, c);
                    SDL_FreeSurface(c);
                }
            }
            SDL_FreeSurface(s);
        }
        SDL_FreeSurface(s0);
        TTF_CloseFont(hf);
    }
#if SDL_VERSION_ATLEAST(2, 0, 12)
    if (eye)
        SDL_SetTextureScaleMode(eye, SDL_ScaleModeLinear);
#endif

    const char *test = getenv("HIEROOCR_PRUEBA_FLOTANTE");   /* «captura»: un clic nada más empezar */
    int running = 1, down = 0, moved = 0, gx0 = 0, gy0 = 0, wx0 = 0, wy0 = 0;
    draw_bubble(ren, eye, 0);
    if (test && !strcmp(test, "captura")) {
        draw_bubble(ren, eye, 1);
        capture_and_search(win, o, ts);
        running = 0;
    } else if (o->screenshot) {   /* prueba: un fotograma del botón */
        SDL_Delay(100);
        draw_bubble(ren, eye, 0);
        int w, h;
        SDL_GetRendererOutputSize(ren, &w, &h);
        SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
        if (s && SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) == 0)
            IMG_SavePNG(s, o->screenshot);
        SDL_FreeSurface(s);
        running = 0;
    }
    while (running) {
        SDL_Event e;
        if (!SDL_WaitEventTimeout(&e, 500))
            continue;
        switch (e.type) {
        case SDL_QUIT:
            running = 0;
            break;
        case SDL_KEYDOWN:
            if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_q)
                running = 0;
            else if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_SPACE) {
                draw_bubble(ren, eye, 1);
                capture_and_search(win, o, ts);
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
            if (e.button.button == SDL_BUTTON_RIGHT) {
                running = 0;
            } else if (e.button.button == SDL_BUTTON_LEFT) {
                down = 1;
                moved = 0;
                SDL_GetGlobalMouseState(&gx0, &gy0);
                SDL_GetWindowPosition(win, &wx0, &wy0);
                SDL_CaptureMouse(SDL_TRUE);
            }
            break;
        case SDL_MOUSEMOTION:
            if (down) {
                int gx, gy;
                SDL_GetGlobalMouseState(&gx, &gy);
                if (abs(gx - gx0) + abs(gy - gy0) > 4)
                    moved = 1;
                if (moved)
                    SDL_SetWindowPosition(win, wx0 + gx - gx0, wy0 + gy - gy0);
            }
            break;
        case SDL_MOUSEBUTTONUP:
            if (e.button.button == SDL_BUTTON_LEFT && down) {
                down = 0;
                SDL_CaptureMouse(SDL_FALSE);
                if (moved) {
                    int wx, wy;
                    SDL_GetWindowPosition(win, &wx, &wy);
                    FILE *pfw = pf ? fopen(pf, "w") : NULL;
                    if (pfw) {
                        fprintf(pfw, "%d %d\n", wx, wy);
                        fclose(pfw);
                    }
                } else {
                    draw_bubble(ren, eye, 1);
                    capture_and_search(win, o, ts);
                }
            }
            break;
        case SDL_WINDOWEVENT:
            break;
        }
        draw_bubble(ren, eye, 0);
    }
    if (eye) SDL_DestroyTexture(eye);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    return 0;
}

#endif
