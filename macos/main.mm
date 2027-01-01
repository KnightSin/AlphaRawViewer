#include "viewer.hpp"
#include "renderer.hpp"
#include "chrome.hpp"
#include <cstring>

// Only --check-ui may extend beyond the runner's virtual screen. AppKit
// otherwise truncates 768/1080-point captures to the visible desktop height.
@interface ARCaptureWindow : NSWindow
@end
@implementation ARCaptureWindow
- (NSRect)constrainFrameRect:(NSRect)rect toScreen:(NSScreen*)screen {return rect;}
@end

@interface ARApplication : NSObject <NSApplicationDelegate,NSWindowDelegate>
@property(strong) NSWindow* window;
@property(strong) ARViewer* viewer;
@property(strong) NSURL* initialURL;
@property(strong) NSURL* checkSamples;
@property(strong) NSURL* checkOutput;
@property BOOL checkPassed;
- (void)createWindow;
@end

@implementation ARApplication
- (void)createWindow {
    auto style=NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable|NSWindowStyleMaskMiniaturizable;
    auto screen=NSScreen.mainScreen.visibleFrame;
    // Allow the standard strip to fit on small desktops when the screen
    // has enough usable space. Leave smaller windows freely resizable.
    auto room=[NSWindow contentRectForFrameRect:screen styleMask:style];
    auto height=MIN(NSHeight(room),std::clamp(NSHeight(screen)*.89,610.,900.));
    NSRect r=NSMakeRect(0,0,MIN(1400,screen.size.width*.93),height);
    Class windowType=_checkSamples?ARCaptureWindow.class:NSWindow.class;
    _window=[[windowType alloc] initWithContentRect:r styleMask:style backing:NSBackingStoreBuffered defer:NO];
    _window.releasedWhenClosed=NO;
    _window.title=@"Alpha RAW Viewer";
    _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    _window.titlebarAppearsTransparent=YES;
    _window.backgroundColor=ui::color(desktop::theme::top);
    _window.contentMinSize=NSMakeSize(720,470);
    _window.delegate=self;
    _viewer=[[ARViewer alloc] initWithFrame:r openingURL:_initialURL];
    _window.contentView=_viewer;
    [_window center];
    [_window makeFirstResponder:_viewer];
    [_window makeKeyAndOrderFront:nil];
}
- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    [self createWindow];
    auto menu=[NSMenu new];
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
    auto edit=submenu(@"编辑");
    [edit addItemWithTitle:@"后退" action:@selector(undoMark:) keyEquivalent:@""].target=_viewer;
    [edit addItemWithTitle:@"前进" action:@selector(redoMark:) keyEquivalent:@""].target=_viewer;
    [edit addItem:NSMenuItem.separatorItem];
    [edit addItemWithTitle:@"剪切" action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:@"拷贝" action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@"粘贴" action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@"全选" action:@selector(selectAll:) keyEquivalent:@"a"];
    [edit addItem:NSMenuItem.separatorItem];
    [edit addItemWithTitle:@"搜索照片…" action:@selector(findPhotos:) keyEquivalent:@"f"].target=_viewer;
    auto windowMenu=submenu(@"窗口");
    [windowMenu addItemWithTitle:@"最小化" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [windowMenu addItemWithTitle:@"缩放窗口" action:@selector(performZoom:) keyEquivalent:@""];
    [windowMenu addItemWithTitle:@"切换全屏" action:@selector(toggleFullScreen:) keyEquivalent:@"f"].keyEquivalentModifierMask=
        NSEventModifierFlagCommand|NSEventModifierFlagControl;
    NSApp.mainMenu=menu;
    NSApp.windowsMenu=windowMenu;
    if(_initialURL)[_viewer openURL:_initialURL];
    [NSApp activate];
    if(_checkSamples){
        // Start only after AppKit enters its normal event loop. The check runs
        // a nested run loop, so it must not occupy the main dispatch queue.
        [self performSelector:@selector(checkWindow) withObject:nil afterDelay:.1];
    }
}
- (void)checkWindow {
    NSLog(@"Testing window %@, main menu items %ld",_window.title,(long)NSApp.mainMenu.numberOfItems);
    _checkPassed=_viewer && NSApp.mainMenu && [_viewer performCheck:_checkSamples output:_checkOutput];
    [NSApp stop:self];
    [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint
                     modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0]
              atStart:YES];
}
- (void)application:(NSApplication*)sender openURLs:(NSArray<NSURL*>*)urls {
    _initialURL=urls.firstObject;
    if(_viewer && _initialURL)[_viewer openURL:_initialURL];
}
- (void)windowDidEnterFullScreen:(NSNotification*)notification {[_viewer setNeedsDisplay:YES];}
- (BOOL)windowShouldClose:(NSWindow*)window {return [_viewer mayLeave];}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    return [_viewer mayLeave]?NSTerminateNow:NSTerminateCancel;
}
- (void)windowWillClose:(NSNotification*)notification {[_viewer shutdown];}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {return YES;}
- (void)applicationWillTerminate:(NSNotification*)notification {[_viewer shutdown];}
@end

int main(int argc,const char* argv[]){
    @autoreleasepool {
#ifdef ALPHA_EARLY_METAL
        alpha::Renderer::startPreparing();
#endif
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSApp.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        ARApplication* app=[ARApplication new];
        if(argc==4 && !strcmp(argv[1],"--check-ui")){
            app.checkSamples=[NSURL fileURLWithPath:@(argv[2]) isDirectory:YES];
            app.checkOutput=[NSURL fileURLWithPath:@(argv[3]) isDirectory:YES];
#if defined(__arm64__)
            app.initialURL=[app.checkSamples URLByAppendingPathComponent:@"IMG_0483_craw.CR3"];
#endif
        }
        if(argc==2 && argv[1][0]!='-')app.initialURL=[NSURL fileURLWithPath:@(argv[1])];
        NSApp.delegate=app;
        [NSApp run];
        [app.viewer shutdown];
        if(app.checkSamples)return app.checkPassed?0:1;
    }
    return 0;
}
