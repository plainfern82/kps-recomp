/* cpict.inc - OpenPicture/ClosePicture. Kid Pix saves a picture by recording a
 * CopyBits of its canvas, so that is the one operation recorded: a version 2
 * PICT of indexed PackBits rectangles. Included by cqd.c. */
static struct { uint32_t h; uint8_t *p; size_t n, cap; Rect frame; } rec;

static void rec8(int v){
    if(rec.n == rec.cap){ rec.cap = rec.cap ? rec.cap * 2 : 65536; rec.p = realloc(rec.p, rec.cap); }
    rec.p[rec.n++] = (uint8_t)v;
}
static void rec16(int v){ rec8(v >> 8); rec8(v); }
static void rec32(uint32_t v){ rec16(v >> 16); rec16(v); }
static void rec_rect(Rect r){ rec16(r.top); rec16(r.left); rec16(r.bottom); rec16(r.right); }

static uint32_t open_picture(Rect frame){
    rec.n = 0; rec.frame = frame;
    rec.h = mr_new_handle(12);
    rec16(0); rec_rect(frame);                      /* picSize, picFrame */
    rec16(0x0011); rec16(0x02FF);                   /* version 2 */
    rec16(0x0C00); rec16(-1); rec16(-1);            /* header */
    rec32((uint32_t)frame.left << 16); rec32((uint32_t)frame.top << 16);
    rec32((uint32_t)frame.right << 16); rec32((uint32_t)frame.bottom << 16);
    rec32(0);
    rec16(0x0001); rec16(10); rec_rect(frame);      /* clip */
    return rec.h;
}

static int pack_row(const uint8_t *s, int n, uint8_t *d){
    int i = 0, o = 0;
    while(i < n){
        int run = 1; while(i + run < n && run < 128 && s[i + run] == s[i]) run++;
        if(run >= 3){ d[o++] = (uint8_t)(257 - run); d[o++] = s[i]; i += run; continue; }
        int lit = 0, start = i;
        while(i < n && lit < 128){
            if(i + 2 < n && s[i] == s[i + 1] && s[i] == s[i + 2]) break;
            i++; lit++;
        }
        d[o++] = (uint8_t)(lit - 1); memcpy(d + o, s + start, lit); o += lit;
    }
    return o;
}

static void record_bits(Surf src, Rect sr, Rect dr, int mode){
    int w = sr.right - sr.left, h = sr.bottom - sr.top;
    if(w <= 0 || h <= 0 || w > 4096 || h > 4096 || !src.base) return;
    int four = src.depth == 4 && src.ctab;         /* 16-colour pictures keep their own palette */
    int rb = four ? ((w + 3) / 4) * 2 : (w + 1) & ~1;
    uint8_t map[256]; ctab_map(src.ctab, src.depth, map);
    uint8_t row[4098], packed[8300];
    if(rec.n & 1) rec8(0);
    rec16(0x0098);
    rec16(0x8000 | rb); rec_rect(mkr(0, 0, h, w));
    rec16(0); rec16(0); rec32(0); rec32(0x00480000); rec32(0x00480000);
    int bits = four ? 4 : 8;
    rec16(0); rec16(bits); rec16(1); rec16(bits); rec32(0); rec32(0); rec32(0);
    uint32_t ct = deref(four ? src.ctab : g_ctab);
    int last = four ? 15 : 255;                     /* else the screen's 256 colours */
    if(four && s16(ct + 6) < last) last = s16(ct + 6);
    rec32(0); rec16(0); rec16(last);
    for(int i = 0; i <= last; i++){ rec16(i); for(int k = 0; k < 3; k++) rec16(m68k_r16(ct + 10 + 8 * i + 2 * k)); }
    rec_rect(mkr(0, 0, h, w)); rec_rect(dr); rec16(mode);
    for(int y = 0; y < h; y++){
        memset(row, 0, rb);
        for(int x = 0; x < w; x++){
            int sx = sr.left + x, sy = sr.top + y;
            if(sx >= src.b.left && sx < src.b.right && sy >= src.b.top && sy < src.b.bottom){
                int v = px_get(&src, sx, sy);
                if(four) row[x / 2] |= (v & 15) << (x & 1 ? 0 : 4);
                else row[x] = src.depth == 1 ? (v ? 255 : 0) : map[v & 255];
            }
        }
        if(rb < 8){ for(int i = 0; i < rb; i++) rec8(row[i]); continue; }
        int n = pack_row(row, rb, packed);
        if(rb > 250) rec16(n); else rec8(n);
        for(int i = 0; i < n; i++) rec8(packed[i]);
    }
}

static void close_picture(void){
    if(!rec.h) return;
    if(rec.n & 1) rec8(0);
    rec16(0x00FF);
    rec.p[0] = (uint8_t)(rec.n >> 8); rec.p[1] = (uint8_t)rec.n;
    mr_set_handle(rec.h, rec.p, (uint32_t)rec.n);
    rec.h = 0;
}
