#include <vector>
#import <Cocoa/Cocoa.h>
#import <GameController/GameController.h>
#include "macos_input.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <atomic>
#import <CoreHaptics/CoreHaptics.h>

namespace reo::macos_input {
bool display_available() {
    uint32_t count=0;if(CGGetOnlineDisplayList(0,nullptr,&count)!=kCGErrorSuccess||!count)return false;
    std::vector<CGDirectDisplayID> displays(count);if(CGGetOnlineDisplayList(count,displays.data(),&count)!=kCGErrorSuccess)return false;
    for(uint32_t i=0;i<count;++i)if(!CGDisplayIsAsleep(displays[i]))return true;
    return false;
}

namespace {
std::mutex mutex;
std::array<DualShock2State, 2> controllers{};
DualShock2State keyboard{};
std::array<bool, 256> keys{}; // Accessed only on the AppKit thread.
bool focused = false;
std::atomic<uint32_t> motors{0};
struct Configuration {
    std::array<int, 16> key{51,6,7,36,13,2,1,0,20,21,18,19,15,14,49,12};
    std::array<int, 16> mapping{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    std::array<int,4> camera{126,125,123,124};
    bool swapSticks = false, invertRightY = false, modernControls = false;
    float deadzone = .15f;
    int device = -1; // -1 auto, -2 keyboard, otherwise controller index.
    bool rumble = true;
    Configuration() {
        auto parse = [](const char* name, auto& result, int maximum) {
            const char* value = std::getenv(name);
            if (!value) return;
            auto parsed = result;
            for (unsigned i = 0; i < parsed.size(); ++i) {
                char* end = nullptr;
                long number = std::strtol(value, &end, 10);
                if (end == value || number < 0 || number > maximum ||
                    (i + 1 < parsed.size() ? *end != ',' : *end != 0)) return;
                parsed[i] = int(number);
                value = end + (i + 1 < parsed.size());
            }
            result = parsed;
        };
        parse("REO_MACOS_KEYS", key, 256);
        parse("REO_MACOS_CAMERA_KEYS", camera, 256);
        if (const char* value = std::getenv("REO_MACOS_SWAP_STICKS")) swapSticks = *value == '1';
        if (const char* value = std::getenv("REO_MACOS_INVERT_RIGHT_Y")) invertRightY = *value == '1';
        parse("REO_MACOS_PAD_MAPPING", mapping, 16);
        if (const char* value = std::getenv("REO_MACOS_DEADZONE"))
            deadzone = std::clamp(std::atoi(value), 0, 30) / 100.0f;
        if (const char* value = std::getenv("REO_MACOS_INPUT_DEVICE")) {
            if (std::strcmp(value, "keyboard") == 0) device = -2;
            else if (std::strcmp(value, "auto") != 0) device = std::clamp(std::atoi(value), 0, 3);
        }
        if (const char* value = std::getenv("REO_MACOS_RUMBLE")) rumble = *value != '0';
        if (const char* value = std::getenv("REO_MODERN_CONTROLS")) modernControls = *value == '1';
    }
};
const Configuration& config() { static const Configuration value; return value; }
std::atomic<bool>& modernControlsActive() {
    static std::atomic<bool> flag{config().modernControls};
    return flag;
}
std::atomic<bool>& postAAActive() {
    static std::atomic<bool> flag{[]() {
        const char* aa = std::getenv("REO_POST_AA");
        return aa && std::strcmp(aa, "none") != 0 && std::strcmp(aa, "off") != 0;
    }()};
    return flag;
}
std::atomic<uint32_t>& cheatFlagsActive() {
    static std::atomic<uint32_t> flags{0};
    return flags;
}
} // namespace
} // namespace reo::macos_input

@interface REOOverlayTarget : NSObject
@property (nonatomic, assign) NSPanel* panel;
@property (nonatomic, assign) NSButton* modernButton;
@property (nonatomic, assign) NSButton* aaButton;
@property (nonatomic, strong) NSMutableArray<NSButton*>* cheatButtons;
- (void)syncControls;
@end

@implementation REOOverlayTarget
- (void)syncControls {
    if (self.modernButton)
        self.modernButton.state = reo::macos_input::modernControlsActive().load(std::memory_order_relaxed) ? NSControlStateValueOn : NSControlStateValueOff;
    if (self.aaButton)
        self.aaButton.state = reo::macos_input::postAAActive().load(std::memory_order_relaxed) ? NSControlStateValueOn : NSControlStateValueOff;
    const uint32_t flags = reo::macos_input::cheatFlagsActive().load(std::memory_order_relaxed);
    for (NSButton* btn in self.cheatButtons) {
        const uint32_t bit = static_cast<uint32_t>(btn.tag);
        btn.state = (flags & bit) ? NSControlStateValueOn : NSControlStateValueOff;
    }
}
- (void)toggleModern:(NSButton*)sender {
    reo::macos_input::modernControlsActive().store(sender.state == NSControlStateValueOn, std::memory_order_relaxed);
}
- (void)togglePostAA:(NSButton*)sender {
    reo::macos_input::postAAActive().store(sender.state == NSControlStateValueOn, std::memory_order_relaxed);
}
- (void)toggleFullscreen:(id)sender {
    (void)sender;
    for (NSWindow* w in NSApp.windows) {
        if (w != self.panel && w.isVisible) {
            [w toggleFullScreen:nil];
            break;
        }
    }
}
- (void)toggleCheat:(NSButton*)sender {
    const uint32_t bit = static_cast<uint32_t>(sender.tag);
    uint32_t current = reo::macos_input::cheatFlagsActive().load(std::memory_order_relaxed);
    if (sender.state == NSControlStateValueOn)
        current |= bit;
    else
        current &= ~bit;
    reo::macos_input::cheatFlagsActive().store(current, std::memory_order_relaxed);
}
- (void)closeOverlay:(id)sender {
    (void)sender;
    [self.panel orderOut:nil];
}
@end

namespace reo::macos_input {
namespace {
REOOverlayTarget* overlayController(bool createIfMissing) {
    static REOOverlayTarget* target = nil;
    if (target || !createIfMissing)
        return target;

    target = [[REOOverlayTarget alloc] init];
    target.cheatButtons = [NSMutableArray array];

    const NSRect frame = NSMakeRect(0, 0, 320, 360);
    NSPanel* panel = [[NSPanel alloc] initWithContentRect:frame
                                                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskNonactivatingPanel
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    panel.title = @"REO Overlay (F1)";
    panel.floatingPanel = YES;
    panel.hidesOnDeactivate = YES;
    panel.level = NSFloatingWindowLevel;
    panel.collectionBehavior = NSWindowCollectionBehaviorMoveToActiveSpace | NSWindowCollectionBehaviorFullScreenAuxiliary;
    panel.releasedWhenClosed = NO;
    target.panel = panel;

    NSVisualEffectView* blur = [[NSVisualEffectView alloc] initWithFrame:frame];
    blur.material = NSVisualEffectMaterialHUDWindow;
    blur.blendingMode = NSVisualEffectBlendingModeBehindWindow;
    blur.state = NSVisualEffectStateActive;
    panel.contentView = blur;

    NSStackView* stack = [[NSStackView alloc] initWithFrame:NSInsetRect(frame, 18, 16)];
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeLeading;
    stack.spacing = 8;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [blur addSubview:stack];
    [NSLayoutConstraint activateConstraints:@[
        [stack.topAnchor constraintEqualToAnchor:blur.topAnchor constant:16],
        [stack.leadingAnchor constraintEqualToAnchor:blur.leadingAnchor constant:18],
        [stack.trailingAnchor constraintEqualToAnchor:blur.trailingAnchor constant:-18],
    ]];

    auto addHeader = [&](NSString* title) {
        NSTextField* label = [NSTextField labelWithString:title];
        label.font = [NSFont systemFontOfSize:12 weight:NSFontWeightSemibold];
        label.textColor = [NSColor secondaryLabelColor];
        [stack addArrangedSubview:label];
    };
    auto addCheckbox = [&](NSString* title, SEL action, NSInteger tag) -> NSButton* {
        NSButton* btn = [NSButton checkboxWithTitle:title target:target action:action];
        btn.tag = tag;
        [stack addArrangedSubview:btn];
        return btn;
    };

    addHeader(@"CONTROLS & GRAPHICS");
    target.modernButton = addCheckbox(@"Modern Controls (F3)", @selector(toggleModern:), 0);
    target.aaButton = addCheckbox(@"Post-AA Anti-Aliasing (F4)", @selector(togglePostAA:), 0);

    NSButton* fsBtn = [NSButton buttonWithTitle:@"Toggle Fullscreen / Game Mode (F11)" target:target action:@selector(toggleFullscreen:)];
    fsBtn.bezelStyle = NSBezelStyleRounded;
    [stack addArrangedSubview:fsBtn];

    NSBox* sep = [[NSBox alloc] init];
    sep.boxType = NSBoxSeparator;
    [stack addArrangedSubview:sep];

    addHeader(@"BUILT-IN CHEATS");
    struct CheatItem { NSString* title; uint32_t bit; };
    const CheatItem items[] = {
        { @"Infinite Health", 1u << 0 },
        { @"No Infection", 1u << 1 },
        { @"Infinite Ammo", 1u << 2 },
        { @"Unlock Everything", 1u << 3 },
        { @"Max Results Points", 1u << 4 },
        { @"Infinite Escape Time", 1u << 5 },
    };
    for (const auto& item : items) {
        [target.cheatButtons addObject:addCheckbox(item.title, @selector(toggleCheat:), static_cast<NSInteger>(item.bit))];
    }

    NSButton* closeBtn = [NSButton buttonWithTitle:@"Resume Game (F1 / Esc)" target:target action:@selector(closeOverlay:)];
    closeBtn.bezelStyle = NSBezelStyleRounded;
    [stack addArrangedSubview:closeBtn];

    [target syncControls];
    return target;
}

bool overlayVisible() {
    REOOverlayTarget* t = overlayController(false);
    return t && t.panel.isVisible;
}

void toggleOverlay() {
    REOOverlayTarget* t = overlayController(true);
    if (t.panel.isVisible) {
        [t.panel orderOut:nil];
        return;
    }
    [t syncControls];
    if (NSWindow* win = NSApp.keyWindow ?: NSApp.mainWindow) {
        const NSRect wf = win.frame;
        const NSRect pf = t.panel.frame;
        const NSPoint origin = NSMakePoint(wf.origin.x + (wf.size.width - pf.size.width) * 0.5,
                                           wf.origin.y + (wf.size.height - pf.size.height) * 0.5);
        [t.panel setFrameOrigin:origin];
    } else {
        [t.panel center];
    }
    [t.panel makeKeyAndOrderFront:nil];
    [NSCursor unhide];
}

constexpr int pressureBits[12] = {5,7,4,6,12,13,14,15,10,11,8,9};
DualShock2State remap(const DualShock2State& source) {
    auto target = source;
    target.buttons = 0xffff;
    for (int i = 0; i < 16; ++i)
        if (config().mapping[i] < 16 && !(source.buttons & (1u << config().mapping[i]))) target.buttons &= ~(1u << i);
    for (int i = 0; i < 12; ++i) {
        const int sourceBit = config().mapping[pressureBits[i]];
        target.pressure[i] = (target.buttons & (1u << pressureBits[i])) ? 0 : 255;
        for (int j = 0; j < 12; ++j)
            if (pressureBits[j] == sourceBit) target.pressure[i] = source.pressure[j];
    }
    if (config().swapSticks) { std::swap(target.left_x,target.right_x); std::swap(target.left_y,target.right_y); }
    if (config().invertRightY) target.right_y = target.right_y == 128 ? 128 : uint8_t(255-target.right_y);
    return target;
}
void haptics(GCController* controller, uint32_t value) {
    static GCController* previous = nil;
    static CHHapticEngine* engine = nil;
    static double last = 0;
    static uint32_t sent = 0;
    if (!controller || !config().rumble) value = 0;
    if (controller != previous) {
        [engine stopWithCompletionHandler:nil];
        previous = controller;
        engine = [controller.haptics createEngineWithLocality:GCHapticsLocalityDefault];
        last = 0;
    }
    const double now = [NSDate timeIntervalSinceReferenceDate];
    if (!engine || (value == sent && now - last < .12)) return;
    last = now; sent = value;
    if (!value) return; // Patterns expire after .14s, including on focus loss.
    const float intensity = std::max(value & 65535u, value >> 16) / 65535.0f;
    if (![engine startAndReturnError:nil]) return;
    CHHapticEventParameter* level = [[CHHapticEventParameter alloc]
        initWithParameterID:CHHapticEventParameterIDHapticIntensity value:intensity];
    CHHapticEvent* event = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
        parameters:@[level] relativeTime:0 duration:.14];
    CHHapticPattern* pattern = [[CHHapticPattern alloc] initWithEvents:@[event] parameters:@[] error:nil];
    id<CHHapticPatternPlayer> player = [engine createPlayerWithPattern:pattern error:nil];
    [player startAtTime:CHHapticTimeImmediate error:nil];
}

void button(DualShock2State& pad, PS2Button bit, bool pressed, int pressure = -1,
            float value = 1.0f) {
    if (pressed)
        pad.buttons &= ~bit;
    if (pressure >= 0)
        pad.pressure[pressure] = static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255));
}

uint8_t axis(float value) {
    // Preserve exact neutral 128 and endpoints 0/255.
    if (std::abs(value) <= config().deadzone)
        return 128;
    return static_cast<uint8_t>(std::clamp(std::lround(128.0f + value * (value < 0 ? 128.0f : 127.0f)), 0l, 255l));
}
}

void capture() {
    if (![NSThread isMainThread])
        return;
    static double lastMouseMoveTime = 0.0;
    static bool cursorHiddenForIdle = false;
    static id monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown | NSEventMaskKeyUp | NSEventMaskMouseMoved
        handler:^NSEvent*(NSEvent* event) {
            if (event.type == NSEventTypeMouseMoved) {
                lastMouseMoveTime = [NSDate timeIntervalSinceReferenceDate];
                cursorHiddenForIdle = false;
                return event;
            }
            if (event.keyCode < keys.size())
                keys[event.keyCode] = event.type == NSEventTypeKeyDown &&
                    !(event.modifierFlags & NSEventModifierFlagCommand);
            if (event.type == NSEventTypeKeyDown && !event.ARepeat) {
                if (event.keyCode == 0x7A) { // F1: Toggle macOS Overlay
                    toggleOverlay();
                } else if (event.keyCode == 0x35 && overlayVisible()) { // Escape: Close Overlay
                    toggleOverlay();
                } else if (event.keyCode == 0x63) { // F3: Toggle Modern Controls
                    const bool next = !modernControlsActive().load(std::memory_order_relaxed);
                    modernControlsActive().store(next, std::memory_order_relaxed);
                    if (REOOverlayTarget* t = overlayController(false)) [t syncControls];
                    std::fprintf(stderr, "[INPUT-MACOS] Modern Controls: %s\n", next ? "ON" : "OFF");
                } else if (event.keyCode == 0x76) { // F4: Toggle Post-AA (SMAA/FXAA)
                    const bool next = !postAAActive().load(std::memory_order_relaxed);
                    postAAActive().store(next, std::memory_order_relaxed);
                    if (REOOverlayTarget* t = overlayController(false)) [t syncControls];
                    std::fprintf(stderr, "[INPUT-MACOS] Post-AA: %s\n", next ? "ON" : "OFF");
                } else if (event.keyCode == 0x67) { // F11: Toggle Native Fullscreen (Game Mode)
                    if (NSWindow* win = NSApp.keyWindow ?: NSApp.mainWindow)
                        [win toggleFullScreen:nil];
                }
            }
            return event;
        }];
    (void)monitor;
    const bool active = NSApp.active;
    if (!active) {
        keys.fill(false);
        cursorHiddenForIdle = false;
    } else if (!cursorHiddenForIdle && !overlayVisible()) {
        const double now = [NSDate timeIntervalSinceReferenceDate];
        if (now - lastMouseMoveTime >= 1.5) {
            [NSCursor setHiddenUntilMouseMoves:YES];
            cursorHiddenForIdle = true;
        }
    }
    {
        // Log controller visibility and focus changes so "connected but ignored" is diagnosable.
        static long lastCount = -1;
        static int lastActive = -1;
        const long count = static_cast<long>(GCController.controllers.count);
        if (count != lastCount || int(active) != lastActive) {
            std::fprintf(stderr, "[INPUT-MACOS] controllers=%ld active=%d device=%d\n", count, int(active), config().device);
            lastCount = count;
            lastActive = int(active);
        }
    }
    std::array<DualShock2State, 2> pads;
    for (auto& pad : pads)
        pad.reset();
    unsigned port = 0, index = 0;
    GCController* primary = nil;
    if (active && config().device != -2) {
        for (GCController* controller in GCController.controllers) {
            GCExtendedGamepad* gamepad = controller.extendedGamepad;
            if (!gamepad) continue;
            const unsigned current = index++;
            if (config().device >= 0 && current != unsigned(config().device)) continue;
            if (port >= pads.size()) break;
            if (port == 0) primary = controller;
            auto& pad = pads[port++];
            button(pad, PS2_UP, gamepad.dpad.up.pressed, 2, gamepad.dpad.up.value);
            button(pad, PS2_DOWN, gamepad.dpad.down.pressed, 3, gamepad.dpad.down.value);
            button(pad, PS2_LEFT, gamepad.dpad.left.pressed, 1, gamepad.dpad.left.value);
            button(pad, PS2_RIGHT, gamepad.dpad.right.pressed, 0, gamepad.dpad.right.value);
            if (modernControlsActive().load(std::memory_order_relaxed)) {
                const bool aiming = gamepad.leftTrigger.value > 0.12f;
                const bool shooting = aiming && (gamepad.rightTrigger.value > 0.12f);
                const bool tackle = !aiming && (gamepad.rightTrigger.value > 0.12f);
                button(pad, PS2_CROSS, gamepad.buttonA.pressed || shooting, 6,
                       shooting ? gamepad.rightTrigger.value : gamepad.buttonA.value);
                button(pad, PS2_CIRCLE, gamepad.buttonB.pressed, 5, gamepad.buttonB.value);
                button(pad, PS2_SQUARE, gamepad.buttonX.pressed || gamepad.leftThumbstickButton.pressed, 7,
                       gamepad.leftThumbstickButton.pressed ? 1.0f : gamepad.buttonX.value);
                button(pad, PS2_TRIANGLE, gamepad.buttonY.pressed, 4, gamepad.buttonY.value);
                button(pad, PS2_L1, gamepad.leftShoulder.pressed, 8, gamepad.leftShoulder.value);
                button(pad, PS2_R1, aiming, 9, gamepad.leftTrigger.value);
                button(pad, PS2_L2, gamepad.rightShoulder.pressed, 10, gamepad.rightShoulder.value);
                button(pad, PS2_R2, tackle, 11, tackle ? gamepad.rightTrigger.value : 0.0f);
                button(pad, PS2_L3, false);
                button(pad, PS2_R3, gamepad.rightThumbstickButton.pressed);
            } else {
                button(pad, PS2_CROSS, gamepad.buttonA.pressed, 6, gamepad.buttonA.value);
                button(pad, PS2_CIRCLE, gamepad.buttonB.pressed, 5, gamepad.buttonB.value);
                button(pad, PS2_SQUARE, gamepad.buttonX.pressed, 7, gamepad.buttonX.value);
                button(pad, PS2_TRIANGLE, gamepad.buttonY.pressed, 4, gamepad.buttonY.value);
                button(pad, PS2_L1, gamepad.leftShoulder.pressed, 8, gamepad.leftShoulder.value);
                button(pad, PS2_R1, gamepad.rightShoulder.pressed, 9, gamepad.rightShoulder.value);
                button(pad, PS2_L2, gamepad.leftTrigger.value > 0.12f, 10, gamepad.leftTrigger.value);
                button(pad, PS2_R2, gamepad.rightTrigger.value > 0.12f, 11, gamepad.rightTrigger.value);
                button(pad, PS2_L3, gamepad.leftThumbstickButton.pressed);
                button(pad, PS2_R3, gamepad.rightThumbstickButton.pressed);
            }
            button(pad, PS2_START, gamepad.buttonMenu.pressed);
            button(pad, PS2_SELECT, gamepad.buttonOptions.pressed);
            pad.left_x = axis(gamepad.leftThumbstick.xAxis.value);
            pad.left_y = axis(-gamepad.leftThumbstick.yAxis.value);
            pad.right_x = axis(gamepad.rightThumbstick.xAxis.value);
            pad.right_y = axis(-gamepad.rightThumbstick.yAxis.value);
        }
    }
    DualShock2State keyPad;
    keyPad.reset();
    auto keyDown = [&](int code) { return code >= 0 && unsigned(code) < keys.size() && keys[code]; };
    for (unsigned bit = 0; bit < 16; ++bit)
        if (keyDown(config().key[bit])) keyPad.buttons &= ~(1u << bit);
    keyPad.right_x = keyDown(config().camera[2]) ? 0 : keyDown(config().camera[3]) ? 255 : 128;
    keyPad.right_y = keyDown(config().camera[0]) ? 0 : keyDown(config().camera[1]) ? 255 : 128;
    static constexpr PS2Button pressureButtons[] = {PS2_RIGHT, PS2_LEFT, PS2_UP, PS2_DOWN,
        PS2_TRIANGLE, PS2_CIRCLE, PS2_CROSS, PS2_SQUARE, PS2_L1, PS2_R1, PS2_L2, PS2_R2};
    for (unsigned i = 0; i < 12; ++i)
        keyPad.pressure[i] = (keyPad.buttons & pressureButtons[i]) ? 0 : 255;
    haptics(primary, active ? motors.load(std::memory_order_relaxed) : 0);
    std::lock_guard lock(mutex);
    for (auto& pad : pads) pad = remap(pad);
    controllers = pads;
    keyboard = keyPad;
    focused = active;
}

void rumble(uint32_t value) { motors.store(value, std::memory_order_relaxed); }

DualShock2State read(int port, bool includeKeyboard) {
    std::lock_guard lock(mutex);
    DualShock2State result;
    result.reset();
    if (!focused)
        return result;
    result = controllers[port & 1];
    if ((port & 1) == 0 && includeKeyboard && config().device < 0) {
        result.buttons &= keyboard.buttons;
        for (unsigned i = 0; i < 12; ++i)
            result.pressure[i] = std::max(result.pressure[i], keyboard.pressure[i]);
        if (keyboard.right_x != 128)
            result.right_x = keyboard.right_x;
        if (keyboard.right_y != 128)
            result.right_y = keyboard.right_y;
    }
    return result;
}
bool post_aa_enabled() {
    return postAAActive().load(std::memory_order_relaxed);
}
uint32_t cheat_flags() {
    return cheatFlagsActive().load(std::memory_order_relaxed);
}
void set_cheat_flags(uint32_t flags) {
    cheatFlagsActive().store(flags, std::memory_order_relaxed);
    if (REOOverlayTarget* t = overlayController(false)) {
        dispatch_async(dispatch_get_main_queue(), ^{ [t syncControls]; });
    }
}
}
