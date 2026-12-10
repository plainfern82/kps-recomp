/* cnative.h - the program's menus in the macOS menu bar. */
#include <stdint.h>
typedef struct { char text[64]; int on, mark, key, sub; uint32_t choice; } NItem;  /* sub: index of its submenu, or 0 */
typedef struct { char title[32]; int on, apple, nested, n; NItem it[65]; } NMenu;

void native_menu_set(const NMenu *menus, int count);
void native_no_fullscreen(void);                        /* the menus must stay in view */
int  native_window_rect(int *r);                         /* Windows: outer rectangle of the window */
void native_window_place(void *sdl_window, const int *r);
void native_window_aspect(int w, int h);                /* keep the window this shape, whatever its frame and menu take */
int  native_fullscreen_get(void);                       /* borderless "full screen" wanted/active (the menu bar stays) */
void native_fullscreen_set(void *sdl_window, int on);   /* cover the display's content area; restores the old frame on exit */
void native_window_ready(void *sdl_window);              /* the one window exists */
void native_menu_dump(void);                            /* for tests: print the bar */
int  native_menu_perform(const char *menu, const char *item);   /* for tests: choose by name */

/* The macOS confirm box and file panels. Text in and out is UTF-8 except where noted.
 * For tests, KPALERT=<button> and KPPANEL=<path, empty to cancel> answer them unseen. */
int  native_dialogs_on(const char *testvar);
int  native_alert(const char *text, const char **buttons, int n, int def, int cancel);     /* index chosen */
int  native_save_panel(const char *title, const char *name, const char *dir, char *out, int max);
int  native_open_panel(const char *dir, const char **placenames, const char **places, int n, char *out, int max);
int  native_print_on(void);
void native_print(const char *image);                  /* the page (PNG; BMP on Windows), in the print window */
int  native_print_has_sizes(void);                     /* that window offers the four sizes */
void native_utf8(const char *macroman, char *out, int max);
void native_macroman(const char *utf8, char *out, int max);

/* The Toolbox side: an item was chosen with the mouse, or Quit. The menu code
 * lives in the host, so each program says where to find these. */
void cmenu_picked(uint32_t choice);
void cmenu_quit(void);
void native_handlers(void (*picked)(uint32_t), void (*quit)(void));
