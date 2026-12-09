/* cdialog.inc - Dialog Manager behaviour on top of macrecomp's item model.
 *
 * dialog.c parses the DITL and holds item text and control records; it knows
 * nothing of userItem drawing routines, filter procedures, picture or icon
 * items, or typing. Everything visible happens here, drawn in the dialog's own
 * port so item rectangles and the program's drawing share local coordinates. */

#define IT_MASK 127

static int dlg_index(uint32_t d){
    for(int i = ndlg - 1; i >= 0; i--) if(dlgs[i].d == d) return i;
    return -1;
}
/* A guest Pascal call: push the arguments, run, and take a word of result. */
static int call_guest(uint32_t proc, int resultsize, int nargs, const uint32_t *arg, const int *size){
    __typeof__(M) saved = M;
    if(resultsize){ SP -= resultsize; m68k_w16(SP, 0); }
    for(int i = 0; i < nargs; i++){
        SP -= size[i];
        if(size[i] == 4) m68k_w32(SP, arg[i]); else m68k_w16(SP, arg[i]);
    }
    m68k_call(proc);
    int r = resultsize ? m68k_r8(SP) : 0;
    M = saved;
    return r;
}

/* Run something with the dialog as the port and a plain black-on-white pen. */
typedef struct { uint32_t port; uint16_t pen[8]; uint16_t font, face, mode, size; } DlgPen;
static DlgPen dlg_pen_begin(uint32_t d){
    DlgPen s; s.port = the_port(); set_port(d);
    for(int i = 0; i < 3; i++) s.pen[i] = m68k_r16(d + 52 + 2 * i);
    s.font = m68k_r16(d+68); s.face = m68k_r16(d+70); s.mode = m68k_r16(d+72); s.size = m68k_r16(d+74);
    m68k_w16(d+52, 1); m68k_w16(d+54, 1); m68k_w16(d+56, 8);
    m68k_w16(d+68, 0); m68k_w16(d+70, 0); m68k_w16(d+72, 1); m68k_w16(d+74, 0);
    return s;
}
static void dlg_pen_end(uint32_t d, DlgPen s){
    for(int i = 0; i < 3; i++) m68k_w16(d + 52 + 2 * i, s.pen[i]);
    m68k_w16(d+68, s.font); m68k_w16(d+70, s.face); m68k_w16(d+72, s.mode); m68k_w16(d+74, s.size);
    set_port(s.port);
}

static void box_shape(Rect r, int round, int verb, int black){
    Shape s = rect_shape(r); if(round){ s.kind = SH_RRECT; s.ow = s.oh = round; }
    Pat p = pat_solid(black); draw_shape(s, verb, &p);
}

/* A button, checkbox or radio button from its ControlRecord (rect, value,
 * hilite and title are read from guest memory). */
static void draw_control(uint32_t rec, int type, int pressed){
    if(!m68k_r8(rec + 16)) return;
    Rect r = rrect(rec + 8);
    int n = m68k_r8(rec + 40); uint8_t t[256];
    for(int i = 0; i < n; i++) t[i] = m68k_r8(rec + 41 + i);
    int mid = (r.top + r.bottom) / 2 + 4;
    if(type == 4){
        box_shape(r, 10, V_FILL, 0);
        box_shape(r, 10, V_FRAME, 1);
        qd_pen_to((r.left + r.right) / 2 - qd_string_width(t, n) / 2, mid);
        qd_draw_text((const char *)t, n);
        if(pressed) box_shape(r, 10, V_INVERT, 1);
    } else {
        Rect m = mkr(mid - 10, r.left + 2, mid + 2, r.left + 14);
        box_shape(r, 0, V_FILL, 0);
        Shape s = rect_shape(m); if(type == 6) s.kind = SH_OVAL;
        draw_shape(s, V_FRAME, NULL);
        if((int16_t)m68k_r16(rec + 18)){
            if(type == 6){ s.r = mkr(m.top+3, m.left+3, m.bottom-3, m.right-3); draw_shape(s, V_PAINT, NULL); }
            else { qd_pen_to(m.left, m.top); line_to(m.right-1, m.bottom-1); qd_pen_to(m.right-1, m.top); line_to(m.left, m.bottom-1); }
        }
        qd_pen_to(r.left + 18, mid);
        qd_draw_text((const char *)t, n);
        if(pressed) box_shape(m, 0, V_FRAME, 1);
    }
}

static void item_text(uint32_t h, uint8_t *out){       /* with ParamText applied */
    uint32_t sp = SP; SP -= 260; dlg_get_text_h(h, SP);
    for(int i = 0; i <= m68k_r8(SP); i++) out[i] = m68k_r8(SP + i);
    SP = sp;
}

static void draw_item(uint32_t d, int n){
    int k = dlg_index(d); if(k < 0 || n < 1 || n > 64 || dlgs[k].hidden[n-1]) return;
    int type; uint32_t h; Rect box;
    if(!dlg_get_item(d, n, &type, &h, &box)) return;
    type &= IT_MASK;
    DlgPen pen = dlg_pen_begin(d);
    if(type >= 4 && type <= 7){
        draw_control(m68k_r32(h), type, 0);
        if(n == (int16_t)m68k_r16(d + 168) && type == 4){          /* default button ring */
            Shape s = rect_shape(mkr(box.top-4, box.left-4, box.bottom+4, box.right+4)); s.kind = SH_RRECT; s.ow = s.oh = 16;
            m68k_w16(d+52, 3); m68k_w16(d+54, 3); draw_shape(s, V_FRAME, NULL); m68k_w16(d+52, 1); m68k_w16(d+54, 1);
        }
    } else if(type == 8 || type == 16){
        uint8_t t[256]; item_text(h, t);
        if(type == 16){ box_shape(mkr(box.top-3, box.left-3, box.bottom+3, box.right+3), 0, V_FILL, 0);
                        box_shape(mkr(box.top-3, box.left-3, box.bottom+3, box.right+3), 0, V_FRAME, 1); }
        qd_text_box(&box, t + 1, t[0]);
        if(getenv("MRDLG")) fprintf(stderr, "[dlg] %.*s\n", t[0], t + 1);
    } else if(type == 32 || type == 64){
        int id = (int16_t)dlgs[k].res[n-1];
        if(type == 64){ uint32_t p = mr_res_get(0x50494354u, id); if(p) draw_picture(p, box); }
        else {
            uint32_t c = mr_res_get(0x6369636Eu, id);
            if(c) plot_cicn(box, c);
        }
    } else if(type == 0 && dlgs[k].proc[n-1]){
        uint32_t a[2] = { d, (uint32_t)n }; int sz[2] = { 4, 2 };
        call_guest(dlgs[k].proc[n-1], 0, 2, a, sz);
    }
    dlg_pen_end(d, pen);
}

static void draw_dialog(uint32_t d){
    int n = dlg_count(d);
    for(int i = 1; i <= n; i++) draw_item(d, i);
}

/* The box a dialog sits in is drawn outside its content, straight to the screen. */
static void screen_fill(Rect r, int index){
    r = rsect(r, mkr(0,0,QD_H,QD_W));
    for(int y = r.top; y < r.bottom; y++) memset(M.mem + g_screen + y * QD_W + r.left, index, r.right - r.left);
}
static void draw_dialog_frame(Rect b){
    screen_fill(mkr(b.top-5, b.left-5, b.bottom+9, b.right+9), 255);     /* shadow */
    screen_fill(mkr(b.top-7, b.left-7, b.bottom+7, b.right+7), 255);     /* outer line */
    screen_fill(mkr(b.top-6, b.left-6, b.bottom+6, b.right+6), 0);
    screen_fill(mkr(b.top-4, b.left-4, b.bottom+4, b.right+4), 255);     /* inner rule */
    screen_fill(mkr(b.top-2, b.left-2, b.bottom+2, b.right+2), 0);
}

static uint32_t make_dialog(uint32_t storage, uint32_t ditlh, Rect g, uint32_t refcon, int visible){
    uint8_t *under = NULL;
    under = malloc((size_t)QD_W * QD_H); memcpy(under, M.mem + g_screen, (size_t)QD_W * QD_H);
    uint32_t w = make_window(storage, g, visible, refcon, 2);
    uint32_t arena = mr_alloc(64u * 304u);
    uint32_t ditl = ditlh ? deref(ditlh) : 0;
    dlg_new(w, ditl, arena, arena + 64u * 304u);
    if(ndlg < MAXDLG){
        dlgs[ndlg].d = w; dlgs[ndlg].under = under; dlgs[ndlg].painted = 0;
        memset(dlgs[ndlg].proc, 0, sizeof dlgs[ndlg].proc);
        memset(dlgs[ndlg].hidden, 0, sizeof dlgs[ndlg].hidden);
        memset(dlgs[ndlg].res, 0, sizeof dlgs[ndlg].res);
        if(ditl){                       /* resource ids of picture and icon items */
            uint32_t p = ditl + 2; int count = s16(ditl) + 1;
            for(int i = 0; i < count && i < 64; i++){
                int type = m68k_r8(p + 12) & IT_MASK, len = m68k_r8(p + 13);
                if(type == 32 || type == 64) dlgs[ndlg].res[i] = m68k_r16(p + 14);
                p += 14 + len + (len & 1);
            }
        }
        ndlg++;
    } else free(under);
    set_port(w);
    return w;
}
static void dispose_dialog(uint32_t d){
    int i = dlg_index(d);
    if(i >= 0){
        Rect g = win_global(d);                       /* where it ended up, plus its border */
        Rect o = rsect(mkr(g.top-10, g.left-10, g.bottom+10, g.right+10), mkr(0,0,QD_H,QD_W));
        if(dlgs[i].under) for(int y = o.top; y < o.bottom; y++)
            memcpy(M.mem + g_screen + y*QD_W + o.left, dlgs[i].under + y*QD_W + o.left, o.right - o.left);
        free(dlgs[i].under); memmove(&dlgs[i], &dlgs[i+1], (ndlg - i - 1) * sizeof dlgs[0]); ndlg--;
    }
    dlg_dispose(d);
    close_window(d);
}
static uint32_t front_dialog(void){ return ndlg ? dlgs[ndlg-1].d : 0; }

static int first_edit_item(uint32_t d){
    int n = dlg_count(d), type; uint32_t h; Rect box;
    for(int i = 1; i <= n; i++) if(dlg_get_item(d, i, &type, &h, &box) && (type & IT_MASK) == 16) return i;
    return 0;
}

/* Border, white card and items. A real Mac kept other windows' drawing out of a
 * dialog's area; here the program can redraw the canvas over it, so the whole
 * dialog is repainted after any update. */
static void paint_dialog(uint32_t d){
    int w = win_find(d); if(w >= 0) wins[w].update = 0;
    draw_dialog_frame(win_global(d));
    screen_fill(win_global(d), 0);
    draw_dialog(d);
    rgn_set(m68k_r32(d+122), mkr(0,0,0,0));
}

/* Kid Pix's print box: three buttons and eight drawn size and copy controls. */
static int is_print_box(uint32_t d){
    if(strcmp(app_build, "kidpix") || dlg_count(d) != 13) return 0;
    for(int i = 1; i <= 8; i++){
        int type; uint32_t h; Rect box;
        if(!dlg_get_item(d, i, &type, &h, &box)) return 0;
        if(i <= 3 ? type != 4 : i >= 5 && type != 0) return 0;
    }
    return 1;
}

/* A dialog that is only a message and buttons is shown as a macOS alert.
 * Returns the item chosen, or 0 if this dialog is something else. */
static int alert_for(uint32_t d){
    if(native_print_on() && native_print_has_sizes() && is_print_box(d)) return 1;            /* "Print"; sizes are in the macOS window */
    if(!native_dialogs_on("KPALERT")) return 0;
    int n = dlg_count(d), k = dlg_index(d), type, nb = 0, item[3], def = 0, cancel = -1;
    uint32_t h; Rect box;
    static char label[3][64];
    const char *labels[3];
    char text[1100] = ""; int len = 0;
    for(int i = 1; i <= n; i++){
        if(k < 0 || (i <= 64 && dlgs[k].hidden[i-1]) || !dlg_get_item(d, i, &type, &h, &box)) continue;
        int kind = type & IT_MASK;
        if(kind == 4){
            uint32_t rec = m68k_r32(h);
            if(m68k_r8(rec + 17) == 255 || !m68k_r8(rec + 16)) continue;
            if(nb == 3 || (type & 128)) return 0;
            char raw[64]; int m = m68k_r8(rec + 40); if(m > 63) m = 63;
            for(int c = 0; c < m; c++) raw[c] = (char)m68k_r8(rec + 41 + c);
            raw[m] = 0;
            if(!m) return 0;
            native_utf8(raw, label[nb], sizeof label[nb]);
            labels[nb] = label[nb]; item[nb] = i;
            if(i == (int16_t)m68k_r16(d + 168)) def = nb;
            if(!strcmp(label[nb], "Cancel")) cancel = nb;
            nb++;
        } else if(kind == 8){
            uint8_t t[256]; item_text(h, t);
            for(int c = 1; c <= t[0] && len < (int)sizeof text - 2; c++) text[len++] = t[c] == '\r' ? '\n' : (char)t[c];
            if(t[0]) text[len++] = '\n';
        } else if(!(type & 128)) return 0;          /* something to type in or click on */
    }
    while(len && (text[len-1] == '\n' || text[len-1] == ' ')) len--;
    text[len] = 0;
    if(!nb || !len) return 0;
    static char utext[3300];
    native_utf8(text, utext, sizeof utext);
    int chosen = native_alert(utext, labels, nb, def, cancel);
    plat_reset_input();
    return item[chosen];
}

/* ModalDialog(filterProc, VAR itemHit) */
static void modal_dialog(uint32_t filter, uint32_t ihp){
    uint32_t d = front_dialog(); if(!d) return;
    uint32_t sp = SP; SP -= 32; uint32_t evp = SP, hitp = SP + 20;
    set_port(d);
    int hit = alert_for(d);
    if(hit){ if(ihp) m68k_w16(ihp, hit); SP = sp; return; }
    { int k = dlg_index(d); if(k >= 0 && !dlgs[k].painted){ dlgs[k].painted = 1; paint_dialog(d); } }
    while(!hit){
        if(plat_quit_requested()){ hit = m68k_r16(d + 168); break; }
        int got = next_event(0xFFFF, evp, 1);
        int what = m68k_r16(evp); uint32_t msg = m68k_r32(evp + 2);
        if(filter){
            uint32_t a[3] = { d, evp, hitp }; int sz[3] = { 4, 4, 4 };
            m68k_w16(hitp, 0);
            if(call_guest(filter, 2, 3, a, sz)){ hit = s16(hitp); break; }
            what = m68k_r16(evp); msg = m68k_r32(evp + 2);
        }
        if(what == 6){                                         /* update */
            int w = win_find(msg); if(w >= 0) wins[w].update = 0;
            paint_dialog(d);
        } else if(!got) continue;
        else if(what == 1){                                    /* mouse down */
            Surf s; set_port(d); s = port_surf();
            int h = s16(evp + 12) + s.b.left, v = s16(evp + 10) + s.b.top;
            int n = dlg_count(d), k = dlg_index(d), type; uint32_t ih; Rect box;
            for(int i = 1; i <= n && !hit; i++){
                if(k >= 0 && dlgs[k].hidden[i-1]) continue;
                if(!dlg_get_item(d, i, &type, &ih, &box) || (type & 128) || !pt_in_rect(h, v, &box)) continue;
                int kind = type & IT_MASK;
                if(kind >= 4 && kind <= 7){                    /* track it: counts only if released inside */
                    uint32_t rec = m68k_r32(ih); if(m68k_r8(rec + 17) == 255) continue;
                    int inside = 1, shown = -1;
                    do {
                        int mh, mv; plat_get_mouse(&mh, &mv); mh += s.b.left; mv += s.b.top;
                        inside = pt_in_rect(mh, mv, &box);
                        if(inside != shown){ DlgPen p = dlg_pen_begin(d); draw_control(rec, kind, inside); dlg_pen_end(d, p); shown = inside; }
                        plat_present();
                    } while(plat_button() && !plat_quit_requested());
                    DlgPen p = dlg_pen_begin(d); draw_control(rec, kind, 0); dlg_pen_end(d, p);
                    if(inside) hit = i;
                } else hit = i;
            }
        } else if(what == 3 || what == 5){                     /* key down */
            int ch = msg & 0xFF, mods = m68k_r16(evp + 14), edit = first_edit_item(d);
            if(ch == 13 || ch == 3) hit = m68k_r16(d + 168);
            else if(ch == 27 || ((mods & 0x100) && ch == '.')) hit = dlg_count(d) >= 2 ? 2 : 1;
            else if(edit && !(mods & 0x100)){
                int type; uint32_t ih; Rect box; dlg_get_item(d, edit, &type, &ih, &box);
                uint8_t t[256]; item_text(ih, t);
                if(ch == 8){ if(t[0]) t[0]--; } else if(ch >= 32 && t[0] < 250) t[++t[0]] = ch; else continue;
                uint32_t keep = SP; SP -= 260;
                for(int i = 0; i <= t[0]; i++) m68k_w8(SP + i, t[i]);
                dlg_set_text_h(ih, SP); SP = keep;
                draw_item(d, edit); hit = edit;
            }
        }
    }
    if(ihp) m68k_w16(ihp, hit);
    SP = sp;
}

static int dialog_trap(uint16_t w){
    switch(w){
    case 0xA991: { uint32_t ihp = pop32(), filter = pop32(); modal_dialog(filter, ihp); } return 1;
    case 0xA981: draw_dialog(pop32()); return 1;
    case 0xA978: { (void)pop32(); draw_dialog(pop32()); } return 1;
    case 0xA98D: {                                              /* GetDialogItem */
        uint32_t bp = pop32(), hp = pop32(), tp = pop32(); int n = pops(); uint32_t d = pop32();
        int type = 0; uint32_t h = 0; Rect box = mkr(0,0,0,0);
        dlg_get_item(d, n, &type, &h, &box);
        int k = dlg_index(d); if(k >= 0 && n >= 1 && n <= 64 && (type & IT_MASK) == 0) h = dlgs[k].proc[n-1];
        if(tp) m68k_w16(tp, type); if(hp) m68k_w32(hp, h); if(bp) wrect(bp, box); } return 1;
    case 0xA98E: {                                              /* SetDialogItem */
        uint32_t bp = pop32(), h = pop32(); (void)pop16(); int n = pops(); uint32_t d = pop32();
        int type = 0; uint32_t old = 0; Rect box;
        int k = dlg_index(d);
        if(bp){ Rect b = rrect(bp); dlg_set_item_rect(d, n, &b); }
        if(dlg_get_item(d, n, &type, &old, &box) && k >= 0 && n >= 1 && n <= 64 && (type & IT_MASK) == 0) dlgs[k].proc[n-1] = h; } return 1;
    case 0xA827: case 0xA828: { int n = pops(); uint32_t d = pop32(); int k = dlg_index(d);
        dlg_hide_item(d, n, w == 0xA827);
        if(k >= 0 && n >= 1 && n <= 64){
            int type; uint32_t h; Rect box;
            dlgs[k].hidden[n-1] = w == 0xA827;
            if(w == 0xA828) draw_item(d, n);
            else if(dlg_get_item(d, n, &type, &h, &box)){ DlgPen p = dlg_pen_begin(d); box_shape(box, 0, V_FILL, 0); dlg_pen_end(d, p); }
        } } return 1;
    case 0xA984: { uint32_t pt = pop32(), d = pop32(); int v = (int16_t)(pt >> 16), h = (int16_t)pt;
        int n = dlg_count(d), found = -1, type; uint32_t ih; Rect box;
        for(int i = 1; i <= n && found < 0; i++) if(dlg_get_item(d, i, &type, &ih, &box) && pt_in_rect(h, v, &box)) found = i - 1;
        ret16((uint16_t)found); } return 1;
    case 0xA963: case 0xA95D: {                                 /* SetControlValue, HiliteControl */
        int val = pops(); uint32_t ch = pop32(), rec = m68k_r32(ch), owner = m68k_r32(rec + 4);
        if(w == 0xA963) m68k_w16(rec + 18, val); else m68k_w8(rec + 17, val);
        if(dlg_index(owner) >= 0){
            int n = dlg_count(owner), type; uint32_t ih; Rect box;
            for(int i = 1; i <= n; i++) if(dlg_get_item(owner, i, &type, &ih, &box) && ih == ch) draw_item(owner, i);
        } } return 1;
    case 0xA960: { uint32_t ch = pop32(); ret16(m68k_r16(m68k_r32(ch) + 18)); } return 1;
    default: return 0;
    }
}
