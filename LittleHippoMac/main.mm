#include "cocoa_compat.h"
#include "../LittleHippoNative/animations.h"
#include "../LittleHippoNative/input.h"
#include "../LittleHippoNative/pet_scale.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <limits>

@protocol HippoLoginService
- (NSInteger)status;
- (BOOL)registerAndReturnError:(NSError**)error;
- (BOOL)unregisterAndReturnError:(NSError**)error;
@end

@protocol HippoLoginServiceClass
+ (id<HippoLoginService>)mainAppService;
+ (void)openSystemSettingsLoginItems;
@end

namespace {
    constexpr CGFloat CellWidth = 192;
    constexpr CGFloat CellHeight = 208;
    constexpr NSSize SettingsContent{448, 440};
    constexpr NSTimeInterval DragIdleDelay = 0.19;
    NSString* const PetScalePreference = @"PetScaleHundredths";
    NSString* const LegacySizePreference = @"PetSizePercent";
    NSString* const SizeEntryHelp = @"Enter a positive percentage with up to two decimal places.";
    NSString* const KeepOnTopPreference = @"PetKeepOnTop";
    NSString* const GesturesPreference = @"PetMouseGestures";
    NSString* const PauseIdlePreference = @"PetPauseIdleMotion";
    NSString* const PositionXPreference = @"PetPositionCenterX";
    NSString* const PositionYPreference = @"PetPositionBottomY";
    constexpr NSInteger LoginEnabled = 1;
    constexpr NSInteger LoginNeedsApproval = 2;
    constexpr auto Roll = std::array{Clip{Moves::roll}};
    constexpr auto Clasp = std::array{Clip{Moves::clasp}};
    constexpr auto Work = std::array{Clip{Moves::work}};
    constexpr auto Review = std::array{Clip{Moves::check}};
    constexpr auto LookAround = std::array{Clip{Moves::lookA}, Clip{Moves::lookB}};
    enum class Motion { Idle, Working, Action, Drag, LyingDown, Sleeping, Waking };
    enum class Click { Single, Double, Wave, Showcase, Wake };

    struct DecodedFrame {
        int resource = 0;
        std::uint64_t lastUsed = 0;
        __strong NSImage* image = nil;
    };

    NSTimeInterval Now() { return [[NSProcessInfo processInfo] systemUptime]; }

    PetScale::Value ReadPetScale(NSUserDefaults* defaults) {
        const auto savedScale = [defaults integerForKey:PetScalePreference];
        if (savedScale >= static_cast<NSInteger>(PetScale::Minimum) &&
            savedScale <= static_cast<NSInteger>(PetScale::Maximum)) {
            return static_cast<PetScale::Value>(savedScale);
        }

        constexpr std::array<NSInteger, 5> legacySizes{75, 100, 125, 150, 200};
        const auto legacy = [defaults integerForKey:LegacySizePreference];
        if (std::find(legacySizes.begin(), legacySizes.end(), legacy) == legacySizes.end()) {
            return PetScale::Default;
        }
        return static_cast<PetScale::Value>(legacy) * PetScale::UnitsPerPercent;
    }

    NSSize FittedPetSize(PetScale::Value scale, NSSize visible) {
        const auto size = PetScale::Dimensions(scale, CellWidth, CellHeight, visible.width, visible.height);
        return {size.width, size.height};
    }

    NSRect ClampPetFrame(NSRect frame, NSRect visible) {
        const CGFloat spareWidth = std::max<CGFloat>(0, visible.size.width - frame.size.width);
        const CGFloat spareHeight = std::max<CGFloat>(0, visible.size.height - frame.size.height);
        frame.origin.x = std::clamp(frame.origin.x, visible.origin.x, visible.origin.x + spareWidth);
        frame.origin.y = std::clamp(frame.origin.y, visible.origin.y, visible.origin.y + spareHeight);
        return frame;
    }

    NSRect ResizedPetFrame(NSRect frame, PetScale::Value scale, NSRect visible) {
        const auto size = FittedPetSize(scale, visible.size);
        frame.origin.x += (frame.size.width - size.width) / 2;
        frame.size = size;
        return ClampPetFrame(frame, visible);
    }

    NSPoint BottomCenter(NSRect frame) {
        return {frame.origin.x + frame.size.width / 2, frame.origin.y};
    }

    NSRect DefaultPetFrame(PetScale::Value scale, NSRect visible) {
        const auto size = FittedPetSize(scale, visible.size);
        return ClampPetFrame({{visible.origin.x + visible.size.width - size.width - 24,
            visible.origin.y + 24}, size}, visible);
    }

    NSRect SettingsNearPet(NSSize size, NSRect largestPet, NSRect visible) {
        constexpr CGFloat gap = 16;
        const auto left = largestPet.origin.x;
        const auto bottom = largestPet.origin.y;
        const auto right = left + largestPet.size.width;
        const auto top = bottom + largestPet.size.height;
        const auto x = left + (largestPet.size.width - size.width) / 2;
        const auto y = bottom + (largestPet.size.height - size.height) / 2;
        const std::array<NSPoint, 4> adjacent{{{left - size.width - gap, y}, {right + gap, y},
            {x, top + gap}, {x, bottom - size.height - gap}}};
        for (const auto& origin : adjacent) {
            const auto candidate = ClampPetFrame({origin, size}, visible);
            if (candidate.origin.x + size.width <= left || candidate.origin.x >= right ||
                candidate.origin.y + size.height <= bottom || candidate.origin.y >= top) {
                return candidate;
            }
        }
        return ClampPetFrame({{visible.origin.x + (visible.size.width - size.width) / 2,
            visible.origin.y + (visible.size.height - size.height) / 2}, size}, visible);
    }

    NSScreen* PrimaryScreen() {
        NSScreen* display = [[NSScreen screens] firstObject];
        return display ? display : [NSScreen mainScreen];
    }

    NSScreen* NearestScreen(NSPoint point) {
        auto* screens = [NSScreen screens];
        NSScreen* nearest = PrimaryScreen();
        CGFloat closest = std::numeric_limits<CGFloat>::infinity();
        for (NSUInteger index = 0; index < [screens count]; ++index) {
            auto* display = [screens objectAtIndex:index];
            const auto visible = [display visibleFrame];
            const auto x = std::clamp(point.x, visible.origin.x, visible.origin.x + visible.size.width);
            const auto y = std::clamp(point.y, visible.origin.y, visible.origin.y + visible.size.height);
            const auto distance = std::hypot(point.x - x, point.y - y);
            if (distance == 0) return display;
            if (distance < closest) {
                nearest = display;
                closest = distance;
            }
        }
        return nearest;
    }

    bool ReadPreference(NSString* key, bool fallback) {
        auto* defaults = [NSUserDefaults standardUserDefaults];
        return [defaults objectForKey:key] ? [defaults boolForKey:key] : fallback;
    }

    NSImage* BundledImage(NSString* name, NSString* extension) {
        auto* path = [[NSBundle mainBundle] pathForResource:name ofType:extension];
        return path ? [[NSImage alloc] initWithContentsOfFile:path] : nil;
    }

    NSTextField* SettingsLabel(NSView* content, NSString* title, NSRect frame, CGFloat boldSize = 0) {
        auto* label = [NSTextField labelWithString:title];
        if (boldSize > 0) [label setFont:[NSFont boldSystemFontOfSize:boldSize]];
        [label setFrame:frame];
        [content addSubview:label];
        return label;
    }

    NSButton* SettingsButton(NSView* content, id target, NSString* title, SEL action, NSRect frame,
        bool checkbox = false) {
        NSButton* button = checkbox ? [NSButton checkboxWithTitle:title target:target action:action]
            : [NSButton buttonWithTitle:title target:target action:action];
        [button setFrame:frame];
        [content addSubview:button];
        return button;
    }

    void LogStartup(const char* message) {
        std::fprintf(stderr, "Little Hippo: %s\n", message);
        const auto* home = std::getenv("HOME");
        if (!home) return;
        char path[4096];
        const auto length = std::snprintf(path, sizeof(path), "%s/Library/Logs/LittleHippo.log", home);
        if (length <= 0 || static_cast<size_t>(length) >= sizeof(path)) return;
        if (auto* log = std::fopen(path, "a")) {
            std::fprintf(log, "%s\n", message);
            std::fclose(log);
        }
    }

    Class<HippoLoginServiceClass> LoginServiceClass() {
        // The pet itself also runs on Big Sur and Monterey, before SMAppService existed.
        static void* framework = nullptr;
        if (!framework) {
            framework = dlopen(
                "/System/Library/Frameworks/ServiceManagement.framework/Versions/A/ServiceManagement",
                RTLD_LAZY | RTLD_LOCAL);
        }
        return framework ? (Class<HippoLoginServiceClass>)NSClassFromString(@"SMAppService") : nullptr;
    }

    NSTimer* PlaceTimer(NSTimeInterval interval, id target, SEL action) {
        auto* timer = [NSTimer timerWithTimeInterval:interval target:target selector:action
            userInfo:nil repeats:NO];
        [[NSRunLoop mainRunLoop] addTimer:timer forMode:NSRunLoopCommonModes];
        return timer;
    }

    void Alert(NSString* title, NSString* detail) {
        auto* alert = [NSAlert new];
        [alert setMessageText:title];
        if (detail) [alert setInformativeText:detail];
        [alert runModal];
    }
}

@class HippoController;

@interface HippoView : NSView {
    __strong NSTrackingArea* _tracking;
    BOOL _trackGestures;
}
@property(nonatomic, weak) HippoController* hippo;
@property(nonatomic, strong) NSImage* image;
- (void)trackGestures:(BOOL)enabled;
@end

@interface HippoWindow : NSWindow
@end

@interface HippoController : NSObject {
    HippoWindow* _window;
    HippoView* _view;
    NSStatusItem* _status;
    NSMenu* _menu;
    NSWindow* _settings;
    NSButton* _sizeDecrease;
    NSButton* _sizeIncrease;
    NSTextField* _sizeInput;
    NSTextField* _sizeFeedback;
    NSButton* _topmostCheck;
    NSButton* _gesturesCheck;
    NSButton* _pauseIdleCheck;
    NSButton* _startupCheck;
    NSButton* _visibilityButton;
    NSMenuItem* _visibilityItem;
    NSMenuItem* _workModeItem;
    PetScale::Value _petScale;
    NSTimer* _frameTimer;
    NSTimer* _clickTimer;
    NSTimer* _dragTimer;
    Playlist _playlist;
    Motion _motion;
    PetStrokes _strokes;
    std::array<DecodedFrame, 8> _cache;
    std::uint64_t _access;
    size_t _clip;
    size_t _frame;
    NSPoint _press;
    NSPoint _lastDrag;
    NSTimeInterval _pressTime;
    NSTimeInterval _lastHorizontalDrag;
    Click _click;
    bool _held;
    bool _dragging;
    bool _keepOnTop;
    bool _mouseGestures;
    bool _pauseIdle;
    bool _hidden;
    bool _workMode;
}
- (BOOL)start;
- (void)leftDown:(NSEvent*)event;
- (void)leftUp:(NSEvent*)event;
- (void)drag:(NSEvent*)event;
- (void)hover:(NSEvent*)event;
- (void)leave;
- (void)rightUp:(NSEvent*)event;
- (BOOL)key:(NSEvent*)event;
@end

@implementation HippoWindow
- (BOOL)canBecomeKeyWindow { return YES; }
@end

@implementation HippoView
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { (void)event; return YES; }

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_tracking) {
        [self removeTrackingArea:_tracking];
        _tracking = nil;
    }
    if (!_trackGestures) return;
    const auto options = NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved |
        NSTrackingActiveAlways | NSTrackingInVisibleRect;
    _tracking = [[NSTrackingArea alloc] initWithRect:[self bounds] options:options owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}

- (void)trackGestures:(BOOL)enabled {
    if (_trackGestures == enabled) return;
    _trackGestures = enabled;
    [self updateTrackingAreas];
}

- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    [self.image drawInRect:[self bounds] fromRect:NSRect{} operation:NSCompositingOperationCopy
        fraction:1 respectFlipped:YES hints:nil];
}

- (void)mouseDown:(NSEvent*)event { [self.hippo leftDown:event]; }
- (void)mouseUp:(NSEvent*)event { [self.hippo leftUp:event]; }
- (void)mouseDragged:(NSEvent*)event { [self.hippo drag:event]; }
- (void)mouseMoved:(NSEvent*)event { [self.hippo hover:event]; }
- (void)mouseEntered:(NSEvent*)event { [self.hippo hover:event]; }
- (void)mouseExited:(NSEvent*)event { (void)event; [self.hippo leave]; }
- (void)rightMouseUp:(NSEvent*)event { [self.hippo rightUp:event]; }
- (void)keyDown:(NSEvent*)event {
    if (![self.hippo key:event]) [super keyDown:event];
}
@end

@implementation HippoController
- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;
    LogStartup("AppKit finished launching");
    if ([self start]) return;
    LogStartup("Startup failed while creating the desktop window or loading the idle sprite");
    Alert(@"Little Hippo could not start", @"Details are in Library/Logs/LittleHippo.log in your home folder.");
    [[NSApplication sharedApplication] terminate:self];
}

- (BOOL)applicationShouldHandleReopen:(NSApplication*)application hasVisibleWindows:(BOOL)visible {
    (void)application;
    (void)visible;
    [self showPet];
    if (_window) [_window makeKeyAndOrderFront:nil];
    return YES;
}

- (void)applicationDidChangeScreenParameters:(NSNotification*)notification {
    (void)notification;
    [self clampPetPosition];
    if ([_settings isVisible]) [self clampSettingsPosition];
}

- (BOOL)start {
    NSScreen* display = PrimaryScreen();
    if (!display) {
        LogStartup("No display was available after AppKit completed startup");
        return NO;
    }
    auto* defaults = [NSUserDefaults standardUserDefaults];
    _petScale = ReadPetScale(defaults);
    _keepOnTop = ReadPreference(KeepOnTopPreference, true);
    _mouseGestures = ReadPreference(GesturesPreference, true);
    _pauseIdle = ReadPreference(PauseIdlePreference, false);
    auto position = DefaultPetFrame(_petScale, [display visibleFrame]);
    if ([defaults objectForKey:PositionXPreference] && [defaults objectForKey:PositionYPreference]) {
        const NSPoint savedPoint{[defaults doubleForKey:PositionXPreference], [defaults doubleForKey:PositionYPreference]};
        if (std::isfinite(savedPoint.x) && std::isfinite(savedPoint.y)) {
            if (auto* savedScreen = NearestScreen(savedPoint)) {
                const auto visible = [savedScreen visibleFrame];
                const auto size = FittedPetSize(_petScale, visible.size);
                position = ClampPetFrame({{savedPoint.x - size.width / 2, savedPoint.y}, size}, visible);
            }
        }
    }
    _window = [[HippoWindow alloc] initWithContentRect:position styleMask:NSWindowStyleMaskBorderless
        backing:NSBackingStoreBuffered defer:NO];
    if (!_window) return NO;
    [_window setTitle:@"Little Hippo"];
    [_window setOpaque:NO];
    [_window setBackgroundColor:[NSColor clearColor]];
    [_window setHasShadow:NO];
    [_window setReleasedWhenClosed:NO];
    [_window setLevel:_keepOnTop ? NSFloatingWindowLevel : NSNormalWindowLevel];
    [_window setCollectionBehavior:NSWindowCollectionBehaviorCanJoinAllSpaces |
        NSWindowCollectionBehaviorFullScreenAuxiliary];
    _view = [[HippoView alloc] initWithFrame:NSRect{{0, 0}, position.size}];
    _view.hippo = self;
    [_window setContentView:_view];
    [_window makeFirstResponder:_view];
    [self updateGestureTracking];
    if (![self picture:Moves::idle[0].resource]) {
        LogStartup("The app bundle's initial PNG could not be loaded");
        return NO;
    }

    [self makeMenu];
    _status = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
    auto* icon = BundledImage(@"MenuIcon", @"png");
    [icon setSize:NSSize{18, 18}];
    [icon setTemplate:NO];
    [[_status button] setImage:icon];
    [[_status button] setToolTip:@"Little Hippo"];
    [_status setMenu:_menu];
    [self resumeBackgroundMotion];
    [_window makeKeyAndOrderFront:nil];
    if (_keepOnTop) [_window orderFrontRegardless];
    LogStartup("Desktop pet shown");
    return YES;
}

- (void)applyPetFrame:(NSRect)frame {
    const auto previous = [_window frame];
    if (frame.size.width != previous.size.width || frame.size.height != previous.size.height) {
        [_window setFrame:frame display:NO];
        [_view setFrameSize:frame.size];
        [_view setNeedsDisplay:YES];
    } else if (frame.origin.x != previous.origin.x || frame.origin.y != previous.origin.y) {
        [_window setFrameOrigin:frame.origin];
    }
}

- (void)clampPetPosition {
    if (!_window) return;
    const auto frame = [_window frame];
    if (auto* display = NearestScreen(BottomCenter(frame))) {
        [self applyPetFrame:ResizedPetFrame(frame, _petScale, [display visibleFrame])];
    }
}

- (void)savePetPosition {
    const auto point = BottomCenter([_window frame]);
    auto* defaults = [NSUserDefaults standardUserDefaults];
    [defaults setDouble:point.x forKey:PositionXPreference];
    [defaults setDouble:point.y forKey:PositionYPreference];
}

- (void)resetPosition:(id)sender {
    (void)sender;
    if (auto* display = PrimaryScreen()) {
        [self applyPetFrame:DefaultPetFrame(_petScale, [display visibleFrame])];
        auto* defaults = [NSUserDefaults standardUserDefaults];
        [defaults removeObjectForKey:PositionXPreference];
        [defaults removeObjectForKey:PositionYPreference];
        [self showPet];
    }
}

- (void)updateGestureTracking {
    const auto enabled = _mouseGestures && !_hidden;
    [_view trackGestures:enabled];
    [_window setAcceptsMouseMovedEvents:enabled];
    _strokes.Reset();
}

- (void)showPet {
    if (!_hidden) return;
    _hidden = false;
    [self clampPetPosition];
    [self updateGestureTracking];
    [self drawPose];
    [_window orderFront:nil];
    if (_keepOnTop) [_window orderFrontRegardless];
    [self updateVisibility];
}

- (void)toggleVisibility:(id)sender {
    (void)sender;
    if (_hidden) {
        [self showPet];
        return;
    }
    _hidden = true;
    [self cancelClick];
    [_frameTimer invalidate];
    [_dragTimer invalidate];
    _frameTimer = _dragTimer = nil;
    _held = _dragging = false;
    if (_motion == Motion::Drag) [self resumeBackgroundMotion];
    [self updateGestureTracking];
    [_window orderOut:nil];
    _view.image = nil;
    _cache = {};
    [self updateVisibility];
}

- (void)updateVisibility {
    NSString* title = _hidden ? @"Show Pet" : @"Hide Pet";
    [_visibilityItem setTitle:title];
    [_visibilityButton setTitle:title];
}

- (NSImage*)picture:(int)resource {
    auto* oldest = &_cache.front();
    for (auto& entry : _cache) {
        if (entry.resource == resource) {
            entry.lastUsed = ++_access;
            return entry.image;
        }
        if (entry.lastUsed < oldest->lastUsed) oldest = &entry;
    }

    auto* name = [NSString stringWithFormat:@"%d", resource];
    auto* path = [[NSBundle mainBundle] pathForResource:name ofType:@"png" inDirectory:@"frames"];
    if (!path) return nil;
    auto* image = [[NSImage alloc] initWithContentsOfFile:path];
    if (!image) return nil;
    [image setCacheMode:NSImageCacheNever];
    oldest->resource = resource;
    oldest->lastUsed = ++_access;
    oldest->image = image;
    return image;
}

- (void)play:(Playlist)playlist motion:(Motion)motion fromFrame:(size_t)start {
    _playlist = playlist;
    _motion = motion;
    _clip = 0;
    _frame = start;
    _strokes.Reset();
    [self drawPose];
}

- (void)action:(Playlist)playlist {
    [self showPet];
    [self play:playlist motion:Motion::Action fromFrame:0];
}

- (void)resumeBackgroundMotion {
    if (_workMode) [self play:Moves::Typing motion:Motion::Working fromFrame:0];
    else [self play:Moves::Idle motion:Motion::Idle fromFrame:0];
}

- (void)toggleWorkMode:(id)sender {
    (void)sender;
    _workMode = !_workMode;
    [_workModeItem setState:_workMode ? NSControlStateValueOn : NSControlStateValueOff];
    if (_workMode) {
        [self showPet];
        if ([self isAsleep]) {
            [self wake];
            return;
        }
    }
    if (_motion == Motion::Idle || _motion == Motion::Working) [self resumeBackgroundMotion];
}

- (void)drawPose {
    [_frameTimer invalidate];
    _frameTimer = nil;
    if (_hidden) return;
    const auto frame = _playlist[_clip][_frame];
    if (auto* image = [self picture:frame.resource]) {
        _view.image = image;
        [_view setNeedsDisplay:YES];
    }
    if (_motion == Motion::Idle && _pauseIdle) {
        _cache = {};
        return;
    }
    if (_motion == Motion::Drag && _playlist.data() == Moves::Idle.data()) return;
    _frameTimer = PlaceTimer(frame.milliseconds / 1000.0, self, @selector(advance:));
}

- (void)advance:(NSTimer*)timer {
    if (timer != _frameTimer) return;
    _frameTimer = nil;
    if (_frame + 1 < _playlist[_clip].size()) {
        ++_frame;
    } else if (_clip + 1 < _playlist.size()) {
        ++_clip;
        _frame = 0;
    } else if (_motion == Motion::LyingDown) {
        [self play:Moves::Sleep motion:Motion::Sleeping fromFrame:0];
        return;
    } else if (_motion == Motion::Idle || _motion == Motion::Working ||
               _motion == Motion::Sleeping || _motion == Motion::Drag) {
        _clip = _frame = 0;
    } else {
        [self resumeBackgroundMotion];
        return;
    }
    [self drawPose];
}

- (BOOL)isAsleep { return _motion == Motion::LyingDown || _motion == Motion::Sleeping; }

- (void)wake {
    const auto reverseFrom = _motion == Motion::LyingDown ? Moves::wakeUp.size() - 1 - _frame : 0;
    [self play:Moves::WakeUp motion:Motion::Waking fromFrame:reverseFrom];
}

- (void)toggleSleep {
    [self showPet];
    if ([self isAsleep]) [self wake];
    else [self play:Moves::LieDown motion:Motion::LyingDown fromFrame:0];
}

- (void)cancelClick {
    [_clickTimer invalidate];
    _clickTimer = nil;
}

- (void)commitClick {
    if (!_clickTimer) return;
    [self cancelClick];
    if ([self isAsleep]) [self wake];
    else [self action:Moves::Greet];
}

- (void)singleClick:(NSTimer*)timer {
    if (timer == _clickTimer) [self commitClick];
}

- (void)leftDown:(NSEvent*)event {
    if (_held) return;
    const auto keys = [event modifierFlags];
    if (keys & NSEventModifierFlagCommand) _click = Click::Showcase;
    else if (keys & NSEventModifierFlagShift) _click = Click::Wave;
    else if ([self isAsleep]) _click = Click::Wake;
    else if ([event clickCount] == 2 && _clickTimer) _click = Click::Double;
    else _click = Click::Single;

    if (_click == Click::Single) [self commitClick];
    else [self cancelClick];
    _strokes.Reset();
    _press = _lastDrag = [_window convertPointToScreen:[event locationInWindow]];
    _pressTime = [event timestamp];
    _held = true;
}

- (void)leftUp:(NSEvent*)event {
    if (!_held) return;
    [self dragTo:[_window convertPointToScreen:[event locationInWindow]]];
    const auto wasDrag = _dragging;
    _held = _dragging = false;
    [_dragTimer invalidate];
    _dragTimer = nil;
    if (wasDrag) {
        [self savePetPosition];
        [self resumeBackgroundMotion];
        return;
    }

    switch (_click) {
    case Click::Double: [self action:Moves::Jump]; break;
    case Click::Showcase: [self action:Moves::Showcase]; break;
    case Click::Wave: [self action:Moves::Wave]; break;
    case Click::Wake: if ([self isAsleep]) [self wake]; break;
    case Click::Single:
        if (_motion != Motion::Waking) {
            const auto wait = _pressTime + [NSEvent doubleClickInterval] - Now();
            if (wait > 0) _clickTimer = PlaceTimer(wait, self, @selector(singleClick:));
            else [self action:Moves::Greet];
        }
        break;
    }
}

- (void)drag:(NSEvent*)event {
    if (!_held) return;
    [self dragTo:[_window convertPointToScreen:[event locationInWindow]]];
}

- (void)dragTo:(NSPoint)cursor {
    const auto deltaX = cursor.x - _lastDrag.x;
    const auto deltaY = cursor.y - _lastDrag.y;
    if (!_dragging) {
        if (std::abs(cursor.x - _press.x) < 4 && std::abs(cursor.y - _press.y) < 4) return;
        _dragging = true;
        [self cancelClick];
        [self play:Moves::Idle motion:Motion::Drag fromFrame:0];
    }
    if (deltaX == 0 && deltaY == 0) return;
    _lastDrag = cursor;

    const auto previous = [_window frame];
    auto next = previous;
    next.origin.x += deltaX;
    next.origin.y += deltaY;
    if (auto* display = NearestScreen(cursor)) {
        next = ResizedPetFrame(next, _petScale, [display visibleFrame]);
    }
    [self applyPetFrame:next];

    if (std::abs(deltaX) >= 1 && next.origin.x != previous.origin.x) {
        const Playlist gait = deltaX < 0 ? Playlist{Moves::Left} : Playlist{Moves::Right};
        if (_playlist.data() != gait.data()) {
            [self play:gait motion:Motion::Drag fromFrame:_frame % gait[0].size()];
        }
        _lastHorizontalDrag = Now();
        if (!_dragTimer) _dragTimer = PlaceTimer(DragIdleDelay, self, @selector(pauseDrag:));
    }
}

- (void)pauseDrag:(NSTimer*)timer {
    if (timer != _dragTimer) return;
    _dragTimer = nil;
    if (!_dragging) return;
    const auto remaining = _lastHorizontalDrag + DragIdleDelay - Now();
    if (remaining > 0) {
        _dragTimer = PlaceTimer(std::max(remaining, 0.01), self, @selector(pauseDrag:));
    } else {
        [self play:Moves::Idle motion:Motion::Drag fromFrame:0];
    }
}

- (void)hover:(NSEvent*)event {
    if (!_mouseGestures || _held || _clickTimer ||
        (_motion != Motion::Idle && _motion != Motion::Working)) return;
    const auto point = [_view convertPoint:[event locationInWindow] fromView:nil];
    const auto bounds = [_view bounds];
    if (bounds.size.width <= 0 || bounds.size.height <= 0) return;
    const auto x = (point.x - bounds.origin.x) * CellWidth / bounds.size.width;
    const auto y = (point.y - bounds.origin.y) * CellHeight / bounds.size.height;
    const auto ms = static_cast<std::uint64_t>([event timestamp] * 1000);
    switch (_strokes.Move(x, y, ms)) {
    case Stroke::Rub: [self action:Moves::Rub]; break;
    case Stroke::Up: [self action:Moves::Stretch]; break;
    case Stroke::None: break;
    }
}

- (void)leave { _strokes.Reset(); }

- (void)rightUp:(NSEvent*)event {
    if (_held) return;
    [self cancelClick];
    if ([event modifierFlags] & NSEventModifierFlagShift) {
        [NSMenu popUpContextMenu:_menu withEvent:event forView:_view];
    } else {
        [self toggleSleep];
    }
}

- (BOOL)key:(NSEvent*)event {
    switch ([event keyCode]) {
    case 53: [self exitApp:nil]; return YES;
    case 36: [self greet:nil]; return YES;
    case 49: [self jump:nil]; return YES;
    default: return NO;
    }
}

- (NSMenuItem*)item:(NSString*)title action:(SEL)action key:(NSString*)key inMenu:(NSMenu*)menu {
    auto* item = [[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:key];
    [item setTarget:self];
    [menu addItem:item];
    return item;
}

- (void)makeMenu {
    _menu = [[NSMenu alloc] initWithTitle:@"Little Hippo"];
    [self item:@"Settings…" action:@selector(showSettings:) key:@"," inMenu:_menu];
    _visibilityItem = [self item:@"Hide Pet" action:@selector(toggleVisibility:) key:@"" inMenu:_menu];
    [self item:@"Reset Position" action:@selector(resetPosition:) key:@"" inMenu:_menu];
    _workModeItem = [self item:@"Work Mode" action:@selector(toggleWorkMode:) key:@"" inMenu:_menu];
    [_menu addItem:[NSMenuItem separatorItem]];

    auto* moves = [[NSMenu alloc] initWithTitle:@"Moves"];
    [self item:@"Greet and Roll  (Click or Return)" action:@selector(greet:) key:@"" inMenu:moves];
    [self item:@"Wave  (Shift + click)" action:@selector(wave:) key:@"" inMenu:moves];
    [self item:@"Roll" action:@selector(roll:) key:@"" inMenu:moves];
    [self item:@"Jump  (Double-click or Space)" action:@selector(jump:) key:@"" inMenu:moves];
    [self item:@"Rub Belly  (Brush left and right)" action:@selector(rub:) key:@"" inMenu:moves];
    [self item:@"Stretch  (Swipe up)" action:@selector(stretch:) key:@"" inMenu:moves];
    [self item:@"Sleep or Wake  (Right-click)" action:@selector(sleep:) key:@"" inMenu:moves];
    [moves addItem:[NSMenuItem separatorItem]];
    [self item:@"Clasp Paws" action:@selector(clasp:) key:@"" inMenu:moves];
    [self item:@"Focused Work" action:@selector(work:) key:@"" inMenu:moves];
    [self item:@"Preview Typing" action:@selector(previewTyping:) key:@"" inMenu:moves];
    [self item:@"Review" action:@selector(review:) key:@"" inMenu:moves];
    [self item:@"Look Around" action:@selector(lookAround:) key:@"" inMenu:moves];
    [self item:@"Preview Walking Left  (Drag left)" action:@selector(walkLeft:) key:@"" inMenu:moves];
    [self item:@"Preview Walking Right  (Drag right)" action:@selector(walkRight:) key:@"" inMenu:moves];
    auto* parent = [[NSMenuItem alloc] initWithTitle:@"Moves" action:nullptr keyEquivalent:@""];
    [_menu addItem:parent];
    [_menu setSubmenu:moves forItem:parent];
    [self item:@"Play All Moves  (⌘ + click)" action:@selector(showcase:) key:@"" inMenu:_menu];
    [_menu addItem:[NSMenuItem separatorItem]];
    [self item:@"Controls" action:@selector(controls:) key:@"" inMenu:_menu];
    [self item:@"Quit Little Hippo" action:@selector(exitApp:) key:@"q" inMenu:_menu];
}

- (void)showSettings:(id)sender {
    (void)sender;
    if (!_settings) [self makeSettings];
    if ([_settings isVisible]) {
        [self clampSettingsPosition];
    } else {
        const auto pet = [_window frame];
        if (auto* display = NearestScreen(BottomCenter(pet))) {
            const auto visible = [display visibleFrame];
            const auto largest = ResizedPetFrame(pet, std::max(_petScale, PetScale::Preview), visible);
            [_settings setFrameOrigin:SettingsNearPet([_settings frame].size, largest, visible).origin];
        }
    }
    [self updateSizeControls];
    [self updateVisibility];
    [self updateLoginControl];
    [_settings makeKeyAndOrderFront:nil];
    [_settings orderFrontRegardless];
}

- (void)clampSettingsPosition {
    const auto frame = [_settings frame];
    if (auto* display = NearestScreen({BottomCenter(frame).x, frame.origin.y + frame.size.height / 2})) {
        [_settings setFrameOrigin:ClampPetFrame(frame, [display visibleFrame]).origin];
    }
}

- (void)makeSettings {
    const NSRect frame{{0, 0}, SettingsContent};
    _settings = [[NSWindow alloc] initWithContentRect:frame
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
        backing:NSBackingStoreBuffered defer:NO];
    [_settings setTitle:@"Little Hippo Settings"];
    [_settings setReleasedWhenClosed:NO];
    [_settings setLevel:NSFloatingWindowLevel + 1];
    auto* content = [[NSView alloc] initWithFrame:frame];

    auto* icon = [[NSImageView alloc] initWithFrame:NSRect{{24, 354}, {66, 66}}];
    [icon setImage:BundledImage(@"LittleHippo", @"icns")];
    [content addSubview:icon];
    SettingsLabel(content, @"Little Hippo", {{104, 373}, {308, 32}}, 25);

    SettingsLabel(content, @"Size", {{24, 324}, {400, 21}}, 15);
    _sizeDecrease = SettingsButton(content, self, @"−", @selector(stepPetSize:), {{24, 281}, {44, 32}});
    [_sizeDecrease setAccessibilityLabel:@"Decrease pet size"];
    _sizeInput = [[NSTextField alloc] initWithFrame:NSRect{{74, 284}, {101, 26}}];
    [_sizeInput setAlignment:NSTextAlignmentCenter];
    [_sizeInput setEditable:YES];
    [_sizeInput setAccessibilityLabel:@"Pet size percentage"];
    [_sizeInput setAccessibilityHelp:SizeEntryHelp];
    [_sizeInput setTarget:self];
    [_sizeInput setAction:@selector(applyPetSize:)];
    [_sizeInput setDelegate:(id)self];
    [content addSubview:_sizeInput];
    SettingsLabel(content, @"%", {{178, 287}, {15, 19}});
    _sizeIncrease = SettingsButton(content, self, @"+", @selector(stepPetSize:), {{194, 281}, {40, 32}});
    [_sizeIncrease setAccessibilityLabel:@"Increase pet size"];
    auto* apply = SettingsButton(content, self, @"Apply", @selector(applyPetSize:), {{237, 281}, {65, 32}});
    [apply setKeyEquivalent:@"\r"];
    SettingsButton(content, self, @"Reset to 100%", @selector(resetSize:), {{307, 281}, {118, 32}});
    _sizeFeedback = SettingsLabel(content, @"", {{24, 263}, {400, 17}});

    SettingsLabel(content, @"Behavior", {{24, 242}, {400, 22}}, 15);
    _topmostCheck = SettingsButton(content, self, @"Keep on top", @selector(toggleOnTop:), {{24, 211}, {400, 23}}, true);
    _gesturesCheck = SettingsButton(content, self, @"Mouse gestures", @selector(toggleGestures:), {{24, 178}, {400, 23}}, true);
    [_gesturesCheck setToolTip:@"Brush the belly or swipe upward without clicking."];
    _pauseIdleCheck = SettingsButton(content, self, @"Pause idle motion", @selector(togglePauseIdle:), {{24, 145}, {400, 23}}, true);
    [_pauseIdleCheck setToolTip:@"Keep the pet still between actions."];
    [_topmostCheck setState:_keepOnTop ? NSControlStateValueOn : NSControlStateValueOff];
    [_gesturesCheck setState:_mouseGestures ? NSControlStateValueOn : NSControlStateValueOff];
    [_pauseIdleCheck setState:_pauseIdle ? NSControlStateValueOn : NSControlStateValueOff];

    SettingsLabel(content, @"Desktop", {{24, 103}, {400, 22}}, 15);
    _startupCheck = SettingsButton(content, self, @"Start at login", @selector(toggleStartup:), {{24, 70}, {400, 23}}, true);
    SettingsButton(content, self, @"Reset Position", @selector(resetPosition:), {{24, 22}, {122, 32}});
    _visibilityButton = SettingsButton(content, self, @"Hide Pet", @selector(toggleVisibility:), {{158, 22}, {112, 32}});

    [_settings setContentView:content];
    [_settings center];
}

- (void)updateSizeControls {
    [_sizeInput abortEditing];
    const auto formatted = PetScale::Format(_petScale);
    [_sizeInput setStringValue:[NSString stringWithUTF8String:formatted.c_str()]];
    [self updateSizeButtons:_petScale];

    const auto frame = [_window frame];
    const auto factor = static_cast<CGFloat>(_petScale) / PetScale::Default;
    const auto fits = frame.size.width + 0.5 >= CellWidth * factor && frame.size.height + 0.5 >= CellHeight * factor;
    [self sizeFeedback:fits ? @"Use Apply or Return to set the percentage." : @"Display size is limited to the available screen area."
        color:[NSColor secondaryLabelColor]];
}

- (void)sizeFeedback:(NSString*)message color:(NSColor*)color {
    [_sizeFeedback setTextColor:color];
    [_sizeFeedback setStringValue:message];
    [_sizeInput setAccessibilityHelp:message];
}

- (void)updateSizeButtons:(PetScale::Value)scale {
    [_sizeDecrease setEnabled:scale > PetScale::Minimum];
    [_sizeIncrease setEnabled:scale < PetScale::Maximum];
}

- (std::optional<PetScale::Value>)sizeEntry {
    auto* editor = [_sizeInput currentEditor];
    auto* text = editor ? [editor string] : [_sizeInput stringValue];
    const auto* encoded = [text UTF8String];
    return encoded ? PetScale::Parse(std::string_view(encoded)) : std::nullopt;
}

- (void)controlTextDidChange:(NSNotification*)notification {
    (void)notification;
    [self updateSizeButtons:[self sizeEntry].value_or(_petScale)];
    [self sizeFeedback:SizeEntryHelp color:[NSColor secondaryLabelColor]];
}

- (void)applyPetSize:(id)sender {
    (void)sender;
    if (const auto scale = [self sizeEntry]) {
        [self setPetScale:*scale];
        return;
    }
    const auto minimum = PetScale::Format(PetScale::Minimum);
    const auto maximum = PetScale::Format(PetScale::Maximum);
    auto* error = [NSString stringWithFormat:@"Use %@%% to %@%%, with up to two decimals.",
        [NSString stringWithUTF8String:minimum.c_str()], [NSString stringWithUTF8String:maximum.c_str()]];
    [self sizeFeedback:error color:[NSColor systemRedColor]];
    [_settings makeFirstResponder:_sizeInput];
    [_sizeInput selectText:nil];
}

- (void)stepPetSize:(NSButton*)button {
    const auto base = [self sizeEntry].value_or(_petScale);
    [self setPetScale:PetScale::Step(base, button == _sizeDecrease ? -1 : 1)];
}

- (void)resetSize:(id)sender {
    (void)sender;
    [self setPetScale:PetScale::Default];
}

- (void)setPetScale:(PetScale::Value)scale {
    if (scale != _petScale) {
        const auto current = [_window frame];
        NSScreen* display = NearestScreen(BottomCenter(current));
        if (!display) return;
        _petScale = scale;
        [self applyPetFrame:ResizedPetFrame(current, scale, [display visibleFrame])];
        _strokes.Reset();
        [self savePetPosition];
    }
    [[NSUserDefaults standardUserDefaults] setInteger:scale forKey:PetScalePreference];
    [self updateSizeControls];
}

- (void)toggleOnTop:(NSButton*)button {
    _keepOnTop = [button state] == NSControlStateValueOn;
    [[NSUserDefaults standardUserDefaults] setBool:_keepOnTop forKey:KeepOnTopPreference];
    [_window setLevel:_keepOnTop ? NSFloatingWindowLevel : NSNormalWindowLevel];
    if (_keepOnTop && !_hidden) [_window orderFrontRegardless];
}

- (void)toggleGestures:(NSButton*)button {
    _mouseGestures = [button state] == NSControlStateValueOn;
    [[NSUserDefaults standardUserDefaults] setBool:_mouseGestures forKey:GesturesPreference];
    [self updateGestureTracking];
}

- (void)togglePauseIdle:(NSButton*)button {
    _pauseIdle = [button state] == NSControlStateValueOn;
    [[NSUserDefaults standardUserDefaults] setBool:_pauseIdle forKey:PauseIdlePreference];
    if (!_hidden && _motion == Motion::Idle) [self resumeBackgroundMotion];
}

- (void)updateLoginControl {
    const auto status = [[LoginServiceClass() mainAppService] status];
    [_startupCheck setState:(status == LoginEnabled || status == LoginNeedsApproval)
        ? NSControlStateValueOn : NSControlStateValueOff];
}

- (void)toggleStartup:(id)sender {
    (void)sender;
    Class<HippoLoginServiceClass> serviceClass = LoginServiceClass();
    if (id<HippoLoginService> service = [serviceClass mainAppService]) {
        const auto status = [service status];
        const BOOL disabling = status == LoginEnabled || status == LoginNeedsApproval;
        NSError* error = nil;
        const BOOL changed = disabling ? [service unregisterAndReturnError:&error] :
            [service registerAndReturnError:&error];
        if (!changed) {
            Alert(@"Could not change Open at Login", [error localizedDescription]);
        } else if (!disabling && [service status] == LoginNeedsApproval) {
            [serviceClass openSystemSettingsLoginItems];
        }
        [self updateLoginControl];
        return;
    }
    Alert(@"Open at Login", @"Add Little Hippo to Login Items in your Mac's system preferences.");
    [self updateLoginControl];
}

- (void)greet:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Greet]; }
- (void)wave:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Wave]; }
- (void)roll:(id)sender { (void)sender; [self cancelClick]; [self action:Roll]; }
- (void)jump:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Jump]; }
- (void)stretch:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Stretch]; }
- (void)rub:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Rub]; }
- (void)sleep:(id)sender { (void)sender; [self cancelClick]; [self toggleSleep]; }
- (void)showcase:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Showcase]; }
- (void)clasp:(id)sender { (void)sender; [self cancelClick]; [self action:Clasp]; }
- (void)work:(id)sender { (void)sender; [self cancelClick]; [self action:Work]; }
- (void)previewTyping:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Typing]; }
- (void)review:(id)sender { (void)sender; [self cancelClick]; [self action:Review]; }
- (void)lookAround:(id)sender { (void)sender; [self cancelClick]; [self action:LookAround]; }
- (void)walkLeft:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Left]; }
- (void)walkRight:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Right]; }

- (void)controls:(id)sender {
    (void)sender;
    Alert(@"Little Hippo Controls",
        @"Click  ·  Wave, then roll\n"
         "Double-click  ·  Jump\n"
         "Move up from the belly  ·  Stretch\n"
         "Brush the belly left and right  ·  Rub belly\n"
         "Right-click  ·  Sleep or wake\n"
         "Shift + click  ·  Wave\n"
         "⌘ + click  ·  Play all moves\n"
         "Work Mode  ·  Keep typing until you turn it off\n"
         "Hold and drag  ·  Move the pet\n"
         "Shift + right-click  ·  Menu\n"
         "Esc  ·  Quit");
}

- (void)exitApp:(id)sender {
    (void)sender;
    [_clickTimer invalidate];
    [_frameTimer invalidate];
    [_dragTimer invalidate];
    [[NSApplication sharedApplication] terminate:self];
}
@end

int main() {
    @autoreleasepool {
        LogStartup("Little Hippo 2.3.0 starting");
        auto* app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        __attribute__((objc_precise_lifetime)) HippoController* hippo = [HippoController new];
        [app setDelegate:(id)hippo];
        [app run];
    }
    return 0;
}
