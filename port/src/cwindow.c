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

enum { BARMAX = 1024 };
static SDL_Texture *bar_tex[1]; static void *bar_ren; static uint32_t bar_buf[BARMAX * QD_H];

/* Draws the whole frame; returns 0 (nothing drawn) when the old plain path should be used. */
int kpwin_present(void *renv, void *texv, const uint32_t *frame, int y0, int h){
    SDL_Renderer *ren = renv; SDL_Texture *tex = texv;
    if(!live() || !ren || !tex || h <= 0) return 0;
    int ow, oh, lw, lh;
    if(SDL_GetRendererOutputSize(ren, &ow, &oh)) return 0;
    if(lw != QD_W || lh != h) return 0;
    double s = (double)oh / lh; if((double)ow / lw < s) return 0;          /* only side bars */
    int dw = (int)(lw * s + 0.5), dx = (ow - dw) / 2;
    if(dx < 2) return 0;
    static uint32_t tile[P * P]; int run[2];
    if(learn_tile(frame, y0, h, tile, run) < P * 3 / 4) return 0;
    int ok[2] = { run[0] >= 4, run[1] >= 4 };
    if(!ok[0] && !ok[1]) return 0;
    if(bar_ren != ren){ bar_ren = ren; bar_tex[0] = NULL; }
    int bg = ((int)(dx / s) + 1 + P - 1) / P * P; if(bg > BARMAX) bg = BARMAX;
    SDL_ScaleMode sm = SDL_ScaleModeNearest; SDL_GetTextureScaleMode(tex, &sm);
    SDL_RenderSetLogicalSize(ren, 0, 0);
    SDL_RenderClear(ren);
    SDL_Rect part = { 0, y0, QD_W, h }, dst = { dx, 0, dw, oh };
    SDL_RenderCopy(ren, tex, &part, &dst);
    if(!bar_tex[0]) bar_tex[0] = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, BARMAX, QD_H);
    if(bar_tex[0]){                          /* one strip of tile columns serves both bars: the phases agree */
        for(int y = 0; y < h; y++){
            uint32_t *o = bar_buf + y * BARMAX; int r = (y0 + y) % P;
            for(int i = 0; i < bg; i++) o[i] = tile[(i % P) * P + r];
        }
        SDL_UpdateTexture(bar_tex[0], NULL, bar_buf, BARMAX * 4);
        SDL_SetTextureScaleMode(bar_tex[0], sm);
        int bw = (int)(bg * s + 0.5);
        SDL_Rect src = { 0, 0, bg, h };
        if(ok[0]){ SDL_Rect d = { dx - bw, 0, bw, oh }; SDL_RenderCopy(ren, bar_tex[0], &src, &d); }
        if(ok[1]){ SDL_Rect d = { dx + dw, 0, bw, oh }; SDL_RenderCopy(ren, bar_tex[0], &src, &d); }
    }
    SDL_RenderSetLogicalSize(ren, lw, lh);
    return 1;
}
