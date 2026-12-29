// Test local event conversion and mode selection without opening a device or posting input.
#import <assert.h>
#include "../../src/unixlib/relmouse.m"
void tf2mt_log(const char *fmt, ...) {}
int main(void)
{
    @autoreleasepool {
        NSEvent *e = raw_event(CGPointMake(1280,720), 123.456789, -13, 23);
        assert(e && e.type == NSEventTypeMouseMoved);
        assert(e.deltaX == -13 && e.deltaY == 23);
        assert(fabs(e.timestamp - 123.456789) < 0.000001);
        assert(CGPointEqualToPoint(CGEventGetLocation(e.CGEvent), CGPointMake(1280,720)));
        raw_reset(10);
        raw_motion(10.001, 1, 1);
        assert(!raw_pending);
        g_rel = YES;
        assert(!raw_suppress()); // standard
        raw_selected = YES;
        assert(raw_suppress()); // direct, before first report
        raw_motion(9, 4, 4);
        assert(!raw_pending);
        raw_motion(10.002, -10, 0);
        raw_motion(10.002, 0, 20);
        assert(raw_pending && raw_dx == -10 && raw_dy == 20);
        assert(raw_suppress());
        g_rel = NO;
        raw_reset(0);
        raw_flush();
        assert(!raw_pending && !raw_dx && !raw_dy && !raw_suppress());
        puts("rawmouse mode selection and event conversion passed");
    }
}
