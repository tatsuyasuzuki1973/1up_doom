/* glibc 2.29 on the cabinet exports no stat(); that came with 2.33. Forward to
 * the older __xstat. Build with the 32-bit struct stat (no _FILE_OFFSET_BITS). */
#include <sys/stat.h>
extern int __xstat(int, const char *, struct stat *);
extern int __fxstat(int, int, struct stat *);
extern int __lxstat(int, const char *, struct stat *);
__attribute__((visibility("hidden"))) int stat(const char *p, struct stat *b) { return __xstat(3, p, b); }
__attribute__((visibility("hidden"))) int fstat(int fd, struct stat *b) { return __fxstat(3, fd, b); }
__attribute__((visibility("hidden"))) int lstat(const char *p, struct stat *b) { return __lxstat(3, p, b); }

/* The 64-bit stat calls and the C23 entry points that newer headers use, again
 * forwarded to what glibc 2.29 has. The types are only passed through, so they
 * are taken as void *. */
#include <stdarg.h>
#include <stdio.h>
extern int __xstat64(int, const char *, void *);
extern int __fxstat64(int, int, void *);
extern int __lxstat64(int, const char *, void *);
extern int __fxstatat64(int, int, const char *, void *, int);
extern int __isoc99_vfscanf(FILE *, const char *, va_list);
extern unsigned long __strtoul_internal(const char *, char **, int, int);
__attribute__((visibility("hidden"))) int stat64(const char *p, void *b) { return __xstat64(3, p, b); }
__attribute__((visibility("hidden"))) int fstat64(int fd, void *b) { return __fxstat64(3, fd, b); }
__attribute__((visibility("hidden"))) int lstat64(const char *p, void *b) { return __lxstat64(3, p, b); }
__attribute__((visibility("hidden"))) int fstatat64(int d, const char *p, void *b, int f) { return __fxstatat64(3, d, p, b, f); }
__attribute__((visibility("hidden"))) int __isoc23_fscanf(FILE *s, const char *fmt, ...)
{ va_list ap; va_start(ap, fmt); int r = __isoc99_vfscanf(s, fmt, ap); va_end(ap); return r; }
__attribute__((visibility("hidden"))) unsigned long __isoc23_strtoul(const char *s, char **e, int b) { return __strtoul_internal(s, e, b, 0); }

/* fstatat() without the 64-bit layout, used by libretro-common's vfs. */
extern int __fxstatat(int, int, const char *, struct stat *, int);
__attribute__((visibility("hidden"))) int fstatat(int d, const char *p, struct stat *b, int f) { return __fxstatat(3, d, p, b, f); }
