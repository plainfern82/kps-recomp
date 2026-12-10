/* cplat.c - 640x480, 256-colour SDL2 window and input. Replaces macrecomp's
 * platform_sdl.c (same plat_* interface).
 *
 * KPSCRIPT="1.0 down 100 100; 1.2 move 200 150; 1.4 up; 2 key a; 3 shot x.ppm; 4 quit"
 * drives a headless run; MRSHOT=<path> keeps the latest frame as a PPM. */
#include "macrecomp/toolbox.h"
#include "macrecomp/m68k.h"
#include "cqd.h"
int kpwin_present(void *ren, void *tex, const uint32_t *frame, int y0, int h);
void cversion_draw(uint32_t *frame);   /* cversion.c: the build id on the Studio About box */
#include "cnative.h"
#include "host.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SDL_Window *win; static SDL_Renderer *ren; static SDL_Texture *tex;
static uint32_t start_ms, last_present;
static int mx, my, mdown, quit_req, script_mods, key_mods;
static uint32_t frame[QD_W * QD_H];

static int held_mods(void){
    SDL_Keymod m = SDL_GetModState();
#ifdef _WIN32
    int command = KMOD_CTRL, control = KMOD_GUI;          /* Ctrl does what Command did */
#else
    int command = KMOD_GUI, control = KMOD_CTRL;
#endif
    return (m & command ? 0x100 : 0) | (m & KMOD_SHIFT ? 0x200 : 0) | (m & KMOD_CAPS ? 0x400 : 0) |
           (m & KMOD_ALT ? 0x800 : 0) | (m & control ? 0x1000 : 0);
}

#define EVQ 128
static struct { int what, msg, h, v, mods; } evq[EVQ];
static int evhead, evtail;
/* The Mac's virtual key code for a special character; the programs read it from above the character. */
static int mac_keycode(int c){
    switch(c){ case 13: return 0x24; case 8: return 0x33; case 9: return 0x30; case 27: return 0x35; case 127: return 0x75;
               case 28: return 0x7B; case 29: return 0x7C; case 30: return 0x7E; case 31: return 0x7D; }
    return 0;
}
/* The Mac's virtual key code for a typed character (ANSI layout, no shift): the programs read it from above the
 * character, and Digital Puppets picks what to move by it, not by the character. */
static int mac_keycode_char(int c){
    static const char row[] = "asdfhgzxcv#bqweryt123465=97-80]ou[ip#lj'k;\\,/nm.";   /* codes 0..47 in order; # = no character */
    if(c >= 'A' && c <= 'Z') c += 32;
    if(c == ' ') return 0x31;
    if(c != '#') for(int i = 0; row[i]; i++) if(row[i] == c) return i;
    return 0;
}
static int last_kc;                                   /* the Mac key code of the last SDL key press */
static void evpush(int what, int msg, int h, int v){
    int n = (evtail + 1) % EVQ; if(n == evhead) return;
    evq[evtail].what = what; evq[evtail].msg = msg; evq[evtail].h = h; evq[evtail].v = v;
    evq[evtail].mods = what == 3 ? held_mods() | script_mods : 0; evtail = n;
}

int kpwin_widefile(const uint32_t *frame, int y0, int h, int W, const char *path, char *info);
static int strip;
static void write_ppm(const char *path){
    cqd_frame(frame); cversion_draw(frame);
    const char *wide = getenv("KPWIDE");                 /* test aid: also write the picture as a WxH window shows it */
    if(wide){ char p2[600], info[80] = ""; snprintf(p2, sizeof p2, "%s.wide.ppm", path);
        if(!kpwin_widefile(frame, strip, QD_H - strip, atoi(wide), p2, info)) fprintf(stderr, "[wide] %s %s\n", path, info); }
    FILE *f = fopen(path, "wb"); if(!f) return;
    fprintf(f, "P6\n%d %d\n255\n", QD_W, QD_H);
    for(int i = 0; i < QD_W * QD_H; i++){ uint8_t p[3] = { frame[i] >> 16, frame[i] >> 8, frame[i] }; fwrite(p, 1, 3, f); }
    fclose(f);
}

/* Closing the window (or Command-Q) goes to the program's own Quit, which asks
 * about unsaved changes. A second request within three seconds forces it. */
static void ask_to_quit(void){
    static uint32_t last;
    uint32_t now = SDL_GetTicks();
    if(last && now - last < 3000){ plat_shutdown(); exit(0); }
    last = now;
    int keep = script_mods;                   /* only this key has Command held */
    script_mods = 0x100;
    evpush(3, 'q', mx, my);
    script_mods = keep;
}
void plat_ask_to_quit(void){ ask_to_quit(); }
/* After a macOS box or panel: forget keys and buttons held before it opened. */
void plat_reset_input(void){
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_KEYDOWN, SDL_MOUSEWHEEL);
    SDL_ResetKeyboard();
    mdown = 0; key_mods = 0;
    last_present = 0;
}
void plat_post_menu_click(void){ evpush(1, 0, 30, 5); evpush(2, 0, 30, 5); }

/* With the menus in the macOS bar, the 20 rows the program draws its own in are
 * left out of the window. */
static int strip;
void plat_hide_menu_strip(void){
    if(strip || !ren) return;
    strip = 20;
    SDL_RenderSetLogicalSize(ren, QD_W, QD_H - strip);
    int w, h; SDL_GetWindowSize(win, &w, &h);
    if(!native_fullscreen_get()) SDL_SetWindowSize(win, w, w * (QD_H - strip) / QD_W);   /* not while full screen */
    native_window_aspect(QD_W, QD_H - strip);
    if(getenv("KPWINLOG")){ int ww, hh; SDL_GetWindowSize(win, &ww, &hh); fprintf(stderr, "[win] %dx%d, menus in the macOS bar\n", ww, hh); }
}

/* ---- scripted input ---- */
static const char *script; static int script_init;
static void run_script(void){
    if(!script_init){ script_init = 1; script = getenv("KPSCRIPT"); }
    while(script && *script){
        double t; char cmd[16] = "", arg[256] = ""; int used = 0;
        if(sscanf(script, " %lf %15[a-z] %255[^;]%n", &t, cmd, arg, &used) < 3){
            used = 0; if(sscanf(script, " %lf %15[a-z] %n", &t, cmd, &used) < 2){ script = NULL; return; } arg[0] = 0; }
        if((SDL_GetTicks() - start_ms) < t * 1000) return;
        const char *semi = strchr(script, ';'); script = semi ? semi + 1 : NULL;
        int x = mx, y = my; sscanf(arg, "%d %d", &x, &y);
        fprintf(stderr, "[script %.1f] %s %s\n", t, cmd, arg);
        if(!strcmp(cmd, "move")){ mx = x; my = y; }
        else if(!strcmp(cmd, "down")){ mx = x; my = y; mdown = 1; evpush(1, 0, x, y); return; }
        else if(!strcmp(cmd, "up")){ mdown = 0; evpush(2, 0, mx, my); return; }
        else if(!strcmp(cmd, "key")){ script_mods = 0; evpush(3, arg[0] | mac_keycode_char(arg[0]) << 8, mx, my); return; }
        else if(!strcmp(cmd, "keyup")){ script_mods = 0; evpush(4, arg[0] | mac_keycode_char(arg[0]) << 8, mx, my); return; }
        else if(!strcmp(cmd, "chr")){ script_mods = 0; { int c = atoi(arg); evpush(3, c | mac_keycode(c) << 8, mx, my); } return; }   /* a special key by character code: 8 is Delete */
        else if(!strcmp(cmd, "cmd")){ script_mods = 0x100; evpush(3, arg[0], mx, my); return; }
        else if(!strcmp(cmd, "shot")) write_ppm(arg);
        else if(!strcmp(cmd, "close")){ ask_to_quit(); return; }
        else if(!strcmp(cmd, "menus")) native_menu_dump();
        else if(!strcmp(cmd, "menu")){ char *gt = strchr(arg, '>');
            if(gt){ *gt = 0; fprintf(stderr, "[menu] %s>%s: %s\n", arg, gt + 1, native_menu_perform(arg, gt + 1) ? "chosen" : "NOT AVAILABLE"); }
            return; }
        else if(!strcmp(cmd, "quit")){ plat_shutdown(); exit(0); }
    }
}

int plat_open(const char *title, int scale){
    (void)scale;
    if(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0){ fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    if(kp_host->win){                       /* the last program's window, full screen or not */
        win = kp_host->win; ren = kp_host->ren;
        SDL_SetWindowTitle(win, title);
        int lw, lh; SDL_RenderGetLogicalSize(ren, &lw, &lh);
        if(lh && lh < QD_H) strip = QD_H - lh;
        SDL_FlushEvents(SDL_KEYDOWN, SDL_MOUSEWHEEL);
        SDL_ShowCursor(SDL_ENABLE);
    } else {
        kpwin_load();                       /* cwindow.c: last run's size, place and full screen */
        SDL_SetHint("SDL_VIDEO_MAC_FULLSCREEN_SPACES", "0");
        win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 960, 720,
                               SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
        if(!win) return 1;
#ifdef _WIN32
        if(kp_host->ww > 0){ native_window_place(win, kp_host->rect); if(kp_host->wmax) SDL_MaximizeWindow(win); }
#endif
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "best");
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
        if(!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        if(!ren) return 1;
        SDL_RenderSetLogicalSize(ren, QD_W, QD_H);
        kp_host->win = win; kp_host->ren = ren;
        native_window_ready(win);
        kpwin_opened(win);
    }
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, QD_W, QD_H);
    start_ms = SDL_GetTicks();
    return tex ? 0 : 1;
}

void plat_present(void){
    if(!tex) return;
    uint32_t now = SDL_GetTicks();
    if(now - last_present < 15) return;
    last_present = now;
    cqd_frame(frame); cversion_draw(frame);
    SDL_UpdateTexture(tex, NULL, frame, QD_W * 4);
    SDL_Rect part = { 0, strip, QD_W, QD_H - strip };
    kpwin_frame(ren, tex);
    if(kpwin_present(ren, tex, frame, strip, QD_H - strip)) SDL_RenderPresent(ren);      /* cwindow.c: pattern in the side bars */
    else { SDL_RenderClear(ren); SDL_RenderCopy(ren, tex, &part, NULL); SDL_RenderPresent(ren); }
    static uint32_t last_shot; const char *s = getenv("MRSHOT");
    if(s && now - last_shot > 500){ last_shot = now; write_ppm(s); }
}

#define CLX(x) ((x) < 0 ? 0 : (x) >= QD_W ? QD_W - 1 : (x))
void plat_pump(void){
    SDL_Event e;
    while(SDL_PollEvent(&e)){
        if(e.type == SDL_QUIT) ask_to_quit();
        else if(e.type == SDL_MOUSEMOTION){ mx = CLX(e.motion.x); my = e.motion.y + strip; }
        else if(e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT){
            if(e.button.x < 0 || e.button.x >= QD_W) continue;       /* a click in the side bars */
            mx = e.button.x; my = e.button.y + strip; mdown = 1; evpush(1, 0, mx, my); }
        else if(e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT){
            mx = CLX(e.button.x); my = e.button.y + strip; mdown = 0; evpush(2, 0, mx, my); }
        else if(e.type == SDL_TEXTINPUT){
            unsigned char c = (unsigned char)e.text.text[0];
            if(c >= 32 && c < 127 && !(SDL_GetModState() & (KMOD_GUI | KMOD_CTRL))) evpush(3, c | last_kc << 8, mx, my);
        }
        else if(e.type == SDL_KEYDOWN && (e.key.keysym.sym == SDLK_F11 ||
                (e.key.keysym.sym == SDLK_f && (e.key.keysym.mod & KMOD_CTRL) && (e.key.keysym.mod & KMOD_GUI)))){
            if(!e.key.repeat) kpwin_toggle(win);       /* full screen with the menu bar kept */
        }
        else if(e.type == SDL_KEYUP){                       /* the key coming up: Digital Puppets rests its puppet on it */
            int k = e.key.keysym.sym, c = 0, kc = 0;
            if(k >= 32 && k < 127){ c = k; kc = mac_keycode_char(k); }
            else if(k == SDLK_RETURN || k == SDLK_KP_ENTER){ c = 13; kc = 0x24; } else if(k == SDLK_BACKSPACE){ c = 8; kc = 0x33; }
            else if(k == SDLK_TAB){ c = 9; kc = 0x30; } else if(k == SDLK_ESCAPE){ c = 27; kc = 0x35; }
            else if(k == SDLK_LEFT){ c = 28; kc = 0x7B; } else if(k == SDLK_RIGHT){ c = 29; kc = 0x7C; }
            else if(k == SDLK_UP){ c = 30; kc = 0x7E; } else if(k == SDLK_DOWN){ c = 31; kc = 0x7D; }
            if(c) evpush(4, c | kc << 8, mx, my);
        }
        else if(e.type == SDL_KEYDOWN){
            int k = e.key.keysym.sym, c = 0, kc = 0;       /* kc: the Mac's virtual key code, which goes above the character */
            last_kc = k >= 32 && k < 127 ? mac_keycode_char(k) : 0;
            if(k == SDLK_RETURN || k == SDLK_KP_ENTER){ c = 13; kc = 0x24; } else if(k == SDLK_BACKSPACE){ c = 8; kc = 0x33; }
            else if(k == SDLK_TAB){ c = 9; kc = 0x30; } else if(k == SDLK_ESCAPE){ c = 27; kc = 0x35; }
            else if(k == SDLK_DELETE){ c = 127; kc = 0x75; }
            else if(k == SDLK_LEFT){ c = 28; kc = 0x7B; } else if(k == SDLK_RIGHT){ c = 29; kc = 0x7C; }
            else if(k == SDLK_UP){ c = 30; kc = 0x7E; } else if(k == SDLK_DOWN){ c = 31; kc = 0x7D; }
            else if(k >= 32 && k < 127 && (e.key.keysym.mod & (KMOD_GUI | KMOD_CTRL))) c = k;
            if(c) evpush(3, c | kc << 8, mx, my);
        }
    }
    run_script();
}

int plat_quit_requested(void){ return quit_req; }
int plat_modifiers(void){ return held_mods(); }               /* the keys down right now */
int plat_key_modifiers(void){ return held_mods() | key_mods; } /* plus those of the last key event */
void plat_get_mouse(int *h, int *v){ plat_pump(); if(h) *h = mx; if(v) *v = my; }
int plat_button(void){ plat_pump(); plat_present(); return mdown; }
uint32_t plat_ticks(void){ return (uint32_t)((uint64_t)(SDL_GetTicks() - start_ms) * 60 / 1000); }
void plat_post_event(int what, int msg){ evpush(what, msg, mx, my); }
void plat_inject_click(int x, int y){ evpush(1, 0, x, y); evpush(2, 0, x, y); }

int plat_next_event(int *what, int *msg, int *h, int *v){
    plat_pump();
    if(evhead == evtail){ if(what) *what = 0; if(h) *h = mx; if(v) *v = my; return 0; }
    if(what) *what = evq[evhead].what; if(msg) *msg = evq[evhead].msg;
    if(h) *h = evq[evhead].h; if(v) *v = evq[evhead].v;
    if(evq[evhead].what == 3) key_mods = evq[evhead].mods;
    evhead = (evhead + 1) % EVQ; return 1;
}

void plat_handoff(void){
    kpwin_save(win);
    const char *s = getenv("MRSHOT"); if(s && tex) write_ppm(s);
    SDL_SetCursor(SDL_GetDefaultCursor());
    if(tex) SDL_DestroyTexture(tex); tex = NULL;
#ifdef _WIN32
    /* Windows stops delivering mouse messages to a window that outlives the library
     * that made it, so each program gets its own, where the last one was. */
    if(win){
        kp_host->wmax = (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) != 0;
        if(kp_host->wmax) SDL_RestoreWindow(win);
        kp_host->ww = native_window_rect(kp_host->rect) ? 1 : 0;
        if(ren) SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win); win = NULL; ren = NULL; kp_host->win = kp_host->ren = NULL;
    }
#endif
}

void plat_shutdown(void){
    kpwin_save(win);
    if(getenv("KPHEAP")) fprintf(stderr, "[heap] %u KB used\n", mr_heap_used() / 1024);
    const char *s = getenv("MRSHOT"); if(s && tex) write_ppm(s);
    if(tex) SDL_DestroyTexture(tex); if(ren) SDL_DestroyRenderer(ren);
    if(win) SDL_DestroyWindow(win); tex = NULL; SDL_Quit();
}

/* SetCursor: a 16x16 1-bit Mac cursor. */
void plat_cursor(const uint8_t *data, const uint8_t *mask, int hx, int hy){
    static SDL_Cursor *cur;
    uint32_t px[32 * 32];
    uint8_t cell[16][16];                       /* 0 clear, 1 black, 2 white */
    int black = 0, white = 0;
    for(int y = 0; y < 16; y++) for(int x = 0; x < 16; x++){
        int d = (data[y * 2 + x / 8] >> (7 - x % 8)) & 1, m = (mask[y * 2 + x / 8] >> (7 - x % 8)) & 1;
        cell[y][x] = d ? 1 : m ? 2 : 0;
        black += d; white += m && !d;
    }
    /* A one-colour cursor (the Mac inverted what was under it) would vanish on a
     * background of its own colour, so edge it with the other one. */
    int edge = (black && !white) ? 2 : (white && !black) ? 1 : 0;
    for(int y = 0; y < 32; y++) for(int x = 0; x < 32; x++){
        int sx = x / 2, sy = y / 2, v = cell[sy][sx];
        if(!v && edge){
            for(int j = -1; j <= 1; j++) for(int i = -1; i <= 1; i++){
                int ny = (y + j) / 2, nx = (x + i) / 2;
                if(y + j >= 0 && x + i >= 0 && ny < 16 && nx < 16 && cell[ny][nx] == 3 - edge) v = edge;
            }
        }
        px[y * 32 + x] = v == 1 ? 0xFF000000u : v == 2 ? 0xFFFFFFFFu : 0;
    }
    const char *dump = getenv("KPCURDUMP");
    if(dump){ int n = 0; for(int i = 0; i < 32 * 32; i++) n += px[i] != 0; fprintf(stderr, "[cursor] %d pixels\n", n); }
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(px, 32, 32, 32, 32 * 4, SDL_PIXELFORMAT_ARGB8888);
    if(!s) return;
    SDL_Cursor *c = SDL_CreateColorCursor(s, hx * 2, hy * 2);
    SDL_FreeSurface(s);
    if(c){ SDL_SetCursor(c); if(cur) SDL_FreeCursor(cur); cur = c; }
}
void plat_cursor_show(int on){ SDL_ShowCursor(on ? SDL_ENABLE : SDL_DISABLE); }
