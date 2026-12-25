// SPDX-License-Identifier: GPL-2.0-or-later
#import <GameController/GameController.h>
#include <stdatomic.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "MobileLifecycle.h"
#include "FirstBattleReplay.h"
#include "../../src/runtime_pad_types.h"

extern const char *runtime_symbol(const char *name);
static atomic_bool initialized, opened;
static __weak GCDeviceLight *activeLight;
static GCColor *originalColor;

#ifdef GOW3_IOS_PLAY
#import <CoreHaptics/CoreHaptics.h>
// One atomic snapshot prevents a multi-touch change from splitting across reads.
static _Atomic uint64_t virtualState = UINT64_C(0x8080808000000000);
static _Atomic uint32_t virtualTapButtons;
#if G3_SHADOW_METADATA_SCOUT && !TARGET_OS_IOS
static _Atomic unsigned padAuditVersion,padAuditPoll;
static BOOL padAuditEnabled(void) {
    const char *v=getenv("G3_PAD_DELIVERY_AUDIT");
    const char *scout=getenv("G3_SHADOW_FEET_CENSUS");
    return v && !strcmp(v,"1") && scout && !strcmp(scout,"1");
}
#endif
void g3_queue_pad_tap(uint32_t button) { atomic_fetch_or(&virtualTapButtons,button); }
void g3_clear_pad_taps(void) { atomic_store(&virtualTapButtons,0); }
void g3_set_pad(uint32_t buttons, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry) {
#if G3_SHADOW_METADATA_SCOUT && !TARGET_OS_IOS
    const BOOL audit=padAuditEnabled();
    if(audit) atomic_fetch_add(&padAuditVersion,1);
#endif
    virtualState = buttons | (uint64_t)lx<<32 | (uint64_t)ly<<40 | (uint64_t)rx<<48 | (uint64_t)ry<<56;
#if G3_SHADOW_METADATA_SCOUT && !TARGET_OS_IOS
    if(audit) {
        unsigned seq=(atomic_fetch_add(&padAuditVersion,1)+1)/2;
        if(seq<=64) fprintf(stderr,"pad-audit publish ticket=%u buttons=%x\n",seq,buttons);
    }
#endif
}
#endif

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

#ifdef GOW3_IOS_PLAY
static int32_t vibrate(int32_t handle, const uint8_t *motors) {
    if (handle != PAD_HANDLE || !opened) return ERR_INVALID_HANDLE;
    if (!motors) return ERR_INVALID_ARG;
    @autoreleasepool {
        static __weak GCDeviceHaptics *active;
        static CHHapticEngine *engine;
        static id<CHHapticPatternPlayer> player;
        @synchronized (GCController.class) {
            GCDeviceHaptics *device = currentPad().controller.haptics;
            [player stopAtTime:CHHapticTimeImmediate error:nil];
            player = nil;
            if (!device || !(motors[0] | motors[1])) return 0;
            if (active != device || !engine) {
                active = device;
                engine = [device createEngineWithLocality:GCHapticsLocalityDefault];
            }
            if ([engine startAndReturnError:nil]) {
                float power = MAX(motors[0], motors[1]);
                NSArray *params = @[
                    [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity
                                                                  value:power/255.f],
                    [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness
                                                                  value:motors[1]/power]];
                CHHapticEvent *event = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
                    parameters:params relativeTime:0 duration:1];
                CHHapticPattern *pattern = [[CHHapticPattern alloc] initWithEvents:@[event] parameters:@[] error:nil];
                if (pattern) player = [engine createPlayerWithPattern:pattern error:nil];
                [player startAtTime:CHHapticTimeImmediate error:nil];
            }
        }
    }
    return 0;
}
#endif

void g3_pad_restore(void) {
#ifdef GOW3_IOS_PLAY
    vibrate(PAD_HANDLE,(const uint8_t[]){0,0});
#endif
    resetLight(PAD_HANDLE);
}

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
#if TARGET_OS_IOS
    if (!g3_mobile_state().active) {
        *out=(PadData){.left_x=128,.left_y=128,.right_x=128,.right_y=128,.orientation={0,0,0,1},
                      .timestamp=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000,.connected=1,.connected_count=1};
        return 0;
    }
#endif
    @autoreleasepool {
        GCExtendedGamepad *pad = currentPad();
        *out = (PadData){.left_x=axis(pad.leftThumbstick.xAxis.value), .left_y=axis(-pad.leftThumbstick.yAxis.value),
                         .right_x=axis(pad.rightThumbstick.xAxis.value), .right_y=axis(-pad.rightThumbstick.yAxis.value),
                         .timestamp=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000, .orientation={0,0,0,1}};
#ifdef GOW3_IOS_PLAY
#if G3_SHADOW_METADATA_SCOUT && !TARGET_OS_IOS
        unsigned before=padAuditEnabled() ? atomic_load(&padAuditVersion) : 0;
#endif
        uint64_t input = virtualState;
#ifdef G3_IOS_FIRST_BATTLE
        uint64_t replay;
        if (g3FirstBattleRead(pad!=nil || input!=G3_BATTLE_NEUTRAL,&replay)) {
            *out=(PadData){.buttons=(uint32_t)replay,.left_x=replay>>32,.left_y=replay>>40,
                           .right_x=replay>>48,.right_y=replay>>56,.orientation={0,0,0,1},
                           .timestamp=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000,.connected=1,.connected_count=1};
            return 0;
        }
#endif
        uint32_t virtualButtons=(uint32_t)input | atomic_exchange(&virtualTapButtons,0);
        out->buttons=virtualButtons;
        if (!pad || (uint16_t)(input>>32)!=0x8080) {
            out->left_x = input>>32;
            out->left_y = input>>40;
        }
        if (!pad || (uint16_t)(input>>48)!=0x8080) {
            out->right_x = input>>48;
            out->right_y = input>>56;
        }
#else
        if (!pad) return 0;
#endif
        out->connected = out->connected_count = 1;
        out->l2 = (uint8_t)lrintf(pad.leftTrigger.value * 255);
        out->r2 = (uint8_t)lrintf(pad.rightTrigger.value * 255);
        if (out->buttons & BTN_L2) out->l2 = 255;
        if (out->buttons & BTN_R2) out->r2 = 255;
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
#if defined(GOW3_IOS_PLAY) && !TARGET_OS_OSX
        static atomic_bool playing, moving;
        // Inspect hardware before virtual axes can mask it. Leave guest values
        // and the existing button-takeover notification untouched.
        bool physicalMotion=pad && (fabsf(pad.leftThumbstick.xAxis.value)>.2f ||
            fabsf(pad.leftThumbstick.yAxis.value)>.2f ||
            fabsf(pad.rightThumbstick.xAxis.value)>.2f ||
            fabsf(pad.rightThumbstick.yAxis.value)>.2f);
        if (!atomic_exchange(&moving,physicalMotion) && physicalMotion) {
            dispatch_async(dispatch_get_main_queue(), ^{
                [NSNotificationCenter.defaultCenter postNotificationName:@"G3PhysicalStickActive" object:nil];
            });
        }
        bool active = pad && (out->buttons & ~virtualButtons);
        if (!atomic_exchange(&playing,active) && active) {
            dispatch_async(dispatch_get_main_queue(), ^{
                [NSNotificationCenter.defaultCenter postNotificationName:@"G3PhysicalPadActive" object:nil];
            });
        }
#endif
#if G3_SHADOW_METADATA_SCOUT && !TARGET_OS_IOS && defined(GOW3_IOS_PLAY)
        const unsigned after=before ? atomic_load(&padAuditVersion) : 0;
        if(before && before==after && !(before&1) && before/2<=64) {
            unsigned observed=atomic_load(&padAuditPoll);
            if(observed<before && atomic_compare_exchange_strong(&padAuditPoll,&observed,before))
                fprintf(stderr,"pad-audit delivered ticket=%u virtual=%x guest=%x physical=%d\n",
                        before/2,(unsigned)input,(unsigned)out->buttons,pad!=nil);
        }
#endif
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
#ifdef GOW3_IOS_PLAY
    BOOL connected = YES;
#else
    BOOL connected = currentPad() != nil;
#endif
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
#ifdef GOW3_IOS_PLAY
    if (!strcmp(symbol,"scePadSetVibration")) return (uintptr_t)vibrate;
#endif
    if (!strcmp(symbol,"scePadSetLightBar")) return (uintptr_t)setLight;
    if (!strcmp(symbol,"scePadResetLightBar")) return (uintptr_t)resetLight;
    return 0;
}
int runtime_pad_describe(void) { return currentPad() ? 1 : 0; }
void runtime_pad_report(void) { printf("GameController port open: %d\n",(int)opened); }
