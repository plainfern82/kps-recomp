#ifndef CQD_H
#define CQD_H
#include <stddef.h>
#include <stdint.h>

void cqd_init(void);                 /* after toolbox_init */
void cqd_frame(uint32_t *argb);      /* the screen as QD_W*QD_H ARGB */
void plat_cursor(const uint8_t *data, const uint8_t *mask, int hx, int hy);
void plat_cursor_show(int on);
int  plat_modifiers(void);          /* Mac event modifier bits for the keys held */
int  plat_key_modifiers(void);      /* for a key event: what was held when it was typed */
void plat_post_menu_click(void);    /* a click in the (hidden) menu bar */
void plat_ask_to_quit(void);
void plat_hide_menu_strip(void);    /* the menus are in the macOS bar instead */
void csound_init(void);             /* after the clock is set up */
int  csound_trap(uint16_t w);
int  csound_record_start(void);
size_t csound_record_read(uint8_t *buf, size_t max);
void csound_record_stop(void);
void csound_movie(const int16_t *pcm, size_t n, size_t pos, int vol);
const char *fs_data_path(int vref, uint32_t dirid, const char *name);
int  res_cur_file(void);            /* in the runtime's resource table */
void res_add_handle(int file, uint32_t type, int id, uint32_t h, const uint8_t *name, int namelen);
int  res_written(uint32_t h);
int  res_removed(uint32_t h);
void res_detached(uint32_t h);
void fs_set_file(const char *name, const char *dpath, uint32_t dlen);
int fs_finfo(int vref, uint32_t dirid, const char *name, char type[5], char creator[5]);

/* exports added to macrecomp's toolbox.c / m68k.c */
extern int (*mr_trap_hook)(uint16_t raw, uint16_t w);
extern uint32_t (*mr_tick_source)(void);
#define SYSFONT_ROWS   16
#define SYSFONT_ASCENT 12
typedef struct { int advance; uint32_t row[SYSFONT_ROWS]; } SysGlyph;
const SysGlyph *sys_glyph(int macroman);

uint32_t mr_res_get(uint32_t type, int id);
uint32_t mr_new_handle(uint32_t size);
uint32_t mr_handle_size(uint32_t h);
uint32_t mr_heap_used(void);
void mr_set_handle(uint32_t h, const uint8_t *data, uint32_t size);
#endif
