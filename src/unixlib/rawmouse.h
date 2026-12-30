// Included by relmouse.m. Keep all state and Wine calls on the Cocoa main run loop.
// IOHID gives one callback per axis. Combine pending axes before entering Wine.
#import <IOKit/hid/IOHIDManager.h>
#import <mach/mach_time.h>

static IOHIDManagerRef raw_manager;
static BOOL raw_tried, raw_pending, raw_selected;
static double raw_start, raw_last;
static int64_t raw_dx, raw_dy;
static unsigned long long raw_batches;

static void raw_reset(double now)
{
    raw_start = now;
    raw_dx = raw_dy = 0;
}

static BOOL raw_suppress(void)
{
    // Selection lasts for this process, even while the receiver is silent. It is dropped only when raw_open cannot
    // read any USB mouse: aim then stays on Standard, because without either source the camera would not move at all.
    return g_rel && raw_selected;
}

static NSEvent *raw_event(CGPoint point, double stamp, int64_t dx, int64_t dy)
{
    // Local event only. Never post to the system or move the pointer.
    CGEventRef e = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved, point, kCGMouseButtonLeft);
    if (!e) return nil;
    CGEventSetTimestamp(e, (uint64_t)(stamp * 1e9));
    CGEventSetIntegerValueField(e, kCGMouseEventDeltaX, dx);
    CGEventSetIntegerValueField(e, kCGMouseEventDeltaY, dy);
    NSEvent *event = [NSEvent eventWithCGEvent:e];
    CFRelease(e);
    return event;
}

static void raw_flush(void)
{
    raw_pending = NO;
    int64_t x = raw_dx, y = raw_dy;
    raw_dx = raw_dy = 0;
    if (!g_rel || (!x && !y)) return;
    id ctl = ((id (*)(id, SEL))objc_msgSend)((id)g_ctl_class, @selector(sharedController));
    if (!ctl || !hidden_and_active(ctl)) return;
    NSEvent *event = raw_event(g_park, raw_last, x, y);
    if (!event) return;
    deliver_move(ctl, @selector(handleMouseMove:), event);
    if (++raw_batches == 1) tf2mt_log("rawmouse: USB HID motion active\n");
}

static void raw_motion(double stamp, int64_t x, int64_t y)
{
    if (!g_rel || stamp <= raw_start || (!x && !y)) return;
    raw_last = stamp;
    raw_dx += x;
    raw_dy += y;
    if (!raw_pending) {
        raw_pending = YES;
        dispatch_async(dispatch_get_main_queue(), ^{ @autoreleasepool { raw_flush(); } });
    }
}

static void raw_input(void *ctx, IOReturn result, void *sender, IOHIDValueRef value)
{
    if (!g_rel || result != kIOReturnSuccess || !value) return;
    IOHIDElementRef el = IOHIDValueGetElement(value);
    if (!IOHIDElementIsRelative(el) || IOHIDElementGetUsagePage(el) != kHIDPage_GenericDesktop) return;
    uint32_t axis = IOHIDElementGetUsage(el);
    if (axis != kHIDUsage_GD_X && axis != kHIDUsage_GD_Y) return;
    int64_t delta = IOHIDValueGetIntegerValue(value);
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    double stamp = (double)IOHIDValueGetTimeStamp(value) * tb.numer / tb.denom * 1e-9;
    raw_motion(stamp, axis == kHIDUsage_GD_X ? delta : 0, axis == kHIDUsage_GD_Y ? delta : 0);
}

static void raw_open(void)
{
    if (raw_tried) return;
    raw_tried = YES;
    const char *v = getenv("TF2MT_RAWMOUSE");
    if (!v || strcmp(v, "1")) return;
    raw_selected = YES;
    // Permission belongs to the responsible app (tf2mt Session). Never prompt
    // during gameplay, even if access was revoked after launch.
    if (!CGPreflightListenEventAccess()) {
        raw_selected = NO;
        tf2mt_log("rawmouse: Input Monitoring unavailable (launcher: Setup, Request access), Standard aim is used\n");
        return;
    }
    raw_manager = IOHIDManagerCreate(NULL, kIOHIDOptionsTypeNone);
    if (!raw_manager) { raw_selected = NO; tf2mt_log("rawmouse: manager unavailable, Standard aim is used\n"); return; }
    NSDictionary *match = @{@kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop),
                            @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_Mouse),
                            @kIOHIDTransportKey: @"USB"};
    IOHIDManagerSetDeviceMatching(raw_manager, (__bridge CFDictionaryRef)match);
    IOHIDManagerRegisterInputValueCallback(raw_manager, raw_input, NULL);
    IOHIDManagerScheduleWithRunLoop(raw_manager, CFRunLoopGetMain(), kCFRunLoopCommonModes);
    IOReturn status = IOHIDManagerOpen(raw_manager, kIOHIDOptionsTypeNone);
    NSSet *mice = CFBridgingRelease(IOHIDManagerCopyDevices(raw_manager));
    if (status != kIOReturnSuccess || !mice.count) {
        raw_selected = NO;
        IOHIDManagerUnscheduleFromRunLoop(raw_manager, CFRunLoopGetMain(), kCFRunLoopCommonModes);
        IOHIDManagerClose(raw_manager, kIOHIDOptionsTypeNone);
        CFRelease(raw_manager);
        raw_manager = NULL;
        tf2mt_log("rawmouse: open 0x%x, USB mice %lu, Standard aim is used\n", status, (unsigned long)mice.count);
    } else tf2mt_log("rawmouse: %lu USB mouse device(s), waiting for motion\n", (unsigned long)mice.count);
}
