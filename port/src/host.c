/* host.c - runs one program at a time from build/<name>.dylib. _Launch (cqd.c)
 * jumps back here, the old library is unloaded and the next one starts in the
 * same window, so full screen stays as it is.
 *
 * Run as build/<name> [work], or as the "Kid Pix Studio" application. */
#include "host.h"
#include <SDL.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <io.h>
#include <fcntl.h>
#define chdir _chdir
#else
#include <dlfcn.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static KPHost host;

typedef void (*Run)(KPHost *, const char *);
#ifdef _WIN32
static void *load(const char *path){ return LoadLibraryA(path); }
static Run entry(void *lib){ return (Run)(void *)GetProcAddress(lib, "kp_main"); }
static int unload(void *lib, const char *path){ FreeLibrary(lib); return !GetModuleHandleA(path); }
static const char *why(void){ static char s[64]; snprintf(s, sizeof s, "cannot load (error %lu)", GetLastError()); return s; }
#else
static void *load(const char *path){ return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
static Run entry(void *lib){ return (Run)dlsym(lib, "kp_main"); }
static int unload(void *lib, const char *path){ dlclose(lib); return !dlopen(path, RTLD_NOLOAD); }
static const char *why(void){ return dlerror(); }
#endif

/* Started by double-clicking rather than from a test: find the port folder. */
static int as_app(const char *argv0, const char *base){
#ifdef _WIN32
    if(strncmp(base, "Kid Pix Studio", 14)) return 0;
    char dir[MAX_PATH]; GetModuleFileNameA(NULL, dir, MAX_PATH);
    *strrchr(dir, '\\') = 0;                              /* it lives in port/build */
    if(chdir(dir) || chdir("..")) return -1;
    if(freopen("last-run.log", "w", stderr)) _dup2(_fileno(stderr), 1);
#else
    if(!strstr(argv0, ".app/Contents/MacOS/")) return 0;
    char note[1200], dir[1024] = "";                       /* make-app.sh left the folder in Resources */
    snprintf(note, sizeof note, "%.*s/../Resources/port.txt", (int)(base - 1 - argv0), argv0);
    FILE *f = fopen(note, "r");
    if(f){ if(fgets(dir, sizeof dir, f)) dir[strcspn(dir, "\n")] = 0; fclose(f); }
    if(chdir(dir)){ fprintf(stderr, "cannot find the port folder \"%s\"\n", dir); return -1; }
    if(!isatty(2) && freopen("last-run.log", "w", stderr)) dup2(2, 1);
#endif
    return 1;
}

int main(int argc, char **argv){
    const char *base = argv[0];
    for(const char *p = argv[0]; *p; p++) if(*p == '/' || *p == '\\') base = p + 1;
    char name[32]; snprintf(name, sizeof name, "%s", base);
#ifdef _WIN32
    char *dot = strstr(name, ".exe"); if(dot) *dot = 0;
    _set_fmode(_O_BINARY);
    SDL_SetMainReady();
#endif
    int app = as_app(argv[0], base);
    if(app < 0) return 1;
    if(app) snprintf(name, sizeof name, "studio");
    const char *work = argc > 1 && argv[1][0] != '-' ? argv[1] : "work";   /* Finder may pass -psn_... */
    for(;;){
        char path[64]; snprintf(path, sizeof path, "build/%s" KP_LIB, name);
        void *lib = load(path);
        Run run = lib ? entry(lib) : NULL;
        if(!run){ fprintf(stderr, "%s\n", why()); return 1; }
        if(!setjmp(host.back)){ run(&host, work); break; }
        /* a program must start with fresh globals */
        if(!unload(lib, path)){ fprintf(stderr, "%s did not unload\n", path); return 1; }
        snprintf(name, sizeof name, "%s", host.next);
    }
    SDL_Quit();
    return 0;
}
