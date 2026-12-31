#include "viewer.hpp"
#include <cstring>

@interface ARApplication : NSObject <NSApplicationDelegate,NSWindowDelegate>
@property(strong) NSWindow* window;
@property(strong) ARViewer* viewer;
@property(strong) NSURL* initialURL;
- (void)createWindow;
@end

@implementation ARApplication
- (void)createWindow {
    auto style=NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable|NSWindowStyleMaskMiniaturizable;
    auto screen=NSScreen.mainScreen.visibleFrame;
    NSRect r=NSMakeRect(0,0,MIN(1400,screen.size.width*.93),MIN(900,screen.size.height*.89));
    _window=[[NSWindow alloc] initWithContentRect:r styleMask:style backing:NSBackingStoreBuffered defer:NO];
    _window.releasedWhenClosed=NO;
    _window.title=@"Alpha RAW Viewer";
    _window.contentMinSize=NSMakeSize(720,470);
    _window.delegate=self;
    _viewer=[[ARViewer alloc] initWithFrame:r];
    _window.contentView=_viewer;
    [_window center];
    [_window makeFirstResponder:_viewer];
    [_window makeKeyAndOrderFront:nil];
}
- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    [self createWindow];
    auto menu=[NSMenu new];
    NSApp.mainMenu=menu;
    auto submenu=^(NSString* title){
        auto entry=[menu addItemWithTitle:title action:NULL keyEquivalent:@""];
        entry.submenu=[[NSMenu alloc] initWithTitle:title];
        return entry.submenu;
    };
    auto app=submenu(@"Alpha RAW Viewer");
    [app addItemWithTitle:@"关于 Alpha RAW Viewer" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:@"隐藏 Alpha RAW Viewer" action:@selector(hide:) keyEquivalent:@"h"];
    [app addItemWithTitle:@"退出 Alpha RAW Viewer" action:@selector(terminate:) keyEquivalent:@"q"];
    auto fileMenu=submenu(@"文件");
    for(int i=0;i<2;++i){
        auto entry=[fileMenu addItemWithTitle:i?@"打开照片…":@"打开文件夹…" action:@selector(choose:) keyEquivalent:i?@"O":@"o"];
        entry.tag=i;entry.target=_viewer;
    }
    [fileMenu addItemWithTitle:@"关闭窗口" action:@selector(performClose:) keyEquivalent:@"w"];
    auto windowMenu=submenu(@"窗口");
    [windowMenu addItemWithTitle:@"最小化" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [windowMenu addItemWithTitle:@"缩放窗口" action:@selector(performZoom:) keyEquivalent:@""];
    [windowMenu addItemWithTitle:@"切换全屏" action:@selector(toggleFullScreen:) keyEquivalent:@"f"].keyEquivalentModifierMask=
        NSEventModifierFlagCommand|NSEventModifierFlagControl;
    NSApp.windowsMenu=windowMenu;
    if(_initialURL)[_viewer openURL:_initialURL];
    [NSApp activate];
}
- (void)application:(NSApplication*)sender openURLs:(NSArray<NSURL*>*)urls {
    _initialURL=urls.firstObject;
    if(_viewer && _initialURL)[_viewer openURL:_initialURL];
}
- (void)windowDidEnterFullScreen:(NSNotification*)notification {[_viewer setNeedsDisplay:YES];}
- (void)windowWillClose:(NSNotification*)notification {[_viewer shutdown];}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {return YES;}
- (void)applicationWillTerminate:(NSNotification*)notification {[_viewer shutdown];}
@end

int main(int argc,const char* argv[]){
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSApp.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        ARApplication* app=[ARApplication new];
        if(argc==4 && !strcmp(argv[1],"--check-ui")){
            NSApp.delegate=app;
            [NSApp finishLaunching];
            if(!app.viewer || !NSApp.mainMenu)return 1;
            BOOL ok=[app.viewer performCheck:[NSURL fileURLWithPath:@(argv[2]) isDirectory:YES]
                                     output:[NSURL fileURLWithPath:@(argv[3]) isDirectory:YES]];
            [app.viewer shutdown];
            [app.window orderOut:nil];
            return ok?0:1;
        }
        if(argc==2 && argv[1][0]!='-')app.initialURL=[NSURL fileURLWithPath:@(argv[1])];
        NSApp.delegate=app;
        [NSApp run];
        [app.viewer shutdown];
    }
    return 0;
}
