/* cmovie.inc - the part of QuickTime that Kid Pix uses, with ffmpeg decoding.
 * A movie is decoded whole when opened (the longest is about 90 s at 320x240):
 * frames in the screen's palette at MFPS, sound as 44100 Hz mono. The files come
 * from work/movies, made by src/movies.py. Included by cqd.c. */
#define MFPS    15
#define MSCALE  600
#define MPERF   (MSCALE / MFPS)
#define MAXMOV  4
typedef struct {
    uint32_t h, port; Rect box; uint32_t clip;
    int w, hgt, nframes, shown, active, playing;
    uint8_t *frames; int16_t *pcm; size_t npcm;
    double time, rate; uint32_t at; int volume;
    uint8_t *cube, *rgb;          /* rgb: the frames in full colour, for the screen */
} Movie_;
static Movie_ movs[MAXMOV];
static char mov_path[600];                  /* chosen by OpenMovieFile */

static Movie_ *mov_find(uint32_t h){ for(int i = 0; i < MAXMOV; i++) if(h && movs[i].h == h) return &movs[i]; return NULL; }

#ifdef _WIN32
#define QUOTE  "\""
#define NOERR  "2>NUL"
#define PIPE_R "rb"
/* make-app.sh puts copies beside the programs; a plain build finds them on the PATH */
static const char *ff_tool(const char *name){
    static char p[64];
    snprintf(p, sizeof p, "build/%s.exe", name);
    if(access(p, 0)) return name;
    snprintf(p, sizeof p, "build\\%s.exe", name);
    return p;
}
#else
#define QUOTE  "'"
#define NOERR  "2>/dev/null"
#define PIPE_R "r"
static const char *ff_tool(const char *name){
    static char p[256];
    const char *dirs[] = { "/opt/homebrew/bin", "/usr/local/bin", "/usr/bin" };
    for(int i = 0; i < 3; i++){ snprintf(p, sizeof p, "%s/%s", dirs[i], name); if(!access(p, X_OK)) return p; }
    return name;
}
#endif

static uint8_t *slurp(const char *cmd, size_t *n){
    FILE *f = popen(cmd, PIPE_R);
    size_t cap = 1 << 20; uint8_t *b = malloc(cap); *n = 0;
    while(f){
        if(*n == cap) b = realloc(b, cap *= 2);
        size_t got = fread(b + *n, 1, cap - *n, f);
        if(!got) break;
        *n += got;
    }
    if(f) pclose(f);
    return b;
}

static int mov_load(Movie_ *m, const char *path){
    char cmd[1600]; size_t n;
    if(strchr(path, QUOTE[0])) return 0;
    snprintf(cmd, sizeof cmd, "%s -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0 " QUOTE "%s" QUOTE " " NOERR, ff_tool("ffprobe"), path);
    uint8_t *o = slurp(cmd, &n); char dim[64] = "";
    memcpy(dim, o, n < 63 ? n : 63); free(o);
    if(sscanf(dim, "%d,%d", &m->w, &m->hgt) != 2 || m->w <= 0 || m->hgt <= 0 || m->w > 1024 || m->hgt > 1024) return 0;

    snprintf(cmd, sizeof cmd, "%s -v error -i " QUOTE "%s" QUOTE " -an -vf fps=%d -f rawvideo -pix_fmt rgb24 - " NOERR, ff_tool("ffmpeg"), path, MFPS);
    uint8_t *rgb = slurp(cmd, &n);
    size_t fsz = (size_t)m->w * m->hgt;
    m->nframes = (int)(n / (fsz * 3));
    if(!m->nframes){ free(rgb); return 0; }
    if(!m->cube){                                            /* palette lookup, 5 bits a channel */
        m->cube = malloc(32768);
        for(int i = 0; i < 32768; i++) m->cube[i] = rgb2i((i >> 10) * 255 / 31, ((i >> 5) & 31) * 255 / 31, (i & 31) * 255 / 31);
    }
    /* The 256-colour copy (pasting, drawing off screen) is dithered, as a
     * 256-colour Mac did; colours the palette has exactly are left alone. */
    static const int bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    m->frames = malloc(fsz * m->nframes);
    for(size_t i = 0; i < fsz * m->nframes; i++){
        const uint8_t *c = rgb + 3 * i;
        int v = m->cube[(c[0] >> 3) << 10 | (c[1] >> 3) << 5 | c[2] >> 3];
        if(memcmp(clut[v], c, 3)){
            int d = (bayer[(i % fsz) / m->w & 3][(i % fsz) % m->w & 3] * 2 - 15) * 51 / 32, t[3];
            for(int k = 0; k < 3; k++){ t[k] = c[k] + d; t[k] = t[k] < 0 ? 0 : t[k] > 255 ? 255 : t[k]; }
            v = m->cube[(t[0] >> 3) << 10 | (t[1] >> 3) << 5 | t[2] >> 3];
        }
        m->frames[i] = (uint8_t)v;
    }
    m->rgb = rgb;

    snprintf(cmd, sizeof cmd, "%s -v error -i " QUOTE "%s" QUOTE " -vn -f s16le -ac 1 -ar 44100 - " NOERR, ff_tool("ffmpeg"), path);
    m->pcm = (int16_t *)slurp(cmd, &n); m->npcm = n / 2;
    fprintf(stderr, "[movie] %dx%d, %d frames, %zu samples\n", m->w, m->hgt, m->nframes, m->npcm);
    return 1;
}

static int mov_duration(const Movie_ *m){ return m->nframes * MPERF; }
static double mov_time(Movie_ *m){
    double t = m->time;
    if(m->playing) t += (double)(plat_ticks() - m->at) * m->rate * MSCALE / 60.0;
    int d = mov_duration(m);
    return t < 0 ? 0 : t > d ? d : t;
}
static void mov_sound(Movie_ *m){
    if(m->playing && m->rate > 0.99 && m->rate < 1.01 && m->npcm)
        csound_movie(m->pcm, m->npcm, (size_t)(m->time * 44100 / MSCALE), m->volume);
    else csound_movie(NULL, 0, 0, 0);
}
/* start, stop or move: fix the time reached so far, then carry on from there */
static void mov_run(Movie_ *m, int playing, double rate){
    m->time = mov_time(m); m->at = plat_ticks();
    m->playing = playing; m->rate = rate;
    mov_sound(m);
}
static void mov_seek(Movie_ *m, double t){
    m->time = t; m->at = plat_ticks(); m->shown = -1;
    mov_sound(m);
}

static void mov_draw(Movie_ *m){
    if(!m->port || !m->active) return;
    int f = (int)(mov_time(m) / MPERF);
    if(f >= m->nframes) f = m->nframes - 1;
    if(f < 0) f = 0;
    uint32_t keep = the_port(); set_port(m->port);
    Surf s = port_surf();
    Rect b = m->box, c = rsect(b, port_clip());
    Mask clip = { { 0 }, NULL };
    if(m->clip) clip = rgn_mask(m->clip, c);
    int bw = b.right - b.left, bh = b.bottom - b.top;
    const uint8_t *src = m->frames + (size_t)f * m->w * m->hgt;
    clip_begin(0);
    for(int y = c.top; y < c.bottom; y++) for(int x = c.left; x < c.right; x++){
        if(m->clip && !mask_at(&clip, x, y)) continue;
        size_t at = (size_t)((y - b.top) * m->hgt / bh) * m->w + (x - b.left) * m->w / bw;
        px_put(&s, x, y, src[at]);
        if(s.base == g_screen) movie_colour(x - s.b.left, y - s.b.top, src[at], m->rgb + 3 * ((size_t)f * m->w * m->hgt + at));
    }
    clip_done(); free(clip.m);
    set_port(keep);
    m->shown = f;
    if(getenv("KPMOVIE")) fprintf(stderr, "[movie] frame %d/%d\n", f, m->nframes);
}

static void mov_dispose(Movie_ *m){
    csound_movie(NULL, 0, 0, 0);
    free(m->frames); free(m->pcm); free(m->cube); free(m->rgb);
    movie_colour_off();
    memset(m, 0, sizeof *m);
}

static void quicktime_trap(void){
    int sel = M.d[0] & 0xFFFF;
    #define MOV Movie_ *m = mov_find(pop32())
    switch(sel){
    case 0x01: ret16(access("work/movies", R_OK) ? -1 : 0); break;                       /* EnterMovies */
    case 0x03: ret16(0); break;                                                          /* GetMoviesError */
    case 0x192: {                                                                        /* OpenMovieFile */
        (void)pop16(); uint32_t ref = pop32(), spec = pop32();
        char name[64]; read_pstr(spec + 6, name, sizeof name);
        const char *data = fs_data_path(s16(spec), m68k_r32(spec + 2), name);
        const char *base = data ? strrchr(data, '/') : NULL;
        mov_path[0] = 0;
        if(base) snprintf(mov_path, sizeof mov_path, "work/movies/%.*s.mov", (int)strcspn(base + 1, "."), base + 1);
        if(ref) m68k_w16(ref, 1);
        ret16(mov_path[0] && !access(mov_path, R_OK) ? 0 : -43); break; }
    case 0xF0: {                                                                         /* NewMovieFromFile */
        (void)pop32(); (void)pop16(); (void)pop32(); (void)pop32(); (void)pop16(); uint32_t out = pop32();
        Movie_ *m = NULL;
        for(int i = 0; i < MAXMOV && !m; i++) if(!movs[i].h) m = &movs[i];
        if(m && mov_load(m, mov_path)){
            m->h = mr_new_handle(16); m->box = mkr(0, 0, m->hgt, m->w); m->port = the_port();
            m->rate = 1; m->volume = 256; m->shown = -1; m->active = 1;
            m68k_w32(out, m->h); ret16(0);
        } else { m68k_w32(out, 0); ret16(-2048); } } break;
    case 0xD5: (void)pop16(); ret16(0); break;                                           /* CloseMovieFile */
    case 0x23: { MOV; if(m) mov_dispose(m); } break;                                     /* DisposeMovie */
    case 0xF9: { uint32_t r = pop32(); MOV; if(m) wrect(r, m->box); } break;             /* GetMovieBox */
    case 0xFA: { uint32_t r = pop32(); MOV; if(m){ m->box = rrect(r); m->shown = -1; movie_colour_off(); } } break;
    case 0x16: { (void)pop32(); uint32_t port = pop32(); MOV; if(m) m->port = port ? port : the_port(); } break;
    case 0xFD: { uint32_t rgn = pop32(); MOV;                                            /* SetMovieDisplayClipRgn */
        if(m){ if(!rgn) m->clip = 0; else { if(!m->clip) m->clip = mr_new_handle(10); rgn_copy(rgn, m->clip); } m->shown = -1; } } break;
    case 0x100: { MOV; uint32_t h = 0;                                                   /* GetMovieBoundsRgn */
        if(m){ h = mr_new_handle(10); rgn_set(h, m->box); } ret32(h); } break;
    case 0x09: { int on = pop16() >> 8; MOV; if(m){ m->active = on != 0; if(!on) movie_colour_off(); } } break;
    case 0x06: (void)pop32(); (void)pop32(); (void)pop32(); ret16(0); break;             /* PrerollMovie */
    case 0x0B: { MOV; if(m) mov_run(m, 1, 1.0); } break;
    case 0x0C: { MOV; if(m) mov_run(m, 0, m->rate); } break;
    case 0x2D: { double r = (int32_t)pop32() / 65536.0; MOV; if(m) mov_run(m, r != 0, r); } break;   /* SetMovieRate */
    case 0x2F: { int v = pops(); MOV; if(m){ m->volume = v < 0 ? 0 : v; mov_run(m, m->playing, m->rate); } } break;
    case 0x0D: { MOV; if(m) mov_seek(m, 0); } break;
    case 0x0E: { MOV; if(m) mov_seek(m, mov_duration(m)); } break;
    case 0xDD: { MOV; int done_ = !m || (m->rate < 0 ? mov_time(m) <= 0 : mov_time(m) >= mov_duration(m)); retbool(done_); } break;
    case 0x05: { (void)pop32(); MOV; if(getenv("KPMOVIE") && m){ static int k; if(k++ % 20000 == 0) fprintf(stderr, "[movie] task t=%.0f playing=%d rate=%g\n", mov_time(m), m->playing, m->rate); } if(m && (int)(mov_time(m) / MPERF) != m->shown) mov_draw(m); plat_present(); } break;   /* MoviesTask */
    case 0x1F: { MOV; if(m) mov_draw(m); ret16(0); } break;                              /* UpdateMovie */
    case 0x2B: { MOV; ret32(m ? mov_duration(m) : 0); } break;
    case 0x29: { MOV; (void)m; ret32(MSCALE); } break;
    case 0x12: { MOV; ret32(m ? m->h : 0); } break;                                      /* GetMovieTimeBase */
    case 0x39: { uint32_t rec = pop32(); MOV; int t = m ? (int)mov_time(m) : 0;          /* GetMovieTime */
        if(rec){ m68k_w32(rec, 0); m68k_w32(rec + 4, t); m68k_w32(rec + 8, MSCALE); m68k_w32(rec + 12, m ? m->h : 0); }
        ret32(t); } break;
    case 0x3C: { uint32_t rec = pop32(); MOV; if(m) mov_seek(m, (int32_t)m68k_r32(rec + 4)); } break;   /* SetMovieTime */
    case 0x10E: {                                                                        /* GetMovieNextInterestingTime */
        uint32_t dur = pop32(), next = pop32(); int32_t rate = pop32(), t = pop32();
        (void)pop32(); (void)pop32(); MOV;
        int n = t + (rate < 0 ? -MPERF : MPERF), d = m ? mov_duration(m) : 0;
        if(n > d) n = d;
        if(n < 0) n = 0;
        if(next) m68k_w32(next, n);
        if(dur) m68k_w32(dur, MPERF); } break;
    default: fprintf(stderr, "[stub] QuickTime selector %x\n", sel);
    }
    #undef MOV
}

/* FSSpec calls: FSMakeFSSpec and FSpGetFInfo */
static void fsspec_trap(void){
    int sel = M.d[0] & 0xFFFF;
    if(sel == 1){
        uint32_t spec = pop32(), name = pop32(), dir = pop32(); int vref = pops();
        char n[64]; read_pstr(name, n, sizeof n);
        const char *base = strrchr(n, ':'); base = base && base[1] ? base + 1 : n;
        m68k_w16(spec, vref); m68k_w32(spec + 2, dir);
        int len = (int)strlen(base); m68k_w8(spec + 6, len);
        for(int i = 0; i < len; i++) m68k_w8(spec + 7 + i, (uint8_t)base[i]);
        ret16(fs_data_path(vref, dir, n) ? 0 : -43);
    } else if(sel == 7){
        uint32_t info = pop32(), spec = pop32();
        char n[64], type[5] = "", creator[5] = ""; read_pstr(spec + 6, n, sizeof n);
        int found = fs_finfo(s16(spec), m68k_r32(spec + 2), n, type, creator);
        for(int i = 0; i < 16; i++) m68k_w8(info + i, 0);
        for(int i = 0; i < 4; i++){ m68k_w8(info + i, (uint8_t)type[i]); m68k_w8(info + 4 + i, (uint8_t)creator[i]); }
        ret16(found ? 0 : -43);
    } else if(sel == 6){ (void)pop32(); ret16(0);                    /* FSpDelete: the launcher tidying its install; keep everything */
    } else if(sel == 8){ SP += 8; ret16(0);                          /* FSpSetFInfo */
    } else fprintf(stderr, "[stub] FSSpec selector %d\n", sel);
}
