/*
 * SDL3 video driver for the PlayStation 5 (homebrew).
 *
 * One display and one window that is the whole screen. Pictures reach the screen through Vulkan only: Mesa's RADV
 * (libvulkan.so.1 of ps5-payload-dev's pacbrew packages, beside the program) presents 3840x2160 on a VK_KHR_display
 * surface and opens VideoOut itself, so this driver never does.
 *
 * After the SDL2 driver of ps5-payload-dev (https://github.com/ps5-payload-dev/SDL) and its Mesa patch, and the SDL3
 * driver of PS5_Dusklight (https://github.com/griches/PS5_Dusklight).
 *
 * SPDX-License-Identifier: Zlib
 */
#include "SDL_internal.h"

#ifdef SDL_VIDEO_DRIVER_PS5

#include <dlfcn.h>

#include "events/SDL_events_c.h"
#include "events/SDL_keyboard_c.h"
#include "video/SDL_sysvideo.h"
#include "video/SDL_vulkan_internal.h"

int sceSystemServiceHideSplashScreen(void);

/* The size of RADV's swapchain on the console (wsi_common_videoout.c). */
#define PS5_OUTPUT_WIDTH  3840
#define PS5_OUTPUT_HEIGHT 2160

#define PS5_VULKAN_LIBRARY "libvulkan.so.1"

static bool PS5_VideoInit(SDL_VideoDevice *_this)
{
    SDL_DisplayMode mode;

    sceSystemServiceHideSplashScreen();

    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    mode.w = PS5_OUTPUT_WIDTH;
    mode.h = PS5_OUTPUT_HEIGHT;
    mode.refresh_rate = 60.0f;
    return SDL_AddBasicVideoDisplay(&mode) != 0;
}

static void PS5_VideoQuit(SDL_VideoDevice *_this)
{
}

static void PS5_PumpEvents(SDL_VideoDevice *_this)
{
}

static bool PS5_CreateWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID props)
{
    window->x = window->floating.x = 0;
    window->y = window->floating.y = 0;
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_RESIZED, PS5_OUTPUT_WIDTH, PS5_OUTPUT_HEIGHT);
    /* The window is the screen and always has the focus. */
    SDL_SetKeyboardFocus(window);
    return true;
}

static void PS5_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    if (SDL_GetKeyboardFocus() == window) {
        SDL_SetKeyboardFocus(NULL);
    }
}

static bool PS5_SetWindowPosition(SDL_VideoDevice *_this, SDL_Window *window)
{
    return true;
}

static void PS5_SetWindowSize(SDL_VideoDevice *_this, SDL_Window *window)
{
    /* The window stays the screen, whatever size is asked for. */
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_RESIZED, PS5_OUTPUT_WIDTH, PS5_OUTPUT_HEIGHT);
}

static void PS5_GetWindowSizeInPixels(SDL_VideoDevice *_this, SDL_Window *window, int *w, int *h)
{
    *w = PS5_OUTPUT_WIDTH;
    *h = PS5_OUTPUT_HEIGHT;
}

static SDL_FullscreenResult PS5_SetWindowFullscreen(SDL_VideoDevice *_this, SDL_Window *window,
                                                    SDL_VideoDisplay *display, SDL_FullscreenOp fullscreen)
{
    return SDL_FULLSCREEN_SUCCEEDED;
}

#ifdef SDL_VIDEO_VULKAN

/* RADV is the whole of libvulkan.so.1 on the console: there is no loader in front of it. It is opened once for the
 * process: it holds VideoOut until the process ends, and the SDK's run-time linker gives a second dlopen a copy of its
 * own unless the first was RTLD_GLOBAL. */
static void *ps5_radv;

/* The entry of a driver linked into the program, which sets it before SDL starts: an installed title has no run-time
 * linker for a library of its own (tools/ps5/title/title_start.c). */
PFN_vkGetInstanceProcAddr SDL_PS5_LinkedVulkan;

static bool PS5_Vulkan_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    PFN_vkGetInstanceProcAddr get_proc;
    PFN_vkEnumerateInstanceExtensionProperties enumerate;
    VkExtensionProperties *extensions;
    Uint32 count = 0;
    bool has_surface = false, has_display = false;

    if (_this->vulkan_config.loader_handle) {
        return true;
    }
    if (!path) {
        path = SDL_GetHint(SDL_HINT_VULKAN_LIBRARY);
    }
    if (!path) {
        path = PS5_VULKAN_LIBRARY;
    }
    if (SDL_PS5_LinkedVulkan) {
        ps5_radv = (void *)&SDL_PS5_LinkedVulkan;
    }
    if (!ps5_radv) {
        ps5_radv = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
        if (!ps5_radv) {
            const char *why = dlerror();
            return SDL_SetError("%s: %s", path, why ? why : "cannot be loaded");
        }
    }
    SDL_strlcpy(_this->vulkan_config.loader_path, path, SDL_arraysize(_this->vulkan_config.loader_path));

    get_proc = SDL_PS5_LinkedVulkan;
    if (!get_proc) {
        get_proc = (PFN_vkGetInstanceProcAddr)dlsym(ps5_radv, "vkGetInstanceProcAddr");
    }
    if (!get_proc) {
        return SDL_SetError("no vkGetInstanceProcAddr in %s", path);
    }
    _this->vulkan_config.vkGetInstanceProcAddr = (void *)get_proc;
    enumerate = (PFN_vkEnumerateInstanceExtensionProperties)get_proc(VK_NULL_HANDLE,
                                                                     "vkEnumerateInstanceExtensionProperties");
    _this->vulkan_config.vkEnumerateInstanceExtensionProperties = (void *)enumerate;
    if (!enumerate) {
        return SDL_SetError("no vkEnumerateInstanceExtensionProperties in %s", path);
    }
    extensions = SDL_Vulkan_CreateInstanceExtensionsList(enumerate, &count);
    if (!extensions) {
        return false;
    }
    for (Uint32 i = 0; i < count; i++) {
        if (SDL_strcmp(extensions[i].extensionName, VK_KHR_SURFACE_EXTENSION_NAME) == 0) {
            has_surface = true;
        } else if (SDL_strcmp(extensions[i].extensionName, VK_KHR_DISPLAY_EXTENSION_NAME) == 0) {
            has_display = true;
        }
    }
    SDL_free(extensions);
    if (!has_surface || !has_display) {
        return SDL_SetError("%s has no VK_KHR_surface or VK_KHR_display", path);
    }
    _this->vulkan_config.loader_handle = (SDL_SharedObject *)ps5_radv;
    return true;
}

static void PS5_Vulkan_UnloadLibrary(SDL_VideoDevice *_this)
{
    /* It stays loaded (ps5_radv). */
}

static char const *const *PS5_Vulkan_GetInstanceExtensions(SDL_VideoDevice *_this, Uint32 *count)
{
    static const char *const extensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME };
    if (count) {
        *count = SDL_arraysize(extensions);
    }
    return extensions;
}

static bool PS5_Vulkan_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, VkInstance instance,
                                     const struct VkAllocationCallbacks *allocator, VkSurfaceKHR *surface)
{
    if (!_this->vulkan_config.loader_handle) {
        return SDL_SetError("Vulkan is not loaded");
    }
    return SDL_Vulkan_Display_CreateSurface(_this->vulkan_config.vkGetInstanceProcAddr, instance, allocator, surface);
}

static void PS5_Vulkan_DestroySurface(SDL_VideoDevice *_this, VkInstance instance, VkSurfaceKHR surface,
                                      const struct VkAllocationCallbacks *allocator)
{
    if (_this->vulkan_config.loader_handle) {
        SDL_Vulkan_DestroySurface_Internal(_this->vulkan_config.vkGetInstanceProcAddr, instance, surface, allocator);
    }
}

#endif // SDL_VIDEO_VULKAN

static void PS5_DeleteDevice(SDL_VideoDevice *device)
{
    SDL_free(device);
}

static SDL_VideoDevice *PS5_CreateDevice(void)
{
    SDL_VideoDevice *device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(SDL_VideoDevice));
    if (!device) {
        return NULL;
    }
    device->VideoInit = PS5_VideoInit;
    device->VideoQuit = PS5_VideoQuit;
    device->PumpEvents = PS5_PumpEvents;
    device->CreateSDLWindow = PS5_CreateWindow;
    device->DestroyWindow = PS5_DestroyWindow;
    device->SetWindowPosition = PS5_SetWindowPosition;
    device->SetWindowSize = PS5_SetWindowSize;
    device->GetWindowSizeInPixels = PS5_GetWindowSizeInPixels;
    device->SetWindowFullscreen = PS5_SetWindowFullscreen;
#ifdef SDL_VIDEO_VULKAN
    device->Vulkan_LoadLibrary = PS5_Vulkan_LoadLibrary;
    device->Vulkan_UnloadLibrary = PS5_Vulkan_UnloadLibrary;
    device->Vulkan_GetInstanceExtensions = PS5_Vulkan_GetInstanceExtensions;
    device->Vulkan_CreateSurface = PS5_Vulkan_CreateSurface;
    device->Vulkan_DestroySurface = PS5_Vulkan_DestroySurface;
#endif
    device->free = PS5_DeleteDevice;
    device->device_caps = VIDEO_DEVICE_CAPS_FULLSCREEN_ONLY;
    return device;
}

VideoBootStrap PS5_bootstrap = {
    "ps5", "PlayStation 5 video driver",
    PS5_CreateDevice,
    NULL, // no ShowMessageBox implementation
    false
};

#endif // SDL_VIDEO_DRIVER_PS5
