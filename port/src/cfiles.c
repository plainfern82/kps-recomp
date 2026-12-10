/* cfiles.c - File Manager with folders and writing. Replaces macrecomp's files.c
 * (flat and read-only) behind the same fs_* interface.
 *
 * One volume (vRefNum -1) whose root is dirID 2. Files extracted from the disc
 * are never modified: the first write to one makes a private copy. New files go
 * in the user's save folder.
 *
 * KPFILES=1 logs opens, listings and writes. */
#include "macrecomp/m68k.h"
#include "macrecomp/toolbox.h"
#include "cfiles.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { noErr = 0, dskFulErr = -34, eofErr = -39, fnfErr = -43, dupFNErr = -48,
       paramErr = -50, rfNumErr = -51 };

/* ParamBlockRec / HFileInfo / DirInfo offsets */
enum { pbResult = 16, pbName = 18, pbVRef = 22, pbRefNum = 24, pbDirIndex = 28, pbMisc = 28,
       pbAttrib = 30, pbFinder = 32, pbBuffer = 32, pbReqCount = 36, pbActCount = 40,
       pbPosMode = 44, pbPosOffset = 46, pbDirID = 48, pbNmFls = 52, pbLgLen = 54,
       pbPyLen = 58, pbRLgLen = 64, pbRPyLen = 68, pbParID = 100 };

#define MAXENT  1024
#define MAXOPEN 64
#define MAXWD   32
#define VREF    (-1)
#define WDBASE  (-32000)

typedef struct {
    int used, isdir, parent;            /* parent dirID */
    int id;                             /* dirID or file number */
    char name[64], type[5], creator[5];
    char path[2][600];                  /* host file for data / resource fork */
    uint32_t len[2];
    int mine;                           /* forks may be written in place */
    int resloaded;
} Ent;

void res_drop_file(int file);
int  res_next(int file, int *pos, char type[5], int *id, const uint8_t **data, int *len, const uint8_t **name, int *namelen);
static Ent ent[MAXENT];
static int nent, next_id = 16;
static struct { int used, ei, fork; uint32_t pos; } of[MAXOPEN];
static int wd[MAXWD];                   /* working directory -> dirID */
static int cur_dir;                     /* set by SetVol / HSetVol */
static char save_dir[512], cow_dir[512];
static int user_dir = fsRootDirID;

static int logging(void){ static int on = -1; if(on < 0) on = getenv("KPFILES") != NULL; return on; }

static int same_name(const char *a, const char *b){
    while(*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) a++, b++;
    return !*a && !*b;
}

static Ent *new_ent(const char *name, int parent){
    for(int i = 0; i < nent; i++) if(!ent[i].used){ memset(&ent[i], 0, sizeof ent[i]); goto got; }
    if(nent >= MAXENT) return NULL;
    nent++;
got:
    for(Ent *e = ent; e < ent + nent; e++) if(!e->used){
        e->used = 1; e->parent = parent; e->id = next_id++;
        snprintf(e->name, sizeof e->name, "%.63s", name);
        return e;
    }
    return NULL;
}

static Ent *child(int dir, const char *name){
    for(Ent *e = ent; e < ent + nent; e++)
        if(e->used && e->parent == dir && same_name(e->name, name)) return e;
    return NULL;
}

int fs_mkdir(int parent, const char *name){
    Ent *e = child(parent, name);
    if(e && e->isdir) return e->id;
    e = new_ent(name, parent);
    if(!e) return parent;
    e->isdir = 1;
    return e->id;
}

void fs_add_in(int dir, const char *name, const char *type, const char *creator,
               const char *dpath, uint32_t dlen, const char *rpath, uint32_t rlen){
    Ent *e = new_ent(name, dir);
    if(!e) return;
    snprintf(e->type, sizeof e->type, "%.4s", type ? type : "");
    snprintf(e->creator, sizeof e->creator, "%.4s", creator ? creator : "");
    if(dpath) snprintf(e->path[0], sizeof e->path[0], "%s", dpath);
    if(rpath) snprintf(e->path[1], sizeof e->path[1], "%s", rpath);
    e->len[0] = dlen; e->len[1] = rlen;
    /* a private copy made by an earlier run takes the original's place */
    for(int f = 0; f < 2; f++){
        char p[600]; struct stat st;
        const char *src = e->path[f];
        const char *base = strrchr(src, '/');
        if(!*src || !base || !*cow_dir) continue;
        snprintf(p, sizeof p, "%s/%s", cow_dir, base + 1);
        if(stat(p, &st) == 0){ snprintf(e->path[f], sizeof e->path[f], "%s", p); e->len[f] = (uint32_t)st.st_size; e->mine = 1; }
    }
}

void fs_add(const char *name, const char *type, const char *creator,
            const char *dpath, uint32_t dlen, const char *rpath, uint32_t rlen){
    fs_add_in(fsRootDirID, name, type, creator, dpath, dlen, rpath, rlen);
}

/* A file the Toolbox itself provides (the clipboard): add it or update it. */
void fs_set_file(const char *name, const char *dpath, uint32_t dlen){
    Ent *e = child(fsRootDirID, name);
    if(!e){ fs_add(name, "CLIP", "MACS", dpath, dlen, NULL, 0); e = child(fsRootDirID, name); }
    if(e){ snprintf(e->path[0], sizeof e->path[0], "%s", dpath); e->len[0] = dlen; }
}

/* ---- folders elsewhere, picked in a macOS panel ----
 * Each pick is one virtual folder holding one file: its Mac name (short, Mac Roman)
 * stands for the real name. Resources go in the file's own resource fork. */
#define MAXHOST 32
#ifdef _WIN32
#define FORK ":rsrc"                     /* an NTFS stream stands in for the resource fork */
#else
#define FORK "/..namedfork/rsrc"
#endif
static struct { int dir; char host[512], mac[32], leaf[256]; } hosts[MAXHOST];
static int nhost;
static int host_of(int dir){ for(int i = 0; i < nhost; i++) if(hosts[i].dir == dir) return i; return -1; }
static int path_in(int dir, const char *name, int fork, char *out, size_t n){
    int i = host_of(dir); if(i < 0) return 0;
    snprintf(out, n, "%s/%s%s", hosts[i].host, same_name(name, hosts[i].mac) ? hosts[i].leaf : name, fork ? FORK : "");
    return 1;
}
const char *fs_save_dir(void){ return save_dir; }
const char *fs_data_of(int dir, const char *name){
    Ent *e = child(dir, name);
    return e && !e->isdir && e->path[0][0] ? e->path[0] : NULL;
}
int fs_host_target(const char *hostdir, const char *mac, const char *leaf){
    if(strlen(hostdir) + strlen(leaf) > 560) return 0;
    int i = 0;
    while(i < nhost && !(!strcmp(hosts[i].host, hostdir) && !strcmp(hosts[i].leaf, leaf))) i++;
    if(i == nhost){
        if(nhost == MAXHOST) return 0;
        char label[16]; snprintf(label, sizeof label, "h%d", nhost);
        hosts[i].dir = fs_mkdir(fs_mkdir(fsRootDirID, "Elsewhere"), label);
        snprintf(hosts[i].host, sizeof hosts[i].host, "%s", hostdir);
        snprintf(hosts[i].leaf, sizeof hosts[i].leaf, "%s", leaf);
        snprintf(hosts[i].mac, sizeof hosts[i].mac, "%s", mac);
        nhost++;
    }
    char p[600]; struct stat st;
    path_in(hosts[i].dir, hosts[i].mac, 0, p, sizeof p);
    Ent *e = child(hosts[i].dir, hosts[i].mac);
    if(stat(p, &st)){ if(e) e->used = 0; return hosts[i].dir; }
    if(!e){
        e = new_ent(hosts[i].mac, hosts[i].dir); if(!e) return 0;
        snprintf(e->type, sizeof e->type, "PICT"); snprintf(e->creator, sizeof e->creator, "KDPX");
    }
    snprintf(e->path[0], sizeof e->path[0], "%s", p); e->len[0] = (uint32_t)st.st_size; e->mine = 1;
    path_in(hosts[i].dir, hosts[i].mac, 1, p, sizeof p);
    if(!stat(p, &st) && st.st_size){ snprintf(e->path[1], sizeof e->path[1], "%s", p); e->len[1] = (uint32_t)st.st_size; }
    else { e->path[1][0] = 0; e->len[1] = 0; }
    return hosts[i].dir;
}

/* ---- the save folder ---- */
static void host_name(const char *mac, char *out, size_t n){
    snprintf(out, n, "%s/%s", save_dir, mac);
    for(char *p = out + strlen(save_dir) + 1; *p; p++) if(*p == '/' || *p == '\r') *p = '-';
}

static void save_types(void){
    char p[600]; snprintf(p, sizeof p, "%s/.types", save_dir);
    FILE *f = fopen(p, "wb"); if(!f) return;
    for(Ent *e = ent; e < ent + nent; e++)
        if(e->used && !e->isdir && e->parent == user_dir && e->mine)
            fprintf(f, "%s\t%s\t%s\n", e->name, e->type, e->creator);
    fclose(f);
}

void fs_user_folder(const char *host, const char *cow){
    snprintf(save_dir, sizeof save_dir, "%s", host);
    snprintf(cow_dir, sizeof cow_dir, "%s", cow);
    mkdir(save_dir, 0755); mkdir(cow_dir, 0755);
    user_dir = fs_mkdir(fsRootDirID, "My Pictures");
    DIR *d = opendir(save_dir); if(!d) return;
    char types[600]; snprintf(types, sizeof types, "%s/.types", save_dir);
    for(struct dirent *de; (de = readdir(d)); ){
        char p[1100]; struct stat st;
        if(de->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", save_dir, de->d_name);
        if(stat(p, &st) || !S_ISREG(st.st_mode)) continue;
        char type[8] = "PICT", creator[8] = "KDPX", line[200];
        FILE *t = fopen(types, "rb");
        while(t && fgets(line, sizeof line, t)){
            char *tab = strchr(line, '\t'); if(!tab) continue;
            *tab = 0;
            if(same_name(line, de->d_name)){ snprintf(type, 5, "%.4s", tab + 1); snprintf(creator, 5, "%.4s", tab + 6); }
        }
        if(t) fclose(t);
        Ent *e = new_ent(de->d_name, user_dir); if(!e) break;
        snprintf(e->type, sizeof e->type, "%s", type); snprintf(e->creator, sizeof e->creator, "%s", creator);
        snprintf(e->path[0], sizeof e->path[0], "%s", p); e->len[0] = (uint32_t)st.st_size; e->mine = 1;
        snprintf(p, sizeof p, "%s/.rsrc/%s", save_dir, de->d_name);
        if(!stat(p, &st)){ snprintf(e->path[1], sizeof e->path[1], "%s", p); e->len[1] = (uint32_t)st.st_size; }
    }
    closedir(d);
}
int fs_user_dir(void){ return user_dir; }

/* ---- names ---- */
static void get_pstr(uint32_t p, char *out, int max){
    int n = p ? (int)m68k_r8(p) : 0;
    if(n > max - 1) n = max - 1;
    for(int i = 0; i < n; i++) out[i] = (char)m68k_r8(p + 1 + i);
    out[n] = 0;
}
static void put_pstr(uint32_t p, const char *s){
    if(!p) return;
    int n = (int)strlen(s); if(n > 31) n = 31;
    m68k_w8(p, (uint32_t)n);
    for(int i = 0; i < n; i++) m68k_w8(p + 1 + i, (uint8_t)s[i]);
}

/* The directory a (vRefNum, dirID) pair names; 0 = "wherever it is". */
static int which_dir(int vref, uint32_t dirid){
    if(dirid) return (int)dirid;
    if(vref <= WDBASE + MAXWD && vref >= WDBASE && wd[vref - WDBASE]) return wd[vref - WDBASE];
    return vref == 0 ? cur_dir : 0;
}

/* "Name", ":Folder:Name" (relative) or "Volume:Folder:Name". A bare name that is
 * not in the given directory is looked for everywhere, since this volume's
 * layout need not match what the Studio's installer would have made. */
static Ent *lookup(int dir, const char *path){
    if(!*path) return NULL;
    if(strchr(path, ':')){
        /* A relative path is tried from the given folder, then from the disc's root: the programs
         * live in /Source but ask for ":Sounds:..." as if their folder were the top. */
        for(int pass = 0; pass < 2; pass++){
            if(pass && !(path[0] == ':' && dir && dir != fsRootDirID)) break;
            char buf[256]; snprintf(buf, sizeof buf, "%s", path);
            int d = (buf[0] == ':' && dir && !pass) ? dir : fsRootDirID;
            char *p = buf; Ent *e = NULL; int ok = 1;
            if(*p != ':'){ p = strchr(p, ':'); }             /* skip the volume name */
            for(char *tok = p ? strtok(p, ":") : NULL; tok; tok = strtok(NULL, ":")){
                e = child(d, tok); if(!e){ ok = 0; break; }
                d = e->id;
            }
            if(ok && e) return e;
        }
        return NULL;
    }
    Ent *e = dir ? child(dir, path) : NULL;
    if(e) return e;
    for(e = ent; e < ent + nent; e++) if(e->used && !e->isdir && same_name(e->name, path)) return e;
    return NULL;
}

static Ent *dir_ent(int id){
    for(Ent *e = ent; e < ent + nent; e++) if(e->used && e->isdir && e->id == id) return e;
    return NULL;
}

static int by_name(const void *a, const void *b){
    const char *x = (*(Ent *const *)a)->name, *y = (*(Ent *const *)b)->name;
    while(*x && tolower((unsigned char)*x) == tolower((unsigned char)*y)) x++, y++;
    return tolower((unsigned char)*x) - tolower((unsigned char)*y);
}
/* The index'th (from 1) entry of a directory, in HFS name order. */
static Ent *nth(int dir, int index, int want_dirs){
    static Ent *list[MAXENT]; int n = 0;
    for(Ent *e = ent; e < ent + nent; e++)
        if(e->used && e->parent == dir && (want_dirs || !e->isdir)) list[n++] = e;
    qsort(list, n, sizeof *list, by_name);
    return index >= 1 && index <= n ? list[index - 1] : NULL;
}

static int done(uint32_t pb, int err){
    m68k_w16(pb + pbResult, (uint16_t)err);
    M.d[0] = (uint32_t)err;
    return err;
}
static void four(uint32_t p, const char *s){
    int end = 0;
    for(int i = 0; i < 4; i++){ if(!s[i]) end = 1; m68k_w8(p + i, end ? ' ' : (uint8_t)s[i]); }
}

static void file_info(uint32_t pb, const Ent *e){
    m68k_w8(pb + pbAttrib, 0);
    four(pb + pbFinder, e->type); four(pb + pbFinder + 4, e->creator);
    for(int i = 8; i < 16; i++) m68k_w8(pb + pbFinder + i, 0);
    m68k_w32(pb + pbDirID, (uint32_t)e->id);
    m68k_w32(pb + pbLgLen, e->len[0]);  m68k_w32(pb + pbPyLen, (e->len[0] + 511) & ~511u);
    m68k_w32(pb + pbRLgLen, e->len[1]); m68k_w32(pb + pbRPyLen, (e->len[1] + 511) & ~511u);
}

/* The entry a parameter block's name and directory refer to. */
static Ent *named(uint32_t pb, int hier){
    char name[256]; get_pstr(m68k_r32(pb + pbName), name, sizeof name);
    return lookup(which_dir((int16_t)m68k_r16(pb + pbVRef), hier ? m68k_r32(pb + pbDirID) : 0), name);
}

/* ---- open files ---- */
static int do_open(uint32_t pb, int fork, int hier){
    Ent *e = named(pb, hier);
    if(logging()){ char n[256]; get_pstr(m68k_r32(pb + pbName), n, sizeof n);
        fprintf(stderr, "[file] open%s \"%s\" -> %s\n", fork ? " rsrc" : "", n, e ? "ok" : "not found"); }
    if(!e || e->isdir) return done(pb, fnfErr);
    for(int i = 0; i < MAXOPEN; i++) if(!of[i].used){
        of[i].used = 1; of[i].ei = (int)(e - ent); of[i].fork = fork; of[i].pos = 0;
        m68k_w16(pb + pbRefNum, (uint16_t)(i + 1));
        return done(pb, noErr);
    }
    return done(pb, paramErr);
}

static int slot(uint32_t pb){
    int rn = (int16_t)m68k_r16(pb + pbRefNum);
    return (rn >= 1 && rn <= MAXOPEN && of[rn - 1].used) ? rn - 1 : -1;
}

static uint32_t position(uint32_t pb, int s, uint32_t len){
    int mode = m68k_r16(pb + pbPosMode) & 3;
    int32_t off = (int32_t)m68k_r32(pb + pbPosOffset);
    long p = of[s].pos;
    if(mode == 1) p = off; else if(mode == 2) p = (long)len + off; else if(mode == 3) p = (long)of[s].pos + off;
    return p < 0 ? 0 : (uint32_t)p;
}

static int do_read(uint32_t pb){
    int s = slot(pb); if(s < 0) return done(pb, rfNumErr);
    Ent *e = &ent[of[s].ei]; int f = of[s].fork;
    uint32_t len = e->len[f], pos = position(pb, s, len), req = m68k_r32(pb + pbReqCount), buf = m68k_r32(pb + pbBuffer);
    if(pos > len) pos = len;
    uint32_t n = req > len - pos ? len - pos : req, got = 0;
    if(n && buf < M.memsize && n <= M.memsize - buf){
        FILE *fp = fopen(e->path[f], "rb");
        if(fp){ fseek(fp, (long)pos, SEEK_SET); got = (uint32_t)fread(M.mem + buf, 1, n, fp); fclose(fp); }
    }
    of[s].pos = pos + got;
    m68k_w32(pb + pbActCount, got);
    m68k_w32(pb + pbPosOffset, of[s].pos);
    return done(pb, got < req ? eofErr : noErr);
}

/* Give a fork a host file we may write to. */
static int writable(Ent *e, int f){
    if(e->mine && e->path[f][0]) return 1;
    char to[600];
    if(e->path[f][0]){
        const char *base = strrchr(e->path[f], '/');
        snprintf(to, sizeof to, "%s/%s", cow_dir, base ? base + 1 : e->path[f]);
        FILE *in = fopen(e->path[f], "rb"), *out = fopen(to, "wb");
        if(!out){ if(in) fclose(in); return 0; }
        static char tmp[65536]; size_t n;
        while(in && (n = fread(tmp, 1, sizeof tmp, in)) > 0) fwrite(tmp, 1, n, out);
        if(in) fclose(in);
        fclose(out);
    } else {
        if(path_in(e->parent, e->name, f, to, sizeof to)){ }
        else if(e->parent == user_dir && f == 0) host_name(e->name, to, sizeof to);
        else if(e->parent == user_dir){ snprintf(to, sizeof to, "%s/.rsrc", save_dir); mkdir(to, 0755);
            snprintf(to, sizeof to, "%s/.rsrc/%s", save_dir, e->name); }
        else snprintf(to, sizeof to, "%s/new%d.%s", cow_dir, e->id, f ? "rsrc" : "data");
        FILE *out = fopen(to, "ab"); if(!out) return 0;
        fclose(out);
    }
    snprintf(e->path[f], sizeof e->path[f], "%s", to);
    e->mine = 1;
    return 1;
}

static int do_write(uint32_t pb){
    int s = slot(pb); if(s < 0) return done(pb, rfNumErr);
    Ent *e = &ent[of[s].ei]; int f = of[s].fork;
    uint32_t pos = position(pb, s, e->len[f]), req = m68k_r32(pb + pbReqCount), buf = m68k_r32(pb + pbBuffer);
    if(!writable(e, f) || buf >= M.memsize || req > M.memsize - buf) return done(pb, dskFulErr);
    FILE *fp = fopen(e->path[f], "r+b"); if(!fp) return done(pb, dskFulErr);
    fseek(fp, (long)pos, SEEK_SET);
    uint32_t n = (uint32_t)fwrite(M.mem + buf, 1, req, fp);
    fclose(fp);
    of[s].pos = pos + n;
    if(of[s].pos > e->len[f]) e->len[f] = of[s].pos;
    m68k_w32(pb + pbActCount, n);
    m68k_w32(pb + pbPosOffset, of[s].pos);
    return done(pb, n < req ? dskFulErr : noErr);
}

static int do_create(uint32_t pb, int hier){
    char name[256]; get_pstr(m68k_r32(pb + pbName), name, sizeof name);
    int dir = which_dir((int16_t)m68k_r16(pb + pbVRef), hier ? m68k_r32(pb + pbDirID) : 0);
    const char *leaf = strrchr(name, ':'); leaf = leaf ? leaf + 1 : name;
    if(!*leaf) return done(pb, paramErr);
    if(!dir || dir == fsRootDirID) dir = user_dir;
    if(child(dir, leaf)) return done(pb, dupFNErr);
    Ent *e = new_ent(leaf, dir);
    if(!e) return done(pb, dskFulErr);
    e->mine = 1;
    if(path_in(dir, e->name, 0, e->path[0], sizeof e->path[0])){ }
    else if(dir == user_dir) host_name(e->name, e->path[0], sizeof e->path[0]);
    else snprintf(e->path[0], sizeof e->path[0], "%s/new%d.data", cow_dir, e->id);
    FILE *fp = fopen(e->path[0], "wb"); if(fp) fclose(fp);
    if(dir == user_dir){                      /* a new file must not inherit an old one's resources */
        char side[1100], old[1110];
        snprintf(side, sizeof side, "%s/.rsrc/%s", save_dir, e->name); snprintf(old, sizeof old, "%s.old", side);
        rename(side, old);
    }
    if(logging()) fprintf(stderr, "[file] create \"%s\"\n", name);
    save_types();
    return done(pb, noErr);
}

/* ---- for the file dialogs ---- */
int fs_list(int dir, int index, char name[64], char type[5], int *isdir, int *id){
    Ent *e = nth(dir, index, 1);
    if(!e) return 0;
    snprintf(name, 64, "%s", e->name); snprintf(type, 5, "%s", e->type);
    *isdir = e->isdir; *id = e->id;
    return 1;
}
int fs_parent(int dir){ Ent *e = dir_ent(dir); return e ? e->parent : fsRootDirID; }
void fs_dir_name(int dir, char name[64]){ Ent *e = dir_ent(dir); snprintf(name, 64, "%s", e ? e->name : "Kid Pix Studio"); }
int fs_exists(int dir, const char *name){ return *name && child(dir, name) != NULL; }
int fs_wd(int dir){
    int i; for(i = 0; i < MAXWD - 1 && wd[i] && wd[i] != dir; i++);
    wd[i] = dir;
    return WDBASE + i;
}

const char *fs_data_path(int vref, uint32_t dirid, const char *name){
    Ent *e = lookup(which_dir(vref, dirid), name);
    return e && !e->isdir ? e->path[0] : NULL;
}

int fs_finfo(int vref, uint32_t dirid, const char *name, char type[5], char creator[5]){
    Ent *e = lookup(which_dir(vref, dirid), name);
    if(!e || e->isdir) return 0;
    snprintf(type, 5, "%s", e->type); snprintf(creator, 5, "%s", e->creator);
    return 1;
}

/* ---- the traps ---- */
int fs_trap_raw(uint16_t raw, uint32_t pb){
    int hier = (raw & 0x0200) != 0;
    switch(raw & 0xF0FF){
    case 0xA000: do_open(pb, 0, hier); return 1;
    case 0xA00A: do_open(pb, 1, hier); return 1;
    case 0xA002: do_read(pb); return 1;
    case 0xA003: do_write(pb); return 1;
    case 0xA008: do_create(pb, hier); return 1;
    case 0xA001: { int s = slot(pb); if(s >= 0) of[s].used = 0; done(pb, s >= 0 ? noErr : rfNumErr); return 1; }
    case 0xA007: {                                                   /* GetVolInfo: one roomy volume */
        if((int16_t)m68k_r16(pb + pbDirIndex) > 1){ done(pb, -35); return 1; }
        put_pstr(m68k_r32(pb + pbName), "Untitled");
        m68k_w16(pb + pbVRef, (uint16_t)VREF);
        for(int i = 30; i < (hier ? 122 : 64); i++) m68k_w8(pb + i, 0);
        m68k_w16(pb + 46, 60000); m68k_w32(pb + 48, 32768); m68k_w32(pb + 52, 32768); m68k_w16(pb + 62, 30000);
        if(hier) m68k_w16(pb + 64, 0x4244);
        done(pb, noErr); return 1; }
    case 0xA009: {                                                   /* Delete */
        Ent *e = named(pb, hier);
        if(!e || e->isdir){ done(pb, fnfErr); return 1; }
        for(int f = 0; f < 2; f++) if(e->mine && e->path[f][0]) unlink(e->path[f]);
        e->used = 0; save_types(); done(pb, noErr); return 1; }
    case 0xA00B: {                                                   /* Rename */
        Ent *e = named(pb, hier);
        if(!e){ done(pb, fnfErr); return 1; }
        char to[256]; get_pstr(m68k_r32(pb + pbMisc), to, sizeof to);
        if(e->mine && e->parent == user_dir){ char p[600]; host_name(to, p, sizeof p); rename(e->path[0], p); snprintf(e->path[0], sizeof e->path[0], "%s", p); }
        { char p[600]; if(e->mine && path_in(e->parent, to, 0, p, sizeof p)){ rename(e->path[0], p); snprintf(e->path[0], sizeof e->path[0], "%s", p);
              if(e->path[1][0]) path_in(e->parent, to, 1, e->path[1], sizeof e->path[1]); } }
        snprintf(e->name, sizeof e->name, "%.63s", to); save_types(); done(pb, noErr); return 1; }
    case 0xA00C: {                                                   /* GetFileInfo */
        int index = (int16_t)m68k_r16(pb + pbDirIndex);
        Ent *e;
        if(index > 0){
            int dir = which_dir((int16_t)m68k_r16(pb + pbVRef), hier ? m68k_r32(pb + pbDirID) : 0);
            e = nth(dir ? dir : fsRootDirID, index, 0);
            if(e) put_pstr(m68k_r32(pb + pbName), e->name);
        } else e = named(pb, hier);
        if(!e || e->isdir){ done(pb, fnfErr); return 1; }
        file_info(pb, e); done(pb, noErr); return 1; }
    case 0xA00D: {                                                   /* SetFileInfo */
        Ent *e = named(pb, hier);
        if(!e){ done(pb, fnfErr); return 1; }
        for(int i = 0; i < 4; i++){ e->type[i] = (char)m68k_r8(pb + pbFinder + i); e->creator[i] = (char)m68k_r8(pb + pbFinder + 4 + i); }
        save_types(); done(pb, noErr); return 1; }
    case 0xA011: { int s = slot(pb); if(s < 0){ done(pb, rfNumErr); return 1; }
        m68k_w32(pb + pbMisc, ent[of[s].ei].len[of[s].fork]); done(pb, noErr); return 1; }
    case 0xA012: { int s = slot(pb); if(s < 0){ done(pb, rfNumErr); return 1; }      /* SetEOF */
        Ent *e = &ent[of[s].ei]; int f = of[s].fork; uint32_t len = m68k_r32(pb + pbMisc);
        if(!writable(e, f) || truncate(e->path[f], (off_t)len)){ done(pb, dskFulErr); return 1; }
        e->len[f] = len; if(of[s].pos > len) of[s].pos = len; done(pb, noErr); return 1; }
    case 0xA018: { int s = slot(pb); if(s < 0){ done(pb, rfNumErr); return 1; }
        m68k_w32(pb + pbPosOffset, of[s].pos); m68k_w32(pb + pbReqCount, 0); m68k_w32(pb + pbActCount, 0);
        done(pb, noErr); return 1; }
    case 0xA044: { int s = slot(pb); if(s < 0){ done(pb, rfNumErr); return 1; }      /* SetFPos */
        uint32_t len = ent[of[s].ei].len[of[s].fork], p = position(pb, s, len);
        int err = noErr; if(p > len){ p = len; err = eofErr; }
        of[s].pos = p; m68k_w32(pb + pbPosOffset, p); done(pb, err); return 1; }
    case 0xA014: put_pstr(m68k_r32(pb + pbName), "Untitled"); m68k_w16(pb + pbVRef, (uint16_t)VREF); done(pb, noErr); return 1;
    case 0xA015: {                                                   /* SetVol, HSetVol */
        int dir = which_dir((int16_t)m68k_r16(pb + pbVRef), hier ? m68k_r32(pb + pbDirID) : 0);
        if(dir == fsRootDirID || dir_ent(dir)) cur_dir = dir;       /* ignore a block with no real folder in it */
        done(pb, noErr); return 1; }
    case 0xA010: case 0xA013: case 0xA017: case 0xA035: done(pb, noErr); return 1;
    default: return 0;
    }
}
int fs_trap(uint16_t w){ return fs_trap_raw(w, M.a[0]); }

int fs_dispatch(uint16_t w){                /* w is the trap word: bit 9 set = the block has a dirID */
    int hier = (w & 0x0200) != 0;
    uint32_t pb = M.a[0];
    int sel = (int16_t)(M.d[0] & 0xFFFF);
    int vref = (int16_t)m68k_r16(pb + pbVRef);
    switch(sel){
    case 1: {                                                        /* OpenWD */
        int dir = which_dir(vref, m68k_r32(pb + pbDirID)); if(!dir) dir = fsRootDirID;
        m68k_w16(pb + pbVRef, (uint16_t)fs_wd(dir)); done(pb, noErr); return 1; }
    case 2: done(pb, noErr); return 1;                               /* CloseWD */
    case 26: do_open(pb, 0, hier); return 1;                         /* OpenDF, HOpenDF */
    case 6: {                                                        /* DirCreate */
        char name[256]; get_pstr(m68k_r32(pb + pbName), name, sizeof name);
        int parent = which_dir(vref, m68k_r32(pb + pbDirID)); if(!parent) parent = fsRootDirID;
        const char *leaf = strrchr(name, ':'); leaf = leaf && leaf[1] ? leaf + 1 : name;
        Ent *e = *leaf ? child(parent, leaf) : NULL;
        int err = !*leaf ? paramErr : e ? dupFNErr : noErr;
        if(!err){ m68k_w32(pb + pbDirID, (uint32_t)fs_mkdir(parent, leaf)); }
        done(pb, err); return 1; }
    case 7: {                                                        /* GetWDInfo */
        int dir = which_dir(vref, 0); if(!dir) dir = fsRootDirID;
        m68k_w16(pb + 32, (uint16_t)VREF); m68k_w32(pb + pbDirID, (uint32_t)dir);
        put_pstr(m68k_r32(pb + pbName), "Untitled"); done(pb, noErr); return 1; }
    case 8: {                                                        /* GetFCBInfo */
        int s = slot(pb); if(s < 0){ done(pb, rfNumErr); return 1; }
        Ent *e = &ent[of[s].ei];
        put_pstr(m68k_r32(pb + pbName), e->name);
        m68k_w32(pb + 32, (uint32_t)e->id); m68k_w16(pb + 36, of[s].fork ? 0x0200 : 0);
        m68k_w32(pb + 40, e->len[of[s].fork]); m68k_w32(pb + 48, of[s].pos);
        m68k_w16(pb + 52, (uint16_t)VREF); m68k_w32(pb + 58, (uint32_t)e->parent);
        done(pb, noErr); return 1; }
    case 9: {                                                        /* GetCatInfo */
        int index = (int16_t)m68k_r16(pb + pbDirIndex);
        int dir = which_dir(vref, m68k_r32(pb + pbDirID));
        Ent *e = NULL;
        if(index > 0){ e = nth(dir ? dir : fsRootDirID, index, 1); if(e) put_pstr(m68k_r32(pb + pbName), e->name); }
        else if(index == 0) e = named(pb, 1);
        else if(!dir || dir == fsRootDirID){
            put_pstr(m68k_r32(pb + pbName), "Untitled");
            m68k_w8(pb + pbAttrib, 0x10); m68k_w32(pb + pbDirID, fsRootDirID); m68k_w32(pb + pbParID, 1);
            done(pb, noErr); return 1; }
        else { e = dir_ent(dir); if(e) put_pstr(m68k_r32(pb + pbName), e->name); }
        if(!e){ done(pb, fnfErr); return 1; }
        if(e->isdir){
            int n = 0; for(Ent *c = ent; c < ent + nent; c++) n += c->used && c->parent == e->id;
            m68k_w8(pb + pbAttrib, 0x10); m68k_w32(pb + pbDirID, (uint32_t)e->id); m68k_w16(pb + pbNmFls, (uint16_t)n);
        } else file_info(pb, e);
        m68k_w32(pb + pbParID, (uint32_t)e->parent);
        done(pb, noErr); return 1; }
    default:
        fprintf(stderr, "[stub] HFSDispatch %d\n", sel);
        done(pb, paramErr); return 1;
    }
}

/* ---- resource forks of other files ---- */
void res_add_file_named(int refnum, const char *type, int id, const uint8_t *data, int len,
                        const uint8_t *name, int namelen);
void res_use_file(int refnum);
void res_opened(int refnum);

static uint32_t be32(const uint8_t *p){ return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint32_t be16(const uint8_t *p){ return ((uint32_t)p[0] << 8) | p[1]; }

static void parse_resfork(int refnum, const uint8_t *b, uint32_t n){
    if(n < 16) return;
    uint32_t data = be32(b), map = be32(b + 4);
    if(map + 30 > n || data > n) return;
    uint32_t types = map + be16(b + map + 24), names = map + be16(b + map + 26);
    if(types + 2 > n) return;
    int ntypes = (int)be16(b + types) + 1;
    for(int t = 0; t < ntypes && types + 10 + 8u * t <= n; t++){
        const uint8_t *te = b + types + 2 + 8 * t;
        char type[5] = { (char)te[0], (char)te[1], (char)te[2], (char)te[3], 0 };
        int refs = (int)be16(te + 4) + 1;
        uint32_t list = types + be16(te + 6);
        for(int r = 0; r < refs && list + 12u * (r + 1) <= n; r++){
            const uint8_t *re = b + list + 12 * r;
            uint32_t noff = be16(re + 2), d = data + (be32(re + 4) & 0xFFFFFF);
            if(d + 4 > n) continue;
            uint32_t len = be32(b + d);
            if(len > n - d - 4) continue;
            const uint8_t *name = NULL; int nl = 0;
            if(noff != 0xFFFF && names + noff < n && names + noff + 1 + b[names + noff] <= n){ name = b + names + noff + 1; nl = b[names + noff]; }
            res_add_file_named(refnum, type, (int16_t)be16(re), b + d + 4, (int)len, name, nl);
        }
    }
}

int fs_open_res(int vref, uint32_t dirid, uint32_t namePtr){
    char name[256]; get_pstr(namePtr, name, sizeof name);
    Ent *e = lookup(which_dir(vref, dirid), name);
    if(logging()) fprintf(stderr, "[file] open resources \"%s\" -> %s\n", name, e ? "ok" : "not found");
    if(!e || e->isdir){ M.d[0] = (uint32_t)fnfErr; return -1; }
    int refnum = (int)(e - ent) + 2;                     /* 1 is the application */
    if(!e->resloaded) res_drop_file(refnum);             /* the slot may have been another file */
    if(!e->resloaded && e->len[1]){
        e->resloaded = 1;
        FILE *fp = fopen(e->path[1], "rb");
        if(fp){
            uint8_t *buf = malloc(e->len[1]);            /* kept: resources point into it */
            if(buf && fread(buf, 1, e->len[1], fp) == e->len[1]) parse_resfork(refnum, buf, e->len[1]);
            fclose(fp);
        }
    }
    res_opened(refnum);
    res_use_file(refnum);
    M.d[0] = noErr;
    return refnum;
}
int fs_open_resfork(uint32_t namePtr){ return fs_open_res(0, 0, namePtr); }

/* ---- writing a resource fork ---- */
static void put16(FILE *f, uint32_t v){ fputc(v >> 8, f); fputc(v, f); }
static void put32(FILE *f, uint32_t v){ put16(f, v >> 16); put16(f, v); }

void fs_flush_res(int refnum){
    if(refnum < 2 || refnum - 2 >= nent) return;
    Ent *e = &ent[refnum - 2];
    if(!e->used || e->isdir || !writable(e, 1)) return;
    static struct { char type[5]; int id, len, namelen; const uint8_t *data, *name; uint32_t at; } r[4096];
    int n = 0, pos = 0;
    while(n < 4096 && res_next(refnum, &pos, r[n].type, &r[n].id, &r[n].data, &r[n].len, &r[n].name, &r[n].namelen)) n++;
    char types[256][5]; int count[256], ntypes = 0;
    uint32_t dlen = 0, names = 0;
    for(int i = 0; i < n; i++){
        r[i].at = dlen; dlen += 4 + r[i].len;
        if(r[i].namelen) names += 1 + r[i].namelen;
        int t = 0; while(t < ntypes && memcmp(types[t], r[i].type, 4)) t++;
        if(t == ntypes){ if(ntypes == 256) return; memcpy(types[t], r[i].type, 5); count[t] = 0; ntypes++; }
        count[t]++;
    }
    uint32_t typelist = 2 + 8 * ntypes, maplen = 28 + typelist + 12 * n + names;
    int forked = strstr(e->path[1], FORK) != NULL;             /* a real resource fork can't be renamed into */
    char tmp[620];
    if(forked) snprintf(tmp, sizeof tmp, "%s/fork.new", cow_dir); else snprintf(tmp, sizeof tmp, "%s.new", e->path[1]);
    FILE *f = fopen(tmp, "wb"); if(!f) return;
    uint32_t head[4] = { 256, 256 + dlen, dlen, maplen };
    for(int i = 0; i < 4; i++) put32(f, head[i]);
    for(int i = 16; i < 256; i++) fputc(0, f);
    for(int i = 0; i < n; i++){ put32(f, r[i].len); fwrite(r[i].data, 1, r[i].len, f); }
    for(int i = 0; i < 4; i++) put32(f, head[i]);                    /* the map */
    put32(f, 0); put16(f, 0); put16(f, 0);
    put16(f, 28); put16(f, 28 + typelist + 12 * n);
    put16(f, ntypes - 1);
    uint32_t list = typelist;
    for(int t = 0; t < ntypes; t++){ fwrite(types[t], 1, 4, f); put16(f, count[t] - 1); put16(f, list); list += 12 * count[t]; }
    uint32_t nameat = 0;
    for(int t = 0; t < ntypes; t++) for(int i = 0; i < n; i++){
        if(memcmp(types[t], r[i].type, 4)) continue;
        put16(f, r[i].id);
        put16(f, r[i].namelen ? nameat : 0xFFFF);
        put32(f, r[i].at & 0xFFFFFF); put32(f, 0);
        if(r[i].namelen) nameat += 1 + r[i].namelen;
    }
    for(int t = 0; t < ntypes; t++) for(int i = 0; i < n; i++)       /* names, in the same order */
        if(!memcmp(types[t], r[i].type, 4) && r[i].namelen){ fputc(r[i].namelen, f); fwrite(r[i].name, 1, r[i].namelen, f); }
    long size = ftell(f);
    if(fclose(f)) return;
    if(forked){
        FILE *in = fopen(tmp, "rb"), *out = fopen(e->path[1], "wb");
        static char buf[65536]; size_t got;
        while(in && out && (got = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, got, out);
        if(in) fclose(in);
        if(out) fclose(out);
        unlink(tmp);
        if(!out) return;
    } else if(rename(tmp, e->path[1])) return;
    e->len[1] = (uint32_t)size;
    if(logging()) fprintf(stderr, "[file] wrote %d resources to \"%s\"\n", n, e->name);
}

/* CreateResFile: make the file if need be, so it can be opened for writing. */
void fs_create_res(int vref, uint32_t dirid, uint32_t namePtr){
    char name[256]; get_pstr(namePtr, name, sizeof name);
    int dir = which_dir(vref, dirid);
    if(!*name || (dir && child(dir, name))) return;
    if(!dir || dir == fsRootDirID) dir = user_dir;
    if(child(dir, name)) return;
    Ent *e = new_ent(name, dir); if(!e) return;
    e->mine = 1; writable(e, 0);
    save_types();
}

/* The ID of the resource of this type and name in a file's resource fork, or 0.
 * (The runtime registers the application's resources without their names.) */
int fs_res_id(const char *file, const char *type, const char *want){
    Ent *e = lookup(0, file);
    if(!e || !e->len[1]) return 0;
    FILE *fp = fopen(e->path[1], "rb"); if(!fp) return 0;
    uint32_t n = e->len[1]; uint8_t *b = malloc(n);
    int found = 0;
    if(b && fread(b, 1, n, fp) == n && n >= 16){
        uint32_t map = be32(b + 4);
        if(map + 30 <= n){
            uint32_t types = map + be16(b + map + 24), names = map + be16(b + map + 26);
            for(int t = 0; types + 2 <= n && t <= (int)be16(b + types) && types + 10 + 8u * t <= n; t++){
                const uint8_t *te = b + types + 2 + 8 * t;
                if(memcmp(te, type, 4)) continue;
                uint32_t list = types + be16(te + 6);
                for(int r = 0; r <= (int)be16(te + 4) && list + 12u * (r + 1) <= n && !found; r++){
                    const uint8_t *re = b + list + 12 * r;
                    uint32_t at = names + be16(re + 2);
                    char name[256];
                    if(be16(re + 2) == 0xFFFF || at >= n || at + 1 + b[at] > n) continue;
                    memcpy(name, b + at + 1, b[at]); name[b[at]] = 0;
                    if(same_name(name, want)) found = (int16_t)be16(re);
                }
            }
        }
    }
    free(b); fclose(fp);
    return found;
}
