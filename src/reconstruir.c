/*
 * hierorecon - reconstrucción arqueológica y epigráfica: recibe las fotos o
 * escaneos de varios fragmentos de una pieza (estela, relieve, papiro, página)
 * y los encaja.
 *
 *   1. Silueta de cada fragmento: transparencia del PNG o, si no hay, el color
 *      del fondo (bordes de la foto) y un umbral de Otsu sobre la diferencia.
 *   2. Contorno remuestreado y su curvatura.
 *   3. Texto (con el reconocedor y los modelos de hieroocr): dirección de los
 *      renglones, qué lado es «arriba», alto y posición de cada renglón, y los
 *      signos de cada extremo.
 *   4. Para cada par: tramos de borde complementarios (la curvatura de uno es la
 *      del otro con el signo cambiado y recorrida al revés), giro y traslado por
 *      mínimos cuadrados, ajuste fino (ICP) y puntuación: longitud de contacto,
 *      sin solapes, y concordancia del texto (giro de los renglones, rejilla de
 *      renglones, tamaño de los signos y bigramas del corpus de OpenGlyph a través
 *      de la rotura).
 *   5. Montaje: se unen los mejores encajes que no hacen solapar piezas ya puestas.
 *   6. Salida: imagen de la pieza reconstruida, informe y MdC del conjunto.
 */
#define SDL_MAIN_HANDLED
#include "hieroocr.h"

#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>
#include <getopt.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define STEP   3.0f     /* separación de las muestras del contorno (px) */
#define WIN    22       /* media ventana de comparación (muestras) */
#define MAXF   64       /* fragmentos */
#define RC_NCAND  8        /* encajes candidatos por pareja */

typedef struct { double c, s, tx, ty; } Xf;   /* p' = R p + t */

static Xf xf_id(void) { return (Xf){1, 0, 0, 0}; }
static Xf xf_rot(double a, double tx, double ty) { return (Xf){cos(a), sin(a), tx, ty}; }
static void xf_apply(Xf t, double x, double y, double *ox, double *oy)
{
    *ox = t.c * x - t.s * y + t.tx;
    *oy = t.s * x + t.c * y + t.ty;
}
static Xf xf_mul(Xf a, Xf b)   /* a ∘ b */
{
    Xf r;
    r.c = a.c * b.c - a.s * b.s;
    r.s = a.s * b.c + a.c * b.s;
    r.tx = a.c * b.tx - a.s * b.ty + a.tx;
    r.ty = a.s * b.tx + a.c * b.ty + a.ty;
    return r;
}
static Xf xf_inv(Xf a)
{
    Xf r = {a.c, -a.s, 0, 0};
    r.tx = -(a.c * a.tx + a.s * a.ty);
    r.ty = -(-a.s * a.tx + a.c * a.ty);
    return r;
}
static double xf_angle(Xf a) { return atan2(a.s, a.c); }
static double wrap_pi(double a)
{
    while (a > M_PI) a -= 2 * M_PI;
    while (a < -M_PI) a += 2 * M_PI;
    return a;
}

/* Renglón del texto de un fragmento, en coordenadas del fragmento. */
typedef struct {
    double off;          /* posición a lo ancho (sobre la normal al renglón) */
    double a0, a1;       /* extensión a lo largo del renglón */
    int    first, last;  /* id de signo (lista de Gardiner) al principio y al final; -1 */
    char   seq[200];     /* MdC del renglón */
} TLine;

typedef struct {
    char     path[1024];
    int      w, h;
    uint8_t *rgba;
    uint8_t *mask;
    uint16_t *dist;      /* distancia (×3, chaflán) al borde, dentro y fuera */
    int      area;
    float   *cx, *cy, *k;   /* contorno remuestreado y curvatura */
    float   *li;         /* irregularidad local del borde (0: recto, como un borde original) */
    int      nc;
    int     *hstart, *hidx, hw, hh;   /* rejilla (celdas de 8 px) con los puntos del contorno */
    int     *ipts;       /* puntos del interior (cada 4 px), para medir solapes */
    int      nip;
    /* texto */
    int      has_text;
    double   up;         /* giro (rad) que pone el texto derecho: p_derecho = R(up)·p */
    double   q;          /* lado del cuadrado */
    int      vertical;
    TLine    tl[64];
    int      ntl;
    double   qual;       /* puntuación media de los signos (menor = mejor) */
    int      nsig;
    char     mdc[4096];
    /* montaje */
    int      group;
    Xf       g;          /* fragmento -> pieza */
} Frag;

typedef struct {
    int    a, b;         /* b se encaja en a */
    Xf     t;            /* b -> a */
    double score, contact, overlap, txt_angle, txt_grid, pmi;
    int    txt;          /* 1 si se ha usado el texto */
} Match;

static Options g_o;
static TemplateSet g_ts;
static int g_use_text = 1, g_verbose = 0, g_maxdim = 1600;
static int g_bg_set = 0, g_bg[3];
static float g_li = 4.0f;      /* px que se aparta de una recta un borde que cuenta del todo */
static float g_tol = 8.0f;     /* hueco que puede quedar entre dos fragmentos (bordes mellados), px */

/* ---------- imagen ---------- */

static int load_rgba(const char *path, Frag *f)
{
    SDL_Surface *s = IMG_Load(path);
    if (!s) {
        fprintf(stderr, "%s: %s\n", path, IMG_GetError());
        return -1;
    }
    SDL_Surface *c = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(s);
    if (!c)
        return -1;
    int W = c->w, H = c->h;
    double sc = 1.0;
    if (W > g_maxdim || H > g_maxdim)
        sc = (double)g_maxdim / (W > H ? W : H);
    f->w = (int)(W * sc + 0.5);
    f->h = (int)(H * sc + 0.5);
    f->rgba = malloc((size_t)f->w * f->h * 4);
    SDL_LockSurface(c);
    for (int y = 0; y < f->h; y++)
        for (int x = 0; x < f->w; x++) {   /* reducción por promedio de la caja */
            int x0 = (int)(x / sc), x1 = (int)((x + 1) / sc), y0 = (int)(y / sc), y1 = (int)((y + 1) / sc);
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            if (x1 > W) x1 = W;
            if (y1 > H) y1 = H;
            unsigned acc[4] = {0}, n = 0;
            for (int yy = y0; yy < y1; yy++) {
                const uint8_t *row = (const uint8_t *)c->pixels + (size_t)yy * c->pitch;
                for (int xx = x0; xx < x1; xx++, n++)
                    for (int k = 0; k < 4; k++)
                        acc[k] += row[xx * 4 + k];
            }
            for (int k = 0; k < 4; k++)
                f->rgba[((size_t)y * f->w + x) * 4 + k] = (uint8_t)(acc[k] / (n ? n : 1));
        }
    SDL_UnlockSurface(c);
    SDL_FreeSurface(c);
    snprintf(f->path, sizeof f->path, "%s", path);
    return 0;
}

static int otsu256(const unsigned *hist)
{
    double tot = 0, sum = 0;
    for (int i = 0; i < 256; i++) {
        tot += hist[i];
        sum += (double)i * hist[i];
    }
    double wb = 0, sb = 0, best = -1;
    int thr = 128;
    for (int t = 0; t < 256; t++) {
        wb += hist[t];
        if (wb == 0)
            continue;
        double wf = tot - wb;
        if (wf == 0)
            break;
        sb += (double)t * hist[t];
        double mb = sb / wb, mf = (sum - sb) / wf, v = wb * wf * (mb - mf) * (mb - mf);
        if (v > best) {
            best = v;
            thr = t;
        }
    }
    return thr;
}

/* Erosión / dilatación con un disco de radio r (por distancias de chaflán). */
static void chamfer(const uint8_t *src, int W, int H, uint8_t val, uint16_t *d)
{
    /* distancia (×3, 3-4) a los píxeles con src == val */
    for (int i = 0; i < W * H; i++)
        d[i] = src[i] == val ? 0 : 60000;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint16_t *p = &d[(size_t)y * W + x];
            if (x > 0 && p[-1] + 3 < *p) *p = p[-1] + 3;
            if (y > 0) {
                uint16_t *u = p - W;
                if (u[0] + 3 < *p) *p = u[0] + 3;
                if (x > 0 && u[-1] + 4 < *p) *p = u[-1] + 4;
                if (x < W - 1 && u[1] + 4 < *p) *p = u[1] + 4;
            }
        }
    for (int y = H - 1; y >= 0; y--)
        for (int x = W - 1; x >= 0; x--) {
            uint16_t *p = &d[(size_t)y * W + x];
            if (x < W - 1 && p[1] + 3 < *p) *p = p[1] + 3;
            if (y < H - 1) {
                uint16_t *u = p + W;
                if (u[0] + 3 < *p) *p = u[0] + 3;
                if (x < W - 1 && u[1] + 4 < *p) *p = u[1] + 4;
                if (x > 0 && u[-1] + 4 < *p) *p = u[-1] + 4;
            }
        }
}

static void morph(uint8_t *m, int W, int H, int r, int dilate)
{
    uint16_t *d = malloc(sizeof(uint16_t) * (size_t)W * H);
    chamfer(m, W, H, dilate ? 1 : 0, d);
    for (int i = 0; i < W * H; i++)
        m[i] = dilate ? d[i] <= 3 * r : d[i] > 3 * r;
    free(d);
}

/* Se queda con la mayor mancha y rellena sus agujeros. */
static int keep_largest(uint8_t *m, int W, int H)
{
    int *lab = malloc(sizeof(int) * (size_t)W * H), *stack = malloc(sizeof(int) * (size_t)W * H);
    for (int i = 0; i < W * H; i++)
        lab[i] = -1;
    int best = -1, bestn = 0, nl = 0;
    for (int i = 0; i < W * H; i++) {
        if (!m[i] || lab[i] >= 0)
            continue;
        int sp = 0, n = 0;
        stack[sp++] = i;
        lab[i] = nl;
        while (sp) {
            int p = stack[--sp], x = p % W, y = p / W;
            n++;
            int nb[4] = {x > 0 ? p - 1 : -1, x < W - 1 ? p + 1 : -1, y > 0 ? p - W : -1, y < H - 1 ? p + W : -1};
            for (int k = 0; k < 4; k++)
                if (nb[k] >= 0 && m[nb[k]] && lab[nb[k]] < 0) {
                    lab[nb[k]] = nl;
                    stack[sp++] = nb[k];
                }
        }
        if (n > bestn) {
            bestn = n;
            best = nl;
        }
        nl++;
    }
    /* fondo alcanzable desde el borde = fuera; el resto (agujeros) = dentro */
    uint8_t *out = calloc((size_t)W * H, 1);
    int sp = 0;
    for (int x = 0; x < W; x++) {
        int a = x, b = (H - 1) * W + x;
        if (lab[a] != best && !out[a]) { out[a] = 1; stack[sp++] = a; }
        if (lab[b] != best && !out[b]) { out[b] = 1; stack[sp++] = b; }
    }
    for (int y = 0; y < H; y++) {
        int a = y * W, b = y * W + W - 1;
        if (lab[a] != best && !out[a]) { out[a] = 1; stack[sp++] = a; }
        if (lab[b] != best && !out[b]) { out[b] = 1; stack[sp++] = b; }
    }
    while (sp) {
        int p = stack[--sp], x = p % W, y = p / W;
        int nb[4] = {x > 0 ? p - 1 : -1, x < W - 1 ? p + 1 : -1, y > 0 ? p - W : -1, y < H - 1 ? p + W : -1};
        for (int k = 0; k < 4; k++)
            if (nb[k] >= 0 && !out[nb[k]] && lab[nb[k]] != best) {
                out[nb[k]] = 1;
                stack[sp++] = nb[k];
            }
    }
    int area = 0;
    for (int i = 0; i < W * H; i++) {
        m[i] = !out[i];
        area += m[i];
    }
    free(out);
    free(lab);
    free(stack);
    return area;
}

static int make_mask(Frag *f)
{
    int W = f->w, H = f->h;
    f->mask = calloc((size_t)W * H, 1);
    int transp = 0;
    for (int i = 0; i < W * H; i++)
        transp += f->rgba[i * 4 + 3] < 128;
    if (transp > W * H / 50) {   /* PNG con transparencia */
        for (int i = 0; i < W * H; i++)
            f->mask[i] = f->rgba[i * 4 + 3] >= 128;
    } else {
        int bg[3];
        if (g_bg_set) {
            memcpy(bg, g_bg, sizeof bg);
        } else {   /* mediana de la franja del borde */
            int band = (W < H ? W : H) / 40 + 2;
            unsigned hist[3][256] = {{0}};
            unsigned n = 0;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    if (x >= band && x < W - band && y >= band && y < H - band)
                        continue;
                    for (int k = 0; k < 3; k++)
                        hist[k][f->rgba[((size_t)y * W + x) * 4 + k]]++;
                    n++;
                }
            for (int k = 0; k < 3; k++) {
                unsigned acc = 0;
                int v = 0;
                while (v < 255 && acc + hist[k][v] < n / 2)
                    acc += hist[k][v++];
                bg[k] = v;
            }
        }
        unsigned hist[256] = {0};
        uint8_t *d = malloc((size_t)W * H);
        for (int i = 0; i < W * H; i++) {
            int s = 0;
            for (int k = 0; k < 3; k++)
                s += abs(f->rgba[i * 4 + k] - bg[k]);
            s = s > 255 ? 255 : s;
            d[i] = (uint8_t)s;
            hist[s]++;
        }
        int thr = otsu256(hist);
        if (thr < 18)
            thr = 18;
        for (int i = 0; i < W * H; i++)
            f->mask[i] = d[i] > thr;
        free(d);
        morph(f->mask, W, H, 3, 1);
        morph(f->mask, W, H, 3, 0);   /* cierre: une la tinta oscura con la piedra */
        morph(f->mask, W, H, 2, 0);
        morph(f->mask, W, H, 2, 1);   /* apertura: fuera el polvo del fondo */
    }
    f->area = keep_largest(f->mask, W, H);
    return f->area > 200 ? 0 : -1;
}

/* ---------- contorno ---------- */

static int trace_contour(const Frag *f, float **ox, float **oy)
{
    int W = f->w, H = f->h, start = -1;
    *ox = *oy = NULL;
    for (int i = 0; i < W * H && start < 0; i++)
        if (f->mask[i])
            start = i;
    if (start < 0)
        return 0;
    /* Moore: vecinos en sentido horario empezando por el oeste */
    static const int dx[8] = {-1, -1, 0, 1, 1, 1, 0, -1}, dy[8] = {0, -1, -1, -1, 0, 1, 1, 1};
    int cap = 4096, n = 0;
    float *xs = malloc(sizeof(float) * cap), *ys = malloc(sizeof(float) * cap);
    int x = start % W, y = start / W, dir = 4, sx = x, sy = y, guard = 0;   /* como si se llegara hacia el este */
    do {
        if (n == cap) {
            cap *= 2;
            xs = realloc(xs, sizeof(float) * cap);
            ys = realloc(ys, sizeof(float) * cap);
        }
        xs[n] = (float)x;
        ys[n] = (float)y;
        n++;
        int found = 0;
        for (int k = 0; k < 8; k++) {
            int d = (dir + 5 + k) % 8, nx = x + dx[d], ny = y + dy[d];   /* desde el vecino de detrás, en sentido horario */
            if (nx >= 0 && ny >= 0 && nx < W && ny < H && f->mask[(size_t)ny * W + nx]) {
                x = nx;
                y = ny;
                dir = d;
                found = 1;
                break;
            }
        }
        if (!found)
            break;
    } while ((x != sx || y != sy) && ++guard < 4 * W * H);
    *ox = xs;
    *oy = ys;
    return n;
}

static void build_contour(Frag *f)
{
    float *xs, *ys;
    int n = trace_contour(f, &xs, &ys);
    if (n < 10) {
        free(xs);
        free(ys);
        f->nc = 0;
        return;
    }
    /* suavizado (gaussiana σ = 2 muestras, circular) */
    float *sx = malloc(sizeof(float) * n), *sy = malloc(sizeof(float) * n);
    /* σ: la mitad del hueco admitido (los detalles más finos no se conservan en una rotura mellada) */
    float sig = g_tol / 2 > 1.5f ? g_tol / 2 : 1.5f;
    int R = (int)(3 * sig);
    float *w = malloc(sizeof(float) * (2 * R + 1)), ws = 0;
    for (int k = -R; k <= R; k++)
        ws += w[k + R] = expf(-(float)(k * k) / (2 * sig * sig));
    for (int i = 0; i < n; i++) {
        float ax = 0, ay = 0;
        for (int k = -R; k <= R; k++) {
            int j = ((i + k) % n + n) % n;
            ax += w[k + R] * xs[j];
            ay += w[k + R] * ys[j];
        }
        sx[i] = ax / ws;
        sy[i] = ay / ws;
    }
    free(w);
    /* sentido: área con signo positiva (en coordenadas de imagen, y hacia abajo) */
    double area = 0;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += (double)sx[i] * sy[j] - (double)sx[j] * sy[i];
    }
    if (area < 0)
        for (int i = 0; i < n / 2; i++) {
            float t = sx[i]; sx[i] = sx[n - 1 - i]; sx[n - 1 - i] = t;
            t = sy[i]; sy[i] = sy[n - 1 - i]; sy[n - 1 - i] = t;
        }
    /* remuestreo cada STEP px */
    double len = 0;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        len += hypot(sx[j] - sx[i], sy[j] - sy[i]);
    }
    int m = (int)(len / STEP);
    f->cx = malloc(sizeof(float) * (m + 1));
    f->cy = malloc(sizeof(float) * (m + 1));
    f->k = malloc(sizeof(float) * (m + 1));
    int seg = 0;
    double acc = 0, segl = hypot(sx[1 % n] - sx[0], sy[1 % n] - sy[0]);
    for (int i = 0; i < m; i++) {
        double target = i * STEP;
        while (acc + segl < target && seg < n) {
            acc += segl;
            seg++;
            int a = seg % n, b = (seg + 1) % n;
            segl = hypot(sx[b] - sx[a], sy[b] - sy[a]);
        }
        int a = seg % n, b = (seg + 1) % n;
        double t = segl > 0 ? (target - acc) / segl : 0;
        f->cx[i] = (float)(sx[a] + t * (sx[b] - sx[a]));
        f->cy[i] = (float)(sy[a] + t * (sy[b] - sy[a]));
    }
    f->nc = m;
    /* curvatura: giro entre los tramos (i-d, i) e (i, i+d) */
    int d = (int)(g_tol / STEP + 0.5) > 2 ? (int)(g_tol / STEP + 0.5) : 2;   /* escala de la curvatura */
    float *kr = malloc(sizeof(float) * m);
    for (int i = 0; i < m; i++) {
        int a = (i - d + m) % m, b = (i + d) % m;
        double a1 = atan2(f->cy[i] - f->cy[a], f->cx[i] - f->cx[a]);
        double a2 = atan2(f->cy[b] - f->cy[i], f->cx[b] - f->cx[i]);
        kr[i] = (float)wrap_pi(a2 - a1);
    }
    for (int i = 0; i < m; i++) {
        float s = 0;
        for (int k = -1; k <= 1; k++)
            s += kr[((i + k) % m + m) % m];
        f->k[i] = s / 3;
    }
    free(kr);
    /* lo que se aparta el borde de una recta en ±45 px: un borde original (aserrado,
     * labrado, el canto de la página) es casi recto; una rotura, no */
    f->li = malloc(sizeof(float) * (m ? m : 1));
    for (int i = 0; i < m; i++) {
        int a = ((i - 15) % m + m) % m, b = (i + 15) % m;
        double ax = f->cx[a], ay = f->cy[a], dx = f->cx[b] - ax, dy = f->cy[b] - ay, L = hypot(dx, dy) + 1e-9;
        float mx = 0;
        for (int k = -15; k <= 15; k += 3) {
            int j = ((i + k) % m + m) % m;
            float d = (float)fabs((f->cx[j] - ax) * dy - (f->cy[j] - ay) * dx) / (float)L;
            if (d > mx)
                mx = d;
        }
        f->li[i] = mx;
    }
    /* rejilla para buscar el punto del contorno más cercano */
    f->hw = f->w / 8 + 1;
    f->hh = f->h / 8 + 1;
    f->hstart = calloc((size_t)f->hw * f->hh + 1, sizeof(int));
    f->hidx = malloc(sizeof(int) * (size_t)(m ? m : 1));
    for (int i = 0; i < m; i++) {
        int cx = (int)f->cx[i] / 8, cy = (int)f->cy[i] / 8;
        cx = cx < 0 ? 0 : cx >= f->hw ? f->hw - 1 : cx;
        cy = cy < 0 ? 0 : cy >= f->hh ? f->hh - 1 : cy;
        f->hstart[cy * f->hw + cx + 1]++;
    }
    for (int c = 0; c < f->hw * f->hh; c++)
        f->hstart[c + 1] += f->hstart[c];
    int *fill = calloc((size_t)f->hw * f->hh, sizeof(int));
    for (int i = 0; i < m; i++) {
        int cx = (int)f->cx[i] / 8, cy = (int)f->cy[i] / 8;
        cx = cx < 0 ? 0 : cx >= f->hw ? f->hw - 1 : cx;
        cy = cy < 0 ? 0 : cy >= f->hh ? f->hh - 1 : cy;
        int c = cy * f->hw + cx;
        f->hidx[f->hstart[c] + fill[c]++] = i;
    }
    free(fill);
    free(xs);
    free(ys);
    free(sx);
    free(sy);
}

static void build_maps(Frag *f)
{
    int W = f->w, H = f->h;
    /* distancia al borde: a los píxeles del borde (dentro con un vecino fuera) */
    uint8_t *edge = calloc((size_t)W * H, 1);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int i = y * W + x;
            if (!f->mask[i])
                continue;
            if (x == 0 || y == 0 || x == W - 1 || y == H - 1 || !f->mask[i - 1] || !f->mask[i + 1] ||
                !f->mask[i - W] || !f->mask[i + W])
                edge[i] = 1;
        }
    f->dist = malloc(sizeof(uint16_t) * (size_t)W * H);
    chamfer(edge, W, H, 1, f->dist);
    free(edge);
    int cap = 1024, n = 0;
    f->ipts = malloc(sizeof(int) * 2 * cap);
    for (int y = 2; y < H; y += 4)
        for (int x = 2; x < W; x += 4) {
            int i = y * W + x;
            if (!f->mask[i] || f->dist[i] < 3 * (g_tol + 4))
                continue;
            if (n == cap) {
                cap *= 2;
                f->ipts = realloc(f->ipts, sizeof(int) * 2 * cap);
            }
            f->ipts[2 * n] = x;
            f->ipts[2 * n + 1] = y;
            n++;
        }
    f->nip = n;
}

/* ---------- texto ---------- */

/* Gris del fragmento, con el fondo pintado del tono medio de la pieza. */
static uint8_t frag_gray(const Frag *f, int i)
{
    const uint8_t *p = &f->rgba[i * 4];
    return (uint8_t)((p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8);
}

/* Giro de la imagen del fragmento: destino (w2×h2) <- origen rotado a alrededor de
 * su centro; fuera de la silueta, el gris medio. */
static void rotate_gray(const Frag *f, double a, uint8_t fill, Gray *out, double *ocx, double *ocy)
{
    double c = cos(a), s = sin(a);
    int W = f->w, H = f->h;
    double hw = fabs(W * c) + fabs(H * s), hh = fabs(W * s) + fabs(H * c);
    out->w = (int)ceil(hw) + 2;
    out->h = (int)ceil(hh) + 2;
    out->px = malloc((size_t)out->w * out->h);
    double cx = W / 2.0, cy = H / 2.0, ox = out->w / 2.0, oy = out->h / 2.0;
    for (int y = 0; y < out->h; y++)
        for (int x = 0; x < out->w; x++) {
            /* destino = R(a)(origen - c) + o  =>  origen = R(-a)(destino - o) + c */
            double dx = x - ox, dy = y - oy;
            int sx = (int)floor(c * dx + s * dy + cx + 0.5), sy = (int)floor(-s * dx + c * dy + cy + 0.5);
            uint8_t v = fill;
            if (sx >= 0 && sy >= 0 && sx < W && sy < H && f->mask[(size_t)sy * W + sx])
                v = frag_gray(f, sy * W + sx);
            out->px[(size_t)y * out->w + x] = v;
        }
    *ocx = ox;
    *ocy = oy;
}

/* Dirección de los renglones (mod 180°): el giro que deja la tinta en bandas más
 * marcadas (máxima energía del perfil de proyección). */
static double text_axis(const Frag *f, uint8_t *fill)
{
    int W = f->w, H = f->h;
    unsigned hist[256] = {0};
    for (int i = 0; i < W * H; i++)
        if (f->mask[i] && f->dist[i] > 3 * 4)
            hist[frag_gray(f, i)]++;
    int thr = otsu256(hist);
    unsigned below = 0, tot = 0, acc = 0;
    int med = 128;
    for (int v = 0; v < 256; v++) {
        tot += hist[v];
        if (v <= thr)
            below += hist[v];
    }
    for (int v = 0; v < 256; v++) {
        acc += hist[v];
        if (acc >= tot / 2) {
            med = v;
            break;
        }
    }
    *fill = (uint8_t)med;
    int dark = below <= tot - below;   /* la tinta es la clase minoritaria */
    int cap = 20000, n = 0;
    float *px = malloc(sizeof(float) * 2 * cap);
    int stride = 1;
    while ((W / stride) * (H / stride) > 400000)
        stride++;
    for (int y = 0; y < H; y += stride)
        for (int x = 0; x < W; x += stride) {
            int i = y * W + x;
            if (!f->mask[i] || f->dist[i] < 3 * 4)
                continue;
            int g = frag_gray(f, i);
            if ((dark && g > thr) || (!dark && g <= thr))
                continue;
            if (n == cap) {
                cap *= 2;
                px = realloc(px, sizeof(float) * 2 * cap);
            }
            px[2 * n] = (float)x;
            px[2 * n + 1] = (float)y;
            n++;
        }
    double best = 0, besta = 0;
    int nb = (int)(hypot(W, H) / 2) + 4;
    float *bins = malloc(sizeof(float) * nb);
    for (int pass = 0; pass < 2; pass++) {
        double a0 = pass ? besta - 1.0 : 0, a1 = pass ? besta + 1.0 : 179.5, da = pass ? 0.1 : 0.5;
        for (double ad = a0; ad <= a1; ad += da) {
            double a = ad * M_PI / 180, nx = -sin(a), ny = cos(a);
            memset(bins, 0, sizeof(float) * nb);
            for (int i = 0; i < n; i++) {
                int b = (int)((px[2 * i] * nx + px[2 * i + 1] * ny) / 2.0 + nb / 2);
                if (b >= 0 && b < nb)
                    bins[b] += 1;
            }
            double e = 0;
            for (int b = 0; b < nb; b++)
                e += (double)bins[b] * bins[b];
            if (e > best) {
                best = e;
                besta = ad;
            }
        }
    }
    free(bins);
    free(px);
    return besta * M_PI / 180;
}

/* Reconoce el texto con el fragmento girado up; devuelve la puntuación media. */
static double ocr_at(Frag *f, double up, uint8_t fill, Page *p, char *tmpdir, double *rcx, double *rcy)
{
    Gray g;
    rotate_gray(f, up, fill, &g, rcx, rcy);
    char path[900];
    snprintf(path, sizeof path, "%s/frag.bmp", tmpdir);
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, g.w, g.h, 24, SDL_PIXELFORMAT_RGB24);
    SDL_LockSurface(s);
    for (int y = 0; y < g.h; y++) {
        uint8_t *row = (uint8_t *)s->pixels + (size_t)y * s->pitch;
        for (int x = 0; x < g.w; x++)
            row[3 * x] = row[3 * x + 1] = row[3 * x + 2] = g.px[(size_t)y * g.w + x];
    }
    SDL_UnlockSurface(s);
    SDL_SaveBMP(s, path);
    SDL_FreeSurface(s);
    free(g.px);
    memset(p, 0, sizeof *p);
    snprintf(p->path, sizeof p->path, "%s", path);
    p->pageno = 1;
    p->roi = (Rect){0, 0, -1, -1};
    if (process_page(p, &g_o, &g_ts) != 0)
        return 1e9;
    double sum = 0;
    int n = 0;
    for (int i = 0; i < p->ng; i++)
        if (p->g[i].alive) {
            sum += p->g[i].score;
            n++;
        }
    return n >= 4 ? sum / n : 1e9;
}

/* Punto de la imagen girada (y enderezada por hieroocr) -> fragmento. */
typedef struct { double up, rcx, rcy, skew, scx, scy; int W, H; } TxMap;
static void tx_to_frag(const TxMap *m, double x, double y, double *ox, double *oy)
{
    if (m->skew != 0) {   /* deshace el enderezado de hieroocr */
        double a = m->skew * M_PI / 180, c = cos(a), s = sin(a), dx = x - m->scx, dy = y - m->scy;
        x = dx * c - dy * s + m->scx;
        y = dx * s + dy * c + m->scy;
    }
    double c = cos(m->up), s = sin(m->up), dx = x - m->rcx, dy = y - m->rcy;
    *ox = c * dx + s * dy + m->W / 2.0;
    *oy = -s * dx + c * dy + m->H / 2.0;
}

static void analyse_text(Frag *f, char *tmpdir)
{
    uint8_t fill;
    double axis = text_axis(f, &fill);
    /* renglones horizontales: girar -axis; y probar también al revés (180°) */
    double best = 1e9, bup = 0;
    Page bp;
    memset(&bp, 0, sizeof bp);
    double brcx = 0, brcy = 0;
    for (int flip = 0; flip < 4; flip++) {   /* renglones horizontales o verticales, derecho o al revés */
        double up = -axis + flip * M_PI / 2, rcx, rcy;
        Page p;
        double q = ocr_at(f, up, fill, &p, tmpdir, &rcx, &rcy);
        if (g_verbose)
            fprintf(stderr, "  %s: eje a %.1f°, girado %d°: %d signos, puntuación media %.3f\n", f->path,
                    axis * 180 / M_PI, flip * 90, p.ng, q);
        if (q < best) {
            if (bp.processed)
                page_free(&bp);
            bp = p;
            best = q;
            bup = up;
            brcx = rcx;
            brcy = rcy;
        } else {
            page_free(&p);
        }
    }
    int alive = 0;
    for (int i = 0; bp.processed && i < bp.ng; i++)
        alive += bp.g[i].alive;
    if (best >= 1e8 || !bp.processed || bp.nlines == 0 || alive < 15) {   /* poco texto: no es fiable */
        if (bp.processed)
            page_free(&bp);
        f->has_text = 0;
        return;
    }
    f->has_text = 1;
    f->up = bup;
    f->qual = best;
    TxMap m = {bup, brcx, brcy, bp.skew, bp.skew_cx, bp.skew_cy, f->w, f->h};
    f->up = wrap_pi(bup - bp.skew * M_PI / 180);   /* el enderezado también cuenta */
    double qs[64];
    int nq = 0, nvert = 0;
    f->ntl = 0;
    f->nsig = 0;
    for (int i = 0; i < bp.ng; i++)
        f->nsig += bp.g[i].alive;
    Str out = {0};
    page_to_mdc(&bp, &g_o, &out, 1);
    snprintf(f->mdc, sizeof f->mdc, "%s", out.s ? out.s : "");
    free(out.s);
    int *ord = malloc(sizeof(int) * (size_t)(bp.ng + 1));
    double ca = cos(f->up), sa = sin(f->up);
    for (int L = 0; L < bp.nlines && f->ntl < 64; L++) {
        const Line *ln = &bp.lines[L];
        nvert += ln->vertical;
        if (nq < 64)
            qs[nq++] = ln->q;
        /* centro y extremos del renglón, al fragmento y luego al marco «derecho» */
        double x0, y0, x1, y1;
        double mx = (ln->r.x0 + ln->r.x1) / 2.0, my = (ln->r.y0 + ln->r.y1) / 2.0;
        if (ln->vertical) {
            tx_to_frag(&m, mx, ln->r.y0, &x0, &y0);
            tx_to_frag(&m, mx, ln->r.y1, &x1, &y1);
        } else {
            tx_to_frag(&m, ln->r.x0, my, &x0, &y0);
            tx_to_frag(&m, ln->r.x1, my, &x1, &y1);
        }
        /* en el marco derecho: u = R(up)·p */
        double u0x = ca * x0 - sa * y0, u0y = sa * x0 + ca * y0, u1x = ca * x1 - sa * y1, u1y = sa * x1 + ca * y1;
        TLine *t = &f->tl[f->ntl++];
        if (ln->vertical) {
            t->off = (u0x + u1x) / 2;
            t->a0 = fmin(u0y, u1y);
            t->a1 = fmax(u0y, u1y);
        } else {
            t->off = (u0y + u1y) / 2;
            t->a0 = fmin(u0x, u1x);
            t->a1 = fmax(u0x, u1x);
        }
        int n = line_glyph_order(&bp, L, &g_o, ord);
        t->first = t->last = -1;
        t->seq[0] = 0;
        if (n > 0) {
            int a = ord[0], b = ord[n - 1];
            if (ln->rtl && !ln->vertical) {   /* el orden de lectura va de derecha a izquierda */
                int tmp = a; a = b; b = tmp;
            }
            /* first = el del lado de a0 (izquierda / arriba), last = el del lado de a1 */
            t->first = bp.g[a].code[0] ? sign_id_find(bp.g[a].code) : -1;
            t->last = bp.g[b].code[0] ? sign_id_find(bp.g[b].code) : -1;
            for (int k = 0; k < n && strlen(t->seq) < sizeof t->seq - 12; k++) {
                strcat(t->seq, k ? "-" : "");
                strcat(t->seq, bp.g[ord[k]].code[0] ? bp.g[ord[k]].code : "?");
            }
        }
    }
    free(ord);
    f->vertical = 2 * nvert > bp.nlines;
    /* mediana del cuadrado */
    for (int i = 0; i < nq; i++)
        for (int j = i + 1; j < nq; j++)
            if (qs[j] < qs[i]) { double t = qs[i]; qs[i] = qs[j]; qs[j] = t; }
    f->q = nq ? qs[nq / 2] : 0;
    page_free(&bp);
}

/* ---------- encaje de dos fragmentos ---------- */

/* Punto del contorno de a más cercano a (x, y), a menos de maxd; -1 si no hay. */
static int nearest_pt(const Frag *a, double x, double y, double maxd, double *d2)
{
    int gx = (int)x / 8, gy = (int)y / 8, r = (int)(maxd / 8) + 1, bj = -1;
    double bd = maxd * maxd;
    for (int cy = gy - r; cy <= gy + r; cy++)
        for (int cx = gx - r; cx <= gx + r; cx++) {
            if (cx < 0 || cy < 0 || cx >= a->hw || cy >= a->hh)
                continue;
            int c = cy * a->hw + cx;
            for (int q = a->hstart[c]; q < a->hstart[c + 1]; q++) {
                int j = a->hidx[q];
                double dx = a->cx[j] - x, dy = a->cy[j] - y, d = dx * dx + dy * dy;
                if (d < bd) {
                    bd = d;
                    bj = j;
                }
            }
        }
    if (d2)
        *d2 = bd;
    return bj;
}

/* Puntuación del encaje de b en a con la transformación t (b -> a). */
static void evaluate(const Frag *a, const Frag *b, Xf t, double *contact, double *overlap)
{
    const int tol = (int)(3 * (g_tol > 4 ? g_tol : 4));   /* en unidades de chaflán (×3) */
    float nct = 0;
    for (int i = 0; i < b->nc; i++) {
        double x, y;
        xf_apply(t, b->cx[i], b->cy[i], &x, &y);
        int ix = (int)(x + 0.5), iy = (int)(y + 0.5);
        if (ix < 0 || iy < 0 || ix >= a->w || iy >= a->h)
            continue;
        if (a->dist[(size_t)iy * a->w + ix] > tol)
            continue;
        /* un punto de contacto vale si los bordes son complementarios: tangentes opuestas
         * (se recorren en sentidos contrarios) y curvaturas opuestas (lo convexo de uno
         * en lo cóncavo del otro); dos bordes convexos que se rozan no encajan */
        double d2;
        int j = nearest_pt(a, x, y, g_tol + 2, &d2);
        if (j < 0)
            continue;
        int i0 = (i + b->nc - 2) % b->nc, i1 = (i + 2) % b->nc, j0 = (j + a->nc - 2) % a->nc, j1 = (j + 2) % a->nc;
        double tbx = b->cx[i1] - b->cx[i0], tby = b->cy[i1] - b->cy[i0];
        double rbx = t.c * tbx - t.s * tby, rby = t.s * tbx + t.c * tby;
        double tax = a->cx[j1] - a->cx[j0], tay = a->cy[j1] - a->cy[j0];
        double dot = (rbx * tax + rby * tay) / (hypot(rbx, rby) * hypot(tax, tay) + 1e-9);
        double wt = dot < 0 ? -dot : 0;
        double kk = a->k[j] + b->k[i];
        double wk = exp(-(kk / 0.15) * (kk / 0.15));
        double wd = 1 - d2 / ((g_tol + 2) * (g_tol + 2));
        nct += (float)(fmin(1.0, b->li[i] / g_li) * wt * wk * wd);   /* recto (borde original) apenas cuenta */
    }
    int ov = 0;
    for (int i = 0; i < b->nip; i++) {
        double x, y;
        xf_apply(t, b->ipts[2 * i], b->ipts[2 * i + 1], &x, &y);
        int ix = (int)(x + 0.5), iy = (int)(y + 0.5);
        if (ix < 0 || iy < 0 || ix >= a->w || iy >= a->h)
            continue;
        size_t k = (size_t)iy * a->w + ix;
        if (a->mask[k] && a->dist[k] > 3 * (g_tol + 2))
            ov++;
    }
    Xf ti = xf_inv(t);
    int ov2 = 0;
    for (int i = 0; i < a->nip; i++) {
        double x, y;
        xf_apply(ti, a->ipts[2 * i], a->ipts[2 * i + 1], &x, &y);
        int ix = (int)(x + 0.5), iy = (int)(y + 0.5);
        if (ix < 0 || iy < 0 || ix >= b->w || iy >= b->h)
            continue;
        size_t k = (size_t)iy * b->w + ix;
        if (b->mask[k] && b->dist[k] > 3 * (g_tol + 2))
            ov2++;
    }
    double fo1 = b->nip ? (double)ov / b->nip : 0, fo2 = a->nip ? (double)ov2 / a->nip : 0;
    *contact = nct * STEP;
    *overlap = fo1 > fo2 ? fo1 : fo2;
}

/* Giro y traslado de mínimos cuadrados que lleva los puntos (bx,by) a (ax,ay). */
static Xf kabsch(const double *ax, const double *ay, const double *bx, const double *by, int n)
{
    double ma[2] = {0}, mb[2] = {0};
    for (int i = 0; i < n; i++) {
        ma[0] += ax[i]; ma[1] += ay[i];
        mb[0] += bx[i]; mb[1] += by[i];
    }
    for (int k = 0; k < 2; k++) {
        ma[k] /= n;
        mb[k] /= n;
    }
    double sxx = 0, sxy = 0;
    for (int i = 0; i < n; i++) {
        double px = bx[i] - mb[0], py = by[i] - mb[1], qx = ax[i] - ma[0], qy = ay[i] - ma[1];
        sxx += px * qx + py * qy;
        sxy += px * qy - py * qx;
    }
    double ang = atan2(sxy, sxx);
    Xf t = xf_rot(ang, 0, 0);
    t.tx = ma[0] - (t.c * mb[0] - t.s * mb[1]);
    t.ty = ma[1] - (t.s * mb[0] + t.c * mb[1]);
    return t;
}

/* Ajuste fino: puntos del contorno de b cerca del de a -> su punto más cercano. */
static Xf icp(const Frag *a, const Frag *b, Xf t)
{
    double *ax = malloc(sizeof(double) * b->nc * 4), *ay = ax + b->nc, *bx = ay + b->nc, *by = bx + b->nc;
    for (int it = 0; it < 8; it++) {
        int n = 0;
        for (int i = 0; i < b->nc; i++) {
            double x, y;
            xf_apply(t, b->cx[i], b->cy[i], &x, &y);
            int ix = (int)(x + 0.5), iy = (int)(y + 0.5);
            if (ix < 0 || iy < 0 || ix >= a->w || iy >= a->h || a->dist[(size_t)iy * a->w + ix] > 3 * (2 * g_tol + 4))
                continue;
            /* el punto más cercano del contorno de a (búsqueda en el vecindario de índices) */
            double bd = 1e18;
            int bj = -1, gx = ix / 8, gy = iy / 8;
            for (int cy = gy - 2; cy <= gy + 2; cy++)
                for (int cx = gx - 2; cx <= gx + 2; cx++) {
                    if (cx < 0 || cy < 0 || cx >= a->hw || cy >= a->hh)
                        continue;
                    int c = cy * a->hw + cx;
                    for (int q = a->hstart[c]; q < a->hstart[c + 1]; q++) {
                        int j = a->hidx[q];
                        double dx = a->cx[j] - x, dy = a->cy[j] - y, d = dx * dx + dy * dy;
                        if (d < bd) {
                            bd = d;
                            bj = j;
                        }
                    }
                }
            if (bj < 0 || bd > (2 * g_tol + 4) * (2 * g_tol + 4))
                continue;
            ax[n] = a->cx[bj];
            ay[n] = a->cy[bj];
            bx[n] = b->cx[i];
            by[n] = b->cy[i];
            n++;
        }
        if (n < 8)
            break;
        t = kabsch(ax, ay, bx, by, n);
    }
    free(ax);
    return t;
}

/* Concordancia del texto en el encaje t (b -> a): renglones con el mismo giro,
 * en la misma rejilla, signos del mismo tamaño y bigramas a través de la rotura. */
static double text_agreement(const Frag *a, const Frag *b, Xf t, double *angle_ok, double *grid_ok, double *pmi)
{
    *angle_ok = *grid_ok = *pmi = 0;
    if (!a->has_text || !b->has_text || a->vertical != b->vertical)
        return 1.0;
    /* giro: los renglones de los dos, paralelos (módulo 180°: el «arriba» que da el
     * reconocimiento puede salir al revés en un fragmento pequeño) */
    double rel = wrap_pi(a->up + xf_angle(t) - b->up);
    double e = fabs(rel) * 180 / M_PI;
    if (e > 90)
        e = 180 - e;
    *angle_ok = exp(-(e / 6) * (e / 6));
    /* rejilla de renglones (en el marco derecho de a) */
    double q = (a->q + b->q) / 2;
    if (q <= 0)
        return 0.6 + 0.6 * *angle_ok;
    double size = fabs(a->q - b->q) / q;
    double ca = cos(a->up), sa = sin(a->up), cb = cos(b->up), sb = sin(b->up);
    /* paso de b-derecho a a-derecho: Ua = R(up_a) · T · R(-up_b) */
    Xf rb_inv = xf_rot(-b->up, 0, 0), ra = xf_rot(a->up, 0, 0);
    Xf m = xf_mul(ra, xf_mul(t, rb_inv));
    (void)ca; (void)sa; (void)cb; (void)sb;
    double sum = 0, psum = 0;
    int n = 0, np = 0;
    for (int i = 0; i < b->ntl; i++) {
        const TLine *lb = &b->tl[i];
        double cx = a->vertical ? lb->off : (lb->a0 + lb->a1) / 2, cy = a->vertical ? (lb->a0 + lb->a1) / 2 : lb->off;
        double x, y;
        xf_apply(m, cx, cy, &x, &y);
        double off = a->vertical ? x : y, along = a->vertical ? y : x;
        double best = 1e9;
        int bj = -1;
        for (int j = 0; j < a->ntl; j++) {
            double d = fabs(off - a->tl[j].off);
            if (d < best) {
                best = d;
                bj = j;
            }
        }
        if (bj < 0)
            continue;
        sum += exp(-(best / (0.18 * q)) * (best / (0.18 * q)));
        n++;
        if (best < 0.3 * q && lm_ready()) {   /* el renglón sigue de un fragmento al otro */
            const TLine *la = &a->tl[bj];
            double ca2 = (la->a0 + la->a1) / 2;
            int s1, s2;
            if (along > ca2) { s1 = la->last; s2 = lb->first; }
            else { s1 = lb->last; s2 = la->first; }
            if (s1 >= 0 && s2 >= 0) {
                psum += lm_unigram_cost(s2) - lm_pair_cost(s1, s2);
                np++;
            }
        }
    }
    *grid_ok = n ? sum / n : 0;
    *pmi = np ? psum / np : 0;
    /* el texto confirma o desmiente, pero no decide solo: renglones paralelos y
     * equidistantes encajan también desplazados un renglón */
    double f = 0.8 + 0.4 * (*angle_ok) * (*grid_ok);
    if (*angle_ok < 0.2)
        f *= a->nsig >= 25 && b->nsig >= 25 ? 0.2 : 0.5;    /* renglones que se cruzan */
    else if (a->ntl >= 2 && b->ntl >= 2 && *grid_ok < 0.35)
        f *= 0.5;    /* los renglones de uno caen entre los del otro */
    if (size > 0.25)
        f *= 0.7;
    double pm = *pmi > 4 ? 4 : *pmi < -2 ? -2 : *pmi;
    return f * (1 + 0.04 * pm);
}

static int cmp_match(const void *x, const void *y)
{
    double a = ((const Match *)x)->score, b = ((const Match *)y)->score;
    return (a < b) - (a > b);
}

/* Mejores encajes de b en a. */
static int match_pair(const Frag *a, const Frag *b, int ia, int ib, Match *out, int max)
{
    int na = a->nc, nb = b->nc;
    if (na < 2 * WIN + 4 || nb < 2 * WIN + 4)
        return 0;
    /* información de cada ventana: sin curvas no se puede encajar (bordes rectos) */
    float *infa = malloc(sizeof(float) * na), *infb = malloc(sizeof(float) * nb);
    for (int i = 0; i < na; i++) {
        float s = 0;
        for (int k = -WIN; k <= WIN; k++)
            s += fabsf(a->k[((i + k) % na + na) % na]);
        infa[i] = s;
    }
    for (int j = 0; j < nb; j++) {
        float s = 0;
        for (int k = -WIN; k <= WIN; k++)
            s += fabsf(b->k[((j + k) % nb + nb) % nb]);
        infb[j] = s;
    }
    typedef struct { float c; int i, j; } Seed;
    enum { NS = 40 };
    Seed seeds[NS];
    int ns = 0;
    for (int i = 0; i < na; i += 2) {
        if (infa[i] < 0.9f)
            continue;
        for (int j = 0; j < nb; j += 2) {
            if (infb[j] < 0.9f)
                continue;
            float c = 0, norm = infa[i] + infb[j], lim = ns == NS ? seeds[NS - 1].c * norm : 1e30f;
            for (int k = -WIN; k <= WIN; k += 2) {
                float d = a->k[((i + k) % na + na) % na] + b->k[((j - k) % nb + nb) % nb];
                c += d * d;
                if (c > lim)
                    break;
            }
            if (c > lim)
                continue;
            c /= norm;   /* relativo a lo curvo que es el tramo */
            if (ns < NS || c < seeds[ns - 1].c) {
                /* supresión de no máximos: si hay una semilla casi igual, quedarse con la mejor */
                int dup = -1;
                for (int s = 0; s < ns; s++)
                    if (abs(seeds[s].i - i) < WIN && abs(seeds[s].j - j) < WIN) {
                        dup = s;
                        break;
                    }
                if (dup >= 0) {
                    if (c >= seeds[dup].c)
                        continue;
                    for (int s = dup; s < ns - 1; s++)
                        seeds[s] = seeds[s + 1];
                    ns--;
                }
                int p = ns < NS ? ns++ : NS - 1;
                while (p > 0 && seeds[p - 1].c > c) {
                    seeds[p] = seeds[p - 1];
                    p--;
                }
                seeds[p] = (Seed){c, i, j};
            }
        }
    }
    free(infa);
    free(infb);
    Match cand[NS];
    int nm = 0;
    double ax[2 * WIN + 1], ay[2 * WIN + 1], bx[2 * WIN + 1], by[2 * WIN + 1];
    for (int s = 0; s < ns; s++) {
        int n = 0;
        for (int k = -WIN; k <= WIN; k++) {
            int i = ((seeds[s].i + k) % na + na) % na, j = ((seeds[s].j - k) % nb + nb) % nb;
            ax[n] = a->cx[i];
            ay[n] = a->cy[i];
            bx[n] = b->cx[j];
            by[n] = b->cy[j];
            n++;
        }
        Xf t = kabsch(ax, ay, bx, by, n);
        t = icp(a, b, t);
        Match mt = {ia, ib, t, 0, 0, 0, 0, 0, 0, 0};
        evaluate(a, b, t, &mt.contact, &mt.overlap);
        if (mt.contact < 25 * STEP || mt.overlap > 0.06)
            continue;
        double tf = 1.0;
        if (g_use_text && a->has_text && b->has_text) {
            tf = text_agreement(a, b, t, &mt.txt_angle, &mt.txt_grid, &mt.pmi);
            mt.txt = 1;
        }
        mt.score = mt.contact / STEP * (1 - 8 * mt.overlap) * tf;
        cand[nm++] = mt;
    }
    qsort(cand, nm, sizeof(Match), cmp_match);
    /* sin repetir casi el mismo encaje */
    int k = 0;
    for (int i = 0; i < nm && k < max; i++) {
        int dup = 0;
        for (int j = 0; j < k && !dup; j++) {
            double da = fabs(wrap_pi(xf_angle(out[j].t) - xf_angle(cand[i].t)));
            if (da < 0.05 && hypot(out[j].t.tx - cand[i].t.tx, out[j].t.ty - cand[i].t.ty) < 10)
                dup = 1;
        }
        if (!dup)
            out[k++] = cand[i];
    }
    return k;
}

/* ---------- montaje ---------- */

static int no_overlap(Frag *fr, int nf, int ga, int gb, Xf tb_new)
{
    /* tb_new: lleva el marco global del grupo gb al del grupo ga */
    for (int i = 0; i < nf; i++) {
        if (fr[i].group != ga)
            continue;
        for (int j = 0; j < nf; j++) {
            if (fr[j].group != gb)
                continue;
            Xf gj = xf_mul(tb_new, fr[j].g);        /* j -> global de ga */
            Xf rel = xf_mul(xf_inv(fr[i].g), gj);    /* j -> i */
            double c, o;
            evaluate(&fr[i], &fr[j], rel, &c, &o);
            if (o > 0.04)
                return 0;
        }
    }
    return 1;
}

static void put_px(uint8_t *img, int W, int H, int x, int y, const uint8_t *col)
{
    if (x < 0 || y < 0 || x >= W || y >= H)
        return;
    uint8_t *p = &img[((size_t)y * W + x) * 4];
    p[0] = col[0];
    p[1] = col[1];
    p[2] = col[2];
    p[3] = 255;
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "Uso: %s [opciones] fragmento1.jpg fragmento2.png ...\n"
            "Reconstruye una pieza (estela, relieve, papiro, página) encajando sus fragmentos\n"
            "por la forma de los bordes y por el texto que contienen.\n\n"
            "  -o IMAGEN    pieza reconstruida (PNG; reconstruccion.png)\n"
            "  -i INFORME   informe de texto (por defecto, el nombre de la imagen con .txt)\n"
            "  --mdc FICH   MdC del texto de la pieza reconstruida (.mdc junto a la imagen)\n"
            "  --sin-texto  encaja sólo por la forma (no reconoce el texto)\n"
            "  --fondo R,G,B  color del fondo de las fotos (si no, el de sus bordes)\n"
            "  --max PX     lado máximo con el que se trabaja (1600)\n"
            "  --contornos  dibuja el contorno de cada fragmento en la imagen\n"
            "  --hueco PX   hueco que puede quedar entre fragmentos por bordes mellados (8)\n"
            "  -m MODELO, -t CARPETA, --sin-corpus   como en hieroocr\n"
            "  -v           explica lo que hace\n\n"
            "Fotos con todos los fragmentos a la misma escala, sobre un fondo liso (o PNG con\n"
            "transparencia), por la misma cara.\n",
            prog);
}

int main(int argc, char **argv)
{
    g_o = (Options){.dpi = 300, .uncertain_thr = 0.11f, .tmpl_dir = "plantillas"};
    const char *out = "reconstruccion.png", *report = NULL, *mdcout = NULL;
    int outlines = 0;
    static const struct option longopts[] = {
        {"sin-texto", no_argument, NULL, 1000}, {"fondo", required_argument, NULL, 1001},
        {"max", required_argument, NULL, 1002}, {"mdc", required_argument, NULL, 1003},
        {"sin-corpus", no_argument, NULL, 1004}, {"contornos", no_argument, NULL, 1005},
        {"hueco", required_argument, NULL, 1006},
        {"ayuda", no_argument, NULL, 'h'}, {NULL, 0, NULL, 0}};
    int c;
    while ((c = getopt_long(argc, argv, "o:i:m:t:vh", longopts, NULL)) != -1) {
        switch (c) {
        case 'o': out = optarg; break;
        case 'i': report = optarg; break;
        case 'm': g_o.model = optarg; break;
        case 't': g_o.tmpl_dir = optarg; break;
        case 'v': g_verbose = 1; break;
        case 1000: g_use_text = 0; break;
        case 1001:
            if (sscanf(optarg, "%d,%d,%d", &g_bg[0], &g_bg[1], &g_bg[2]) == 3)
                g_bg_set = 1;
            break;
        case 1002: g_maxdim = atoi(optarg) > 200 ? atoi(optarg) : 1600; break;
        case 1003: mdcout = optarg; break;
        case 1004: g_o.no_lm = 1; break;
        case 1005: outlines = 1; break;
        case 1006: g_tol = (float)atof(optarg) > 1 ? (float)atof(optarg) : 8; break;
        default: usage(argv[0]); return c == 'h' ? 0 : 2;
        }
    }
    int nf = argc - optind;
    if (nf < 2) {
        usage(argv[0]);
        return 2;
    }
    if (nf > MAXF) {
        fprintf(stderr, "Como mucho %d fragmentos.\n", MAXF);
        return 2;
    }
    char base[1024];
    snprintf(base, sizeof base, "%s", out);
    char *dot = strrchr(base, '.');
    if (dot && !strchr(dot, '/'))
        *dot = 0;
    char rbuf[1100], mbuf[1100];
    if (!report) {
        snprintf(rbuf, sizeof rbuf, "%s.txt", base);
        report = rbuf;
    }
    if (!mdcout) {
        snprintf(mbuf, sizeof mbuf, "%s.mdc", base);
        mdcout = mbuf;
    }

    SDL_SetMainReady();
    if (SDL_Init(0) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG | IMG_INIT_TIF);
    TTF_Init();
    char tmpdir[512] = "";
    if (g_use_text) {
        app_find_data(&g_o);
        classify_set_options(&g_o);
        app_load_templates(&g_o, &g_ts, 0);
        if (tmpdir_create(tmpdir) != 0) {
            fprintf(stderr, "No se puede crear una carpeta temporal; sigo sin texto.\n");
            g_use_text = 0;
        }
    }

    Frag *fr = calloc((size_t)nf, sizeof(Frag));
    int ok = 0;
    for (int i = 0; i < nf; i++) {
        Frag *f = &fr[i];
        if (load_rgba(argv[optind + i], f) != 0 || make_mask(f) != 0) {
            fprintf(stderr, "%s: no se distingue el fragmento del fondo.\n", argv[optind + i]);
            f->nc = 0;
            continue;
        }
        build_contour(f);
        build_maps(f);
        if (g_use_text)
            analyse_text(f, tmpdir);
        fprintf(stderr, "Fragmento %d (%s): %d px de superficie, %d px de contorno%s", i + 1, f->path, f->area,
                (int)(f->nc * STEP), f->has_text ? "" : ", sin texto reconocible\n");
        if (f->has_text)
            fprintf(stderr, ", %d renglones (cuadrado %.0f px), giro para leerlo %.1f°\n", f->ntl, f->q,
                    -f->up * 180 / M_PI);
        ok++;
    }
    /* texto fiable: el tamaño de los signos ha de ser parecido en todos los fragmentos */
    {
        double qs[MAXF];
        int nq = 0;
        for (int i = 0; i < nf; i++)
            if (fr[i].has_text)
                qs[nq++] = fr[i].q;
        for (int i = 0; i < nq; i++)
            for (int j = i + 1; j < nq; j++)
                if (qs[j] < qs[i]) { double tq = qs[i]; qs[i] = qs[j]; qs[j] = tq; }
        if (nq >= 3) {
            double med = qs[nq / 2];
            for (int i = 0; i < nf; i++)
                if (fr[i].has_text && fabs(fr[i].q - med) > 0.3 * med) {
                    fr[i].has_text = 0;
                    fprintf(stderr, "Fragmento %d: su texto (cuadrado %.0f px, mediana %.0f) no es fiable; "
                            "se encaja sólo por la forma.\n", i + 1, fr[i].q, med);
                }
        }
    }
    if (ok < 2) {
        fprintf(stderr, "Hacen falta al menos dos fragmentos.\n");
        return 1;
    }

    /* todos los pares (en los dos sentidos basta uno: el encaje de b en a) */
    int capm = nf * nf * RC_NCAND, nm = 0;
    Match *ms = malloc(sizeof(Match) * (size_t)capm);
    for (int a = 0; a < nf; a++)
        for (int b = a + 1; b < nf; b++) {
            if (!fr[a].nc || !fr[b].nc)
                continue;
            int k = match_pair(&fr[a], &fr[b], a, b, ms + nm, RC_NCAND);
            if (g_verbose && k)
                fprintf(stderr, "  %d–%d: mejor %.1f (contacto %.0f px, solape %.1f %%)\n", a + 1, b + 1,
                        ms[nm].score, ms[nm].contact, 100 * ms[nm].overlap);
            nm += k;
        }
    qsort(ms, nm, sizeof(Match), cmp_match);

    for (int i = 0; i < nf; i++) {
        fr[i].group = i;
        fr[i].g = xf_id();
    }
    /* Montaje: en cada paso se une la pareja de grupos con más apoyo, es decir, la
     * suma de las puntuaciones de todos los encajes candidatos entre sus fragmentos
     * que coinciden con la colocación propuesta (un encaje falso rara vez lo
     * confirman los vecinos; uno bueno, a menudo sí). */
    Match used[MAXF];
    int nu = 0;
    for (;;) {
        double best = 0;
        int bi = -1;
        Xf btn = xf_id();
        for (int i = 0; i < nm; i++) {
            Match *m = &ms[i];
            if (m->score < 45)   /* mejor dejar un fragmento suelto que ponerlo mal */
                continue;
            int ga = fr[m->a].group, gb = fr[m->b].group;
            if (ga == gb)
                continue;
            /* global(gb) -> global(ga): g_a · t · g_b^-1 */
            Xf tnew = xf_mul(fr[m->a].g, xf_mul(m->t, xf_inv(fr[m->b].g)));
            double sup = 0;
            static double pairbest[MAXF][MAXF];   /* cada pareja de fragmentos apoya una vez */
            for (int x = 0; x < nf; x++)
                for (int y = 0; y < nf; y++)
                    pairbest[x][y] = 0;
            for (int k = 0; k < nm; k++) {
                Match *o = &ms[k];
                int ia = o->a, ib = o->b;
                Xf ot = o->t;
                if (fr[ia].group == gb && fr[ib].group == ga) {   /* al revés */
                    int tmp = ia; ia = ib; ib = tmp;
                    ot = xf_inv(ot);
                } else if (!(fr[ia].group == ga && fr[ib].group == gb)) {
                    continue;
                }
                Xf impl = xf_mul(xf_inv(fr[ia].g), xf_mul(tnew, fr[ib].g));   /* ib -> ia */
                double da = fabs(wrap_pi(xf_angle(impl) - xf_angle(ot))) * 180 / M_PI;
                double cx = fr[ib].w / 2.0, cy = fr[ib].h / 2.0, x1, y1, x2, y2;
                xf_apply(impl, cx, cy, &x1, &y1);
                xf_apply(ot, cx, cy, &x2, &y2);
                if (o->score > 0 && da < 3 && hypot(x1 - x2, y1 - y2) < 3 * g_tol && o->score > pairbest[ia][ib])
                    pairbest[ia][ib] = o->score;
            }
            for (int x = 0; x < nf; x++)
                for (int y = 0; y < nf; y++)
                    sup += pairbest[x][y];
            if (sup > best) {
                best = sup;
                bi = i;
                btn = tnew;
            }
        }
        if (bi < 0)
            break;
        Match *m = &ms[bi];
        int ga = fr[m->a].group, gb = fr[m->b].group;
        if (!no_overlap(fr, nf, ga, gb, btn)) {
            m->score = 0;   /* no vale: se descarta y se busca otra */
            continue;
        }
        for (int j = 0; j < nf; j++)
            if (fr[j].group == gb) {
                fr[j].g = xf_mul(btn, fr[j].g);
                fr[j].group = ga;
            }
        used[nu] = *m;
        used[nu++].score = best;
        if (nu >= nf - 1)
            break;
    }

    /* grupo mayor; se endereza con el texto */
    int cnt[MAXF] = {0}, big = 0;
    for (int i = 0; i < nf; i++)
        if (fr[i].nc)
            cnt[fr[i].group]++;
    for (int i = 0; i < nf; i++)
        if (cnt[i] > cnt[big])
            big = i;
    double sx = 0, sy = 0, wsum = 0;
    for (int i = 0; i < nf; i++)
        if (fr[i].group == big && fr[i].has_text) {
            double a = wrap_pi(fr[i].up - xf_angle(fr[i].g));   /* giro global que pone derecho el texto */
            sx += fr[i].nsig * cos(a);
            sy += fr[i].nsig * sin(a);
            wsum += fr[i].nsig;
        }
    double upg = wsum > 0 ? atan2(sy, sx) : 0;
    Xf R = xf_rot(upg, 0, 0);
    for (int i = 0; i < nf; i++)
        fr[i].g = xf_mul(R, fr[i].g);

    /* lienzo: los grupos aparte se colocan a la derecha */
    double minx = 1e18, miny = 1e18, maxx = -1e18, maxy = -1e18;
    for (int i = 0; i < nf; i++)
        if (fr[i].group == big && fr[i].nc)
            for (int k = 0; k < fr[i].nc; k++) {
                double x, y;
                xf_apply(fr[i].g, fr[i].cx[k], fr[i].cy[k], &x, &y);
                if (x < minx) minx = x;
                if (y < miny) miny = y;
                if (x > maxx) maxx = x;
                if (y > maxy) maxy = y;
            }
    double curx = maxx + 40;
    for (int gi = 0; gi < nf; gi++) {
        if (gi == big || !cnt[gi])
            continue;
        double gx0 = 1e18, gy0 = 1e18, gx1 = -1e18;
        for (int i = 0; i < nf; i++)
            if (fr[i].group == gi)
                for (int k = 0; k < fr[i].nc; k++) {
                    double x, y;
                    xf_apply(fr[i].g, fr[i].cx[k], fr[i].cy[k], &x, &y);
                    if (x < gx0) gx0 = x;
                    if (y < gy0) gy0 = y;
                    if (x > gx1) gx1 = x;
                }
        for (int i = 0; i < nf; i++)
            if (fr[i].group == gi) {
                fr[i].g.tx += curx - gx0;
                fr[i].g.ty += miny - gy0;
                for (int k = 0; k < fr[i].nc; k++) {
                    double x, y;
                    xf_apply(fr[i].g, fr[i].cx[k], fr[i].cy[k], &x, &y);
                    if (y > maxy) maxy = y;
                }
            }
        curx += gx1 - gx0 + 40;
        maxx = curx - 40;
    }
    int W = (int)(maxx - minx) + 21, H = (int)(maxy - miny) + 21;
    double ox = 10 - minx, oy = 10 - miny;
    uint8_t *img = malloc((size_t)W * H * 4);
    for (int i = 0; i < W * H; i++) {
        img[i * 4] = img[i * 4 + 1] = img[i * 4 + 2] = 255;
        img[i * 4 + 3] = 0;
    }
    for (int i = 0; i < nf; i++) {
        Frag *f = &fr[i];
        if (!f->nc)
            continue;
        Xf g = f->g;
        g.tx += ox;
        g.ty += oy;
        f->g = g;
        Xf gi = xf_inv(g);
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        for (int k = 0; k < f->nc; k++) {
            double x, y;
            xf_apply(g, f->cx[k], f->cy[k], &x, &y);
            x0 = fmin(x0, x); y0 = fmin(y0, y); x1 = fmax(x1, x); y1 = fmax(y1, y);
        }
        for (int y = (int)y0 - 2; y <= (int)y1 + 2; y++)
            for (int x = (int)x0 - 2; x <= (int)x1 + 2; x++) {
                if (x < 0 || y < 0 || x >= W || y >= H)
                    continue;
                double fx, fy;
                xf_apply(gi, x, y, &fx, &fy);
                int ix = (int)(fx + 0.5), iy = (int)(fy + 0.5);
                if (ix < 0 || iy < 0 || ix >= f->w || iy >= f->h || !f->mask[(size_t)iy * f->w + ix])
                    continue;
                memcpy(&img[((size_t)y * W + x) * 4], &f->rgba[((size_t)iy * f->w + ix) * 4], 3);
                img[((size_t)y * W + x) * 4 + 3] = 255;
            }
    }
    /* texto de la pieza entera */
    char *whole = NULL;
    if (g_use_text) {
        uint8_t med = 200;
        {
            unsigned hist[256] = {0}, n = 0, acc = 0;
            for (int i = 0; i < W * H; i++)
                if (img[i * 4 + 3]) {
                    hist[(img[i * 4] * 77 + img[i * 4 + 1] * 150 + img[i * 4 + 2] * 29) >> 8]++;
                    n++;
                }
            for (int v = 0; v < 256; v++) {
                acc += hist[v];
                if (acc >= n / 2) { med = (uint8_t)v; break; }
            }
        }
        char path[900];
        snprintf(path, sizeof path, "%s/pieza.bmp", tmpdir);
        SDL_Surface *gsurf = SDL_CreateRGBSurfaceWithFormat(0, W, H, 24, SDL_PIXELFORMAT_RGB24);
        SDL_LockSurface(gsurf);
        for (int y = 0; y < H; y++) {
            uint8_t *row = (uint8_t *)gsurf->pixels + (size_t)y * gsurf->pitch;
            for (int x = 0; x < W; x++) {
                const uint8_t *p = &img[((size_t)y * W + x) * 4];
                uint8_t v = p[3] ? (uint8_t)((p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8) : med;
                row[3 * x] = row[3 * x + 1] = row[3 * x + 2] = v;
            }
        }
        SDL_UnlockSurface(gsurf);
        SDL_SaveBMP(gsurf, path);
        SDL_FreeSurface(gsurf);
        Page p;
        memset(&p, 0, sizeof p);
        snprintf(p.path, sizeof p.path, "%s", path);
        p.pageno = 1;
        p.roi = (Rect){0, 0, -1, -1};
        if (process_page(&p, &g_o, &g_ts) == 0) {
            Str o2 = {0};
            page_to_mdc(&p, &g_o, &o2, 1);
            whole = o2.s;
            FILE *fm = fopen(mdcout, "w");
            if (fm) {
                fputs(whole ? whole : "", fm);
                fclose(fm);
                fprintf(stderr, "MdC de la pieza: %s (%d signos)\n", mdcout, p.ng);
            }
        }
        page_free(&p);
    }

    if (outlines) {
        static const uint8_t pal[8][3] = {{230, 25, 75}, {60, 180, 75}, {0, 130, 200}, {245, 130, 48},
                                          {145, 30, 180}, {70, 240, 240}, {240, 50, 230}, {128, 128, 0}};
        for (int i = 0; i < nf; i++)
            for (int k = 0; k < fr[i].nc; k++) {
                double x, y;
                xf_apply(fr[i].g, fr[i].cx[k], fr[i].cy[k], &x, &y);
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                        put_px(img, W, H, (int)x + dx, (int)y + dy, pal[i % 8]);
            }
    }
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(img, W, H, 32, W * 4, SDL_PIXELFORMAT_RGBA32);
    if (!s || IMG_SavePNG(s, out) != 0)
        fprintf(stderr, "No se puede guardar %s: %s\n", out, SDL_GetError());
    else
        fprintf(stderr, "Pieza reconstruida: %s (%d × %d)\n", out, W, H);

    FILE *fo = fopen(report, "w");
    if (fo) {
        fprintf(fo, "Reconstrucción de %d fragmentos (hierorecon)\n\n", nf);
        int placed = 0;
        for (int i = 0; i < nf; i++)
            placed += fr[i].group == big && fr[i].nc;
        fprintf(fo, "Encajados en la pieza principal: %d de %d.\n\n", placed, nf);
        fprintf(fo, "Fragmentos (giro y posición en %s):\n", out);
        for (int i = 0; i < nf; i++) {
            Frag *f = &fr[i];
            fprintf(fo, "  %2d  %s\n", i + 1, f->path);
            if (!f->nc) {
                fprintf(fo, "      no se ha podido separar del fondo\n");
                continue;
            }
            fprintf(fo, "      %s · giro %.1f° · posición (%.0f, %.0f)\n",
                    f->group == big ? "en la pieza" : "suelto (sin encaje seguro)", xf_angle(f->g) * 180 / M_PI,
                    f->g.tx, f->g.ty);
            if (f->has_text) {
                fprintf(fo, "      texto: %d renglones%s, cuadrado %.0f px, %d signos\n", f->ntl,
                        f->vertical ? " (columnas)" : "", f->q, f->nsig);
                for (int l = 0; l < f->ntl && l < 12; l++)
                    fprintf(fo, "        %s\n", f->tl[l].seq);
            } else if (g_use_text) {
                fprintf(fo, "      sin texto reconocible\n");
            }
        }
        fprintf(fo, "\nEncajes usados, en el orden en que se han hecho (puntuación = la del encaje más la de los que lo confirman):\n");
        for (int i = 0; i < nu; i++) {
            Match *m = &used[i];
            fprintf(fo, "  %d + %d: puntuación %.0f · borde común %.0f px · solape %.1f %%", m->a + 1, m->b + 1,
                    m->score, m->contact, 100 * m->overlap);
            if (m->txt)
                fprintf(fo, " · texto: giro %.0f %%, renglones alineados %.0f %%, corpus %+.2f", 100 * m->txt_angle,
                        100 * m->txt_grid, m->pmi);
            fputc('\n', fo);
        }
        if (whole) {
            fprintf(fo, "\nTexto de la pieza reconstruida (MdC):\n%s\n", whole);
        }
        fclose(fo);
        fprintf(stderr, "Informe: %s\n", report);
    }
    free(whole);
    free(img);
    if (s)
        SDL_FreeSurface(s);
    for (int i = 0; i < nf; i++) {
        free(fr[i].rgba);
        free(fr[i].mask);
        free(fr[i].dist);
        free(fr[i].cx);
        free(fr[i].cy);
        free(fr[i].k);
        free(fr[i].li);
        free(fr[i].ipts);
        free(fr[i].hstart);
        free(fr[i].hidx);
    }
    free(fr);
    free(ms);
    if (g_use_text) {
        ts_free(&g_ts);
        tmpdir_remove(tmpdir);
    }
    TTF_Quit();
    SDL_Quit();
    return 0;
}
