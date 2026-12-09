/* compat.h - the few POSIX things the port uses, for Windows (MSYS2 clang).
 * Force-included into every file by build.sh. */
#ifndef KP_WIN_COMPAT_H
#define KP_WIN_COMPAT_H
#include <direct.h>
#include <io.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* windows.h would bring Rect, Point and friends of its own, so name only what is needed */
__declspec(dllimport) int __stdcall CopyFileA(const char *, const char *, int);

#define mkdir(path, mode) _mkdir(path)
static inline int kp_setenv(const char *k, const char *v){ return _putenv_s(k, v); }
#define setenv(k, v, o) kp_setenv(k, v)
#define unsetenv(k)     kp_setenv(k, "")             /* Windows: empty means gone */
static inline char *kp_realpath(const char *path, char *out){
    if(!_fullpath(out, path, PATH_MAX) || _access(out, 0)) return NULL;
    for(char *p = out; *p; p++) if(*p == '\\') *p = '/';
    return out;
}
#define realpath(a, b) kp_realpath(a, b)
static inline int clonefile(const char *from, const char *to, int flags){
    (void)flags;
    if(CopyFileA(from, to, 1)) return 0;
    errno = _access(to, 0) ? EIO : EEXIST;
    return -1;
}
/* unlike POSIX, the C library will not rename over an existing file */
__declspec(dllimport) int __stdcall MoveFileExA(const char *, const char *, unsigned long);
static inline int kp_rename(const char *from, const char *to){ return MoveFileExA(from, to, 1 /* replace */) ? 0 : -1; }
#define rename(a, b) kp_rename(a, b)
static inline int symlink(const char *from, const char *to){ return CopyFileA(from, to, 1) ? 0 : -1; }
#endif
