// SPDX-License-Identifier: GPL-2.0-or-later
#import <GameController/GameController.h>
#include <stdatomic.h>
#include <time.h>
#include "../../src/runtime_pad_types.h"

extern const char *runtime_symbol(const char *name);
static atomic_bool initialized, opened;
static __weak GCDeviceLight *activeLight;
static GCColor *originalColor;

static GCExtendedGamepad *currentPad(void) {
    GCExtendedGamepad *pad = GCController.current.extendedGamepad;
    if (pad) return pad;
    for (GCController *controller in GCController.controllers) {
        if (controller.extendedGamepad) return controller.extendedGamepad;
    }
    return nil;
}

static int32_t initPad(void) {
    (void)GCController.controllers;
    initialized = true;
    return 0;
}

static int32_t openPad(int32_t user, int32_t type, int32_t index, const void *options) {
    (void)options;
    if (!initialized) return ERR_NOT_INITIALIZED;
    if (user != 1 || (type && type != 2) || index) return ERR_INVALID_ARG;
    if (atomic_exchange(&opened,true)) return ERR_ALREADY_OPENED;
    puts("iOS GameController: user 1 opened the controller port");
    return PAD_HANDLE;
}

static int32_t resetLight(int32_t handle) {
    if (handle != PAD_HANDLE || !opened) return ERR_INVALID_HANDLE;
    @synchronized (GCController.class) {
        if (originalColor) activeLight.color = originalColor;
        originalColor = nil;
        activeLight = nil;
    }
    return 0;
}

static int32_t setLight(int32_t handle, const uint8_t *rgb) {
    if (handle != PAD_HANDLE || !opened) return ERR_INVALID_HANDLE;
    if (!rgb) return ERR_INVALID_ARG;
    @synchronized (GCController.class) {
        GCDeviceLight *light = currentPad().controller.light;
        if (light != activeLight) {
            if (originalColor) activeLight.color = originalColor;
            originalColor = light.color;
            activeLight = light;
        }
        if (light) light.color = [[GCColor alloc] initWithRed:rgb[0]/255.f green:rgb[1]/255.f blue:rgb[2]/255.f];
    }
    return 0;
}

void g3_pad_restore(void) { resetLight(PAD_HANDLE); }

static int32_t closePad(int32_t handle) {
    int32_t error = resetLight(handle);
    if (!error) opened = false;
    return error;
}

static uint8_t axis(float value) {
    return (uint8_t)lrintf(fminf(255, fmaxf(0, (value+1) * 127.5f)));
}

static int32_t readState(int32_t handle, PadData *out) {
    if (handle != PAD_HANDLE || !opened) return ERR_INVALID_HANDLE;
    if (!out) return ERR_INVALID_ARG;
    @autoreleasepool {
        GCExtendedGamepad *pad = currentPad();
        *out = (PadData){.left_x=axis(pad.leftThumbstick.xAxis.value), .left_y=axis(-pad.leftThumbstick.yAxis.value),
                         .right_x=axis(pad.rightThumbstick.xAxis.value), .right_y=axis(-pad.rightThumbstick.yAxis.value),
                         .timestamp=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000, .orientation={0,0,0,1}};
        if (!pad) return 0;
        out->connected = out->connected_count = 1;
        out->l2 = (uint8_t)lrintf(pad.leftTrigger.value * 255);
        out->r2 = (uint8_t)lrintf(pad.rightTrigger.value * 255);
#define BUTTON(key, mask) if (pad.key.isPressed) out->buttons |= mask
        BUTTON(buttonA,BTN_CROSS);
        BUTTON(buttonB,BTN_CIRCLE);
        BUTTON(buttonX,BTN_SQUARE);
        BUTTON(buttonY,BTN_TRIANGLE);
        BUTTON(buttonMenu,BTN_OPTIONS);
        BUTTON(buttonOptions,BTN_TOUCHPAD);
        BUTTON(dpad.up,BTN_UP);
        BUTTON(dpad.down,BTN_DOWN);
        BUTTON(dpad.left,BTN_LEFT);
        BUTTON(dpad.right,BTN_RIGHT);
        BUTTON(leftShoulder,BTN_L1);
        BUTTON(rightShoulder,BTN_R1);
        BUTTON(leftTrigger,BTN_L2);
        BUTTON(rightTrigger,BTN_R2);
        BUTTON(leftThumbstickButton,BTN_L3);
        BUTTON(rightThumbstickButton,BTN_R3);
#undef BUTTON
    }
    return 0;
}

static int32_t readPad(int32_t handle, PadData *data, int count) {
    if (count < 1 || count > 64) return ERR_INVALID_ARG;
    int32_t error = readState(handle,data);
    return error ? error : 1;
}

static int32_t information(int32_t handle, ControllerInfo *out) {
    if (handle != PAD_HANDLE || !opened) return ERR_INVALID_HANDLE;
    if (!out) return ERR_INVALID_ARG;
    BOOL connected = currentPad() != nil;
    *out = (ControllerInfo){.pixel_density=44.86f, .resolution_x=1920, .resolution_y=943,
                            .dead_zone_left=2, .dead_zone_right=2,
                            .connected_count=connected, .connected=connected};
    return 0;
}

uintptr_t runtime_pad_resolve(const char *name) {
    const char *symbol = runtime_symbol(name);
    if (!symbol) return 0;
    if (!strcmp(symbol,"scePadInit")) return (uintptr_t)initPad;
    if (!strcmp(symbol,"scePadOpen")) return (uintptr_t)openPad;
    if (!strcmp(symbol,"scePadClose")) return (uintptr_t)closePad;
    if (!strcmp(symbol,"scePadRead")) return (uintptr_t)readPad;
    if (!strcmp(symbol,"scePadReadState")) return (uintptr_t)readState;
    if (!strcmp(symbol,"scePadGetControllerInformation")) return (uintptr_t)information;
    if (!strcmp(symbol,"scePadSetLightBar")) return (uintptr_t)setLight;
    if (!strcmp(symbol,"scePadResetLightBar")) return (uintptr_t)resetLight;
    return 0;
}
int runtime_pad_describe(void) { return currentPad() ? 1 : 0; }
void runtime_pad_report(void) { printf("GameController port open: %d\n",(int)opened); }
