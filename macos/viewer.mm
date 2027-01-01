#include "viewer.hpp"
#include "parity/geometry.hpp"
#include "review_controls.hpp"
#include "renderer.hpp"
#include "backing.hpp"
#include "opening.hpp"
#include "perf/trace.hpp"
#import <MetalKit/MetalKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <iostream>
#include <dirent.h>
#include <cerrno>

using namespace c2;
using namespace ui;
namespace {
enum Tool {Folder,File,Refresh,Grid,Single,Compare,Embedded,Raw,Fit,Actual,Minus,Plus,Pin,
           FocusTool,Film,Side,Full,Prev,Next,Welcome,Details,Swap,Promote,ShowOriginal,ShowJpeg,ToolCount};
#if defined(__arm64__)
// Selection starts work in the decoder and Metal after the key handler
// returns. One activity covers the burst, never an idle window. The
// system is still free to sleep. No latency-critical or display assertion.
class NavigationActivity final {
    id<NSObject> activity_=nil;
public:
    NavigationActivity()=default;
    NavigationActivity(const NavigationActivity&)=delete;
    NavigationActivity& operator=(const NavigationActivity&)=delete;
    ~NavigationActivity(){finish();}
    bool active() const {return activity_!=nil;}
    void start(){
        if(!activity_)activity_=[NSProcessInfo.processInfo
            beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep
                              reason:@"Loading selected photo previews"];
    }
    void finish(){
        if(!activity_)return;
        [NSProcessInfo.processInfo endActivity:activity_];
        activity_=nil;
    }
};
#endif
using Cmd=desktop::Command;
int toolIndex(Cmd c){
    switch(c){
    case Cmd::OpenFolder:return Folder;
    case Cmd::OpenFile:return File;
    case Cmd::Refresh:case Cmd::Stop:return Refresh;
    case Cmd::Prev:return Prev;
    case Cmd::Next:return Next;
    case Cmd::Grid:return Grid;
    case Cmd::Single:return Single;
    case Cmd::SideBySide:return Compare;
    case Cmd::Embedded:return Embedded;
    case Cmd::Develop:return Raw;
    case Cmd::Fit:return Fit;
    case Cmd::Actual:return Actual;
    case Cmd::GridSmaller:return Minus;
    case Cmd::GridLarger:return Plus;
    case Cmd::PinZoom:return Pin;
    case Cmd::Jump:return FocusTool;
    case Cmd::Strip:return Film;
    case Cmd::Sidebar:return Side;
    case Cmd::Fullscreen:return Full;
    case Cmd::GridDetails:return Details;
    case Cmd::SwapSides:return Swap;
    case Cmd::Promote:return Promote;
    case Cmd::Raw:return ShowOriginal;
    case Cmd::Jpeg:return ShowJpeg;
    default:return -1;
    }
}
std::wstring wideString(NSString* value){return value.length?c2::wide(value.UTF8String):std::wstring{};}
NSString* nameOf(const fs::path& path){return ui::string(pathText(path.filename()));}
bool supported(std::string_view name){
    // All supported suffixes are ASCII. Avoid two Foundation conversions per entry.
    auto dot=name.rfind('.');
    if(dot==std::string::npos || name.size()-dot>5)return false;
    wchar_t ext[5];
    for(size_t i=dot;i<name.size();++i){
        auto c=static_cast<unsigned char>(name[i]);
        ext[i-dot]=c>='A' && c<='Z'?c+32:c;
    }
    std::wstring_view suffix(ext,name.size()-dot);
    return rawFormat(suffix)!=RawFormat::Unknown || suffix==L".jpg" || suffix==L".jpeg";
}
using Token=std::shared_ptr<std::atomic_bool>;
struct Scan {
    std::vector<PhotoPtr> photos;
    int errors=0;
    std::string problem;
    std::vector<std::pair<PhotoPtr,alpha::Review>> records;
    void add(PhotoPtr photo,alpha::Review rating){
        if(!rating.sidecar.empty() || !rating.problem.empty())records.emplace_back(photo,std::move(rating));
        photos.push_back(std::move(photo));
    }
};
void scan(const fs::path& requested,Token cancel,const std::function<void(Scan&&,bool)>& emit){
    Scan batch;
    std::error_code ec;
    bool folder=fs::is_directory(requested,ec);
    auto dir=folder?requested:requested.parent_path();
    alpha::Sidecars sidecars;
    PhotoPtr direct;
    auto inspectOne=[&](const fs::path& path){
        try{
            auto photo=inspect(path);
            if(!folder){direct=photo;batch.photos.push_back(photo);}
            else batch.add(photo,sidecars.read(*photo));
        }
        catch(const std::exception& e){
            ++batch.errors;
            if(batch.problem.empty())batch.problem=e.what();
        }
    };
    if(!folder){
        inspectOne(requested);
        if(batch.photos.empty()){emit(std::move(batch),true);return;}
        emit(std::move(batch),false);batch={};
    }
    // Keep names compact while sorting. On APFS readdir already tells us the
    // file type. Only ask the filesystem for attributes when it does not.
    std::vector<std::string> names;
    auto seed=requested.filename().native();
    bool foundSeed=folder;
    std::unique_ptr<DIR,decltype(&::closedir)> entries(::opendir(dir.c_str()),::closedir);
    if(!entries)batch.problem="无法读取文件夹，请检查访问权限";
    else for(;;){
        if(*cancel)return;
        errno=0;
        auto entry=::readdir(entries.get());
        if(!entry){
            if(errno)batch.problem="无法完整读取文件夹，请检查访问权限";
            break;
        }
        std::string_view name(entry->d_name);
        if(name.starts_with('.'))continue;
        auto suffix=name.substr(name.size()>4?name.size()-4:0);
        if(suffix.size()==4 && suffix[0]=='.' && (suffix[1]=='x'||suffix[1]=='X') &&
           (suffix[2]=='m'||suffix[2]=='M') && (suffix[3]=='p'||suffix[3]=='P')){
            sidecars.add(entry->d_name,true);continue;
        }
        if(!supported(name))continue;
        if(entry->d_type==DT_UNKNOWN){
            std::error_code status;
            if(!fs::is_regular_file(fs::symlink_status(dir/entry->d_name,status)))continue;
        }else if(entry->d_type!=DT_REG)continue;
        if(!isJpeg(entry->d_name))sidecars.add(entry->d_name,false);
        if(!folder && name==seed){foundSeed=true;continue;}
        names.emplace_back(name);
    }
    entries.reset();
    if(direct)batch.records.emplace_back(direct,sidecars.read(*direct));
    // Keep other hard links to the seed. Only resolve an alias when the
    // requested spelling differs from the directory entry.
    if(!foundSeed){
        auto alias=std::find_if(names.begin(),names.end(),[&](const auto& name){
            std::error_code status;
            return fs::equivalent(dir/name,requested,status);
        });
        if(alias!=names.end())names.erase(alias);
    }
    std::sort(names.begin(),names.end());
    // Preserve the alphabetical anchor and publish it before scheduling bulk reads.
    size_t start=0;
    if(folder){
        while(start<names.size() && batch.photos.empty()){
            if(*cancel)return;
            inspectOne(dir/names[start++]);
        }
        if(!batch.photos.empty()){emit(std::move(batch),false);batch={};}
    }
    // Read each file independently, even when several names share an inode.
    // Bound outstanding LibRaw instances and publish in the original order.
    const size_t readers=std::clamp(std::thread::hardware_concurrency(),2u,5u)-1;
    auto queue=dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0);
    for(;start<names.size() && !*cancel;start+=128){
        size_t count=std::min<size_t>(128,names.size()-start);
        std::vector<PhotoPtr> results(count);
        std::vector<std::string> errors(count);
        std::vector<alpha::Review> ratings(count);
        std::atomic_size_t next=0;
        auto readBatch=[&]{
            while(!*cancel){
                auto i=next.fetch_add(1,std::memory_order_relaxed);
                if(i>=count)return;
                try{
                    results[i]=inspect(dir/names[start+i]);
                    ratings[i]=sidecars.read(*results[i]);
                }
                catch(const std::exception& e){errors[i]=e.what();}
            }
        };
        if(count<64 || readers==1)readBatch();
        else dispatch_apply(readers,queue,^(size_t){@autoreleasepool {readBatch();}});
        if(*cancel)return;
        batch.photos.reserve(count);
        for(size_t i=0;i<count;++i){
            if(results[i])batch.add(std::move(results[i]),std::move(ratings[i]));
            else {
                ++batch.errors;
                if(batch.problem.empty())batch.problem=std::move(errors[i]);
            }
        }
        emit(std::move(batch),false);batch={};
    }
    if(*cancel)return;
    emit(std::move(batch),true);
}
}

@interface ARSurface : MTKView
@end
@implementation ARSurface
- (NSView*)hitTest:(NSPoint)point {return nil;}
@end

@interface ARFocus : NSView
@property(nonatomic,assign) desktop::PhotoView* scene;
@property BOOL peer;
@end
@implementation ARFocus
- (BOOL)isFlipped {return YES;}
- (NSView*)hitTest:(NSPoint)p {return nil;}
- (void)drawRect:(NSRect)dirty {
    if(!self.scene)return;
    auto& b=self.scene->m.browser;
    auto v=self.peer?b.otherView():b.view;
    ui::Painter painter;
    self.scene->focusOverlay(painter,v.rect(),ui::box(self.bounds),self.peer);
}
@end

@interface ARViewer () <MTKViewDelegate,NSDraggingDestination,NSTextFieldDelegate>
- (void)performDesktop:(ARButton*)button;
- (void)showCommands:(ARButton*)button;
- (void)use:(Tool)t;
- (void)step:(int)step;
- (void)applyGrade:(int)look preset:(int)preset lut:(const CubePtr&)lut name:(const std::wstring&)name;
- (void)arrange;
- (void)updatePhoto;
#if defined(__arm64__)
- (void)flushPreview:(NSUInteger)version retry:(BOOL)retry;
- (void)servicePreview:(NSUInteger)version retry:(BOOL)retry;
- (void)serviceDetailTimer;
- (void)refreshPreviewDesktop;
- (void)previewVisibilityChanged:(NSNotification*)note;
#endif
- (void)drawDesktop:(NSRect)dirty;
- (void)decodeReady;
- (void)updateButtons;
- (void)updateColor;
- (void)fullHistogram;
- (void)searchSubmitted:(id)sender;
- (void)trim;
- (void)changed;
- (void)performReview:(id)sender;
- (void)companion:(id)sender;
- (void)openURL:(NSURL*)url refresh:(BOOL)refresh;
- (void)scanPath:(fs::path)path;
- (void)notify:(NSString*)notice;
- (void)markHistory:(BOOL)redo;
@end

@implementation ARViewer {
    std::shared_ptr<Browser> _browser;
    std::shared_ptr<alpha::OpeningQueue<dispatch_block_t>> _opening;
    fs::path _openingPath;
    std::unique_ptr<desktop::PhotoView> _desktop;
    ui::WindowBacking _backing;
    NSUInteger _backingVersion;
    NSMutableDictionary<NSNumber*,ARButton*>* _actions;
    ARFocus* _focusLayer;
    ARFocus* _peerFocusLayer;
    uint64_t _histogramFrame,_histogramGrade,_lastGrade,_peerGrade;
    NSUInteger _lutRequest,_histogramRequest;
    BOOL _histogramBusy,_histogramAgain;
    BOOL _dragSidebar;
    float _sidebarAnchor;
    std::unique_ptr<alpha::Renderer> _renderer;
    ARSurface* _surface;
    ARSurface* _peerSurface;
    std::unique_ptr<alpha::Renderer> _peerRenderer;
    FramePtr _peerFrame;
    NSImage* _peerFallback;
    NSImage* _peerSnapshot;
    NSString* _peerProblem;
    NSUInteger _peerPresented;
    BOOL _dragGrid;
    double _grab,_magnification;
    int _simpleGridStyle;
    ARButton* _buttons[ToolCount];
    ARReviewControls* _controls;
    dispatch_queue_t _writer;
    NSUInteger _saving,_progress,_noticeVersion;
    NSString* _notice;
    NSString* _saveError;
    BOOL _filterBar,_checking;
    ui::Layout _layout;
    Histogram _histogram;
    // Bounded by entry count, with no ownership of the decoded photos.
    std::unordered_map<uint64_t,Histogram> _recentHistograms;
    FramePtr _frame;
    NSImage* _fallback;
    NSImage* _snapshot;
    NSURL* _url;
    NSString* _message;
    NSString* _problem;
    Token _cancel;
    dispatch_queue_t _scanner;
    dispatch_source_t _pressure;
    NSUInteger _generation,_presented;
#if defined(__arm64__)
    BOOL _drawPending,_drawDirect,_attachingOpening;
    NSUInteger _requestedDisplay;
    dispatch_source_t _detailTimer;
    alpha::DetailDeadline _detailDeadline;
    NavigationActivity _navigation;
    alpha::PaintOrder _paintOrder;
    alpha::DesktopRefresh _desktopRefresh;
    std::optional<alpha::PreviewStamp> _previewInFlight;
    Clock::time_point _repeatUntil;
#endif
    Clock::time_point _lastSelection;
    BOOL _sidebar,_film,_scanning,_pan,_closed;
    int _skipped;
    double _scroll;
    NSPoint _last;
    std::optional<alpha::Viewport> _beforeFocus;
}

- (ARSurface*)makeSurface:(id<MTLDevice>)device {
    auto surface=[[ARSurface alloc] initWithFrame:NSZeroRect device:device];
    surface.colorPixelFormat=MTLPixelFormatBGRA8Unorm;
    surface.paused=YES;surface.enableSetNeedsDisplay=YES;
    surface.autoResizeDrawable=YES;surface.delegate=self;
    surface.hidden=YES;
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    ((CAMetalLayer*)surface.layer).colorspace=space;
    CGColorSpaceRelease(space);
    [self addSubview:surface positioned:NSWindowBelow relativeTo:nil];
    return surface;
}

- (instancetype)initWithFrame:(NSRect)frame {
    return [self initWithFrame:frame openingURL:nil];
}
- (instancetype)initWithFrame:(NSRect)frame openingURL:(NSURL*)request {
    self=[super initWithFrame:frame];
    if(!self)return nil;
    if(self.wantsUpdateLayer){
        self.wantsLayer=YES;
        self.layerContentsRedrawPolicy=NSViewLayerContentsRedrawOnSetNeedsDisplay;
        self.layer.opaque=YES;
    }
    _sidebar=_film=_filterBar=YES;_simpleGridStyle=1;
    _writer=dispatch_queue_create("cn.letmeseesee.alpha.xmp",DISPATCH_QUEUE_SERIAL);
    _scanner=dispatch_queue_create("cn.letmeseesee.alpha.scan",DISPATCH_QUEUE_SERIAL);
    __weak ARViewer* weak=self;
    auto pending=std::make_shared<std::atomic_bool>(false);
    _browser=std::make_shared<Browser>([weak,pending]{
        if(pending->exchange(true))return;
        auto queued=pending;
        __weak ARViewer* viewer=weak;
        dispatch_async(dispatch_get_main_queue(),^{
            *queued=false;
            [viewer decodeReady];
        });
    });
#if defined(__arm64__)
    _detailTimer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
    if(_detailTimer){
        dispatch_source_set_event_handler(_detailTimer,^{[weak serviceDetailTimer];});
        dispatch_source_set_timer(_detailTimer,DISPATCH_TIME_FOREVER,DISPATCH_TIME_FOREVER,0);
        dispatch_resume(_detailTimer);
    }
    if(request.isFileURL){
        _openingPath=fs::path(request.URLByStandardizingPath.fileSystemRepresentation);
        _opening=std::make_shared<alpha::OpeningQueue<dispatch_block_t>>();
        _cancel=std::make_shared<std::atomic_bool>(false);
        [self scanPath:_openingPath];
    }
#endif
    _pressure=dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE,0,
        DISPATCH_MEMORYPRESSURE_WARN|DISPATCH_MEMORYPRESSURE_CRITICAL,dispatch_get_main_queue());
    if(_pressure){
        dispatch_source_set_event_handler(_pressure,^{[weak trim];});
        dispatch_resume(_pressure);
    }
    auto device=MTLCreateSystemDefaultDevice();
    if(device){
        try {
#if defined(__arm64__)
            _renderer=alpha::Renderer::forWindow(device);
            // One explicitly copied block per renderer. A completion only
            // passes an integer ticket, never an escaping stack callback.
            _renderer->setResume(^(uint64_t version){
                [weak servicePreview:version retry:YES];
            });
#else
            _renderer=std::make_unique<alpha::Renderer>(device);
#endif
            _surface=[self makeSurface:device];
        }catch(const std::exception& e){NSLog(@"Metal: %s",e.what());}
    }
    _desktop=std::make_unique<desktop::PhotoView>(*_browser);
    _actions=[NSMutableDictionary new];
    _focusLayer=[[ARFocus alloc] initWithFrame:NSZeroRect];
    _peerFocusLayer=[[ARFocus alloc] initWithFrame:NSZeroRect];
    _peerFocusLayer.peer=YES;
    for(ARFocus* layer in @[_focusLayer,_peerFocusLayer]){
        layer.scene=_desktop.get();layer.hidden=YES;[self addSubview:layer];
    }
    NSArray* labels=@[@"打开文件夹",@"打开照片",@"刷新",@"网格",@"单张",@"双图对比",@"机内预览",@"RAW预览",
        @"适应",@"100%",@"缩小",@"放大",@"保留缩放和位置",@"查看焦点",@"胶片带",@"拍摄信息",@"全屏",
        @"上一张",@"下一张",@"打开文件夹",@"详细参数",@"交换左右",@"Y → X",@"RAW",@"JPG"];
    NSAssert(labels.count==ToolCount,@"toolbar mapping");
    for(int i=0;i<ToolCount;++i){
        auto button=[[ARButton alloc] initWithFrame:NSZeroRect];
        button.bordered=NO;button.hidden=YES;button.title=labels[i];
        button.toolTip=labels[i];[button setAccessibilityLabel:labels[i]];
        button.tag=i;button.target=self;button.action=@selector(performTool:);
        button.arrow=i==Prev?-1:i==Next?1:0;
        button.photoView=_desktop.get();
        button.focusRingType=NSFocusRingTypeExterior;
        _buttons[i]=button;
        [self addSubview:button];
    }
    _controls=[[ARReviewControls alloc] initWithHost:self action:@selector(performReview:)];
    _controls->search.target=self;_controls->search.action=@selector(searchSubmitted:);
    if(![NSProcessInfo.processInfo.arguments containsObject:@"--check-ui"]){
        auto root=[NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory
                                                      inDomains:NSUserDomainMask].firstObject;
        auto url=[root URLByAppendingPathComponent:@"AlphaRawViewer/Lightroom-labels.txt"];
        if(url && [NSFileManager.defaultManager fileExistsAtPath:url.path]){
            try{
                Input config(fs::path(url.fileSystemRepresentation));
                auto size=config.version().size;
                if(size>4096)throw Problem("颜色配置文件过大");
                auto data=config.read(0,size_t(size));
                if(data.empty())throw Problem("颜色配置文件为空");
                _browser->colors=alpha::ColorNames(std::string_view(reinterpret_cast<const char*>(data.data()),data.size()));
                for(int i=1;i<=5;++i){
                    auto button=_controls->buttons[Color0+i];
                    auto name=string(c2::wide(_browser->colors.name(i)));
                    button.title=[NSString stringWithFormat:@"%@ · %@",button.title,name];
                    button.toolTip=[button.toolTip stringByAppendingFormat:@" · %@",name];
                    auto other=_controls->buttons[MatchRed+i-1];
                    other.toolTip=[other.toolTip stringByAppendingFormat:@" · %@",name];
                    [button setAccessibilityLabel:button.toolTip];
                    [other setAccessibilityLabel:other.toolTip];
                }
            }catch(const std::exception& e){
                auto alert=[NSAlert new];
                alert.messageText=@"无法读取颜色配置，将使用默认颜色名称";
                alert.informativeText=[NSString stringWithFormat:@"%@\n%@",string(c2::wide(e.what())),url.path];
                [alert runModal];
            }
        }
    }
    _browser->locked=[NSUserDefaults.standardUserDefaults boolForKey:@"ProtectMarks"];
    [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    [self arrange];
    [self updatePhoto];
    return self;
}
- (BOOL)isFlipped {return YES;}
- (BOOL)acceptsFirstResponder {return YES;}
- (BOOL)isOpaque {return YES;}
- (void)shutdown {
    if(_closed)return;
    _closed=YES;++_lutRequest;
    _focusLayer.scene=_peerFocusLayer.scene=nullptr;
    for(auto a:_buttons)a.photoView=nullptr;
    if(_cancel)*_cancel=true;
    _opening.reset();
    if(_pressure)dispatch_source_cancel(_pressure);
#if defined(__arm64__)
    _navigation.finish();
    if(_detailTimer)dispatch_source_cancel(_detailTimer);
    [NSNotificationCenter.defaultCenter removeObserver:self
        name:NSWindowDidChangeOcclusionStateNotification object:nil];
#endif
    _surface.delegate=nil;_peerSurface.delegate=nil;
    _backing.clear();
    _browser->images.stop();
    if(_saving)dispatch_sync(_writer,^{});
}
- (void)trim {
    if(_closed)return;
    _backing.clear();
    if(_renderer)_renderer->trim();
    if(_peerRenderer)_peerRenderer->trim();
    _browser->images.trimIdle();
}

- (void)placeSurfaces {
#if defined(__arm64__)
    _previewInFlight.reset();
#endif
    auto& b=*_browser;
    if(b.split() && _renderer && !_peerSurface){
        try {
            _peerRenderer=std::make_unique<alpha::Renderer>(_surface.device);
            _peerSurface=[self makeSurface:_surface.device];
        }catch(const std::exception& e){NSLog(@"Comparison: %s",e.what());}
    }
    auto frame=b.split()?_layout.pane(b.activeLeft()):_layout.canvas;
    auto& v=b.view;
    v.w=frame.size.width;v.h=frame.size.height;
    v.scale=self.window?self.window.backingScaleFactor:1;
    v.surfaceInset=b.split()?ui::paneInset:0;
    v.peerWidth=b.split()?NSWidth(_layout.pane(!b.activeLeft())):0;
    _surface.frame=frame;
    _surface.hidden=!_frame || !_renderer || b.inGrid();
    if(b.split())_peerSurface.frame=_layout.pane(!b.activeLeft());
    else _peerSurface.hidden=YES;
}
- (void)arrange {
    if(!_browser || !_controls || _closed)return;
    [self updateButtons];
    [self placeSurfaces];
    _surface.needsDisplay=YES;_peerSurface.needsDisplay=YES;
    self.needsDisplay=YES;
}
- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
#if defined(__arm64__)
    auto center=NSNotificationCenter.defaultCenter;
    [center removeObserver:self name:NSWindowDidChangeOcclusionStateNotification object:nil];
    if(self.window && !_closed)[center addObserver:self selector:@selector(previewVisibilityChanged:)
        name:NSWindowDidChangeOcclusionStateNotification object:self.window];
    _previewInFlight.reset();
#endif
    [self arrange];
}
- (void)viewDidChangeBackingProperties {[super viewDidChangeBackingProperties];[self arrange];}
- (void)setFrameSize:(NSSize)size {[super setFrameSize:size];[self arrange];}
#if defined(__arm64__)
- (void)previewVisibilityChanged:(NSNotification*)note {
    // Discard the receipt so that AppKit's own exposure repaint always
    // goes through. Don't also enqueue another draw on initial exposure.
    _previewInFlight.reset();
}
#endif
- (void)mtkView:(MTKView*)view drawableSizeWillChange:(CGSize)size {
#if defined(__arm64__)
    if(view==_surface)_previewInFlight.reset();
#endif
    view.needsDisplay=YES;
}
- (c2::Box)drawableRect:(BOOL)peer {
    auto v=peer?_browser->otherView():_browser->view;
    auto r=v.rect();
    return {float(r.x*v.scale),float(r.y*v.scale),float(r.w*v.scale),float(r.h*v.scale)};
}
- (void)renderSurface:(MTKView*)view {
    if(_closed || !_desktop || _browser->inGrid())return;
    bool peer=view==_peerSurface;
    auto& renderer=peer?_peerRenderer:_renderer;
    auto& frame=peer?_peerFrame:_frame;
    if(!renderer || !frame || (peer && !_browser->split()))return;
#ifdef ALPHA_TRACE
    probe::stage.updates=_backingVersion;
    probe::stage.copies=probe::fallback;
    probe::stage.deferred=probe::deferred;
    probe::stage.resumed=probe::resumed;
    probe::stage.coalesced=probe::coalesced;
    probe::stage.prioritized=probe::prioritized;
    probe::stage.confirmed=probe::confirmed;
    probe::stage.signals=probe::signals;
    probe::stage.listening=probe::listening;
    probe::stage.signaled=probe::signaled;
    probe::stage.followed=probe::followed;
    probe::stage.immediate=probe::immediate;
    if(!peer && probe::retry.ticket==_presented+1){
        probe::stage.busy=probe::retry.busy;
        probe::stage.dispatch=probe::retry.dispatch;
        probe::stage.wakeGpu=probe::retry.wakeGpu;
        probe::stage.wakeLag=probe::retry.wakeLag;
    }
    probe::stage.submitted=probe::issued;
    probe::stage.finished=probe::completed.load();
#endif
    auto bounds=[self drawableRect:peer];
    auto grade=_desktop->m.grade(peer);
    bool signalSingle=true;
#if defined(__arm64__)
    std::optional<alpha::PreviewStamp> stamp;
    if(!peer && !_browser->split() && frame->quality==Quality::Fast){
        // A manual preview and AppKit's pending display can refer to exactly
        // the same image. Do not spend a second slot on that pending preview.
        // The first draw after scan completion must still be submitted.
        if(!_scanning){
            auto size=view.drawableSize;
            stamp=alpha::PreviewStamp{frame->serial,grade?grade->serial:0,
                size.width,size.height,bounds.x,bounds.y,bounds.w,bounds.h};
            if(_previewInFlight && renderer->pending(*_previewInFlight,*stamp)){
#ifdef ALPHA_TRACE
                ++probe::coalesced;
#endif
                return;
            }
            // A manual pass may have completed before AppKit services its
            // dirty view. Consume just one such repeat, only on the same
            // visible surface and only after the driver reported success.
            if(_previewInFlight && Clock::now()<_repeatUntil &&
               !view.inLiveResize && !view.hidden && !_snapshot &&
               (self.window.occlusionState & NSWindowOcclusionStateVisible) &&
               renderer->takeDuplicate(*_previewInFlight,*stamp)){
#ifdef ALPHA_TRACE
                ++probe::confirmed;
#endif
                return;
            }
        }
        // An upload uses a free texture, never a drawable. Overlap it with
        // the previous commands. They can finish before we need a wake-up.
        renderer->stage(frame,bounds);
#ifdef ALPHA_TRACE
        auto requested=Clock::now();
#endif
        // Keep one slot for the compositor until a pass reports progress.
        if(renderer->deferIfBusy(_presented)){
            _paintOrder.blocked(_presented+1);
#ifdef ALPHA_PERF
            onDeferredPreview();
#endif
#ifdef ALPHA_TRACE
            ++probe::deferred;
            probe::retry.request(_presented+1,requested);
#endif
            return;
        }
    }
    if(stamp && _navigation.active())signalSingle=_paintOrder.starting(Clock::now());
#endif
    auto drawable=view.currentDrawable;
    PROBE_TIME(drawable);
#ifdef ALPHA_TRACE
    probe::stage.after=probe::completed.load();
#endif
    if(!drawable){
#if defined(__arm64__)
        if(stamp && !view.hidden && (self.window.occlusionState & NSWindowOcclusionStateVisible))
            view.needsDisplay=YES;
#endif
        return;
    }
    if(!renderer->draw(frame,bounds,drawable.texture,drawable,grade,signalSingle)){
        renderer.reset();view.hidden=YES;
        if(peer)_peerFallback=image(frame,_desktop->m.grade(true));else _fallback=image(frame,_desktop->m.grade());
        self.needsDisplay=YES;
    }else if(peer)++_peerPresented;
    else {
        ++_presented;
#if defined(__arm64__)
        if(stamp && (drawable.texture.width!=stamp->width || drawable.texture.height!=stamp->height))
            stamp.reset();
        _previewInFlight=stamp;
        _repeatUntil=stamp && !view.inLiveResize && !view.hidden &&
            (self.window.occlusionState & NSWindowOcclusionStateVisible)?
            Clock::now()+100ms:Clock::time_point{};
        if(_detailTimer && frame->quality==Quality::Fast &&
           _detailDeadline.preview(_generation,Clock::now()))[self serviceDetailTimer];
#endif
#ifdef ALPHA_PERF
        onSubmit(self.window,*_browser,_scanning,_frame);
#endif
    }
}
- (void)drawInMTKView:(MTKView*)view {
    // AppKit can service more than one surface before its next outer
    // autorelease pool. Drop the per-draw command objects at delegate exit.
    @autoreleasepool { [self renderSurface:view]; }
}
#if defined(__arm64__)
- (void)servicePreview:(NSUInteger)version retry:(BOOL)retry {
    [self flushPreview:version retry:retry];
    // A newer selection, changed mode or busy drawable can invalidate
    // a queued photo. Always return the deferred paint to AppKit.
    if(!_closed && _paintOrder.restore())self.needsDisplay=YES;
}
- (void)flushPreview:(NSUInteger)version retry:(BOOL)retry {
    if(_closed || _presented!=version || !self.window || !_renderer || !_frame ||
       _frame->quality!=Quality::Fast || _surface.hidden || _browser->inGrid() || _browser->split())return;
    // One command in flight leaves a slot for the next photo. Never wait
    // for an idle GPU or an unrelated window-wide AppKit display pass.
    @autoreleasepool {
#ifdef ALPHA_TRACE
        if(retry)++probe::resumed;
#endif
#ifdef ALPHA_PERF
        if(retry)onPreviewWake();
#endif
        // After a full pair, the command can finish before WindowServer
        // recycles its drawable. Keep this dirty until the next layer pass.
        // An idle queue or one completed command need no such delay.
        const auto now=Clock::now();
        const bool moving=_presented && !_scanning && _navigation.active();
        if(_paintOrder.useLayer(now,moving,version+1)){
            _surface.needsDisplay=YES;
            return;
        }
        if(retry && moving && !_paintOrder.starting(now)){
            // A supplemental wake consumes the existing dirty layer.
            // Do not force MTKView to draw and leave a duplicate pending.
            [_surface.layer displayIfNeeded];
            return;
        }
        // Give the first previews and recovery outside navigation a turn.
        if(retry || (_drawDirect && !_scanning && !_surface.inLiveResize &&
                     (self.window.occlusionState & NSWindowOcclusionStateVisible))){
            [_surface draw];
        }else{
            if(_drawDirect)_surface.needsDisplay=YES;
            // AppKit can draw the dirty layer even with one active command.
            // Also give that command's completion a chance to drive it. A
            // regular submission first cancels this optional notification.
#ifdef ALPHA_TRACE
            auto requested=Clock::now();
#endif
            // Once navigation is steady, consume the pending layer now.
            // A lone pass leaves space. A full pair registers its own retry.
            if(!moving && !_drawDirect && _renderer->followIfBusy(version)){
#ifdef ALPHA_TRACE
                ++probe::followed;
                probe::retry.request(version+1,requested);
#endif
                return;
            }
            [_surface.layer displayIfNeeded];
        }
    }
}
#endif
- (void)setPhoto:(FramePtr)frame {
    if(_frame==frame)return;
#if defined(__arm64__)
    _previewInFlight.reset();
#endif
    _frame=std::move(frame);
    _desktop->m.frame=_frame;
    _fallback=_renderer?nil:image(_frame,_desktop->m.grade());
    _surface.hidden=!_frame || !_renderer || _browser->inGrid();
    if(!_frame && _renderer)_renderer->clear();
#if defined(__arm64__)
    // Stamp one request for the latest ready preview. Keep the existing
    // layer refresh for steady navigation, including the first display.
    if(self.window && _renderer && _frame && _frame->quality==Quality::Fast &&
       !_browser->inGrid() && !_browser->split()){
        const auto now=Clock::now();
        const bool established=_presented && !_scanning;
        _drawDirect=established && _paintOrder.starting(now);
        if(!_drawDirect)_surface.needsDisplay=YES;
        _requestedDisplay=_presented;
        if(_drawPending)return;
        _drawPending=YES;
        __weak ARViewer* owner=self;
        dispatch_async(dispatch_get_main_queue(),^{
            ARViewer* v=owner;
            if(!v)return;
            v->_drawPending=NO;
            [v servicePreview:v->_requestedDisplay retry:NO];
        });
        return;
    }
#endif
    _surface.needsDisplay=YES;
}
- (void)syncStatus {
    auto& model=_desktop->m;
    model.notice=wideString(_notice);
    model.failure=wideString(_saveError);
    model.warning=wideString(_message);
    model.pending=_saving>=_progress?_saving-_progress:0;
    model.skipped=_skipped;
    model.metal=bool(_renderer) && (!model.split() || bool(_peerRenderer));
    model.state.searching=_controls->search.currentEditor!=nil;
}
- (void)updateButtons {
    if(_closed)return;
    auto& b=*_browser;
    auto& ui=*_desktop;
    auto& model=ui.m;
    model.frame=_frame;model.otherFrame=_peerFrame;
    model.issue=wideString(_problem);model.otherIssue=wideString(_peerProblem);
    model.fullScreen=bool(self.window.styleMask&NSWindowStyleMaskFullScreen);
    model.inspecting=_beforeFocus.has_value();
    model.scanning=_scanning;
    [self syncStatus];
    ui.arrange(float(NSWidth(self.bounds)),float(NSHeight(self.bounds)),_sidebar,_film,_filterBar);
    auto old=_layout.canvas;
    _layout.apply(ui.layout,b.slots());
    if(!NSEqualRects(old,_layout.canvas))[self placeSurfaces];
#if defined(__arm64__)
    // Keep the viewport and visible filmstrip range up to date for decoding.
    // Do not bind AppKit targets to transient selections that will be
    // replaced before the caller returns to the event loop.
    // A pending launch URL replaces the welcome targets even when the
    // window has just attached. Bind once to the actual opening state.
    if(_attachingOpening || _opening)return;
#endif
    ui.measure();

    // Give native controls exactly the hit regions used by the shared paint
    // code. Do not churn the view hierarchy on each selection or thumbnail.
    std::array<bool,ToolCount> tools{};
    std::array<bool,ControlCount> marks{};
    NSMutableSet<NSNumber*>* present=[NSMutableSet set];
    auto bind=[&](ARButton* a,const desktop::Hit& h){
        auto r=rect(h.box);
        if(!NSEqualRects(a.frame,r))a.frame=r;
        if(a.hidden)a.hidden=NO;
        if(a.enabled!=h.enabled)a.enabled=h.enabled;
        a.command=h.action.id;
        if(a.command!=Cmd::Compare)a.argument=h.action.value;
        if(!h.tip.empty()){
            auto tip=string(h.tip);
            switch(a.command){
            case Cmd::Area:tip=@"此 macOS 预览版暂未提供裁切";break;
            case Cmd::Survey:tip=@"此 macOS 预览版暂未提供多图筛选，可按 C 比较两张照片";break;
            case Cmd::HistScope:tip=h.action.value?@"局部直方图需配合裁切选框":@"计算单张预览的完整直方图";break;
            case Cmd::Compare:tip=@"按住查看未套用效果的原始预览";break;
            case Cmd::LoadCube:if(!model.state.custom)tip=@"加载 sRGB 三维查找表   ⌥⌘U";break;
            case Cmd::Lock:tip=@"防误标   ⌥⌘L";break;
            case Cmd::OpenFolder:tip=@"打开文件夹   ⌘O";break;
            case Cmd::OpenFile:tip=@"打开照片   ⇧⌘O";break;
            default:break;
            }
            if(![a.toolTip isEqualToString:tip]){
                a.toolTip=tip;
                [a setAccessibilityLabel:tip];
            }
        }
    };
    bool searchVisible=false;
    for(const auto& h:ui.hits()){
        auto c=h.action.id;
        if(!h.box.valid() || c==Cmd::None || c==Cmd::Select || c==Cmd::SwitchSide)continue;
        // A locked inspector has a non-clickable help region over its rows.
        if(c==Cmd::Lock && !h.enabled)continue;
        if(c==Cmd::Search){
            auto r=rect(h.box);
            r.origin.x+=22;r.size.width-=b.filter().query.empty()?27:45;
            r.origin.y+=3;r.size.height=18;
            if(!NSEqualRects(_controls->search.frame,r))_controls->search.frame=r;
            auto label=NSWidth(r)<105?@"搜索":@"文件名 / 镜头…";
            if(![_controls->search.placeholderString isEqualToString:label])_controls->search.placeholderString=label;
            searchVisible=true;continue;
        }
        int t=toolIndex(c),i=reviewIndex(h.action);
        if(t>=0 && !tools[t]){
            tools[t]=true;bind(_buttons[t],h);continue;
        }
        if(i>=0 && !marks[i] && !((c==Cmd::ResetFilter || c==Cmd::Stop) && h.box.y<ui.layout.filters.y)){
            marks[i]=true;bind(_controls->buttons[i],h);continue;
        }
        // An action can occur twice, e.g. the inspector heading and plot,
        // or the welcome card and header. Keep both accessible.
        int k=int(c)*256+h.action.value+16;
        while([present containsObject:@(k)])k+=65536;
        [present addObject:@(k)];
        auto a=_actions[@(k)];
        if(!a){
            a=[[ARButton alloc] initWithFrame:NSZeroRect];
            a.bordered=NO;a.target=self;a.action=@selector(performDesktop:);
            a.focusRingType=NSFocusRingTypeExterior;
            _actions[@(k)]=a;[self addSubview:a];
        }
        if(c==Cmd::ResetFilter && h.tip.empty())a.toolTip=@"清除筛选";
        if(c==Cmd::OpenFolder || c==Cmd::OpenFile)a.toolTip=c==Cmd::OpenFolder?@"打开文件夹":@"打开文件";
        if(h.tip.empty())[a setAccessibilityLabel:a.toolTip];
        bind(a,h);
    }
    for(NSNumber* key in _actions){
        if(![present containsObject:key] && !_actions[key].hidden)_actions[key].hidden=YES;
    }
    for(int t=0;t<ToolCount;t++)if(!tools[t] && !_buttons[t].hidden)_buttons[t].hidden=YES;
    for(int i=0;i<ControlCount;i++)if(!marks[i] && !_controls->buttons[i].hidden)_controls->buttons[i].hidden=YES;
    if(_controls->search.hidden==searchVisible)_controls->search.hidden=!searchVisible;
    _buttons[ShowOriginal].active=model.raw() && !b.showingJpeg();
    _buttons[ShowJpeg].active=b.showingJpeg();
    [_controls sync:b busy:_scanning || (!_frame && !b.batch())];
    for(bool peer:{false,true}){
        auto focus=peer?_peerFocusLayer:_focusLayer;
        bool visible=!b.inGrid() && (!peer || b.split()) && model.state.focus &&
                     (peer?_peerFrame:_frame) && model.focus(peer);
        if(visible){
            auto area=b.split()?_layout.pane(peer?!b.activeLeft():b.activeLeft()):_layout.canvas;
            if(!NSEqualRects(focus.frame,area))focus.frame=area;
            focus.needsDisplay=YES;
        }
        if(focus.hidden==visible)focus.hidden=!visible;
    }
    [self updateColor];
}
- (void)updateColor {
    auto& model=_desktop->m;
    auto grade=model.grade();
    auto peerGrade=model.grade(true);
    uint64_t serial=grade?grade->serial:0,peerSerial=peerGrade?peerGrade->serial:0;
    if(_lastGrade!=serial){
        _lastGrade=serial;_surface.needsDisplay=YES;
        if(!_renderer)_fallback=image(_frame,grade);
    }
    if(_peerGrade!=peerSerial){
        _peerGrade=peerSerial;_peerSurface.needsDisplay=YES;
        if(!_peerRenderer)_peerFallback=image(_peerFrame,peerGrade);
    }
    if(!_frame){_histogram={};_histogramFrame=_histogramGrade=0;++_histogramRequest;return;}
    if(_histogramFrame==_frame->serial && _histogramGrade==serial)return;
    _histogramFrame=_frame->serial;_histogramGrade=serial;
    auto hit=_recentHistograms.find(_frame->serial);
    if(!grade && hit!=_recentHistograms.end())_histogram=hit->second;
    else{
        // Bound work to roughly 65k pixels. The release plot labels samples
        // separately from a full-frame readback.
        int step=std::max(1,int(std::ceil(std::sqrt(double(_frame->w)*_frame->h/65536.))));
        _histogram=analyzeCPU(*_frame,{},grade,step);
        if(!grade){
            if(_recentHistograms.size()>=128)_recentHistograms.clear();
            _recentHistograms.emplace(_frame->serial,_histogram);
        }
    }
    auto request=++_histogramRequest;
    if(_histogram.sampled && !_browser->inGrid()){
        // Don't retain a RAW frame for every key repeat. Only the settled
        // selection is allowed to start the full-resolution pass.
        __weak ARViewer* weak=self;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,350*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
            ARViewer* viewer=weak;
            if(viewer && !viewer->_closed && request==viewer->_histogramRequest)[viewer fullHistogram];
        });
    }
}
#if defined(__arm64__)
- (void)refreshPreviewDesktop {
    if(_navigation.active() && _renderer && _frame && _frame->quality==Quality::Fast &&
       _browser->view.zoom<=0 && !_browser->wantsRaw() && !_problem.length &&
       !_browser->split() && !_browser->inGrid() && !_scanning && !self.inLiveResize &&
       !_snapshot && !_peerSnapshot && self.layer.contents && !_surface.hidden &&
       (self.window.occlusionState & NSWindowOcclusionStateVisible)){
        auto now=Clock::now();
        auto delay=_desktopRefresh.request(now,_paintOrder.starting(now)?0:_generation);
        if(delay<0)return;
        if(delay>0){
            __weak ARViewer* weak=self;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,delay),dispatch_get_main_queue(),^{
                ARViewer* v=weak;
                if(v && !v->_closed && v->_desktopRefresh.fire())v.needsDisplay=YES;
            });
            return;
        }
    }
    self.needsDisplay=YES;
}
#endif
- (void)decodeReady {
    if(_closed || !_desktop)return;
    auto& b=*_browser;
    auto result=b.visible();
    if(result.frame!=_frame || !result.error.empty() || _problem.length || b.split()){
        [self updatePhoto];
        return;
    }
    // A prefetch that affects neither the selected frame nor a visible
    // thumbnail needs no AppKit work. For missing thumbnails keep the same
    // unified full-view invalidation as a normal photo change, without
    // rebinding the toolbar or the sidebar to identical data.
    if(_desktop->m.thumbnailReady()){
#if defined(__arm64__)
        [self refreshPreviewDesktop];
#else
        self.needsDisplay=YES;
#endif
    }
}
- (void)updatePhoto {
    if(_closed)return;
    auto result=_browser->visible();
    [self setPhoto:result.frame];
    _problem=string(result.error);
    if(_browser->split() || _peerFrame){
        auto peer=_browser->visible(true);
        _peerProblem=string(peer.error);
        if(_peerFrame!=peer.frame){
            _peerFrame=peer.frame;
            _desktop->m.otherFrame=_peerFrame;
            _peerFallback=_peerRenderer?nil:image(_peerFrame,_desktop->m.grade(true));
            _peerSurface.hidden=!_peerFrame || !_peerRenderer;
            if(!_peerFrame && _peerRenderer)_peerRenderer->clear();
            _peerSurface.needsDisplay=YES;
        }
    }
    [self updateButtons];
#if defined(__arm64__)
    [self refreshPreviewDesktop];
#else
    self.needsDisplay=YES;
#endif
}
#if defined(__arm64__)
- (void)serviceDetailTimer {
    if(_closed || !_detailTimer)return;
    auto remaining=_detailDeadline.next(_generation,Clock::now());
    if(remaining<=0)_navigation.finish();
    if(remaining<0)return;
    if(remaining){
        dispatch_source_set_timer(_detailTimer,dispatch_time(DISPATCH_TIME_NOW,remaining*NSEC_PER_MSEC),
                                  DISPATCH_TIME_FOREVER,NSEC_PER_MSEC);
        return;
    }
    _browser->detail(true);
    [self decodeReady];
}
#endif
- (void)changed {
    _beforeFocus.reset();
    if(_pan){_pan=NO;[NSCursor.arrowCursor set];}
    auto token=++_generation;
#if defined(__arm64__)
    if(_browser->inGrid() || _browser->split() || !_renderer)_navigation.finish();
#endif
    if(_browser->split())[self placeSurfaces];
    if(_browser->inGrid()){[self updatePhoto];return;}
    // Don't start full-resolution jobs for the selection and its neighbours
    // while opening a roll or stepping rapidly through it. Explicit zoom and
    // pinned views still request detail immediately.
    auto now=Clock::now();
    auto delay=(_scanning || now-_lastSelection<150ms) ? 180 : 70;
    _lastSelection=now;
    [self updatePhoto];
    __weak ARViewer* weak=self;
#if defined(__arm64__)
    if(_detailTimer){
        // Time spent waiting for the fast frame is not idle viewing time.
        // Leave explicit zoom, comparison and manual development unchanged.
        bool pending=_renderer && !_browser->split() && _browser->current() &&
            _browser->view.zoom<=0 && !_browser->wantsRaw() && !_problem.length &&
            (!_frame || (_frame->quality==Quality::Fast && !_previewInFlight));
        _detailDeadline.select(token,Clock::now(),delay,pending);
        [self serviceDetailTimer];
    }else
#endif
    {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,delay*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
            ARViewer* viewer=weak;
            if(!viewer || viewer->_closed || token!=viewer->_generation)return;
            viewer->_browser->detail(true);
            [viewer decodeReady];
        });
    }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,8*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        ARViewer* viewer=weak;
        if(viewer && viewer->_generation==token)[viewer trim];
    });
}
- (void)showIndex:(int)pos {
    if(_browser->navigate(pos))[self changed];
}
- (void)acceptBatch:(std::shared_ptr<Scan>)batch last:(BOOL)last {
    _skipped+=batch->errors;
    if(!batch->problem.empty() && !_message.length)_message=string(c2::wide(batch->problem));
    auto previous=_browser->current();
    for(auto& [photo,entry]:batch->records)_browser->load(photo,std::move(entry));
    _browser->append(std::move(batch->photos));
    if(last){
        _scanning=NO;
        _browser->finishScan(!_url.hasDirectoryPath && isJpeg(fs::path(_url.fileSystemRepresentation)));
        if(_browser->total()){
            auto& model=_desktop->m;
            std::erase_if(model.recent,[&](auto& r){return r.path==model.currentFolder();});
            model.recent.insert(model.recent.begin(),{model.currentFolder()});
            if(model.recent.size()>10)model.recent.pop_back();
        }
        [self arrange];
#ifdef ALPHA_PERF
        _surface.needsDisplay=YES;
#endif
        if(!_browser->total() && !_message.length)_message=@"文件夹中没有可浏览的 RAW 或 JPEG";
    }
    if(previous!=_browser->current())[self changed];
    else [self updatePhoto];
}
- (void)openURL:(NSURL*)url {[self openURL:url refresh:NO];}
- (void)openURL:(NSURL*)url refresh:(BOOL)refresh {
    if(!url.isFileURL || _closed || ![self mayLeave])return;
#if defined(__arm64__)
    _navigation.finish();
#endif
    if(!refresh){_controls->search.stringValue=@"";_desktop->scroll(-10000);}
    _notice=nil;self.toolTip=nil;++_noticeVersion;
    _url=url.URLByStandardizingPath;
    auto path=fs::path(_url.fileSystemRepresentation);
    auto opening=std::move(_opening);
    if(refresh || _openingPath!=path)opening.reset();
    _openingPath.clear();
    if(!opening){
        if(_cancel)*_cancel=true;
        _cancel=std::make_shared<std::atomic_bool>(false);
    }
    _scanning=YES;_skipped=0;_message=nil;_beforeFocus.reset();
    if(_pan){_pan=NO;[NSCursor.arrowCursor set];}
    _scroll=0;
    ++_generation;
    // Resetting a fresh browser would cancel the in-flight seed decode.
    if(!opening)_browser->reset(refresh);
#if defined(__arm64__)
    _attachingOpening=bool(opening);
#endif
    _dragGrid=NO;[self arrange];
    _recentHistograms.clear();
    auto& model=_desktop->m;
    ++_lutRequest;
    model.interrupted=false;
    model.browse.location=_url.hasDirectoryPath?path:path.parent_path();
    if(!refresh && model.state.hasGrade())model.changeGrade(0,0);
    [self updatePhoto];
    [self.window makeFirstResponder:self];
    if(!opening){[self scanPath:path];return;}

    // Attach only after the control tree and the window are complete.
    // Drain the ready prefix without waiting for a read or a decoder.
    auto ready=opening->attach([](dispatch_block_t update){
        dispatch_async(dispatch_get_main_queue(),update);
    });
    for(auto update:ready)update();
#if defined(__arm64__)
    _attachingOpening=NO;
    // Includes an empty prefix. Later batches use normal immediate binding.
    [self updateButtons];
#endif
    if(!_presented && _frame && _renderer && !_surface.hidden && self.window && !_browser->inGrid()){
        // The first preview is ready before AppKit has serviced any display request.
        [_surface draw];
    }
}
- (void)scanPath:(fs::path)path {
    auto cancel=_cancel;
    auto opening=_opening;
    std::weak_ptr<Browser> browser=_browser;
    __weak ARViewer* weak=self;
    dispatch_async(_scanner,^{
        @autoreleasepool {
            bool seed=true;
            auto publish=[weak,cancel,opening,browser,&seed](Scan&& batch,bool last){
                if(*cancel)return;
                // The scan already inspected the requested photo. The same
                // cache and workers serve this request and subsequent demand.
                if(opening && seed && !batch.photos.empty()){
                    if(auto owner=browser.lock())owner->images.prefetch(batch.photos.front());
                }
                seed=false;
                auto snapshot=std::make_shared<Scan>(std::move(batch));
                auto guard=cancel;
                __weak ARViewer* recipient=weak;
                dispatch_block_t update=^{
                    if(!*guard)[recipient acceptBatch:snapshot last:last];
                };
                if(!opening || !opening->hold(update))dispatch_async(dispatch_get_main_queue(),update);
            };
            try {scan(path,cancel,publish);}
            catch(const std::exception& e){publish({{},0,e.what()},true);}
        }
    });
}
- (void)choose:(id)sender {
    BOOL folder=[sender tag]!=File;
    auto panel=[NSOpenPanel openPanel];
    panel.canChooseFiles=!folder;panel.canChooseDirectories=folder;
    panel.allowsMultipleSelection=NO;
    panel.message=folder?@"选择要浏览的照片文件夹":@"打开 RAW 或 JPEG，并浏览同一文件夹中的照片";
    if(!folder){
        auto types=[NSMutableArray arrayWithObjects:UTTypeJPEG,UTTypeRAWImage,nil];
        for(auto suffix:rawExtensions){
            auto type=[UTType typeWithFilenameExtension:string(suffix.substr(1))];
            if(type)[types addObject:type];
        }
        panel.allowedContentTypes=types;
    }
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse result){
        if(result==NSModalResponseOK)[self openURL:panel.URL];
    }];
}
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info {
    return [info.draggingPasteboard canReadObjectForClasses:@[NSURL.class] options:@{NSPasteboardURLReadingFileURLsOnlyKey:@YES}]?NSDragOperationCopy:NSDragOperationNone;
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)info {
    NSArray* urls=[info.draggingPasteboard readObjectsForClasses:@[NSURL.class] options:@{NSPasteboardURLReadingFileURLsOnlyKey:@YES}];
    if(urls.count!=1)return NO;
    [self openURL:urls.firstObject];return YES;
}


// Keep the native Intel drawing path. On Apple Silicon, drawing the
// desktop into the window graphics context competes with the first Metal
// submissions. Publish the same artwork as a ready-to-composite bitmap.
- (BOOL)wantsUpdateLayer {
#if defined(__arm64__)
    return YES;
#else
    return NO;
#endif
}
- (void)updateLayer {
    if(!self.wantsUpdateLayer){[super updateLayer];return;}
    auto bounds=self.bounds;
    if(_closed || !_desktop || NSIsEmptyRect(bounds))return;
#if defined(__arm64__)
    // Never enter a child MTKView's draw from a parent layer update. A
    // pending main-queue callback can give the photo one turn of priority.
    bool starting=_drawPending && _drawDirect && _requestedDisplay==_presented;
    bool ready=_presented && _renderer && (starting || _renderer->resumeReady(_presented)) &&
        _frame && _frame->quality==Quality::Fast && !_surface.hidden &&
        !_scanning && !_browser->inGrid() && !_browser->split() && !self.inLiveResize &&
        !_snapshot && !_peerSnapshot && self.layer.contents &&
        (self.window.occlusionState & NSWindowOcclusionStateVisible);
    if(_paintOrder.yieldToPhoto(ready)){
#ifdef ALPHA_TRACE
        ++probe::prioritized;
#endif
        return;
    }
    auto paintStart=Clock::now();
#endif
    auto scale=self.window?self.window.backingScaleFactor:self.layer.contentsScale;
    if(!_backing.update(self.layer,bounds.size,scale,^{[self drawDesktop:bounds];})){
        NSLog(@"Window redraw failed at %.0f x %.0f",NSWidth(bounds),NSHeight(bounds));
        return;
    }
    ++_backingVersion;
#if defined(__arm64__)
    _desktopRefresh.painted(paintStart,int(self.window.screen.maximumFramesPerSecond));
#endif
#ifdef ALPHA_TRACE
    id content=self.layer.contents;
    if(content && CFGetTypeID((__bridge CFTypeRef)content)==CGImageGetTypeID())++probe::fallback;
#endif
}
- (void)drawRect:(NSRect)dirty {[self drawDesktop:dirty];}
- (void)drawDesktop:(NSRect)dirty {
    fill(self.bounds,desktop::theme::canvas);
    if(!_desktop || _closed)return;
    auto& b=*_browser;
    const auto& l=_layout;
    if(!b.inGrid() && b.current() && NSIntersectsRect(dirty,l.canvas)){
        for(bool peer:{false,true}){
            if(peer && !b.split())break;
            auto area=b.split()?l.pane(peer?!b.activeLeft():b.activeLeft()):l.canvas;
            auto vp=peer?b.otherView():b.view;
            auto snapshot=peer?_peerSnapshot:_snapshot;
            auto fallback=peer?_peerFallback:_fallback;
            [NSGraphicsContext saveGraphicsState];NSRectClip(area);
            if(snapshot)[snapshot drawInRect:area fromRect:NSZeroRect operation:NSCompositingOperationCopy
                fraction:1 respectFlipped:YES hints:nil];
            else if(fallback){
                auto r=vp.rect();
                [fallback drawInRect:rect(NSMinX(area)+r.x,NSMinY(area)+r.y,r.w,r.h) fromRect:NSZeroRect
                    operation:NSCompositingOperationCopy fraction:1 respectFlipped:YES hints:nil];
            }else if(!b.split() && !_frame){
                text(_problem.length?_problem:@"正在加载预览…",NSInsetRect(area,12,0),13,
                     _problem.length?desktop::theme::amber:desktop::theme::mid,NSTextAlignmentCenter);
            }
            [NSGraphicsContext restoreGraphicsState];
        }
    }
    [self syncStatus];
    auto point=_checking?NSMakePoint(-1,-1):[self convertPoint:self.window.mouseLocationOutsideOfEventStream fromView:nil];
    _desktop->pointer(point.x,point.y,!_checking && (NSEvent.pressedMouseButtons&1));
    _desktop->setDragging(_dragGrid);
    ui::Painter painter;
    _desktop->draw(painter,&_histogram,box(dirty));
}

- (void)zoomChanged {
    if(_browser->inGrid())return;
    _browser->detail(true);
    if(_browser->split()){
        [self updatePhoto];_surface.needsDisplay=YES;_peerSurface.needsDisplay=YES;
        return;
    }
    auto result=_browser->visible();
    if(result.frame!=_frame || !result.error.empty() || _problem.length)[self updatePhoto];
    else {
        [self updateButtons];
        [self setNeedsDisplayInRect:_layout.header];
        [self setNeedsDisplayInRect:_layout.tools];
        [self setNeedsDisplayInRect:_layout.footer];
        if(!_renderer)[self setNeedsDisplayInRect:_layout.canvas];
    }
    _surface.needsDisplay=YES;
}
- (void)changeMode:(alpha::Mode)mode {
    if(!_browser->mode(mode))return;
    _scroll=_magnification=0;_dragGrid=NO;
    [self arrange];
    [self changed];
}
- (void)moveTo:(int)target direction:(int)direction extend:(BOOL)extend repeat:(BOOL)repeat {
    auto& b=*_browser;
    auto next=b.stepTo(target,direction);
    if(extend && !b.split() && next>=0){
        b.pick(alpha::Pick::Extend,next);
        [self changed];
    }else if(b.navigate(next,repeat)){
#if defined(__arm64__)
        if(!b.inGrid() && !b.split()){
            _paintOrder.step(Clock::now());
            if(_renderer && _detailTimer)_navigation.start();
        }
#endif
        [self changed];
    }
}
- (void)step:(int)steps {
    [self moveTo:_browser->index()+steps direction:steps extend:NO repeat:NO];
}
- (void)stopScan {
    if(!_scanning)return;
    if(_cancel)*_cancel=true;
    _scanning=NO;_desktop->m.interrupted=true;
    _browser->finishScan();[self changed];[self arrange];
    [self notify:@"扫描已停止"];
}
- (void)recentFolder:(NSMenuItem*)sender {
    auto& recent=_desktop->m.recent;
    if(sender.tag<0 || size_t(sender.tag)>=recent.size())return;
    auto& path=recent[sender.tag].path;
    [self openURL:[NSURL fileURLWithFileSystemRepresentation:path.c_str() isDirectory:YES relativeToURL:nil]];
}
- (void)invokeTool:(NSMenuItem*)sender {[self use:Tool(sender.tag)];}
- (void)showCommands:(ARButton*)button {
    auto menu=[NSMenu new];menu.autoenablesItems=NO;
    auto& b=*_browser;
    auto add=[&](NSString* title,SEL target,int tag,bool enabled=true,bool checked=false){
        auto entry=[menu addItemWithTitle:title action:target keyEquivalent:@""];
        entry.target=self;entry.tag=tag;entry.enabled=enabled;
        entry.state=checked?NSControlStateValueOn:NSControlStateValueOff;
    };
    auto page=button.command;
    if(page==Cmd::MarkScope){
        if(!b.inGrid() && !b.split()){
            add(@"仅修改当前照片",@selector(performReview:),OnlyThis,!b.locked,!b.batch());
            add(@"标记全部所选",@selector(performReview:),Selected,!b.locked,b.batch());
        }
        add(@"仅保留主照片    ⇧⌘D",@selector(onlyCurrent:),0);
    }else{
        add(@"打开文件夹…    ⌘O",@selector(invokeTool:),Folder);
        add(@"打开照片…    ⇧⌘O",@selector(invokeTool:),File);
        if(page==Cmd::FolderMenu){
            if(!_desktop->m.recent.empty())[menu addItem:NSMenuItem.separatorItem];
            int i=0;
            for(auto& entry:_desktop->m.recent){
                add(string(pathText(entry.path)),@selector(recentFolder:),i++,true,entry.path==_desktop->m.currentFolder());
            }
        }else{
            add(@"重新扫描    F5",@selector(invokeTool:),Refresh,_url!=nil);
            [menu addItem:NSMenuItem.separatorItem];
            add(@"网格视图    G",@selector(invokeTool:),Grid,b.count(),b.inGrid());
            add(@"单张视图    E",@selector(invokeTool:),Single,b.count(),!b.inGrid()&&!b.split());
            add(@"双图对比    C",@selector(invokeTool:),Compare,b.count()>=2,b.split());
            add(@"保留缩放和位置    K",@selector(invokeTool:),Pin,b.count()&&!b.inGrid(),b.keepZoom);
            add(@"胶片带    F6",@selector(invokeTool:),Film,b.count() && NSHeight(self.bounds)>=610,_layout.slots>0);
            add(@"信息面板    F8",@selector(invokeTool:),Side,NSWidth(self.bounds)>=820,NSWidth(_layout.panel)>0);
            [menu addItem:NSMenuItem.separatorItem];
            add(@"筛选栏    \\",@selector(performReview:),FilterBar,true,_filterBar);
            add(b.paused()?@"恢复筛选    ⌘L":@"暂停筛选    ⌘L",@selector(performReview:),PauseFilters,
                b.filter().active()||b.paused());
            add(@"防误标    ⌥⌘L",@selector(performReview:),Protect,true,b.locked);
            add(@"快捷键与操作    F1",@selector(showHelp:),0);
        }
    }
    _desktop->menu(page);
    [self setNeedsDisplayInRect:button.frame];
    [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(NSMinX(button.frame),NSMaxY(button.frame)+2) inView:self];
    _desktop->menu(Cmd::None);
    [self setNeedsDisplayInRect:button.frame];
}
- (void)showHelp:(id)sender {
    auto alert=[NSAlert new];
    alert.messageText=@"快捷键与操作";
    alert.informativeText=@"⌘O 打开文件夹    ⇧⌘O 打开照片    F5 刷新\n"
        @"G 网格    E 单张    C 双图对比    F 全屏\n"
        @"← → 翻片    Z 切换 100%    K 锁定缩放\n"
        @"双击切换缩放，滚轮或捏合缩放，拖动平移\n"
        @"对比时 Tab 切换当前图，↓ 交换，↑ 提升候选图\n"
        @"J 查看焦点或切换网格样式    ⇧空格 切换同拍文件\n\n"
        @"P 留用    U 无旗标    X 排除    0–5 星级\n"
        @"6–9、V 颜色标签    ⌥⌘L 防误标\n"
        @"⌘F 搜索    ⌘L 暂停或恢复筛选    ⌘Z 后退    ⇧⌘Z 前进\n"
        @"F6 胶片带    F8 信息面板    \\ 筛选栏";
    [alert beginSheetModalForWindow:self.window completionHandler:nil];
}
- (void)onlyCurrent:(id)sender {
    _browser->pick(alpha::Pick::Only);
    [self changed];
}
- (void)applyGrade:(int)look preset:(int)preset lut:(const CubePtr&)lut name:(const std::wstring&)name {
    auto& b=*_browser;
    ++_lutRequest;
    _desktop->m.changeGrade(look,preset,lut,name);
    if(b.inGrid())[self changeMode:alpha::Mode::Single];
    if(look){
        if(b.showingJpeg())b.toggleCompanion();
        b.setRaw(true);
    }
    [self updatePhoto];
}
- (void)chooseCube {
    auto dialog=[NSOpenPanel openPanel];
    dialog.allowsMultipleSelection=NO;
    dialog.canChooseDirectories=NO;
    dialog.message=@"加载 sRGB 三维查找表，仅用于预览";
    auto type=[UTType typeWithFilenameExtension:@"cube"];
    if(type)dialog.allowedContentTypes=@[type];
    if([dialog runModal]!=NSModalResponseOK || !dialog.URL.isFileURL)return;
    auto path=fs::path(dialog.URL.fileSystemRepresentation);
    auto request=++_lutRequest;
    __weak ARViewer* weak=self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            CubePtr result;
            NSString* failure=nil;
            try{result=readLut(path);}catch(const std::exception& e){failure=string(c2::wide(e.what()));}
            dispatch_async(dispatch_get_main_queue(),^{
                ARViewer* viewer=weak;
                if(!viewer || viewer->_closed || viewer->_lutRequest!=request)return;
                if(failure){[viewer notify:failure];return;}
                auto& s=viewer->_desktop->m.state;
                [viewer applyGrade:s.look preset:s.preset lut:result name:pathText(path.filename())];
            });
        }
    });
}
- (void)performDesktop:(ARButton*)button {
    [self.window makeFirstResponder:self];
    auto& s=_desktop->m.state;
    auto& b=*_browser;
    auto arg=int(button.argument);
    switch(button.command){
    case Cmd::Menu:case Cmd::FolderMenu:case Cmd::MarkScope:[self showCommands:button];return;
    case Cmd::OpenFolder:[self use:Folder];return;
    case Cmd::OpenFile:[self use:File];return;
    case Cmd::Recent:{
        auto& recent=_desktop->m.recent;
        if(!recent.empty())[self openURL:[NSURL fileURLWithFileSystemRepresentation:recent.front().path.c_str()
            isDirectory:YES relativeToURL:nil]];
        return;
    }
    case Cmd::Help:[self showHelp:button];return;
    case Cmd::Stop:[self stopScan];return;
    case Cmd::ResetFilter:[self performReview:_controls->buttons[ResetFilters]];return;
    case Cmd::ClearSearch:_controls->search.stringValue=@"";[self searchSubmitted:_controls->search];return;
    case Cmd::StackClear:[self onlyCurrent:button];return;
    case Cmd::Focus:s.focus=!s.focus;[self updatePhoto];return;
    case Cmd::Hand:[self.window makeFirstResponder:self];return;
    case Cmd::Reveal:
        if(b.display())[NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:
            @[[NSURL fileURLWithFileSystemRepresentation:b.display()->path.c_str() isDirectory:NO relativeToURL:nil]]];
        return;
    case Cmd::HistChannel:_desktop->channel();[self setNeedsDisplayInRect:_layout.panel];return;
    case Cmd::HistScope:[self fullHistogram];return;
    case Cmd::Look:[self applyGrade:arg preset:s.preset lut:s.custom name:s.customName];return;
    case Cmd::Preset:[self applyGrade:s.look preset:arg lut:s.custom name:s.customName];return;
    case Cmd::LoadCube:[self chooseCube];return;
    case Cmd::ClearCube:[self applyGrade:s.look preset:s.preset lut:CubePtr{} name:std::wstring{}];return;
    case Cmd::ResetGrade:
        b.setRaw(false);
        [self applyGrade:0 preset:0 lut:CubePtr{} name:std::wstring{}];return;
    case Cmd::Compare:s.compare=arg!=0;[self updatePhoto];return;
    default:return;
    }
}
- (void)fullHistogram {
    if(!_frame || !_histogram.sampled || _browser->inGrid())return;
    // At most one background reader and one pending refresh, even when
    // a user repeatedly requests the histogram of a large graded frame.
    if(_histogramBusy){_histogramAgain=YES;return;}
    _histogramBusy=YES;
    auto picture=_frame;
    auto grade=_desktop->m.grade();
    uint64_t tone=_histogramGrade;
    __weak ARViewer* weak=self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        auto hist=analyzeCPU(*picture,{},grade);
        dispatch_async(dispatch_get_main_queue(),^{
            ARViewer* viewer=weak;
            if(!viewer || viewer->_closed)return;
            viewer->_histogramBusy=NO;
            if(viewer->_frame==picture && viewer->_histogramGrade==tone && !viewer->_browser->inGrid()){
                viewer->_histogram=hist;
                if(!tone){
                    auto& recent=viewer->_recentHistograms;
                    if(recent.size()>=128)recent.clear();
                    recent.insert_or_assign(picture->serial,hist);
                }
                [viewer setNeedsDisplayInRect:viewer->_layout.panel];
            }
            if(viewer->_histogramAgain){viewer->_histogramAgain=NO;[viewer fullHistogram];}
        });
    });
}
- (void)performTool:(id)sender {
    [self.window makeFirstResponder:self];
    auto& b=*_browser;
    auto& v=b.view;
    auto p=b.current();
    Tool t=Tool([sender tag]);
    if(t!=FocusTool)_beforeFocus.reset();
    switch(t){
        case Folder:case File:case Welcome:[self choose:sender];return;
        case Refresh:if(_scanning)[self stopScan];else if(_url)[self openURL:_url refresh:YES];return;
        case Side:_sidebar=!_sidebar;[self arrange];break;
        case ShowOriginal:case ShowJpeg:
            if(t==ShowJpeg && b.inGrid() && b.paired(p))[self changeMode:alpha::Mode::Single];
            if((t==ShowJpeg)!=b.showingJpeg() && b.toggleCompanion())[self changed];
            return;
        case Film:
            if(b.inGrid())_desktop->m.state.gridStrip=!_desktop->m.state.gridStrip;
            else _film=!_film;
            [self arrange];break;
        case Full:[self.window toggleFullScreen:nil];return;
        case Grid:[self changeMode:alpha::Mode::Grid];return;
        case Single:[self changeMode:alpha::Mode::Single];return;
        case Compare:[self changeMode:alpha::Mode::Pair];return;
        case Swap:b.swapSides();[self arrange];return;
        case Promote:b.promote();[self changed];return;
        case Details:
            if(b.grid.style!=2)_simpleGridStyle=b.grid.style;
            b.adjustGrid(0,b.grid.style==2?_simpleGridStyle:2);break;
        case Prev:[self step:-1];return;
        case Next:[self step:1];return;
        case Embedded:
            if(b.inGrid())[self changeMode:alpha::Mode::Single];
            if(_desktop->m.state.look){auto& s=_desktop->m.state;_desktop->m.changeGrade(0,s.preset,s.custom,s.customName);}
            if(b.showingJpeg())b.toggleCompanion();
            b.setRaw(false);if(b.wantsRaw())v.fit();b.detail(true);break;
        case Raw:
            if(b.inGrid())[self changeMode:alpha::Mode::Single];
            if(b.showingJpeg())b.toggleCompanion();
            if(p && p->meta.raw)b.setRaw(true);
            break;
        case Pin:b.keepZoom=!b.keepZoom;break;
        case Fit:v.fit();[self zoomChanged];return;
        case Actual:v.actual(v.w/2,v.h/2);[self zoomChanged];return;
        case Minus:case Plus:
            if(b.inGrid()){b.adjustGrid(t==Plus?1:-1);break;}
            v.magnify(v.w/2,v.h/2,t==Plus?1.22:1./1.22);[self zoomChanged];return;
        case FocusTool:
            if(!p)return;
            if(_beforeFocus){
                v.cx=_beforeFocus->cx;v.cy=_beforeFocus->cy;v.zoom=_beforeFocus->zoom;
                _beforeFocus.reset();
            }else if(auto box=p->meta.focus.normalized(p->meta.orientation,p->meta.width,p->meta.height)){
                _beforeFocus=v;v.cx=box->cx();v.cy=box->cy();v.zoom=1;
            }
            [self zoomChanged];return;
        default:return;
    }
    [self updatePhoto];
}
- (void)use:(Tool)t {
    // A narrow header may collapse a tool, but its shortcut still works.
    if(t==File || t==Folder || t==Full || (t==Pin && !_browser->inGrid()) ||
       ((t==Minus || t==Plus) && _browser->current()) ||
       (t==Film && _browser->count() && NSHeight(self.bounds)>=610) ||
       (t==FocusTool && _desktop->m.focus() && !_browser->inGrid()) ||
       (_buttons[t].enabled && !_buttons[t].hidden))[self performTool:_buttons[t]];
}
- (void)notify:(NSString*)notice {
    _notice=notice;
    auto version=++_noticeVersion;
    // Selection actions share the space occupied by the temporary message.
    // Remove their native click regions for precisely the same interval.
    if(_desktop->m.pickedCount())[self updateButtons];
    [self setNeedsDisplayInRect:_layout.footer];
    __weak ARViewer* weak=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,2200*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        ARViewer* viewer=weak;
        if(!viewer || viewer->_closed || viewer->_noticeVersion!=version)return;
        viewer->_notice=nil;
        if(viewer->_desktop->m.pickedCount())[viewer updateButtons];
        [viewer setNeedsDisplayInRect:viewer->_layout.footer];
    });
}
- (BOOL)mayLeave {
    if(_closed)return YES;
    if(_saving){[self notify:@"正在写入 XMP，请等待保存完成后重试"];return NO;}
    if(!_saveError.length)return YES;
    NSAlert* alert=[NSAlert new];
    alert.messageText=@"部分标记没有保存";
    alert.informativeText=_saveError;
    [alert addButtonWithTitle:@"留在当前文件夹"];
    [alert addButtonWithTitle:@"继续"];
    if([alert runModal]!=NSAlertSecondButtonReturn)return NO;
    _saveError=nil;return YES;
}
- (void)reviewChanged {
    [self arrange];
    [self changed];
}
- (void)submit:(alpha::Changes)action description:(NSString*)description {
    if(!action)return;
    [self reviewChanged];
    if(action->edits.empty()){[self notify:@"标记未变"];return;}
    _saving+=action->edits.size();
    auto results=std::make_shared<std::vector<alpha::Outcome>>();
    __weak ARViewer* weak=self;
    // Serialize sidecar merges and acknowledgements in keystroke order.
    // The immutable action owns the selected files even after filtering.
    dispatch_async(_writer,^{
        results->reserve(action->edits.size());
        for(const auto& edit:action->edits){
            @autoreleasepool {results->push_back(alpha::saveTags(edit,action->field));}
            auto n=results->size();
            if(n%32==0 && n<action->edits.size()){
                dispatch_async(dispatch_get_main_queue(),^{
                    ARViewer* viewer=weak;
                    if(!viewer || viewer->_closed)return;
                    viewer->_progress=n;
                    [viewer setNeedsDisplayInRect:viewer->_layout.footer];
                });
            }
        }
        dispatch_async(dispatch_get_main_queue(),^{
            ARViewer* viewer=weak;
            if(!viewer || viewer->_closed)return;
            auto& browser=*viewer->_browser;
            auto previous=browser.current();
            bool pair=browser.split();
            browser.complete(*action,*results);
            viewer->_saving-=action->edits.size();
            viewer->_progress=0;
            size_t failed=0;
            for(size_t i=0;i<results->size();++i){
                auto& problem=(*results)[i].problem;
                if(problem.empty())continue;
                if(++failed==1)viewer->_saveError=[NSString stringWithFormat:@"%@ · %@",
                    nameOf(action->edits[i].photo->path),string(c2::wide(problem))];
            }
            if(failed){
                viewer->_saveError=[NSString stringWithFormat:@"%zu 张未保存 · %@",failed,viewer->_saveError];
                viewer.toolTip=viewer->_saveError;
            }else if(!viewer->_saving){
                NSString* suffix=action->skipped?[NSString stringWithFormat:@"   ·   跳过 %d 张只读照片",action->skipped]:@"";
                [viewer notify:[NSString stringWithFormat:@"%@   ·   已保存 %zu 张%@",
                    description,action->edits.size(),suffix]];
            }
            if(previous!=browser.current() || pair!=browser.split())[viewer reviewChanged];
            else [viewer updatePhoto];
        });
    });
}
- (void)mark:(alpha::Field)field value:(int)value step:(BOOL)step flags:(NSEventModifierFlags)mods {
    auto& b=*_browser;
    if(b.locked){[self notify:@"防误标已开启，按 ⌥⌘L 解锁"];return;}
    if(!b.selectedCount()){[self notify:@"请先选择照片"];return;}
    if(_scanning){[self notify:@"正在读取选片标记，请稍后重试"];return;}
    if(!b.canEdit()){
        auto& error=b.review(b.current()).problem;
        [self notify:error.empty()?@"仅 RAW 支持选片标记":string(c2::wide(error))];return;
    }
    if(!_frame && !b.batch()){[self notify:@"请等待当前照片显示"];return;}
    bool advance=bool(mods&NSEventModifierFlagShift)!=bool(mods&NSEventModifierFlagCapsLock);
    if(field==alpha::Field::Color && b.commonMark().color==value)value=0;
    auto action=b.edit(field,value,step,advance);
    NSString* description=field==alpha::Field::Flag?@"旗标":field==alpha::Field::Stars?@"星级":@"颜色标签";
    if(action && !action->edits.empty() && (!step || action->edits.size()==1)){
        auto mark=action->edits.front().after.mark(b.colors);
        if(field==alpha::Field::Flag)description=mark.flag==1?@"留用":mark.flag==-1?@"排除":@"无旗标";
        if(field==alpha::Field::Stars)description=mark.stars?[NSString stringWithFormat:@"%d 星",mark.stars]:@"清除星级";
        if(field==alpha::Field::Color)description=_controls->buttons[Color0+mark.color].title;
    }
    [self submit:action description:description];
}
- (void)undoMark:(id)sender {[self markHistory:NO];}
- (void)redoMark:(id)sender {[self markHistory:YES];}
- (void)markHistory:(BOOL)redo {
    if(_browser->navigationStep(redo)){
        bool restored=_browser->replayNavigation(redo);
        if(restored)[self reviewChanged];else [self updateButtons];
        [self notify:restored?(redo?@"前进   ·   浏览照片":@"后退   ·   浏览照片"):@"照片已不在当前结果中，已跳过此步"];
        return;
    }
    if(!_browser->canUndo(redo)){
        [self notify:_browser->locked?@"防误标已开启":redo?@"没有可前进的步骤":@"没有可后退的步骤"];
        return;
    }
    [self submit:_browser->history(redo) description:redo?@"已重做":@"已撤销"];
}
- (void)showMarkMenu {
    auto menu=[NSMenu new];menu.autoenablesItems=NO;
    for(int i=Keep;i<=Selected;++i){
        if(i>=OnlyThis && (_browser->selectedCount()<=1 || _browser->split() || _browser->inGrid()))break;
        if(i==Stars0 || i==Color0 || i==OnlyThis)[menu addItem:NSMenuItem.separatorItem];
        auto button=_controls->buttons[i];
        auto title=i==Stars0?@"清除星级":i==Selected?@"全部所选":button.title;
        auto item=[menu addItemWithTitle:title action:@selector(performReview:) keyEquivalent:@""];
        item.target=self;item.tag=i;item.enabled=button.enabled;
        bool selected=button.active;
        if(i>Stars0 && i<=Stars5)selected=_browser->commonMark().stars==i-Stars0;
        item.state=selected?NSControlStateValueOn:NSControlStateValueOff;
    }
    auto a=_controls->buttons[QuickMark];
    [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(NSMinX(a.frame),NSMaxY(a.frame)+3) inView:self];
}
- (void)performReview:(id)sender {
    [self.window makeFirstResponder:self];
    int i=int([sender tag]);
    auto& b=*_browser;
    auto mods=NSApp.currentEvent.modifierFlags;
    if(i<=Reject){[self mark:alpha::Field::Flag value:ui::flags[i] step:NO flags:mods];return;}
    if(i<=Stars5){
        int value=i-Stars0;
        [self mark:alpha::Field::Stars value:b.commonMark().stars==value?0:value step:NO flags:mods];return;
    }
    if(i<=Color5){[self mark:alpha::Field::Color value:i-Color0 step:NO flags:mods];return;}
    if(i==OnlyThis || i==Selected){b.scope(i==Selected);[self updatePhoto];return;}
    if(i==QuickMark){[self showMarkMenu];return;}
    if(i==UndoMark || i==RedoMark){[self markHistory:i==RedoMark];return;}
    if(i==Protect){
        b.locked=!b.locked;
        if(!_checking)[NSUserDefaults.standardUserDefaults setBool:b.locked forKey:@"ProtectMarks"];
        [self notify:b.locked?@"防误标已开启":@"防误标已解除"];[self updatePhoto];return;
    }
    if(i==FilterBar){_filterBar=!_filterBar;[self arrange];return;}
    if(i==ReverseOrder){b.reverse();[self reviewChanged];return;}
    if(i==PauseFilters){
        if(!b.filter().active() && !b.paused()){[self notify:@"尚未设置筛选条件"];return;}
        b.pauseFilter();
        [self notify:b.paused()?@"已暂停筛选，按 ⌘L 恢复":@"已恢复筛选"];
    }else{
        auto f=b.filter();
        if(i==ResetFilters)f={};
        else if(i<=FlagReject)f.toggle(ui::flags[i-FlagKeep]);
        else if(i<=AtLeast5){int v=i-AtLeast1+1;f.stars=f.stars==v?0:v;}
        else if(i<=MatchPurple){int v=i-MatchRed+1;f.color=f.color==v?0:v;}
        else if(i==WithJpeg)f.paired=!f.paired;
        b.filter(std::move(f));
    }
    if(i==ResetFilters || i==PauseFilters)_controls->search.stringValue=string(b.filter().query);
    [self reviewChanged];
}
- (void)controlTextDidChange:(NSNotification*)note {
    if(note.object!=_controls->search)return;
    [self searchSubmitted:note.object];
}
- (void)searchSubmitted:(id)sender {
    auto f=_browser->filter();
    auto query=lower(c2::wide(_controls->search.stringValue.UTF8String ?: ""));
    if(query==f.query)return;
    f.query=std::move(query);
    _browser->filter(std::move(f));
    [self reviewChanged];
}
- (BOOL)control:(NSControl*)control textView:(NSTextView*)view doCommandBySelector:(SEL)command {
    if(control!=_controls->search || (command!=@selector(insertNewline:) && command!=@selector(cancelOperation:)))return NO;
    [self.window makeFirstResponder:self];return YES;
}
- (void)findPhotos:(id)sender {
    if(_browser->paused())[self performReview:_controls->buttons[PauseFilters]];
    if(!_filterBar){_filterBar=YES;[self arrange];}
    [self.window makeFirstResponder:_controls->search];
    [_controls->search selectText:self];
}

- (BOOL)handleKey:(NSEvent*)event {
    NSString* chars=event.charactersIgnoringModifiers.lowercaseString;
    if(!chars.length)return NO;
    auto flags=event.modifierFlags;
    bool shift=flags&NSEventModifierFlagShift;
    bool command=flags&(NSEventModifierFlagCommand|NSEventModifierFlagControl);
    auto& b=*_browser;
    auto key=[chars characterAtIndex:0];
    if(command){
        bool option=flags&NSEventModifierFlagOption;
        switch(key){
            case 'f':
                if(flags&NSEventModifierFlagControl && flags&NSEventModifierFlagCommand)return NO;
                [self findPhotos:self];return YES;
            case 'l':
                if(!event.isARepeat)[self performReview:_controls->buttons[option?Protect:PauseFilters]];
                return YES;
            case 'z':case 'y':
                if(!event.isARepeat)[self markHistory:shift || key=='y'];
                return YES;
            case NSUpArrowFunctionKey:case NSDownArrowFunctionKey:
                [self mark:alpha::Field::Flag value:key==NSUpArrowFunctionKey?1:-1 step:YES flags:0];return YES;
            case 'o':[self use:shift?File:Folder];return YES;
            case 'u':
                if(!option)return NO;
                if(!event.isARepeat)[self chooseCube];
                return YES;
            case 'a':case 'd':
                if(!b.current() || b.split())return NO;
                if(option)b.pick(key=='a'?alpha::Pick::Flagged:alpha::Pick::KeepFlagged);
                else b.pick(key=='a'?alpha::Pick::All:shift?alpha::Pick::Only:alpha::Pick::None);
                [self changed];return YES;
            case 'h':
                if(!b.inGrid() || !shift)return NO;
                if(!event.isARepeat){
                    _simpleGridStyle=b.grid.style?0:1;
                    b.adjustGrid(0,_simpleGridStyle);[self updatePhoto];
                }
                return YES;
            case '0':
                if(flags&NSEventModifierFlagOption){
                    if(b.inGrid())[self use:Single];
                    if(b.view.zoom!=1)[self use:Actual];
                }else [self use:Fit];
                return YES;
            case NSLeftArrowFunctionKey:case NSRightArrowFunctionKey:
            case '+':case '=':case '-':break;
            default:return NO;
        }
    }
    switch(key){
        case NSLeftArrowFunctionKey:case NSRightArrowFunctionKey:
        case NSUpArrowFunctionKey:case NSDownArrowFunctionKey:
        case NSHomeFunctionKey:case NSEndFunctionKey:
        case NSPageDownFunctionKey:case NSPageUpFunctionKey:{
            if(b.split() && (key==NSUpArrowFunctionKey || key==NSDownArrowFunctionKey)){
                if(!event.isARepeat)[self use:key==NSUpArrowFunctionKey?Promote:Swap];
                return YES;
            }
            // Home/End search inward when the end photo is fixed or not picked.
            int direction=key==NSLeftArrowFunctionKey || key==NSUpArrowFunctionKey ||
                          key==NSPageUpFunctionKey || key==NSEndFunctionKey?-1:1;
            int step=1;
            if(key==NSPageDownFunctionKey || key==NSPageUpFunctionKey)
                step=b.inGrid()?b.grid.columns*std::max(1,int(b.grid.height/b.grid.row)):10;
            else if(b.inGrid() && (key==NSUpArrowFunctionKey || key==NSDownArrowFunctionKey))step=b.grid.columns;
            int target=key==NSHomeFunctionKey?0:key==NSEndFunctionKey?b.count()-1:
                       (shift?b.cursor():b.index())+direction*step;
            [self moveTo:target direction:direction extend:shift repeat:event.isARepeat];return YES;
        }
        case '+':case '=':[self use:Plus];return YES;
        case '-':[self use:Minus];return YES;
    }
    if(key=='[' || key==']'){
        [self mark:alpha::Field::Stars value:key==']'?1:-1 step:YES flags:0];return YES;
    }
    if(event.isARepeat)return YES;
    if(shift){
        NSString* shifted=@")!@#$%^&*(";
        auto n=[shifted rangeOfString:chars].location;
        if(n!=NSNotFound)key=unichar('0'+n);
        else if(key=='~')key=96;
        else if(key=='|')key='\\';
    }
    if(key>='0' && key<='5'){
        [self mark:alpha::Field::Stars value:key-'0' step:NO flags:flags];return YES;
    }
    if((key>='6' && key<='9') || key=='v'){
        [self mark:alpha::Field::Color value:key=='v'?5:key-'5' step:NO flags:flags];return YES;
    }
    switch(key){
        case 'p':case 'u':case 'x':case '\x60':{
            int old=b.commonMark().flag;
            int value=key=='p'?1:key=='x'?-1:key=='u'?0:old==1?-1:old==-1?0:1;
            [self mark:alpha::Field::Flag value:value step:NO flags:flags];break;
        }
        case '\\':[self performReview:_controls->buttons[FilterBar]];break;
        case NSF1FunctionKey:[self showHelp:self];break;
        case NSF10FunctionKey:{
            auto button=_actions[@(int(Cmd::Menu)*256+16)];if(button)[self showCommands:button];break;
        }
        case 'g':[self use:Grid];break;
        case 'e':[self use:Single];break;
        case 'c':[self use:Compare];break;
        case 's':[self use:Swap];break;
        case ' ':
            if(shift){[self companion:self];break;}
            if(b.inGrid() || b.split()){[self use:Single];break;}
            [[fallthrough]];
        case 'z':[self use:Actual];break;
        case 'k':[self use:Pin];break;
        case 'j':
            if(shift && !b.inGrid()){
                auto& s=_desktop->m.state;s.focus=!s.focus;[self updatePhoto];break;
            }
            if(b.inGrid()){
                b.adjustGrid(0,(b.grid.style+1)%3);
                if(b.grid.style!=2)_simpleGridStyle=b.grid.style;
                [self updatePhoto];
            }else [self use:FocusTool];
            break;
        case 'd':
            if(b.inGrid()){
                [self use:Single];
                [self use:Raw];
            }else [self use:b.wantsRaw()?Embedded:Raw];
            break;
        case 'b':case NSF6FunctionKey:[self use:Film];break;
        case 'i':case NSF8FunctionKey:[self use:Side];break;
        case NSF5FunctionKey:[self use:Refresh];break;
        case '\r':case NSEnterCharacter:
            [self use:(b.inGrid() || b.split())?Single:Full];break;
        case 'f':case NSF11FunctionKey:[self use:Full];break;
        case 27:
            if(!b.count() && b.filter().active())[self performReview:_controls->buttons[ResetFilters]];
            else if(b.split())[self use:Grid];
            else if(b.inGrid() && b.selectedCount()!=1){b.pick(alpha::Pick::Only);[self updatePhoto];}
            else if(b.view.zoom)[self use:Fit];
            else if(self.window.styleMask&NSWindowStyleMaskFullScreen)[self use:Full];
            else if(!b.inGrid() && b.current())[self use:Grid];
            else return NO;
            break;
        case '\t':
            if(b.split())[self showIndex:b.other()];
            else if(b.inGrid()){_sidebar=!_sidebar;[self arrange];}
            else {_sidebar=_film=!(_sidebar||_film);[self arrange];}
            break;
        default:return NO;
    }
    return YES;
}
- (void)keyDown:(NSEvent*)event {
    if(![self handleKey:event])[super keyDown:event];
}
- (BOOL)performKeyEquivalent:(NSEvent*)event {
    if(_controls && _controls->search.currentEditor)return [super performKeyEquivalent:event];
    if((event.modifierFlags&(NSEventModifierFlagCommand|NSEventModifierFlagControl)) &&
       [self handleKey:event])return YES;
    return [super performKeyEquivalent:event];
}


- (NSPoint)point:(NSEvent*)event {
    return [self convertPoint:event.locationInWindow fromView:nil];
}
- (int)thumbnailAt:(NSPoint)p {
    if(_browser->inGrid() && NSPointInRect(p,_layout.canvas))
        return _browser->grid.hit(p.x,p.y-NSMinY(_layout.canvas));
    if(!NSPointInRect(p,_layout.strip) || p.x<_layout.pad)return -1;
    int cell=int((p.x-_layout.pad)/_layout.pitch);
    int index=cell+_browser->first();
    if(cell>_layout.slots || index>=_browser->count())return -1;
    auto& l=_desktop->layout;
    Box region{l.pad+cell*(l.tileW+8),l.film.cy()-l.tileH/2,l.tileW,l.tileH};
    return region.contains(p.x,p.y)?index:-1;
}
- (void)chooseThumbnail:(int)pos flags:(NSEventModifierFlags)flags {
    bool multi=flags&(NSEventModifierFlagCommand|NSEventModifierFlagControl);
    bool shift=flags&NSEventModifierFlagShift;
    if(!multi && !shift){[self showIndex:pos];return;}
    if(_browser->split())[self changeMode:alpha::Mode::Single];
    _browser->pick(shift?(multi?alpha::Pick::AddRange:alpha::Pick::Range):alpha::Pick::Toggle,pos);
    [self changed];
}
- (void)companion:(id)sender {
    auto& b=*_browser;
    if([sender isKindOfClass:NSMenuItem.class])[self showIndex:int([sender tag])];
    if(!b.paired(b.current())){[self notify:@"没有可配对的同名 JPEG"];return;}
    if(b.inGrid() || b.split())[self changeMode:alpha::Mode::Single];
    if(b.toggleCompanion())[self changed];
}
- (void)pairWith:(NSMenuItem*)sender {
    if(!_browser->mode(alpha::Mode::Pair,int(sender.tag)))return;
    [self arrange];[self changed];
}
- (void)rightMouseDown:(NSEvent*)event {
    int pos=[self thumbnailAt:[self point:event]];
    if(pos<0)return;
    if(event.modifierFlags&NSEventModifierFlagControl){
        [self chooseThumbnail:pos flags:event.modifierFlags];return;
    }
    NSMenu* menu=[NSMenu new];
    auto item=[menu addItemWithTitle:@"与当前照片对比" action:@selector(pairWith:) keyEquivalent:@""];
    item.target=self;item.tag=pos;
    menu.autoenablesItems=NO;
    item.enabled=pos!=_browser->index();
    if(_browser->paired(_browser->at(pos))){
        bool raw=_browser->showingJpeg() && pos==_browser->index();
        auto peer=[menu addItemWithTitle:raw?@"查看 RAW 原片    ⇧空格":@"查看同拍 JPEG    ⇧空格"
                                  action:@selector(companion:) keyEquivalent:@""];
        peer.target=self;peer.tag=pos;
    }
    [NSMenu popUpContextMenu:menu withEvent:event forView:self];
}
- (NSPoint)localPoint:(NSPoint)p {
    auto& b=*_browser;
    auto area=b.split()?_layout.pane(b.activeLeft()):_layout.canvas;
    return NSMakePoint(p.x-NSMinX(area),p.y-NSMinY(area));
}
- (void)mouseDown:(NSEvent*)event {
    [self.window makeFirstResponder:self];
    auto p=[self point:event];
    auto& b=*_browser;
    if(NSPointInRect(p,_layout.panel) && p.x>=NSMaxX(_layout.panel)-10 && _desktop->scrollMax()>0){
        float h=NSHeight(_layout.panel),track=h-16,bar=track*h/(h+_desktop->scrollMax());
        float y=p.y-NSMinY(_layout.panel)-2;
        float top=_desktop->offset()*(track-bar)/_desktop->scrollMax();
        _sidebarAnchor=y>=top && y<top+bar?y-top:bar/2;
        _dragSidebar=YES;[self mouseDragged:event];return;
    }
    if(!_controls->search.hidden && NSPointInRect(p,NSInsetRect(_controls->search.frame,-22,-2))){
        [self findPhotos:self];return;
    }
    if(b.inGrid() && NSPointInRect(p,_layout.canvas)){
        auto& g=b.grid;
        auto knob=g.thumb();
        if(knob.valid() && p.x>=g.width-9 && g.height>knob.h){
            double y=p.y-NSMinY(_layout.canvas);
            _grab=y>=knob.y && y<=knob.y+knob.h?y-knob.y:knob.h*.5;
            _dragGrid=YES;
            b.scrollGrid((y-_grab)*g.limit/(g.height-knob.h));self.needsDisplay=YES;
            return;
        }
    }
    int pos=[self thumbnailAt:p];
    if(pos>=0){
        [self chooseThumbnail:pos flags:event.modifierFlags];
        if(event.clickCount==2 && (b.inGrid() || b.split()))[self use:Single];
        return;
    }
    if(b.inGrid())return;
    if(b.split() && (NSPointInRect(p,_layout.canvas) || NSPointInRect(p,_layout.tools))){
        if((p.x<NSMidX(_layout.canvas))!=b.activeLeft())[self showIndex:b.other()];
    }
    if(!NSPointInRect(p,_layout.canvas) || !_frame)return;
    auto& v=b.view;
    if(event.clickCount==2){
        auto q=[self localPoint:p];
        if(v.rect().contains(q.x,q.y)){
            _beforeFocus.reset();v.actual(q.x,q.y);[self zoomChanged];
        }
    }else if(v.zoom){
        _pan=YES;_last=p;[NSCursor.closedHandCursor set];
    }
}
- (void)mouseDragged:(NSEvent*)event {
    auto p=[self point:event];
    if(_dragSidebar){
        float h=NSHeight(_layout.panel),track=h-16,bar=track*h/(h+_desktop->scrollMax());
        if(track>bar){
            float y=p.y-NSMinY(_layout.panel)-2-_sidebarAnchor;
            _desktop->scroll(y*_desktop->scrollMax()/(track-bar)-_desktop->offset());
            [self updateButtons];[self setNeedsDisplayInRect:_layout.panel];
        }
        return;
    }
    if(_dragGrid){
        auto& g=_browser->grid;
        double span=g.height-g.thumb().h;
        if(span>0)_browser->scrollGrid((p.y-NSMinY(_layout.canvas)-_grab)*g.limit/span);
        self.needsDisplay=YES;return;
    }
    if(!_pan)return;
    _beforeFocus.reset();
    _browser->view.pan(p.x-_last.x,p.y-_last.y);
    _last=p;
    _surface.needsDisplay=YES;
    if(_browser->split())_peerSurface.needsDisplay=YES;
    if(!_renderer || (_browser->split() && !_peerRenderer))[self setNeedsDisplayInRect:_layout.canvas];
}
- (void)mouseUp:(NSEvent*)event {
    _dragGrid=_dragSidebar=NO;
    if(_pan){_pan=NO;[NSCursor.arrowCursor set];[self updateButtons];}
}
- (void)otherMouseDown:(NSEvent*)event {if(event.buttonNumber==2)[self mouseDown:event];}
- (void)otherMouseDragged:(NSEvent*)event {if(event.buttonNumber==2)[self mouseDragged:event];}
- (void)otherMouseUp:(NSEvent*)event {if(event.buttonNumber==2)[self mouseUp:event];}
- (void)magnifyAt:(NSPoint)p factor:(double)factor {
    _beforeFocus.reset();
    auto& b=*_browser;
    if(b.split() && (p.x<NSMidX(_layout.canvas))!=b.activeLeft()){
        auto v=b.otherView();
        auto area=_layout.pane(!b.activeLeft());
        v.magnify(p.x-NSMinX(area),p.y-NSMinY(area),factor);
        b.view.cx=v.cx;b.view.cy=v.cy;b.view.zoom=v.zoom;
    }else{
        auto q=[self localPoint:p];
        b.view.magnify(q.x,q.y,factor);
    }
    [self zoomChanged];
}
- (void)magnifyWithEvent:(NSEvent*)event {
    auto p=[self point:event];
    if(!NSPointInRect(p,_layout.canvas))return;
    if(_browser->inGrid()){
        if(event.phase==NSEventPhaseBegan)_magnification=0;
        _magnification+=event.magnification*8;
        int steps=int(_magnification);_magnification-=steps;
        if(steps){_browser->adjustGrid(steps,-1,p.x,p.y-NSMinY(_layout.canvas));[self updatePhoto];}
    }else if(_frame)[self magnifyAt:p factor:1+event.magnification];
}
- (void)scrollWheel:(NSEvent*)event {
    auto p=[self point:event];
    if(NSPointInRect(p,_layout.panel)){
        _desktop->scroll(-event.scrollingDeltaY*(event.hasPreciseScrollingDeltas?1.:36.));
        [self updateButtons];[self setNeedsDisplayInRect:_layout.panel];return;
    }
    BOOL strip=NSPointInRect(p,_layout.strip);
    if(!strip && !NSPointInRect(p,_layout.canvas))return;
    auto dy=event.scrollingDeltaY,dx=event.scrollingDeltaX;
    bool horizontal=std::abs(dx)>std::abs(dy);
    if(!strip && _browser->inGrid()){
        auto& g=_browser->grid;
        if(event.modifierFlags&(NSEventModifierFlagControl|NSEventModifierFlagCommand)){
            if(event.momentumPhase!=NSEventPhaseNone)return;
            if(event.phase==NSEventPhaseBegan)_scroll=0;
            _scroll+=event.hasPreciseScrollingDeltas?dy/55.:std::clamp(double(dy),-1.,1.);
            int steps=int(_scroll);_scroll-=steps;
            if(steps){_browser->adjustGrid(steps,-1,p.x,p.y-NSMinY(_layout.canvas));[self updatePhoto];}
        }else{
            _browser->scrollGrid(g.scroll-dy*(event.hasPreciseScrollingDeltas?1.:g.row*.36));
            self.needsDisplay=YES;
        }
        return;
    }
    if(strip || horizontal || (event.modifierFlags&NSEventModifierFlagShift)){
        if(event.momentumPhase!=NSEventPhaseNone)return;
        if(event.phase==NSEventPhaseBegan)_scroll=0;
        double delta=horizontal?dx:dy;
        if(!delta)return;
        _scroll+=event.hasPreciseScrollingDeltas?delta/55.:(delta>0?1:-1);
        int steps=-int(_scroll);_scroll+=steps;
        if(!steps)return;
        if(strip){_browser->scrollStrip(steps);[self setNeedsDisplayInRect:_layout.strip];}
        else [self step:steps];
    }else if(dy && _frame){
        double steps=event.hasPreciseScrollingDeltas?dy/35.:std::clamp(double(dy),-3.,3.);
        [self magnifyAt:p factor:std::pow(1.22,steps)];
    }
}

// AppKit does not include CAMetalLayer contents when caching a window. Use
// the same Metal pass at backing resolution, then composite only our views.
- (NSImage*)captureCanvas:(BOOL)peer {
    auto& renderer=peer?_peerRenderer:_renderer;
    if(!renderer || _browser->inGrid())return nil;
    auto v=peer?_browser->otherView():_browser->view;
    auto pixels=std::make_shared<Frame>();
    pixels->w=int(std::round(v.w*v.scale));
    pixels->h=int(std::round(v.h*v.scale));
    auto device=_surface.device;
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:pixels->w height:pixels->h mipmapped:NO];
    desc.storageMode=[device supportsFamily:MTLGPUFamilyApple1]?MTLStorageModeShared:MTLStorageModeManaged;
    desc.usage=MTLTextureUsageRenderTarget;
    auto target=[device newTextureWithDescriptor:desc];
    if(!renderer->draw(peer?_peerFrame:_frame,[self drawableRect:peer],target,nil,_desktop->m.grade(peer)))throw Problem("Metal screenshot failed");
    pixels->pixels.resize(size_t(pixels->w)*pixels->h*4);
    [target getBytes:pixels->pixels.data() bytesPerRow:pixels->w*4
          fromRegion:MTLRegionMake2D(0,0,pixels->w,pixels->h) mipmapLevel:0];
    auto snapshot=image(pixels);
    if(!snapshot)throw Problem("cannot create canvas image");
    return snapshot;
}

- (BOOL)performCheck:(NSURL*)samples output:(NSURL*)output {
    auto& b=*_browser;
    auto server=self;
    _checking=YES;b.locked=false;
    auto wait=[&](auto predicate,const char* timeout="window timed out waiting for the selected image"){
        auto end=Clock::now()+30s;
        while(!predicate() && Clock::now()<end)
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.012]];
        if(!predicate())throw Problem(timeout);
    };
    auto mouse=[&](NSEventType type,NSPoint p,int clicks){
        return [NSEvent mouseEventWithType:type location:[server convertPoint:p toView:nil]
            modifierFlags:0 timestamp:0 windowNumber:server.window.windowNumber
            context:nil eventNumber:1 clickCount:clicks pressure:1];
    };
    auto key=[&](unichar code,NSEventModifierFlags flags=0){
        auto str=[NSString stringWithCharacters:&code length:1];
        auto event=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:flags timestamp:0
                                windowNumber:server.window.windowNumber context:nil characters:str
                                charactersIgnoringModifiers:str isARepeat:NO keyCode:0];
        [server keyDown:event];
    };
    auto checkControls=[&]{
        std::vector<NSRect> occupied;
        auto validate=[&](NSView* item){
            if(item.hidden)return;
            auto r=NSInsetRect(item.frame,.5,.5);
            if(!NSContainsRect(server.bounds,r))throw Problem("control outside window");
            for(auto other:occupied)if(NSIntersectsRect(r,other))
                throw Problem(std::format("overlapping controls near {},{}",NSMinX(r),NSMinY(r)));
            occupied.push_back(r);
        };
        for(auto button:_buttons)validate(button);
        for(auto button:_controls->buttons)validate(button);
        validate(_controls->search);
        for(NSNumber* key in _actions)validate(_actions[key]);
        if(_desktop->layout.filters.valid() && (_controls->search.hidden || NSWidth(_controls->search.frame)<26))
            throw Problem("missing search field");
    };
    auto save=[&](int w,int h,NSString* name){
        [server.window setContentSize:NSMakeSize(w,h)];
        auto refresh=[&]{
            auto version=_backingVersion;
            server.needsDisplay=YES;
            [server.window displayIfNeeded];
            if(server.wantsUpdateLayer){
                // The window display pass can finish before its layer updates.
                [server.layer displayIfNeeded];
                wait([&]{return _backingVersion!=version;},"window timed out waiting for the desktop layer");
            }
        };
        [server arrange];
        refresh();
        checkControls();
        auto bounds=server.bounds;
        if(NSWidth(bounds)!=w || NSHeight(bounds)!=h)
            throw Problem(std::format("window clipped to {}x{}, expected {}x{}",NSWidth(bounds),NSHeight(bounds),w,h));
        if(server.wantsUpdateLayer){
            // Verify the live layer before taking an offscreen composite.
            // A capture alone may cause AppKit to call drawRect: directly.
            id content=server.layer.contents;
            if(!content)throw Problem("missing window backing");
            auto validateSize=[&](size_t width,size_t height){
                auto scale=server.window.backingScaleFactor;
                if(width!=w*scale || height!=h*scale)
                    throw Problem(std::format("live backing {}x{} for {}x{} at {}",width,height,w,h,scale));
            };
            if(CFGetTypeID((__bridge CFTypeRef)content)==IOSurfaceGetTypeID()){
                auto s=(__bridge IOSurfaceRef)content;
                validateSize(IOSurfaceGetWidth(s),IOSurfaceGetHeight(s));
                if(IOSurfaceLock(s,kIOSurfaceLockReadOnly,nullptr)!=0)throw Problem("window backing read lock");
                auto pixel=*static_cast<const uint32_t*>(IOSurfaceGetBaseAddress(s));
                IOSurfaceUnlock(s,kIOSurfaceLockReadOnly,nullptr);
                if(pixel!=(0xff000000u|desktop::theme::top))throw Problem("window backing header color or direction");
                std::cout<<"Verified live IOSurface "<<w<<" x "<<h<<std::endl;
            }else if(CFGetTypeID((__bridge CFTypeRef)content)==CGImageGetTypeID()){
                auto image=(__bridge CGImageRef)content;
                validateSize(CGImageGetWidth(image),CGImageGetHeight(image));
                std::cout<<"Verified live bitmap "<<w<<" x "<<h<<std::endl;
            }else throw Problem("unknown window backing");
        }
        _snapshot=[server captureCanvas:NO];
        if(b.split())_peerSnapshot=[server captureCanvas:YES];
        _surface.hidden=YES;_peerSurface.hidden=YES;
        // On a layer-backed capture AppKit can copy the last desktop image
        // verbatim. Compose the Metal readbacks before asking for that copy.
        if(server.wantsUpdateLayer && (_snapshot || _peerSnapshot))refresh();
        auto rep=[server bitmapImageRepForCachingDisplayInRect:bounds];
        [server cacheDisplayInRect:bounds toBitmapImageRep:rep];
        _snapshot=_peerSnapshot=nil;
        if(server.wantsUpdateLayer)server.needsDisplay=YES;
        _surface.hidden=!_renderer || !_frame || b.inGrid();
        _peerSurface.hidden=!b.split() || !_peerRenderer || !_peerFrame;
        auto bytes=[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        if(![bytes writeToURL:[output URLByAppendingPathComponent:name] atomically:YES] ||
           bytes.length<1000)throw Problem("empty window capture");
        std::cout<<"Rendered "<<rep.pixelsWide<<" x "<<rep.pixelsHigh<<" "<<name.UTF8String<<std::endl;
    };
    try{
        // A hosted Mac can start with <610 points of usable height. The
        // release layout intentionally hides the strip on such screens.
        std::cout<<"Initial content size "<<NSWidth(self.bounds)<<" x "<<NSHeight(self.bounds)<<std::endl;
#if defined(__arm64__)
        wait([&]{return !_scanning && b.count()==2 && _frame && (!_renderer || _presented);},
             "initial CR3 open never presented");
        if(b.current()->meta.brand()!=Brand::Canon || b.current()->path.filename()!="IMG_0483_craw.CR3" ||
           _frame!=b.images.get(b.current(),_frame->quality).frame || _opening || _attachingOpening)
            throw Problem("stale initial CR3 preview");
        if(_desktop->m.frame!=_frame || _desktop->hits().empty() ||
           (_desktop->layout.filters.valid() && _controls->search.hidden))
            throw Problem("initial control binding missing after scan attachment");
        std::cout<<"PASS first preview and shared controls bound after launch batches"<<std::endl;
        std::cout<<"PASS window startup CR3, completed scan and selected frame"<<std::endl;
#endif
        [server.window setContentSize:NSMakeSize(1366,768)];[server arrange];
        [self openURL:[samples URLByAppendingPathComponent:@"iss030e122639.NEF"]];
        wait([&]{return !_scanning && b.count()==2 && _frame && !b.images.queued();});
        if(b.current()->meta.brand()!=Brand::Nikon)throw Problem("wrong initial photo");
        [self.window displayIfNeeded];
        if(_surface && !_surface.hidden)[_surface draw];
        if(MTLCreateSystemDefaultDevice() && (!_renderer || !_presented))
            throw Problem("Metal window never submitted a drawable");
        key(NSHomeFunctionKey);
        for(int i=0;i<64;++i){
            key(i%2?NSLeftArrowFunctionKey:NSRightArrowFunctionKey);
            if(b.index()!=(i%2?0:1))throw Problem("navigation index");
            if(!_frame || _frame!=b.images.get(b.current(),Quality::Fast).frame)
                throw Problem("stale visible image");
        }
#if defined(__arm64__)
        // A run of cached selections must not starve the shared desktop,
        // even when the parent wants to paint before the preview callback.
        if(_renderer){
            if(!_navigation.active())throw Problem("missing asynchronous navigation activity");
            auto last=_backingVersion;
            bool visible=(self.window.occlusionState & NSWindowOcclusionStateVisible)!=0;
            [self refreshPreviewDesktop];
            [self.window displayIfNeeded];
            // The runner can leave an otherwise functional window occluded.
            // In that case explicitly exercise the real layer invalidation.
            if(!visible)[self.layer setNeedsDisplay];
            [self.layer displayIfNeeded];
            wait([&]{return !_drawPending && _backingVersion>last;},
                 "desktop lost its repaint after rapid navigation");
            if(b.index()!=0 || !_frame || _frame!=b.images.get(b.current(),_frame->quality).frame)
                throw Problem("desktop changed selection during repaint");
            std::cout<<"PASS shared desktop repainted after 64 cached selections"
                     <<(visible?" (visible)":" (occluded)")<<std::endl;
            wait([&]{return !_navigation.active();},"navigation activity survived idle");
            std::cout<<"PASS navigation activity ended after preview burst"<<std::endl;
        }
#endif
        auto point=NSMakePoint(NSMidX(_layout.canvas),NSMidY(_layout.canvas));
        [self mouseDown:mouse(NSEventTypeLeftMouseDown,point,2)];
        if(b.view.zoom!=1)throw Problem("double click");
        auto before=b.view.rect();
        [self mouseDown:mouse(NSEventTypeLeftMouseDown,point,1)];
        point.x+=28;point.y-=15;
        [self mouseDragged:mouse(NSEventTypeLeftMouseDragged,point,1)];
        [self mouseUp:mouse(NSEventTypeLeftMouseUp,point,1)];
        if(before==b.view.rect())throw Problem("drag did not pan");
        key('z');if(b.view.zoom)throw Problem("Z toggle");
        key('z');key('k');key(NSRightArrowFunctionKey);
        if(b.view.zoom!=1 || b.index()!=1 || !b.keepZoom)throw Problem("pinned zoom");
        key('k');key(NSLeftArrowFunctionKey);
        if(b.view.zoom || b.index()!=0)throw Problem("fit on navigation");
        key('+');if(!b.view.zoom)throw Problem("zoom in");
        key(27);if(b.view.zoom)throw Problem("escape");
        if(_layout.slots<2 || b.first()!=0)throw Problem("film strip not ready");
        auto cell=NSMakePoint(_layout.pad+_layout.pitch+_desktop->layout.tileW*.5,NSMidY(_layout.strip));
        if([self thumbnailAt:cell]!=1)throw Problem("film strip hit region");
        [self mouseDown:mouse(NSEventTypeLeftMouseDown,cell,1)];
        if(b.index()!=1)throw Problem("film strip selection");
        key(NSF6FunctionKey);if(_layout.slots)throw Problem("film strip");
        key(NSF6FunctionKey);
        [server.window setContentSize:NSMakeSize(900,609)];[server arrange];
        if(_layout.slots || NSHeight(_layout.strip)>0)throw Problem("short window film strip");
        [server.window setContentSize:NSMakeSize(900,610)];[server arrange];
        if(_layout.slots<2 || NSHeight(_layout.strip)!=82)throw Problem("film strip breakpoint");
        [server.window setContentSize:NSMakeSize(1366,768)];[server arrange];
        [self openURL:[samples URLByAppendingPathComponent:@"IMG_0483_craw.CR3"]];
        [self openURL:[samples URLByAppendingPathComponent:@"iss030e122639.NEF"]];
        wait([&]{return !_scanning && _frame && b.current()->meta.brand()==Brand::Nikon && !b.images.queued();});
        save(1366,768,@"window.png");
        key('z');
        wait([&]{return _frame && (_frame->quality==Quality::Full || _frame->quality==Quality::Develop)
                         && !b.images.queued();});
        save(1366,768,@"zoom.png");
        key('z');
        save(720,510,@"compact.png");
        save(1920,1080,@"wide.png");
        key('g');key(NSHomeFunctionKey);
        wait([&]{return b.inGrid() && _frame && _frame->quality==Quality::Thumb && !b.images.queued();});
        if(_layout.slots || (_surface && !_surface.hidden))throw Problem("grid surfaces");
        auto clickTile=[&](int pos,int times,NSEventModifierFlags flags){
            auto t=b.grid.tile(pos);
            auto point=NSMakePoint(t.cx(),NSMinY(_layout.canvas)+t.cy());
            [server mouseDown:[NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                location:[server convertPoint:point toView:nil] modifierFlags:flags timestamp:0
                windowNumber:server.window.windowNumber context:nil eventNumber:1 clickCount:times pressure:1]];
        };
        clickTile(1,2,0);
        if(b.index()!=1 || b.inGrid())throw Problem("grid double click");
        key(27);if(!b.inGrid())throw Problem("escape to grid");
        clickTile(0,1,0);clickTile(1,1,NSEventModifierFlagCommand);
        if(b.selectedCount()!=2 || b.index()!=0)throw Problem("grid primary");
        key('j');if(b.grid.style!=2)throw Problem("grid details");
        key('+');key('-');
        if(b.grid.size!=194)throw Problem("grid zoom");
        key('c');
        wait([&]{return b.split() && _frame && _peerFrame && !b.images.queued();});
        if(b.left()!=0 || b.right()!=1 || b.activeLeft() ||
           _frame!=b.visible().frame || _peerFrame!=b.visible(true).frame || _frame==_peerFrame)
            throw Problem("comparison frames");
        if(_renderer){
            auto a=_presented,z=_peerPresented;
            [_surface draw];[_peerSurface draw];
            if(!_peerRenderer || _presented==a || _peerPresented==z)throw Problem("dual Metal submission");
        }
        save(1366,768,@"compare.png");
        key('\t');if(b.index()!=0 || !b.activeLeft() || b.left()!=0)throw Problem("switch side");
        key(NSDownArrowFunctionKey);if(b.right()!=0 || b.activeLeft())throw Problem("swap sides");
        key(NSUpArrowFunctionKey);if(b.left()!=0 || b.right()!=1 || b.activeLeft())throw Problem("promote");
        auto pane=_layout.pane(true);
        auto center=NSMakePoint(NSMidX(pane),NSMidY(pane));
        [self mouseDown:mouse(NSEventTypeLeftMouseDown,center,1)];
        if(!b.activeLeft() || b.index()!=0)throw Problem("activate X");
        [self mouseDown:mouse(NSEventTypeLeftMouseDown,center,2)];
        if(b.view.zoom!=1 || b.otherView().zoom!=1)throw Problem("linked zoom");
        auto peerBefore=b.otherView().rect();
        [self mouseDown:mouse(NSEventTypeLeftMouseDown,center,1)];
        center.x+=35;center.y-=24;
        [self mouseDragged:mouse(NSEventTypeLeftMouseDragged,center,1)];
        [self mouseUp:mouse(NSEventTypeLeftMouseUp,center,1)];
        if(b.otherView().rect()==peerBefore || b.otherView().cx!=b.view.cx)throw Problem("linked pan");
        wait([&]{return _frame && _peerFrame && _frame==b.visible().frame &&
                       _peerFrame==b.visible(true).frame && !b.images.queued();});
        save(720,510,@"compare-zoom.png");
        key('e');if(b.split() || _peerFrame || b.index()!=0)throw Problem("exit comparison");
        key('c');key(27);
        if(b.split() || !b.inGrid() || _peerFrame)throw Problem("comparison escape");
        // Only mark new copies in an isolated directory, never files from
        // the caller's samples folder. No RAWs are included in UI artifacts.
        auto gallery=fs::temp_directory_path()/NSUUID.UUID.UUIDString.UTF8String/"极光与城市";
        if(!fs::create_directories(gallery))throw Problem("cannot create private test gallery");
        for(int i=1;i<=12;++i){
            auto dir=fs::path(samples.fileSystemRepresentation);
            fs::copy_file(dir/"iss030e122639.NEF",gallery/std::format("Nikon-{:02}.NEF",i));
            fs::copy_file(dir/"IMG_0483_craw.CR3",gallery/std::format("Canon-{:02}.CR3",i));
        }
        // Pair just the first RAW with a JPEG generated from its own preview.
        auto rawPath=gallery/"Nikon-01.NEF",jpgPath=gallery/"Nikon-01.JPG";
        auto rawVersion=Input(rawPath).version();
        auto preview=image(decode(*inspect(rawPath),Quality::Fast));
        auto rgb=[preview CGImageForProposedRect:nullptr context:nil hints:nil];
        if(!rgb)throw Problem("cannot render companion JPEG");
        auto jpg=[[NSBitmapImageRep alloc] initWithCGImage:rgb];
        auto encoded=[jpg representationUsingType:NSBitmapImageFileTypeJPEG properties:@{}];
        auto jpegURL=[NSURL fileURLWithFileSystemRepresentation:jpgPath.c_str() isDirectory:NO relativeToURL:nil];
        if(![encoded writeToURL:jpegURL atomically:YES])throw Problem("cannot create companion JPEG");
        auto jpegVersion=Input(jpgPath).version();
        auto folderURL=[NSURL fileURLWithFileSystemRepresentation:gallery.c_str() isDirectory:YES relativeToURL:nil];
        [self openURL:folderURL];
        wait([&]{return !_scanning && b.count()==24 && b.inGrid() && _frame && !b.images.queued();});
        key(NSHomeFunctionKey);clickTile(2,1,NSEventModifierFlagShift);
        if(b.index()!=0 || b.selectedCount()!=3)throw Problem("grid range");
        // The worker queue can empty before the final AppKit notification.
        // Check the actual selection, histogram and visible cells together.
        auto gridReady=[&]{
            if(b.images.queued() || !_frame || _frame!=b.visible().frame ||
               _frame->quality!=Quality::Thumb || !_histogram.count)return false;
            for(int i=b.grid.first();i<b.grid.end();++i)
                if(!b.images.get(b.at(i),Quality::Thumb).frame)return false;
            return true;
        };
        wait(gridReady);
        save(720,510,@"grid-compact.png");
        [server.window setContentSize:NSMakeSize(1366,768)];[server arrange];
        wait(gridReady);
        save(1366,768,@"grid.png");
        auto knob=b.grid.thumb();
        if(!knob.valid())throw Problem("grid scrollbar missing");
        auto handle=NSMakePoint(knob.cx(),NSMinY(_layout.canvas)+knob.cy());
        [self mouseDown:mouse(NSEventTypeLeftMouseDown,handle,1)];
        handle.y=NSMaxY(_layout.canvas);
        [self mouseDragged:mouse(NSEventTypeLeftMouseDragged,handle,1)];
        [self mouseUp:mouse(NSEventTypeLeftMouseUp,handle,1)];
        if(b.grid.end()!=24 || b.index()!=0 || b.selectedCount()!=3)throw Problem("scrollbar selection");
        key(NSEndFunctionKey);
        if(b.grid.end()!=24 || b.index()!=23 || b.grid.scroll<=0)throw Problem("grid reveal");
        key(NSHomeFunctionKey);
        if(b.grid.scroll!=0)throw Problem("grid return");
        clickTile(2,1,NSEventModifierFlagShift);
        key('c');key(NSEndFunctionKey);
        if(b.left()!=0 || b.right()!=2)throw Problem("comparison selection end");
        key(NSHomeFunctionKey);
        if(b.left()!=0 || b.right()!=1)throw Problem("comparison skip fixed");
        key(NSRightArrowFunctionKey);
        if(b.left()!=0 || b.right()!=2)throw Problem("fixed left on advance");
        key(NSUpArrowFunctionKey);
        if(b.left()!=2 || b.right()!=1)throw Problem("candidate within selection");
        key('g');clickTile(4,1,0);clickTile(0,1,0);
        key('c');key(NSRightArrowFunctionKey);key(NSUpArrowFunctionKey);
        if(b.left()!=2 || b.right()!=3)throw Problem("candidate advance");
        key('\r');if(b.split() || b.inGrid() || b.index()!=3)throw Problem("enter single");
        key('g');key('d');
        wait([&]{return !b.inGrid() && b.raw && _frame && _frame->quality==Quality::Develop;});
        auto idle=[&]{
            wait([&]{return !_saving;});
            if(_saveError.length)throw Problem(_saveError.UTF8String);
        };
        auto tool=[&](int i){
            auto a=_controls->buttons[i];
            if(a.hidden || !a.enabled || ![a sendAction:a.action to:a.target])
                throw Problem(std::format("review control {} unavailable",i));
        };
        auto check=[&](int i,Mark expected){
            if(!b.at(i) || b.review(b.at(i)).tags.mark()!=expected)
                throw Problem(std::format("wrong mark on visible photo {}",i));
        };
        auto ready=[&]{wait([&]{return _frame && _frame==b.visible().frame && !b.images.queued();});};
        key('d');key('g');key(NSHomeFunctionKey);wait(gridReady);
        tool(Protect);key('x');check(0,{});tool(Protect);
        key('[');idle();
        if((b.canUndo(false) && !b.navigationStep(false)) || fs::exists(gallery/"Nikon-01.xmp"))
            throw Problem("unrated decrement wrote XMP");
        tool(WithJpeg);
        if(b.count()!=1 || b.total()!=24 || b.current()->path!=rawPath)throw Problem("filter paired original");
        key(' ',NSEventModifierFlagShift);ready();
        if(b.inGrid() || !b.showingJpeg() || b.display()->path!=jpgPath)throw Problem("switch companion");
        key('p');key('5');key('8');
        if(!_saving || [self mayLeave])throw Problem("pending XMP close guard");
        idle();check(0,{5,3,1});
        if(b.review(b.display()).tags!=alpha::Tags{})throw Problem("independent JPEG mark");
        save(1366,768,@"paired-jpeg.png");
        [self use:ShowOriginal];ready();
        if(b.showingJpeg() || !_buttons[ShowOriginal].active)throw Problem("RAW toolbar switch");
        [self use:ShowJpeg];ready();
        if(!b.showingJpeg() || !_buttons[ShowJpeg].active)throw Problem("JPEG toolbar switch");
        key(' ',NSEventModifierFlagShift);ready();
        if(b.showingJpeg() || b.display()->path!=rawPath)throw Problem("return to original");
        for(int i=0;i<3;++i)key('z',NSEventModifierFlagCommand);
        idle();check(0,{});
        tool(WithJpeg);key('g');wait(gridReady);
        // Submit a rapid sequence without draining the writer between keys.
        key('p');key('5');key('8');idle();check(0,{5,3,1});
        clickTile(1,1,0);wait(gridReady);
        tool(Reject);tool(Stars0+2);tool(Color0+1);idle();check(1,{2,1,-1});
        clickTile(2,1,0);clickTile(4,1,NSEventModifierFlagShift);wait(gridReady);
        if(b.selectedCount()!=3 || !b.batch())throw Problem("batch scope in grid");
        key('p');tool(Stars0+4);key('v');key('v');key('8');idle();
        for(int i=2;i<=4;++i)check(i,{4,3,1});
        tool(UndoMark);idle();
        for(int i=2;i<=4;++i)check(i,{4,0,1});
        tool(RedoMark);idle();
        for(int i=2;i<=4;++i)check(i,{4,3,1});
        key('e');ready();
        if(b.batch())throw Problem("unexpected film batch");
        tool(Selected);key('9');idle();check(2,{4,4,1});check(4,{4,4,1});
        save(1366,768,@"marks-single.png");
        tool(OnlyThis);key('1');idle();check(2,{1,4,1});check(4,{4,4,1});
        key('z',NSEventModifierFlagCommand);idle();
        key('z',NSEventModifierFlagCommand);idle();check(2,{4,3,1});check(4,{4,3,1});
        key('g');wait(gridReady);
        save(1366,768,@"marks-grid.png");
        clickTile(0,1,0);wait(gridReady);key('c');
        wait([&]{return _frame && _peerFrame && !b.images.queued();});
        key('3');idle();check(0,{5,3,1});check(1,{3,1,-1});
        key('z',NSEventModifierFlagCommand);idle();check(1,{2,1,-1});
        key(NSPageDownFunctionKey);key(NSRightArrowFunctionKey);
        wait([&]{return _frame && _peerFrame && !b.images.queued();});
        if(b.left()!=0 || b.right()!=12)throw Problem("compare different RAWs");
        key('x');key('2');key('6');idle();check(0,{5,3,1});check(12,{2,1,-1});
        save(1366,768,@"marks-compare.png");
        for(int i=0;i<3;++i)key('z',NSEventModifierFlagCommand);
        idle();check(12,{});
        key('g');wait(gridReady);
        tool(FlagKeep);if(b.count()!=4)throw Problem("keep only");
        tool(FlagNone);if(b.count()!=23)throw Problem("inclusive flag mask");
        tool(FlagNone);tool(AtLeast1+3);tool(MatchRed+2);
        if(b.count()!=4 || b.total()!=24)throw Problem("combined filters");
        wait(gridReady);save(1366,768,@"filtered.png");
        key('f',NSEventModifierFlagCommand);
        auto editor=[_controls->search currentEditor];
        if(!editor)throw Problem("search focus");
        [editor insertText:@"NiKoN-04"];
        wait([&]{return b.count()==1 && b.current()->path.filename()=="Nikon-04.NEF";});
        [self.window makeFirstResponder:self];
        key('l',NSEventModifierFlagCommand);
        if(b.count()!=24 || !b.paused())throw Problem("pause filters");
        key('l',NSEventModifierFlagCommand);wait(gridReady);
        if(b.count()!=1 || b.paused())throw Problem("restore filters");
        key('x');idle();
        if(b.count() || _frame || b.selectedCount())throw Problem("empty filtered selection");
        save(720,510,@"empty-filter.png");
        key('z',NSEventModifierFlagCommand);idle();wait(gridReady);
        if(b.count()!=1)throw Problem("undo filtered out");
        check(0,{4,3,1});
        tool(ResetFilters);if(b.count()!=24 || _controls->search.stringValue.length)throw Problem("reset filters");
        key(NSHomeFunctionKey);wait(gridReady);
        if(_controls->buttons[QuickMark].hidden || !_controls->buttons[Keep].hidden)
            throw Problem("compact marking menu");
        save(720,510,@"marks-compact.png");
        key('p',NSEventModifierFlagCapsLock|NSEventModifierFlagShift);
        if(b.index()!=0)throw Problem("shift must invert caps lock");
        key('p',NSEventModifierFlagCapsLock);
        if(b.index()!=1)throw Problem("advance on unchanged flag");
        key('u',NSEventModifierFlagShift);idle();
        if(b.index()!=2)throw Problem("advance after marking");
        key('z',NSEventModifierFlagCommand);idle();
        tool(ReverseOrder);if(!b.reversed())throw Problem("reverse sequence");
        tool(ReverseOrder);
        tool(FlagKeep);key(NSEndFunctionKey);wait(gridReady);
        auto anchor=b.current()->path;
        key(NSF5FunctionKey);
        wait([&]{return !_scanning && b.count()==4 && _frame;});
        if(b.current()->path!=anchor || !b.filter().selected(1))throw Problem("lost filter or anchor on refresh");
        if(b.canUndo(false) || _controls->buttons[UndoMark].enabled || _controls->buttons[RedoMark].enabled)
            throw Problem("history survived folder reload");
        tool(ResetFilters);key(NSHomeFunctionKey);wait(gridReady);
        check(0,{5,3,1});check(1,{2,1,-1});
        for(int i=2;i<=4;++i)check(i,{4,3,1});
        check(5,{});
        key('a',NSEventModifierFlagCommand|NSEventModifierFlagOption);
        if(b.selectedCount()!=4 || !b.picked(0) || b.picked(1))throw Problem("flagged selection");
        key('a',NSEventModifierFlagCommand);
        key('d',NSEventModifierFlagCommand|NSEventModifierFlagOption|NSEventModifierFlagShift);
        if(b.selectedCount()!=4 || b.picked(1))throw Problem("reduce to flagged");
        key('d',NSEventModifierFlagCommand|NSEventModifierFlagShift);
        if(b.selectedCount()!=1)throw Problem("primary only");
        for(int w:{720,821,822,929,930,1019,1020,1060,1138,1239,1240,1366}){
            [server.window setContentSize:NSMakeSize(w,510)];[server arrange];
            checkControls();
        }
        for(int i=0;i<5;++i)if(!fs::is_regular_file(fs::path(b.at(i)->path).replace_extension(".xmp")))
            throw Problem("missing XMP after reopen");
        if(Input(rawPath).version()!=rawVersion || Input(jpgPath).version()!=jpegVersion)
            throw Problem("modified original or JPEG");
        key('e');
        for(int w:{720,821,822,929,930,1019,1020,1060,1139,1140,1239,1240,1366}){
            [server.window setContentSize:NSMakeSize(w,510)];[server arrange];
            checkControls();
        }
        [self openURL:jpegURL];
        wait([&]{return !_scanning && _frame && b.count()==24;});
        if(!b.showingJpeg() || b.current()->path!=rawPath || b.display()->path!=jpgPath)
            throw Problem("direct companion open");
        check(b.index(),{5,3,1});
        // Only publish the tiny synthetic sidecar created by this check.
        Input packet(gallery/"Nikon-01.xmp");
        if(packet.version().size>4096)throw Problem("unexpected synthetic sidecar size");
        constexpr char digits[]="0123456789abcdef";
        std::cout<<"INTEROP-APP ";
        for(auto byte:packet.read(0,size_t(packet.version().size)))
            std::cout<<digits[byte>>4]<<digits[byte&15];
        std::cout<<std::endl;
        // Drive the same six files, selection and seven viewport states as
        // the original c2ui/WARP driver. Never mark a downloaded original.
        auto compareDir=fs::path(output.fileSystemRepresentation)/"parity";
        fs::create_directories(compareDir);
        std::ofstream geometry(compareDir/"geometry.csv"),states(compareDir/"states.csv");
        auto roll=gallery.parent_path()/"gallery";
        if(!fs::create_directories(roll))throw Problem("cannot create reference roll");
        for(int i=1;i<=3;i++){
            auto dir=fs::path(samples.fileSystemRepresentation);
            fs::copy_file(dir/"iss030e122639.NEF",roll/std::format("Nikon-{:02}.NEF",i));
            fs::copy_file(dir/"IMG_0483_craw.CR3",roll/std::format("Canon-{:02}.CR3",i));
        }
        if(b.inGrid() || b.split())[self changeMode:alpha::Mode::Single];
        [self openURL:[NSURL fileURLWithFileSystemRepresentation:roll.c_str() isDirectory:YES relativeToURL:nil]];
        wait([&]{return !_scanning && b.count()==6 && _frame && !b.images.queued();});
        // Start both hosts with the same explicit Canon -> Nikon visit,
        // independent of which directory entry finished loading first.
        [self showIndex:3];key(NSHomeFunctionKey);
        if(!b.navigationStep(false))throw Problem("missing navigation history");
        tool(UndoMark);
        if(b.index()!=3 || _saving)throw Problem("navigation back modified a sidecar");
        tool(RedoMark);
        if(b.index()!=0 || _saving || b.canUndo(true))throw Problem("navigation forward");
        auto scene=[&](const char* name,int w=1366,int h=768){
            [server.window setContentSize:NSMakeSize(w,h)];[server arrange];
            idle();
            // Request the same settled preview the normal detail timer uses.
            // Keep the screenshot independent of the host decoding speed.
            if(!b.inGrid()){b.detail(true);[server updatePhoto];}
            wait([&]{
                if(b.inGrid())return gridReady();
                if(!_frame || _frame!=b.visible().frame || b.images.queued() ||
                    (b.split() && (!_peerFrame || _peerFrame!=b.visible(true).frame)))return false;
                for(int i=b.first();b.slots() && i<std::min(b.first()+b.slots()+1,b.count());++i)
                    if(!b.images.get(b.at(i),Quality::Thumb).frame)return false;
                return true;
            });
            if(!b.inGrid()){
                [server fullHistogram];
                wait([&]{return !_histogram.sampled && _frame &&
                    _histogram.count==uint64_t(_frame->w)*_frame->h;});
            }
            _notice=nil;++_noticeVersion;
            [self updateButtons];
            save(w,h,[NSString stringWithFormat:@"parity/%s.png",name]);
            auto& view=*_desktop;
            if(!b.current() || view.hits().size()<30)throw Problem("incomplete UI capture");
            // Measure the actual draw rectangles, including the NSView
            // origins. These are independent of the shared Layout boxes.
            auto picture=[&](bool peer)->Box{
                if(b.inGrid() || (peer && !b.split()))return {};
                auto surface=peer?_peerSurface:_surface;
                auto area=surface?surface.frame:b.split()?_layout.pane(peer?!b.activeLeft():b.activeLeft()):_layout.canvas;
                auto r=[server drawableRect:peer];
                float scale=float(b.view.scale);
                return {float(NSMinX(area))+r.x/scale,float(NSMinY(area))+r.y/scale,r.w/scale,r.h/scale};
            };
            auto capture=view.layout;
            capture.image=picture(false);capture.otherImage=picture(true);
            size_t nativeHits=0;
            for(const auto& h:view.hits()){
                if(!h.enabled || !h.box.valid() || h.action.id==Cmd::None)continue;
                NSPoint point=NSMakePoint(h.box.cx(),h.box.cy());
                auto target=[server hitTest:[server convertPoint:point toView:server.superview]];
                bool ok=false;
                if(h.action.id==Cmd::Select)
                    ok=target==server && [server thumbnailAt:point]==h.action.value;
                else if(h.action.id==Cmd::SwitchSide)
                    ok=target==server && (point.x<NSMidX(_layout.canvas))!=b.activeLeft();
                else if(h.action.id==Cmd::Search)
                    ok=target==_controls->search || [target isDescendantOf:_controls->search];
                else if([target isKindOfClass:ARButton.class]){
                    auto a=(ARButton*)target;
                    ok=a.enabled && a.command==h.action.id && a.argument==h.action.value;
                }
                if(!ok)throw Problem(std::format("{} native hit mismatch for command {} argument {} at {},{}",
                    name,int(h.action.id),h.action.value,point.x,point.y));
                ++nativeHits;
            }
            std::cout<<"Native hits "<<name<<" "<<nativeHits<<std::endl;
            parity::record(geometry,name,capture,view.hits());
            auto mark=view.m.mark();
            states<<name<<','<<b.current()->path.filename().string()<<','
                  <<(b.split()?b.at(b.other())->path.filename().string():"-")<<','
                  <<b.count()<<','<<b.index()<<','<<b.inGrid()<<','<<view.m.pickedCount()<<','
                  <<mark.flag<<','<<mark.stars<<','<<mark.color<<'\n';
            if(!states)throw Problem("cannot write scene states");
        };
        auto clickCommand=[&](Cmd command,int value=0){
            [self updateButtons];
            for(auto& h:_desktop->hits())if(h.action.id==command && h.action.value==value && h.enabled){
                NSPoint center=NSMakePoint(h.box.cx(),h.box.cy());
                auto target=[self hitTest:[self convertPoint:center toView:self.superview]];
                if(![target isKindOfClass:ARButton.class] || ((ARButton*)target).command!=command)
                    throw Problem(std::format("wrong native hit for command {}",int(command)));
                auto a=(ARButton*)target;
                if(![a sendAction:a.action to:a.target])throw Problem("command did not dispatch");
                return;
            }
            throw Problem(std::format("missing shared command {}",int(command)));
        };
        scene("single");
        scene("compact",900,650);
        if(_desktop->scrollMax()<=0)throw Problem("missing inspector scroll range");
        _desktop->scroll(900);[self updateButtons];checkControls();
        _desktop->scroll(-900);
        scene("wide",1920,1080);
        clickCommand(Cmd::Flag,1);clickCommand(Cmd::Stars,4);clickCommand(Cmd::Color,3);
        idle();check(0,{4,3,1});
        scene("marked");
        clickCommand(Cmd::Grid);wait(gridReady);
        if(b.grid.style!=2)clickCommand(Cmd::GridDetails);
        scene("grid");
        clickCommand(Cmd::Strip);
        wait(gridReady);
        if(!_layout.slots || !_desktop->layout.film.valid())throw Problem("grid filmstrip toggle");
        auto tile=NSMakePoint(_layout.pad+_layout.pitch*1.5,NSMidY(_layout.strip));
        [self mouseDown:mouse(NSEventTypeLeftMouseDown,tile,1)];
        if(!b.inGrid() || b.index()!=1)throw Problem("grid filmstrip click");
        key(NSHomeFunctionKey);key(NSF6FunctionKey);
        if(_layout.slots || b.index() || !_film)throw Problem("independent grid filmstrip");
        clickCommand(Cmd::GridLarger);clickCommand(Cmd::GridSmaller);
        if(b.grid.size!=194 || !b.mode(alpha::Mode::Pair,3))throw Problem("parity pair setup");
        [self arrange];[self changed];scene("compare");
        clickCommand(Cmd::Single);clickCommand(Cmd::FlagFilter,1);
        if(b.count()!=1)throw Problem("parity filter");
        scene("filtered");
        clickCommand(Cmd::HistChannel);
        if(_desktop->channelIndex()!=1)throw Problem("RGB channel");
        clickCommand(Cmd::Preset,1);
        if(!_desktop->m.grade() || _histogramGrade==0)throw Problem("preset preview");
        clickCommand(Cmd::ResetGrade);
        if(_desktop->m.grade() || _histogramGrade)throw Problem("reset preview");
        clickCommand(Cmd::Look,1);
        wait([&]{return _frame && _frame->quality==Quality::Develop && _desktop->m.grade();});
        if(_renderer && ![self captureCanvas:NO])throw Problem("camera look");
        clickCommand(Cmd::ResetGrade);
        if(_desktop->m.grade() || b.raw)throw Problem("reset camera look");
        std::cout<<"PASS shared C++ commands through native hit tests, inspector scroll, grade and histogram\n";
        std::cout<<"PASS seven Windows parity scenes"<<std::endl;
        std::cout<<"PASS paired JPEG switch, shared RAW marks, matched filter, unchanged originals"<<std::endl;
        std::cout<<"PASS AppKit flags, stars, colors, grid/film/pair scope, filter/search, undo, XMP reopen"<<std::endl;
        std::cout<<"PASS grid, selection, scroll, dual Metal comparison, side activation, linked zoom and pan, promotion, exit"<<std::endl;
        std::cout<<"PASS AppKit open, 64 arrows, double click, pan, pin, zoom, film strip selection, cancelled scan, renderer "
                 <<(_renderer?"Metal":"Core Graphics")<<", drawable submissions "<<_presented<<std::endl;
        return YES;
    }catch(const std::exception& e){
        std::cerr<<e.what()<<" count="<<b.count()<<" skipped="<<_skipped<<std::endl;
        return NO;
    }
}
@end
