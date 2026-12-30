// "Keep the game below the notch" (issue #5). Included by relmouse.m in the relmouse.dylib build only (both renderers).
//
// scripts/tf2.sh starts TF2 as a borderless window that begins under the camera housing (-x 0 -y <inset>, height =
// screen height - inset), so the game renders 1:1 and menu clicks need no translation. Two things are left for Cocoa:
//  * Wine raises a window above the menu bar and the Dock only when it covers a whole screen. The game window that fills
//    the screen below the notch gets the same level (-[WineWindow minimumLevelForActive:]).
//  * A black window fills the strip beside the camera while the game is in front. It takes the clicks there, which would
//    otherwise reach the hidden menu bar.
// Any other window size (another resolution chosen in TF2's options) keeps Wine's normal behaviour.
// On with TF2MT_NOTCH_INSET=<points>, set by tf2.sh from TF2_BELOW_NOTCH. All of it runs on Wine's Cocoa main thread.
static CGFloat g_notch_inset;
static NSWindow *g_notch_bar;
static NSInteger (*orig_min_level)(id, SEL, BOOL);
static void (*orig_adjust_levels)(id, SEL, BOOL);
static void (*orig_update_fullscreen)(id, SEL);
static __unsafe_unretained id g_notch_game;   // the window the bar belongs to (compared only, never used)

// the screen this window fills except for the strip at the top, or nil
static NSScreen *notch_screen_of(NSWindow *w)
{
    NSRect c = [w contentRectForFrameRect:w.frame];
    for (NSScreen *s in NSScreen.screens) {
        NSRect f = s.frame;
        if (fabs(NSMinX(c) - NSMinX(f)) < 1 && fabs(NSWidth(c) - NSWidth(f)) < 1 && fabs(NSMinY(c) - NSMinY(f)) < 1 &&
            fabs(NSMaxY(f) - NSMaxY(c) - g_notch_inset) < 1) return s;
    }
    return nil;
}

static NSInteger hook_min_level(id self, SEL cmd, BOOL active)
{
    NSInteger level = orig_min_level(self, cmd, active);
    return active && level <= NSStatusWindowLevel && notch_screen_of(self) ? NSStatusWindowLevel + 1 : level;   // as Wine's fullscreen
}

static void notch_sync(BOOL active)
{
    NSWindow *game = nil; NSScreen *screen = nil;
    Class wine = objc_getClass("WineWindow");
    if (active && ![NSApp isHidden])
        for (NSWindow *w in NSApp.windows)
            if ([w isKindOfClass:wine] && w.isVisible && !w.isMiniaturized && (screen = notch_screen_of(w))) { game = w; break; }
    g_notch_game = game;
    if (!game) {
        if (g_notch_bar.isVisible) { [g_notch_bar orderOut:nil]; tf2mt_log("notch: bar hidden\n"); }
        return;
    }
    NSRect f = screen.frame, bar = NSMakeRect(NSMinX(f), NSMaxY(f) - g_notch_inset, NSWidth(f), g_notch_inset);
    if (!g_notch_bar) {
        g_notch_bar = [[NSWindow alloc] initWithContentRect:bar styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        g_notch_bar.releasedWhenClosed = NO;
        g_notch_bar.backgroundColor = NSColor.blackColor;
        g_notch_bar.hasShadow = NO;
        g_notch_bar.animationBehavior = NSWindowAnimationBehaviorNone;
        g_notch_bar.collectionBehavior = NSWindowCollectionBehaviorIgnoresCycle;
        g_notch_bar.excludedFromWindowsMenu = YES;
    }
    if (!NSEqualRects(g_notch_bar.frame, bar)) [g_notch_bar setFrame:bar display:YES];
    if (g_notch_bar.level != game.level) g_notch_bar.level = game.level;
    if (!g_notch_bar.isVisible) {
        [g_notch_bar orderFrontRegardless];
        tf2mt_log("notch: game %.0fx%.0f below a %.0f pt bar, level %ld\n", NSWidth(game.frame), NSHeight(game.frame), g_notch_inset, (long)game.level);
    }
}

// Wine calls this whenever a window is shown, hidden, minimised or resized, and when the app gains or loses focus
static void hook_adjust_levels(id self, SEL cmd, BOOL active)
{
    orig_adjust_levels(self, cmd, active);
    notch_sync(active);
}

// Wine calls this after every move or resize, but adjusts the levels only when its own fullscreen state changes
static void hook_update_fullscreen(id self, SEL cmd)
{
    orig_update_fullscreen(self, cmd);
    if ((notch_screen_of(self) != nil) != (self == g_notch_game))
        ((void (*)(id, SEL))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(objc_getClass("WineApplicationController"), @selector(sharedController)),
                                          @selector(adjustWindowLevels));
}

static void notch_install(void)
{
    const char *v = getenv("TF2MT_NOTCH_INSET");
    g_notch_inset = v ? atof(v) : 0;
    if (g_notch_inset <= 0) return;
    Class win = objc_getClass("WineWindow"), ctl = objc_getClass("WineApplicationController");
    if (!win || !ctl || !class_getInstanceMethod(win, @selector(minimumLevelForActive:)) || !class_getInstanceMethod(win, @selector(updateFullscreen)) ||
        !class_getInstanceMethod(ctl, @selector(adjustWindowLevels:)) || !class_getInstanceMethod(ctl, @selector(adjustWindowLevels)) ||
        !class_getClassMethod(ctl, @selector(sharedController))) {
        tf2mt_log("notch: Wine build lacks the window level methods, not installed\n"); return;
    }
    orig_min_level = (NSInteger (*)(id, SEL, BOOL))swap(win, @selector(minimumLevelForActive:), (IMP)hook_min_level);
    orig_adjust_levels = (void (*)(id, SEL, BOOL))swap(ctl, @selector(adjustWindowLevels:), (IMP)hook_adjust_levels);
    orig_update_fullscreen = (void (*)(id, SEL))swap(win, @selector(updateFullscreen), (IMP)hook_update_fullscreen);
    tf2mt_log("notch: installed, inset %.0f pt\n", g_notch_inset);
}
