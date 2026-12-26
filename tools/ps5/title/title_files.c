/*
 * The files of the PlayStation 5 title (an installed package).
 *
 * A package is read-only (/app0) and the title's writable folder (/download0) starts empty, while the game expects one
 * folder that holds its data and takes its settings, saves, logs and caches. TITLE_ROOT is that folder: what is written
 * goes there, what is not there is read from the package, and a listed folder shows both. The linker's --wrap sends the
 * program's own file calls here (tools/ps5/title/link.sh); a path outside TITLE_ROOT passes through.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define _GNU_SOURCE 1
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#ifndef TITLE_ROOT
#define TITLE_ROOT "/download0/silenthill"
#endif
#ifndef TITLE_PACKAGE
#define TITLE_PACKAGE "/app0"
#endif
#define PATH_BYTES 1024

int __real_open(const char *path, int flags, ...);
int __real_openat(int directory, const char *path, int flags, ...);
FILE *__real_fopen(const char *path, const char *mode);
int __real_stat(const char *path, struct stat *out);
int __real_access(const char *path, int mode);
int __real_statvfs(const char *path, struct statvfs *out);
int __real_mkdir(const char *path, mode_t mode);
int __real_rmdir(const char *path);
int __real_unlink(const char *path);
int __real_remove(const char *path);
int __real_rename(const char *from, const char *to);
int __real_truncate(const char *path, off_t length);
int __real_unlinkat(int directory, const char *path, int flag);
int __real_fstatat(int directory, const char *path, struct stat *out, int flag);
int __real_utimensat(int directory, const char *path, const struct timespec times[2], int flag);
DIR *__real_opendir(const char *path);
DIR *__real_fdopendir(int fd);
struct dirent *__real_readdir(DIR *stream);
void __real_rewinddir(DIR *stream);
int __real_closedir(DIR *stream);
int __real_dirfd(DIR *stream);

/* The path without "." and ".." and doubled slashes; a relative one is TITLE_ROOT's, the title's only folder. */
static bool
absolute(const char *path, char out[PATH_BYTES])
{
    if (!path || !*path) {
        errno = path ? ENOENT : EFAULT;
        return false;
    }
    size_t length = 0;
    out[0] = '\0';
    const char *parts[2] = {path[0] == '/' ? "" : TITLE_ROOT, path};
    for (int i = 0; i < 2; i++) {
        for (const char *p = parts[i]; *p;) {
            while (*p == '/')
                p++;
            const size_t n = strcspn(p, "/");
            if (n == 0 || (n == 1 && p[0] == '.')) {
                p += n;
                continue;
            }
            if (n == 2 && p[0] == '.' && p[1] == '.') {
                while (length > 0 && out[--length] != '/') {
                }
                out[length] = '\0';
            } else {
                if (length + n + 2 > PATH_BYTES) {
                    errno = ENAMETOOLONG;
                    return false;
                }
                out[length++] = '/';
                memcpy(out + length, p, n);
                length += n;
                out[length] = '\0';
            }
            p += n;
        }
    }
    if (length == 0)
        strcpy(out, "/");
    return true;
}

/* The same file in the package, for a path of TITLE_ROOT. */
static bool
packaged(const char *path, char out[PATH_BYTES])
{
    const size_t root = sizeof(TITLE_ROOT) - 1;
    if (strncmp(path, TITLE_ROOT, root) != 0 || (path[root] != '\0' && path[root] != '/'))
        return false;
    return snprintf(out, PATH_BYTES, "%s%s", TITLE_PACKAGE, path + root) < PATH_BYTES;
}

static bool
exists(const char *path)
{
    struct stat status;
    return __real_stat(path, &status) == 0;
}

/* Where an existing file is read: TITLE_ROOT's own, else the package's. */
static bool
for_reading(const char *path, char out[PATH_BYTES])
{
    char other[PATH_BYTES];
    if (!absolute(path, out))
        return false;
    if (packaged(out, other) && !exists(out) && exists(other))
        strcpy(out, other);
    return true;
}

/* The folders above a path of TITLE_ROOT that only the package has. */
static void
make_parents(const char *path)
{
    char folder[PATH_BYTES], other[PATH_BYTES];
    if (!packaged(path, other))
        return;
    strcpy(folder, path);
    char *slash = strrchr(folder, '/');
    if (!slash)
        return;
    *slash = '\0';
    if (exists(folder))
        return;
    for (char *p = folder + sizeof(TITLE_ROOT) - 1;; p++) {
        if (*p != '/' && *p != '\0')
            continue;
        const char end = *p;
        *p = '\0';
        struct stat status;
        const bool known = packaged(folder, other) && __real_stat(other, &status) == 0 && S_ISDIR(status.st_mode);
        if (!exists(folder) && (!known || __real_mkdir(folder, 0777) != 0))
            return;
        *p = end;
        if (end == '\0')
            return;
    }
}

/* Where a file is written; `keep`: its present contents matter, so the package's file is copied first. */
static bool
for_writing(const char *path, char out[PATH_BYTES], bool keep)
{
    char other[PATH_BYTES], partial[PATH_BYTES];
    if (!absolute(path, out))
        return false;
    make_parents(out);
    struct stat status;
    if (!keep || !packaged(out, other) || exists(out) || __real_stat(other, &status) != 0 || !S_ISREG(status.st_mode))
        return true;
    if (snprintf(partial, sizeof(partial), "%s.copy", out) >= (int)sizeof(partial)) {
        errno = ENAMETOOLONG;
        return false;
    }
    FILE *from = __real_fopen(other, "rb");
    FILE *to = from ? __real_fopen(partial, "wb") : NULL;
    bool good = from && to;
    char *buffer = good ? malloc(65536) : NULL;
    good = good && buffer;
    for (size_t n; good && (n = fread(buffer, 1, 65536, from)) > 0;)
        good = fwrite(buffer, 1, n, to) == n;
    good = good && !ferror(from);
    free(buffer);
    if (from)
        fclose(from);
    if (to && fclose(to) != 0)
        good = false;
    if (good && __real_rename(partial, out) == 0)
        return true;
    __real_unlink(partial);
    errno = EIO;
    return false;
}

/* What is to be removed or moved: the package's own files stay. */
static bool
for_removal(const char *path, char out[PATH_BYTES])
{
    char other[PATH_BYTES];
    if (!absolute(path, out))
        return false;
    if (packaged(out, other) && !exists(out)) {
        errno = exists(other) ? EROFS : ENOENT;
        return false;
    }
    return true;
}

static int
open_mapped(const char *path, int flags, mode_t mode)
{
    char at[PATH_BYTES];
    const bool writes = (flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC)) != 0;
    if (writes && (flags & O_CREAT) && (flags & O_EXCL)) {
        struct stat status;
        if (for_reading(path, at) && __real_stat(at, &status) == 0) {
            errno = EEXIST;
            return -1;
        }
    }
    if (!(writes ? for_writing(path, at, (flags & O_TRUNC) == 0) : for_reading(path, at)))
        return -1;
    return __real_open(at, flags, mode);
}

int
__wrap_open(const char *path, int flags, ...)
{
    int mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, int);
        va_end(args);
    }
    return open_mapped(path, flags, (mode_t)mode);
}

int
__wrap_openat(int directory, const char *path, int flags, ...)
{
    int mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, int);
        va_end(args);
    }
    if (directory == AT_FDCWD || (path && path[0] == '/'))
        return open_mapped(path, flags, (mode_t)mode);
    return __real_openat(directory, path, flags, mode);
}

FILE *
__wrap_fopen(const char *path, const char *mode)
{
    char at[PATH_BYTES];
    const bool writes = mode[0] != 'r' || strchr(mode, '+') != NULL;
    if (!(writes ? for_writing(path, at, mode[0] != 'w') : for_reading(path, at)))
        return NULL;
    return __real_fopen(at, mode);
}

int
__wrap_stat(const char *path, struct stat *out)
{
    char at[PATH_BYTES];
    return for_reading(path, at) ? __real_stat(at, out) : -1;
}

/* A title's folders hold no links, and the console refuses it lstat. */
int
__wrap_lstat(const char *path, struct stat *out)
{
    return __wrap_stat(path, out);
}

int
__wrap_access(const char *path, int mode)
{
    char at[PATH_BYTES];
    return for_reading(path, at) ? __real_access(at, mode) : -1;
}

int
__wrap_statvfs(const char *path, struct statvfs *out)
{
    char at[PATH_BYTES], other[PATH_BYTES];
    if (!absolute(path, at))
        return -1;
    /* The space for a file of TITLE_ROOT is the writable folder's, also when only the package has the path so far. */
    return __real_statvfs(packaged(at, other) && !exists(at) ? TITLE_ROOT : at, out);
}

int
__wrap_mkdir(const char *path, mode_t mode)
{
    char at[PATH_BYTES], other[PATH_BYTES];
    if (!absolute(path, at))
        return -1;
    if (packaged(at, other) && !exists(at) && exists(other)) {
        errno = EEXIST;
        return -1;
    }
    make_parents(at);
    return __real_mkdir(at, mode);
}

int
__wrap_rmdir(const char *path)
{
    char at[PATH_BYTES];
    return for_removal(path, at) ? __real_rmdir(at) : -1;
}

int
__wrap_unlink(const char *path)
{
    char at[PATH_BYTES];
    return for_removal(path, at) ? __real_unlink(at) : -1;
}

int
__wrap_unlinkat(int directory, const char *path, int flag)
{
    if (directory != AT_FDCWD && path && path[0] != '/')
        return __real_unlinkat(directory, path, flag);
    return (flag & AT_REMOVEDIR) ? __wrap_rmdir(path) : __wrap_unlink(path);
}

int
__wrap_fstatat(int directory, const char *path, struct stat *out, int flag)
{
    if (directory != AT_FDCWD && path && path[0] != '/')
        return __real_fstatat(directory, path, out, flag);
    return __wrap_stat(path, out);
}

int
__wrap_remove(const char *path)
{
    char at[PATH_BYTES];
    struct stat status;
    if (!for_removal(path, at) || __real_stat(at, &status) != 0)
        return -1;
    return S_ISDIR(status.st_mode) ? __real_rmdir(at) : __real_unlink(at);
}

int
__wrap_rename(const char *from, const char *to)
{
    char source[PATH_BYTES], target[PATH_BYTES];
    if (!for_removal(from, source) || !for_writing(to, target, false))
        return -1;
    return __real_rename(source, target);
}

int
__wrap_truncate(const char *path, off_t length)
{
    char at[PATH_BYTES];
    return for_writing(path, at, true) ? __real_truncate(at, length) : -1;
}

int
__wrap_utimensat(int directory, const char *path, const struct timespec times[2], int flag)
{
    char at[PATH_BYTES];
    if (directory != AT_FDCWD && path && path[0] != '/')
        return __real_utimensat(directory, path, times, flag);
    return for_writing(path, at, true) ? __real_utimensat(AT_FDCWD, at, times, flag) : -1;
}

/* The title has one working folder and no other can be entered (the console's getcwd faults in a title). */
int
__wrap_chdir(const char *path)
{
    char at[PATH_BYTES];
    if (!absolute(path, at))
        return -1;
    if (strcmp(at, TITLE_ROOT) == 0)
        return 0;
    errno = EACCES;
    return -1;
}

char *
__wrap_getcwd(char *buffer, size_t size)
{
    if (!buffer)
        return strdup(TITLE_ROOT);
    if (size < sizeof(TITLE_ROOT)) {
        errno = ERANGE;
        return NULL;
    }
    return strcpy(buffer, TITLE_ROOT);
}

/* The path the program goes on using, not where the file lies. */
char *
__wrap_realpath(const char *path, char *resolved)
{
    char at[PATH_BYTES];
    struct stat status;
    if (!absolute(path, at) || __wrap_stat(at, &status) != 0)
        return NULL;
    return resolved ? strcpy(resolved, at) : strdup(at);
}

/* A folder's stream: TITLE_ROOT's entries, then the package's that TITLE_ROOT does not have. */
struct folder {
    DIR *own, *package;
    bool in_package;
    char path[PATH_BYTES];
};

DIR *
__wrap_opendir(const char *path)
{
    char at[PATH_BYTES], other[PATH_BYTES];
    if (!absolute(path, at))
        return NULL;
    struct folder *folder = calloc(1, sizeof(*folder));
    if (!folder)
        return NULL;
    strcpy(folder->path, at);
    /* Asked first: the platform's opendir opens through __wrap_open, which would answer with the package's folder. */
    const bool own = exists(at), both = packaged(at, other);
    if (own || !both)
        folder->own = __real_opendir(at);
    if (both && (folder->own || !own))
        folder->package = __real_opendir(other);
    if (!folder->own && !folder->package) {
        const int why = errno;
        free(folder);
        errno = why;
        return NULL;
    }
    return (DIR *)folder;
}

DIR *
__wrap_fdopendir(int fd)
{
    struct folder *folder = calloc(1, sizeof(*folder));
    if (!folder)
        return NULL;
    folder->own = __real_fdopendir(fd);
    if (!folder->own) {
        const int why = errno;
        free(folder);
        errno = why;
        return NULL;
    }
    return (DIR *)folder;
}

struct dirent *
__wrap_readdir(DIR *stream)
{
    struct folder *folder = (struct folder *)stream;
    if (!folder->in_package) {
        struct dirent *entry = folder->own ? __real_readdir(folder->own) : NULL;
        if (entry || !folder->package)
            return entry;
        folder->in_package = true;
    }
    for (;;) {
        struct dirent *entry = __real_readdir(folder->package);
        if (!entry || !folder->own)
            return entry;
        char at[PATH_BYTES];
        const int kept = errno;
        const bool shown = strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0 ||
                           (snprintf(at, sizeof(at), "%s/%s", folder->path, entry->d_name) < (int)sizeof(at) &&
                            exists(at));
        errno = kept;
        if (!shown)
            return entry;
    }
}

void
__wrap_rewinddir(DIR *stream)
{
    struct folder *folder = (struct folder *)stream;
    folder->in_package = false;
    if (folder->own)
        __real_rewinddir(folder->own);
    if (folder->package)
        __real_rewinddir(folder->package);
}

int
__wrap_closedir(DIR *stream)
{
    struct folder *folder = (struct folder *)stream;
    int result = folder->own ? __real_closedir(folder->own) : 0;
    if (folder->package && __real_closedir(folder->package) != 0)
        result = -1;
    free(folder);
    return result;
}

int
__wrap_dirfd(DIR *stream)
{
    struct folder *folder = (struct folder *)stream;
    return __real_dirfd(folder->own ? folder->own : folder->package);
}
