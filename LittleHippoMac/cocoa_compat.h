#pragma once

#if __has_include(<Cocoa/Cocoa.h>)
#import <Cocoa/Cocoa.h>
#else

// Minimal public Cocoa declarations for a cross-build without an Apple SDK.
// Normal macOS builds use the SDK headers above.
#if defined(__aarch64__) || defined(__arm64__)
using BOOL = bool;
#else
using BOOL = signed char;
#endif
#define YES ((BOOL)1)
#define NO ((BOOL)0)
#define nil ((id)0)

using NSInteger = long;
using NSUInteger = unsigned long;
using CGFloat = double;
using NSTimeInterval = double;
struct NSPoint { CGFloat x, y; };
struct NSSize { CGFloat width, height; };
struct NSRect { NSPoint origin; NSSize size; };

inline constexpr NSUInteger NSWindowStyleMaskBorderless = 0;
inline constexpr NSUInteger NSWindowStyleMaskTitled = 1 << 0;
inline constexpr NSUInteger NSWindowStyleMaskClosable = 1 << 1;
inline constexpr NSUInteger NSBackingStoreBuffered = 2;
inline constexpr NSInteger NSNormalWindowLevel = 0;
inline constexpr NSInteger NSFloatingWindowLevel = 3;
inline constexpr NSUInteger NSWindowCollectionBehaviorCanJoinAllSpaces = 1;
inline constexpr NSUInteger NSWindowCollectionBehaviorFullScreenAuxiliary = 1 << 8;
inline constexpr NSInteger NSApplicationActivationPolicyRegular = 0;
inline constexpr NSInteger NSImageCacheNever = 3;
inline constexpr NSUInteger NSCompositingOperationCopy = 1;
inline constexpr NSUInteger NSTrackingMouseEnteredAndExited = 0x01;
inline constexpr NSUInteger NSTrackingMouseMoved = 0x02;
inline constexpr NSUInteger NSTrackingActiveAlways = 0x80;
inline constexpr NSUInteger NSTrackingInVisibleRect = 0x200;
inline constexpr NSUInteger NSEventModifierFlagShift = 1 << 17;
inline constexpr NSUInteger NSEventModifierFlagCommand = 1 << 20;
inline constexpr NSInteger NSControlStateValueOn = 1;
inline constexpr NSInteger NSControlStateValueOff = 0;
inline constexpr CGFloat NSVariableStatusItemLength = -1;
inline constexpr NSInteger NSTextAlignmentCenter = 2;

@class NSString, NSView, NSEvent, NSColor, NSWindow, NSError, NSMenu, NSImage, NSNotification;

__attribute__((objc_root_class))
@interface NSObject
+ (instancetype)alloc;
+ (instancetype)new;
- (instancetype)init;
@end

@interface NSString : NSObject
+ (instancetype)stringWithFormat:(NSString*)format, ...;
+ (instancetype)stringWithUTF8String:(const char*)string;
- (const char*)UTF8String;
@end
extern "C" Class NSClassFromString(NSString* name);

@interface NSArray<__covariant ObjectType> : NSObject
- (ObjectType)firstObject;
- (NSUInteger)count;
- (ObjectType)objectAtIndex:(NSUInteger)index;
@end

@interface NSError : NSObject
- (NSString*)localizedDescription;
@end

@interface NSBundle : NSObject
+ (instancetype)mainBundle;
- (NSString*)pathForResource:(NSString*)name ofType:(NSString*)type;
- (NSString*)pathForResource:(NSString*)name ofType:(NSString*)type inDirectory:(NSString*)directory;
@end

@interface NSProcessInfo : NSObject
+ (instancetype)processInfo;
- (NSTimeInterval)systemUptime;
@end

@interface NSUserDefaults : NSObject
+ (instancetype)standardUserDefaults;
- (id)objectForKey:(NSString*)key;
- (BOOL)boolForKey:(NSString*)key;
- (NSInteger)integerForKey:(NSString*)key;
- (double)doubleForKey:(NSString*)key;
- (void)setBool:(BOOL)value forKey:(NSString*)key;
- (void)setInteger:(NSInteger)value forKey:(NSString*)key;
- (void)setDouble:(double)value forKey:(NSString*)key;
- (void)removeObjectForKey:(NSString*)key;
@end

@interface NSTimer : NSObject
+ (instancetype)timerWithTimeInterval:(NSTimeInterval)time target:(id)target
    selector:(SEL)selector userInfo:(id)info repeats:(BOOL)repeats;
- (void)invalidate;
@end

@interface NSRunLoop : NSObject
+ (instancetype)mainRunLoop;
- (void)addTimer:(NSTimer*)timer forMode:(NSString*)mode;
@end
extern "C" NSString* const NSRunLoopCommonModes;

@interface NSApplication : NSObject
+ (instancetype)sharedApplication;
- (BOOL)setActivationPolicy:(NSInteger)policy;
- (void)setDelegate:(id)delegate;
- (void)run;
- (void)terminate:(id)sender;
@end

@interface NSColor : NSObject
+ (instancetype)clearColor;
+ (instancetype)secondaryLabelColor;
+ (instancetype)systemRedColor;
@end

@interface NSScreen : NSObject
+ (instancetype)mainScreen;
+ (NSArray<NSScreen*>*)screens;
- (NSRect)visibleFrame;
@end

@interface NSEvent : NSObject
+ (NSPoint)mouseLocation;
+ (NSTimeInterval)doubleClickInterval;
- (NSPoint)locationInWindow;
- (NSUInteger)modifierFlags;
- (NSInteger)clickCount;
- (double)timestamp;
- (unsigned short)keyCode;
@end

@interface NSTrackingArea : NSObject
- (instancetype)initWithRect:(NSRect)rect options:(NSUInteger)options owner:(id)owner userInfo:(id)info;
@end

@interface NSView : NSObject
- (instancetype)initWithFrame:(NSRect)frame;
- (void)addSubview:(NSView*)view;
- (void)updateTrackingAreas;
- (void)addTrackingArea:(NSTrackingArea*)area;
- (void)removeTrackingArea:(NSTrackingArea*)area;
- (NSRect)bounds;
- (NSPoint)convertPoint:(NSPoint)point fromView:(NSView*)view;
- (void)setFrame:(NSRect)frame;
- (void)setFrameSize:(NSSize)size;
- (void)setNeedsDisplay:(BOOL)flag;
- (void)setToolTip:(NSString*)tip;
- (void)setAccessibilityLabel:(NSString*)label;
- (void)setAccessibilityHelp:(NSString*)help;
- (void)keyDown:(NSEvent*)event;
@end

@interface NSWindow : NSObject
- (instancetype)initWithContentRect:(NSRect)rect styleMask:(NSUInteger)style
    backing:(NSUInteger)backing defer:(BOOL)defer;
- (void)setOpaque:(BOOL)opaque;
- (void)setBackgroundColor:(NSColor*)color;
- (void)setHasShadow:(BOOL)shadow;
- (void)setLevel:(NSInteger)level;
- (void)setCollectionBehavior:(NSUInteger)behavior;
- (void)setReleasedWhenClosed:(BOOL)released;
- (void)setContentView:(NSView*)view;
- (void)setAcceptsMouseMovedEvents:(BOOL)accepts;
- (void)setTitle:(NSString*)title;
- (BOOL)makeFirstResponder:(NSView*)view;
- (void)makeKeyAndOrderFront:(id)sender;
- (void)orderFront:(id)sender;
- (void)orderFrontRegardless;
- (void)orderOut:(id)sender;
- (BOOL)isVisible;
- (void)center;
- (NSRect)frame;
- (NSPoint)convertPointToScreen:(NSPoint)point;
- (void)setFrame:(NSRect)frame display:(BOOL)flag;
- (void)setFrameOrigin:(NSPoint)point;
@end

@interface NSButton : NSView
+ (instancetype)buttonWithTitle:(NSString*)title target:(id)target action:(SEL)action;
+ (instancetype)checkboxWithTitle:(NSString*)title target:(id)target action:(SEL)action;
- (void)setEnabled:(BOOL)enabled;
- (void)setTitle:(NSString*)title;
- (void)setKeyEquivalent:(NSString*)key;
- (NSInteger)state;
- (void)setState:(NSInteger)state;
@end

@interface NSFont : NSObject
+ (instancetype)boldSystemFontOfSize:(CGFloat)size;
@end

@interface NSText : NSView
- (NSString*)string;
@end

@interface NSTextField : NSView
+ (instancetype)labelWithString:(NSString*)string;
- (NSString*)stringValue;
- (void)setStringValue:(NSString*)string;
- (void)setAlignment:(NSInteger)alignment;
- (void)setFont:(NSFont*)font;
- (void)setTextColor:(NSColor*)color;
- (void)setEditable:(BOOL)editable;
- (void)setTarget:(id)target;
- (void)setAction:(SEL)action;
- (void)setDelegate:(id)delegate;
- (NSText*)currentEditor;
- (BOOL)abortEditing;
- (void)selectText:(id)sender;
@end

@interface NSImage : NSObject
- (instancetype)initWithContentsOfFile:(NSString*)path;
- (void)setCacheMode:(NSInteger)mode;
- (void)setSize:(NSSize)size;
- (void)setTemplate:(BOOL)isTemplate;
- (void)drawInRect:(NSRect)destination fromRect:(NSRect)source operation:(NSUInteger)operation
    fraction:(CGFloat)fraction respectFlipped:(BOOL)flipped hints:(id)hints;
@end

@interface NSImageView : NSView
- (void)setImage:(NSImage*)image;
@end

@interface NSMenuItem : NSObject
+ (instancetype)separatorItem;
- (instancetype)initWithTitle:(NSString*)title action:(SEL)action keyEquivalent:(NSString*)key;
- (void)setTarget:(id)target;
- (void)setTitle:(NSString*)title;
- (void)setState:(NSInteger)state;
@end

@interface NSMenu : NSObject
+ (void)popUpContextMenu:(NSMenu*)menu withEvent:(NSEvent*)event forView:(NSView*)view;
- (instancetype)initWithTitle:(NSString*)title;
- (void)addItem:(NSMenuItem*)item;
- (void)setSubmenu:(NSMenu*)submenu forItem:(NSMenuItem*)item;
@end

@interface NSStatusBarButton : NSObject
- (void)setImage:(NSImage*)image;
- (void)setToolTip:(NSString*)tip;
@end

@interface NSStatusItem : NSObject
- (NSStatusBarButton*)button;
- (void)setMenu:(NSMenu*)menu;
@end

@interface NSStatusBar : NSObject
+ (instancetype)systemStatusBar;
- (NSStatusItem*)statusItemWithLength:(CGFloat)length;
@end

@interface NSAlert : NSObject
- (void)setMessageText:(NSString*)title;
- (void)setInformativeText:(NSString*)detail;
- (NSInteger)runModal;
@end

#endif
