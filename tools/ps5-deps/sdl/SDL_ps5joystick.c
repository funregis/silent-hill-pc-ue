/*
 * SDL3 joystick driver for the PlayStation 5 (homebrew).
 *
 * One controller for each signed-in user, up to four, read through ScePad. Each reports itself as a DualSense, so a
 * program shows the PlayStation button names. The CREATE button belongs to the console: the touch pad's click is
 * "back" as well as the touch pad.
 *
 * After the SDL2 driver of ps5-payload-dev (https://github.com/ps5-payload-dev/SDL).
 *
 * SPDX-License-Identifier: Zlib
 */
#include "SDL_internal.h"

#ifdef SDL_JOYSTICK_PS5

#include "joystick/SDL_joystick_c.h"
#include "joystick/SDL_sysjoystick.h"

#define PS5_MAX_USERS 4
#define PS5_NO_USER   (-1)
#define PS5_USER_SERVICE_ALREADY_INITIALISED ((int)0x80960003)
#define PS5_VIBRATION_MODE_COMPATIBLE 2

typedef struct
{
    uint16_t x, y;
    uint8_t finger;
    uint8_t pad[3];
} PS5_PadTouch;

typedef struct
{
    uint32_t buttons;
    uint8_t left_x, left_y, right_x, right_y;
    uint8_t l2, r2;
    uint16_t padding;
    float orientation[4];
    float angular_velocity[3];
    float acceleration[3];
    struct
    {
        uint8_t fingers;
        uint8_t pad1[3];
        uint32_t pad2;
        PS5_PadTouch touch[2];
    } touch;
    uint8_t connected;
    uint64_t timestamp;
    uint8_t extension[16];
    uint8_t count;
    uint8_t unknown[15];
    uint8_t reserve[128]; // room for a later, longer structure
} PS5_PadData;

typedef struct { uint8_t r, g, b, a; } PS5_PadColor;
typedef struct { uint8_t large_motor, small_motor; } PS5_PadVibration;

int scePadInit(void);
int scePadOpen(int user, int type, int index, void *param);
int scePadClose(int handle);
int scePadReadState(int handle, PS5_PadData *data);
int scePadSetLightBar(int handle, const PS5_PadColor *color);
int scePadSetVibrationMode(int handle, int mode);
int scePadSetVibration(int handle, const PS5_PadVibration *vibration);
int sceUserServiceInitialize(void *params);
int sceUserServiceGetLoginUserIdList(int users[PS5_MAX_USERS]);

/* Joystick buttons, in this order. */
static const uint32_t ps5_buttons[] = {
    0x004000, // 0 cross
    0x002000, // 1 circle
    0x008000, // 2 square
    0x001000, // 3 triangle
    0x000400, // 4 L1
    0x000800, // 5 R1
    0x000002, // 6 L3
    0x000004, // 7 R3
    0x000008, // 8 options
    0x100000, // 9 touch pad
    0x000010, // 10 up
    0x000040, // 11 down
    0x000080, // 12 left
    0x000020, // 13 right
};
#define PS5_BUTTONS ((int)SDL_arraysize(ps5_buttons))
#define PS5_AXES    6 // left x, left y, right x, right y, L2, R2

/* Set in `buttons` while the console itself takes the controller (its menus are open). */
#define PS5_PAD_INTERCEPTED 0x80000000u

typedef struct
{
    int user;
    int handle;
    SDL_JoystickID id; // 0: no controller here
    char path[24];     // "ps5-user:<user>", by which a program can open the user's other outputs
} PS5_Pad;

static PS5_Pad ps5_pads[PS5_MAX_USERS];
static bool ps5_pads_ready;

static PS5_Pad *PS5_PadAt(int device_index)
{
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        if (ps5_pads[i].id && device_index-- == 0) {
            return &ps5_pads[i];
        }
    }
    return NULL;
}

static PS5_Pad *PS5_PadOf(SDL_Joystick *joystick)
{
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        if (ps5_pads[i].id == joystick->instance_id) {
            return &ps5_pads[i];
        }
    }
    return NULL;
}

static void PS5_JoystickDetect(void)
{
    static Uint64 next_look;
    int users[PS5_MAX_USERS];
    const Uint64 now = SDL_GetTicks();

    if (!ps5_pads_ready || now < next_look) {
        return;
    }
    next_look = now + 500;
    if (sceUserServiceGetLoginUserIdList(users) != 0) {
        return;
    }
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        PS5_Pad *pad = &ps5_pads[i];
        if (users[i] == pad->user) {
            continue;
        }
        if (pad->id) {
            const SDL_JoystickID gone = pad->id;
            if (pad->handle >= 0) {
                scePadClose(pad->handle);
            }
            pad->handle = -1;
            pad->id = 0;
            SDL_PrivateJoystickRemoved(gone);
        }
        pad->user = users[i];
        if (users[i] != PS5_NO_USER) {
            pad->id = SDL_GetNextObjectID();
            (void)SDL_snprintf(pad->path, sizeof(pad->path), "ps5-user:%d", users[i]);
            SDL_PrivateJoystickAdded(pad->id);
        }
    }
}

static bool PS5_JoystickInit(void)
{
    int result;

    for (int i = 0; i < PS5_MAX_USERS; i++) {
        ps5_pads[i].user = PS5_NO_USER;
        ps5_pads[i].handle = -1;
        ps5_pads[i].id = 0;
    }
    result = sceUserServiceInitialize(NULL);
    if (result != 0 && result != PS5_USER_SERVICE_ALREADY_INITIALISED) {
        return SDL_SetError("sceUserServiceInitialize: 0x%08x", (unsigned)result);
    }
    result = scePadInit();
    if (result != 0) {
        return SDL_SetError("scePadInit: 0x%08x", (unsigned)result);
    }
    ps5_pads_ready = true;
    PS5_JoystickDetect();
    return true;
}

static int PS5_JoystickGetCount(void)
{
    int count = 0;
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        count += ps5_pads[i].id != 0;
    }
    return count;
}

static bool PS5_JoystickIsDevicePresent(Uint16 vendor_id, Uint16 product_id, Uint16 version, const char *name)
{
    return false;
}

static const char *PS5_JoystickGetDeviceName(int device_index)
{
    return "DualSense Wireless Controller";
}

static const char *PS5_JoystickGetDevicePath(int device_index)
{
    const PS5_Pad *pad = PS5_PadAt(device_index);
    return pad ? pad->path : NULL;
}

static int PS5_JoystickGetDeviceSteamVirtualGamepadSlot(int device_index)
{
    return -1;
}

static int PS5_JoystickGetDevicePlayerIndex(int device_index)
{
    const PS5_Pad *pad = PS5_PadAt(device_index);
    return pad ? (int)(pad - ps5_pads) : -1;
}

static void PS5_JoystickSetDevicePlayerIndex(int device_index, int player_index)
{
}

static SDL_GUID PS5_JoystickGetDeviceGUID(int device_index)
{
    /* Sony's DualSense, with a driver signature no entry of a mapping database has: the mapping is this driver's. */
    return SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_BLUETOOTH, 0x054c, 0x0ce6, 0, NULL,
                                  PS5_JoystickGetDeviceName(device_index), 'p', 0);
}

static SDL_JoystickID PS5_JoystickGetDeviceInstanceID(int device_index)
{
    const PS5_Pad *pad = PS5_PadAt(device_index);
    return pad ? pad->id : 0;
}

static bool PS5_JoystickOpen(SDL_Joystick *joystick, int device_index)
{
    PS5_Pad *pad = PS5_PadAt(device_index);
    const SDL_PropertiesID props = SDL_GetJoystickProperties(joystick);

    if (!pad) {
        return SDL_SetError("no controller %d", device_index);
    }
    if (pad->handle < 0) {
        const int handle = scePadOpen(pad->user, 0, 0, NULL);
        if (handle < 0) {
            return SDL_SetError("scePadOpen: 0x%08x", (unsigned)handle);
        }
        pad->handle = handle;
        (void)scePadSetVibrationMode(handle, PS5_VIBRATION_MODE_COMPATIBLE);
    }
    joystick->nbuttons = PS5_BUTTONS;
    joystick->naxes = PS5_AXES;
    joystick->nhats = 0;
    SDL_SetBooleanProperty(props, SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_JOYSTICK_CAP_RGB_LED_BOOLEAN, true);
    return true;
}

static bool PS5_JoystickRumble(SDL_Joystick *joystick, Uint16 low_frequency_rumble, Uint16 high_frequency_rumble)
{
    const PS5_Pad *pad = PS5_PadOf(joystick);
    const PS5_PadVibration vibration = { (uint8_t)(low_frequency_rumble >> 8), (uint8_t)(high_frequency_rumble >> 8) };
    int result;

    if (!pad || pad->handle < 0) {
        return SDL_SetError("the controller is gone");
    }
    result = scePadSetVibration(pad->handle, &vibration);
    return result == 0 ? true : SDL_SetError("scePadSetVibration: 0x%08x", (unsigned)result);
}

static bool PS5_JoystickRumbleTriggers(SDL_Joystick *joystick, Uint16 left, Uint16 right)
{
    return SDL_Unsupported();
}

static bool PS5_JoystickSetLED(SDL_Joystick *joystick, Uint8 red, Uint8 green, Uint8 blue)
{
    const PS5_Pad *pad = PS5_PadOf(joystick);
    const PS5_PadColor color = { red, green, blue, 255 };
    int result;

    if (!pad || pad->handle < 0) {
        return SDL_SetError("the controller is gone");
    }
    result = scePadSetLightBar(pad->handle, &color);
    return result == 0 ? true : SDL_SetError("scePadSetLightBar: 0x%08x", (unsigned)result);
}

static bool PS5_JoystickSendEffect(SDL_Joystick *joystick, const void *data, int size)
{
    return SDL_Unsupported();
}

static bool PS5_JoystickSetSensorsEnabled(SDL_Joystick *joystick, bool enabled)
{
    return SDL_Unsupported();
}

/* 0..255 to the whole range of an axis, 128 (a stick at rest) to 0. */
static Sint16 PS5_Stick(uint8_t value)
{
    const int centred = (int)value - 128;
    return (Sint16)(centred < 0 ? centred * 256 : centred * 32767 / 127);
}

static Sint16 PS5_Trigger(uint8_t value)
{
    return (Sint16)((int)value * 257 - 32768);
}

static void PS5_JoystickUpdate(SDL_Joystick *joystick)
{
    const PS5_Pad *pad = PS5_PadOf(joystick);
    const Uint64 timestamp = SDL_GetTicksNS();
    PS5_PadData data;

    if (!pad || pad->handle < 0) {
        return;
    }
    SDL_zero(data);
    if (scePadReadState(pad->handle, &data) != 0) {
        return;
    }
    if (!data.connected || (data.buttons & PS5_PAD_INTERCEPTED)) {
        /* Nothing is held on a controller that is off or belongs to the console's menus. */
        SDL_zero(data);
        data.left_x = data.left_y = data.right_x = data.right_y = 128;
    }
    for (int i = 0; i < PS5_BUTTONS; i++) {
        SDL_SendJoystickButton(timestamp, joystick, (Uint8)i, (data.buttons & ps5_buttons[i]) != 0);
    }
    SDL_SendJoystickAxis(timestamp, joystick, 0, PS5_Stick(data.left_x));
    SDL_SendJoystickAxis(timestamp, joystick, 1, PS5_Stick(data.left_y));
    SDL_SendJoystickAxis(timestamp, joystick, 2, PS5_Stick(data.right_x));
    SDL_SendJoystickAxis(timestamp, joystick, 3, PS5_Stick(data.right_y));
    SDL_SendJoystickAxis(timestamp, joystick, 4, PS5_Trigger(data.l2));
    SDL_SendJoystickAxis(timestamp, joystick, 5, PS5_Trigger(data.r2));
}

static void PS5_JoystickClose(SDL_Joystick *joystick)
{
    PS5_Pad *pad = PS5_PadOf(joystick);

    if (pad && pad->handle >= 0) {
        scePadClose(pad->handle);
        pad->handle = -1;
    }
}

static void PS5_JoystickQuit(void)
{
    ps5_pads_ready = false;
}

static bool PS5_JoystickGetGamepadMapping(int device_index, SDL_GamepadMapping *out)
{
    *out = (SDL_GamepadMapping){
        .a = { EMappingKind_Button, 0 },
        .b = { EMappingKind_Button, 1 },
        .x = { EMappingKind_Button, 2 },
        .y = { EMappingKind_Button, 3 },
        .leftshoulder = { EMappingKind_Button, 4 },
        .rightshoulder = { EMappingKind_Button, 5 },
        .leftstick = { EMappingKind_Button, 6 },
        .rightstick = { EMappingKind_Button, 7 },
        .start = { EMappingKind_Button, 8 },
        .back = { EMappingKind_Button, 9 },
        .dpup = { EMappingKind_Button, 10 },
        .dpdown = { EMappingKind_Button, 11 },
        .dpleft = { EMappingKind_Button, 12 },
        .dpright = { EMappingKind_Button, 13 },
        .leftx = { EMappingKind_Axis, 0 },
        .lefty = { EMappingKind_Axis, 1 },
        .rightx = { EMappingKind_Axis, 2 },
        .righty = { EMappingKind_Axis, 3 },
        .lefttrigger = { EMappingKind_Axis, 4 },
        .righttrigger = { EMappingKind_Axis, 5 },
    };
    return true;
}

SDL_JoystickDriver SDL_PS5_JoystickDriver = {
    PS5_JoystickInit,
    PS5_JoystickGetCount,
    PS5_JoystickDetect,
    PS5_JoystickIsDevicePresent,
    PS5_JoystickGetDeviceName,
    PS5_JoystickGetDevicePath,
    PS5_JoystickGetDeviceSteamVirtualGamepadSlot,
    PS5_JoystickGetDevicePlayerIndex,
    PS5_JoystickSetDevicePlayerIndex,
    PS5_JoystickGetDeviceGUID,
    PS5_JoystickGetDeviceInstanceID,
    PS5_JoystickOpen,
    PS5_JoystickRumble,
    PS5_JoystickRumbleTriggers,
    PS5_JoystickSetLED,
    PS5_JoystickSendEffect,
    PS5_JoystickSetSensorsEnabled,
    PS5_JoystickUpdate,
    PS5_JoystickClose,
    PS5_JoystickQuit,
    PS5_JoystickGetGamepadMapping,
};

#endif // SDL_JOYSTICK_PS5
