#include "driver.hpp"
#include "trace.hpp"
#include "viewer.hpp"
#include "browser.hpp"

// Compile the shipping view into a separate test executable. Never put a
// benchmark switch or an alternate scheduler in the distributed .app.
namespace {
std::unique_ptr<perf::Navigation> trial;
c2::Clock::time_point launch;
double initialMs=0;
// Sample on the main thread. Write diagnostics only after the last key.
struct Timing {
    c2::Clock::time_point posted,received,handled,drawing;
    double worst=0,queue=0,input=0,waiting=0,draw=0;
    int key=0,worstKey=0,sequence=0;
    void finish(){
        auto now=c2::Clock::now();
        auto elapsed=[](auto start,auto end){
            return std::chrono::duration<double,std::milli>(end-start).count();
        };
        if(elapsed(posted,now)>worst && handled>=received && drawing>=handled){
            worst=elapsed(posted,now);worstKey=key;
            queue=elapsed(posted,received);input=elapsed(received,handled);
            waiting=elapsed(handled,drawing);draw=elapsed(drawing,now);
        }
    }
} timing;
void onSubmit(NSWindow* window,alpha::Browser& b,bool scanning,const c2::FramePtr& frame){
    static int submissions=0;
    if(scanning || !frame)return;
    ++submissions;
    if(!trial->started()){
        perf::require(b.count()==perf::count && b.index()==0 &&
                      b.current()->path==trial->expected.front()->path,"initial selection");
        initialMs=perf::ms(launch);
        trial->start([window](bool forward){
            auto posted=c2::Clock::now();
            dispatch_async(dispatch_get_main_queue(),^{
                timing.posted=posted;timing.received=c2::Clock::now();timing.key=++timing.sequence;
                unichar c=forward?NSRightArrowFunctionKey:NSLeftArrowFunctionKey;
                auto s=[NSString stringWithCharacters:&c length:1];
                auto event=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0
                    timestamp:0 windowNumber:window.windowNumber context:nil characters:s
                    charactersIgnoringModifiers:s isARepeat:NO keyCode:forward?124:123];
                [window sendEvent:event];
                timing.handled=c2::Clock::now();
            });
        });
    }else {
#ifdef ALPHA_TRACE
        if(timing.key>0 && timing.key<=perf::actions)
            probe::samples[timing.key-1]={timing.key,timing.posted,timing.received,timing.handled,probe::stage};
#endif
        if(timing.key)timing.finish();
        timing.key=0;
        if(!trial->presented(b.index(),b.current(),frame,b.images))return;
        std::cout<<std::format("Longest key {}: queue {:.2f}, input {:.2f}, waiting {:.2f}, draw {:.2f} ms\n",
            timing.worstKey,timing.queue,timing.input,timing.waiting,timing.draw);
        perf::metric("initial_ms",0,initialMs);
        perf::metric("submissions",0,submissions);
        perf::metric("full_starts",0,b.images.starts()[int(c2::Quality::Full)]);
#ifdef ALPHA_TRACE
        probe::report(launch);
#endif
        std::cout.flush();
        dispatch_async(dispatch_get_main_queue(),^{[NSApp terminate:nil];});
    }
}
}
#define ALPHA_PERF 1
#include "viewer.mm"

@interface PerformanceViewer : ARViewer
@end
@implementation PerformanceViewer
- (void)drawInMTKView:(MTKView*)view {
    timing.drawing=c2::Clock::now();
#ifdef ALPHA_TRACE
    probe::stage={timing.drawing};
#endif
    [super drawInMTKView:view];
}
@end

@interface PerformanceWindow : NSWindow
@end
@implementation PerformanceWindow
- (NSRect)constrainFrameRect:(NSRect)rect toScreen:(NSScreen*)screen {return rect;}
@end

@interface PerformanceApp : NSObject <NSApplicationDelegate>
@property(strong) NSWindow* window;
@property(strong) ARViewer* viewer;
@end
@implementation PerformanceApp
- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    auto device=MTLCreateSystemDefaultDevice();
    perf::require(device!=nil,"no Metal device");
    auto rect=NSMakeRect(0,0,1366,768);
    _window=[[PerformanceWindow alloc] initWithContentRect:rect styleMask:NSWindowStyleMaskTitled
                                                   backing:NSBackingStoreBuffered defer:NO];
    _viewer=[[PerformanceViewer alloc] initWithFrame:rect];
#ifdef ALPHA_TRACE
    // Trace-only isolation of view composition cost. The normal benchmark
    // and the app never remove controls or change the chosen layout.
    NSString* group=NSProcessInfo.processInfo.environment[@"ALPHA_REVIEW_TRACE"];
    if([group isEqualToString:@"flatten"]){
        _viewer.wantsLayer=YES;
        _viewer.canDrawSubviewsIntoLayer=YES;
    }
    for(NSView* item in [_viewer.subviews copy]){
        bool button=[item isKindOfClass:ARReviewButton.class];
        bool search=[item isKindOfClass:NSSearchField.class];
        if((button && [group isEqualToString:@"no-buttons"]) ||
           (search && [group isEqualToString:@"no-search"]) ||
           ((button||search) && [group isEqualToString:@"no-review"]))
            [item removeFromSuperview];
    }
#endif
    _window.contentView=_viewer;
    [_window makeFirstResponder:_viewer];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activate];
#ifdef ALPHA_TRACE
    NSString* key=[group isEqualToString:@"no-bar"]?@"\\":
                  [group isEqualToString:@"no-strip"]?@"b":[group isEqualToString:@"no-panel"]?@"i":nil;
    if(key)[_viewer keyDown:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
                   modifierFlags:0 timestamp:0 windowNumber:_window.windowNumber context:nil
                   characters:key charactersIgnoringModifiers:key isARepeat:NO keyCode:0]];
#endif
    auto size=_viewer.bounds.size;
    std::cout<<"Adapter "<<device.name.UTF8String<<" viewport "<<size.width<<" x "<<size.height
             <<" scale "<<_window.backingScaleFactor<<std::endl;
    [_viewer openURL:[NSURL fileURLWithPath:@(trial->expected.front()->path.c_str())]];
    [NSTimer scheduledTimerWithTimeInterval:45 repeats:NO block:^(NSTimer*){
        std::cerr<<"Navigation timed out"<<std::endl;std::exit(2);
    }];
}
- (void)applicationWillTerminate:(NSNotification*)note {[_viewer shutdown];}
@end

int main(int argc,char** argv)try {
    @autoreleasepool {
        perf::require(argc==4,"expected mode, gallery and per-run data directory");
        std::string_view mode=argv[1];
        if(mode=="check-seed"){
            auto seed=c2::fs::path(argv[2])/"p00000.NEF";
            auto cancel=std::make_shared<std::atomic_bool>(false);
            std::vector<c2::PhotoPtr> items;
            int errors=0,updates=0;
            scan(seed,cancel,[&](Scan&& batch,bool){
                if(!updates++)perf::require(batch.photos.size()==1 && batch.photos[0]->path==seed,"seed order");
                errors+=batch.errors;
                items.insert(items.end(),batch.photos.begin(),batch.photos.end());
            });
            perf::verifyScan(items,true,errors);
            updates=0;
            scan(argv[2],cancel,[&](Scan&& batch,bool last){
                perf::require(!last && !batch.photos.empty(),"early completion");
                if(++updates==2)*cancel=true;
            });
            perf::require(updates==2,"unexpected publication after cancellation");
            std::cout<<"PASS hard-linked seed, ordered batches and mid-scan cancellation"<<std::endl;
            return 0;
        }
        if(mode=="jpeg" || mode=="raw"){
            std::vector<c2::PhotoPtr> items;
            int errors=0;
            double first=0;
            auto start=c2::Clock::now();
            scan(argv[2],std::make_shared<std::atomic_bool>(false),[&](Scan&& batch,bool){
                if(!first && !batch.photos.empty())first=perf::ms(start);
                errors+=batch.errors;
                items.insert(items.end(),std::make_move_iterator(batch.photos.begin()),
                             std::make_move_iterator(batch.photos.end()));
            });
            std::stable_sort(items.begin(),items.end(),c2::earlier);
            perf::verifyScan(items,mode=="raw",errors,first,perf::ms(start));
            return 0;
        }
        trial=std::make_unique<perf::Navigation>(argv[2]);
        if(mode=="decode"){trial->decodeOnly();return 0;}
        launch=c2::Clock::now();
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSApp.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        PerformanceApp* app=[PerformanceApp new];
        NSApp.delegate=app;
        [NSApp run];
        [app.viewer shutdown];
    }
    return 1;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
