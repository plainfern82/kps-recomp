/* host.c - runs one program at a time from build/<name>.dylib. _Launch (cqd.c)
 * jumps back here, the old library is unloaded and the next one starts in the
 * same window, so full screen stays as it is.
 *
 * Run as build/<name> [work], or as the "Kid Pix Studio" application. */
#include "host.h"
#include <SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static KPHost host;

int main(int argc, char **argv){
    const char *base = strrchr(argv[0], '/'); base = base ? base + 1 : argv[0];
    char name[32]; snprintf(name, sizeof name, "%s", base);
    if(strstr(argv[0], ".app/Contents/MacOS/")){          /* from Finder or the Dock */
        char note[1200], dir[1024] = "";                  /* make-app.sh left the folder in Resources */
        snprintf(note, sizeof note, "%.*s/../Resources/port.txt", (int)(base - 1 - argv[0]), argv[0]);
        FILE *f = fopen(note, "r");
        if(f){ if(fgets(dir, sizeof dir, f)) dir[strcspn(dir, "\n")] = 0; fclose(f); }
        if(chdir(dir)){ fprintf(stderr, "cannot find the port folder \"%s\"\n", dir); return 1; }
        if(!isatty(2) && freopen("last-run.log", "w", stderr)) dup2(2, 1);
        snprintf(name, sizeof name, "studio");
    }
    const char *work = argc > 1 && argv[1][0] != '-' ? argv[1] : "work";   /* Finder may pass -psn_... */
    for(;;){
        char path[64]; snprintf(path, sizeof path, "build/%s.dylib", name);
        void *lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if(!lib){ fprintf(stderr, "%s\n", dlerror()); return 1; }
        void (*run)(KPHost *, const char *) = (void (*)(KPHost *, const char *))dlsym(lib, "kp_main");
        if(!run){ fprintf(stderr, "%s\n", dlerror()); return 1; }
        if(!setjmp(host.back)){ run(&host, work); break; }
        dlclose(lib);
        /* a program must start with fresh globals */
        if(dlopen(path, RTLD_NOLOAD)){ fprintf(stderr, "%s did not unload\n", path); return 1; }
        snprintf(name, sizeof name, "%s", host.next);
    }
    SDL_Quit();
    return 0;
}
