#include "driver.hpp"
#ifdef ALPHA_REF_TRACE
#include "perf/trace.hpp" // Same probe header as the reference viewer and renderer.
#else
#include "trace.hpp"
#endif
#include "viewer.hpp"
#include "renderer.hpp"
#include "browser.hpp"
#import <MetalKit/MetalKit.h>

// Compile the shipping view into a separate test executable. Never put a
// benchmark switch or an alternate scheduler in the distributed .app.
namespace {
std::unique_ptr<perf::Navigation> trial;
c2::fs::path requested;
c2::Clock::time_point launch;
double initialMs=0,firstPhotoMs=0;
// Sample on the main thread. Write diagnostics only after the last key.
struct Timing {
    using Time=c2::Clock::time_point;
    Time lastSubmission{},previousSubmit{};
    Time appReady{},windowReady{},viewerReady{},openRequest{};
    std::array<double,perf::actions-1> gaps{};
    // All samples use the same steady clock. The sender observed the
    // submitted photo, waited for a target if necessary and then posted.
    Time observed{},deadline{};
    struct Interval {double ack{},paced{},late{};};
    std::array<Interval,perf::actions-1> intervals{};
    // Reuse the draw entry timestamp. Distinguish waiting for a first
    // attempt from a retry in the same formal run, without Metal probes.
    Time firstAttempt{};
    int attempts=0;
    Time acquireBegin{},acquireEnd{};
    // The benchmark view sees each selected photo and each real getter
    // result. Keep failed attempts distinct from the final acquisition.
    bool hasPhoto=false;
    struct Retries {
        int empty=0,misses=0,busy=0,wakes=0;
        double missedMs=0,wakeMs=-1,afterWakeMs=-1;
        Time blocked{},resumed{};
        void defer(){
            if(++busy==1)blocked=c2::Clock::now();
        }
        void wake(){
            ++wakes;
            if(busy && wakeMs<0){
                resumed=c2::Clock::now();
                wakeMs=std::chrono::duration<double,std::milli>(resumed-blocked).count();
            }
        }
        void missed(Time begin,Time end){
            ++misses;
            missedMs+=std::chrono::duration<double,std::milli>(end-begin).count();
        }
    } retries;
    int busyTotal=0,wakeTotal=0,emptyTotal=0,missTotal=0;
    struct Attempts {
        int count{};
        double retryMs{};
        double beforeSurface{},surface{},afterSurface{};
        Retries reasons{};
    };
    std::array<Attempts,3> earlyAttempts{};
    Attempts worstAttempts{};
#ifdef ALPHA_TRACE
    // Keep these observations in the test driver so that both the pinned
    // renderer and the current renderer see the same launch probes.
    Time launched{},firstTurn{};
#endif
    // Identical for all three views. Save only timestamps, with no
    // references to the window or to the bitmap published by AppKit.
    std::array<std::pair<Time,Time>,1024> desktop{};
    std::array<Time,4> slowSpan{};
    size_t nPaint=0;
    bool clipped=false;
    void painted(Time start,Time end){
        if(nPaint<desktop.size())desktop[nPaint++]={start,end};
        else clipped=true;
    }
    double paintOverlap(Time start,Time end) const{
        double ms=0;
        for(size_t i=0;i<nPaint;++i){
            const auto& [a,b]=desktop[i];
            auto l=std::max(start,a),r=std::min(end,b);
            if(r>l)ms+=std::chrono::duration<double,std::milli>(r-l).count();
        }
        return ms;
    }
    c2::Clock::time_point posted,received,handled,drawing;
    double worst=0,queue=0,input=0,waiting=0,draw=0;
    int key=0,worstKey=0,sequence=0;
    // Preserve the same host timestamps for all three builds, even when
    // the worst stall in a round was much later. Format only after key 140.
    std::array<std::array<c2::Clock::time_point,5>,3> early{};
    void finish(){
        auto now=c2::Clock::now();
        auto elapsed=[](auto start,auto end){
            return std::chrono::duration<double,std::milli>(end-start).count();
        };
        if(key>1 && key<=perf::actions){
            gaps[key-2]=elapsed(previousSubmit,posted);
            auto due=std::clamp(deadline,observed,posted);
            intervals[key-2]={elapsed(previousSubmit,observed),elapsed(observed,due),elapsed(due,posted)};
        }
        previousSubmit=now;
        if(key==perf::actions)lastSubmission=now;
        if(retries.wakeMs>=0)retries.afterWakeMs=elapsed(retries.resumed,drawing);
        Attempts entry{attempts,elapsed(firstAttempt,drawing),
            elapsed(drawing,acquireBegin),elapsed(acquireBegin,acquireEnd),elapsed(acquireEnd,now),retries};
        busyTotal+=retries.busy;
        wakeTotal+=retries.wakes;
        emptyTotal+=retries.empty;
        missTotal+=retries.misses;
        if(key>=1 && key<=int(early.size())){
            early[key-1]={posted,received,handled,drawing,now};
            earlyAttempts[key-1]=entry;
        }
        if(elapsed(posted,now)>worst && handled>=received && drawing>=handled){
            worst=elapsed(posted,now);worstKey=key;
            worstAttempts=entry;
            slowSpan={posted,received,handled,drawing};
            queue=elapsed(posted,received);input=elapsed(received,handled);
            waiting=elapsed(handled,drawing);draw=elapsed(drawing,now);
        }
    }
    void reportEarly(Time start,double initial) const{
        // Capture the real first-post gap and the end-to-end interval.
        // An unusually late input thread must not look like a speedup.
        auto since=[&](Time t){
            return std::chrono::duration<double,std::milli>(t-start).count();
        };
        perf::require(lastSubmission>=early.back().back(),"missing last submission");
        perf::metric("app_ready_ms",0,since(appReady));
        perf::metric("window_ready_ms",0,since(windowReady));
        perf::metric("viewer_ready_ms",0,since(viewerReady));
        perf::metric("open_request_ms",0,since(openRequest));
        perf::metric("first_post_gap_ms",0,since(early.front().front())-initial);
        perf::metric("last_submit_ms",0,since(lastSubmission));
#if defined(ALPHA_METAL_COUNTS) && defined(__arm64__)
        perf::metric("gpu_listeners",0,probe::listening);
        perf::metric("gpu_event_tickets",0,probe::signaled);
        perf::metric("gpu_inline_tickets",0,probe::immediate);
        perf::metric("driver_tickets",0,probe::driverTotal);
#else
        for(auto counter:{"gpu_listeners","gpu_event_tickets","gpu_inline_tickets","driver_tickets"})
            perf::metric(counter,0,-1);
#endif
        // Time *outside* a submitted key. Keep the original input clock
        // and cadence untouched. These intervals include any intended sleep.
        auto sorted=gaps;
        std::sort(sorted.begin(),sorted.end());
        perf::require(sorted.front()>=0,"overlapping input intervals");
        double total=0;
        int longGaps=0;
        for(auto gap:gaps){total+=gap;longGaps+=gap>50;}
        perf::metric("gap_sum_ms",0,total);
        perf::metric("gap_p50_ms",0,sorted[sorted.size()/2]);
        perf::metric("gap_p99_ms",0,sorted[sorted.size()-2]);
        perf::metric("gap_peak_ms",0,sorted.back());
        auto at=std::max_element(gaps.begin(),gaps.end())-gaps.begin();
        perf::metric("gap_after_key",0,int(at)+1);
        auto reportGap=[&](const std::string& name,double Interval::*field){
            double sum=0,peak=0;
            int over=0;
            for(auto &entry:intervals){
                auto t=entry.*field;
                perf::require(t>=0,"negative sender interval");
                sum+=t;
                peak=std::max(peak,t);
                over+=t>50;
            }
            perf::metric((name+"_sum_ms").c_str(),0,sum);
            perf::metric((name+"_peak_ms").c_str(),0,peak);
            perf::metric((name+"_over50").c_str(),0,over);
            perf::metric(("gap_"+name+"_ms").c_str(),0,intervals[at].*field);
        };
        reportGap("ack",&Interval::ack);
        reportGap("paced",&Interval::paced);
        reportGap("late",&Interval::late);
        perf::metric("gap_over50",0,longGaps);
#ifdef ALPHA_TRACE
        perf::metric("launch_return_ms",0,since(launched));
        perf::metric("first_turn_ms",0,firstTurn==Time{}?-1.:since(firstTurn));
#endif
        perf::require(!clipped,"incomplete desktop paint timings");
        const auto first=early.front().front();
        perf::metric("desktop_pre_ms",0,paintOverlap(start,first));
        perf::metric("desktop_ms",0,paintOverlap(first,lastSubmission));
        unsigned calls=0;
        for(size_t i=0;i<nPaint;++i)
            if(desktop[i].second>first && desktop[i].first<lastSubmission)++calls;
        perf::metric("desktop_calls",0,calls);
        perf::metric("phase_queue_paint_ms",0,paintOverlap(slowSpan[0],slowSpan[1]));
        perf::metric("phase_waiting_paint_ms",0,paintOverlap(slowSpan[2],slowSpan[3]));
        perf::metric("empty_draws",0,emptyTotal);
        perf::metric("surface_misses",0,missTotal);
#if defined(ALPHA_EARLY_METAL)
        perf::metric("busy_draws",0,busyTotal);
        perf::metric("wake_draws",0,wakeTotal);
#else
        // Pinned source trees have no internal busy/wake markers.
        perf::metric("busy_draws",0,-1);
        perf::metric("wake_draws",0,-1);
#endif
        auto report=[](const std::string& label,Attempts a){
            perf::require(a.count>=1 && a.retryMs>=0,"missing draw attempt");
            auto& r=a.reasons;
            perf::require(r.empty+r.misses+r.busy<a.count &&
                          r.missedMs>=0 && r.missedMs<=a.retryMs+0.00001,
                          "inconsistent failed draw accounting");
            perf::metric((label+"_empty").c_str(),0,r.empty);
            perf::metric((label+"_misses").c_str(),0,r.misses);
            perf::metric((label+"_missed_ms").c_str(),0,r.missedMs);
#if defined(ALPHA_EARLY_METAL)
            perf::metric((label+"_busy").c_str(),0,r.busy);
            perf::metric((label+"_wakes").c_str(),0,r.wakes);
#else
            perf::metric((label+"_busy").c_str(),0,-1);
            perf::metric((label+"_wakes").c_str(),0,-1);
#endif
            perf::require((r.wakeMs==-1 && r.afterWakeMs==-1) ||
                          (r.busy && r.wakes && r.wakeMs>=0 && r.afterWakeMs>=0 &&
                           r.wakeMs+r.afterWakeMs<=a.retryMs+.00001),"invalid recovery time");
            perf::metric((label+"_after_wake_ms").c_str(),0,r.afterWakeMs);
            perf::metric((label+"_wake_ms").c_str(),0,r.wakeMs);
            perf::metric((label+"_attempts").c_str(),0,a.count);
            perf::metric((label+"_retry_ms").c_str(),0,a.retryMs);
            perf::require(a.beforeSurface>=0 && a.surface>=0 && a.afterSurface>=0,
                          "missing currentDrawable timing");
            perf::metric((label+"_before_surface_ms").c_str(),0,a.beforeSurface);
            perf::metric((label+"_surface_ms").c_str(),0,a.surface);
            perf::metric((label+"_after_surface_ms").c_str(),0,a.afterSurface);
        };
        report("phase",worstAttempts);
        constexpr const char* phases[]={"queue","input","waiting","draw"};
        for(size_t i=0;i<early.size();++i){
            const auto& t=early[i];
            report(std::format("key{}",i+1),earlyAttempts[i]);
            perf::require(t.front()!=c2::Clock::time_point{} && std::is_sorted(t.begin(),t.end()),
                          "missing or unordered early key timestamps");
            perf::metric(std::format("key{}_queue_paint_ms",i+1).c_str(),0,paintOverlap(t[0],t[1]));
            perf::metric(std::format("key{}_waiting_paint_ms",i+1).c_str(),0,paintOverlap(t[2],t[3]));
            for(size_t j=0;j<4;++j){
                double ms=std::chrono::duration<double,std::milli>(t[j+1]-t[j]).count();
                perf::metric(std::format("key{}_{}_ms",i+1,phases[j]).c_str(),0,ms);
            }
        }
    }
} timing;
#if defined(ALPHA_EARLY_METAL)
void onDeferredPreview(){if(timing.key)timing.retries.defer();}
void onPreviewWake(){if(timing.key)timing.retries.wake();}
#endif
void onSubmit(NSWindow* window,alpha::Browser& b,bool scanning,const c2::FramePtr& frame){
    static int submissions=0;
    if(!frame)return;
    if(!trial){
        if(initialMs)return;
        double elapsed=perf::ms(launch);
        auto path=requested.has_extension()?requested:requested/"p00000.NEF";
        auto p=b.current();
        bool nikon=path.extension()==".NEF";
        perf::require(p && p->path==path && p->meta.model==(nikon?L"D3S":L"EOS M50") &&
                      p->meta.width==(nikon?4256:6000) && frame==b.images.get(p,frame->quality).frame,
                      "unexpected selection on open");
        if(!firstPhotoMs){
            perf::require(frame->w==(nikon?2128:1620) && frame->h==(nikon?1416:1080),"wrong preview size");
            firstPhotoMs=elapsed;
        }
        if(scanning)return;
        perf::require(b.count()==perf::count,"incomplete roll on open");
        initialMs=elapsed;
        perf::metric("first_photo_ms",0,firstPhotoMs);
        perf::metric("initial_ms",0,initialMs);
        std::cout.flush();
        dispatch_async(dispatch_get_main_queue(),^{[NSApp terminate:nil];});
        return;
    }
    // Opening a large roll can produce a valid frame before the final batch.
    // Preserve the old scan-complete gate for navigation and time both events.
    if(!firstPhotoMs){
        auto elapsed=perf::ms(launch);
        auto p=b.current();
        const auto& expected=trial->expected.front();
        perf::require(p && p->path==expected->path && p->meta.model==expected->meta.model &&
                      p->meta.width==expected->meta.width && frame==b.images.get(p,frame->quality).frame,
                      "wrong first photo");
        firstPhotoMs=elapsed;
    }
    if(scanning)return;
    ++submissions;
    if(!trial->started()){
        perf::require(b.count()==perf::count && b.index()==0 &&
                      b.current()->path==trial->expected.front()->path,"initial selection");
        initialMs=perf::ms(launch);
        trial->start([window](bool forward){
            auto posted=c2::Clock::now();
            auto observed=trial->observed,deadline=trial->deadline;
            dispatch_async(dispatch_get_main_queue(),^{
                timing.observed=observed;
                timing.deadline=deadline;
                timing.posted=posted;timing.received=c2::Clock::now();timing.key=++timing.sequence;
                timing.attempts=0;
                timing.retries={};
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
        perf::metric("first_photo_ms",0,firstPhotoMs);
        perf::metric("initial_ms",0,initialMs);
        timing.reportEarly(launch,initialMs);
        perf::metric("submissions",0,submissions);
        if(trial->unpaced)perf::metric("unpaced",0,1);
        perf::metric("full_starts",0,b.images.starts()[int(c2::Quality::Full)]);
#ifdef ALPHA_TRACE
        probe::report(launch);
#endif
        std::cout.flush();
        dispatch_async(dispatch_get_main_queue(),^{[NSApp terminate:nil];});
    }
}
}
// All three viewers read view.currentDrawable on the main thread. Route
// that one getter through identical clocks in the benchmark translation
// unit only. The real getter still runs once. No runtime replacement,
// Metal callbacks or layout changes are needed in the timed runs.
@interface MTKView (AlphaBenchmarkClock)
- (id<CAMetalDrawable>)alphaBenchCurrentDrawable;
@end
@implementation MTKView (AlphaBenchmarkClock)
- (id<CAMetalDrawable>)alphaBenchCurrentDrawable {
    timing.acquireBegin=c2::Clock::now();
    auto drawable=self.currentDrawable;
    timing.acquireEnd=c2::Clock::now();
    if(!drawable && timing.key)timing.retries.missed(timing.acquireBegin,timing.acquireEnd);
    return drawable;
}
@end

#define ALPHA_PERF 1
#define currentDrawable alphaBenchCurrentDrawable
#include "viewer.mm"
#undef currentDrawable

@interface PerformanceViewer : ARViewer
@end
@implementation PerformanceViewer
- (void)setPhoto:(c2::FramePtr)frame {
    timing.hasPhoto=bool(frame);
    [super setPhoto:std::move(frame)];
}
- (void)updateLayer {
    auto start=c2::Clock::now();
    [super updateLayer];
    timing.painted(start,c2::Clock::now());
}
- (void)drawInMTKView:(MTKView*)view {
    timing.drawing=c2::Clock::now();
    timing.acquireBegin=timing.acquireEnd={};
    if(timing.key && ++timing.attempts==1)timing.firstAttempt=timing.drawing;
    if(timing.key && !timing.hasPhoto)++timing.retries.empty;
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
    timing.appReady=c2::Clock::now();
    auto device=MTLCreateSystemDefaultDevice();
    perf::require(device!=nil,"no Metal device");
    auto rect=NSMakeRect(0,0,1366,768);
    _window=[[PerformanceWindow alloc] initWithContentRect:rect styleMask:NSWindowStyleMaskTitled
                                                   backing:NSBackingStoreBuffered defer:NO];
    auto url=[NSURL fileURLWithPath:@(requested.c_str())];
    timing.windowReady=c2::Clock::now();
#ifdef ALPHA_OPENING_URL
    _viewer=[[PerformanceViewer alloc] initWithFrame:rect openingURL:url];
#else
    _viewer=[[PerformanceViewer alloc] initWithFrame:rect];
#endif
    timing.viewerReady=c2::Clock::now();
    _window.contentView=_viewer;
    [_window makeFirstResponder:_viewer];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activate];
    auto size=_viewer.bounds.size;
    std::cout<<"Adapter "<<device.name.UTF8String<<" viewport "<<size.width<<" x "<<size.height
             <<" scale "<<_window.backingScaleFactor<<std::endl;
    timing.openRequest=c2::Clock::now();
    [_viewer openURL:url];
#ifdef ALPHA_TRACE
    timing.launched=c2::Clock::now();
    dispatch_async(dispatch_get_main_queue(),^{timing.firstTurn=c2::Clock::now();});
#endif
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
        if(mode=="open"){
            // No inspection in the test process before the app opens the path.
            requested=argv[2];
        }else{
            trial=std::make_unique<perf::Navigation>(argv[2]);
            if(mode=="decode"){trial->decodeOnly();return 0;}
            trial->unpaced=mode=="unpaced";
            requested=trial->expected.front()->path;
        }
        launch=c2::Clock::now();
#ifdef ALPHA_EARLY_METAL
        alpha::Renderer::startPreparing();
#endif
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
