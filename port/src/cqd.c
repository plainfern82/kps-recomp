/* cqd.c - an 8-bit Color QuickDraw, Window/Event/Dialog layer for macrecomp.
 *
 * Replaces runtime/quickdraw.c (same qd_* interface, so dialog.c and textedit.c
 * draw through it) and takes traps ahead of toolbox.c via mr_trap_hook. All
 * drawing state lives in guest memory, in real GrafPort / CGrafPort / PixMap
 * layouts, because applications read those records directly.
 *
 * Regions are rectangles (as in macrecomp). Written from the documented
 * Inside Macintosh layouts; no Apple code. */
#include "macrecomp/m68k.h"
#include "macrecomp/toolbox.h"
#include "cqd.h"
#include "cnative.h"
#include <limits.h>
#include <errno.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <sys/clonefile.h>
#elif !defined(_WIN32)
static inline int clonefile(const char *from, const char *to, int flags){ (void)from; (void)to; (void)flags; return -1; }   /* callers fall back to a link */
#endif
#include "host.h"
void plat_reset_input(void);
extern const char *app_build;
#include "cfiles.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <sys/stat.h>
#include <time.h>
#include <ctype.h>

uint8_t qd_fb[QD_H][QD_W];           /* unused; declared by toolbox.h */

/* ================= guest helpers ================= */
static uint16_t pop16(void){ uint16_t v = m68k_r16(SP); SP += 2; return v; }
static uint32_t pop32(void){ uint32_t v = m68k_r32(SP); SP += 4; return v; }
static int16_t pops(void){ return (int16_t)pop16(); }
static void ret16(int v){ m68k_w16(SP, (uint16_t)v); }
static void ret32(uint32_t v){ m68k_w32(SP, v); }
static void retbool(int v){ m68k_w16(SP, v ? 0x0100 : 0); }
static int s16(uint32_t a){ return (int16_t)m68k_r16(a); }
static Rect rrect(uint32_t p){ Rect r = { s16(p), s16(p+2), s16(p+4), s16(p+6) }; return r; }
static void wrect(uint32_t p, Rect r){ m68k_w16(p, r.top); m68k_w16(p+2, r.left); m68k_w16(p+4, r.bottom); m68k_w16(p+6, r.right); }
static Rect mkr(int t, int l, int b, int r){ Rect x = { t, l, b, r }; return x; }
static int rempty(Rect r){ return r.right <= r.left || r.bottom <= r.top; }
static Rect rsect(Rect a, Rect b){
    Rect o = { a.top > b.top ? a.top : b.top, a.left > b.left ? a.left : b.left,
               a.bottom < b.bottom ? a.bottom : b.bottom, a.right < b.right ? a.right : b.right };
    if(rempty(o)) o = mkr(0,0,0,0);
    return o;
}
static uint32_t deref(uint32_t h){ return h ? m68k_r32(h) : 0; }

static uint32_t new_rgn(Rect r){ uint32_t h = mr_new_handle(10); m68k_w16(deref(h), 10); wrect(deref(h)+2, r); return h; }
static Rect rgn_box(uint32_t h){ return h ? rrect(deref(h)+2) : mkr(-32767,-32767,32767,32767); }
static void rgn_set(uint32_t h, Rect r){ if(h){ m68k_w16(deref(h), 10); wrect(deref(h)+2, r); } }

/* ================= colour ================= */
static uint8_t clut[256][3];
/* Movies are shown in full colour: wherever the screen still holds the pixel a
 * movie put there, the movie's true colour goes out instead. (A change from the
 * original, which was limited to 256.) Anything drawn over it wins. */
static uint32_t movie_rgb[QD_W * QD_H];
static int16_t movie_idx[QD_W * QD_H];
static int movie_shown;
static void movie_colour_off(void){ movie_shown = 0; }
static void movie_colour(int x, int y, int idx, const uint8_t *c){
    if(x < 0 || y < 0 || x >= QD_W || y >= QD_H) return;
    if(!movie_shown){ memset(movie_idx, 0xFF, sizeof movie_idx); movie_shown = 1; }     /* -1: none */
    movie_idx[y * QD_W + x] = (int16_t)idx;
    movie_rgb[y * QD_W + x] = 0xFF000000u | c[0] << 16 | c[1] << 8 | c[2];
}
static uint8_t inv[32][32][32];
static void build_clut(void){
    static const uint8_t cube[6] = { 0xFF,0xCC,0x99,0x66,0x33,0x00 };
    static const uint8_t ramp[10] = { 0xEE,0xDD,0xBB,0xAA,0x88,0x77,0x55,0x44,0x22,0x11 };
    int n = 0;
    for(int r = 0; r < 6; r++) for(int g = 0; g < 6; g++) for(int b = 0; b < 6; b++){
        if(n == 215) break;
        clut[n][0] = cube[r]; clut[n][1] = cube[g]; clut[n][2] = cube[b]; n++; }
    for(int c = 0; c < 4; c++) for(int i = 0; i < 10; i++, n++){
        clut[n][0] = (c == 0 || c == 3) ? ramp[i] : 0;
        clut[n][1] = (c == 1 || c == 3) ? ramp[i] : 0;
        clut[n][2] = (c == 2 || c == 3) ? ramp[i] : 0; }
    clut[255][0] = clut[255][1] = clut[255][2] = 0;
    for(int r = 0; r < 32; r++) for(int g = 0; g < 32; g++) for(int b = 0; b < 32; b++){
        int R = r * 255 / 31, G = g * 255 / 31, B = b * 255 / 31, best = 0; long bd = 1L << 30;
        for(int i = 0; i < 256; i++){
            long d = (long)(R-clut[i][0])*(R-clut[i][0]) + (long)(G-clut[i][1])*(G-clut[i][1]) + (long)(B-clut[i][2])*(B-clut[i][2]);
            if(d < bd){ bd = d; best = i; } }
        inv[r][g][b] = best; }
}
static int rgb2i(int r, int g, int b){
    if(r == 255 && g == 255 && b == 255) return 0;
    if(!r && !g && !b) return 255;
    return inv[r >> 3][g >> 3][b >> 3];
}
/* RGBColor in guest memory (16 bits per channel) */
static int rgbp2i(uint32_t p){ return rgb2i(m68k_r8(p), m68k_r8(p+2), m68k_r8(p+4)); }
static void i2rgbp(int i, uint32_t p){ for(int c = 0; c < 3; c++) m68k_w16(p + 2*c, clut[i][c] * 0x101); }

/* ================= surfaces ================= */
typedef struct { uint32_t base, ctab; int rb, depth; Rect b; } Surf;
static uint32_t g_screen, g_ctab, g_pmh, g_gdh, g_curgd;

static Surf screen_surf(void){ Surf s = { g_screen, g_ctab, QD_W, 8, { 0, 0, QD_H, QD_W } }; return s; }
static Surf surf_pm(uint32_t pm){
    Surf s = { m68k_r32(pm), m68k_r32(pm+42), m68k_r16(pm+4) & 0x3FFF, s16(pm+32), rrect(pm+6) };
    return s;
}
/* a BitMap*, PixMap* or the address of a CGrafPort's portPixMap field */
static Surf surf_bits(uint32_t bm){
    uint16_t rb = m68k_r16(bm+4);
    if((rb & 0xC000) == 0xC000) return surf_pm(deref(m68k_r32(bm)));
    if(rb & 0x8000) return surf_pm(bm);
    Surf s = { m68k_r32(bm), 0, rb, 1, rrect(bm+6) };
    if(s.base == g_screen && g_screen){ s.rb = QD_W; s.depth = 8; s.ctab = g_ctab; }
    return s;
}
static int px_get(const Surf *s, int x, int y){
    x -= s->b.left; y -= s->b.top;
    uint32_t row = s->base + (uint32_t)y * s->rb;
    switch(s->depth){
    case 8: return m68k_r8(row + x);
    case 1: return (m68k_r8(row + (x >> 3)) >> (7 - (x & 7))) & 1;
    case 4: return (m68k_r8(row + (x >> 1)) >> ((x & 1) ? 0 : 4)) & 15;
    case 2: return (m68k_r8(row + (x >> 2)) >> (6 - 2 * (x & 3))) & 3;
    case 16: { int v = m68k_r16(row + 2*x); return rgb2i((v >> 7) & 0xF8, (v >> 2) & 0xF8, (v << 3) & 0xF8); }
    case 32: return rgb2i(m68k_r8(row + 4*x + 1), m68k_r8(row + 4*x + 2), m68k_r8(row + 4*x + 3));
    }
    return 0;
}
static void px_put(const Surf *s, int x, int y, int v){
    x -= s->b.left; y -= s->b.top;
    uint32_t row = s->base + (uint32_t)y * s->rb;
    switch(s->depth){
    case 8: m68k_w8(row + x, v); break;
    case 1: { uint32_t a = row + (x >> 3); int bit = 0x80 >> (x & 7);
              m68k_w8(a, v ? (m68k_r8(a) | bit) : (m68k_r8(a) & ~bit)); } break;
    case 4: { uint32_t a = row + (x >> 1); int sh = (x & 1) ? 0 : 4;
              m68k_w8(a, (m68k_r8(a) & ~(15 << sh)) | ((v & 15) << sh)); } break;
    case 2: { uint32_t a = row + (x >> 2); int sh = 6 - 2 * (x & 3);
              m68k_w8(a, (m68k_r8(a) & ~(3 << sh)) | ((v & 3) << sh)); } break;
    case 16: m68k_w16(row + 2*x, ((clut[v&255][0] >> 3) << 10) | ((clut[v&255][1] >> 3) << 5) | (clut[v&255][2] >> 3)); break;
    case 32: m68k_w32(row + 4*x, ((uint32_t)clut[v&255][0] << 16) | (clut[v&255][1] << 8) | clut[v&255][2]); break;
    }
}
/* colour-table lookup: pixel value of a surface -> screen palette index */
static void ctab_map(uint32_t ctabh, int depth, uint8_t map[256]){
    int n = 1 << (depth > 8 ? 8 : depth);
    for(int i = 0; i < 256; i++) map[i] = i;
    if(depth > 8 || !ctabh || ctabh == g_ctab){
        if(depth == 1){ map[0] = 0; map[1] = 255; }
        else if(depth < 8) for(int i = 0; i < n; i++){ int v = 255 - i * 255 / (n-1); map[i] = rgb2i(v, v, v); }
        return;
    }
    uint32_t t = deref(ctabh); int flags = m68k_r16(t+4), cnt = s16(t+6) + 1;
    for(int i = 0; i < cnt && i < 256; i++){
        uint32_t e = t + 8 + 8*i; int idx = (flags & 0x8000) ? i : (m68k_r16(e) & 255);
        map[idx] = rgbp2i(e+2); }
}

/* ================= current port ================= */
static uint32_t g_gp;                /* &qd.thePort */
static uint32_t g_port, g_wport;     /* current port; the screen-wide port */
static uint32_t the_port(void){ return (g_gp && m68k_r32(g_gp)) ? m68k_r32(g_gp) : g_port; }
static void set_port(uint32_t p){ if(!p) return; g_port = p; if(g_gp) m68k_w32(g_gp, p); }
static int is_color(uint32_t p){ return (m68k_r16(p+6) & 0xC000) == 0xC000; }
static Surf port_surf(void){ return surf_bits(the_port() + 2); }
static Rect port_clip(void){
    uint32_t p = the_port(); Surf s = port_surf();
    Rect c = rsect(s.b, rrect(p+16));
    c = rsect(c, rgn_box(m68k_r32(p+24)));
    return rsect(c, rgn_box(m68k_r32(p+28)));
}
static int old_color(uint32_t v, int dflt){
    switch(v){ case 33: return 255; case 30: return 0; case 205: return rgb2i(0xDD,0x08,0x06);
    case 341: return rgb2i(0,0x80,0x11); case 409: return rgb2i(0,0,0xD4); case 273: return rgb2i(2,0xAB,0xEA);
    case 137: return rgb2i(0xF2,8,0x84); case 69: return rgb2i(0xFC,0xF3,5); }
    return dflt;
}
static int fg_index(void){ uint32_t p = the_port(); return is_color(p) ? (int)(m68k_r32(p+80) & 255) : old_color(m68k_r32(p+80), 255); }
static int bk_index(void){ uint32_t p = the_port(); return is_color(p) ? (int)(m68k_r32(p+84) & 255) : old_color(m68k_r32(p+84), 0); }

/* ---- patterns ---- */
typedef struct { uint8_t bits[8]; int color, w, h; Surf s; uint8_t map[256]; } Pat;
static Pat pat_bits(uint32_t p8){ Pat p; memset(&p, 0, sizeof p); for(int i = 0; i < 8; i++) p.bits[i] = m68k_r8(p8+i); return p; }
static Pat pat_solid(int black){ Pat p; memset(&p, 0, sizeof p); memset(p.bits, black ? 0xFF : 0, 8); return p; }
static Pat pat_pix(uint32_t ph){
    uint32_t pp = deref(ph);
    if(!pp) return pat_solid(1);
    if(s16(pp) != 1) return pat_bits(pp + 20);
    Pat p; memset(&p, 0, sizeof p);
    uint32_t pm = deref(m68k_r32(pp+2));
    if(!pm) return pat_bits(pp + 20);
    p.color = 1; p.s = surf_pm(pm); p.s.base = deref(m68k_r32(pp+6));
    p.w = p.s.b.right - p.s.b.left; p.h = p.s.b.bottom - p.s.b.top;
    ctab_map(p.s.ctab, p.s.depth, p.map);
    if(p.w <= 0 || p.h <= 0) return pat_bits(pp + 20);
    return p;
}
/* port field at 32 (bk), 58 (pen), 62 (fill) of a CGrafPort holds a PixPatHandle */
static Pat port_pat(int cofs, int oofs){
    uint32_t p = the_port();
    return is_color(p) ? pat_pix(m68k_r32(p + cofs)) : pat_bits(p + oofs);
}
static Pat pen_pat(void){ return port_pat(58, 58); }
static Pat bk_pat(void){ return port_pat(32, 32); }
static uint32_t new_pixpat1(const uint8_t bits[8]){
    uint32_t h = mr_new_handle(28), p = deref(h);
    for(int i = 0; i < 8; i++) m68k_w8(p + 20 + i, bits[i]);
    return h;
}
static void port_set_pat(int cofs, int oofs, uint32_t bits8){
    uint32_t p = the_port(); uint8_t b[8]; for(int i = 0; i < 8; i++) b[i] = m68k_r8(bits8+i);
    if(is_color(p)) m68k_w32(p + cofs, new_pixpat1(b));
    else for(int i = 0; i < 8; i++) m68k_w8(p + oofs + i, b[i]);
}

/* A shaped clipRgn / mask region in force for the current call (cregion.inc). */
static struct { const void *a, *b; uint32_t base; int top, left; } shaped;
static int shaped_allows(const Surf *s, int x, int y);

/* ---- transfer modes ---- */
static int g_opc[3] = { 0x80, 0x80, 0x80 };
static int arith(int mode, int s, int d){
    int out[3];
    for(int c = 0; c < 3; c++){
        int a = clut[s][c], b = clut[d][c];
        switch(mode){
        case 32: out[c] = (a * g_opc[c] + b * (255 - g_opc[c])) / 255; break;
        case 33: out[c] = a + b > g_opc[c] ? g_opc[c] : a + b; break;
        case 34: out[c] = (a + b) & 255; break;
        case 35: out[c] = b - a < g_opc[c] ? g_opc[c] : b - a; break;
        case 37: out[c] = a > b ? a : b; break;
        case 38: out[c] = (b - a) & 255; break;
        case 39: out[c] = a < b ? a : b; break;
        default: out[c] = a;
        }
    }
    return rgb2i(out[0], out[1], out[2]);
}
/* one source pixel (an index; for 1-bit sources `bit` says which) onto the surface */
static void blit_px(const Surf *s, int x, int y, int src, int bit, int mode, int fg, int bk){
    if((shaped.a || shaped.b) && !shaped_allows(s, x, y)) return;
    if(mode >= 32){
        if(mode == 36){ if(src != bk) px_put(s, x, y, src); return; }
        if(mode == 50){ if(bit){ int d = px_get(s, x, y); px_put(s, x, y, d == bk ? fg : d == fg ? bk : d); } return; }
        px_put(s, x, y, s->depth == 1 ? bit : arith(mode, src, px_get(s, x, y))); return;
    }
    int m = mode & 3, neg = mode & 4;
    if(neg){ bit = !bit; if(m == 0 && bit >= 0) src = bit ? fg : bk; }
    if(s->depth == 1){ fg = 1; bk = 0; src = bit; }
    switch(m){
    case 0: px_put(s, x, y, src); break;
    case 1: if(bit) px_put(s, x, y, src); break;
    case 2: if(bit) px_put(s, x, y, px_get(s, x, y) ^ ((1 << (s->depth > 8 ? 8 : s->depth)) - 1)); break;
    case 3: if(bit) px_put(s, x, y, bk); break;
    }
}
static void pat_px(const Surf *s, int x, int y, const Pat *p, int mode, int fg, int bk){
    int src, bit;
    if(p->color){
        int px = ((x % p->w) + p->w) % p->w, py = ((y % p->h) + p->h) % p->h;
        src = p->map[px_get(&p->s, p->s.b.left + px, p->s.b.top + py) & 255]; bit = 1;
    } else {
        bit = (p->bits[y & 7] >> (7 - (x & 7))) & 1; src = bit ? fg : bk;
    }
    blit_px(s, x, y, src, bit, mode >= 8 && mode < 16 ? mode - 8 : mode, fg, bk);
}

/* ================= shapes ================= */
enum { SH_RECT, SH_OVAL, SH_RRECT, SH_ARC };
typedef struct { int kind; Rect r; int ow, oh, a0, da; } Shape;
static int in_ellipse(double x, double y, Rect r){
    double rx = (r.right - r.left) / 2.0, ry = (r.bottom - r.top) / 2.0;
    if(rx <= 0 || ry <= 0) return 0;
    double dx = (x - (r.left + rx)) / rx, dy = (y - (r.top + ry)) / ry;
    return dx*dx + dy*dy <= 1.0;
}
static int inside(const Shape *sh, int x, int y){
    Rect r = sh->r; double cx = x + 0.5, cy = y + 0.5;
    if(x < r.left || x >= r.right || y < r.top || y >= r.bottom) return 0;
    if(sh->kind == SH_RECT) return 1;
    if(sh->kind == SH_OVAL) return in_ellipse(cx, cy, r);
    if(sh->kind == SH_ARC){
        if(!in_ellipse(cx, cy, r)) return 0;
        double ang = atan2((cx - (r.left + r.right) / 2.0) / (r.right - r.left),
                           ((r.top + r.bottom) / 2.0 - cy) / (r.bottom - r.top)) * 180 / M_PI;
        double a0 = sh->a0, da = sh->da; if(da < 0){ a0 += da; da = -da; }
        double t = fmod(ang - a0 + 720.0, 360.0);
        return da >= 360 || t <= da;
    }
    int ow = sh->ow < r.right - r.left ? sh->ow : r.right - r.left, oh = sh->oh < r.bottom - r.top ? sh->oh : r.bottom - r.top;
    int hx = ow / 2, hy = oh / 2;
    if((x >= r.left + hx && x < r.right - hx) || (y >= r.top + hy && y < r.bottom - hy)) return 1;
    int l = x < r.left + hx ? r.left : r.right - ow, t = y < r.top + hy ? r.top : r.bottom - oh;
    return in_ellipse(cx, cy, mkr(t, l, t + oh, l + ow));
}
enum { V_FRAME, V_PAINT, V_ERASE, V_INVERT, V_FILL };
static void verb_pat(int verb, const Pat *fill, Pat *p, int *mode){
    if(verb == V_ERASE){ *p = bk_pat(); *mode = 8; }
    else if(verb == V_FILL){ *p = *fill; *mode = 8; }
    else if(verb == V_INVERT){ *p = pat_solid(1); *mode = 10; }
    else { *p = pen_pat(); *mode = s16(the_port() + 56); }
}
/* between OpenRgn and CloseRgn */
static struct { int open, n; Rect b; uint8_t *m; int x[4000], y[4000]; } rrgn;
static void rgn_record_shape(const Shape *sh);

static void draw_shape(Shape sh, int verb, const Pat *fill){
    /* A deliberate change to the original: Kid Pix rules the top and bottom of the
     * paint area's bezel on the picture's own first and last rows, so redrawing
     * there wipes the lines. Move them (and the shadow) one pixel outwards. */
    if(sh.kind == SH_RECT && sh.r.left == 43 && sh.r.top == 2 && sh.r.bottom == 421 && sh.r.right == 619 && verb == V_FRAME){
        sh.r.top = 1; sh.r.bottom = 422; }
    if(sh.kind == SH_RECT && sh.r.left == 45 && sh.r.top == 421 && sh.r.bottom == 422 && sh.r.right == 621 && verb == V_PAINT){
        sh.r.top = 422; sh.r.bottom = 423; }
    if(rrgn.open && verb == V_FRAME){ rgn_record_shape(&sh); return; }
    uint32_t port = the_port(); if(!port) return;
    if(verb == V_FRAME && s16(port+66) < 0) return;
    Surf s = port_surf(); Rect c = rsect(port_clip(), sh.r);
    Pat p; int mode; verb_pat(verb, fill, &p, &mode);
    int fg = fg_index(), bk = bk_index();
    Shape in = sh; int pw = s16(port+54), ph = s16(port+52);
    in.r = mkr(sh.r.top + ph, sh.r.left + pw, sh.r.bottom - ph, sh.r.right - pw);
    in.ow -= 2*pw; in.oh -= 2*ph;
    if(in.ow < 0) in.ow = 0; if(in.oh < 0) in.oh = 0;
    if(verb == V_FRAME && (pw <= 0 || ph <= 0)) return;
    for(int y = c.top; y < c.bottom; y++) for(int x = c.left; x < c.right; x++){
        if(!inside(&sh, x, y)) continue;
        if(verb == V_FRAME && !rempty(in.r)){
            if(sh.kind == SH_ARC){ Shape i2 = in; i2.a0 = 0; i2.da = 360; if(inside(&i2, x, y)) continue; }
            else if(inside(&in, x, y)) continue;
        }
        pat_px(&s, x, y, &p, mode, fg, bk);
    }
}
static Shape rect_shape(Rect r){ Shape s = { SH_RECT, r, 0, 0, 0, 360 }; return s; }

/* ---- lines and polygons: collect a mask, then apply the pattern once, so
 * XOR pens do not undo themselves where stamps overlap ---- */
static uint8_t *mask; static Rect mbox;
static void mask_begin(Rect box){ mbox = box; mask = calloc(1, rempty(box) ? 1 : (size_t)(box.right-box.left) * (box.bottom-box.top)); }
static void mask_set(int x, int y){
    if(x >= mbox.left && x < mbox.right && y >= mbox.top && y < mbox.bottom)
        mask[(y - mbox.top) * (mbox.right - mbox.left) + (x - mbox.left)] = 1;
}
static void mask_apply(int verb, const Pat *fill){
    Surf s = port_surf(); Pat p; int mode; verb_pat(verb, fill, &p, &mode);
    int fg = fg_index(), bk = bk_index();
    for(int y = mbox.top; y < mbox.bottom; y++) for(int x = mbox.left; x < mbox.right; x++)
        if(mask[(y - mbox.top) * (mbox.right - mbox.left) + (x - mbox.left)]) pat_px(&s, x, y, &p, mode, fg, bk);
    free(mask); mask = NULL;
}
static void mask_line(int x0, int y0, int x1, int y1, int pw, int ph){
    int dx = abs(x1-x0), dy = -abs(y1-y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for(int guard = 0; guard < 20000; guard++){
        for(int j = 0; j < ph; j++) for(int i = 0; i < pw; i++) mask_set(x0+i, y0+j);
        if(x0 == x1 && y0 == y1) break;
        int e2 = 2*e; if(e2 >= dy){ e += dy; x0 += sx; } if(e2 <= dx){ e += dx; y0 += sy; }
    }
}

#define MAXPOLY 4000
static struct { int x, y; } polypt[MAXPOLY]; static int npoly, polyopen; static uint32_t polyh;

static void line_to(int h, int v){
    uint32_t port = the_port(); if(!port) return;
    int ov = s16(port+48), oh = s16(port+50);
    m68k_w16(port+48, v); m68k_w16(port+50, h);
    if(polyopen){
        if(!npoly){ polypt[0].x = oh; polypt[0].y = ov; npoly = 1; }
        if(npoly < MAXPOLY){ polypt[npoly].x = h; polypt[npoly].y = v; npoly++; }
        return;
    }
    if(rrgn.open){
        if(!rrgn.n){ rrgn.x[0] = oh; rrgn.y[0] = ov; rrgn.n = 1; }
        if(rrgn.n < 4000){ rrgn.x[rrgn.n] = h; rrgn.y[rrgn.n] = v; rrgn.n++; }
        return;
    }
    if(s16(port+66) < 0) return;
    int pw = s16(port+54), ph = s16(port+52); if(pw <= 0 || ph <= 0) return;
    mask_begin(rsect(port_clip(), mkr(ov < v ? ov : v, oh < h ? oh : h, (ov > v ? ov : v) + ph, (oh > h ? oh : h) + pw)));
    mask_line(oh, ov, h, v, pw, ph);
    mask_apply(V_PAINT, NULL);
}
static void draw_poly(uint32_t ph_, int verb, const Pat *fill){
    uint32_t p = deref(ph_); if(!p) return;
    int n = (m68k_r16(p) - 10) / 4; if(n < 2) return;
    uint32_t port = the_port(); int pw = s16(port+54), ph = s16(port+52);
    Rect box = rrect(p+2);
    if(verb == V_FRAME){ box.right += pw; box.bottom += ph; }
    mask_begin(rsect(port_clip(), box));
    if(verb == V_FRAME){
        for(int i = 1; i < n; i++)
            mask_line(s16(p+10+4*(i-1)+2), s16(p+10+4*(i-1)), s16(p+10+4*i+2), s16(p+10+4*i), pw, ph);
    } else {
        for(int y = mbox.top; y < mbox.bottom; y++){
            double xs[512]; int k = 0; double cy = y + 0.5;
            for(int i = 0; i < n && k < 512; i++){
                int j = (i + 1) % n;
                double y0 = s16(p+10+4*i), x0 = s16(p+12+4*i), y1 = s16(p+10+4*j), x1 = s16(p+12+4*j);
                if((y0 <= cy && y1 > cy) || (y1 <= cy && y0 > cy)) xs[k++] = x0 + (cy - y0) * (x1 - x0) / (y1 - y0);
            }
            for(int i = 1; i < k; i++){ double v = xs[i]; int j = i; while(j && xs[j-1] > v){ xs[j] = xs[j-1]; j--; } xs[j] = v; }
            for(int i = 0; i + 1 < k; i += 2) for(int x = (int)ceil(xs[i] - 0.5); x < (int)ceil(xs[i+1] - 0.5); x++) mask_set(x, y);
        }
    }
    mask_apply(verb, fill);
}

#include "cregion.inc"
static int shaped_allows(const Surf *s, int x, int y){
    if(s->base != shaped.base || s->b.top != shaped.top || s->b.left != shaped.left) return 1;
    return (!shaped.a || mask_at(shaped.a, x, y)) && (!shaped.b || mask_at(shaped.b, x, y));
}

/* ================= CopyBits ================= */
static void copy_bits(Surf src, Surf dst, Rect sr, Rect dr, int mode, Rect clip, const Surf *msk, Rect mr){
    int sw = sr.right - sr.left, sh = sr.bottom - sr.top, dw = dr.right - dr.left, dh = dr.bottom - dr.top;
    if(sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 || !src.base || !dst.base) return;
    Rect c = rsect(rsect(dr, dst.b), clip); if(rempty(c)) return;
    uint8_t map[256]; ctab_map(src.ctab, src.depth, map);
    /* a 4-colour or 16-colour destination holds numbers in its own palette */
    uint8_t into[256]; int narrow = src.depth > 1 && dst.depth > 1 && dst.depth < 8 && dst.ctab && dst.ctab != g_ctab;
    if(narrow){
        uint32_t t = deref(dst.ctab); int flags = m68k_r16(t+4), cnt = s16(t+6) + 1;
        for(int i = 0; i < 256; i++){
            long best = -1; into[i] = 0;
            for(int k = 0; k < cnt && k < (1 << dst.depth); k++){
                uint32_t e = t + 8 + 8*k; long d = 0;
                for(int j = 0; j < 3; j++){ long x = clut[i][j] - (int)(m68k_r16(e + 2 + 2*j) >> 8); d += x * x; }
                if(best < 0 || d < best){ best = d; into[i] = (uint8_t)((flags & 0x8000) ? k : (m68k_r16(e) & 255)); }
            }
        }
    }
    int fg = the_port() ? fg_index() : 255, bk = the_port() ? bk_index() : 0;
    int w = c.right - c.left, h = c.bottom - c.top;
    int16_t *tmp = malloc((size_t)w * h * 2); if(!tmp) return;
    for(int y = c.top; y < c.bottom; y++){          /* read first: src and dst may overlap */
        int sy = sr.top + (int)((long)(y - dr.top) * sh / dh);
        for(int x = c.left; x < c.right; x++){
            int sx = sr.left + (int)((long)(x - dr.left) * sw / dw), v = -1;
            if(sx >= src.b.left && sx < src.b.right && sy >= src.b.top && sy < src.b.bottom) v = px_get(&src, sx, sy);
            if(v >= 0 && msk){
                int mx = mr.left + (int)((long)(x - dr.left) * (mr.right - mr.left) / dw);
                int my = mr.top + (int)((long)(y - dr.top) * (mr.bottom - mr.top) / dh);
                if(mx < msk->b.left || mx >= msk->b.right || my < msk->b.top || my >= msk->b.bottom || !px_get(msk, mx, my)) v = -1;
            }
            tmp[(y - c.top) * w + (x - c.left)] = v;
        }
    }
    for(int y = c.top; y < c.bottom; y++) for(int x = c.left; x < c.right; x++){
        int v = tmp[(y - c.top) * w + (x - c.left)]; if(v < 0) continue;
        if(src.depth == 1) blit_px(&dst, x, y, v ? fg : bk, v, mode & 0x3F, fg, bk);
        else {
            int col = map[v & 255];
            if(narrow) px_put(&dst, x, y, into[col]);
            else if(dst.depth == 1) blit_px(&dst, x, y, col == 255, col != 0, mode & 0x3F, 1, 0);
            else blit_px(&dst, x, y, col, col != 0, mode & 0x3F, fg, bk);
        }
    }
    free(tmp);
}
/* clip that applies when drawing into `bm`: the port's, if it is the port's bits */
static Rect dest_clip(const Surf *d){
    if(the_port()){ Surf p = port_surf(); if(p.base == d->base && p.b.top == d->b.top && p.b.left == d->b.left) return port_clip(); }
    return d->b;
}

/* ================= fonts (the app's own FOND / FONT / NFNT) ================= */
static uint32_t font_res(int fam, int size){
    uint32_t fh = mr_res_get(0x464F4E44u, fam);
    if(fh){
        uint32_t f = deref(fh) + 52; int n = s16(f) + 1, best = -1, bd = 999;
        for(int i = 0; i < n; i++){
            int sz = s16(f+2+6*i), st = s16(f+4+6*i), d = abs(sz - size) + (st ? 100 : 0);
            if(sz && d < bd){ bd = d; best = s16(f+6+6*i); } }
        if(best >= 0 && bd < 4){
            uint32_t h = mr_res_get(0x4E464E54u, best); if(!h) h = mr_res_get(0x464F4E54u, best);
            if(h) return h; }
    }
    return mr_res_get(0x464F4E54u, fam * 128 + size);
}
static uint32_t cur_font(int *scale){
    uint32_t p = the_port(); int fam = s16(p+68), size = s16(p+74); if(!size) size = 12;
    *scale = size >= 18 ? 2 : 1;
    uint32_t h = font_res(fam, size);
    return h ? deref(h) : 0;
}
static int glyph_info(uint32_t f, int ch, int *loc, int *w, int *off, int *adv){
    int first = s16(f+2), last = s16(f+4), idx = ch - first;
    if(ch < first || ch > last) idx = last - first + 1;
    uint32_t rowwords = m68k_r16(f+24), height = m68k_r16(f+14);
    uint32_t loct = f + 26 + rowwords * 2 * height;
    uint32_t owt = f + 16 + 2u * m68k_r16(f+16);
    int ow = m68k_r16(owt + 2*idx);
    if(ow == 0xFFFF){ idx = last - first + 1; ow = m68k_r16(owt + 2*idx); if(ow == 0xFFFF) return 0; }
    *loc = m68k_r16(loct + 2*idx); *w = m68k_r16(loct + 2*idx + 2) - *loc;
    *off = (ow >> 8) + s16(f+8); *adv = ow & 255;
    return 1;
}
static int char_width(int ch){
    int sc; uint32_t f = cur_font(&sc); int bold = m68k_r8(the_port()+70) & 1;
    if(f){ int l, w, o, a; return glyph_info(f, ch & 255, &l, &w, &o, &a) ? a + bold : 0; }
    return sys_glyph(ch)->advance * sc + bold;
}
static void draw_char(int ch){
    uint32_t port = the_port(); if(!port) return;
    ch &= 255;
    int sc; uint32_t f = cur_font(&sc);
    int penv = s16(port+48), penh = s16(port+50), adv = char_width(ch);
    int mode = s16(port+72), bold = m68k_r8(port+70) & 1, fg = fg_index(), bk = bk_index();
    Surf s = port_surf(); Rect c = port_clip();
    #define GPX(X,Y,ON) do{ int x_=(X), y_=(Y); if(x_>=c.left&&x_<c.right&&y_>=c.top&&y_<c.bottom) \
        blit_px(&s, x_, y_, (ON)?fg:bk, (ON), mode & 7, fg, bk); }while(0)
    if(f){
        int loc, w, off, a, h = s16(f+14), asc = s16(f+18), rw = m68k_r16(f+24) * 2;
        if(glyph_info(f, ch, &loc, &w, &off, &a)){
            for(int y = 0; y < h; y++) for(int x = 0; x < w; x++){
                int bit = (m68k_r8(f + 26 + y*rw + ((loc+x) >> 3)) >> (7 - ((loc+x) & 7))) & 1;
                for(int b = 0; b <= bold; b++) if(bit || mode == 0) GPX(penh + off + x + b, penv - asc + y, bit);
            }
        }
    } else {
        const SysGlyph *g = sys_glyph(ch);
        for(int row = 0; row < SYSFONT_ROWS; row++) for(int col = 0; col < 24; col++){
            if(!((g->row[row] >> col) & 1)) continue;
            for(int j = 0; j < sc; j++) for(int i = 0; i < sc + bold; i++)
                GPX(penh + (col - 1)*sc + i, penv + (row - SYSFONT_ASCENT)*sc + j, 1);
        }
    }
    m68k_w16(port+50, penh + adv);
}

/* ================= PICT ================= */
static uint32_t pp;                  /* read cursor */
static int pu8(void){ return m68k_r8(pp++); }
static int pu16(void){ int v = m68k_r16(pp); pp += 2; return v; }
static int ps16(void){ return (int16_t)pu16(); }
static uint32_t pu32(void){ uint32_t v = m68k_r32(pp); pp += 4; return v; }
static Rect prect(void){ Rect r = rrect(pp); pp += 8; return r; }

static void unpack(uint8_t *out, int outlen, int count, int words){
    uint32_t end = pp + count; int n = 0;
    while(pp < end){
        int c = (int8_t)pu8();
        if(c >= 0){ int k = (c + 1) * (words ? 2 : 1); while(k--){ int v = pu8(); if(n < outlen) out[n++] = v; } }
        else if(c != -128){ int a = pu8(), b = words ? pu8() : 0; for(int k = 0; k < 1 - c; k++){
            if(n < outlen) out[n++] = a; if(words && n < outlen) out[n++] = b; } }
    }
    pp = end;
}
static void pict_bits(int op, Rect frame, Rect dst){
    int direct = op == 0x9A || op == 0x9B;
    if(direct) pp += 4;
    int rbf = pu16(), rb = rbf & 0x3FFF; Rect b = prect();
    int depth = 1, packType = 0, cmpCount = 3; uint8_t map[256];
    for(int i = 0; i < 256; i++) map[i] = i;
    if(direct || (rbf & 0x8000)){
        pp += 2; packType = pu16(); pp += 4 + 8 + 2; depth = pu16(); cmpCount = pu16(); pp += 2 + 12;
        if(!direct){
            pp += 4; int flags = pu16(), n = ps16() + 1;
            for(int i = 0; i < n; i++){ int val = pu16(); int idx = (flags & 0x8000) ? i : val;
                int r = pu8(); pp++; int g = pu8(); pp++; int bl = pu8(); pp++; map[idx & 255] = rgb2i(r, g, bl); }
        }
    } else { map[0] = 0; map[1] = 255; }
    Rect sr = prect(), dr = prect(); int mode = pu16();
    if(op == 0x91 || op == 0x99 || op == 0x9B){ int n = m68k_r16(pp); pp += n; }
    int h = b.bottom - b.top, w = b.right - b.left;
    if(h <= 0 || w <= 0 || rb > 8192) { return; }
    uint8_t *img = calloc((size_t)w, h), *row = calloc(1, (size_t)rb + 8192);
    for(int y = 0; y < h; y++){
        int packed = !(op == 0x90 || op == 0x91) && rb >= 8 && !(direct && packType == 1);
        if(!packed){ for(int i = 0; i < rb; i++) row[i] = pu8(); }
        else {
            int count = rb > 250 ? pu16() : pu8();
            if(direct && packType == 4) unpack(row, w * cmpCount, count, 0);
            else unpack(row, rb, count, direct && depth == 16);
        }
        for(int x = 0; x < w; x++){
            int v;
            if(depth == 1) v = map[(row[x >> 3] >> (7 - (x & 7))) & 1];
            else if(depth == 2) v = map[(row[x >> 2] >> (6 - 2*(x & 3))) & 3];
            else if(depth == 4) v = map[(row[x >> 1] >> ((x & 1) ? 0 : 4)) & 15];
            else if(depth == 8) v = map[row[x]];
            else if(depth == 16){ int p = row[2*x] << 8 | row[2*x+1]; v = rgb2i((p >> 7) & 0xF8, (p >> 2) & 0xF8, (p << 3) & 0xF8); }
            else if(packType == 4){ int o = cmpCount == 4 ? w : 0; v = rgb2i(row[o+x], row[o+w+x], row[o+2*w+x]); }
            else v = rgb2i(row[4*x+1], row[4*x+2], row[4*x+3]);
            img[y*w + x] = v;
        }
    }
    /* map picture coordinates onto the destination rectangle */
    int fw = frame.right - frame.left, fh = frame.bottom - frame.top, tw = dst.right - dst.left, th = dst.bottom - dst.top;
    if(fw > 0 && fh > 0){
        Rect d = mkr(dst.top + (long)(dr.top - frame.top) * th / fh, dst.left + (long)(dr.left - frame.left) * tw / fw,
                     dst.top + (long)(dr.bottom - frame.top) * th / fh, dst.left + (long)(dr.right - frame.left) * tw / fw);
        Surf s = port_surf(); Rect c = rsect(port_clip(), d);
        int dw = d.right - d.left, dh = d.bottom - d.top, fg = fg_index(), bk = bk_index();
        for(int y = c.top; y < c.bottom; y++) for(int x = c.left; x < c.right; x++){
            int sx = sr.left - b.left + (long)(x - d.left) * (sr.right - sr.left) / dw;
            int sy = sr.top - b.top + (long)(y - d.top) * (sr.bottom - sr.top) / dh;
            if(sx < 0 || sy < 0 || sx >= w || sy >= h) continue;
            int v = img[sy*w + sx];
            blit_px(&s, x, y, v, v != 0, mode & 0x3F, fg, bk);
        }
    }
    free(img); free(row);
}
static void draw_picture(uint32_t pich, Rect dst){
    uint32_t pic = deref(pich); if(!pic || !the_port()) return;
    Rect frame = rrect(pic + 2), last = frame; pp = pic + 10;
    uint32_t end = pic + mr_handle_size(pich);
    int v2 = 0;
    if(m68k_r16(pp) == 0x0011 && m68k_r16(pp+2) == 0x02FF){ v2 = 1; pp += 4; }
    for(int guard = 0; guard < 100000; guard++){
        if(v2 && ((pp - pic) & 1)) pp++;
        if(end > pic + 10 && pp >= end) break;
        int op = v2 ? pu16() : pu8();
        if(op == 0x00FF || op == 0xFFFF) break;
        if(op >= 0x90 && op <= 0x9B && op != 0x92 && op != 0x93 && op != 0x94 && op != 0x95 && op != 0x96 && op != 0x97){ pict_bits(op, frame, dst); continue; }
        int skip = 0;
        /* rectangles (30..3F) and ovals (50..5F): frame, paint, erase, invert;
         * the upper half of each range reuses the last rectangle */
        if(((op & 0xF0) == 0x30 || (op & 0xF0) == 0x50) && op < 0x100 && (op & 7) < 5){
            if(!(op & 8)){ last = rrect(pp); pp += 8; }
            int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
            if((op & 7) == 4 || fw <= 0 || fh <= 0) continue;             /* pattern fills are not played */
            static const int verbs[4] = { V_FRAME, V_PAINT, V_ERASE, V_INVERT };
            int dw = dst.right - dst.left, dh = dst.bottom - dst.top;
            Shape sh = rect_shape(mkr(dst.top + (last.top - frame.top) * dh / fh, dst.left + (last.left - frame.left) * dw / fw,
                                      dst.top + (last.bottom - frame.top) * dh / fh, dst.left + (last.right - frame.left) * dw / fw));
            if((op & 0xF0) == 0x50) sh.kind = SH_OVAL;
            draw_shape(sh, verbs[op & 7], NULL);
            continue;
        }
        switch(op){
        case 0x00: case 0x1C: case 0x1E: break;
        case 0x01: skip = m68k_r16(pp); break;
        case 0x02: case 0x09: case 0x0A: skip = 8; break;
        case 0x03: case 0x05: case 0x08: case 0x0D: case 0x15: case 0x16: case 0xA0: skip = 2; break;
        case 0x04: skip = 1; break;
        case 0x06: case 0x07: case 0x0B: case 0x0C: case 0x0E: case 0x0F: case 0x21: skip = 4; break;
        case 0x10: case 0x20: skip = 8; break;
        case 0x11: skip = 1; break;
        case 0x1A: case 0x1B: case 0x1D: case 0x1F: skip = 6; break;
        case 0x22: skip = 6; break;
        case 0x23: skip = 2; break;
        case 0x28: pp += 4; skip = pu8(); break;
        case 0x29: case 0x2A: pp += 1; skip = pu8(); break;
        case 0x2B: pp += 2; skip = pu8(); break;
        case 0xA1: pp += 2; skip = pu16(); break;
        case 0x0C00: skip = 24; break;
        default:
            if((op >= 0x30 && op < 0x38) || (op >= 0x40 && op < 0x48) || (op >= 0x50 && op < 0x58)) skip = 8;
            else if((op >= 0x38 && op < 0x40) || (op >= 0x48 && op < 0x50) || (op >= 0x58 && op < 0x60)) skip = 0;
            else if(op >= 0x60 && op < 0x68) skip = 12;
            else if(op >= 0x68 && op < 0x70) skip = 4;
            else if(op >= 0x70 && op < 0x90) skip = m68k_r16(pp);
            else if((op >= 0x24 && op < 0x28) || (op >= 0x2C && op < 0x30) || (op >= 0x92 && op < 0x98)) skip = pu16();
            else if(op >= 0xA2 && op < 0xB0) skip = pu16();
            else if(op >= 0xB0 && op < 0xD0) skip = 0;
            else if(op >= 0xD0 && op < 0xFF) skip = pu32();
            else if(op >= 0x100 && op < 0x8000) skip = 2 * (op >> 8);
            else if(op >= 0x8000 && op < 0x8100) skip = 0;
            else if(op >= 0x8100) skip = pu32();
        }
        pp += skip;
    }
}

/* Ask the program's own colour search routine which value a colour stands for:
 * FUNCTION search(VAR rgb: RGBColor; VAR position: LONGINT): BOOLEAN */
static uint32_t ask_match(uint32_t proc, int index){
    __typeof__(M) saved = M;
    SP -= 12; uint32_t rgb = SP, pos = SP + 8;
    i2rgbp(index, rgb); m68k_w32(pos, 0);
    SP -= 2; m68k_w16(SP, 0);                         /* the result */
    SP -= 4; m68k_w32(SP, rgb);
    SP -= 4; m68k_w32(SP, pos);
    m68k_call(proc);
    uint32_t v = m68k_r32(pos);
    M = saved;
    return v;
}

/* CalcCMask: set the mask everywhere that paint could not reach from the edges of
 * the rectangle - the outline of what is drawn there. With a search routine,
 * paint flows through the colours it maps to 0; without one, through the seed
 * colour. */
static void calc_cmask(const Surf *src, const Surf *dst, Rect sr, Rect dr, uint32_t rgb, uint32_t proc){
    int w = sr.right - sr.left, h = sr.bottom - sr.top;
    if(w <= 0 || h <= 0 || w > 4096 || h > 4096) return;
    int seed = proc ? 0 : rgb2i(m68k_r16(rgb) >> 8, m68k_r16(rgb + 2) >> 8, m68k_r16(rgb + 4) >> 8);
    uint8_t blocks[256];                                 /* 1 = paint cannot flow through this colour */
    for(int i = 0; i < 256; i++) blocks[i] = proc ? ask_match(proc, i) != 0 : i != seed;
    uint8_t map[256]; ctab_map(src->ctab, src->depth, map);
    uint8_t *m = malloc((size_t)w * h);                  /* 1 = not the seed colour, 0 = is, 2 = reached */
    int *stack = malloc((size_t)w * h * sizeof *stack), n = 0;
    for(int y = 0; y < h; y++) for(int x = 0; x < w; x++){
        int sx = sr.left + x, sy = sr.top + y, v = seed;
        if(sx >= src->b.left && sx < src->b.right && sy >= src->b.top && sy < src->b.bottom){
            v = px_get(src, sx, sy);
            v = src->depth == 1 ? (v ? 255 : 0) : map[v & 255];
        }
        m[y * w + x] = blocks[v & 255];
    }
#define REACH(i) do{ if(!m[i]){ m[i] = 2; stack[n++] = (i); } }while(0)
    for(int x = 0; x < w; x++){ REACH(x); REACH((h - 1) * w + x); }
    for(int y = 0; y < h; y++){ REACH(y * w); REACH(y * w + w - 1); }
    while(n){
        int i = stack[--n], x = i % w, y = i / w;
        if(x) REACH(i - 1);
        if(x < w - 1) REACH(i + 1);
        if(y) REACH(i - w);
        if(y < h - 1) REACH(i + w);
    }
#undef REACH
    for(int y = 0; y < h && dr.top + y < dst->b.bottom; y++) for(int x = 0; x < w && dr.left + x < dst->b.right; x++){
        int on = m[y * w + x] != 2;
        blit_px(dst, dr.left + x, dr.top + y, dst->depth == 1 ? on : on * 255, on, 0, dst->depth == 1 ? 1 : 255, 0);
    }
    free(m); free(stack);
}

#include "cpict.inc"

/* ================= qd_* interface (used by dialog.c, textedit.c) ================= */
void qd_pen_to(int h, int v){ if(the_port()){ m68k_w16(the_port()+48, v); m68k_w16(the_port()+50, h); } }
void qd_get_pen(int *h, int *v){ *v = s16(the_port()+48); *h = s16(the_port()+50); }
void qd_line_to(int h, int v){ line_to(h, v); }
void qd_line(int dh, int dv){ line_to(s16(the_port()+50) + dh, s16(the_port()+48) + dv); }
void qd_pen_size(int w, int h){ m68k_w16(the_port()+52, h); m68k_w16(the_port()+54, w); }
void qd_pen_mode(int mode){ m68k_w16(the_port()+56, mode); }
void qd_text_mode(int mode){ m68k_w16(the_port()+72, mode); }
void qd_pen_pat_black(int black){ uint32_t p = the_port(); uint8_t b[8]; memset(b, black ? 0xFF : 0, 8);
    if(is_color(p)) m68k_w32(p+58, new_pixpat1(b)); else for(int i = 0; i < 8; i++) m68k_w8(p+58+i, b[i]); }
void qd_frame_rect(const Rect *r){ draw_shape(rect_shape(*r), V_FRAME, NULL); }
void qd_paint_rect(const Rect *r){ draw_shape(rect_shape(*r), V_PAINT, NULL); }
void qd_erase_rect(const Rect *r){ draw_shape(rect_shape(*r), V_ERASE, NULL); }
void qd_invert_rect(const Rect *r){ draw_shape(rect_shape(*r), V_INVERT, NULL); }
void qd_fill_rect(const Rect *r, int black){ Pat p = pat_solid(black); draw_shape(rect_shape(*r), V_FILL, &p); }
void qd_frame_oval(const Rect *r){ Shape s = rect_shape(*r); s.kind = SH_OVAL; draw_shape(s, V_FRAME, NULL); }
void qd_fill_oval(const Rect *r, int black){ Shape s = rect_shape(*r); s.kind = SH_OVAL; Pat p = pat_solid(black); draw_shape(s, V_FILL, &p); }
void qd_draw_char(int c){ draw_char(c); }
int qd_text_width(int len){ return len * char_width('n'); }
int qd_string_width(const uint8_t *p, int len){ int w = 0; while(len-- > 0) w += char_width(*p++); return w; }
/* Break at spaces and returns so the text stays inside the box. */
void qd_text_box(const Rect *box, const uint8_t *p, int len){
    int y = box->top + SYSFONT_ASCENT, width = box->right - box->left;
    for(int at = 0; at < len; y += SYSFONT_ROWS){
        int end = at, w = 0, space = -1;
        while(end < len && p[end] != '\r' && w + char_width(p[end]) <= width){ if(p[end] == ' ') space = end; w += char_width(p[end++]); }
        int next = end;
        if(end < len && p[end] == '\r') next = end + 1;
        else if(end < len){ if(p[end] == ' ') next = end + 1; else if(space > at){ end = space; next = space + 1; } }
        if(next == at) next = ++end;                       /* a box narrower than one letter */
        qd_pen_to(box->left, y);
        for(int i = at; i < end; i++) draw_char(p[i]);
        at = next;
    }
}
void qd_draw_text(const uint8_t *p, int len){ for(int i = 0; i < len; i++) draw_char(p[i]); }
void qd_set_clip(const Rect *r){ if(the_port()) rgn_set(m68k_r32(the_port()+28), *r); }
void qd_get_clip(Rect *r){ *r = the_port() ? rgn_box(m68k_r32(the_port()+28)) : mkr(0,0,QD_H,QD_W); }
static uint32_t saved_ports[16]; static int nsaved;
int qd_port_to_screen(void){ if(nsaved < 16) saved_ports[nsaved] = the_port(); set_port(g_wport); return nsaved++; }
void qd_port_restore(int was){ nsaved = was; if(was < 16) set_port(saved_ports[was]); }
int qd_screen_get(int x, int y){ return m68k_r8(g_screen + y*QD_W + x) != 0; }
void qd_screen_put(int x, int y, int black){ m68k_w8(g_screen + y*QD_W + x, black ? 255 : 0); }
void qd_copybits(const uint8_t *src, int rb, int sw, int sh, const Rect *srcR, const Rect *dstR, int mode){
    (void)src; (void)rb; (void)sw; (void)sh; (void)srcR; (void)dstR; (void)mode; }
void qd_set_port(int is_screen, uint32_t base, int rowbytes, int bl, int bt, int br, int bb){
    (void)is_screen; (void)base; (void)rowbytes; (void)bl; (void)bt; (void)br; (void)bb; }
void qd_init(void){}
void rect_set(Rect *r, int l, int t, int rt, int b){ *r = mkr(t, l, b, rt); }
void rect_offset(Rect *r, int dh, int dv){ r->left += dh; r->right += dh; r->top += dv; r->bottom += dv; }
void rect_inset(Rect *r, int dh, int dv){ r->left += dh; r->right -= dh; r->top += dv; r->bottom -= dv; }
int rect_sect(const Rect *a, const Rect *b, Rect *o){ *o = rsect(*a, *b); return !rempty(*o); }
int rect_union(const Rect *a, const Rect *b, Rect *o){
    *o = mkr(a->top < b->top ? a->top : b->top, a->left < b->left ? a->left : b->left,
             a->bottom > b->bottom ? a->bottom : b->bottom, a->right > b->right ? a->right : b->right);
    return !rempty(*o); }
int pt_in_rect(int h, int v, const Rect *r){ return h >= r->left && h < r->right && v >= r->top && v < r->bottom; }

/* ================= pixmaps, ports, devices ================= */
static uint32_t new_pixmap(uint32_t base, int rb, Rect b, int depth, uint32_t ctab){
    uint32_t h = mr_new_handle(50), p = deref(h);
    m68k_w32(p, base); m68k_w16(p+4, 0x8000 | rb); wrect(p+6, b);
    m68k_w32(p+22, 0x00480000); m68k_w32(p+26, 0x00480000);
    m68k_w16(p+30, depth > 8 ? 16 : 0); m68k_w16(p+32, depth);
    m68k_w16(p+34, depth > 8 ? 3 : 1); m68k_w16(p+36, depth > 8 ? (depth == 16 ? 5 : 8) : depth);
    m68k_w32(p+42, ctab);
    return h;
}
static void port_defaults(uint32_t p, Rect portr){
    wrect(p+16, portr);
    m68k_w32(p+24, new_rgn(portr));
    m68k_w32(p+28, new_rgn(mkr(-32767,-32767,32767,32767)));
    m68k_w32(p+48, 0); m68k_w16(p+52, 1); m68k_w16(p+54, 1); m68k_w16(p+56, 8);
    m68k_w16(p+66, 0); m68k_w16(p+68, 0); m68k_w8(p+70, 0); m68k_w16(p+72, 1); m68k_w16(p+74, 0);
}
static void open_cport(uint32_t p, uint32_t pmh, Rect portr){
    m68k_w16(p, 0); m68k_w32(p+2, pmh); m68k_w16(p+6, 0xC000);
    port_defaults(p, portr);
    uint8_t white[8] = {0}, black[8]; memset(black, 0xFF, 8);
    m68k_w32(p+32, new_pixpat1(white));
    m68k_w32(p+58, new_pixpat1(black));
    m68k_w32(p+62, new_pixpat1(black));
    i2rgbp(255, p+36); i2rgbp(0, p+42);
    m68k_w32(p+80, 255); m68k_w32(p+84, 0);
}
static void open_port(uint32_t p){            /* classic 1-bit-style GrafPort on the screen */
    m68k_w16(p, 0); m68k_w32(p+2, g_screen); m68k_w16(p+6, QD_W); wrect(p+8, mkr(0,0,QD_H,QD_W));
    port_defaults(p, mkr(0,0,QD_H,QD_W));
    for(int i = 0; i < 8; i++){ m68k_w8(p+32+i, 0); m68k_w8(p+40+i, 0xFF); m68k_w8(p+58+i, 0xFF); }
    m68k_w32(p+80, 33); m68k_w32(p+84, 30);
}

/* ================= GWorlds ================= */
static int new_gworld(uint32_t outp, int depth, Rect b, uint32_t ctab){
    if(!depth) depth = 8;
    int w = b.right - b.left, h = b.bottom - b.top; if(w <= 0 || h <= 0) return -50;
    int rb = ((w * depth + 31) / 32) * 4;
    uint32_t base = mr_alloc((uint32_t)rb * h); if(!base) return -108;
    uint32_t port = mr_alloc(170);
    open_cport(port, new_pixmap(base, rb, b, depth, ctab ? ctab : g_ctab), b);
    m68k_w32(outp, port);
    return 0;
}

/* ================= windows ================= */
#define MAXWIN 32
static struct { uint32_t w; int update, activate; } wins[MAXWIN];   /* [0] is frontmost */
static int nwins;
static int win_find(uint32_t w){ for(int i = 0; i < nwins; i++) if(wins[i].w == w) return i; return -1; }
static Rect win_global(uint32_t w){        /* content rectangle in screen coordinates */
    Surf s = surf_bits(w+2); Rect p = rrect(w+16);
    return mkr(p.top - s.b.top, p.left - s.b.left, p.bottom - s.b.top, p.right - s.b.left);
}
static void win_dirty(uint32_t w){
    int i = win_find(w); if(i < 0 || !m68k_r8(w+110)) return;
    wins[i].update = 1; rgn_set(m68k_r32(w+122), rrect(w+16));
}
static void win_to_front(uint32_t w){
    int i = win_find(w); if(i <= 0) return;
    __typeof__(wins[0]) t = wins[i]; memmove(&wins[1], &wins[0], i * sizeof wins[0]); wins[0] = t;
}
static void win_show(uint32_t w){
    if(m68k_r8(w+110)) return;
    m68k_w8(w+110, 0xFF);
    int i = win_find(w); if(i >= 0) wins[i].activate = 1;
    uint32_t keep = the_port(); set_port(w);
    Pat p = bk_pat(); draw_shape(rect_shape(rrect(w+16)), V_FILL, &p);
    set_port(keep);
    win_dirty(w);
}
static uint32_t make_window(uint32_t storage, Rect g, int visible, uint32_t refcon, int kind){
    uint32_t w = storage ? storage : mr_alloc(170);
    Rect pr = mkr(0, 0, g.bottom - g.top, g.right - g.left);
    uint32_t pm = new_pixmap(g_screen, QD_W, mkr(-g.top, -g.left, QD_H - g.top, QD_W - g.left), 8, g_ctab);
    open_cport(w, pm, pr);
    m68k_w16(w+108, kind); m68k_w8(w+110, 0); m68k_w8(w+111, 0xFF);
    m68k_w32(w+114, new_rgn(g)); m68k_w32(w+118, new_rgn(g)); m68k_w32(w+122, new_rgn(mkr(0,0,0,0)));
    m68k_w32(w+152, refcon);
    if(nwins < MAXWIN){ memmove(&wins[1], &wins[0], nwins * sizeof wins[0]); wins[0].w = w; wins[0].update = 0; wins[0].activate = 0; nwins++; }
    if(visible) win_show(w);
    return w;
}
static void close_window(uint32_t w){
    int i = win_find(w); if(i < 0) return;
    movie_colour_off();
    memmove(&wins[i], &wins[i+1], (nwins - i - 1) * sizeof wins[0]); nwins--;
    if(the_port() == w) set_port(nwins ? wins[0].w : g_wport);
    for(int k = 0; k < nwins; k++) win_dirty(wins[k].w);
}

/* The Studio's opening picture and Wacky TV's set sit on a white screen; carry
 * their own background out to the edges. (A change from the original.) */
static void splash_surround(Surf p, Rect to){
    int w = to.right - to.left, h = to.bottom - to.top;
    if(!(!strcmp(app_build, "studio") && w == 410 && h == 437) && !(!strcmp(app_build, "wackytv") && w == 522 && h == 383)) return;
    Surf s = screen_surf();
    if(p.base != g_screen) return;
    int l = to.left - p.b.left, t = to.top - p.b.top, r = to.right - p.b.left, b = to.bottom - p.b.top;
    int colour = px_get(&s, l + 3, b - 3);
    for(int y = 0; y < QD_H; y++) for(int x = 0; x < QD_W; x++)
        if(y < t || y >= b || x < l || x >= r) px_put(&s, x, y, colour);
}

/* ---- dialogs: the DITL model is dialog.c's, the rest is cdialog.inc ---- */
#define MAXDLG 8
static struct { uint32_t d; uint8_t *under; uint32_t proc[64]; uint8_t hidden[64]; uint16_t res[64]; int painted; } dlgs[MAXDLG]; static int ndlg;
static uint32_t front_dialog(void);

/* ================= events ================= */
static void write_event(uint32_t evp, int what, uint32_t msg, int h, int v){
    if(!evp) return;
    m68k_w16(evp, what); m68k_w32(evp+2, msg); m68k_w32(evp+6, plat_ticks());
    m68k_w16(evp+10, v); m68k_w16(evp+12, h);
    m68k_w16(evp+14, (plat_button() ? 0 : 0x80) | (what == 3 || what == 5 ? plat_key_modifiers() : plat_modifiers()));
}
static struct { int valid, what, msg, h, v; } peek;
/* Hand the window to another of the programs; does not return. */
static void switch_to(const char *build){
    if(!strcmp(app_build, "studio")){ setenv("KPSTUDIO", "1", 1); unsetenv("KPRETURN"); }
    else setenv("KPRETURN", "1", 1);                     /* the only other place to go is back */
    const char *next = getenv("KPSCRIPT2");          /* tests: the next program's script */
    if(next) setenv("KPSCRIPT", next, 1); else unsetenv("KPSCRIPT");
    for(int k = 2; k < 12; k++){                     /* ... and the ones after it */
        char at[16], after[16]; snprintf(at, sizeof at, "KPSCRIPT%d", k); snprintf(after, sizeof after, "KPSCRIPT%d", k + 1);
        const char *v = getenv(after); if(v) setenv(at, v, 1); else unsetenv(at);
    }
    fprintf(stderr, "[launch] -> build/%s\n", build);
    snprintf(kp_host->next, sizeof kp_host->next, "%s", build);
    csound_shutdown();
    plat_handoff();
    fflush(NULL);
    free(M.mem);
    longjmp(kp_host->back, 1);
}
/* _Launch: the Studio's programs start one another. Each is its own library, so
 * the host (host.c) swaps this one for the other. A0 is a LaunchParamBlockRec. */
static void launch(void){
    static const struct { const char *mac, *build; } known[] = {
        { "Kid Pix", "kidpix" }, { "WackyTV", "wackytv" }, { "SlideShow", "slideshow" }, { "Moopies", "moopies" },
        { "Stampimator", "stampimator" }, { "Digital Puppets", "puppets" }, { "Kid Pix Studio", "studio" }, { "Run Picker", "studio" } };
    uint32_t spec = m68k_r32(M.a[0] + 16);
    char name[64] = "";
    if(spec){ int n = m68k_r8(spec + 6); if(n > 63) n = 63; for(int i = 0; i < n; i++) name[i] = (char)m68k_r8(spec + 7 + i); name[n] = 0; }
    fprintf(stderr, "[launch] \"%s\"\n", name);
    if(!name[0]){ plat_shutdown(); exit(0); }             /* nowhere to go back to: this is a quit */
    for(int i = 0; i < (int)(sizeof known / sizeof *known); i++){
        size_t len = strlen(known[i].mac);               /* exact, give or take a trailing (TM) */
        if(strncmp(name, known[i].mac, len)) continue;
        if(name[len] && !((unsigned char)name[len] == 0xAA && !name[len + 1])) continue;
        char path[64]; snprintf(path, sizeof path, "build/%s" KP_LIB, known[i].build);
        if(access(path, R_OK)) break;
        switch_to(known[i].build);
    }
    fprintf(stderr, "[launch] not ported yet\n");
    M.d[0] = (uint32_t)-43;
}

static void native_sync(void);        /* cmenu.inc */
static int next_event(int mask_, uint32_t evp, int remove){
    native_sync();
    plat_present();
    for(int i = 0; i < nwins; i++) if(wins[i].activate && (mask_ & (1 << 8))){
        write_event(evp, 8, wins[i].w, 0, 0); if(evp) m68k_w16(evp+14, 0x81);
        if(remove) wins[i].activate = 0; return 1; }
    if(!peek.valid) peek.valid = plat_next_event(&peek.what, &peek.msg, &peek.h, &peek.v);
    while(peek.valid && peek.what == 4 && !(m68k_r16(0x144) & 0x10))        /* keyUp is only posted when the program has set SysEvtMask ($144) to ask */
        peek.valid = plat_next_event(&peek.what, &peek.msg, &peek.h, &peek.v);
    if(peek.valid && (mask_ & (1 << peek.what))){
        write_event(evp, peek.what, peek.msg, peek.h, peek.v);
        if(remove) peek.valid = 0; return 1; }
    for(int i = nwins - 1; i >= 0; i--) if(wins[i].update && (mask_ & (1 << 6))){
        write_event(evp, 6, wins[i].w, 0, 0); return 1; }
    int h, v; plat_get_mouse(&h, &v);
    write_event(evp, 0, 0, h, v);
    { struct timespec ts = { 0, 2000000 }; nanosleep(&ts, NULL); }   /* idle: do not spin a core */
    return 0;
}

/* ================= flood fill ================= */
static void flood(const Surf *src, Rect sr, int sx, int sy, const Surf *dst, Rect dr, int oneBit){
    int w = sr.right - sr.left, h = sr.bottom - sr.top;
    sx -= sr.left; sy -= sr.top;
    if(w <= 0 || h <= 0 || w > 4096 || h > 4096) return;
    uint8_t *seen = calloc((size_t)w, h); int *st = malloc(sizeof(int) * ((size_t)w * h + 1)); int n = 0;
    if(sx >= 0 && sy >= 0 && sx < w && sy < h){
        int target = px_get(src, sr.left + sx, sr.top + sy);
        if(!(oneBit && target)){ seen[sy*w+sx] = 1; st[n++] = sy*w+sx; }
        while(n){
            int p = st[--n], x = p % w, y = p / w;
            int nb[4][2] = {{x-1,y},{x+1,y},{x,y-1},{x,y+1}};
            for(int k = 0; k < 4; k++){
                int a = nb[k][0], b = nb[k][1];
                if(a < 0 || b < 0 || a >= w || b >= h || seen[b*w+a]) continue;
                if(px_get(src, sr.left + a, sr.top + b) != target) continue;
                seen[b*w+a] = 1; st[n++] = b*w+a;
            }
        }
    }
    for(int y = 0; y < h; y++) for(int x = 0; x < w; x++){
        int dx = dr.left + x, dy = dr.top + y;
        if(dx >= dst->b.left && dx < dst->b.right && dy >= dst->b.top && dy < dst->b.bottom) px_put(dst, dx, dy, seen[y*w+x]);
    }
    free(seen); free(st);
}

/* ================= resources with embedded pointers ================= */
static uint32_t copy_res(uint32_t h){
    if(!h) return 0;
    uint32_t n = mr_handle_size(h), c = mr_new_handle(n);
    memcpy(M.mem + deref(c), M.mem + deref(h), n);
    return c;
}
static uint32_t sub_handle(uint32_t from, uint32_t n){
    uint32_t h = mr_new_handle(n); memcpy(M.mem + deref(h), M.mem + from, n); return h;
}
static uint32_t get_pixpat(int id){
    uint32_t rh = mr_res_get(0x70706174u, id); if(!rh) return 0;
    uint32_t h = copy_res(rh), p = deref(h), len = mr_handle_size(rh);
    if(s16(p) == 1){
        uint32_t pmo = m68k_r32(p+2), dato = m68k_r32(p+6);
        uint32_t pmh = sub_handle(p + pmo, 50), pm = deref(pmh);
        uint32_t cto = m68k_r32(pm+42), n = 8 + 8u * (m68k_r16(p+cto+6) + 1);
        m68k_w32(pm+42, sub_handle(p + cto, n));
        m68k_w32(p+2, pmh);
        m68k_w32(p+6, sub_handle(p + dato, (cto > dato ? cto : len) - dato));
    }
    return h;
}
static void plot_cicn(Rect r, uint32_t h){
    uint32_t p = deref(h); if(!p) return;
    Rect b = rrect(p+6); int hgt = b.bottom - b.top;
    int rb = m68k_r16(p+4) & 0x3FFF, mrb = m68k_r16(p+54), brb = m68k_r16(p+68);
    uint32_t maskd = p + 82, bmd = maskd + mrb * hgt, ct = bmd + brb * hgt;
    uint32_t cth = sub_handle(ct, 8 + 8u * (m68k_r16(ct+6) + 1));
    uint32_t pix = ct + 8 + 8u * (m68k_r16(ct+6) + 1);
    Surf src = { pix, cth, rb, s16(p+32), b };
    Surf msk = { maskd, 0, mrb, 1, b };
    Surf dst = port_surf();
    copy_bits(src, dst, b, r, 0, port_clip(), &msk, b);
}
static void plot_icon(Rect r, uint32_t h){
    if(!h) return;
    Surf src = { deref(h), 0, 4, 1, { 0, 0, 32, 32 } }, dst = port_surf();
    copy_bits(src, dst, src.b, r, 0, port_clip(), NULL, src.b);
}
static int g_curlevel;
static const uint16_t arrow_cursor[34] = {
    0x0000,0x4000,0x6000,0x7000,0x7800,0x7C00,0x7E00,0x7F00,0x7F80,0x7C00,0x6C00,0x4600,0x0600,0x0300,0x0300,0x0000,
    0xC000,0xE000,0xF000,0xF800,0xFC00,0xFE00,0xFF00,0xFF80,0xFFC0,0xFFE0,0xFE00,0xEF00,0xCF00,0x8780,0x0780,0x0380,
    1, 1 };                                                  /* image, mask, hot spot */
static void show_arrow(void){
    uint8_t d[32], m[32];
    for(int i = 0; i < 32; i++){ int s = i & 1 ? 0 : 8; d[i] = arrow_cursor[i / 2] >> s; m[i] = arrow_cursor[16 + i / 2] >> s; }
    plat_cursor(d, m, 1, 1);
}
static void set_cursor_mem(uint32_t data){        /* 32 data, 32 mask, hotspot */
    uint8_t d[32], m[32]; for(int i = 0; i < 32; i++){ d[i] = m68k_r8(data+i); m[i] = m68k_r8(data+32+i); }
    int v = s16(data+64), h = s16(data+66);
    plat_cursor(d, m, h & 15, v & 15);
}

/* ================= init ================= */
static void init_screen(void){
    build_clut();
    g_screen = mr_alloc((uint32_t)QD_W * QD_H);
    g_ctab = mr_new_handle(8 + 256*8);
    uint32_t t = deref(g_ctab);
    m68k_w32(t, 8); m68k_w16(t+4, 0x8000); m68k_w16(t+6, 255);
    for(int i = 0; i < 256; i++){ m68k_w16(t+8+8*i, i); i2rgbp(i, t+10+8*i); }
    g_pmh = new_pixmap(g_screen, QD_W, mkr(0,0,QD_H,QD_W), 8, g_ctab);
    g_gdh = mr_new_handle(62); uint32_t gd = deref(g_gdh);
    m68k_w16(gd+4, 0);                                  /* clutType */
    m68k_w16(gd+20, 0xB801);                            /* main, screen, active, colour */
    m68k_w32(gd+22, g_pmh); wrect(gd+34, mkr(0,0,QD_H,QD_W)); m68k_w32(gd+42, 0x83);
    g_curgd = g_gdh;
    g_wport = mr_alloc(170);
    open_cport(g_wport, g_pmh, mkr(0,0,QD_H,QD_W));
    g_port = g_wport;
    m68k_w32(0x824, g_screen); m68k_w16(0x106, QD_W);   /* ScrnBase, screenRow */
    m68k_w32(0x8A4, g_gdh); m68k_w32(0x8A8, g_gdh); m68k_w32(0xCC8, g_gdh);
    m68k_w32(0x9EE, new_rgn(mkr(20,0,QD_H,QD_W)));      /* GrayRgn */
    m68k_w16(0xBAA, 20);
    m68k_w8(0x12F, 2); m68k_w8(0xCB2, 1);               /* CPUFlag 68020, 32-bit mode */
}
void cqd_frame(uint32_t *out){
    const uint8_t *s = M.mem + g_screen;
    for(int i = 0; i < QD_W * QD_H; i++){ const uint8_t *c = clut[s[i]]; out[i] = 0xFF000000u | c[0] << 16 | c[1] << 8 | c[2]; }
    if(movie_shown) for(int i = 0; i < QD_W * QD_H; i++) if(movie_idx[i] == s[i]) out[i] = movie_rgb[i];
}

static int gestalt(uint32_t sel, uint32_t *out){
    switch(sel){
    case 0x73797376: *out = 0x0755; return 0;   /* sysv */
    case 0x7174696D: *out = 0x01608000; return 0; /* qtim */
    case 0x71642020: *out = 0x0230; return 0;   /* qd   : 32-bit Color QuickDraw */
    case 0x71647277: *out = 1; return 0;        /* qdrw */
    case 0x70726F63: *out = 3; return 0;        /* proc : 68020 */
    case 0x63707574: *out = 2; return 0;        /* cput */
    case 0x6D616368: *out = 6; return 0;        /* mach : Mac II */
    case 0x66707520: *out = 0; return 0;        /* fpu  */
    case 0x61646472: *out = 3; return 0;        /* addr */
    case 0x736E6420: *out = 8; return 0;        /* snd : sound input present */
    case 0x65766E74: *out = 0; return 0;        /* evnt */
    case 0x666F6C64: *out = 1; return 0;        /* fold */
    case 0x66732020: *out = 0; return 0;        /* fs   */
    case 0x74657874: case 0x74652020: *out = 0; return 0;
    }
    *out = 0; return -5551;
}

#include "csane.inc"
#include "cdialog.inc"
#include "clist.inc"
#include "cmenu.inc"
#include "cmovie.inc"
#include "csfile.inc"
#include "crecord.inc"
#include "cprint.inc"
#include "cscrap.inc"
#include "cos.inc"

/* ================= trap dispatch ================= */
#define PAT_ARG(v) Pat v = pat_bits(pop32())
static void shape_trap(int kind, int verb){
    Shape s; memset(&s, 0, sizeof s); s.kind = kind;
    Pat fill = pat_solid(1);
    if(verb == V_FILL) fill = pat_bits(pop32());
    if(kind == SH_RRECT){ s.oh = pops(); s.ow = pops(); }
    if(kind == SH_ARC){ s.da = pops(); s.a0 = pops(); }
    s.r = rrect(pop32());
    draw_shape(s, verb, &fill);
}
static void cfill_trap(int kind){
    Shape s; memset(&s, 0, sizeof s); s.kind = kind;
    Pat fill = pat_pix(pop32());
    if(kind == SH_RRECT){ s.oh = pops(); s.ow = pops(); }
    s.r = rrect(pop32());
    draw_shape(s, V_FILL, &fill);
}
static void stub(const char *what, int nargs, int rsize, uint32_t result){
    static const char *seen[200]; static int n; int i;
    for(i = 0; i < n; i++) if(seen[i] == what) break;
    if(i == n && n < 200){ seen[n++] = what; fprintf(stderr, "[stub] %s\n", what); }
    SP += nargs;
    if(rsize == 2) ret16(result); else if(rsize == 4) ret32(result);
}

static int trap_one(uint16_t raw, uint16_t w);
/* Vertical-blanking tasks: records the program installed (qType 1, vblAddr at +6,
 * vblCount at +10). The Mac ran them from the 60 Hz interrupt; here they run from the clock
 * hook, once per tick that has passed. */
static uint32_t vbl_task[8]; static uint32_t vbl_last;
static void vbl_install(uint32_t rec){
    for(int i = 0; i < 8; i++) if(vbl_task[i] == rec) return;
    for(int i = 0; i < 8; i++) if(!vbl_task[i]){ vbl_task[i] = rec; if(!vbl_last) vbl_last = plat_ticks(); return; }
}
static void vbl_remove(uint32_t rec){ for(int i = 0; i < 8; i++) if(vbl_task[i] == rec) vbl_task[i] = 0; }
static void vbl_run(uint32_t now){
    static int inside;
    if(inside || now == vbl_last) return;
    uint32_t n = now - vbl_last; vbl_last = now;
    if(n > 4) n = 4;
    inside = 1;
    for(int i = 0; i < 8; i++) for(uint32_t k = 0; k < n && vbl_task[i]; k++){
        uint32_t rec = vbl_task[i], fn = m68k_r32(rec + 6); int16_t cnt = (int16_t)m68k_r16(rec + 10);
        if(!fn) break;
        if(cnt > 1){ m68k_w16(rec + 10, (uint16_t)(cnt - 1)); continue; }
        __typeof__(M) saved = M;
        M.a[0] = rec;
        m68k_call(fn);
        M = saved;
    }
    inside = 0;
}
static int trap(uint16_t raw, uint16_t w){
    if(scrap_trap(w)) return 1;
    if(dialog_trap(w)) return 1;
    if(w == 0xA880){ int v = pop16(), h = pop16(); uint32_t pt = pop32(); m68k_w16(pt, v); m68k_w16(pt + 2, h); return 1; }   /* SetPt */
    if(w == 0xA881){ uint32_t a = pop32(), b = pop32(); retbool(a == b); return 1; }                       /* EqualPt: points go by value */
    if(w == 0xA8D0){                                                             /* UnpackBits(VAR src, VAR dst; dstBytes) */
        int want = pops(); uint32_t dstv = pop32(), srcv = pop32();
        uint32_t src = m68k_r32(srcv), dst = m68k_r32(dstv);
        int out = 0;
        while(out < want){
            int n = (int8_t)m68k_r8(src++);
            if(n >= 0){ for(int i = 0; i <= n && out < want; i++, out++) m68k_w8(dst++, m68k_r8(src + i)); src += n + 1; }
            else if(n != -128){ uint8_t b = m68k_r8(src++); for(int i = 0; i < 1 - n && out < want; i++, out++) m68k_w8(dst++, b); }
        }
        m68k_w32(srcv, src); m68k_w32(dstv, dst);
        return 1; }
    if(w == 0xAA03){ ret32(new_pixmap(0, 0, mkr(0, 0, 0, 0), 1, g_ctab)); return 1; }   /* NewPixMap */
    if(w == 0xAA04){ (void)pop32(); return 1; }                                          /* DisposPixMap */
    if((w >= 0xA880 && w <= 0xA8FF) || (w >= 0xAA0E && w <= 0xAA17)){      /* QuickDraw drawing */
        if(w != 0xA8EC && the_port() && !rgn_is_rect(m68k_r32(the_port() + 28))){
            clip_begin(0);
            int r = trap_one(raw, w);
            clip_done();
            return r;
        }
    }
    return trap_one(raw, w);
}
static int trap_one(uint16_t raw, uint16_t w){
    if(region_trap(w)){ return 1; }
    if(menu_trap(w)) return 1;
    if(w == 0xA9F2){ launch(); return 1; }
    /* ExitToShell (Wacky TV's goodbye hand): from the Studio that means back to it */
    if(w == 0xA9F4 && getenv("KPSTUDIO") && strcmp(app_build, "studio")){ fprintf(stderr, "[launch] exit -> studio\n"); switch_to("studio"); }
    if(w == 0xA9EA){ standard_file(); return 1; }
    if(getenv("KPFILES") && (w == 0xA00C || w == 0xA000 || w == 0xA00A || w == 0xA997 || w == 0xA81A || w == 0xA060)){
        uint32_t n = (w == 0xA997) ? m68k_r32(SP) : m68k_r32(M.a[0] + 18);
        if(n) fprintf(stderr, "[file %04x] \"%.*s\"\n", w, m68k_r8(n), M.mem + n + 1);
    }
    switch(w){
    /* ---- QuickDraw globals and ports ---- */
    case 0xA86E: { uint32_t gp = pop32(); g_gp = gp;
        m68k_w32(gp, g_wport);
        m68k_w32(gp-122, g_screen); m68k_w16(gp-118, QD_W); wrect(gp-116, mkr(0,0,QD_H,QD_W));
        static const uint8_t pats[5][8] = { {0}, {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
            {0xAA,0x55,0xAA,0x55,0xAA,0x55,0xAA,0x55}, {0x88,0x22,0x88,0x22,0x88,0x22,0x88,0x22},
            {0x77,0xDD,0x77,0xDD,0x77,0xDD,0x77,0xDD} };
        for(int i = 0; i < 5; i++) for(int k = 0; k < 8; k++) m68k_w8(gp - 8*(i+1) + k, pats[i][k]);
        for(int i = 0; i < 34; i++) m68k_w16(gp - 108 + 2 * i, arrow_cursor[i]);
        m68k_w32(gp-126, 1); return 1; }
    case 0xA86F: open_port(m68k_r32(SP)); set_port(pop32()); return 1;
    case 0xA86D: open_port(pop32()); return 1;                                    /* InitPort */
    case 0xAA00: { uint32_t p = pop32(); open_cport(p, new_pixmap(g_screen, QD_W, mkr(0,0,QD_H,QD_W), 8, g_ctab), mkr(0,0,QD_H,QD_W)); set_port(p); } return 1;
    case 0xA87D: (void)pop32(); return 1;                                          /* ClosePort */
    case 0xA873: set_port(pop32()); return 1;                                      /* SetPort */
    case 0xA874: m68k_w32(pop32(), the_port()); return 1;                          /* GetPort */
    case 0xA910: m68k_w32(pop32(), g_wport); return 1;                             /* GetWMgrPort */
    case 0xAA48: m68k_w32(pop32(), g_wport); return 1;                             /* GetCWMgrPort */
    case 0xA875: { uint32_t bm = pop32(), p = the_port();                          /* SetPortBits */
        if(!is_color(p)) for(int i = 0; i < 14; i++) m68k_w8(p+2+i, m68k_r8(bm+i)); } return 1;
    case 0xAA06: { uint32_t pm = pop32(); if(is_color(the_port())) m68k_w32(the_port()+2, pm); } return 1;
    case 0xA876: { int h = pops(), w_ = pops(); uint32_t p = the_port(); Rect r = rrect(p+16);   /* PortSize */
        wrect(p+16, mkr(r.top, r.left, r.top + h, r.left + w_)); rgn_set(m68k_r32(p+24), rrect(p+16)); } return 1;
    case 0xA877: (void)pop16(); (void)pop16(); return 1;                           /* MovePortTo */
    case 0xA878: { int v = pops(), h = pops(); uint32_t p = the_port();            /* SetOrigin */
        Rect r = rrect(p+16); int dh = h - r.left, dv = v - r.top;
        rect_offset(&r, dh, dv); wrect(p+16, r);
        Rect vis = rgn_box(m68k_r32(p+24)); rect_offset(&vis, dh, dv); rgn_set(m68k_r32(p+24), vis);
        if(is_color(p)){ uint32_t pm = deref(m68k_r32(p+2)); Rect b = rrect(pm+6); rect_offset(&b, dh, dv); wrect(pm+6, b); }
        else { Rect b = rrect(p+8); rect_offset(&b, dh, dv); wrect(p+8, b); } } return 1;
    case 0xA87B: { Rect r = rrect(pop32()); qd_set_clip(&r); } return 1;           /* ClipRect */
    case 0xA870: case 0xA871: { uint32_t pt = pop32(); Surf s = port_surf();       /* LocalToGlobal / GlobalToLocal */
        int d = w == 0xA870 ? -1 : 1;
        m68k_w16(pt, s16(pt) + d * s.b.top); m68k_w16(pt+2, s16(pt+2) + d * s.b.left); } return 1;
    /* ---- pen ---- */
    case 0xA893: { int v = pops(), h = pops(); qd_pen_to(h, v);
        if(polyopen){ npoly = 0; } } return 1;                                     /* MoveTo */
    case 0xA894: { int dv = pops(), dh = pops(); qd_pen_to(s16(the_port()+50)+dh, s16(the_port()+48)+dv); } return 1;
    case 0xA891: { int v = pops(), h = pops(); line_to(h, v); } return 1;          /* LineTo */
    case 0xA892: { int dv = pops(), dh = pops(); qd_line(dh, dv); } return 1;
    case 0xA89B: { int h = pops(), v = pops(); m68k_w16(the_port()+52, h); m68k_w16(the_port()+54, v); } return 1; /* PenSize(w,h) */
    case 0xA89C: qd_pen_mode(pops()); return 1;
    case 0xA89D: port_set_pat(58, 58, pop32()); return 1;                          /* PenPat */
    case 0xA87C: port_set_pat(32, 32, pop32()); return 1;                          /* BackPat */
    case 0xA89E: { qd_pen_size(1, 1); qd_pen_mode(8); qd_pen_pat_black(1); } return 1;   /* PenNormal */
    case 0xA896: m68k_w16(the_port()+66, s16(the_port()+66) - 1); return 1;        /* HidePen */
    case 0xA897: m68k_w16(the_port()+66, s16(the_port()+66) + 1); return 1;
    case 0xA89A: { uint32_t pt = pop32(); m68k_w32(pt, m68k_r32(the_port()+48)); } return 1;
    case 0xA898: { uint32_t st = pop32(), p = the_port(); m68k_w32(st, m68k_r32(p+48)); m68k_w32(st+4, m68k_r32(p+52));
        m68k_w16(st+8, m68k_r16(p+56)); Pat pat = pen_pat(); for(int i = 0; i < 8; i++) m68k_w8(st+10+i, pat.bits[i]); } return 1;
    case 0xA899: { uint32_t st = pop32(), p = the_port(); m68k_w32(p+48, m68k_r32(st)); m68k_w32(p+52, m68k_r32(st+4));
        m68k_w16(p+56, m68k_r16(st+8)); port_set_pat(58, 58, st+10); } return 1;
    case 0xAA0A: { uint32_t ph = pop32(), p = the_port(); if(is_color(p)) m68k_w32(p+58, ph); } return 1;   /* PenPixPat */
    case 0xAA0B: { uint32_t ph = pop32(), p = the_port(); if(is_color(p)) m68k_w32(p+32, ph); } return 1;   /* BackPixPat */
    case 0xAA0C: { int id = pops(); ret32(get_pixpat(id)); } return 1;
    case 0xAA08: (void)pop32(); return 1;
    case 0xAA0E: cfill_trap(SH_RECT); return 1;
    case 0xAA0F: cfill_trap(SH_OVAL); return 1;
    case 0xAA10: cfill_trap(SH_RRECT); return 1;
    /* ---- colour ---- */
    case 0xAA14: case 0xAA15: { uint32_t c = pop32(), p = the_port(); int bk = w == 0xAA15; int i = rgbp2i(c);
        if(is_color(p)){ for(int k = 0; k < 6; k++) m68k_w8(p + (bk ? 42 : 36) + k, m68k_r8(c+k)); m68k_w32(p + (bk ? 84 : 80), i); }
        else m68k_w32(p + (bk ? 84 : 80), i == 0 ? 30 : i == 255 ? 33 : 33); } return 1;
    case 0xA862: case 0xA863: { uint32_t v = pop32(), p = the_port(); int bk = w == 0xA863;
        if(is_color(p)){ int i = old_color(v, bk ? 0 : 255); m68k_w32(p + (bk ? 84 : 80), i); i2rgbp(i, p + (bk ? 42 : 36)); }
        else m68k_w32(p + (bk ? 84 : 80), v); } return 1;
    case 0xAA19: i2rgbp(fg_index(), pop32()); return 1;
    case 0xAA1A: i2rgbp(bk_index(), pop32()); return 1;
    case 0xAA17: case 0xAA16: { uint32_t c = pop32(); int v = pops(), h = pops(); Surf s = port_surf(); Rect cl = port_clip();
        int in = h >= s.b.left && h < s.b.right && v >= s.b.top && v < s.b.bottom;
        if(w == 0xAA17){ uint8_t map[256]; ctab_map(s.ctab, s.depth, map); i2rgbp(in ? map[px_get(&s, h, v) & 255] : 0, c); }
        else if(h >= cl.left && h < cl.right && v >= cl.top && v < cl.bottom) px_put(&s, h, v, rgbp2i(c)); } return 1;
    case 0xA865: { int v = pops(), h = pops(); Surf s = port_surf();
        int in = h >= s.b.left && h < s.b.right && v >= s.b.top && v < s.b.bottom;
        retbool(in && px_get(&s, h, v) != 0); } return 1;
    case 0xAA33: { uint32_t c = pop32(); ret32(rgbp2i(c)); } return 1;             /* Color2Index */
    case 0xAA34: { uint32_t c = pop32(); uint32_t i = pop32(); i2rgbp(i & 255, c); } return 1;
    case 0xAA35: { uint32_t c = pop32(); for(int k = 0; k < 3; k++) m68k_w16(c+2*k, ~m68k_r16(c+2*k)); } return 1;
    case 0xAA21: { uint32_t c = pop32(); for(int k = 0; k < 3; k++) g_opc[k] = m68k_r8(c+2*k); } return 1;
    case 0xAA22: (void)pop32(); return 1;                                          /* HiliteColor */
    case 0xAA18: { int id = pops(); uint32_t h = copy_res(mr_res_get(0x636C7574u, id));
        if(!h && (id == 8 || id == 72)) h = copy_res(g_ctab); ret32(h); } return 1; /* GetCTable */
    case 0xAA24: (void)pop32(); return 1;
    case 0xAA39: SP += 10; return 1;                                               /* MakeITable */
    case 0xAA49: case 0xAA4A: SP += w == 0xAA49 ? 4 : 4; return 1;
    /* ---- shapes ---- */
    case 0xA8A1: shape_trap(SH_RECT, V_FRAME); return 1;
    case 0xA8A2: shape_trap(SH_RECT, V_PAINT); return 1;
    case 0xA8A3: shape_trap(SH_RECT, V_ERASE); return 1;
    case 0xA8A4: shape_trap(SH_RECT, V_INVERT); return 1;
    case 0xA8A5: shape_trap(SH_RECT, V_FILL); return 1;
    case 0xA8B7: shape_trap(SH_OVAL, V_FRAME); return 1;
    case 0xA8B8: shape_trap(SH_OVAL, V_PAINT); return 1;
    case 0xA8B9: shape_trap(SH_OVAL, V_ERASE); return 1;
    case 0xA8BA: shape_trap(SH_OVAL, V_INVERT); return 1;
    case 0xA8BB: shape_trap(SH_OVAL, V_FILL); return 1;
    case 0xA8B0: shape_trap(SH_RRECT, V_FRAME); return 1;
    case 0xA8B1: shape_trap(SH_RRECT, V_PAINT); return 1;
    case 0xA8B2: shape_trap(SH_RRECT, V_ERASE); return 1;
    case 0xA8B3: shape_trap(SH_RRECT, V_INVERT); return 1;
    case 0xA8B4: shape_trap(SH_RRECT, V_FILL); return 1;
    case 0xA8BE: shape_trap(SH_ARC, V_FRAME); return 1;
    case 0xA8BF: shape_trap(SH_ARC, V_PAINT); return 1;
    case 0xA8C0: shape_trap(SH_ARC, V_ERASE); return 1;
    case 0xA8C1: shape_trap(SH_ARC, V_INVERT); return 1;
    case 0xA8C2: shape_trap(SH_ARC, V_FILL); return 1;
    /* ---- polygons ---- */
    case 0xA8CB: polyopen = 1; npoly = 0; polyh = mr_new_handle(10); ret32(polyh); return 1;
    case 0xA8CC: if(polyopen){ polyopen = 0;
        uint32_t size = 10 + 4u * npoly, p = mr_alloc(size);
        int t = 32767, l = 32767, b = -32767, r = -32767;
        for(int i = 0; i < npoly; i++){ m68k_w16(p+10+4*i, polypt[i].y); m68k_w16(p+12+4*i, polypt[i].x);
            if(polypt[i].y < t) t = polypt[i].y; if(polypt[i].y > b) b = polypt[i].y;
            if(polypt[i].x < l) l = polypt[i].x; if(polypt[i].x > r) r = polypt[i].x; }
        m68k_w16(p, size); wrect(p+2, npoly ? mkr(t,l,b,r) : mkr(0,0,0,0)); m68k_w32(polyh, p); } return 1;
    case 0xA8CD: (void)pop32(); return 1;
    case 0xA8CE: { int dv = pops(), dh = pops(); uint32_t p = deref(pop32()); if(p){ Rect r = rrect(p+2); rect_offset(&r, dh, dv); wrect(p+2, r);
        for(int i = 0; i < (m68k_r16(p)-10)/4; i++){ m68k_w16(p+10+4*i, s16(p+10+4*i)+dv); m68k_w16(p+12+4*i, s16(p+12+4*i)+dh); } } } return 1;
    case 0xA8C6: draw_poly(pop32(), V_FRAME, NULL); return 1;
    case 0xA8C7: draw_poly(pop32(), V_PAINT, NULL); return 1;
    case 0xA8C8: draw_poly(pop32(), V_ERASE, NULL); return 1;
    case 0xA8C9: draw_poly(pop32(), V_INVERT, NULL); return 1;
    case 0xA8CA: { PAT_ARG(f); draw_poly(pop32(), V_FILL, &f); } return 1;
    case 0xA8FB: case 0xA8FC: SP += 12; return 1;                                  /* MapRgn / MapPoly */
    /* ---- regions drawn ---- */
    case 0xA8D7: { uint32_t bm = pop32(), rg = pop32(); rgn_set(rg, surf_bits(bm).b); ret16(0); } return 1;
    /* ---- bit images ---- */
    case 0xA8EC: { uint32_t mrgn = pop32(); int mode = pops(); uint32_t dr = pop32(), sr = pop32(), db = pop32(), sb = pop32();
        Surf s = surf_bits(sb), d = surf_bits(db); Rect c = dest_clip(&d);
        if(mrgn) c = rsect(c, rgn_box(mrgn));
        if(rec.h) record_bits(s, rrect(sr), rrect(dr), mode);
        else { clip_begin(mrgn); copy_bits(s, d, rrect(sr), rrect(dr), mode, c, NULL, s.b); clip_done(); splash_surround(d, rrect(dr)); } } return 1;
    case 0xA817: { uint32_t dr = pop32(), mr = pop32(), sr = pop32(), db = pop32(), mb = pop32(), sb = pop32();   /* CopyMask */
        Surf s = surf_bits(sb), m = surf_bits(mb), d = surf_bits(db);
        copy_bits(s, d, rrect(sr), rrect(dr), 0, dest_clip(&d), &m, rrect(mr)); } return 1;
    case 0xA8EF: { uint32_t upd = pop32(); int dv = pops(), dh = pops(); Rect r = rrect(pop32());   /* ScrollRect */
        Surf s = port_surf(); Rect c = rsect(r, port_clip()); Rect from = c, to = c; rect_offset(&to, dh, dv);
        copy_bits(s, s, from, to, 0, c, NULL, s.b);
        Pat p = bk_pat();
        Rect e1 = c, e2 = c;
        if(dh > 0) e1.right = c.left + dh; else e1.left = c.right + dh;
        if(dv > 0) e2.bottom = c.top + dv; else e2.top = c.bottom + dv;
        if(dh) draw_shape(rect_shape(rsect(e1, c)), V_FILL, &p);
        if(dv) draw_shape(rect_shape(rsect(e2, c)), V_FILL, &p);
        if(upd) rgn_set(upd, c); } return 1;
    case 0xA838: case 0xA839: {                                                    /* CalcMask / SeedFill */
        int sv = 0, sh = 0; if(w == 0xA839){ sv = pops(); sh = pops(); }
        int words = pops(), height = pops(), drb = pops(), srb = pops(); uint32_t dp = pop32(), sp = pop32();
        Rect b = mkr(0, 0, height, words * 16);
        Surf s = { sp, 0, srb, 1, b }, d = { dp, 0, drb, 1, b };
        if(w == 0xA839) flood(&s, b, sh, sv, &d, b, 1);
        else { flood(&s, b, 0, 0, &d, b, 1);                                       /* CalcMask: not reachable from outside */
            for(int y = 0; y < height; y++) for(int x = 0; x < words*16; x++) px_put(&d, x, y, !px_get(&d, x, y)); } } return 1;
    case 0xAA50: { (void)pop32(); (void)pop32(); int sv = pops(), sh = pops(); uint32_t dr = pop32(), sr = pop32(), db = pop32(), sb = pop32();
        Surf s = surf_bits(sb), d = surf_bits(db); flood(&s, rrect(sr), sh, sv, &d, rrect(dr), 0); } return 1;   /* SeedCFill */
    case 0xAA4F: { SP += 4; uint32_t proc = pop32(), rgb = pop32(), dr = pop32(), sr = pop32(), db = pop32(), sb = pop32();   /* CalcCMask */
        Surf s = surf_bits(sb), d = surf_bits(db); calc_cmask(&s, &d, rrect(sr), rrect(dr), rgb, proc); } return 1;
    case 0xA8F6: { uint32_t dr = pop32(), pic = pop32(); Rect to = rrect(dr); draw_picture(scrap_spooled(pic), to); splash_surround(port_surf(), to); } return 1;
    case 0xA8F3: { Rect r = rrect(pop32()); ret32(open_picture(r)); } return 1;    /* OpenPicture */
    case 0xA8F4: close_picture(); return 1;
    case 0xA8F5: (void)pop32(); return 1;                                          /* KillPicture */
    case 0xAA4E: SP += 4; return 1;                                                /* SetStdCProcs */
    case 0xA8EA: SP += 4; return 1;                                                /* SetStdProcs */
    case 0xA8EB: stub("StdBits", 18, 0, 0); return 1;
    case 0xA8EE: stub("StdGetPic", 6, 0, 0); return 1;
    /* ---- text ---- */
    case 0xA883: draw_char(pop16() & 255); return 1;
    case 0xA884: { uint32_t s = pop32(); int n = m68k_r8(s); for(int i = 0; i < n; i++) draw_char(m68k_r8(s+1+i)); } return 1;
    case 0xA885: { int count = pops(), first = pops(); uint32_t t = pop32(); for(int i = 0; i < count; i++) draw_char(m68k_r8(t+first+i)); } return 1;
    case 0xA887: m68k_w16(the_port()+68, pops()); return 1;
    case 0xA888: { int face = pop16(); m68k_w8(the_port()+70, face >> 8 ? face >> 8 : face); } return 1;
    case 0xA889: qd_text_mode(pops()); return 1;
    case 0xA88A: m68k_w16(the_port()+74, pops()); return 1;
    case 0xA88E: (void)pop32(); return 1;                                          /* SpaceExtra */
    case 0xA88D: { int c = pop16() & 255; ret16(char_width(c)); } return 1;
    case 0xA88C: { uint32_t s = pop32(); int t = 0; for(int i = 0; i < (int)m68k_r8(s); i++) t += char_width(m68k_r8(s+1+i)); ret16(t); } return 1;
    case 0xA886: { int count = pops(), first = pops(); uint32_t s = pop32(); int t = 0; for(int i = 0; i < count; i++) t += char_width(m68k_r8(s+first+i)); ret16(t); } return 1;
    case 0xA88B: { uint32_t fi = pop32(); int sc; uint32_t f = cur_font(&sc);
        m68k_w16(fi, f ? s16(f+18) : 7*sc); m68k_w16(fi+2, f ? s16(f+20) : 2*sc);
        m68k_w16(fi+4, f ? s16(f+6) : 6*sc); m68k_w16(fi+6, f ? s16(f+22) : sc); } return 1;
    case 0xA900: { uint32_t num = pop32(), name = pop32();                        /* GetFNum */
        char want[64]; read_pstr(name, want, sizeof want);
        m68k_w16(num, fs_res_id("Kid Pix", "FOND", want)); } return 1;
    /* ---- icons and cursors ---- */
    case 0xA94B: { uint32_t ic = pop32(); Rect r = rrect(pop32()); plot_icon(r, ic); } return 1;
    case 0xA9BB: { int id = pops(); ret32(mr_res_get(0x49434F4Eu, id)); } return 1;
    case 0xAA1E: { int id = pops(); ret32(copy_res(mr_res_get(0x6369636Eu, id))); } return 1;
    case 0xAA1F: { uint32_t ic = pop32(); Rect r = rrect(pop32()); plot_cicn(r, ic); } return 1;
    case 0xAA25: (void)pop32(); return 1;
    case 0xA9B9: { int id = pops(); ret32(mr_res_get(0x43555253u, id)); } return 1; /* GetCursor */
    case 0xA851: { uint32_t c = pop32(); if(c) set_cursor_mem(c); } return 1;
    case 0xAA1B: { int id = pops(); ret32(mr_res_get(0x63727372u, id)); } return 1;
    case 0xAA1C: { uint32_t h = pop32(); if(h) set_cursor_mem(deref(h) + 20); } return 1;
    case 0xAA26: (void)pop32(); return 1;
    case 0xA985: case 0xA986: case 0xA987: case 0xA988:    /* a dialog or alert is coming up: */
        show_arrow(); return 0;                                        /* give it a pointer, then let dialog.c run */
    case 0xA850: g_curlevel = 0; show_arrow(); plat_cursor_show(1); return 1;     /* InitCursor */
    case 0xA852: g_curlevel--; plat_cursor_show(0); return 1;
    case 0xA853: if(g_curlevel < 0) g_curlevel++; if(!g_curlevel) plat_cursor_show(1); return 1;
    case 0xA856: return 1;
    case 0xA855: (void)pop32(); (void)pop32(); return 1;                           /* ShieldCursor */
    /* ---- devices ---- */
    case 0xAA2A: case 0xAA29: ret32(g_gdh); return 1;
    case 0xAA32: ret32(g_curgd); return 1;
    case 0xAA31: g_curgd = pop32(); m68k_w32(0xCC8, g_curgd); return 1;
    case 0xAA27: (void)pop32(); ret32(g_gdh); return 1;                            /* GetMaxDevice */
    case 0xAA2B: (void)pop32(); ret32(0); return 1;
    case 0xAA2C: { int bit = pops(); uint32_t gd = deref(pop32()); retbool(gd && (m68k_r16(gd+20) >> bit) & 1); } return 1;
    case 0xAA2D: SP += 8; return 1;
    case 0xAAA2: { int sel = M.d[0] & 0xFFFF;                                      /* PaletteDispatch */
        if(sel == 0x0A14){ int n = 10; SP += n; ret16(0x83); }                     /* HasDepth */
        else if(sel == 0x0A13){ SP += 10; ret16(0); }                              /* SetDepth */
        else { fprintf(stderr, "[stub] PaletteDispatch %04x\n", sel); } } return 1;
    case 0xAB1D: {                                                                 /* QDExtensions */
        int sel = M.d[0] & 0xFFFF, args = (M.d[0] >> 16) & 0xFFFF;
        switch(sel){
        case 0: case 3: { (void)pop32(); (void)pop32(); uint32_t ct = pop32(), rp = pop32(); int depth = pops(); uint32_t outp = pop32();
            Rect r = rrect(rp);
            if(sel == 0) ret16(new_gworld(outp, depth, r, ct));
            else { uint32_t old = m68k_r32(outp); int err = 0;
                if(old){ Rect o = rrect(old+16);
                    if(o.right-o.left != r.right-r.left || o.bottom-o.top != r.bottom-r.top) err = new_gworld(outp, depth, r, ct); }
                else err = new_gworld(outp, depth, r, ct);
                ret32(err ? 0x80000000u : 0); } } break;
        case 1: (void)pop32(); retbool(1); break;
        case 2: case 4: case 7: case 8: case 9: case 10: case 11: case 12: SP += args; break;
        case 5: { uint32_t gdp = pop32(), pp_ = pop32(); m68k_w32(pp_, the_port()); m68k_w32(gdp, g_curgd); } break;
        case 6: { uint32_t gd = pop32(), p = pop32(); if(gd) g_curgd = gd; set_port(p); m68k_w32(0xCC8, g_curgd); } break;
        case 13: (void)pop32(); ret32(0x80); break;
        case 14: SP += 8; break;
        case 15: { uint32_t pm = deref(pop32()); ret32(m68k_r32(pm)); } break;
        case 18: (void)pop32(); ret32(g_gdh); break;
        case 19: (void)pop32(); retbool(1); break;
        case 22: (void)pop32(); retbool(1); break;
        case 23: { uint32_t p = pop32(); ret32(m68k_r32(p+2)); } break;
        default: fprintf(stderr, "[stub] QDExtensions %d (%d bytes)\n", sel, args); SP += args;
        } } return 1;
    /* ---- palettes (the screen palette is fixed) ---- */
    case 0xAA91: SP += 10; ret32(mr_new_handle(16)); return 1;
    case 0xAA92: (void)pop16(); ret32(mr_new_handle(16)); return 1;
    case 0xAA93: (void)pop32(); return 1;
    case 0xAA94: (void)pop32(); return 1;
    case 0xAA95: SP += 10; return 1;
    case 0xAA41: SP += 8; return 1;                                                /* SetWinColor */
    /* ---- windows ---- */
    case 0xAA45: case 0xA913: {                                                    /* NewCWindow / NewWindow */
        uint32_t refcon = pop32(); (void)pop16(); (void)pop32(); (void)pop16(); int vis = pop16() >> 8;
        (void)pop32(); uint32_t bp = pop32(), st = pop32();
        ret32(make_window(st, rrect(bp), vis, refcon, 8)); } return 1;
    case 0xAA46: case 0xA9BD: {                                                    /* GetNew(C)Window */
        (void)pop32(); uint32_t st = pop32(); int id = pops();
        uint32_t h = mr_res_get(0x57494E44u, id), p = deref(h);
        Rect r = p ? rrect(p) : mkr(40, 40, 300, 500);
        ret32(make_window(st, r, p ? m68k_r8(p+10) : 1, p ? m68k_r32(p+14) : 0, 8)); } return 1;
    case 0xA914: case 0xA92D: close_window(pop32()); return 1;
    case 0xA915: win_show(pop32()); return 1;
    case 0xA916: { uint32_t wn = pop32(); m68k_w8(wn+110, 0); int i = win_find(wn); if(i >= 0) wins[i].update = 0; } return 1;
    case 0xA908: { int show = pop16() >> 8; uint32_t wn = pop32(); if(show) win_show(wn); else m68k_w8(wn+110, 0); } return 1;
    case 0xA91F: { uint32_t wn = pop32(); win_to_front(wn); } return 1;            /* SelectWindow */
    case 0xA920: (void)pop32(); return 1;                                          /* BringToFront */
    case 0xA91C: (void)pop16(); (void)pop32(); return 1;                           /* HiliteWindow */
    case 0xA924: ret32(nwins ? wins[0].w : 0); return 1;                           /* FrontWindow */
    case 0xA92C: { uint32_t wp = pop32(), pt = pop32(); int v = (int16_t)(pt >> 16), h = (int16_t)pt;  /* FindWindow */
        int part = v < 20 ? 1 : 0; uint32_t hit = 0;
        if(!part) for(int i = 0; i < nwins; i++){ Rect g = win_global(wins[i].w);
            if(m68k_r8(wins[i].w+110) && pt_in_rect(h, v, &g)){ hit = wins[i].w; part = 3; break; } }
        if(wp) m68k_w32(wp, hit); ret16(part); } return 1;
    case 0xA928: { uint32_t rp = pop32(); if(the_port()){ int i = win_find(the_port()); if(i >= 0){ wins[i].update = 1; rgn_set(m68k_r32(the_port()+122), rrect(rp)); } } } return 1;
    case 0xA927: { uint32_t rg = pop32(); int i = win_find(the_port()); if(i >= 0){ wins[i].update = 1; rgn_set(m68k_r32(the_port()+122), rgn_box(rg)); } } return 1;
    case 0xA92A: case 0xA929: { (void)pop32(); int i = win_find(the_port()); if(i >= 0){ wins[i].update = 0; rgn_set(m68k_r32(the_port()+122), mkr(0,0,0,0)); } } return 1;
    case 0xA922: { uint32_t wn = pop32(); int i = win_find(wn); if(i >= 0) wins[i].update = 0; } return 1;   /* BeginUpdate */
    case 0xA923: { uint32_t wn = pop32(); rgn_set(m68k_r32(wn+122), mkr(0,0,0,0)); } return 1;
    case 0xA91B: { int front = pop16(); (void)front; int v = pops(), h = pops(); uint32_t wn = pop32();   /* MoveWindow */
        uint32_t pm = deref(m68k_r32(wn+2)); wrect(pm+6, mkr(-v, -h, QD_H - v, QD_W - h));
        Rect pr = rrect(wn+16); rgn_set(m68k_r32(wn+118), mkr(v, h, v + pr.bottom, h + pr.right)); } return 1;
    case 0xA91D: { (void)pop16(); int h = pops(), w_ = pops(); uint32_t wn = pop32();                    /* SizeWindow */
        wrect(wn+16, mkr(0,0,h,w_)); rgn_set(m68k_r32(wn+24), mkr(0,0,h,w_)); win_dirty(wn); } return 1;
    case 0xA91A: SP += 8; return 1;                                                /* SetWTitle */
    case 0xA919: { uint32_t s = pop32(); (void)pop32(); m68k_w8(s, 0); } return 1;
    case 0xA918: { uint32_t v = pop32(), wn = pop32(); m68k_w32(wn+152, v); } return 1;
    case 0xA917: { uint32_t wn = pop32(); ret32(m68k_r32(wn+152)); } return 1;
    case 0xA925: { uint32_t pt = pop32(); (void)pop32(); plat_get_mouse(0, 0); (void)pt; ret32(0); } return 1;   /* DragWindow-ish */
    /* ---- events ---- */
    case 0xA970: case 0xA971: { uint32_t evp = pop32(); int m = pop16(); retbool(next_event(m, evp, w == 0xA970)); } return 1;
    case 0xA860: { (void)pop32(); uint32_t sleep = pop32(); uint32_t evp = pop32(); int m = pop16();
        int got = next_event(m, evp, 1);
        if(!got && sleep) { struct timespec ts = { 0, 4000000 }; nanosleep(&ts, NULL); }
        retbool(got); } return 1;
    case 0xA030: M.d[0] = next_event(M.d[0] & 0xFFFF, M.a[0], 0) ? 0 : 0xFFFFFFFFu; return 1;     /* OSEventAvail */
    case 0xA9B4: plat_present(); return 1;                                         /* SystemTask */
    case 0xA972: { uint32_t pt = pop32(); int h, v; plat_get_mouse(&h, &v); Surf s = port_surf();
        plat_present(); m68k_w16(pt, v + s.b.top); m68k_w16(pt+2, h + s.b.left); } return 1;
    case 0xA974: retbool(plat_button()); return 1;
    case 0xA973: retbool(plat_button()); return 1;                                 /* StillDown */
    case 0xA977: { int down = plat_button(); if(!down && peek.valid && peek.what == 2) peek.valid = 0; retbool(down); } return 1;
    case 0xA975: m68k_w32(0x16A, plat_ticks()); ret32(plat_ticks()); return 1;
    case 0xA976: { uint32_t k = pop32(); int m = plat_modifiers();                   /* GetKeys: the modifiers */
        for(int i = 0; i < 16; i++) m68k_w8(k+i, 0);
        static const struct { int bit, key; } mk[] = { {0x100,0x37}, {0x200,0x38}, {0x400,0x39}, {0x800,0x3A}, {0x1000,0x3B} };
        for(int i = 0; i < 5; i++) if(m & mk[i].bit) m68k_w8(k + mk[i].key/8, m68k_r8(k + mk[i].key/8) | 1 << (mk[i].key % 8)); } return 1;
    case 0xA9B3: SP += 8; return 1;                                                /* SystemClick */
    case 0xA9C2: SP += 2; retbool(0); return 1;                                    /* SystemEdit */
    case 0xA9B6: SP += 4; ret16(0); return 1;                                      /* OpenDeskAcc */
    /* ---- dialogs ---- */
    case 0xA97C: { show_arrow(); (void)pop32(); uint32_t st = pop32(); int id = pops();
        uint32_t p = deref(mr_res_get(0x444C4F47u, id));
        Rect b = p ? rrect(p) : mkr(100,80,262,412);
        uint32_t ditl = p ? mr_res_get(0x4449544Cu, s16(p+18)) : 0;
        fprintf(stderr, "[dialog] DLOG %d\n", id);
        ret32(make_dialog(st, ditl, b, 0, p ? m68k_r8(p+10) != 0 : 1)); } return 1;
    case 0xA97D: case 0xAA4B: { uint32_t items = pop32(), refcon = pop32(); (void)pop16(); (void)pop32(); (void)pop16(); int vis = pop16() >> 8; (void)pop32();
        uint32_t bp = pop32(), st = pop32();
        ret32(make_dialog(st, items, rrect(bp), refcon, vis)); } return 1;
    case 0xA983: case 0xA982: dispose_dialog(pop32()); return 1;
    case 0xA97F: (void)pop32(); retbool(0); return 1;
    case 0xA980: { SP += 12; ret16(0); } return 1;
    /* ---- environment ---- */
    case 0xA1AD: { uint32_t v; int err = gestalt(M.d[0], &v); M.a[0] = v; M.d[0] = err; } return 1;
    case 0xA090: { uint32_t r = M.a[0]; if(r){ m68k_w16(r, 2); m68k_w16(r+2, 4); m68k_w16(r+4, 0x0755); m68k_w16(r+6, 3);
        m68k_w8(r+8, 0); m68k_w8(r+9, 1); m68k_w16(r+10, 2); m68k_w16(r+12, 0); m68k_w16(r+14, 0); } M.d[0] = 0; } return 1;
    case 0xA146: case 0xA346: case 0xA746: { int t = M.d[0] & 0x3FF;
        int absent = t == 0x29F || t == 0x09F || t == 0x3F9;
        M.a[0] = absent ? 0x40000000u : (0x40000000u | (raw & 0x800) | (M.d[0] & 0xFFF)); M.d[0] = 0; } return 1;
    /* ---- fixed point and points ---- */
    case 0xA83F: { uint32_t v = pop32(); ret32(v << 16); } return 1;
    case 0xA840: { int32_t v = pop32(); ret32((v + 0x8000) >> 16); } return 1;
    case 0xA842: { int32_t v = pop32(); ret32(v >> 14); } return 1;
    case 0xA847: { int32_t a = pop32(); ret32((int32_t)lround(cos(a / 65536.0) * 1073741824.0)); } return 1;
    case 0xA848: { int32_t a = pop32(); ret32((int32_t)lround(sin(a / 65536.0) * 1073741824.0)); } return 1;
    case 0xA84A: { int32_t b = pop32(), a = pop32(); ret32((int32_t)(((int64_t)a * b) >> 30)); } return 1;
    case 0xA84D: { int32_t b = pop32(), a = pop32(); ret32(b ? (int32_t)(((int64_t)a << 16) / b) : (a < 0 ? 0x80000000u : 0x7FFFFFFFu)); } return 1;
    case 0xA86A: { uint32_t v = pop32(); ret16(v >> 16); } return 1;
    case 0xA86B: { uint32_t v = pop32(); ret16(v & 0xFFFF); } return 1;
    case 0xA87E: { uint32_t d = pop32(), s = pop32(); m68k_w16(d, s16(d) + (int16_t)(s >> 16)); m68k_w16(d+2, s16(d+2) + (int16_t)s); } return 1;
    case 0xA94F: { uint32_t b = pop32(), a = pop32(); ret32(((uint32_t)(uint16_t)((a >> 16) - (b >> 16)) << 16) | (uint16_t)(a - b)); } return 1;
    case 0xA94E: { uint32_t pt = pop32(); Rect r = rrect(pop32()); int v = (int16_t)(pt >> 16), h = (int16_t)pt;
        if(v < r.top) v = r.top; if(v >= r.bottom) v = r.bottom - 1; if(h < r.left) h = r.left; if(h >= r.right) h = r.right - 1;
        ret32((uint32_t)(uint16_t)v << 16 | (uint16_t)h); } return 1;
    /* ---- sound: csound.c ---- */
    case 0xAAAA: quicktime_trap(); return 1;
    case 0xAA52: fsspec_trap(); return 1;
    case 0xAAA3: movie_file_dialog(); return 1;
    case 0xA800: sound_input_trap(); return 1;
    case 0xA807: case 0xA803: case 0xA804: case 0xA801: case 0xA805: return csound_trap(w);
    /* ---- File Manager: cfiles.c needs the raw word to tell the HFS forms ---- */
    case 0xA000: case 0xA001: case 0xA002: case 0xA003: case 0xA007: case 0xA008: case 0xA009: case 0xA00A: case 0xA00B:
    case 0xA00C: case 0xA00D: case 0xA010: case 0xA011: case 0xA012: case 0xA013: case 0xA014: case 0xA015:
    case 0xA018: case 0xA044: return fs_trap_raw(raw, M.a[0]);
    case 0xA81A: { SP += 2; uint32_t nm = pop32(), dir = pop32(); int vref = (int16_t)pop16();   /* HOpenResFile */
        ret16((uint16_t)fs_open_res(vref, dir, nm)); } return 1;
    case 0xA81B: { uint32_t nm = pop32(), dir = pop32(); fs_create_res(pops(), dir, nm); } return 1;   /* HCreateResFile */
    /* ---- Folder Manager (the one AliasDispatch routine used) ---- */
    case 0xA823: if((M.d[0] & 0xFFFF) == 0){ uint32_t dirp = pop32(), vrp = pop32(); SP += 8; m68k_w16(vrp, 0xFFFF); m68k_w32(dirp, 2); ret16(0); }
        else fprintf(stderr, "[stub] AliasDispatch %04x\n", M.d[0] & 0xFFFF); return 1;
    /* PBSetCatInfo (HFSDispatch 10): nothing we keep */
    case 0xA060: if((M.d[0] & 0xFFFF) != 10) return 0; m68k_w16(M.a[0] + 16, 0); M.d[0] = 0; return 1;
    /* ---- Color Picker package: the HSV/HSL conversions ---- */
    case 0xA82E: { int sel = pop16();
        if(sel == 6 || sel == 4){ uint32_t dst = pop32(), src = pop32();
            double h = m68k_r16(src) / 65536.0 * 6, sa = m68k_r16(src+2) / 65535.0, x = m68k_r16(src+4) / 65535.0;
            double v = sel == 6 ? x : x + sa * (x < 0.5 ? x : 1 - x), sv = sel == 6 ? sa : (v > 0 ? 2 * (1 - x / v) : 0);
            int i = (int)h % 6; double f = h - (int)h, p = v*(1-sv), q = v*(1-sv*f), t = v*(1-sv*(1-f));
            double c[6][3] = {{v,t,p},{q,v,p},{p,v,t},{p,q,v},{t,p,v},{v,p,q}};
            for(int k = 0; k < 3; k++) m68k_w16(dst+2*k, (int)(c[i][k] * 65535)); }
        else if(sel == 7 || sel == 5){ uint32_t dst = pop32(), src = pop32();
            double r = m68k_r16(src)/65535.0, g = m68k_r16(src+2)/65535.0, b = m68k_r16(src+4)/65535.0;
            double mx = fmax(r, fmax(g, b)), mn = fmin(r, fmin(g, b)), d = mx - mn, h = 0;
            if(d > 0) h = mx == r ? fmod((g-b)/d + 6, 6) : mx == g ? (b-r)/d + 2 : (r-g)/d + 4;
            double l = (mx+mn)/2, sa = sel == 7 ? (mx > 0 ? d/mx : 0) : (d > 0 ? d / (1 - fabs(2*l - 1)) : 0);
            m68k_w16(dst, (int)(h/6*65535)); m68k_w16(dst+2, (int)(sa*65535)); m68k_w16(dst+4, (int)((sel == 7 ? mx : l)*65535)); }
        else if(sel == 2 || sel == 3){ uint32_t dst = pop32(), src = pop32(); for(int k = 0; k < 3; k++) m68k_w16(dst+2*k, ~m68k_r16(src+2*k)); }
        else if(sel == 9){ SP += 16; retbool(0); }
        else fprintf(stderr, "[stub] Pack12 %d\n", sel); } return 1;
    /* ---- printing: not supported. Drop each call's arguments and answer "cancelled". ---- */
    case 0xA8FD: print_trap(); return 1;
    case 0xA958: { uint32_t c = pop32(); if(c && m68k_r32(c)) m68k_w8(m68k_r32(c) + 16, 0); } return 1;      /* HideControl */
    case 0xA88F: os_dispatch(); return 1;
    case 0xA816: SP += ((M.d[0] >> 8) & 0xFF) * 2; ret16(0); return 1;              /* Apple events: ignored */
    case 0xA9E7: list_trap(); return 1;                                            /* List Manager */
    /* ---- maths ---- */
    case 0xA9EB: sane_fp(); return 1;
    case 0xA9EE: { int sel = pop16(); uint32_t p = M.a[0];                          /* NumToString, StringToNum */
        if(sel == 0){ char t[16]; int n = snprintf(t, sizeof t, "%d", (int32_t)M.d[0]); m68k_w8(p, n); for(int i = 0; i < n; i++) m68k_w8(p+1+i, t[i]); }
        else if(sel == 1){ int n = m68k_r8(p), neg = 0; int32_t v = 0;
            for(int i = 0; i < n; i++){ int c = m68k_r8(p+1+i); if(c == '-') neg = 1; else if(c >= '0' && c <= '9') v = v * 10 + c - '0'; }
            M.d[0] = neg ? -v : v; }
        else fprintf(stderr, "[stub] Pack7 %d\n", sel); } return 1;
    case 0xA9EC: sane_elems(); return 1;
    /* ---- memory, resources, misc ---- */
    case 0xA027: if(M.d[0] > M.memsize){          /* ReallocHandle. A nonsense size means the program's */
            fprintf(stderr, "ReallocHandle: impossible size %08x - program state is corrupt\n", M.d[0]); abort(); }  /* memory is damaged: stop, rather than recurse */
        { uint32_t h = M.a[0], n = M.d[0], p = mr_alloc(n ? n : 4); m68k_w32(h, p); M.d[0] = p ? 0 : -108; } return 1;
    case 0xA06F: vbl_install(M.a[0]); M.d[0] = 0; return 1;                       /* a vertical-blanking task (SlideShow's clock) */
    case 0xA070: vbl_remove(M.a[0]); M.d[0] = 0; return 1;
    case 0xA9A6: (void)pop32(); ret16(0); return 1;
    case 0xA9A7: SP += 6; return 1;
    case 0xA9AB: { uint32_t nm = pop32(); int id = pops(); uint32_t type = pop32(), h = pop32();   /* AddResource */
        int file = res_cur_file(), len = nm ? m68k_r8(nm) : 0; uint8_t name[256];
        for(int i = 0; i < len; i++) name[i] = m68k_r8(nm + 1 + i);
        if(file > 1 && h) res_add_handle(file, type, id, h, name, len); } return 1;
    case 0xA9B0: { int f = res_written(pop32()); if(f > 1) fs_flush_res(f); } return 1;            /* WriteResource */
    case 0xA9AD: { int f = res_removed(pop32()); if(f > 1) fs_flush_res(f); } return 1;            /* RmveResource */
    case 0xA992: res_detached(pop32()); return 1;                                                  /* DetachResource */
    case 0xA999: fs_flush_res(pops()); return 1;                                                   /* UpdateResFile */
    case 0xA9B1: fs_create_res(0, 0, pop32()); return 1;                                          /* CreateResFile */
    case 0xA9F9: ret32(mr_new_handle(16)); return 1;                               /* InfoScrap */
    case 0xA906: { uint32_t s = pop32(); uint32_t h = mr_new_handle(m68k_r8(s) + 1); memcpy(M.mem + deref(h), M.mem + s, m68k_r8(s) + 1); ret32(h); } return 1;
    case 0xA940: case 0xA944: case 0xA84F: SP += 8; return 1;
    case 0xA953: SP += 8; return 1;
    case 0xA962: (void)pop32(); ret16(1); return 1;
    case 0xA97E: SP += 10; return 1;
    case 0xA83E: stub("TEStyleNew", 8, 4, 0); return 1;
    case 0xA9FF: return 1;
    case 0xABFF: (void)pop32(); return 1;
    }
    return 0;
}

static uint32_t tick_source(void){
    static unsigned n;
    if(!(++n & 1023)){ plat_pump(); plat_present(); }
    uint32_t now = plat_ticks();
    vbl_run(now);
    return now;
}
void cqd_init(void){
    init_screen();
    mr_trap_hook = trap;
    mr_tick_source = tick_source;
    csound_init();
}
