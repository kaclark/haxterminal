#include "app.h"
#import <gdk/quartz/gdkquartz-cocoa-access.h>

static NSString *module_path(void) {
    if (!macos_bundle()) {
        // The development CLI sits next to the build directory.
        NSString *dir = NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent;
        return [dir stringByAppendingPathComponent:@"build/Haxterminal.app/Contents/Frameworks/Haxbrowser.dylib"];
    }
    return [NSBundle.mainBundle.privateFrameworksPath stringByAppendingPathComponent:@"Haxbrowser.dylib"];
}

char *browser_module_path(void) {
    @autoreleasepool {
        return g_strdup(module_path().fileSystemRepresentation);
    }
}

bool macos_bundle(void) {
    @autoreleasepool {
        return [NSBundle.mainBundle.bundlePath.pathExtension isEqualToString:@"app"];
    }
}

@interface HaxMenu : NSObject
@end

@implementation HaxMenu
+ (void)toggleMetal:(NSMenuItem *)item {
    if (app.closing) return;
    app.metal = !app.metal;
    item.state = app.metal ? NSControlStateValueOn : NSControlStateValueOff;
    for (GList *it = app.panes; it; it = it->next) {
        Pane *p = it->data;
        if (!app.metal) metal_hide(p);
        pane_redraw(p);
    }
}

+ (void)performAction:(NSMenuItem *)item {
    if (app.closing) return;
    if (item.tag == GDK_KEY_q) gtk_widget_destroy(app.window);
    else pane_action(app.active, (guint)item.tag);
}
@end

static NSMenu *submenu(NSMenu *bar, NSString *title) {
    NSMenuItem *item = [bar addItemWithTitle:title action:nil keyEquivalent:@""];
    item.submenu = [[NSMenu alloc] initWithTitle:title];
    return item.submenu;
}

static void action(NSMenu *menu, NSString *title, NSString *key, guint tag) {
    NSMenuItem *item = [menu addItemWithTitle:title action:@selector(performAction:) keyEquivalent:key];
    item.target = HaxMenu.class;
    item.tag = tag;
}

void macos_add_tools(void) {
    @autoreleasepool {
        if (!macos_bundle()) return;
        NSString *dir = NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent;
        if (![NSFileManager.defaultManager isExecutableFileAtPath:[dir stringByAppendingPathComponent:@"haxchafa"]])
            return;
        const char *path = g_getenv("PATH");
        g_autofree char *full = g_strconcat(dir.fileSystemRepresentation, ":", path ? path : "/usr/bin:/bin", NULL);
        g_setenv("PATH", full, TRUE);
    }
}

void macos_setup(void) {
    @autoreleasepool {
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSMenu *bar = [NSMenu new];
        NSMenu *main = submenu(bar, @"Haxterminal");
        [main addItemWithTitle:@"Hide Haxterminal" action:@selector(hide:) keyEquivalent:@"h"];
        [main addItem:NSMenuItem.separatorItem];
        action(main, @"Quit Haxterminal", @"q", GDK_KEY_q);

        NSMenu *shell = submenu(bar, @"Shell");
        action(shell, @"New Tab", @"t", GDK_KEY_t);
        if ([NSFileManager.defaultManager fileExistsAtPath:module_path()])
            action(shell, @"Open Haxbrowser", @"b", GDK_KEY_b);
        action(shell, @"Split Right", @"d", GDK_KEY_Return);
        action(shell, @"Split Down", @"D", GDK_KEY_s);
        [shell addItem:NSMenuItem.separatorItem];
        action(shell, @"Close Pane", @"w", GDK_KEY_w);

        NSMenu *edit = submenu(bar, @"Edit");
        action(edit, @"Copy", @"c", GDK_KEY_c);
        action(edit, @"Paste", @"v", GDK_KEY_v);

        NSMenu *view = submenu(bar, @"View");
        action(view, @"Zoom In", @"+", GDK_KEY_plus);
        action(view, @"Zoom Out", @"-", GDK_KEY_minus);
        action(view, @"Actual Size", @"0", GDK_KEY_0);

        [view addItem:NSMenuItem.separatorItem];
        NSMenuItem *metal = [view addItemWithTitle:@"Use Metal for Inline Images and Video"
                                            action:@selector(toggleMetal:) keyEquivalent:@""];
        metal.target = HaxMenu.class;
        metal.state = app.metal ? NSControlStateValueOn : NSControlStateValueOff;

        NSMenu *window = submenu(bar, @"Window");
        [window addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
        [window addItem:NSMenuItem.separatorItem];
        action(window, @"Previous Pane", @"[", GDK_KEY_bracketleft);
        action(window, @"Next Pane", @"]", GDK_KEY_bracketright);
        action(window, @"Previous Tab", @"{", GDK_KEY_Left);
        action(window, @"Next Tab", @"}", GDK_KEY_Right);
        NSApp.mainMenu = bar;
        if (@available(macOS 14, *)) [NSApp activate];
        else [NSApp activateIgnoringOtherApps:YES];
    }
}

bool macos_key(GdkEventKey *event) {
    NSEvent *key = gdk_quartz_event_get_nsevent((GdkEvent *)event);
    if (!key) return false;
    if (app.browser_page && !app.active && !(event->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SHIFT_MASK))) {
        guint k = gdk_keyval_to_lower(event->keyval);
        if (k == GDK_KEY_l || k == GDK_KEY_r || k == GDK_KEY_f) return browser_api->action(k);
    }
    if ([NSApp.mainMenu performKeyEquivalent:key]) return true;
    // Also support zooming without holding Shift on US keyboards.
    return event->keyval == GDK_KEY_equal && !(event->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK))
        && pane_action(app.active, GDK_KEY_plus);
}
