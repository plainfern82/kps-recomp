#ifndef CFILES_H
#define CFILES_H
#include <stdint.h>
#define fsRootDirID 2
void fs_user_folder(const char *host, const char *cow);   /* call before adding files */
int  fs_user_dir(void);
int  fs_mkdir(int parent, const char *name);
void fs_flush_res(int refnum);
void fs_create_res(int vref, uint32_t dirid, uint32_t namePtr);
void fs_add_in(int dir, const char *name, const char *type, const char *creator,
               const char *dpath, uint32_t dlen, const char *rpath, uint32_t rlen);
int  fs_trap_raw(uint16_t raw, uint32_t pb);              /* raw trap word: bit 9 = HFS form */
/* for the file dialogs */
int  fs_list(int dir, int index, char name[64], char type[5], int *isdir, int *id);
int  fs_parent(int dir);
void fs_dir_name(int dir, char name[64]);
int  fs_exists(int dir, const char *name);
int  fs_wd(int dir);                                        /* a working-directory vRefNum */
int  fs_res_id(const char *file, const char *type, const char *name);   /* a resource by name */
int  fs_open_res(int vref, uint32_t dirid, uint32_t namePtr);
/* for the macOS panels */
const char *fs_save_dir(void);
int  fs_host_target(const char *hostdir, const char *mac, const char *leaf);   /* a folder anywhere, as a dirID */
const char *fs_data_of(int dir, const char *name);
#endif
