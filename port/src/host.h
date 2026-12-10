/* host.h - what stays alive while the Studio's programs come and go: one
 * process, one window. Each program is a library loaded into it. */
#include <setjmp.h>
typedef struct { jmp_buf back; char next[32]; void *win, *ren; int ww, wmax, rect[4], cfg; } KPHost;   /* cfg: settings read (cwindow.c) */
#ifdef _WIN32
#define KP_LIB ".dll"
#else
#define KP_LIB ".dylib"
#endif
extern KPHost *kp_host;          /* in each program */
void plat_handoff(void);         /* cplat.c: let go of the program's own parts of the window */
void csound_shutdown(void);      /* csound.c: stop the audio thread before the program is unloaded */
/* cwindow.c */
void kpwin_load(void); void kpwin_save(void *win); void kpwin_opened(void *win);
void kpwin_toggle(void *win); void kpwin_frame(void *ren, void *tex);
