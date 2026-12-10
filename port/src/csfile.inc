/* csfile.inc - Standard File (Pack3): the Save and Open dialogs.
 * Included by cqd.c, after cmenu.inc whose drawing helpers it uses. */
#define SF_ROWS 12
static int sf_dir;                         /* folder shown by the last dialog */

static void button(Rect r, const char *label, int def){
    box_fill(r, 1);
    box_fill(mkr(r.top + 1, r.left + 1, r.bottom - 1, r.right - 1), 0);
    if(def) box_fill(mkr(r.bottom, r.left + 2, r.bottom + 2, r.right + 2), 1);
    text_at((r.left + r.right - text_w(label)) / 2, r.top + 14, label);
}
static void panel(Rect b){
    box_fill(mkr(b.top + 4, b.left + 4, b.bottom + 4, b.right + 4), 1);
    box_fill(b, 1);
    box_fill(mkr(b.top + 2, b.left + 2, b.bottom - 2, b.right - 2), 0);
}
static void reply_with(uint32_t reply, int good, int dir, const char *name, const char *type){
    m68k_w8(reply, good); m68k_w8(reply + 1, 0);
    for(int i = 0; i < 4; i++) m68k_w8(reply + 2 + i, good ? (uint8_t)type[i] : 0);
    m68k_w16(reply + 6, good ? (uint16_t)fs_wd(dir) : 0);
    m68k_w16(reply + 8, 0);
    int n = good ? (int)strlen(name) : 0; if(n > 63) n = 63;
    m68k_w8(reply + 10, n);
    for(int i = 0; i < n; i++) m68k_w8(reply + 11 + i, (uint8_t)name[i]);
}
/* Wait for a click or a key. Returns the event kind (1 click, 3 key). */
static int sf_wait(int *msg, int *h, int *v){
    for(;;){
        int what, x, y;
        plat_present();
        if(plat_next_event(&what, msg, &x, &y) && (what == 1 || what == 3)){ *h = x; *v = y; return what; }
        struct timespec ts = { 0, 8000000 }; nanosleep(&ts, NULL);
    }
}

/* ---- the macOS panels ---- */
void plat_reset_input(void);
/* "/a/b/c" -> "/a/b" and "c" */
static void split_path(const char *p, char *dir, size_t n, const char **leaf){
    const char *s = strrchr(p, '/');
    snprintf(dir, n, "%.*s", s ? (int)(s - p) : 0, p);
    *leaf = s ? s + 1 : p;
}
static void mac_leaf(const char *leaf, char out[32]){
    native_macroman(leaf, out, 32);
    for(char *c = out; *c; c++) if(*c == ':') *c = '-';
}
static int same_folder(const char *a, const char *b){
    char x[PATH_MAX], y[PATH_MAX];
    return realpath(a, x) && realpath(b, y) && !strcmp(x, y);
}
/* The disc's files live under numbers, so the Open panel gets a browsable copy
 * (APFS clones, which take no room) of those with the wanted types. */
static int type_wanted(const char *type, int ntypes, uint32_t typelist){
    for(int t = 0; t < ntypes; t++){
        uint32_t v = m68k_r32(typelist + 4 * t);
        if((uint8_t)type[0] == v >> 24 && (uint8_t)type[1] == ((v >> 16) & 255) &&
           (uint8_t)type[2] == ((v >> 8) & 255) && (uint8_t)type[3] == (v & 255)) return 1;
    }
    return ntypes < 0;
}
static int mirror(int dir, const char *to, int ntypes, uint32_t typelist){
    char name[64], type[5], u[200], path[1200]; int isdir, id, made = 0;
    for(int i = 1; fs_list(dir, i, name, type, &isdir, &id); i++){
        if(id == fs_user_dir() && isdir) continue;
        if(!strcmp(name, "Elsewhere") || strchr(name, '\r')) continue;
        native_utf8(name, u, sizeof u);
        for(char *c = u; *c; c++) if(*c == '/') *c = ':';
        snprintf(path, sizeof path, "%s/%s", to, u);
        if(isdir){
            int fresh = mkdir(path, 0755) == 0;
            if(mirror(id, path, ntypes, typelist)) made = 1;
            else if(fresh) rmdir(path);                          /* nothing of this kind inside */
        } else if(type_wanted(type, ntypes, typelist)){
            const char *from = fs_data_of(dir, name);
            if(!from) continue;
            if(clonefile(from, path, 0) && errno != EEXIST){ char full[PATH_MAX]; if(realpath(from, full)) symlink(full, path); }
            made = 1;
        }
    }
    return made;
}
static int looks_like_pict(const char *path){
    FILE *f = fopen(path, "rb"); if(!f) return 0;
    uint8_t b[528]; size_t n = fread(b, 1, sizeof b, f); fclose(f);
    if(n < 528) return 0;
    const uint8_t *v = b + 512 + 10;
    return (v[0] == 0x00 && v[1] == 0x11 && v[2] == 0x02) || (v[0] == 0x11 && v[1] == 0x01);
}
/* Find the file a panel returned: the folder's dirID, its Mac name and type. 0 = can't. */
static int opened(const char *path, const char *farm, int ntypes, uint32_t typelist, char name[64], char type[5]){
    char dir[1100], rfarm[PATH_MAX], rdir[PATH_MAX]; const char *leaf;
    split_path(path, dir, sizeof dir, &leaf);
    int isdir, id, n = 0;
    if(realpath(farm, rfarm) && realpath(dir, rdir) && !strncmp(rdir, rfarm, strlen(rfarm))){      /* a disc file */
        n = fsRootDirID;
        char rel[PATH_MAX]; snprintf(rel, sizeof rel, "%s/%s", rdir + strlen(rfarm), leaf);
        char *save, *part = strtok_r(rel, "/", &save);
        while(part){
            char *next = strtok_r(NULL, "/", &save);
            char want[64]; native_macroman(part, want, sizeof want);
            for(char *c = want; *c; c++) if(*c == ':') *c = '/';
            int found = 0;
            for(int i = 1; !found && fs_list(n, i, name, type, &isdir, &id); i++)
                if(!strcmp(name, want) && !!isdir == (next != NULL)) found = 1;
            if(!found) return 0;
            if(next) n = id;
            part = next;
        }
        return n;
    }
    if(same_folder(dir, fs_save_dir())){                                                          /* one of the user's */
        for(int i = 1; fs_list(fs_user_dir(), i, name, type, &isdir, &id); i++)
            if(!isdir && !strcmp(name, leaf)) return fs_user_dir();
    }
    char mac[32]; mac_leaf(leaf, mac);                                                            /* anywhere else */
    if(!type_wanted("PICT", ntypes, typelist) || !looks_like_pict(path)) return 0;
    int host = fs_host_target(dir, mac, leaf); if(!host) return 0;
    snprintf(name, 64, "%s", mac); snprintf(type, 5, "PICT");
    return host;
}
/* Show the Open panel. Returns 1 with the choice written to the reply. */
static void panel_open(int ntypes, uint32_t typelist, uint32_t reply, const char *start){
    char farm[1100], key[64] = "all";
    if(ntypes > 0){ int k = 0; for(int t = 0; t < ntypes && t < 4; t++) for(int i = 0; i < 4; i++){
        int c = m68k_r8(typelist + 4 * t + i); key[k++] = (c > 32 && c < 127 && c != '/') ? (char)c : '_'; } key[k] = 0; }
    mkdir("work/panel", 0755);
    snprintf(farm, sizeof farm, "work/panel/%s", key);
    mkdir(farm, 0755);
    mirror(fsRootDirID, farm, ntypes, typelist);
    char full[PATH_MAX], mine[PATH_MAX];
    if(!realpath(farm, full)) snprintf(full, sizeof full, "%s", farm);
    if(!realpath(fs_save_dir(), mine)) snprintf(mine, sizeof mine, "%s", fs_save_dir());

    static char paths[8][1200], names[8][200];
    const char *pn[8], *pp[8]; int np = 0;
    if(type_wanted("PICT", ntypes, typelist)){ pn[np] = "My Pictures"; pp[np] = mine; np++; }
    DIR *d = opendir(full);
    for(struct dirent *e; d && np < 8 && (e = readdir(d)); ){
        if(e->d_name[0] == '.') continue;
        snprintf(paths[np], sizeof paths[np], "%s/%s", full, e->d_name);
        struct stat st; if(stat(paths[np], &st) || !S_ISDIR(st.st_mode)) continue;
        snprintf(names[np], sizeof names[np], "%s", e->d_name);
        pn[np] = names[np]; pp[np] = paths[np]; np++;
    }
    if(d) closedir(d);

    static char last[2][1100];                                   /* where each kind of panel was left */
    int movies = start != NULL;
    char from[1200];
    if(last[movies][0]) snprintf(from, sizeof from, "%s", last[movies]);
    else if(movies) snprintf(from, sizeof from, "%s/%s", full, start);
    else {
        snprintf(from, sizeof from, "%s", mine);
        int any = 0; DIR *md = opendir(mine);                      /* nothing of the user's yet: start at the disc's */
        for(struct dirent *e; md && (e = readdir(md)); ) if(e->d_name[0] != '.'){ any = 1; break; }
        if(md) closedir(md);
        if(!any){
            char demo[1300]; snprintf(demo, sizeof demo, "%s/DEMO Slide Shows", full);
            struct stat st;
            snprintf(from, sizeof from, "%s", type_wanted("KpSi", ntypes, typelist) && !stat(demo, &st) ? demo : full);
        }
    }

    char got[1100], name[64] = "", type[5] = "";
    for(;;){
        int picked = native_open_panel(from, pn, pp, np, got, sizeof got);
        fprintf(stderr, "[panel] returned %d \"%s\"\n", picked, picked ? got : "");
        if(!picked){ reply_with(reply, 0, fs_user_dir(), "", "\0\0\0\0"); break; }
        const char *leaf; split_path(got, from, sizeof from, &leaf);
        snprintf(last[movies], sizeof last[movies], "%s", from);
        int dir = opened(got, full, ntypes, typelist, name, type);
        if(dir){ sf_dir = dir; reply_with(reply, 1, dir, name, type); break; }
        const char *ok[1] = { "OK" };
        native_alert("Kid Pix can’t open that file.", ok, 1, 0, -1);
        if(getenv("KPPANEL")){ reply_with(reply, 0, fs_user_dir(), "", "\0\0\0\0"); break; }
    }
    plat_reset_input();
}
static void panel_save(uint32_t prompt, uint32_t orig, uint32_t reply){
    char title[128] = "Save as:", name[64] = "", utitle[300], uname[200], got[1100], mine[PATH_MAX];
    if(prompt) read_pstr(prompt, title, sizeof title);
    if(orig) read_pstr(orig, name, 32);
    native_utf8(title, utitle, sizeof utitle);
    native_utf8(name, uname, sizeof uname);
    if(!realpath(fs_save_dir(), mine)) snprintf(mine, sizeof mine, "%s", fs_save_dir());
    int dir = 0; char mac[32] = "";
    if(native_save_panel(utitle, uname, mine, got, sizeof got)){
        char folder[1100]; const char *leaf;
        split_path(got, folder, sizeof folder, &leaf);
        mac_leaf(leaf, mac);
        if(strstr(folder, "/work/panel")) snprintf(folder, sizeof folder, "%s", mine);   /* not into the disc's copies */
        int plain = !strcmp(mac, leaf);
        for(const char *c = leaf; *c; c++) if((unsigned char)*c >= 127) plain = 0;
        dir = plain && same_folder(folder, mine) ? fs_user_dir() : fs_host_target(folder, mac, leaf);
    }
    reply_with(reply, dir != 0, dir ? dir : fs_user_dir(), mac, "PICT");
    plat_reset_input();
}

static void sf_put(uint32_t prompt, uint32_t orig, uint32_t reply){
    char title[128] = "Save as:", name[64] = "";
    if(prompt) read_pstr(prompt, title, sizeof title);
    if(orig) read_pstr(orig, name, 32);
    Rect b = mkr(150, 150, 270, 490), field = mkr(184, 166, 206, 474),
         cancel = mkr(226, 290, 246, 374), save = mkr(226, 390, 246, 474);
    int dir = fs_user_dir(), fresh = 1, ok = 0;
    for(;;){
        panel(b);
        text_at(166, 174, title);
        box_fill(field, 1);
        box_fill(mkr(field.top + 1, field.left + 1, field.bottom - 1, field.right - 1), 0);
        text_at(172, 199, name);
        int caret = 173 + text_w(name);
        box_fill(mkr(188, caret, 202, caret + 1), 1);
        int exists = fs_exists(dir, name);
        if(exists) text_at(166, 220, "A picture with this name exists.");
        button(cancel, "Cancel", 0);
        button(save, exists ? "Replace" : "Save", 1);
        int msg, h, v, what = sf_wait(&msg, &h, &v);
        if(what == 1){
            if(pt_in_rect(h, v, &cancel)) break;
            if(pt_in_rect(h, v, &save) && name[0]){ ok = 1; break; }
            continue;
        }
        int c = msg & 0xFF, n = (int)strlen(name);
        if(c == 27) break;
        if((c == 13 || c == 3) && n){ ok = 1; break; }
        if(c == 8){ if(n) name[n - 1] = 0; }
        else if(c >= 32 && c < 127 && c != ':' && c != '/' && !(plat_key_modifiers() & 0x100)){
            if(fresh){ n = 0; }                        /* typing replaces the suggested name */
            if(n < 31){ name[n] = (char)c; name[n + 1] = 0; }
        }
        fresh = 0;
    }
    reply_with(reply, ok, dir, name, "PICT");
}

/* Does a folder hold a file of a wanted type (or, with folders=1, any folder)? */
static int sf_has(int dir, int ntypes, uint32_t typelist, int folders){
    int id, isdir; char nm[64], ty[5];
    for(int i = 1; fs_list(dir, i, nm, ty, &isdir, &id); i++){
        if(isdir){ if(folders) return 1; continue; }
        for(int t = 0; t < ntypes; t++) if(type_wanted(ty, 1, typelist + 4 * t)) return 1;
    }
    return 0;
}

static void sf_get(int ntypes, uint32_t typelist, uint32_t reply){
    if(!sf_dir) sf_dir = fs_user_dir();
    if(ntypes > 0 && !sf_has(sf_dir, ntypes, typelist, 1)){   /* nothing to open where it was last: go where something is */
        int id, isdir; char nm[64], ty[5];
        sf_dir = sf_has(fs_user_dir(), ntypes, typelist, 0) ? fs_user_dir() : fsRootDirID;
        if(sf_dir == fsRootDirID && type_wanted("KpSi", ntypes, typelist))
            for(int i = 1; fs_list(fsRootDirID, i, nm, ty, &isdir, &id); i++)
                if(isdir && !strcmp(nm, "DEMO Slide Shows")) sf_dir = id;
    }
    Rect b = mkr(70, 160, 390, 480), up = mkr(86, 400, 106, 464), list = mkr(112, 176, 112 + SF_ROWS * 18 + 2, 464),
         cancel = mkr(352, 280, 372, 364), open = mkr(352, 380, 372, 464),
         prev = mkr(352, 176, 372, 208), next = mkr(352, 216, 372, 248);
    int top = 0, sel = -1, ok = 0, id, isdir;
    char name[64] = "", type[5] = "";
    struct { char name[64], type[5]; int isdir, id; } e[256];
    for(;;){
        int n = 0;
        for(int i = 1; n < 256 && fs_list(sf_dir, i, name, type, &isdir, &id); i++){
            int want = isdir || ntypes < 0;
            for(int t = 0; t < ntypes && !want; t++){
                uint32_t v = m68k_r32(typelist + 4 * t);
                want = (uint8_t)type[0] == v >> 24 && (uint8_t)type[1] == ((v >> 16) & 255) &&
                       (uint8_t)type[2] == ((v >> 8) & 255) && (uint8_t)type[3] == (v & 255);
            }
            if(!want) continue;
            snprintf(e[n].name, 64, "%s", name); snprintf(e[n].type, 5, "%s", type); e[n].isdir = isdir; e[n].id = id; n++;
        }
        panel(b);
        char where[64]; fs_dir_name(sf_dir, where);
        text_at(176, 100, where);
        if(sf_dir != fsRootDirID) button(up, "Up", 0);
        box_fill(list, 1);
        box_fill(mkr(list.top + 1, list.left + 1, list.bottom - 1, list.right - 1), 0);
        for(int r = 0; r < SF_ROWS && top + r < n; r++){
            char line[80]; snprintf(line, sizeof line, "%s%s", e[top + r].name, e[top + r].isdir ? "  >" : "");
            text_at(184, list.top + 13 + r * 18, line);
            if(top + r == sel) draw_shape(rect_shape(mkr(list.top + 1 + r * 18, list.left + 1, list.top + 19 + r * 18, list.right - 1)), V_INVERT, NULL);
        }
        if(!n) text_at(184, list.top + 13, sf_dir == fs_user_dir() ? "(no pictures yet)" : "(nothing here)");
        if(n > SF_ROWS){ button(prev, "<", 0); button(next, ">", 0); }
        button(cancel, "Cancel", 0);
        button(open, "Open", 1);
        int msg, h, v, what = sf_wait(&msg, &h, &v);
        int act = 0;                                       /* 1 = open the selection */
        if(what == 3){
            int c = msg & 0xFF;
            if(c == 27) break;
            if(c == 13 || c == 3) act = 1;
            if(c == 30 && sel > 0) sel--;
            if(c == 31 && sel < n - 1) sel++;
            if(sel >= 0 && sel < top) top = sel;
            if(sel >= top + SF_ROWS) top = sel - SF_ROWS + 1;
        } else if(pt_in_rect(h, v, &cancel)) break;
        else if(pt_in_rect(h, v, &open)) act = 1;
        else if(pt_in_rect(h, v, &up) && sf_dir != fsRootDirID){ sf_dir = fs_parent(sf_dir); sel = -1; top = 0; }
        else if(n > SF_ROWS && pt_in_rect(h, v, &prev)){ top -= SF_ROWS; if(top < 0) top = 0; }
        else if(n > SF_ROWS && pt_in_rect(h, v, &next)){ if(top + SF_ROWS < n) top += SF_ROWS; }
        else if(pt_in_rect(h, v, &list)){
            int i = top + (v - list.top - 1) / 18;
            if(i >= 0 && i < n){ if(i == sel || e[i].isdir) act = 1; sel = i; }   /* second click opens */
        }
        if(act && sel >= 0 && sel < n){
            if(e[sel].isdir){ sf_dir = e[sel].id; sel = -1; top = 0; }
            else { snprintf(name, sizeof name, "%s", e[sel].name); snprintf(type, sizeof type, "%s", e[sel].type); ok = 1; break; }
        }
    }
    reply_with(reply, ok, sf_dir, name, type);
}

/* SFPGetFilePreview (QuickTime): our Open dialog, starting in the Movies folder.
 * The caller then reads the folder from SFSaveDisk and CurDirStore. */
static void movie_file_dialog(void){
    int sel = M.d[0] & 0xFFFF;
    if(sel != 0x42){ fprintf(stderr, "[stub] image compression selector %x\n", sel); return; }
    SP += 6; uint32_t reply = pop32(); SP += 4; uint32_t types = pop32(); int ntypes = pops(); SP += 12;
    static uint8_t under[QD_W * QD_H];
    static int mov_dir;
    if(!mov_dir) mov_dir = fs_mkdir(fsRootDirID, "Movies");
    if(native_dialogs_on("KPPANEL")){
        int was_dir = sf_dir; sf_dir = mov_dir;
        panel_open(ntypes, types, reply, "Movies");
        mov_dir = sf_dir; sf_dir = was_dir;
        m68k_w16(0x214, 1); m68k_w32(0x398, mov_dir);
        return;
    }
    int keep = sf_dir; sf_dir = mov_dir;
    int was = qd_port_to_screen();
    memcpy(under, M.mem + g_screen, sizeof under);
    show_arrow();
    plat_cursor_show(1);
    sf_get(ntypes, types, reply);
    memcpy(M.mem + g_screen, under, sizeof under);
    plat_present();
    qd_port_restore(was);
    mov_dir = sf_dir; sf_dir = keep;
    m68k_w16(0x214, 1); m68k_w32(0x398, mov_dir);
}

static void standard_file(void){
    static uint8_t under[QD_W * QD_H];
    int sel = pops();
    uint32_t reply = 0, prompt = 0, orig = 0, types = 0; int ntypes = -1;
    if(sel == 1 || sel == 3){                       /* S(F)PutFile */
        if(sel == 3) SP += 6;                       /* filterProc, dlgID */
        reply = pop32(); SP += 4; orig = pop32(); prompt = pop32(); SP += 4;
    } else if(sel == 2 || sel == 4){                /* S(F)GetFile */
        if(sel == 4) SP += 6;
        reply = pop32(); SP += 4; types = pop32(); ntypes = pops(); SP += 12;
    } else { fprintf(stderr, "[stub] Pack3 %d\n", sel); return; }
    if(getenv("KPFILES")){
        fprintf(stderr, "[sf] sel %d ntypes %d:", sel, ntypes);
        for(int t = 0; t < ntypes && t < 8; t++) fprintf(stderr, " %.4s", (char[4]){(char)(m68k_r32(types+4*t)>>24),(char)(m68k_r32(types+4*t)>>16),(char)(m68k_r32(types+4*t)>>8),(char)m68k_r32(types+4*t)});
        fprintf(stderr, "\n");
    }
    if(native_dialogs_on("KPPANEL")){
        if(sel & 1) panel_save(prompt, orig, reply); else panel_open(ntypes, types, reply, NULL);
        return;
    }
    int was = qd_port_to_screen();
    memcpy(under, M.mem + g_screen, sizeof under);
    show_arrow();
    plat_cursor_show(1);
    if(sel & 1) sf_put(prompt, orig, reply); else sf_get(ntypes, types, reply);
    memcpy(M.mem + g_screen, under, sizeof under);
    plat_present();
    qd_port_restore(was);
}
