/* clist.inc - the List Manager as Kid Pix uses it: one column of text rows with
 * a vertical scroll bar to the right of the view, one selection at a time. */
#define MAXLIST 8
#define MAXROWS 512
#define ROW_H   16
typedef struct {
    uint32_t h, port; Rect view; int rows, top, draw, sel, lastrow; uint32_t lasttick;
    uint8_t *cell[MAXROWS]; int len[MAXROWS];
} GList;
static GList lists[MAXLIST];

static GList *list_find(uint32_t h){
    for(int i = 0; i < MAXLIST; i++) if(h && lists[i].h == h) return &lists[i];
    return NULL;
}
static int list_page(const GList *l){ return (l->view.bottom - l->view.top) / ROW_H; }
static Rect list_bar(const GList *l){ return mkr(l->view.top - 1, l->view.right, l->view.bottom + 1, l->view.right + 16); }
static void list_clamp(GList *l){
    int max = l->rows - list_page(l);
    if(l->top > max) l->top = max;
    if(l->top < 0) l->top = 0;
}

static void list_draw(GList *l){
    if(!l->draw) return;
    DlgPen pen = dlg_pen_begin(l->port);
    box_shape(l->view, 0, V_FILL, 0);
    for(int i = 0; i < list_page(l) && l->top + i < l->rows; i++){
        int r = l->top + i, y = l->view.top + i * ROW_H;
        qd_pen_to(l->view.left + 4, y + 12);
        if(l->cell[r]) qd_draw_text((const char *)l->cell[r], l->len[r]);
        if(r == l->sel) box_shape(mkr(y, l->view.left, y + ROW_H, l->view.right), 0, V_INVERT, 1);
    }
    box_shape(mkr(l->view.top - 1, l->view.left - 1, l->view.bottom + 1, l->view.right + 1), 0, V_FRAME, 1);
    Rect b = list_bar(l);
    box_shape(b, 0, V_FILL, 0); box_shape(b, 0, V_FRAME, 1);
    box_shape(mkr(b.top, b.left, b.top + 16, b.right), 0, V_FRAME, 1);
    box_shape(mkr(b.bottom - 16, b.left, b.bottom, b.right), 0, V_FRAME, 1);
    for(int i = 0; i < 5; i++){          /* arrow heads */
        box_shape(mkr(b.top + 5 + i, b.left + 7 - i, b.top + 6 + i, b.left + 9 + i), 0, V_FILL, 1);
        box_shape(mkr(b.bottom - 6 - i, b.left + 7 - i, b.bottom - 5 - i, b.left + 9 + i), 0, V_FILL, 1);
    }
    int max = l->rows - list_page(l), track = b.bottom - b.top - 48;
    if(max > 0 && track > 0){
        int t = b.top + 16 + track * l->top / max;
        box_shape(mkr(t, b.left + 1, t + 16, b.right - 1), 0, V_FRAME, 1);
    }
    dlg_pen_end(l->port, pen);
}

static void local_mouse(uint32_t port, int *h, int *v){
    uint32_t keep = the_port(); set_port(port); Surf s = port_surf(); set_port(keep);
    plat_get_mouse(h, v); *h += s.b.left; *v += s.b.top;
}

/* LClick: follow the mouse until it is released; true for a double click. */
static int list_click(GList *l, int h, int v){
    Rect b = list_bar(l);
    if(pt_in_rect(h, v, &b)){
        uint32_t next = 0;
        do {
            local_mouse(l->port, &h, &v);
            if(plat_ticks() >= next){
                int step = 0;
                if(v < b.top + 16) step = -1;
                else if(v >= b.bottom - 16) step = 1;
                else {
                    int max = l->rows - list_page(l), track = b.bottom - b.top - 48;
                    if(max > 0 && track > 0){ l->top = (v - b.top - 24) * max / track; }
                }
                l->top += step; list_clamp(l); list_draw(l);
                next = plat_ticks() + 6;
            }
            plat_present();
        } while(plat_button() && !plat_quit_requested());
        return 0;
    }
    if(!pt_in_rect(h, v, &l->view)) return 0;
    int row = -1;
    do {
        local_mouse(l->port, &h, &v);
        int r = l->top + (v - l->view.top) / ROW_H;
        if(v < l->view.top){ l->top--; list_clamp(l); r = l->top; }
        if(v >= l->view.bottom){ l->top++; list_clamp(l); r = l->top + list_page(l) - 1; }
        if(r >= l->rows) r = l->rows - 1;
        if(r != row && r >= 0){ row = r; l->sel = r; list_draw(l); }
        plat_present();
    } while(plat_button() && !plat_quit_requested());
    int twice = row >= 0 && row == l->lastrow && plat_ticks() - l->lasttick < 30;
    l->lastrow = row; l->lasttick = plat_ticks();
    return twice;
}

static void list_trap(void){
    int sel = pop16();
    switch(sel){
    case 0x44: {                                                 /* LNew */
        SP += 8; uint32_t port = pop32(); (void)pop16(); (void)pop32(); uint32_t data = pop32(), view = pop32();
        GList *l = NULL;
        for(int i = 0; i < MAXLIST && !l; i++) if(!lists[i].h) l = &lists[i];
        if(!l){ m68k_w32(SP, 0); break; }
        memset(l, 0, sizeof *l);
        l->h = mr_new_handle(84); l->port = port; l->view = rrect(view); l->sel = l->lastrow = -1;
        Rect db = rrect(data); l->rows = db.bottom - db.top; if(l->rows > MAXROWS) l->rows = MAXROWS; if(l->rows < 0) l->rows = 0;
        uint32_t rec = deref(l->h);
        wrect(rec, l->view); m68k_w32(rec + 8, port);
        m68k_w16(rec + 16, ROW_H); m68k_w16(rec + 18, l->view.right - l->view.left);
        m68k_w32(SP, l->h); break; }
    case 0x28: { GList *l = list_find(pop32()); if(l){ for(int i = 0; i < MAXROWS; i++) free(l->cell[i]); memset(l, 0, sizeof *l); } } break;
    case 0x2C: { GList *l = list_find(pop32()); int on = pop16() >> 8; if(l){ l->draw = on != 0; list_draw(l); } } break;
    case 0x64: { GList *l = list_find(pop32()); (void)pop32(); if(l){ int was = l->draw; l->draw = 1; list_draw(l); l->draw = was; } } break;
    case 0x58: {                                                 /* LSetCell(data, len, cell, list) */
        GList *l = list_find(pop32()); uint32_t cell = pop32(); int n = pops(); uint32_t p = pop32();
        int r = (int16_t)(cell >> 16);
        if(l && r >= 0 && r < MAXROWS && n >= 0){
            free(l->cell[r]); l->cell[r] = malloc(n + 1); l->len[r] = n;
            for(int i = 0; i < n; i++) l->cell[r][i] = m68k_r8(p + i);
            if(r < l->rows) list_draw(l);
        } } break;
    case 0x38: {                                                 /* LGetCell(data, VAR len, cell, list) */
        GList *l = list_find(pop32()); uint32_t cell = pop32(), lenp = pop32(), p = pop32();
        int r = (int16_t)(cell >> 16), max = s16(lenp), n = 0;
        if(l && r >= 0 && r < l->rows && l->cell[r]){
            n = l->len[r] < max ? l->len[r] : max;
            for(int i = 0; i < n; i++) m68k_w8(p + i, l->cell[r][i]);
        }
        m68k_w16(lenp, n); } break;
    case 0x3C: {                                                 /* LGetSelect(next, VAR cell, list) */
        GList *l = list_find(pop32()); uint32_t cp = pop32(); int next = pop16() >> 8;
        int r = s16(cp), found = l && l->sel >= 0 && (next ? l->sel >= r : l->sel == r);
        if(found){ m68k_w16(cp, l->sel); m68k_w16(cp + 2, 0); }
        retbool(found); } break;
    case 0x5C: {                                                 /* LSetSelect(set, cell, list) */
        GList *l = list_find(pop32()); uint32_t cell = pop32(); int on = pop16() >> 8;
        int r = (int16_t)(cell >> 16);
        if(l){ if(on && r >= 0 && r < l->rows) l->sel = r; else if(!on && l->sel == r) l->sel = -1; list_draw(l); } } break;
    case 0x24: {                                                 /* LDelRow(count, row, list) */
        GList *l = list_find(pop32()); int row = pops(), count = pops();
        if(l){
            if(count <= 0 || row < 0){ row = 0; count = l->rows; }
            if(row + count > l->rows) count = l->rows - row;
            if(count > 0){
                for(int i = row; i < row + count; i++) free(l->cell[i]);
                memmove(&l->cell[row], &l->cell[row + count], (MAXROWS - row - count) * sizeof l->cell[0]);
                memmove(&l->len[row], &l->len[row + count], (MAXROWS - row - count) * sizeof l->len[0]);
                memset(&l->cell[MAXROWS - count], 0, count * sizeof l->cell[0]);
                l->rows -= count; if(l->sel >= l->rows) l->sel = -1;
                list_clamp(l); list_draw(l);
            }
        } } break;
    case 0x50: { GList *l = list_find(pop32()); int dr = pops(); (void)pop16(); if(l){ l->top += dr; list_clamp(l); list_draw(l); } } break;
    case 0x10: { GList *l = list_find(pop32());
        if(l && l->sel >= 0 && (l->sel < l->top || l->sel >= l->top + list_page(l))){ l->top = l->sel; list_clamp(l); list_draw(l); } } break;
    case 0x18: {                                                 /* LClick(pt, modifiers, list) */
        GList *l = list_find(pop32()); (void)pop16(); uint32_t pt = pop32();
        retbool(l && list_click(l, (int16_t)pt, (int16_t)(pt >> 16))); } break;
    default: fprintf(stderr, "[stub] List Manager selector %02x\n", sel);
    }
}
