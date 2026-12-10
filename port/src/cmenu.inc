/* cmenu.inc - the Menu Manager: menu bar, pull-down tracking, command keys.
 * Included by cqd.c, whose drawing helpers it uses. */
#define MAXMENU 32
#define MAXITEM 64
#define ROWH    16
typedef struct { char text[64]; int on, mark, key; } MItem;
typedef struct { uint32_t h; int id, rid, on, n, x0, x1; char title[32]; MItem it[MAXITEM + 1]; } Menu;
static Menu menus[MAXMENU];
static int nmenus;
static int bar[MAXMENU], nbar;           /* indices into menus[], left to right */

static Menu *menu_of(uint32_t h){ for(int i = 0; i < nmenus; i++) if(h && menus[i].h == h) return &menus[i]; return NULL; }
static Menu *menu_id(int id){ for(int i = 0; i < nmenus; i++) if(menus[i].id == id) return &menus[i]; return NULL; }

static void read_pstr(uint32_t p, char *out, int max){
    int n = m68k_r8(p), i;
    for(i = 0; i < n && i < max - 1; i++) out[i] = (char)m68k_r8(p + 1 + i);
    out[i] = 0;
}
static MItem *item_of(Menu *m, int i){ return (m && i >= 1 && i <= m->n) ? &m->it[i] : NULL; }

/* GetMenu: the guest sees a copy of the MENU resource; we keep the parsed form. */
static uint32_t get_menu(int id){
    for(int i = 0; i < nmenus; i++) if(menus[i].rid == id && menus[i].h) return menus[i].h;
    uint32_t res = mr_res_get(0x4D454E55u, id);            /* 'MENU' */
    if(!res || nmenus >= MAXMENU) return 0;
    Menu *m = &menus[nmenus++]; memset(m, 0, sizeof *m);
    m->h = copy_res(res); m->rid = id;
    uint32_t p = deref(m->h), flags = m68k_r32(p + 10);
    m->on = flags & 1;
    m->id = (int16_t)m68k_r16(p);                /* the menu's own ID: the Spanish MENU 211 says 210 */
    p += 14; read_pstr(p, m->title, sizeof m->title); p += 1 + m68k_r8(p);
    while(m68k_r8(p) && m->n < MAXITEM){
        MItem *it = &m->it[++m->n];
        read_pstr(p, it->text, sizeof it->text); p += 1 + m68k_r8(p);
        it->key = m68k_r8(p + 1); it->mark = m68k_r8(p + 2);
        it->on = m->n > 31 || ((flags >> m->n) & 1);
        p += 4;
    }
    return m->h;
}

/* AppendMenu's data may hold several items and the metacharacters ( / ! */
static void append_items(Menu *m, uint32_t data){
    char s[256]; read_pstr(data, s, sizeof s);
    for(char *p = s; m && *p && m->n < MAXITEM; ){
        MItem *it = &m->it[++m->n]; memset(it, 0, sizeof *it); it->on = 1;
        int n = 0;
        for(; *p && *p != ';' && *p != '\r'; p++){
            if(*p == '(') it->on = 0;
            else if(*p == '/' && p[1]) it->key = (unsigned char)*++p;
            else if(*p == '!' && p[1]) it->mark = (unsigned char)*++p;
            else if((*p == '^' || *p == '<') && p[1]) p++;
            else if(n < 63) it->text[n++] = *p;
        }
        if(*p) p++;
    }
}

static void button(Rect r, const char *label, int def);
static void panel(Rect b);
static int sf_wait(int *msg, int *h, int *v);
static void box_fill(Rect r, int black){ Pat p = pat_solid(black); draw_shape(rect_shape(r), V_FILL, &p); }
static void text_at(int x, int y, const char *s){ qd_pen_to(x, y); while(*s) draw_char((unsigned char)*s++); }
static int text_w(const char *s){ int w = 0; while(*s) w += char_width((unsigned char)*s++); return w; }

static void bar_titles(int lit){
    box_fill(mkr(0, 0, 19, QD_W), 0);
    box_fill(mkr(19, 0, 20, QD_W), 1);
    int x = 14;
    for(int i = 0; i < nbar; i++){
        Menu *m = &menus[bar[i]];
        m->x0 = x - 7;
        if((unsigned char)m->title[0] == 0x14 || (unsigned char)m->title[0] == 0xF0){   /* $F0: the apple in Small Kids Mode's menu */                  /* the apple menu */
            static const uint16_t apple[12] = { 0x030, 0x060, 0x39C, 0x7FE, 0x7FC, 0xFF8, 0xFF8, 0xFFC, 0x7FE, 0x7FE, 0x3FC, 0x198 };
            for(int r = 0; r < 12; r++) for(int c = 0; c < 12; c++)
                if(apple[r] & (0x800 >> c)) m68k_w8(g_screen + (4 + r) * QD_W + x + c, 255);
            x += 12 + 14;
        } else {
            text_at(x, 14, m->title);
            x += text_w(m->title) + 14;
        }
        m->x1 = x - 7;
        if(i == lit) draw_shape(rect_shape(mkr(1, m->x0, 19, m->x1)), V_INVERT, NULL);
    }
}
static void draw_menu_bar(void){ int was = qd_port_to_screen(); bar_titles(-1); qd_port_restore(was); }

static Rect menu_box(const Menu *m){
    int w = 90;
    for(int i = 1; i <= m->n; i++){ int t = text_w(m->it[i].text) + 28 + (m->it[i].key ? 36 : 0); if(t > w) w = t; }
    int left = m->x0 + w > QD_W - 4 ? QD_W - 4 - w : m->x0;
    return mkr(19, left, 19 + m->n * ROWH + 2, left + w);
}

static void draw_dropdown(const Menu *m, Rect b, int hot){
    box_fill(mkr(b.top + 3, b.left + 3, b.bottom + 2, b.right + 2), 1);       /* shadow */
    box_fill(b, 1);
    box_fill(mkr(b.top + 1, b.left + 1, b.bottom - 1, b.right - 1), 0);
    for(int i = 1; i <= m->n; i++){
        const MItem *it = &m->it[i];
        int top = b.top + 1 + (i - 1) * ROWH, base = top + 11;
        int off = !m->on || !it->on;
        if(it->text[0] == '-'){ for(int x = b.left + 1; x < b.right - 1; x += 2) m68k_w8(g_screen + (top + ROWH / 2) * QD_W + x, 255); continue; }
        if(it->mark && it->key != 0x1B) text_at(b.left + 6, base, "*");
        text_at(b.left + 18, base, it->text);
        if(it->key == 0x1B){                                  /* has a submenu: point to it */
            for(int y = 0; y < 9; y++) for(int x = 0; x <= 4 - abs(y - 4); x++)
                m68k_w8(g_screen + (top + 3 + y) * QD_W + b.right - 14 + x, 255);
        } else if(it->key >= 32){
            static const uint8_t clover[9] = { 0x63, 0x94, 0x94, 0x7F, 0x14, 0x7F, 0x94, 0x94, 0x63 };
            static const uint8_t wide[9] = { 0x00, 0x80, 0x80, 0x00, 0x00, 0x00, 0x80, 0x80, 0x00 };
            for(int y = 0; y < 9; y++) for(int x = 0; x < 9; x++){
                int bits = (clover[y] << 1) | (wide[y] >> 7);
                if(bits & (0x100 >> x)) m68k_w8(g_screen + (top + 3 + y) * QD_W + b.right - 30 + x, 255);
            }
            char k[2] = { (char)it->key, 0 }; text_at(b.right - 18, base, k);
        }
        if(off){ for(int y = top; y < top + ROWH && y < QD_H; y++) for(int x = b.left + 1; x < b.right - 1; x++)
                    if((x + y) & 1) m68k_w8(g_screen + y * QD_W + x, 0); }
        else if(i == hot) draw_shape(rect_shape(mkr(top, b.left + 1, top + ROWH, b.right - 1)), V_INVERT, NULL);
    }
}

static int title_at(int h, int v){
    if(v < 0 || v >= 20) return -1;
    for(int i = 0; i < nbar; i++) if(h >= menus[bar[i]].x0 && h < menus[bar[i]].x1) return i;
    return -1;
}

/* Hold the button and drag, or click once to leave the menu open. */
static uint32_t menu_select(int h, int v){
    static uint8_t under[QD_W * QD_H];
    int was = qd_port_to_screen();
    memcpy(under, M.mem + g_screen, sizeof under);
    int open = title_at(h, v), hot = 0, sticky = 0, released = 0;
    int drawn_open = -2, drawn_hot = -2, drawn_sub = -2;
    Menu *sub = NULL; Rect sb = mkr(0,0,0,0); int subrow = 0, subhot = 0;
    uint32_t result = 0;
    while(open >= 0){
        int x, y; plat_get_mouse(&x, &y);
        int what, msg, eh, ev, up = 0;
        while(plat_next_event(&what, &msg, &eh, &ev)) if(what == 2){ up = 1; x = eh; y = ev; break; }
        int t = title_at(x, y);
        if(t >= 0 && t != open){ open = t; sub = NULL; }
        Menu *m = &menus[bar[open]];
        Rect b = menu_box(m);
        hot = 0; subhot = 0;
        if(sub && pt_in_rect(x, y, &sb)){                     /* in the submenu: its parent row stays lit */
            hot = subrow;
            int i = (y - sb.top - 1) / ROWH + 1;
            MItem *it = item_of(sub, i);
            if(it && it->on && it->text[0] != '-') subhot = i;
        } else {
            if(x >= b.left && x < b.right && y >= b.top + 1 && y < b.bottom - 1){
                int i = (y - b.top - 1) / ROWH + 1;
                MItem *it = item_of(m, i);
                if(it && m->on && it->on && it->text[0] != '-') hot = i;
            }
            if(hot){
                sub = m->it[hot].key == 0x1B ? menu_id(m->it[hot].mark) : NULL;
                if(sub){
                    subrow = hot; sub->x0 = 0;
                    Rect r = menu_box(sub); int w = r.right - r.left, hgt = r.bottom - r.top;
                    int left = b.right - 2 + w > QD_W - 4 ? b.left - w + 2 : b.right - 2;
                    int top = b.top + (hot - 1) * ROWH;
                    if(top + hgt > QD_H - 4) top = QD_H - 4 - hgt;
                    sb = mkr(top, left, top + hgt, left + w);
                }
            }
        }
        int subid = sub ? sub->id * 100 + subhot : -1;
        if(open != drawn_open || hot != drawn_hot || subid != drawn_sub){
            memcpy(M.mem + g_screen, under, sizeof under);
            bar_titles(open);
            draw_dropdown(m, b, hot);
            if(sub) draw_dropdown(sub, sb, subhot);
            drawn_open = open; drawn_hot = hot; drawn_sub = subid;
        }
        plat_present();
        if(up){
            if(subhot){ result = ((uint32_t)(uint16_t)sub->id << 16) | subhot; break; }
            if(hot && !sub){ result = ((uint32_t)(uint16_t)m->id << 16) | hot; break; }
            if(!sticky && !released && (t >= 0 || sub)) sticky = 1; else break;
            released = 1;
        } else if(!plat_button()) sticky = 1;
        struct timespec ts = { 0, 8000000 }; nanosleep(&ts, NULL);
    }
    memcpy(M.mem + g_screen, under, sizeof under);
    int lit = -1;
    for(int i = 0; i < nbar; i++) if(result && menus[bar[i]].id == (int16_t)(result >> 16)) lit = i;
    bar_titles(lit);
    plat_present();
    qd_port_restore(was);
    return result;
}

static uint32_t menu_key(int ch){
    for(int i = 0; i < nbar; i++){
        Menu *m = &menus[bar[i]];
        for(int k = 1; m->on && k <= m->n; k++)
            if(m->it[k].on && m->it[k].key && toupper(m->it[k].key) == toupper(ch))
                return ((uint32_t)(uint16_t)m->id << 16) | k;
    }
    return 0;
}

/* Help. The program's own window is styled TextEdit with scroll bar controls,
 * none of which the runtime has, so the disc's help text is shown here. */
static void help_viewer(int spanish){
    uint32_t res = mr_res_get(0x54455854u, 1000 + spanish);             /* 'TEXT' */
    if(!res) return;
    static uint8_t under[QD_W * QD_H];
    static struct { char s[128]; } line[600];
    int n = 0, len = mr_handle_size(res), width = 440;
    uint32_t p = deref(res);
    char cur[128] = "", word[128]; int wl = 0;
    for(int i = 0; i <= len && n < 598; i++){
        int c = i < len ? m68k_r8(p + i) : '\r';
        if(c != ' ' && c != '\r' && wl < 126){ word[wl++] = (char)c; continue; }
        word[wl] = 0; wl = 0;
        char trial[260]; snprintf(trial, sizeof trial, "%s%s%s", cur, *cur ? " " : "", word);
        if(*cur && (text_w(trial) > width || strlen(trial) > 126)){ strcpy(line[n++].s, cur); snprintf(cur, sizeof cur, "%s", word); }
        else snprintf(cur, sizeof cur, "%.127s", trial);
        if(c == '\r'){ strcpy(line[n++].s, cur); cur[0] = 0; }
    }
    int rows = 20, top = 0, max = n > rows ? n - rows : 0;
    Rect b = mkr(36, 76, 442, 564), up = mkr(414, 92, 434, 156), down = mkr(414, 164, 434, 228), ok = mkr(414, 468, 434, 548);
    int was = qd_port_to_screen();
    memcpy(under, M.mem + g_screen, sizeof under);
    show_arrow(); plat_cursor_show(1);
    for(;;){
        panel(b);
        for(int r = 0; r < rows && top + r < n; r++) text_at(96, 60 + r * 17, line[top + r].s);
        button(up, "Up", 0); button(down, "Down", 0); button(ok, "OK", 1);
        int msg, h, v, what = sf_wait(&msg, &h, &v);
        int c = what == 3 ? msg & 0xFF : 0;
        if(c == 27 || c == 13 || c == 3 || (what == 1 && pt_in_rect(h, v, &ok)) || plat_quit_requested()) break;
        if(c == 31 || (what == 1 && pt_in_rect(h, v, &down))) top += c ? 1 : rows - 1;
        if(c == 30 || (what == 1 && pt_in_rect(h, v, &up))) top -= c ? 1 : rows - 1;
        if(top > max) top = max;
        if(top < 0) top = 0;
    }
    memcpy(M.mem + g_screen, under, sizeof under);
    plat_present();
    qd_port_restore(was);
}
static uint32_t menu_help(uint32_t r){
    int id = (int16_t)(r >> 16);
    if((id == 200 || id == 201) && (r & 0xFFFF) == 2){ help_viewer(id - 200); return 0; }
    return r;
}

/* ---- the macOS menu bar (cnative.m) ---- */
static int call_guest(uint32_t proc, int resultsize, int nargs, const uint32_t *arg, const int *size);
static uint32_t native_choice;           /* chosen up there, waiting for MenuSelect */

static int native_on(void){
    static int on = -1;
    if(on < 0){ const char *d = getenv("SDL_VIDEODRIVER");
        on = getenv("KPNATIVE") ? atoi(getenv("KPNATIVE")) : !(d && !strcmp(d, "dummy")); }
    return on;
}

void cmenu_picked(uint32_t choice){
    native_choice = choice;
    plat_post_menu_click();              /* the program then calls MenuSelect */
}
void cmenu_quit(void){ plat_ask_to_quit(); }

static void native_copy(NMenu *out, int *count, const Menu *m, int nested){
    NMenu *n = &out[(*count)++];
    memset(n, 0, sizeof *n);
    snprintf(n->title, sizeof n->title, "%s", m->title);
    n->on = m->on; n->nested = nested; n->apple = (unsigned char)m->title[0] == 0x14 || (unsigned char)m->title[0] == 0xF0;   /* $F0 is Small Kids Mode's apple */
    n->n = m->n;
    for(int i = 1; i <= m->n; i++){
        NItem *it = &n->it[i - 1];
        const MItem *from = &m->it[i];
        snprintf(it->text, sizeof it->text, "%s", from->text);
        it->on = from->on; it->key = from->key == 0x1B ? 0 : from->key;
        it->mark = from->key == 0x1B ? 0 : from->mark;
        it->choice = ((uint32_t)(uint16_t)m->id << 16) | i;
        Menu *sub = from->key == 0x1B ? menu_id(from->mark) : NULL;
        if(sub && *count < MAXMENU){ it->sub = *count; native_copy(out, count, sub, 1); }
    }
}

/* Called as the program waits for events: keep the real menus up to date. */
static void native_sync(void){
    static NMenu now[MAXMENU], shown[MAXMENU];
    static int nshown;
    static uint32_t next;
    if(!native_on() || plat_ticks() < next) return;
    next = plat_ticks() + 12;
    extern const char *app_build;
    int paint = !strcmp(app_build, "kidpix"), goodies = 0;
    for(int i = 0; i < nbar; i++) if(menus[bar[i]].id == 240 || menus[bar[i]].id == 241) goodies = 1;
    if(!nbar || (paint && !goodies)) return;
    /* Kid Pix greys its items only when a menu is about to be used; its routine
     * for that is at segment 5 offset $2A70. */
    if(paint) call_guest(0x352A70, 0, 0, NULL, NULL);
    memset(now, 0, sizeof now);
    int n = 0;
    for(int i = 0; i < nbar && n < MAXMENU; i++) native_copy(now, &n, &menus[bar[i]], 0);
    if(n == nshown && !memcmp(now, shown, n * sizeof *now)) return;
    if(!nshown) plat_hide_menu_strip();
    memcpy(shown, now, n * sizeof *now); nshown = n;
    native_menu_set(now, n);
}

/* MenuSelect, when the choice was already made in the macOS menu bar */
static uint32_t native_take(void){
    uint32_t r = native_choice; native_choice = 0;
    Menu *m = menu_id((int16_t)(r >> 16));
    MItem *it = item_of(m, r & 0xFFFF);
    return it && it->on ? r : 0;
}

static int menu_trap(uint16_t w){
    switch(w){
    case 0xA937: draw_menu_bar(); return 1;
    case 0xA934: nbar = 0; return 1;
    case 0xA9C0: { int id = pops(); ret32(copy_res(mr_res_get(0x4D424152u, id))); } return 1;   /* GetNewMBar */
    case 0xA93C: { uint32_t h = pop32(); nbar = 0;                                             /* SetMenuBar */
        if(h){ uint32_t p = deref(h); int n = s16(p);
            for(int i = 0; i < n && nbar < MAXMENU; i++){
                int want = s16(p + 2 + 2 * i); get_menu(want);              /* by the resource's number: the Spanish menus are 211... */
                for(int k = 0; k < nmenus; k++) if(menus[k].rid == want){ bar[nbar++] = k; break; } } } } return 1;
    case 0xA9BF: { int id = pops(); ret32(get_menu(id)); } return 1;
    case 0xA949: { int id = pops(); Menu *m = menu_id(id); ret32(m ? m->h : 0); } return 1;
    case 0xA931: { uint32_t title = pop32(); int id = pops(); Menu *m = NULL;                  /* NewMenu */
        if(nmenus < MAXMENU){ m = &menus[nmenus++]; memset(m, 0, sizeof *m); m->id = id; m->on = 1;
            m->h = mr_new_handle(16); m68k_w16(deref(m->h), id); read_pstr(title, m->title, sizeof m->title); }
        ret32(m ? m->h : 0); } return 1;
    case 0xA935: { int before = pops(); Menu *m = menu_of(pop32());                            /* InsertMenu */
        if(m && before != -1 && nbar < MAXMENU){                    /* -1: a submenu, not part of the bar */ int i; for(i = 0; i < nbar && bar[i] != (int)(m - menus); i++);
            if(i == nbar) bar[nbar++] = (int)(m - menus); } } return 1;
    case 0xA936: { int id = pops(), n = 0; for(int i = 0; i < nbar; i++) if(menus[bar[i]].id != id) bar[n++] = bar[i]; nbar = n; } return 1;
    case 0xA933: { uint32_t data = pop32(); append_items(menu_of(pop32()), data); } return 1;
    case 0xA94D: SP += 8; return 1;                                                            /* AppendResMenu */
    case 0xA939: case 0xA93A: { int i = pops(); Menu *m = menu_of(pop32()); int on = w == 0xA939;
        if(m){ if(i == 0) m->on = on; else if(item_of(m, i)) m->it[i].on = on; } } return 1;
    case 0xA945: { int on = m68k_r8(SP) != 0; SP += 2; int i = pops(); Menu *m = menu_of(pop32());
        if(item_of(m, i)) m->it[i].mark = on ? 0x12 : 0; } return 1;
    case 0xA84F: { int ch = pop16() & 0xFF; int i = pops(); Menu *m = menu_of(pop32());       /* SetItemCmd */
        if(item_of(m, i)) m->it[i].key = ch; } return 1;
    case 0xA944: { int ch = pop16() & 0xFF; int i = pops(); Menu *m = menu_of(pop32());       /* SetItemMark */
        if(item_of(m, i)) m->it[i].mark = ch; } return 1;
    case 0xA946: { uint32_t out = pop32(); int i = pops(); Menu *m = menu_of(pop32());         /* GetItem */
        const char *s = item_of(m, i) ? m->it[i].text : ""; int n = (int)strlen(s);
        m68k_w8(out, n); for(int k = 0; k < n; k++) m68k_w8(out + 1 + k, (uint8_t)s[k]); } return 1;
    case 0xA947: { uint32_t str = pop32(); int i = pops(); Menu *m = menu_of(pop32());         /* SetItem */
        if(item_of(m, i)) read_pstr(str, m->it[i].text, sizeof m->it[i].text); } return 1;
    case 0xA950: { Menu *m = menu_of(pop32()); ret16(m ? m->n : 0); } return 1;
    case 0xA938: SP += 2; draw_menu_bar(); return 1;                                           /* HiliteMenu */
    case 0xA94C: SP += 2; return 1;
    case 0xA93D: { uint32_t pt = pop32(); ret32(menu_help(native_choice ? native_take() : menu_select((int16_t)pt, (int16_t)(pt >> 16)))); } return 1;
    case 0xA93E: { int ch = pop16() & 0xFF; uint32_t r_ = menu_key(ch); if(getenv("KPMENULOG")) fprintf(stderr, "[menukey] %c -> %d/%d\n", ch, (int)(int16_t)(r_ >> 16), (int)(r_ & 0xFFFF)); ret32(r_); } return 1;
    default: return 0;
    }
}
