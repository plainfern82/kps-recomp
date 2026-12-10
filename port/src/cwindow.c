/* cwindow.c - the window's own habits: a "full screen" that keeps the menu bar (F11, or Ctrl+Cmd+F on the
 * Mac), crisp scaling at whole-number sizes, and remembering size, place and full screen between runs.
 * The platform parts are in cnative.m and win/native.c. All of it stays out of the way under the dummy
 * video driver the tests use. */
#include "cnative.h"
#include "host.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int live(void){ const char *d = SDL_GetCurrentVideoDriver(); return d && strcmp(d, "dummy") != 0; }

/* next to the saved pictures: KPSAVE, or the Saved folder the programs use */
static void path(char *out, int n){
    const char *other = getenv("KPSAVE");
    if(other) snprintf(out, n, "%s/window.ini", other); else snprintf(out, n, "work/../../Saved/window.ini");
}

static int loaded_fs;           /* only meaningful in the program that opened the first window */
void kpwin_load(void){
    if(!live() || kp_host->cfg) return;
    kp_host->cfg = 1;
    char p[1200]; path(p, sizeof p);
    FILE *f = fopen(p, "r"); if(!f) return;
    int r[4], fs = 0, mx = 0;
    if(fscanf(f, "%d %d %d %d %d %d", &r[0], &r[1], &r[2], &r[3], &fs, &mx) >= 4 && r[2] >= 320 && r[3] >= 240){
        memcpy(kp_host->rect, r, sizeof r); kp_host->ww = 1; kp_host->wmax = mx; loaded_fs = fs; kp_host->cfg = 2;
    }
    fclose(f);
}

void kpwin_save(void *win){
    if(!live() || !win) return;
    int r[4];
    if(!native_window_rect(r)){ if(!kp_host->ww) return; memcpy(r, kp_host->rect, sizeof r); }
    int mx = (SDL_GetWindowFlags((SDL_Window *)win) & SDL_WINDOW_MAXIMIZED) != 0;
    char p[1200]; path(p, sizeof p);
    FILE *f = fopen(p, "w"); if(!f) return;
    fprintf(f, "%d %d %d %d %d %d\n", r[0], r[1], r[2], r[3], native_fullscreen_get(), mx);
    fclose(f);
}

/* A new window exists (the first of the run, or on Windows each program's own). */
void kpwin_opened(void *win){
    if(!live()) return;
    int want = kp_host->cfg == 2 ? loaded_fs : native_fullscreen_get();
#ifndef _WIN32
    if(kp_host->cfg == 2 && kp_host->ww){ native_window_place(win, kp_host->rect); }   /* Windows placed it already */
#endif
    kp_host->cfg = 3;
    if(want) native_fullscreen_set(win, 1);
}

void kpwin_toggle(void *win){
    if(!live()) return;
    native_fullscreen_set(win, !native_fullscreen_get());
    kpwin_save(win);
}

/* Nearest-neighbour when the picture is drawn at a whole-number size, so the 1995 pixels stay sharp;
 * smooth otherwise. (Integer-only scaling would leave wide bars at most window sizes.) */
void kpwin_frame(void *ren, void *tex){
    static int mode = -1;
    if(!ren || !tex || !live()) return;
    int ow, oh, lw, lh;
    if(SDL_GetRendererOutputSize((SDL_Renderer *)ren, &ow, &oh)) return;
    SDL_RenderGetLogicalSize((SDL_Renderer *)ren, &lw, &lh); if(!lw || !lh) return;
    double sx = (double)ow / lw, sy = (double)oh / lh, s = sx < sy ? sx : sy, whole = (double)(int)(s + 0.5);
    int crisp = whole >= 1 && s - whole < 0.015 && whole - s < 0.015;
    static void *last; if(last != tex){ last = tex; mode = -1; }
    if(crisp != mode){ mode = crisp; SDL_SetTextureScaleMode((SDL_Texture *)tex, crisp ? SDL_ScaleModeNearest : SDL_ScaleModeLinear); }
}

/* ---- the desktop pattern carried into the side bars ----
 * The desktop patterns of the programs are 32x32 tiles anchored at the screen's corner (the picture is 20
 * tiles wide, so the left and right edges share a phase). On a window wider than the picture the bars are
 * black unless the picture's own edges still show that pattern: a column counts as pattern when it repeats
 * every 32 rows over the whole visible height. Columns are taken inward from each edge until one fails
 * (a toolbar, a frame, a picture); together they give most of the 32 tile columns, the few missing ones are
 * filled with the tile's commonest colour. A side whose own edge is not pattern (fewer than 4 columns) or
 * whose tile is under 3/4 known stays black, so photos, the splash art and framed screens are untouched. */
#define P 32
static int colperiodic(const uint32_t *f, int x, int y0, int h){
    int bad = 0, lim = (h - P) / 100 + 1;
    for(int y = y0; y + P < y0 + h; y++) if(f[y * QD_W + x] != f[(y + P) * QD_W + x] && ++bad > lim) return 0;
    return 1;
}
/* fills tile[phase*P + row]; returns how many tile columns are known, run[] the columns found per side */
static int learn_tile(const uint32_t *f, int y0, int h, uint32_t *tile, int *run){
    int known[P] = { 0 };
    for(int side = 0; side < 2; side++){
        int n = 0;
        while(n < P){
            int x = side ? QD_W - 1 - n : n;
            if(!colperiodic(f, x, y0, h)) break;
            int ph = x % P;
            if(!known[ph]){ known[ph] = 1; for(int r = 0; r < P; r++) tile[ph * P + r] = f[(y0 + ((r - y0) % P + P) % P) * QD_W + x]; }
            n++;
        }
        run[side] = n;
    }
    int k = 0; for(int i = 0; i < P; i++) k += known[i];
    if(k < P && k >= P * 3 / 4){
        uint32_t cand = 0; int cnt = 0;                         /* majority vote, then fill */
        for(int i = 0; i < P; i++) if(known[i]) for(int r = 0; r < P; r++){
            uint32_t v = tile[i * P + r];
            if(!cnt){ cand = v; cnt = 1; } else if(v == cand) cnt++; else cnt--;
        }
        for(int i = 0; i < P; i++) if(!known[i]) for(int r = 0; r < P; r++) tile[i * P + r] = cand;
    }
    return k;
}

/* ---- the bars when the edge is not a tile ----
 * Edge stretch: every row of the bar repeats that row's outermost picture pixel, which is right for flat
 * colours, stripes and vertical gradients and leaves a black edge black (letterboxed video, slides). When the
 * edge column is busy (a photo, a dither, frame art, noise: many row-to-row changes) the colour is smoothed
 * over 9 rows and darkened to 3/4 so the bar reads as outside the picture instead of as streaks.
 * The tile/stretch choice per side only changes after the new choice has held for 4 frames in a row, so a
 * screen that analyses differently from one frame to the next does not flash. */
enum { BARMAX = 1024, HOLD = 4 };
static uint32_t dim34(uint32_t c){ return 0xFF000000u | (((c >> 16 & 255) * 3 / 4) << 16) | (((c >> 8 & 255) * 3 / 4) << 8) | ((c & 255) * 3 / 4); }
/* flat: -1 = decide here, else the held decision; returns whether the edge is (mostly) one colour */
static int edge_colours(const uint32_t *f, int y0, int h, int x, uint32_t *col, int flat){
    uint32_t dom = 0; int cnt = 0, nd = 0;                      /* majority colour, and how many rows have it */
    for(int y = 0; y < h; y++){ uint32_t v = f[(y0 + y) * QD_W + x]; if(!cnt){ dom = v; cnt = 1; } else if(v == dom) cnt++; else cnt--; }
    for(int y = 0; y < h; y++) nd += f[(y0 + y) * QD_W + x] == dom;
    int isflat = nd * 10 >= h * 7;
    if(flat < 0) flat = isflat;
    if(flat){ for(int y = 0; y < h; y++) col[y] = dom | 0xFF000000u; return isflat; }
    int chg = 0;
    for(int y = 1; y < h; y++) chg += f[(y0 + y) * QD_W + x] != f[(y0 + y - 1) * QD_W + x];
    if(chg * 3 <= h){ for(int y = 0; y < h; y++) col[y] = f[(y0 + y) * QD_W + x] | 0xFF000000u; return isflat; }
    for(int y = 0; y < h; y++){
        int a = y < 4 ? 0 : y - 4, b = y + 4 >= h ? h - 1 : y + 4, r = 0, g = 0, bl = 0, n = b - a + 1;
        for(int k = a; k <= b; k++){ uint32_t c = f[(y0 + k) * QD_W + x]; r += c >> 16 & 255; g += c >> 8 & 255; bl += c & 255; }
        col[y] = dim34(0xFF000000u | (uint32_t)(r / n) << 16 | (uint32_t)(g / n) << 8 | (uint32_t)(bl / n));
    }
    return isflat;
}
/* out: h rows of 2*bg pixels, [left bar | right bar]; the left bar's last pixel touches picture column 0.
 * bg must be a multiple of 32. mode[side] = 1 tile, 0 stretch (for the tests' report). */
static void make_bars(const uint32_t *f, int y0, int h, int bg, uint32_t *out, int *mode){
    static uint32_t tile[P * P]; static int cur[2] = { -1, -1 }, pend[2], cnt[2];
    int run[2], k = learn_tile(f, y0, h, tile, run);
    for(int sd = 0; sd < 2; sd++){
        int cand = k >= P * 3 / 4 && run[sd] >= 4;
        if(cur[sd] < 0 || cand == cur[sd]) { cur[sd] = cand; cnt[sd] = 0; }
        else if(cand != pend[sd]){ pend[sd] = cand; cnt[sd] = 1; }
        else if(++cnt[sd] >= HOLD){ cur[sd] = cand; cnt[sd] = 0; }
        if(cur[sd] && !(k >= P * 3 / 4)) cur[sd] = 0;           /* no tile to draw at all */
        mode[sd] = cur[sd];
    }
    uint32_t col[QD_H]; static int fcur[2] = { -1, -1 }, fpend[2], fcnt[2];
    for(int sd = 0; sd < 2; sd++){
        uint32_t *o = out + sd * bg;
        if(mode[sd]){
            for(int y = 0; y < h; y++){ int r = (y0 + y) % P; for(int i = 0; i < bg; i++) o[y * 2 * bg + i] = tile[(i % P) * P + r]; }
        } else {
            int cand = edge_colours(f, y0, h, sd ? QD_W - 1 : 0, col, fcur[sd]);
            if(fcur[sd] < 0 || cand == fcur[sd]){ fcur[sd] = cand; fcnt[sd] = 0; }
            else if(cand != fpend[sd]){ fpend[sd] = cand; fcnt[sd] = 1; }
            else if(++fcnt[sd] >= HOLD){ fcur[sd] = cand; fcnt[sd] = 0; }
            for(int y = 0; y < h; y++) for(int i = 0; i < bg; i++) o[y * 2 * bg + i] = col[y];
        }
    }
}

/* test aid: the frame as a window of width W would show it at scale 1, to a P6 file; returns 0 on success */
int kpwin_widefile(const uint32_t *frame, int y0, int h, int W, const char *path, char *info){
    int x0 = (W - QD_W) / 2; if(x0 < 0) return 1;
    int bg = (x0 + P - 1) / P * P; if(bg < P) bg = P; if(bg > BARMAX) return 1;
    static uint32_t bars[2 * BARMAX * QD_H]; int mode[2];
    make_bars(frame, y0, h, bg, bars, mode);
    if(info) sprintf(info, "L=%s R=%s", mode[0] ? "tile" : "stretch", mode[1] ? "tile" : "stretch");
    FILE *fp = fopen(path, "wb"); if(!fp) return 1;
    fprintf(fp, "P6\n%d %d\n255\n", W, h);
    for(int y = 0; y < h; y++) for(int x = 0; x < W; x++){
        uint32_t c = x < x0 ? bars[y * 2 * bg + bg - (x0 - x)] : x >= x0 + QD_W ? bars[y * 2 * bg + bg + (x - x0 - QD_W)] : frame[(y0 + y) * QD_W + x - x0];
        uint8_t p[3] = { c >> 16, c >> 8, c }; fwrite(p, 1, 3, fp);
    }
    fclose(fp); return 0;
}

static SDL_Texture *bar_tex; static void *bar_ren; static uint32_t bar_buf[2 * BARMAX * QD_H];

/* Draws the whole frame; returns 0 (nothing drawn) when the old plain path should be used. */
int kpwin_present(void *renv, void *texv, const uint32_t *frame, int y0, int h){
    SDL_Renderer *ren = renv; SDL_Texture *tex = texv;
    if(!live() || !ren || !tex || h <= 0) return 0;
    int ow, oh, lw, lh;
    if(SDL_GetRendererOutputSize(ren, &ow, &oh)) return 0;
    SDL_RenderGetLogicalSize(ren, &lw, &lh);
    if(lw != QD_W || lh != h) return 0;
    double s = (double)oh / lh; if((double)ow / lw < s) return 0;          /* only side bars */
    int dw = (int)(lw * s + 0.5), dx = (ow - dw) / 2;
    if(dx < 2) return 0;
    if(bar_ren != ren){ bar_ren = ren; bar_tex = NULL; }
    int bg = ((int)(dx / s) + 1 + P - 1) / P * P; if(bg > BARMAX) bg = BARMAX;
    int mode[2]; make_bars(frame, y0, h, bg, bar_buf, mode);
    SDL_ScaleMode sm = SDL_ScaleModeNearest; SDL_GetTextureScaleMode(tex, &sm);
    SDL_RenderSetLogicalSize(ren, 0, 0);
    SDL_RenderClear(ren);
    SDL_Rect part = { 0, y0, QD_W, h }, dst = { dx, 0, dw, oh };
    SDL_RenderCopy(ren, tex, &part, &dst);
    if(!bar_tex) bar_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 2 * BARMAX, QD_H);
    if(bar_tex){
        SDL_Rect up = { 0, 0, 2 * bg, h };
        SDL_UpdateTexture(bar_tex, &up, bar_buf, 2 * bg * 4);
        SDL_SetTextureScaleMode(bar_tex, sm);
        int bw = (int)(bg * s + 0.5);
        SDL_Rect sl = { 0, 0, bg, h }, sr = { bg, 0, bg, h };
        SDL_Rect dl = { dx - bw, 0, bw, oh }, dr = { dx + dw, 0, bw, oh };
        SDL_RenderCopy(ren, bar_tex, &sl, &dl); SDL_RenderCopy(ren, bar_tex, &sr, &dr);
    }
    SDL_RenderSetLogicalSize(ren, lw, lh);
    return 1;
}
