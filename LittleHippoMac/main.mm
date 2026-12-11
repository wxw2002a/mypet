#include "cocoa_compat.h"
#include "../LittleHippoNative/animations.h"
#include "../LittleHippoNative/input.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>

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
    constexpr NSInteger DefaultPetSize = 100;
    constexpr std::array<NSInteger, 5> PetSizes{75, 100, 125, 150, 200};
    constexpr NSSize SizePanelContent{184, 52};
    NSString* const PetSizePreference = @"PetSizePercent";
    constexpr NSInteger LoginEnabled = 1;
    constexpr NSInteger LoginNeedsApproval = 2;
    enum class Motion { Idle, Action, Drag, LyingDown, Sleeping, Waking };
    enum class Click { Single, Double, Wave, Showcase, Wake };

    struct DecodedFrame {
        int resource = 0;
        std::uint64_t lastUsed = 0;
        __strong NSImage* image = nil;
    };

    NSTimeInterval Now() { return [[NSProcessInfo processInfo] systemUptime]; }

    bool ValidPetSize(NSInteger percent) {
        return std::find(PetSizes.begin(), PetSizes.end(), percent) != PetSizes.end();
    }

    NSSize FittedPetSize(NSInteger percent, NSSize visible) {
        const CGFloat scale = std::min({static_cast<CGFloat>(percent) / 100,
            visible.width / CellWidth, visible.height / CellHeight});
        return {CellWidth * scale, CellHeight * scale};
    }

    NSRect ClampPetFrame(NSRect frame, NSRect visible) {
        const CGFloat spareWidth = std::max<CGFloat>(0, visible.size.width - frame.size.width);
        const CGFloat spareHeight = std::max<CGFloat>(0, visible.size.height - frame.size.height);
        frame.origin.x = std::clamp(frame.origin.x, visible.origin.x, visible.origin.x + spareWidth);
        frame.origin.y = std::clamp(frame.origin.y, visible.origin.y, visible.origin.y + spareHeight);
        return frame;
    }

    NSRect ResizedPetFrame(NSRect frame, NSInteger percent, NSRect visible) {
        const auto size = FittedPetSize(percent, visible.size);
        frame.origin.x += (frame.size.width - size.width) / 2;
        frame.size = size;
        return ClampPetFrame(frame, visible);
    }

    NSInteger NextPetSize(NSInteger percent, int step) {
        const auto current = std::find(PetSizes.begin(), PetSizes.end(), percent);
        const auto lastIndex = static_cast<std::ptrdiff_t>(PetSizes.size() - 1);
        const auto index = std::clamp(current - PetSizes.begin() + step, std::ptrdiff_t{0}, lastIndex);
        return PetSizes[static_cast<size_t>(index)];
    }

    NSPoint SizePanelOrigin(NSSize panel, NSRect pet, NSRect largestPet, NSRect visible) {
        constexpr CGFloat gap = 12;
        const auto rightEdge = visible.origin.x + visible.size.width;
        const auto topEdge = visible.origin.y + visible.size.height;
        // Reserve space for repeated + presses before falling back to the current size.
        for (const auto& area : {largestPet, pet}) {
            const auto left = area.origin.x - panel.width - gap;
            const auto right = area.origin.x + area.size.width + gap;
            const auto above = area.origin.y + area.size.height + gap;
            const auto below = area.origin.y - panel.height - gap;
            const auto middleX = area.origin.x + (area.size.width - panel.width) / 2;
            const auto middleY = area.origin.y + (area.size.height - panel.height) / 2;
            if (left >= visible.origin.x) return ClampPetFrame({{left, middleY}, panel}, visible).origin;
            if (right + panel.width <= rightEdge) return ClampPetFrame({{right, middleY}, panel}, visible).origin;
            if (above + panel.height <= topEdge) return ClampPetFrame({{middleX, above}, panel}, visible).origin;
            if (below >= visible.origin.y) return ClampPetFrame({{middleX, below}, panel}, visible).origin;
        }
        return ClampPetFrame({{visible.origin.x, topEdge - panel.height}, panel}, visible).origin;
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
}
@property(nonatomic, weak) HippoController* hippo;
@property(nonatomic, strong) NSImage* image;
@end

@interface HippoWindow : NSWindow
@end

@interface HippoController : NSObject {
    HippoWindow* _window;
    HippoView* _view;
    NSStatusItem* _status;
    NSMenu* _menu;
    NSPanel* _sizePanel;
    NSButton* _sizeDecrease;
    NSButton* _sizeIncrease;
    NSTextField* _sizeLabel;
    NSMenuItem* _startup;
    NSInteger _sizePercent;
    NSTimer* _frameTimer;
    NSTimer* _clickTimer;
    NSTimer* _dragTimer;
    Playlist _playlist;
    Motion _motion;
    PetStrokes _strokes;
    std::array<DecodedFrame, 6> _cache;
    std::uint64_t _access;
    size_t _clip;
    size_t _frame;
    NSPoint _press;
    NSPoint _lastDrag;
    NSTimeInterval _pressTime;
    Click _click;
    bool _held;
    bool _dragging;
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
    if (_tracking) [self removeTrackingArea:_tracking];
    const auto options = NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved |
        NSTrackingActiveAlways | NSTrackingInVisibleRect;
    _tracking = [[NSTrackingArea alloc] initWithRect:[self bounds] options:options owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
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
    if (_window) [_window makeKeyAndOrderFront:nil];
    return YES;
}

- (BOOL)start {
    NSScreen* display = [NSScreen mainScreen];
    if (!display) display = [[NSScreen screens] firstObject];
    if (!display) {
        LogStartup("No display was available after AppKit completed startup");
        return NO;
    }
    const auto saved = [[NSUserDefaults standardUserDefaults] integerForKey:PetSizePreference];
    _sizePercent = ValidPetSize(saved) ? saved : DefaultPetSize;
    const auto screen = [display visibleFrame];
    const auto size = FittedPetSize(_sizePercent, screen.size);
    const auto position = ClampPetFrame(
        {{screen.origin.x + screen.size.width - size.width - 24, screen.origin.y + 24}, size}, screen);
    _window = [[HippoWindow alloc] initWithContentRect:position styleMask:NSWindowStyleMaskBorderless
        backing:NSBackingStoreBuffered defer:NO];
    if (!_window) return NO;
    [_window setTitle:@"Little Hippo"];
    [_window setOpaque:NO];
    [_window setBackgroundColor:[NSColor clearColor]];
    [_window setHasShadow:NO];
    [_window setReleasedWhenClosed:NO];
    [_window setLevel:NSFloatingWindowLevel];
    [_window setCollectionBehavior:NSWindowCollectionBehaviorCanJoinAllSpaces |
        NSWindowCollectionBehaviorFullScreenAuxiliary];
    [_window setAcceptsMouseMovedEvents:YES];

    _view = [[HippoView alloc] initWithFrame:NSRect{{0, 0}, size}];
    _view.hippo = self;
    [_window setContentView:_view];
    [_window makeFirstResponder:_view];
    if (![self picture:Moves::idle[0].resource]) {
        LogStartup("The app bundle's initial PNG could not be loaded");
        return NO;
    }

    [self makeMenu];
    _status = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
    auto* iconPath = [[NSBundle mainBundle] pathForResource:@"MenuIcon" ofType:@"png"];
    NSImage* icon = iconPath ? [[NSImage alloc] initWithContentsOfFile:iconPath] : nil;
    [icon setSize:NSSize{18, 18}];
    [icon setTemplate:NO];
    [[_status button] setImage:icon];
    [[_status button] setToolTip:@"Little Hippo"];
    [_status setMenu:_menu];
    [self idle];
    [_window makeKeyAndOrderFront:nil];
    [_window orderFrontRegardless];
    LogStartup("Desktop pet shown");
    return YES;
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

- (void)action:(Playlist)playlist { [self play:playlist motion:Motion::Action fromFrame:0]; }
- (void)idle { [self play:Moves::Idle motion:Motion::Idle fromFrame:0]; }

- (void)drawPose {
    const auto frame = _playlist[_clip][_frame];
    if (auto* image = [self picture:frame.resource]) {
        _view.image = image;
        [_view setNeedsDisplay:YES];
    }
    [_frameTimer invalidate];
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
    } else if (_motion == Motion::Idle || _motion == Motion::Sleeping || _motion == Motion::Drag) {
        _clip = _frame = 0;
    } else {
        [self idle];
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
    _press = _lastDrag = [NSEvent mouseLocation];
    _pressTime = [event timestamp];
    _held = true;
}

- (void)leftUp:(NSEvent*)event {
    if (!_held) return;
    (void)event;
    const auto wasDrag = _dragging;
    _held = _dragging = false;
    [_dragTimer invalidate];
    _dragTimer = nil;
    if (wasDrag) {
        [self idle];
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
    (void)event;
    const auto cursor = [NSEvent mouseLocation];
    const auto deltaX = cursor.x - _lastDrag.x;
    const auto deltaY = cursor.y - _lastDrag.y;
    if (!_dragging) {
        if (std::abs(cursor.x - _press.x) < 4 && std::abs(cursor.y - _press.y) < 4) return;
        _dragging = true;
        [self cancelClick];
        [self play:Moves::Idle motion:Motion::Drag fromFrame:0];
    }

    if (std::abs(deltaX) >= 1) {
        const Playlist gait = deltaX < 0 ? Playlist{Moves::Left} : Playlist{Moves::Right};
        if (_playlist.data() != gait.data()) {
            [self play:gait motion:Motion::Drag fromFrame:_frame % gait[0].size()];
        }
        [_dragTimer invalidate];
        _dragTimer = PlaceTimer(0.19, self, @selector(pauseDrag:));
    }
    const auto origin = [_window frame].origin;
    [_window setFrameOrigin:NSPoint{origin.x + deltaX, origin.y + deltaY}];
    _lastDrag = cursor;
}

- (void)pauseDrag:(NSTimer*)timer {
    if (timer != _dragTimer) return;
    _dragTimer = nil;
    if (_dragging) [self play:Moves::Idle motion:Motion::Drag fromFrame:0];
}

- (void)hover:(NSEvent*)event {
    if (_held || _clickTimer || _motion != Motion::Idle) return;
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

- (NSMenuItem*)item:(NSString*)title action:(SEL)action key:(NSString*)key {
    auto* item = [[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:key];
    [item setTarget:self];
    [_menu addItem:item];
    return item;
}

- (void)makeMenu {
    _menu = [[NSMenu alloc] initWithTitle:@"Little Hippo"];
    [_menu setDelegate:(id)self];
    [self item:@"Greet and Roll" action:@selector(greet:) key:@""];
    [self item:@"Jump" action:@selector(jump:) key:@""];
    [self item:@"Stretch" action:@selector(stretch:) key:@""];
    [self item:@"Rub Belly" action:@selector(rub:) key:@""];
    [self item:@"Sleep or Wake" action:@selector(sleep:) key:@""];
    [self item:@"Play All Moves" action:@selector(showcase:) key:@""];
    [_menu addItem:[NSMenuItem separatorItem]];
    [self item:@"Pet Size…" action:@selector(showSizePanel:) key:@""];
    _startup = [self item:@"Open at Login" action:@selector(toggleStartup:) key:@""];
    [self item:@"Controls" action:@selector(controls:) key:@""];
    [self item:@"Quit Little Hippo" action:@selector(exitApp:) key:@"q"];
}

- (void)showSizePanel:(id)sender {
    (void)sender;
    if (!_sizePanel) [self makeSizePanel];
    if (auto* display = [self petScreen]) {
        const auto visible = [display visibleFrame];
        const auto pet = [_window frame];
        const auto largest = ResizedPetFrame(pet, PetSizes.back(), visible);
        [_sizePanel setFrameOrigin:SizePanelOrigin([_sizePanel frame].size, pet, largest, visible)];
    }
    [self updateSizePanel];
    [_sizePanel makeKeyAndOrderFront:nil];
    [_sizePanel orderFrontRegardless];
}

- (void)makeSizePanel {
    const NSRect frame{{0, 0}, SizePanelContent};
    _sizePanel = [[NSPanel alloc] initWithContentRect:frame
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskUtilityWindow
        backing:NSBackingStoreBuffered defer:NO];
    [_sizePanel setTitle:@"Pet Size"];
    [_sizePanel setReleasedWhenClosed:NO];
    [_sizePanel setFloatingPanel:YES];
    [_sizePanel setHidesOnDeactivate:NO];

    auto* content = [[NSView alloc] initWithFrame:frame];
    _sizeDecrease = [NSButton buttonWithTitle:@"−" target:self action:@selector(stepPetSize:)];
    [_sizeDecrease setFrame:NSRect{{12, 12}, {44, 28}}];
    [_sizeDecrease setAccessibilityLabel:@"Decrease pet size"];
    _sizeLabel = [NSTextField labelWithString:@""];
    [_sizeLabel setFrame:NSRect{{60, 16}, {64, 20}}];
    [_sizeLabel setAlignment:NSTextAlignmentCenter];
    _sizeIncrease = [NSButton buttonWithTitle:@"+" target:self action:@selector(stepPetSize:)];
    [_sizeIncrease setFrame:NSRect{{128, 12}, {44, 28}}];
    [_sizeIncrease setAccessibilityLabel:@"Increase pet size"];
    [content addSubview:_sizeDecrease];
    [content addSubview:_sizeLabel];
    [content addSubview:_sizeIncrease];
    [_sizePanel setContentView:content];
}

- (NSScreen*)petScreen {
    NSScreen* display = [_window screen];
    return display ? display : [NSScreen mainScreen];
}

- (void)updateSizePanel {
    [_sizeLabel setStringValue:[NSString stringWithFormat:@"%ld%%", _sizePercent]];
    [_sizeDecrease setEnabled:_sizePercent > PetSizes.front()];
    [_sizeIncrease setEnabled:_sizePercent < PetSizes.back()];
}

- (void)stepPetSize:(NSButton*)button {
    const auto percent = NextPetSize(_sizePercent, button == _sizeDecrease ? -1 : 1);
    if (percent == _sizePercent) return;
    NSScreen* display = [self petScreen];
    if (!display) return;

    const auto frame = ResizedPetFrame([_window frame], percent, [display visibleFrame]);
    [_window setFrame:frame display:NO];
    [_view setFrameSize:frame.size];
    [_view setNeedsDisplay:YES];
    _strokes.Reset();

    _sizePercent = percent;
    [[NSUserDefaults standardUserDefaults] setInteger:percent forKey:PetSizePreference];
    [self updateSizePanel];
}

- (void)menuWillOpen:(NSMenu*)menu {
    (void)menu;
    const auto status = [[LoginServiceClass() mainAppService] status];
    [_startup setState:(status == LoginEnabled || status == LoginNeedsApproval)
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
        return;
    }
    Alert(@"Open at Login", @"Add Little Hippo to Login Items in your Mac's system preferences.");
}

- (void)greet:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Greet]; }
- (void)jump:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Jump]; }
- (void)stretch:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Stretch]; }
- (void)rub:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Rub]; }
- (void)sleep:(id)sender { (void)sender; [self cancelClick]; [self toggleSleep]; }
- (void)showcase:(id)sender { (void)sender; [self cancelClick]; [self action:Moves::Showcase]; }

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
        LogStartup("Little Hippo 2.1.1 starting");
        auto* app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        __attribute__((objc_precise_lifetime)) HippoController* hippo = [HippoController new];
        [app setDelegate:(id)hippo];
        [app run];
    }
    return 0;
}
