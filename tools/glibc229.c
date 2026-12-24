/* 本体の glibc 2.29 には stat() の 本体が 無い（2.33 から）。昔の 入口 __xstat に つなぐ。
 * 32bit の struct stat（_FILE_OFFSET_BITS なし）で 作る こと。 */
#include <sys/stat.h>
extern int __xstat(int, const char *, struct stat *);
extern int __fxstat(int, int, struct stat *);
extern int __lxstat(int, const char *, struct stat *);
__attribute__((visibility("hidden"))) int stat(const char *p, struct stat *b) { return __xstat(3, p, b); }
__attribute__((visibility("hidden"))) int fstat(int fd, struct stat *b) { return __fxstat(3, fd, b); }
__attribute__((visibility("hidden"))) int lstat(const char *p, struct stat *b) { return __lxstat(3, p, b); }

/* 2026-12-19 追加（MAME 2003-Plus 用）：64bit 版の stat と、新しい ヘッダが 呼ぶ C23 の 入口。
 * 本体の glibc 2.29 に ある 昔の 入口へ つなぐ。型は 中身を 触らないので void * で 受ける。 */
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
