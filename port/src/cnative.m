/* cnative.m - Kid Pix's menus as real macOS menus. Command keys stay with SDL,
 * which sees every key press itself; only mouse choices are reported from here. */
#import <Cocoa/Cocoa.h>
#include "cnative.h"
#include <SDL.h>

static void (*on_pick)(uint32_t), (*on_quit)(void);
void native_handlers(void (*picked)(uint32_t), void (*quit)(void)){ on_pick = picked; on_quit = quit; }

@interface KPMenus : NSObject
- (void)pick:(NSMenuItem *)item;
- (void)quit:(NSMenuItem *)item;
@end
@implementation KPMenus
- (void)pick:(NSMenuItem *)item {
    NSEvent *e = [NSApp currentEvent];
    if(e && e.type == NSEventTypeKeyDown) return;          /* SDL delivers the key */
    if(on_pick) on_pick((uint32_t)item.tag);
}
- (void)quit:(NSMenuItem *)item { (void)item; if(on_quit) on_quit(); }
@end

static KPMenus *target;

static NSString *mac(const char *s){
    NSString *r = [NSString stringWithCString:s encoding:NSMacOSRomanStringEncoding];
    return r ? r : @"?";
}

static NSMenu *build(const NMenu *all, int i){
    const NMenu *m = &all[i];
    NSMenu *menu = [[NSMenu alloc] initWithTitle:mac(m->title)];
    menu.autoenablesItems = NO;
    for(int k = 0; k < m->n; k++){
        const NItem *it = &m->it[k];
        if(it->text[0] == '-'){ [menu addItem:[NSMenuItem separatorItem]]; continue; }
        NSString *key = it->key > 32 && it->key < 127 ? [mac((char[]){ (char)it->key, 0 }) lowercaseString] : @"";
        NSMenuItem *n = [[NSMenuItem alloc] initWithTitle:mac(it->text) action:@selector(pick:) keyEquivalent:key];
        n.target = target;
        n.tag = it->choice;
        n.enabled = m->on && it->on;
        n.state = it->mark ? NSControlStateValueOn : NSControlStateValueOff;
        if(it->sub){ n.action = nil; n.submenu = build(all, it->sub); }
        [menu addItem:n];
    }
    return menu;
}

void native_menu_set(const NMenu *all, int count){
    @autoreleasepool {
        [NSApplication sharedApplication];
        if(!target) target = [KPMenus new];
        NSMenu *bar = [[NSMenu alloc] initWithTitle:@""];

        NSMenu *app = nil;
        for(int i = 0; i < count; i++) if(all[i].apple) app = build(all, i);
        if(!app){ app = [[NSMenu alloc] initWithTitle:@""]; app.autoenablesItems = NO; }
        while(app.numberOfItems && [app itemAtIndex:app.numberOfItems - 1].isSeparatorItem) [app removeItemAtIndex:app.numberOfItems - 1];
        [app addItem:[NSMenuItem separatorItem]];
        [[app addItemWithTitle:@"Hide Kid Pix" action:@selector(hide:) keyEquivalent:@""] setTarget:NSApp];
        [app addItem:[NSMenuItem separatorItem]];
        [[app addItemWithTitle:@"Quit Kid Pix" action:@selector(quit:) keyEquivalent:@""] setTarget:target];
        NSMenuItem *first = [[NSMenuItem alloc] initWithTitle:@"" action:nil keyEquivalent:@""];
        first.submenu = app;
        [bar addItem:first];

        for(int i = 0; i < count; i++){
            if(all[i].apple || all[i].nested) continue;
            NSMenuItem *top = [[NSMenuItem alloc] initWithTitle:mac(all[i].title) action:nil keyEquivalent:@""];
            top.submenu = build(all, i);
            [bar addItem:top];
        }
        NSApp.mainMenu = bar;
    }
}

/* Full screen would hide the menu bar, which the programs need, so the green
 * button only makes the window as large as the screen allows. */
void native_no_fullscreen(void){
    @autoreleasepool {
        for(NSWindow *w in NSApp.windows)
            w.collectionBehavior = (w.collectionBehavior & ~NSWindowCollectionBehaviorFullScreenPrimary)
                                   | NSWindowCollectionBehaviorFullScreenNone;
    }
}

static int asp_w, asp_h, fs_on; static NSRect fs_prev;
static NSWindow *main_win(void){
    NSWindow *m = NSApp.mainWindow; if(m && m.isVisible) return m;
    for(NSWindow *w in NSApp.windows) if(w.isVisible && w.canBecomeMainWindow) return w;
    for(NSWindow *w in NSApp.windows) if(w.isVisible) return w;
    return nil;
}
void native_window_aspect(int w, int h){
    asp_w = w; asp_h = h;
    if(fs_on) return;                                       /* the picture is letterboxed instead */
    @autoreleasepool { for(NSWindow *win in NSApp.windows) if(win.isVisible) win.contentAspectRatio = NSMakeSize(w, h); }
}

/* The outer frame (Cocoa coordinates), or the one to come back to while in full screen. */
int native_window_rect(int *r){
    @autoreleasepool {
        NSWindow *w = main_win(); if(!w) return 0;
        NSRect f = fs_on ? fs_prev : w.frame;
        r[0] = (int)f.origin.x; r[1] = (int)f.origin.y; r[2] = (int)f.size.width; r[3] = (int)f.size.height; return 1;
    }
}
/* Put the window at a remembered frame, kept on a screen that exists now. */
void native_window_place(void *sdl_window, const int *r){
    (void)sdl_window;
    @autoreleasepool {
        NSWindow *w = main_win(); if(!w || fs_on) return;
        NSRect f = NSMakeRect(r[0], r[1], r[2], r[3]), best = NSZeroRect; double area = 0;
        for(NSScreen *s in NSScreen.screens){
            NSRect i = NSIntersectionRect(f, s.visibleFrame), vf = s.visibleFrame;
            if(i.size.width * i.size.height > area){ area = i.size.width * i.size.height; best = vf; }
        }
        if(area < 120 * 60){ NSScreen *m = NSScreen.mainScreen ?: NSScreen.screens.firstObject; if(!m) return; best = m.visibleFrame;
                             f.origin = NSMakePoint(NSMidX(best) - f.size.width / 2, NSMidY(best) - f.size.height / 2); }
        if(f.size.width > best.size.width) f.size.width = best.size.width;
        if(f.size.height > best.size.height) f.size.height = best.size.height;
        if(f.origin.x < best.origin.x) f.origin.x = best.origin.x;
        if(f.origin.y < best.origin.y) f.origin.y = best.origin.y;
        if(NSMaxX(f) > NSMaxX(best)) f.origin.x = NSMaxX(best) - f.size.width;
        if(NSMaxY(f) > NSMaxY(best)) f.origin.y = NSMaxY(best) - f.size.height;
        [w setFrame:f display:YES];
    }
}

/* Full screen the Mac way hides the menu bar, which the programs need. Instead: a borderless window over
 * everything below the menu bar, with the Dock tucked away. */
int native_fullscreen_get(void){ return fs_on; }
void native_fullscreen_set(void *sdl_window, int on){
    @autoreleasepool {
        NSWindow *w = main_win(); if(!w || (on ? 1 : 0) == fs_on) return;
        if(on){
            fs_prev = w.frame;
            NSScreen *s = w.screen ?: NSScreen.mainScreen; NSRect f = s.frame, vf = s.visibleFrame;
            NSRect target = NSMakeRect(f.origin.x, f.origin.y, f.size.width, NSMaxY(vf) - f.origin.y);   /* below the menu bar, over the Dock's place */
            fs_on = 1;
            w.contentResizeIncrements = NSMakeSize(1, 1);                                              /* drop the fixed shape */
            if(sdl_window) SDL_SetWindowBordered((SDL_Window *)sdl_window, SDL_FALSE);
            NSApp.presentationOptions = NSApplicationPresentationAutoHideDock;
            [w setFrame:target display:YES];
        } else {
            fs_on = 0;
            NSApp.presentationOptions = NSApplicationPresentationDefault;
            if(sdl_window) SDL_SetWindowBordered((SDL_Window *)sdl_window, SDL_TRUE);
            [w setFrame:fs_prev display:YES];
            if(asp_w) w.contentAspectRatio = NSMakeSize(asp_w, asp_h);
        }
    }
}
void native_window_ready(void *sdl_window){ (void)sdl_window; native_no_fullscreen(); }
int native_print_has_sizes(void){ return 1; }

static void dump(NSMenu *m, int depth){
    for(NSMenuItem *it in m.itemArray){
        if(it.isSeparatorItem) continue;
        fprintf(stderr, "[menu] %*s%s%s%s%s%s\n", depth * 2, "", it.title.UTF8String, it.enabled ? "" : " (off)",
                it.state == NSControlStateValueOn ? " (checked)" : "", it.keyEquivalent.length ? " cmd-" : "", it.keyEquivalent.UTF8String);
        if(it.submenu) dump(it.submenu, depth + 1);
    }
}
void native_menu_dump(void){ @autoreleasepool { dump(NSApp.mainMenu, 0); } }

int native_menu_perform(const char *menu, const char *item){
    @autoreleasepool {
        int i = 0;
        for(NSMenuItem *top in NSApp.mainMenu.itemArray){
            BOOL isApp = i++ == 0;
            if(!(isApp ? !strcmp(menu, "app") : [top.title isEqualToString:@(menu)])) continue;
            NSMenu *m = top.submenu;
            for(NSString *part in [@(item) componentsSeparatedByString:@">"]){
                NSMenuItem *found = nil;
                for(NSMenuItem *it in m.itemArray) if([it.title hasPrefix:part]){ found = it; break; }
                if(!found || !found.enabled) return 0;
                if(found.submenu){ m = found.submenu; continue; }
                [m performActionForItemAtIndex:[m indexOfItem:found]];
                return 1;
            }
        }
        return 0;
    }
}

/* ---- confirm box and file panels ---- */
int native_dialogs_on(const char *testvar){
    const char *v = getenv("SDL_VIDEODRIVER");
    return !(v && !strcmp(v, "dummy")) || getenv(testvar) != NULL;
}
void native_utf8(const char *s, char *out, int max){
    @autoreleasepool { snprintf(out, max, "%s", mac(s).UTF8String); }
}
void native_macroman(const char *s, char *out, int max){
    @autoreleasepool {
        NSData *d = [[@(s) precomposedStringWithCanonicalMapping] dataUsingEncoding:NSMacOSRomanStringEncoding allowLossyConversion:YES];
        int n = (int)d.length < max - 1 ? (int)d.length : max - 1;
        memcpy(out, d.bytes, n); out[n] = 0;
    }
}
static void give_back(NSWindow *w){ [w makeKeyAndOrderFront:nil]; }

int native_alert(const char *text, const char **buttons, int n, int def, int cancel){
    const char *answer = getenv("KPALERT");
    fprintf(stderr, "[alert] %s |", text);
    for(int i = 0; i < n; i++) fprintf(stderr, " %s%s", buttons[i], i == def ? "*" : "");
    fprintf(stderr, "\n");
    if(answer){
        for(int i = 0; i < n; i++) if(!strcmp(buttons[i], answer)) return i;
        return def;
    }
    @autoreleasepool {
        NSWindow *front = NSApp.keyWindow;
        NSAlert *a = [NSAlert new];
        a.messageText = @(text);
        int order[8], k = 0;                       /* macOS puts the first button on the right */
        order[k++] = def;
        if(cancel >= 0 && cancel != def) order[k++] = cancel;
        for(int i = 0; i < n && k < 8; i++) if(i != def && i != cancel) order[k++] = i;
        for(int i = 0; i < k; i++){
            NSButton *b = [a addButtonWithTitle:@(buttons[order[i]])];
            if(order[i] == cancel && order[i] != def) b.keyEquivalent = @"\033";
        }
        [NSApp activateIgnoringOtherApps:YES];
        NSInteger r = [a runModal] - NSAlertFirstButtonReturn;
        give_back(front);
        return r >= 0 && r < k ? order[r] : (cancel >= 0 ? cancel : def);
    }
}

static int test_panel(char *out, int max){
    snprintf(out, max, "%s", getenv("KPPANEL"));
    return out[0] != 0;
}

int native_save_panel(const char *title, const char *name, const char *dir, char *out, int max){
    fprintf(stderr, "[panel] save \"%s\" in %s\n", name, dir);
    if(getenv("KPPANEL")) return test_panel(out, max);
    @autoreleasepool {
        NSWindow *front = NSApp.keyWindow;
        NSSavePanel *p = [NSSavePanel savePanel];
        p.message = @(title);
        p.directoryURL = [NSURL fileURLWithPath:@(dir) isDirectory:YES];
        p.nameFieldStringValue = @(name);
        [NSApp activateIgnoringOtherApps:YES];
        BOOL ok = [p runModal] == NSModalResponseOK;
        if(ok) snprintf(out, max, "%s", p.URL.path.UTF8String);
        give_back(front);
        return ok;
    }
}

@interface KPPlaces : NSObject
@property(strong) NSOpenPanel *panel;
@property(strong) NSArray<NSString *> *paths;
- (void)go:(NSButton *)b;
@end
@implementation KPPlaces
- (void)go:(NSButton *)b { self.panel.directoryURL = [NSURL fileURLWithPath:self.paths[b.tag] isDirectory:YES]; }
@end

int native_open_panel(const char *dir, const char **names, const char **places, int n, char *out, int max){
    fprintf(stderr, "[panel] open in %s (%d places)\n", dir, n);
    if(getenv("KPPANEL")) return test_panel(out, max);
    @autoreleasepool {
        NSWindow *front = NSApp.keyWindow;
        NSOpenPanel *p = [NSOpenPanel openPanel];
        p.canChooseDirectories = NO;
        p.directoryURL = [NSURL fileURLWithPath:@(dir) isDirectory:YES];
        KPPlaces *go = [KPPlaces new];
        NSMutableArray *paths = [NSMutableArray array], *buttons = [NSMutableArray array];
        for(int i = 0; i < n; i++){
            [paths addObject:@(places[i])];
            NSButton *b = [NSButton buttonWithTitle:@(names[i]) target:go action:@selector(go:)];
            b.tag = i;
            [buttons addObject:b];
        }
        go.panel = p; go.paths = paths;
        NSStackView *row = [NSStackView stackViewWithViews:buttons];
        row.edgeInsets = NSEdgeInsetsMake(8, 8, 8, 8);
        row.frame = NSMakeRect(0, 0, row.fittingSize.width, row.fittingSize.height);
        p.accessoryView = row;
        p.accessoryViewDisclosed = YES;
        [NSApp activateIgnoringOtherApps:YES];
        BOOL ok = [p runModal] == NSModalResponseOK;
        if(ok) snprintf(out, max, "%s", p.URL.path.UTF8String);
        give_back(front);
        return ok;
    }
}

/* ---- the print window, with Kid Pix's four sizes ----
 * For tests, KPPRINTPANEL=<size 0-3>:<out.pdf> renders the page there instead. */
static const CGFloat kScale[4] = { 1.0, 0.75, 0.5, 0.25 };
static NSString *const kSizes[4] = { @"Full Size", @"Medium", @"Teensy", @"Itsy Bitsy" };

@interface KPPage : NSView
@property(strong) NSImage *image;
@property NSInteger size;
@end
@implementation KPPage
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    NSRect all = self.bounds;
    CGFloat k = kScale[self.size], w = all.size.width * k, h = all.size.height * k;
    [NSGraphicsContext currentContext].imageInterpolation = NSImageInterpolationNone;
    [self.image drawInRect:NSMakeRect((all.size.width - w) / 2, (all.size.height - h) / 2, w, h)];
}
@end

@interface KPSizes : NSViewController <NSPrintPanelAccessorizing>
@property(strong) KPPage *page;
@property(nonatomic) NSInteger size;
@end
@implementation KPSizes
- (void)loadView {
    NSPopUpButton *pop = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    for(int i = 0; i < 4; i++) [pop addItemWithTitle:kSizes[i]];
    pop.target = self; pop.action = @selector(chosen:);
    NSStackView *row = [NSStackView stackViewWithViews:@[ [NSTextField labelWithString:@"Picture size:"], pop ]];
    row.edgeInsets = NSEdgeInsetsMake(8, 8, 8, 8);
    row.frame = NSMakeRect(0, 0, 280, 44);
    self.view = row;
    self.title = @"Kid Pix";
}
- (void)chosen:(NSPopUpButton *)b { self.size = b.indexOfSelectedItem; }
- (void)setSize:(NSInteger)s { _size = s; self.page.size = s; }
- (NSArray *)localizedSummaryItems {
    return @[ @{ NSPrintPanelAccessorySummaryItemNameKey : @"Picture size", NSPrintPanelAccessorySummaryItemDescriptionKey : kSizes[self.size] } ];
}
- (NSSet<NSString *> *)keyPathsForValuesAffectingPreview { return [NSSet setWithObject:@"size"]; }
@end

int native_print_on(void){
    if(getenv("KPPRINTPANEL")) return 1;
    return !getenv("KPPRINT") && native_dialogs_on("KPPRINTPANEL");
}

void native_print(const char *png){
    @autoreleasepool {
        NSImage *img = [[NSImage alloc] initWithContentsOfFile:@(png)];
        if(!img){ fprintf(stderr, "[print] could not read the page\n"); return; }
        KPPage *page = [[KPPage alloc] initWithFrame:NSMakeRect(0, 0, 576, 734)];
        page.image = img;
        const char *test = getenv("KPPRINTPANEL");
        if(test){
            page.size = atoi(test) & 3;
            const char *to = strchr(test, ':');
            if(to) [[page dataWithPDFInsideRect:page.bounds] writeToFile:@(to + 1) atomically:YES];
            fprintf(stderr, "[print] window with %s\n", kSizes[page.size].UTF8String);
            return;
        }
        NSWindow *front = NSApp.keyWindow;
        NSPrintInfo *info = [[NSPrintInfo sharedPrintInfo] copy];
        info.horizontalPagination = info.verticalPagination = NSPrintingPaginationModeFit;
        info.horizontallyCentered = info.verticallyCentered = YES;
        NSPrintOperation *op = [NSPrintOperation printOperationWithView:page printInfo:info];
        op.jobTitle = @"Kid Pix picture";
        op.printPanel.options |= NSPrintPanelShowsPaperSize | NSPrintPanelShowsOrientation | NSPrintPanelShowsScaling | NSPrintPanelShowsPreview;
        KPSizes *sizes = [[KPSizes alloc] initWithNibName:nil bundle:nil];
        sizes.page = page;
        [op.printPanel addAccessoryController:sizes];
        [NSApp activateIgnoringOtherApps:YES];
        [op runOperation];
        give_back(front);
    }
}
