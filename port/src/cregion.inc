/* cregion.inc - regions of any shape, kept in guest memory in the Mac's own
 * format: size, bounding box and, unless it is a plain rectangle, a list of
 * rows "y x x ... 32767" naming where pixels flip, closed by 32767.
 * Included by cqd.c. */
#define RGN_END 32767
typedef struct { Rect b; uint8_t *m; } Mask;

static Rect rgn_limit(void){ return mkr(-512, -512, 1024, 1152); }   /* nothing here is bigger */
static int mw(const Mask *k){ return k->b.right - k->b.left; }
static Mask mask_new(Rect b){
    Mask k = { b, NULL };
    if(rempty(b)) k.b = mkr(0, 0, 0, 0);
    k.m = calloc(1, (size_t)mw(&k) * (k.b.bottom - k.b.top) + 1);
    return k;
}
static int mask_at(const Mask *k, int x, int y){
    if(x < k->b.left || x >= k->b.right || y < k->b.top || y >= k->b.bottom) return 0;
    return k->m[(y - k->b.top) * mw(k) + (x - k->b.left)];
}

static int rgn_is_rect(uint32_t h){ return !h || m68k_r16(deref(h)) <= 10; }

/* The part of region h that falls inside `area`. */
static Mask rgn_mask(uint32_t h, Rect area){
    Rect box = rgn_box(h);
    Mask k = mask_new(rsect(rsect(box, area), rgn_limit()));
    if(rempty(k.b)) return k;
    if(rgn_is_rect(h)){ memset(k.m, 1, (size_t)mw(&k) * (k.b.bottom - k.b.top)); return k; }
    int w = box.right - box.left;
    if(w <= 0 || w > 4096) return k;
    uint8_t flip[4097]; memset(flip, 0, sizeof flip);
    uint32_t p = deref(h) + 10, end = deref(h) + m68k_r16(deref(h));
    for(int y = box.top; y < box.bottom && y < k.b.bottom; y++){
        while(p < end && s16(p) != RGN_END && s16(p) <= y){
            for(p += 2; p < end && s16(p) != RGN_END; p += 2){ int x = s16(p) - box.left; if(x >= 0 && x <= w) flip[x] ^= 1; }
            p += 2;
        }
        if(y < k.b.top) continue;
        int in = 0;
        for(int x = box.left; x < k.b.right; x++){
            in ^= flip[x - box.left];
            if(x >= k.b.left) k.m[(y - k.b.top) * mw(&k) + (x - k.b.left)] = in;
        }
    }
    return k;
}

static void rgn_store(uint32_t h, const uint8_t *d, uint32_t n){
    if(!h) return;
    if(n <= mr_handle_size(h)) memcpy(M.mem + deref(h), d, n);   /* reuse: this heap never frees */
    else mr_set_handle(h, d, n);
}

static void mask_to_rgn(uint32_t h, const Mask *k){
    Rect box = mkr(32767, 32767, -32768, -32768); long set = 0;
    for(int y = k->b.top; y < k->b.bottom; y++) for(int x = k->b.left; x < k->b.right; x++) if(mask_at(k, x, y)){
        if(y < box.top) box.top = y; if(y + 1 > box.bottom) box.bottom = y + 1;
        if(x < box.left) box.left = x; if(x + 1 > box.right) box.right = x + 1;
        set++;
    }
    if(!set){ rgn_set(h, mkr(0, 0, 0, 0)); return; }
    if(set == (long)(box.right - box.left) * (box.bottom - box.top)){ rgn_set(h, box); return; }
    size_t cap = 4096, n = 10;
    uint8_t *d = malloc(cap);
#define PUT(v) do{ if(n + 2 > cap){ cap *= 2; d = realloc(d, cap); } d[n++] = (uint8_t)((v) >> 8); d[n++] = (uint8_t)(v); }while(0)
    for(int y = box.top; y <= box.bottom; y++){
        size_t start = n; PUT(y);
        int was = 0, count = 0;
        for(int x = box.left; x <= box.right; x++){
            int diff = (x < box.right) ? (mask_at(k, x, y) ^ mask_at(k, x, y - 1)) : 0;
            if(diff != was){ PUT(x); count++; was = diff; }
        }
        if(count) PUT(RGN_END); else n = start;
    }
    PUT(RGN_END);
#undef PUT
    if(n > 32000) n = 10;                                      /* too ragged: keep the box */
    d[0] = (uint8_t)(n >> 8); d[1] = (uint8_t)n;
    int v[4] = { box.top, box.left, box.bottom, box.right };
    for(int i = 0; i < 4; i++){ d[2 + 2 * i] = (uint8_t)(v[i] >> 8); d[3 + 2 * i] = (uint8_t)v[i]; }
    rgn_store(h, d, (uint32_t)n);
    free(d);
}

static void rgn_copy(uint32_t from, uint32_t to){
    if(!from || !to || from == to) return;
    if(rgn_is_rect(from)){ rgn_set(to, rgn_box(from)); return; }
    uint32_t n = m68k_r16(deref(from));
    uint8_t *d = malloc(n); memcpy(d, M.mem + deref(from), n);
    rgn_store(to, d, n); free(d);
}

static void rgn_offset(uint32_t h, int dh, int dv){
    if(!h) return;
    uint32_t p = deref(h), end = p + m68k_r16(p);
    Rect r = rgn_box(h); rect_offset(&r, dh, dv); wrect(p + 2, r);
    for(p += 10; p < end && s16(p) != RGN_END; p += 2){
        m68k_w16(p, s16(p) + dv);
        for(p += 2; p < end && s16(p) != RGN_END; p += 2) m68k_w16(p, s16(p) + dh);
    }
}

enum { RGN_SECT, RGN_UNION, RGN_DIFF, RGN_XOR };
static void rgn_combine(uint32_t a, uint32_t b, uint32_t out, int op){
    Rect ra = rgn_box(a), rb = rgn_box(b);
    if(op == RGN_SECT && rgn_is_rect(a) && rgn_is_rect(b)){ rgn_set(out, rsect(ra, rb)); return; }
    Rect u = rempty(ra) ? rb : rempty(rb) ? ra :
             mkr(ra.top < rb.top ? ra.top : rb.top, ra.left < rb.left ? ra.left : rb.left,
                 ra.bottom > rb.bottom ? ra.bottom : rb.bottom, ra.right > rb.right ? ra.right : rb.right);
    Mask ka = rgn_mask(a, rgn_limit()), kb = rgn_mask(b, rgn_limit()), k = mask_new(rsect(u, rgn_limit()));
    for(int y = k.b.top; y < k.b.bottom; y++) for(int x = k.b.left; x < k.b.right; x++){
        int p = mask_at(&ka, x, y), q = mask_at(&kb, x, y);
        k.m[(y - k.b.top) * mw(&k) + (x - k.b.left)] =
            op == RGN_SECT ? p & q : op == RGN_UNION ? p | q : op == RGN_DIFF ? p & !q : p ^ q;
    }
    mask_to_rgn(out, &k);
    free(ka.m); free(kb.m); free(k.m);
}

/* ---- OpenRgn ... CloseRgn: framed shapes and line outlines flip what they enclose ---- */
static void rec_flip(int x, int y){
    if(x >= rrgn.b.left && x < rrgn.b.right && y >= rrgn.b.top && y < rrgn.b.bottom)
        rrgn.m[(y - rrgn.b.top) * (rrgn.b.right - rrgn.b.left) + (x - rrgn.b.left)] ^= 1;
}
static void rgn_record_shape(const Shape *sh){
    Rect c = rsect(sh->r, rrgn.b);
    for(int y = c.top; y < c.bottom; y++) for(int x = c.left; x < c.right; x++) if(inside(sh, x, y)) rec_flip(x, y);
}
static void rgn_open(void){
    free(rrgn.m); rrgn.b = rgn_limit();
    rrgn.m = calloc(1, (size_t)(rrgn.b.right - rrgn.b.left) * (rrgn.b.bottom - rrgn.b.top));
    rrgn.n = 0; rrgn.open = 1;
}
static void rgn_close(uint32_t h){
    if(!rrgn.open){ rgn_set(h, mkr(0, 0, 0, 0)); return; }
    for(int y = rrgn.b.top; rrgn.n > 2 && y < rrgn.b.bottom; y++){          /* the outline drawn with LineTo */
        double xs[512]; int k = 0; double cy = y + 0.5;
        for(int i = 0; i < rrgn.n && k < 512; i++){
            int j = (i + 1) % rrgn.n;
            double y0 = rrgn.y[i], x0 = rrgn.x[i], y1 = rrgn.y[j], x1 = rrgn.x[j];
            if((y0 <= cy && y1 > cy) || (y1 <= cy && y0 > cy)) xs[k++] = x0 + (cy - y0) * (x1 - x0) / (y1 - y0);
        }
        for(int i = 1; i < k; i++){ double v = xs[i]; int j = i; while(j && xs[j-1] > v){ xs[j] = xs[j-1]; j--; } xs[j] = v; }
        for(int i = 0; i + 1 < k; i += 2) for(int x = (int)ceil(xs[i] - 0.5); x < (int)ceil(xs[i+1] - 0.5); x++) rec_flip(x, y);
    }
    Mask k = { rrgn.b, rrgn.m };
    mask_to_rgn(h, &k);
    free(rrgn.m); rrgn.m = NULL; rrgn.open = 0;
}

/* ---- drawing ---- */
static void rgn_draw(uint32_t h, int verb, const Pat *fill){
    uint32_t port = the_port(); if(!port || !h) return;
    Rect c = rsect(port_clip(), rgn_box(h));
    int pw = s16(port + 54), ph = s16(port + 52);
    Mask k = rgn_mask(h, rgn_box(h));
    mask_begin(c);
    for(int y = c.top; y < c.bottom; y++) for(int x = c.left; x < c.right; x++){
        if(!mask_at(&k, x, y)) continue;
        if(verb == V_FRAME && mask_at(&k, x - pw, y) && mask_at(&k, x + pw, y) && mask_at(&k, x, y - ph) && mask_at(&k, x, y + ph)) continue;
        mask_set(x, y);
    }
    mask_apply(verb, fill);
    free(k.m);
}

/* ---- clipping to a shaped clipRgn or CopyBits mask region ---- */
static Mask clip_a, clip_b;
static void clip_done(void){ free(clip_a.m); free(clip_b.m); clip_a.m = clip_b.m = NULL; shaped.a = shaped.b = NULL; }
static void clip_begin(uint32_t maskrgn){
    clip_done();
    uint32_t port = the_port(); if(!port) return;
    uint32_t clip = m68k_r32(port + 28);
    Surf s = port_surf();
    shaped.base = s.base; shaped.top = s.b.top; shaped.left = s.b.left;
    if(!rgn_is_rect(clip)){ clip_a = rgn_mask(clip, s.b); shaped.a = &clip_a; }
    if(maskrgn && !rgn_is_rect(maskrgn)){ clip_b = rgn_mask(maskrgn, s.b); shaped.b = &clip_b; }
}

static int region_trap(uint16_t w){
    switch(w){
    case 0xA8D8: ret32(new_rgn(mkr(0, 0, 0, 0))); return 1;
    case 0xA8D9: SP += 4; return 1;
    case 0xA8DA: rgn_open(); return 1;
    case 0xA8DB: rgn_close(pop32()); return 1;
    case 0xA8DC: { uint32_t to = pop32(), from = pop32(); rgn_copy(from, to); } return 1;
    case 0xA8DD: rgn_set(pop32(), mkr(0, 0, 0, 0)); return 1;
    case 0xA8DE: { int b = pops(), r = pops(), t = pops(), l = pops(); rgn_set(pop32(), mkr(t, l, b, r)); } return 1;
    case 0xA8DF: { Rect r = rrect(pop32()); rgn_set(pop32(), r); } return 1;
    case 0xA8E0: { int dv = pops(), dh = pops(); rgn_offset(pop32(), dh, dv); } return 1;
    case 0xA8E1: { int dv = pops(), dh = pops(); uint32_t h = pop32(); Rect r = rgn_box(h);
        rgn_set(h, mkr(r.top + dv, r.left + dh, r.bottom - dv, r.right - dh)); } return 1;
    case 0xA8E2: ret16(rempty(rgn_box(pop32())) ? 0x0100 : 0); return 1;
    case 0xA8E3: { uint32_t a = pop32(), b = pop32();
        retbool(a && b && m68k_r16(deref(a)) == m68k_r16(deref(b)) && !memcmp(M.mem + deref(a), M.mem + deref(b), m68k_r16(deref(a)))); } return 1;
    case 0xA8E4: case 0xA8E5: case 0xA8E6: case 0xA8E7: { uint32_t out = pop32(), b = pop32(), a = pop32();
        rgn_combine(a, b, out, w - 0xA8E4); } return 1;
    case 0xA8E8: { uint32_t h = pop32(), pt = pop32(); int v = (int16_t)(pt >> 16), x = (int16_t)pt;
        Mask k = rgn_mask(h, mkr(v, x, v + 1, x + 1)); retbool(mask_at(&k, x, v)); free(k.m); } return 1;
    case 0xA8E9: { uint32_t h = pop32(); Rect r = rrect(pop32()); Mask k = rgn_mask(h, r); int hit = 0;
        for(int i = 0; i < mw(&k) * (k.b.bottom - k.b.top) && !hit; i++) hit = k.m[i];
        retbool(hit); free(k.m); } return 1;
    case 0xA879: { uint32_t rg = pop32(); if(the_port()) rgn_copy(rg, m68k_r32(the_port() + 28)); } return 1;   /* SetClip */
    case 0xA87A: { uint32_t rg = pop32(); if(the_port()) rgn_copy(m68k_r32(the_port() + 28), rg); } return 1;   /* GetClip */
    case 0xA8D2: rgn_draw(pop32(), V_FRAME, NULL); return 1;
    case 0xA8D3: rgn_draw(pop32(), V_PAINT, NULL); return 1;
    case 0xA8D4: rgn_draw(pop32(), V_ERASE, NULL); return 1;
    case 0xA8D5: rgn_draw(pop32(), V_INVERT, NULL); return 1;
    case 0xA8D6: { Pat f = pat_bits(pop32()); rgn_draw(pop32(), V_FILL, &f); } return 1;
    case 0xAA12: { Pat f = pat_pix(pop32()); rgn_draw(pop32(), V_FILL, &f); } return 1;                       /* FillCRgn */
    default: return 0;
    }
}
