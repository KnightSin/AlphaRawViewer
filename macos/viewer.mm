#include "viewer.hpp"
#include "review_controls.hpp"
#include "renderer.hpp"
#include "perf/trace.hpp"
#import <MetalKit/MetalKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <iostream>
#include <dirent.h>
#include <cerrno>

using namespace c2;
using namespace ui;
namespace {
#ifdef ALPHA_TRACE
bool diagnostic(NSString* label){
    static auto group=NSProcessInfo.processInfo.environment[@"ALPHA_REVIEW_TRACE"];
    return [group isEqualToString:label];
}
#else
#define diagnostic(label) false
#endif
enum Tool {Folder,File,Refresh,Grid,Single,Compare,Embedded,Raw,Fit,Actual,Minus,Plus,Pin,
           FocusTool,Film,Side,Full,Prev,Next,Welcome,Details,Swap,Promote,ShowOriginal,ShowJpeg,ToolCount};
bool companionTools(const Browser& b,double width){
    return width>=1140 && b.hasCompanions() && !b.inGrid() && !b.split();
}
constexpr auto sizes=std::array{30,30,30,30,30,30,70,70,42,50,26,26,30,30,30,30,30};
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

@interface ARViewer () <MTKViewDelegate,NSDraggingDestination,NSSearchFieldDelegate>
- (void)arrange;
- (void)updatePhoto;
- (void)updateButtons;
- (void)trim;
- (void)changed;
- (void)performReview:(id)sender;
- (void)companion:(id)sender;
- (void)openURL:(NSURL*)url refresh:(BOOL)refresh;
- (void)notify:(NSString*)notice;
- (void)markHistory:(BOOL)redo;
@end

@implementation ARViewer {
    std::unique_ptr<Browser> _browser;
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
    NSString* _folder;
    Token _cancel;
    dispatch_queue_t _scanner;
    dispatch_source_t _pressure;
    NSUInteger _generation,_presented;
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
    self=[super initWithFrame:frame];
    if(!self)return nil;
    _sidebar=_film=_filterBar=YES;_simpleGridStyle=1;
    _writer=dispatch_queue_create("cn.letmeseesee.alpha.xmp",DISPATCH_QUEUE_SERIAL);
    _scanner=dispatch_queue_create("cn.letmeseesee.alpha.scan",DISPATCH_QUEUE_SERIAL);
    __weak ARViewer* weak=self;
    auto pending=std::make_shared<std::atomic_bool>(false);
    _browser=std::make_unique<Browser>([weak,pending]{
        if(pending->exchange(true))return;
        auto queued=pending;
        __weak ARViewer* viewer=weak;
        dispatch_async(dispatch_get_main_queue(),^{
            *queued=false;
#ifdef ALPHA_TRACE
            if(diagnostic(@"unchanged")){
                ARViewer* target=viewer;
                if(!target || (target->_frame && target->_frame==target->_browser->visible().frame))return;
            }
#endif
            // Keep thumbnail and primary-frame updates in the same AppKit
            // display pass. Strip-only invalidations during startup can stall
            // the first few Metal drawables. setPhoto skips unchanged frames.
            [viewer updatePhoto];
        });
    });
    _pressure=dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE,0,
        DISPATCH_MEMORYPRESSURE_WARN|DISPATCH_MEMORYPRESSURE_CRITICAL,dispatch_get_main_queue());
    if(_pressure){
        dispatch_source_set_event_handler(_pressure,^{[weak trim];});
        dispatch_resume(_pressure);
    }
    auto device=MTLCreateSystemDefaultDevice();
    if(device){
        try {
            _renderer=std::make_unique<alpha::Renderer>(device);
            _surface=[self makeSurface:device];
        }catch(const std::exception& e){NSLog(@"Metal: %s",e.what());}
    }
    NSArray* labels=@[@"打开文件夹",@"打开照片",@"刷新",@"网格",@"单张",@"双图对比",@"机内预览",@"RAW预览",
        @"适应",@"100%",@"缩小",@"放大",@"保留缩放和位置",@"查看焦点",@"胶片带",@"拍摄信息",@"全屏",
        @"上一张",@"下一张",@"打开文件夹",@"详细参数",@"交换左右",@"Y → X",@"RAW",@"JPG"];
    NSArray* icons=@[@"folder",@"photo",@"arrow.clockwise",@"square.grid.3x3.fill",@"rectangle",@"compareXY",
        @"",@"",@"",@"",@"minus",@"plus",@"pin",@"viewfinder",@"rectangle.bottomthird.inset.filled",
        @"sidebar.right",@"arrow.up.left.and.arrow.down.right",@"chevron.left",@"chevron.right",@"",@"gridDetails",
        @"arrow.left.arrow.right",@"",@"",@""];
    NSArray* keys=@[@"⌘O",@"⇧⌘O",@"F5",@"G",@"E",@"C  ·  至少需要两张照片",@"D",@"D",@"⌘0",@"Z",@"−",@"+",
        @"K",@"J",@"F6",@"F8",@"F",@"←",@"→",@"⌘O",@"J  ·  轮换网格样式",@"↓ / S",@"↑  ·  将右图固定到左侧，继续对比",
        @"查看 RAW 原片    ⇧空格",@"查看同拍 JPEG，共用 RAW 选片标记    ⇧空格"];
    NSAssert(labels.count==ToolCount && icons.count==ToolCount && keys.count==ToolCount,@"toolbar mapping");
    for(int i=0;i<ToolCount;++i){
        auto button=[[ARButton alloc] initWithFrame:NSZeroRect];
        button.bordered=NO;button.title=labels[i];button.glyph=icons[i];
        button.toolTip=[NSString stringWithFormat:@"%@    %@",labels[i],keys[i]];
        [button setAccessibilityLabel:labels[i]];
        button.tag=i;button.target=self;button.action=@selector(performTool:);
        button.floating=i==Prev || i==Next;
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
    _closed=YES;
    if(_cancel)*_cancel=true;
    if(_pressure)dispatch_source_cancel(_pressure);
    _surface.delegate=nil;_peerSurface.delegate=nil;
    _browser->images.stop();
    if(_saving)dispatch_sync(_writer,^{});
}
- (void)trim {if(!_closed)_browser->images.trimIdle();}

- (void)placeSurfaces {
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
    _surface.frame=frame;
    _surface.hidden=!_frame || !_renderer || b.inGrid();
    if(b.split())_peerSurface.frame=_layout.pane(!b.activeLeft());
    else _peerSurface.hidden=YES;
}
- (void)arrange {
    if(!_browser || !_controls)return;
    const auto size=self.bounds.size;
    auto& b=*_browser;
    _layout.arrange(size,_sidebar,_film,b.inGrid(),_filterBar);
    b.sizeGrid(_layout.canvas.size.width,_layout.canvas.size.height);
    b.strip(_layout.slots);
    [self placeSurfaces];
    _surface.needsDisplay=YES;_peerSurface.needsDisplay=YES;
    bool compact=size.width<822;
    for(int i:{Embedded,Raw}){
        NSString* icon=compact?(i==Embedded?@"photo.on.rectangle":@"camera.aperture"):@"";
        if(![_buttons[i].glyph isEqualToString:icon]){_buttons[i].glyph=icon;_buttons[i].needsDisplay=YES;}
    }
    CGFloat x=size.width<1020?10:182;
    for(int i=0;i<=Full;++i){
        if(i==Embedded && companionTools(b,size.width)){
            x+=6;
            for(int j:{ShowOriginal,ShowJpeg}){
                _buttons[j].frame=rect(x,7,42,26);
                x+=45;
            }
        }
        if(i==Film)x=std::max(x,size.width-108);
        if(i==Grid || i==Embedded || i==Fit || i==Minus || i==Pin)x+=compact?2:6;
        auto w=compact && (i==Raw || i==Embedded)?28:sizes[i];
        _buttons[i].frame=rect(x,7,w,26);
        x+=w+3;
    }
    [_controls arrange:_layout browser:b right:NSMinX(_buttons[Film].frame)];
    auto mid=std::floor(NSMidX(_layout.tools));
    auto details=rect(NSMinX(_buttons[Embedded].frame),7,136,26);
    _buttons[Details].frame=details;
    if(b.inGrid()){
        _buttons[Minus].frame=rect(NSMaxX(details)+9,7,sizes[Minus],26);
        _buttons[Plus].frame=rect(NSMaxX(details)+12+sizes[Minus],7,sizes[Plus],26);
    }
    _buttons[Swap].frame=rect(mid-44,44,32,26);
    _buttons[Promote].frame=rect(mid-8,44,52,26);
    auto y=NSMidY(_layout.canvas)-24;
    _buttons[Prev].frame=rect(9,y,28,48);
    _buttons[Next].frame=rect(_layout.canvas.size.width-37,y,28,48);
    _buttons[Welcome].frame=rect(NSMidX(_layout.canvas)-63,y+51,126,32);
    [self updateButtons];
    self.needsDisplay=YES;
}
- (void)viewDidMoveToWindow {[super viewDidMoveToWindow];[self arrange];}
- (void)viewDidChangeBackingProperties {[super viewDidChangeBackingProperties];[self arrange];}
- (void)setFrameSize:(NSSize)size {[super setFrameSize:size];[self arrange];}
- (void)mtkView:(MTKView*)view drawableSizeWillChange:(CGSize)size {view.needsDisplay=YES;}
- (c2::Box)drawableRect:(BOOL)peer {
    auto v=peer?_browser->otherView():_browser->view;
    auto r=v.rect();
    return {float(r.x*v.scale),float(r.y*v.scale),float(r.w*v.scale),float(r.h*v.scale)};
}
- (void)drawInMTKView:(MTKView*)view {
    if(_closed || _browser->inGrid())return;
    bool peer=view==_peerSurface;
    auto& renderer=peer?_peerRenderer:_renderer;
    auto& frame=peer?_peerFrame:_frame;
    if(!renderer || !frame || (peer && !_browser->split()))return;
    auto drawable=view.currentDrawable;
    PROBE_TIME(drawable);
    if(!drawable)return;
    if(!renderer->draw(frame,[self drawableRect:peer],drawable.texture,drawable)){
        renderer.reset();view.hidden=YES;
        if(peer)_peerFallback=image(frame);else _fallback=image(frame);
        self.needsDisplay=YES;
    }else if(peer)++_peerPresented;
    else {
        ++_presented;
#ifdef ALPHA_PERF
        onSubmit(self.window,*_browser,_scanning,_frame);
#endif
    }
}
- (void)setPhoto:(FramePtr)frame {
    if(_frame==frame)return;
    _frame=std::move(frame);
    if(_frame){
        auto hit=_recentHistograms.find(_frame->serial);
        if(hit!=_recentHistograms.end())_histogram=hit->second;
        else {
            _histogram.sample(*_frame);
            if(_recentHistograms.size()>=128)_recentHistograms.clear();
            _recentHistograms.emplace(_frame->serial,_histogram);
        }
    }
    _fallback=_renderer?nil:image(_frame);
    _surface.hidden=!_frame || !_renderer || _browser->inGrid();
    if(!_frame && _renderer)_renderer->clear();
    _surface.needsDisplay=YES;
}
- (void)updateButtons {
    auto& b=*_browser;
    auto p=b.current();
    for(int i=0;i<ToolCount;++i){
        auto a=_buttons[i];
        bool enabled=bool(p) || i==Folder || i==File || i==Welcome || i==Side || i==Film || i==Full;
        bool active=false,hidden=false;
        switch(i){
        case Refresh:enabled=bool(_url);break;
        case ShowOriginal:case ShowJpeg:
            hidden=!companionTools(b,self.bounds.size.width);
            enabled=b.paired(p);
            active=enabled && (i==ShowJpeg)==b.showingJpeg();
            break;
        case Grid:active=b.inGrid();break;
        case Single:active=!b.split() && !b.inGrid();break;
        case Compare:enabled=b.count()>=2;active=b.split();break;
        case Details:hidden=!b.inGrid();active=b.grid.style==2;break;
        case Swap:case Promote:hidden=!b.split();enabled=b.split();break;
        case Embedded:case Raw:
            enabled=p && p->meta.raw;
            active=enabled && !b.showingJpeg() && ((i==Raw)==b.wantsRaw());
            if(i==Embedded){
                auto title=p && p->meta.rawPreviewOnly?@"快速预览":@"机内预览";
                if(![a.title isEqualToString:title])a.title=title;
            }
            break;
        case Fit:active=p && !b.view.zoom;break;
        case Actual:active=p && b.view.zoom==1;break;
        case Pin:active=b.keepZoom;break;
        case FocusTool:
            enabled=p && !b.showingJpeg() && p->meta.focus.normalized(p->meta.orientation,p->meta.width,p->meta.height).has_value();
            active=_beforeFocus.has_value();break;
        case Film:active=_film && !b.inGrid();enabled=!b.inGrid() && self.bounds.size.height>=510;break;
        case Side:active=_layout.panel.size.width>0;enabled=self.bounds.size.width>=930;break;
        case Full:active=bool(self.window.styleMask&NSWindowStyleMaskFullScreen);break;
        case Prev:hidden=b.inGrid() || b.split() || b.index()<=0;break;
        case Next:hidden=b.inGrid() || b.split() || b.index()+1>=b.count();break;
        case Welcome:hidden=b.total()>0||_scanning;active=YES;break;
        }
        if(b.inGrid()){
            if((i>=Embedded && i<=Actual) || i==Pin || i==FocusTool)hidden=true;
            if(i==Minus)enabled=b.grid.size>114;
            if(i==Plus)enabled=b.grid.size<372;
        }
        if(a.hidden!=hidden)a.hidden=hidden;
        if(a.enabled!=enabled)a.enabled=enabled;
        if(a.active!=active){a.active=active;a.needsDisplay=YES;}
    }
    [_controls sync:b busy:_scanning || (!_frame && !b.batch())];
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
            _peerFallback=_peerRenderer?nil:image(_peerFrame);
            _peerSurface.hidden=!_peerFrame || !_peerRenderer;
            if(!_peerFrame && _peerRenderer)_peerRenderer->clear();
            _peerSurface.needsDisplay=YES;
        }
    }
    [self updateButtons];
    self.needsDisplay=YES;
}
- (void)changed {
    _beforeFocus.reset();
    if(_pan){_pan=NO;[NSCursor.arrowCursor set];}
    auto token=++_generation;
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
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,delay*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        ARViewer* viewer=weak;
        if(!viewer || viewer->_closed || token!=viewer->_generation)return;
        viewer->_browser->detail(true);
        [viewer updatePhoto];
    });
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,8*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        ARViewer* viewer=weak;
        if(viewer && viewer->_generation==token)[viewer trim];
    });
}
- (void)showIndex:(int)pos {
    if(_browser->select(pos))[self changed];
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
        if(_browser->hasCompanions())[self arrange];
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
    if(!refresh)_controls->search.stringValue=@"";
    _notice=nil;self.toolTip=nil;++_noticeVersion;
    if(_cancel)*_cancel=true;
    auto cancel=_cancel=std::make_shared<std::atomic_bool>(false);
    _url=url.URLByStandardizingPath;
    _scanning=YES;_skipped=0;_message=nil;_beforeFocus.reset();
    if(_pan){_pan=NO;[NSCursor.arrowCursor set];}
    _scroll=0;
    ++_generation;
    _browser->reset(refresh);_dragGrid=NO;[self arrange];
    _recentHistograms.clear();
    auto path=fs::path(_url.fileSystemRepresentation);
    _folder=nameOf(_url.hasDirectoryPath?path:path.parent_path());
    [self updatePhoto];
    [self.window makeFirstResponder:self];
    __weak ARViewer* weak=self;
    dispatch_async(_scanner,^{
        @autoreleasepool {
            auto publish=[weak,cancel](Scan&& batch,bool last){
                auto snapshot=std::make_shared<Scan>(std::move(batch));
                auto guard=cancel;
                __weak ARViewer* recipient=weak;
                dispatch_async(dispatch_get_main_queue(),^{
                    if(!*guard)[recipient acceptBatch:snapshot last:last];
                });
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


- (void)drawRect:(NSRect)dirty {
    auto& b=*_browser;
    const auto& l=_layout;
    auto p=b.current();
    auto& v=b.view;
    auto width=self.bounds.size.width;
    fill(self.bounds,0x090b0e);
    if(NSIntersectsRect(dirty,l.header)){
        fill(l.header,0x12151a);
        if(width>=1020){
            [NSApp.applicationIconImage drawInRect:rect(10,10,20,20) fromRect:NSZeroRect
                    operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
            text(@"Alpha RAW Viewer",rect(37,0,143,40),14,0xe6eaf0,NSTextAlignmentLeft,true);
        }
        auto start=NSMaxX(_buttons[b.inGrid()?Plus:FocusTool].frame)+16;
        auto end=_controls->folderEnd;
        if(end-start>80)text(_folder ?: @"",rect(start,0,end-start,40),12,0x9faabd,NSTextAlignmentRight);
    }
    if(NSIntersectsRect(dirty,l.tools)){
        double w=l.tools.size.width;
        fill(l.tools,0x0e1116);
        fill(rect(0,NSMinY(l.tools),w,1),0x2a303b);
        fill(rect(0,NSMaxY(l.tools)-1,w,1),0x232a34);
        if(b.split()){
            ui::compareBar(l,b,_problem,_peerProblem);
        }else if(p){
            auto nameWidth=std::min(w*.40,320.);
            fill(rect(10,45,nameWidth+98,24),0x171c23,4);
            auto mark=b.review(p).tags.mark(b.colors);
            double right=nameWidth+8;
            if(mark.stars){
                ui::stars(rect(right-60,45,60,24),mark.stars,12);
                right-=12*mark.stars+6;
            }
            if(mark.color){fill(rect(right-11,52,10,10),ui::swatches[mark.color],5);right-=17;}
            if(mark.flag){
                text(mark.flag>0?@"✓":@"×",rect(right-18,40,17,34),13,
                     mark.flag>0?ui::flagInk[0]:ui::flagInk[2],NSTextAlignmentCenter,true);
                right-=18;
            }
            text(nameOf(b.display()->path),rect(18,45,right-20,24),12,0xe6eaf0,NSTextAlignmentLeft,true);
            text([NSString stringWithFormat:@"%d / %d",b.index()+1,b.count()],
                rect(12+nameWidth,45,89,24),11,0xb4c0d3,NSTextAlignmentRight);
            NSString* mode=@"正在读取…";
            if(_frame){
                if(b.showingJpeg())mode=@"同拍 JPEG · 标记写入 RAW 旁的 XMP";
                else if(_frame->quality==Quality::Develop && !_frame->reducedRaw)mode=@"RAW 显影";
                else if(b.wantsRaw() && !_problem.length)mode=@"正在显影…";
                else if(_frame->quality==Quality::Full)mode=p->meta.raw?@"机内预览 · 全尺寸":@"JPEG · 全尺寸";
                else mode=p->meta.raw && !p->meta.rawPreviewOnly?@"机内预览":@"快速预览";
            }
            text(_problem.length? _problem:mode,
                rect(nameWidth+122,40,w-nameWidth-302,34),12,_problem.length?0xf4bb52:0x9faabd);
            double zoom=v.zoom?v.zoom:v.fitZoom();
            auto percent=[NSString stringWithFormat:@"%@%.1f%%",v.zoom?@"":@"适应  ",zoom*100];
            if(b.keepZoom)percent=[@"固定  ·  " stringByAppendingString:percent];
            text(percent,rect(w-178,40,164,34),12,b.keepZoom?0x96c0ff:0xc1ccde,NSTextAlignmentRight);
        }else text(@"单张浏览",rect(15,40,130,34),12,0xaebacd);
    }
    if(NSIntersectsRect(dirty,l.canvas)){
        if(b.inGrid() && p){
            ui::contactSheet(l,b,dirty,_frame,_problem.length>0);
        }else if(b.split()){
            auto active=l.pane(b.activeLeft());
            fill(NSInsetRect(active,-2,-2),0x5798ff);
            fill(active,0x090b0e);
            for(bool peer:{false,true}){
                auto area=l.pane(peer?!b.activeLeft():b.activeLeft());
                auto vp=peer?b.otherView():b.view;
                auto snapshot=peer?_peerSnapshot:_snapshot;
                auto fallback=peer?_peerFallback:_fallback;
                [NSGraphicsContext saveGraphicsState];NSRectClip(area);
                if(snapshot)[snapshot drawInRect:area fromRect:NSZeroRect operation:NSCompositingOperationCopy
                    fraction:1 respectFlipped:YES hints:nil];
                else if(fallback){
                    auto r=vp.rect();
                    [fallback drawInRect:rect(area.origin.x+r.x,area.origin.y+r.y,r.w,r.h) fromRect:NSZeroRect
                        operation:NSCompositingOperationCopy fraction:1 respectFlipped:YES hints:nil];
                }else if(!(peer?_peerFrame:_frame)){
                    auto reason=peer?_peerProblem:_problem;
                    text(reason.length?reason:@"正在加载预览…",NSInsetRect(area,12,0),12,
                         reason.length?0xf4bb52:0x9faabd,NSTextAlignmentCenter);
                }
                [NSGraphicsContext restoreGraphicsState];
            }
        }else if(_snapshot){
            [_snapshot drawInRect:l.canvas fromRect:NSZeroRect operation:NSCompositingOperationCopy
                         fraction:1 respectFlipped:YES hints:nil];
        }else if(_frame && !_renderer){
            [NSGraphicsContext saveGraphicsState];NSRectClip(l.canvas);
            auto r=v.rect();
            [_fallback drawInRect:rect(r.x,l.canvas.origin.y+r.y,r.w,r.h) fromRect:NSZeroRect
                   operation:NSCompositingOperationCopy fraction:1 respectFlipped:YES hints:nil];
            [NSGraphicsContext restoreGraphicsState];
        }else if(!_frame){
            double y=NSMidY(l.canvas),w=l.canvas.size.width;
            NSString* message=p?_problem:b.total() && b.filter().active()?@"没有符合筛选条件的照片":_message;
            if(!message.length)message=_scanning?@"正在读取照片…":p?@"正在加载预览…":@"打开照片或文件夹";
            text(message,rect(48,y-45,w-96,28),16,0xe6eaf0,NSTextAlignmentCenter,true);
            if(!p && !_scanning)text(b.total()?@"点击「全部」清除筛选，或按 ⌘L 暂停筛选":@"将 RAW、JPEG 或文件夹拖到此处",rect(40,y-14,w-80,24),12,0x9faabd,NSTextAlignmentCenter);
        }
    }
    if(!diagnostic(@"blank-panel") && NSIntersectsRect(dirty,l.panel)){
        ui::panel(l,p,_frame,_histogram,b);
    }
    if(!diagnostic(@"blank-bar") && NSIntersectsRect(dirty,l.filters))[_controls drawStrip:l browser:b];
    if(!diagnostic(@"blank-film") && NSIntersectsRect(dirty,l.strip))ui::film(l,b);
    if(NSIntersectsRect(dirty,l.footer)){
        auto y=l.footer.origin.y;
        fill(l.footer,0x12151a);fill(rect(0,y,width,1),0x2a303b);
        NSString* source=_scanning?@"正在扫描…":[NSString stringWithFormat:@"%d 张照片",b.total()];
        if(b.filter().active())source=[NSString stringWithFormat:@"筛选  %d / %d 张",b.count(),b.total()];
        if(b.selectedCount()>1)source=[source stringByAppendingFormat:@"    已选 %d 张",b.selectedCount()];
        else if(_skipped)source=[source stringByAppendingFormat:@"    已跳过 %d 张",_skipped];
        double start=NSMaxX(_controls->buttons[RedoMark].frame)+9;
        double hintX=start+(width<930?144:183);
        text(source,rect(start,y,hintX-start-6,26),11,_skipped?0xf4bb52:0xacb8c9);
        NSString* hint=b.inGrid()?@"⌘ 增减    Shift 连选    P 留用    U 无旗标    X 排除    C 对比":
            b.split()?@"联动缩放    Tab 换边    ↑ 晋升    ↓ 交换    G 网格":@"G 网格    C 对比    P 留用    X 排除    1–5 评分";
        if(b.paired(p) && !b.split())hint=b.showingJpeg()?@"⇧空格 查看 RAW    P 留用    X 排除    1–5 评分":@"⇧空格 同拍 JPEG    P 留用    X 排除    1–5 评分";
        if(b.selectedCount()>1 && !b.split())
            hint=b.batch()?[NSString stringWithFormat:@"已选 %d 张   ·   批量标记",b.selectedCount()]:@"已多选   ·   仅修改当前照片";
        auto& entry=b.review(p);
        if(!entry.problem.empty())hint=string(c2::wide(entry.problem));
        if(_notice.length)hint=_notice;
        if(_saveError.length)hint=_saveError;
        text(hint,rect(hintX,y,width-hintX-179,26),11,_saveError.length||!entry.problem.empty()?0xffbd5b:
            _notice.length?0x96c0ff:0x9faabd,NSTextAlignmentCenter);
        NSString* mode=b.inGrid()?@"网格":(_renderer && (!b.split() || _peerRenderer))?@"Metal":@"软件绘制";
        NSString* status=_saving?[NSString stringWithFormat:@"待保存 %lu 份 XMP",(unsigned long)(_saving-_progress)]:
            b.locked?@"防误标":b.paused()?@"筛选暂停":p && p->meta.raw?@"XMP 标记":@"原片只读";
        text([NSString stringWithFormat:@"%@    ·    %@",mode,status],
             rect(width-176,y,164,26),11,b.locked?0xffbd5b:0xaeb9cc,NSTextAlignmentRight);
    }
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
        [self setNeedsDisplayInRect:_layout.tools];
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
- (void)moveTo:(int)target direction:(int)direction extend:(BOOL)extend {
    auto& b=*_browser;
    auto next=b.stepTo(target,direction);
    if(extend && !b.split() && next>=0){
        b.pick(alpha::Pick::Extend,next);
        [self changed];
    }else [self showIndex:next];
}
- (void)step:(int)steps {
    [self moveTo:_browser->index()+steps direction:steps extend:NO];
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
        case Refresh:if(_url)[self openURL:_url refresh:YES];return;
        case Side:_sidebar=!_sidebar;[self arrange];break;
        case ShowOriginal:case ShowJpeg:
            if((t==ShowJpeg)!=b.showingJpeg() && b.toggleCompanion())[self changed];
            return;
        case Film:_film=!_film;[self arrange];break;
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
            if(b.showingJpeg())b.toggleCompanion();
            b.setRaw(false);if(b.wantsRaw())v.fit();b.detail(true);break;
        case Raw:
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
    if(_buttons[t].enabled && !_buttons[t].hidden)[self performTool:_buttons[t]];
}
- (void)notify:(NSString*)notice {
    _notice=notice;
    auto version=++_noticeVersion;
    [self setNeedsDisplayInRect:_layout.footer];
    __weak ARViewer* weak=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,2200*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        ARViewer* viewer=weak;
        if(!viewer || viewer->_closed || viewer->_noticeVersion!=version)return;
        viewer->_notice=nil;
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
    if(!_browser->canUndo(redo)){
        [self notify:_browser->locked?@"防误标已开启":redo?@"没有可重做的标记":@"没有可撤销的标记"];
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
        item.state=button.active?NSControlStateValueOn:NSControlStateValueOff;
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
            [self moveTo:target direction:direction extend:shift];return YES;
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
    if(!NSPointInRect(p,_layout.strip) || p.x<9)return -1;
    int cell=int((p.x-9)/_layout.pitch);
    int index=cell+_browser->first();
    return cell<_layout.slots && index<_browser->count()?index:-1;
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
    _dragGrid=NO;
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
    BOOL strip=NSPointInRect(p,_layout.strip);
    if(!strip && !NSPointInRect(p,_layout.canvas))return;
    auto dy=event.scrollingDeltaY,dx=event.scrollingDeltaX;
    bool horizontal=std::abs(dx)>std::abs(dy);
    if(_browser->inGrid()){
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
    if(!renderer->draw(peer?_peerFrame:_frame,[self drawableRect:peer],target))throw Problem("Metal screenshot failed");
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
    auto wait=[&](auto predicate){
        auto end=Clock::now()+30s;
        while(!predicate() && Clock::now()<end)
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.012]];
        if(!predicate())throw Problem("window timed out waiting for the selected image");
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
        if(_filterBar && _controls->countRect.size.width<86)throw Problem("narrow count label");
    };
    auto save=[&](int w,int h,NSString* name){
        [server.window setContentSize:NSMakeSize(w,h)];
        [server arrange];
        [server.window displayIfNeeded];
        checkControls();
        auto bounds=server.bounds;
        _snapshot=[server captureCanvas:NO];
        if(b.split())_peerSnapshot=[server captureCanvas:YES];
        _surface.hidden=YES;_peerSurface.hidden=YES;
        auto rep=[server bitmapImageRepForCachingDisplayInRect:bounds];
        [server cacheDisplayInRect:bounds toBitmapImageRep:rep];
        _snapshot=_peerSnapshot=nil;
        _surface.hidden=!_renderer || !_frame || b.inGrid();
        _peerSurface.hidden=!b.split() || !_peerRenderer || !_peerFrame;
        auto bytes=[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        if(![bytes writeToURL:[output URLByAppendingPathComponent:name] atomically:YES] ||
           bytes.length<1000)throw Problem("empty window capture");
        std::cout<<"Rendered "<<rep.pixelsWide<<" x "<<rep.pixelsHigh<<" "<<name.UTF8String<<std::endl;
    };
    try{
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
        auto cell=NSMakePoint(9+_layout.pitch*1.5,NSMidY(_layout.strip));
        [self mouseDown:mouse(NSEventTypeLeftMouseDown,cell,1)];
        if(b.index()!=1)throw Problem("film strip selection");
        key(NSF6FunctionKey);if(_layout.slots)throw Problem("film strip");
        key(NSF6FunctionKey);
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
               _frame->quality!=Quality::Thumb || _histogram.peak<=1)return false;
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
        if(b.canUndo(false) || _controls->buttons[UndoMark].enabled || _controls->buttons[RedoMark].enabled)
            throw Problem("history survived folder reload");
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
