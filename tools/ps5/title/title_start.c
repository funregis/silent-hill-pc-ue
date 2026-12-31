/*
 * What the PlayStation 5 title does before the game's main, and the C library calls a title cannot make.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define _GNU_SOURCE 1
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan_core.h>

#include <ps5platform/klog.h>

#define TITLE_ROOT "/download0/silenthill"

int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *path, const char *const *argv);
int ps5_mkstemps(char *pattern, int suffix); /* the platform layer's */
int __real_mkdir(const char *path, mode_t mode);

extern PFN_vkGetInstanceProcAddr SDL_PS5_LinkedVulkan;
/* The entry RADV has for a loader: the game itself uses the plain name for its own table of functions (volk). */
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *name);

/* The game takes its folder from SDL's base path. */
const char *
__wrap_SDL_GetBasePath(void)
{
    return TITLE_ROOT "/";
}

/* Before the game's own constructors, some of which read files. */
__attribute__((constructor(101))) static void
title_start(void)
{
    (void)__real_mkdir(TITLE_ROOT, 0777);
    (void)ps5_klog_capture_stderr("[SilentHillPC] ");
    fprintf(stderr, "title: starts, files in %s: %s\n", TITLE_ROOT, access(TITLE_ROOT, W_OK) == 0 ? "yes" : "no");
    setenv("MESA_SHADER_CACHE_DIR", TITLE_ROOT "/radv-shader-cache", 1);
    SDL_PS5_LinkedVulkan = (PFN_vkGetInstanceProcAddr)vk_icdGetInstanceProcAddr(NULL, "vkGetInstanceProcAddr");
    (void)sceSystemServiceHideSplashScreen();
}

/* main came back: only the shell can close a title, which else counts as crashed. */
void
catchReturnFromMain(int status)
{
    fprintf(stderr, "title: exit status %d\n", status);
    fflush(NULL);
    exit(status); /* the game's exit hook asks the shell (engine/app/restart.cpp) */
}

/* The rest: names the SDK's stubs have and no module a title loads exports, so their first call would jump to
 * address 0. link.sh binds each to its title_ answer. */

int
title_isatty(int fd)
{
    (void)fd;
    errno = ENOTTY;
    return 0;
}

int
title_no_process(void)
{
    errno = ENOSYS;
    return -1;
}

/* posix_spawn and its helpers return the error itself. */
int
title_no_spawn(void)
{
    return ENOSYS;
}

int
title_getresid(unsigned *real, unsigned *effective, unsigned *saved)
{
    *real = *effective = *saved = 0;
    return 0;
}

int
title_dl_iterate_phdr(int (*callback)(void *, size_t, void *), void *data)
{
    (void)callback;
    (void)data;
    return 0;
}

int
title_fchown(int fd, unsigned owner, unsigned group)
{
    (void)fd;
    (void)owner;
    (void)group;
    return 0;
}

long
title_pathconf(const char *path, int name)
{
    (void)path;
    if (name == _PC_NAME_MAX)
        return 255;
    if (name == _PC_PATH_MAX)
        return 1024;
    errno = EINVAL;
    return -1;
}

/* Lua's io.tmpfile and os.tmpname: a title has no folder for temporary files. */
FILE *
title_tmpfile(void)
{
    errno = ENOSYS;
    return NULL;
}

char *
title_tmpnam(char *out)
{
    (void)out;
    errno = ENOSYS;
    return NULL;
}

/* A title's folders hold no links. */
long
title_readlink(const char *path, char *out, size_t size)
{
    (void)path;
    (void)out;
    (void)size;
    errno = EINVAL;
    return -1;
}

int
title_mkstemp(char *pattern)
{
    return ps5_mkstemps(pattern, 0);
}

/* The size of the longest character, a function in FreeBSD's headers and a variable in the console's library. */
extern int __mb_cur_max;

int
title_mb_cur_max(void)
{
    return __mb_cur_max;
}

/* The payload SDK's start-up code has it; only SDL's own base path, not used here, asks. */
const char **
title_getargv(void)
{
    return NULL;
}

void *
title_dlopen(const char *path, int mode)
{
    (void)path;
    (void)mode;
    return NULL;
}

void *
title_dlsym(void *handle, const char *name)
{
    (void)handle;
    (void)name;
    return NULL;
}

int
title_dlclose(void *handle)
{
    (void)handle;
    return 0;
}

char *
title_dlerror(void)
{
    static char why[] = "an installed title loads no library";
    return why;
}
