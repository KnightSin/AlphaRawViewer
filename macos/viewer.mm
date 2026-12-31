#include "viewer.hpp"
#include "chrome.hpp"
#include "renderer.hpp"
#import <MetalKit/MetalKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <iostream>
#include <dirent.h>
#include <cerrno>

using namespace c2;
using namespace ui;
namespace {
enum Tool {Folder,File,Refresh,Embedded,Raw,Fit,Actual,Minus,Plus,Pin,FocusTool,Film,Side,Full,Prev,Next,Welcome,ToolCount};
constexpr auto sizes=std::array{30,30,30,70,70,42,50,26,26,30,30,30,30,30};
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
};
void scan(const fs::path& requested,Token cancel,const std::function<void(Scan&&,bool)>& emit){
    Scan batch;
    std::error_code ec;
    bool folder=fs::is_directory(requested,ec);
    auto dir=folder?requested:requested.parent_path();
    auto inspectOne=[&](const fs::path& path){
        try{batch.photos.push_back(inspect(path));}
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
        if(name.starts_with('.') || !supported(name))continue;
        if(entry->d_type==DT_UNKNOWN){
            std::error_code status;
            if(!fs::is_regular_file(fs::symlink_status(dir/entry->d_name,status)))continue;
        }else if(entry->d_type!=DT_REG)continue;
        if(!folder && name==seed){foundSeed=true;continue;}
        names.emplace_back(name);
    }
    entries.reset();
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
        std::atomic_size_t next=0;
        auto readBatch=[&]{
            while(!*cancel){
                auto i=next.fetch_add(1,std::memory_order_relaxed);
                if(i>=count)return;
                try{results[i]=inspect(dir/names[start+i]);}
                catch(const std::exception& e){errors[i]=e.what();}
            }
        };
        if(count<12 || readers==1)readBatch();
        else dispatch_apply(readers,queue,^(size_t){@autoreleasepool {readBatch();}});
        if(*cancel)return;
        batch.photos.reserve(count);
        for(size_t i=0;i<count;++i){
            if(results[i])batch.photos.push_back(std::move(results[i]));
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

@interface ARViewer () <MTKViewDelegate,NSDraggingDestination>
- (void)arrange;
- (void)updatePhoto;
- (void)updateButtons;
- (void)trim;
- (void)decoded;
@end

@implementation ARViewer {
    std::unique_ptr<Browser> _browser;
    std::unique_ptr<alpha::Renderer> _renderer;
    ARSurface* _surface;
    ARButton* _buttons[ToolCount];
    ui::Layout _layout;
    Histogram _histogram;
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
    BOOL _sidebar,_film,_scanning,_pan,_closed,_drawPending,_imageDirty;
    int _skipped;
    double _scroll;
    NSPoint _last;
    std::optional<alpha::Viewport> _beforeFocus;
}

- (instancetype)initWithFrame:(NSRect)frame {
    self=[super initWithFrame:frame];
    if(!self)return nil;
    _sidebar=_film=YES;
    _scanner=dispatch_queue_create("cn.letmeseesee.alpha.scan",DISPATCH_QUEUE_SERIAL);
    __weak ARViewer* weak=self;
    auto pending=std::make_shared<std::atomic_bool>(false);
    _browser=std::make_unique<Browser>([weak,pending]{
        if(pending->exchange(true))return;
        auto queued=pending;
        __weak ARViewer* viewer=weak;
        dispatch_async(dispatch_get_main_queue(),^{
            *queued=false;
            [viewer decoded];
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
            _surface=[[ARSurface alloc] initWithFrame:NSZeroRect device:device];
            _surface.colorPixelFormat=MTLPixelFormatBGRA8Unorm;
            _surface.paused=YES;_surface.enableSetNeedsDisplay=YES;
            _surface.autoResizeDrawable=YES;_surface.delegate=self;
            _surface.hidden=YES;
            auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            ((CAMetalLayer*)_surface.layer).colorspace=space;
            CGColorSpaceRelease(space);
            [self addSubview:_surface];
        }catch(const std::exception& e){NSLog(@"Metal: %s",e.what());}
    }
    NSArray* labels=@[@"打开文件夹",@"打开照片",@"刷新",@"机内预览",@"RAW预览",@"适应",@"100%",@"缩小",@"放大",
                      @"保留缩放和位置",@"查看焦点",@"胶片带",@"拍摄信息",@"全屏",@"上一张",@"下一张",@"打开文件夹"];
    NSArray* icons=@[@"folder",@"photo",@"arrow.clockwise",@"",@"",@"",@"",@"minus",@"plus",@"pin",
                     @"viewfinder",@"rectangle.bottomthird.inset.filled",@"sidebar.right",@"arrow.up.left.and.arrow.down.right",
                     @"chevron.left",@"chevron.right",@""];
    NSArray* keys=@[@"⌘O",@"⇧⌘O",@"F5",@"D",@"D",@"⌘0",@"Z",@"−",@"+",@"K",@"J",@"F6",@"F8",@"F",@"←",@"→",@"⌘O"];
    for(int i=0;i<ToolCount;++i){
        auto button=[[ARButton alloc] initWithFrame:NSZeroRect];
        button.bordered=NO;button.title=labels[i];button.glyph=icons[i];
        button.toolTip=[NSString stringWithFormat:@"%@    %@",labels[i],keys[i]];
        button.tag=i;button.target=self;button.action=@selector(performTool:);
        button.floating=i==Prev || i==Next;
        button.focusRingType=NSFocusRingTypeExterior;
        _buttons[i]=button;
        [self addSubview:button];
    }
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
    _surface.delegate=nil;
    _browser->images.stop();
}
- (void)trim {if(!_closed)_browser->images.trimIdle();}

- (void)arrange {
    if(!_browser)return;
    const auto size=self.bounds.size;
    _layout.arrange(size,_sidebar,_film);
    _browser->strip(_layout.slots);
    auto& v=_browser->view;
    v.w=_layout.canvas.size.width;v.h=_layout.canvas.size.height;
    v.scale=self.window?self.window.backingScaleFactor:1;
    _surface.frame=_layout.canvas;
    _imageDirty=YES;_surface.needsDisplay=YES;
    CGFloat x=size.width<840?12:182;
    for(int i=0;i<=Full;++i){
        if(i==Film)x=std::max(x,size.width-116);
        if(i==Embedded || i==Fit || i==Minus || i==Pin)x+=6;
        _buttons[i].frame=rect(x,7,sizes[i],26);
        x+=sizes[i]+3;
    }
    auto y=NSMidY(_layout.canvas)-24;
    _buttons[Prev].frame=rect(9,y,28,48);
    _buttons[Next].frame=rect(v.w-37,y,28,48);
    _buttons[Welcome].frame=rect(v.w/2-63,y+51,126,32);
    [self updateButtons];
    self.needsDisplay=YES;
}
- (void)viewDidMoveToWindow {[super viewDidMoveToWindow];[self arrange];}
- (void)viewDidChangeBackingProperties {[super viewDidChangeBackingProperties];[self arrange];}
- (void)setFrameSize:(NSSize)size {[super setFrameSize:size];[self arrange];}
- (void)mtkView:(MTKView*)view drawableSizeWillChange:(CGSize)size {_imageDirty=YES;view.needsDisplay=YES;}
- (c2::Box)drawableRect {
    auto r=_browser->view.rect();
    auto scale=_browser->view.scale;
    return {float(r.x*scale),float(r.y*scale),float(r.w*scale),float(r.h*scale)};
}
- (void)drawInMTKView:(MTKView*)view {
    // A parent invalidation may ask MTKView to redraw a frame we have just
    // submitted. The layer keeps its last drawable until the image or view changes.
    if(!_renderer || !_frame || _closed || !_imageDirty)return;
    auto drawable=view.currentDrawable;
    if(!drawable)return;
    if(!_renderer->draw(_frame,[self drawableRect],drawable.texture,drawable)){
        _renderer.reset();
        _surface.hidden=YES;
        _fallback=image(_frame);
        self.needsDisplay=YES;
    }else {
        _imageDirty=NO;
        ++_presented;
#ifdef ALPHA_PERF
        onSubmit(self.window,*_browser,_scanning,_frame);
#endif
    }
}
- (void)setPhoto:(FramePtr)frame {
    if(_frame==frame)return;
    const bool replacingVisibleFrame=bool(_frame) && !_surface.hidden;
    _frame=std::move(frame);
    _imageDirty=YES;
    if(_frame)_histogram.sample(*_frame);
    _fallback=_renderer?nil:image(_frame);
    _surface.hidden=!_frame || !_renderer;
    if(!_frame && _renderer)_renderer->clear();
    if(!_frame || !_renderer || _drawPending)return;
    // While revealing the surface or filling the read-ahead window, let AppKit
    // commit its layer transaction before requesting another drawable. Forcing
    // a draw here can block the main queue during the first burst of key events.
    if(!replacingVisibleFrame || _scanning || _browser->images.queued()){
        _surface.needsDisplay=YES;
        return;
    }
    // When browsing cached frames, coalesce repeated keys into one submission.
    _drawPending=YES;
    __weak ARViewer* weak=self;
    dispatch_async(dispatch_get_main_queue(),^{
        ARViewer* viewer=weak;
        if(!viewer || viewer->_closed)return;
        viewer->_drawPending=NO;
        if(!viewer->_frame || !viewer->_renderer || !viewer->_imageDirty)return;
        if(viewer->_scanning || viewer->_browser->images.queued()){
            viewer->_surface.needsDisplay=YES;
            return;
        }
        auto before=viewer->_presented;
        [viewer->_surface draw];
        viewer->_surface.needsDisplay=viewer->_presented==before;
    });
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
        case Embedded:case Raw:
            enabled=p && p->meta.raw;
            active=enabled && ((i==Raw)==b.wantsRaw());
            if(i==Embedded){
                auto title=p && p->meta.rawPreviewOnly?@"快速预览":@"机内预览";
                if(![a.title isEqualToString:title])a.title=title;
            }
            break;
        case Fit:active=p && !b.view.zoom;break;
        case Actual:active=p && b.view.zoom==1;break;
        case Pin:active=b.keepZoom;break;
        case FocusTool:
            enabled=p && p->meta.focus.normalized(p->meta.orientation,p->meta.width,p->meta.height).has_value();
            active=_beforeFocus.has_value();break;
        case Film:active=_film;enabled=self.bounds.size.height>=510;break;
        case Side:active=_layout.panel.size.width>0;enabled=self.bounds.size.width>=930;break;
        case Full:active=bool(self.window.styleMask&NSWindowStyleMaskFullScreen);break;
        case Prev:hidden=b.index()<=0;break;
        case Next:hidden=b.index()+1>=b.count();break;
        case Welcome:hidden=bool(p)||_scanning;active=YES;break;
        }
        if(a.hidden!=hidden)a.hidden=hidden;
        if(a.enabled!=enabled)a.enabled=enabled;
        if(a.active!=active){a.active=active;a.needsDisplay=YES;}
    }
}
- (void)decoded {
    if(_closed)return;
    auto result=_browser->visible();
    if(_frame!=result.frame || !result.error.empty() || _problem.length)[self updatePhoto];
    else if(_layout.slots)[self setNeedsDisplayInRect:_layout.strip];
}
- (void)updatePhoto {
    if(_closed)return;
    auto result=_browser->visible();
    [self setPhoto:result.frame];
    _problem=string(result.error);
    [self updateButtons];
    if(_renderer && _frame){
        // Let the Metal surface handle the image. The header buttons update
        // themselves only when their state changes.
        [self setNeedsDisplayInRect:_layout.tools];
        [self setNeedsDisplayInRect:_layout.panel];
        [self setNeedsDisplayInRect:_layout.strip];
        [self setNeedsDisplayInRect:_layout.footer];
    }else self.needsDisplay=YES;
}
- (void)changed {
    _beforeFocus.reset();
    if(_pan){_pan=NO;[NSCursor.arrowCursor set];}
    auto token=++_generation;
    [self updatePhoto];
    __weak ARViewer* weak=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,70*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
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
    bool first=!_browser->count();
    _browser->append(std::move(batch->photos));
    if(last){
        _scanning=NO;
        _browser->finishScan();
#ifdef ALPHA_PERF
        _imageDirty=YES;_surface.needsDisplay=YES;
#endif
        if(!_browser->count() && !_message.length)_message=@"文件夹中没有可浏览的 RAW 或 JPEG";
    }
    if(first && _browser->count())[self changed];
    else [self updatePhoto];
}
- (void)openURL:(NSURL*)url {
    if(!url.isFileURL || _closed)return;
    if(_cancel)*_cancel=true;
    auto cancel=_cancel=std::make_shared<std::atomic_bool>(false);
    _url=url.URLByStandardizingPath;
    _scanning=YES;_skipped=0;_message=nil;_beforeFocus.reset();
    if(_pan){_pan=NO;[NSCursor.arrowCursor set];}
    _scroll=0;
    ++_generation;
    _browser->reset();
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
        if(width>=840){
            [NSApp.applicationIconImage drawInRect:rect(10,10,20,20) fromRect:NSZeroRect
                    operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
            text(@"Alpha RAW Viewer",rect(37,0,143,40),14,0xe6eaf0,NSTextAlignmentLeft,true);
        }
        auto start=NSMaxX(_buttons[FocusTool].frame)+16;
        auto end=NSMinX(_buttons[Film].frame)-14;
        if(end-start>80)text(_folder ?: @"",rect(start,0,end-start,40),12,0x9faabd,NSTextAlignmentRight);
    }
    if(NSIntersectsRect(dirty,l.tools)){
        double w=l.tools.size.width;
        fill(l.tools,0x0e1116);
        fill(rect(0,40,w,1),0x2a303b);
        fill(rect(0,73,w,1),0x232a34);
        if(p){
            auto nameWidth=std::min(w*.40,320.);
            fill(rect(10,45,nameWidth+98,24),0x171c23,4);
            text(nameOf(p->path),rect(18,45,nameWidth-8,24),12,0xe6eaf0,NSTextAlignmentLeft,true);
            text([NSString stringWithFormat:@"%d / %d",b.index()+1,b.count()],
                rect(12+nameWidth,45,89,24),11,0xb4c0d3,NSTextAlignmentRight);
            NSString* mode=@"正在读取…";
            if(_frame){
                if(_frame->quality==Quality::Develop && !_frame->reducedRaw)mode=@"RAW 显影";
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
        if(_snapshot){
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
            NSString* message=p?_problem:_message;
            if(!message.length)message=_scanning?@"正在读取照片…":p?@"正在加载预览…":@"打开照片或文件夹";
            text(message,rect(48,y-45,w-96,28),16,0xe6eaf0,NSTextAlignmentCenter,true);
            if(!p && !_scanning)text(@"将 RAW、JPEG 或文件夹拖到此处",rect(40,y-14,w-80,24),12,0x9faabd,NSTextAlignmentCenter);
        }
    }
    if(NSIntersectsRect(dirty,l.panel))ui::panel(l,p,_frame,_histogram);
    if(NSIntersectsRect(dirty,l.strip))ui::film(l,b);
    if(NSIntersectsRect(dirty,l.footer)){
        auto y=l.footer.origin.y;
        fill(l.footer,0x12151a);fill(rect(0,y,width,1),0x2a303b);
        NSString* source=_scanning?@"正在扫描…":[NSString stringWithFormat:@"%d 张照片",b.count()];
        if(_skipped)source=[source stringByAppendingFormat:@"    已跳过 %d 张",_skipped];
        text(source,rect(12,y,205,26),11,_skipped?0xf4bb52:0xacb8c9);
        text(@"← →  切图      Z  适应 / 100%      K  保留缩放      F  全屏",rect(203,y,width-372,26),11,0x9faabd,NSTextAlignmentCenter);
        text(_renderer?@"Metal    ·    只读浏览":@"软件绘制    ·    只读浏览",
             rect(width-169,y,157,26),11,0xaeb9cc,NSTextAlignmentRight);
    }
}

- (void)zoomChanged {
    _browser->detail(true);
    auto result=_browser->visible();
    if(result.frame!=_frame || !result.error.empty() || _problem.length)[self updatePhoto];
    else {
        [self updateButtons];
        [self setNeedsDisplayInRect:_layout.tools];
        if(!_renderer)[self setNeedsDisplayInRect:_layout.canvas];
    }
    _imageDirty=YES;_surface.needsDisplay=YES;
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
        case Refresh:if(_url)[self openURL:_url];return;
        case Side:_sidebar=!_sidebar;[self arrange];break;
        case Film:_film=!_film;[self arrange];break;
        case Full:[self.window toggleFullScreen:nil];return;
        case Prev:[self showIndex:b.index()-1];return;
        case Next:[self showIndex:b.index()+1];return;
        case Embedded:b.setRaw(false);if(b.wantsRaw())v.fit();b.detail(true);break;
        case Raw:if(p && p->meta.raw)b.setRaw(true);break;
        case Pin:b.keepZoom=!b.keepZoom;break;
        case Fit:v.fit();[self zoomChanged];return;
        case Actual:v.actual(v.w/2,v.h/2);[self zoomChanged];return;
        case Minus:case Plus:v.magnify(v.w/2,v.h/2,t==Plus?1.22:1./1.22);[self zoomChanged];return;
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
    if(_buttons[t].enabled)[self performTool:_buttons[t]];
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
        switch(key){
            case 'o':[self use:shift?File:Folder];return YES;
            case '0':[self use:(flags&NSEventModifierFlagOption)?Actual:Fit];return YES;
            case NSLeftArrowFunctionKey:case NSRightArrowFunctionKey:
            case '+':case '=':case '-':break;
            default:return NO;
        }
    }
    switch(key){
        case NSLeftArrowFunctionKey:case NSUpArrowFunctionKey:[self showIndex:b.index()-1];return YES;
        case NSRightArrowFunctionKey:case NSDownArrowFunctionKey:[self showIndex:b.index()+1];return YES;
        case NSHomeFunctionKey:[self showIndex:0];return YES;
        case NSEndFunctionKey:[self showIndex:b.count()-1];return YES;
        case NSPageDownFunctionKey:[self showIndex:b.index()+10];return YES;
        case NSPageUpFunctionKey:[self showIndex:b.index()-10];return YES;
        case '+':case '=':[self use:Plus];return YES;
        case '-':[self use:Minus];return YES;
    }
    if(event.isARepeat)return YES;
    switch(key){
        case 'z':case ' ':[self use:Actual];break;
        case '0':[self use:Fit];break;
        case 'k':[self use:Pin];break;
        case 'j':[self use:FocusTool];break;
        case 'd':[self use:b.wantsRaw()?Embedded:Raw];break;
        case 'b':case NSF6FunctionKey:[self use:Film];break;
        case 'i':case NSF8FunctionKey:[self use:Side];break;
        case NSF5FunctionKey:[self use:Refresh];break;
        case 'f':case '\r':case NSF11FunctionKey:[self use:Full];break;
        case 27:
            if(b.view.zoom)[self use:Fit];
            else if(self.window.styleMask&NSWindowStyleMaskFullScreen)[self use:Full];
            else return NO;
            break;
        case '\t':_sidebar=_film=!(_sidebar||_film);[self arrange];[self updateButtons];break;
        default:return NO;
    }
    return YES;
}
- (void)keyDown:(NSEvent*)event {
    if(![self handleKey:event])[super keyDown:event];
}
- (BOOL)performKeyEquivalent:(NSEvent*)event {
    if((event.modifierFlags&(NSEventModifierFlagCommand|NSEventModifierFlagControl)) &&
       [self handleKey:event])return YES;
    return [super performKeyEquivalent:event];
}


- (NSPoint)point:(NSEvent*)event {
    return [self convertPoint:event.locationInWindow fromView:nil];
}
- (void)mouseDown:(NSEvent*)event {
    [self.window makeFirstResponder:self];
    auto p=[self point:event];
    if(NSPointInRect(p,_layout.strip)){
        auto offset=p.x-9;
        int cell=int(offset/_layout.pitch);
        if(offset>=0 && cell<_layout.slots && cell+_browser->first()<_browser->count())
            [self showIndex:_browser->first()+cell];
        return;
    }
    if(!NSPointInRect(p,_layout.canvas) || !_frame)return;
    auto& v=_browser->view;
    if(event.clickCount==2){
        auto y=p.y-_layout.canvas.origin.y;
        if(v.rect().contains(p.x,y)){
            _beforeFocus.reset();v.actual(p.x,y);[self zoomChanged];
        }
    }else if(v.zoom){
        _pan=YES;_last=p;[NSCursor.closedHandCursor set];
    }
}
- (void)mouseDragged:(NSEvent*)event {
    if(!_pan)return;
    auto p=[self point:event];
    _beforeFocus.reset();
    _browser->view.pan(p.x-_last.x,p.y-_last.y);
    _last=p;
    if(_renderer){_imageDirty=YES;_surface.needsDisplay=YES;}
    else [self setNeedsDisplayInRect:_layout.canvas];
}
- (void)mouseUp:(NSEvent*)event {
    if(_pan){_pan=NO;[NSCursor.arrowCursor set];[self updateButtons];}
}
- (void)otherMouseDown:(NSEvent*)event {if(event.buttonNumber==2)[self mouseDown:event];}
- (void)otherMouseDragged:(NSEvent*)event {[self mouseDragged:event];}
- (void)otherMouseUp:(NSEvent*)event {[self mouseUp:event];}
- (void)magnifyWithEvent:(NSEvent*)event {
    auto p=[self point:event];
    if(!NSPointInRect(p,_layout.canvas) || !_frame)return;
    _beforeFocus.reset();
    _browser->view.magnify(p.x,p.y-_layout.canvas.origin.y,1+event.magnification);
    [self zoomChanged];
}
- (void)scrollWheel:(NSEvent*)event {
    auto p=[self point:event];
    BOOL strip=NSPointInRect(p,_layout.strip);
    if(!strip && !NSPointInRect(p,_layout.canvas))return;
    auto dy=event.scrollingDeltaY,dx=event.scrollingDeltaX;
    bool horizontal=std::abs(dx)>std::abs(dy);
    if(strip || horizontal || (event.modifierFlags&NSEventModifierFlagShift)){
        if(event.momentumPhase!=NSEventPhaseNone)return;
        if(event.phase==NSEventPhaseBegan)_scroll=0;
        double delta=horizontal?dx:dy;
        if(!delta)return;
        _scroll+=event.hasPreciseScrollingDeltas?delta/55.:(delta>0?1:-1);
        int steps=-int(_scroll);_scroll+=steps;
        if(!steps)return;
        if(strip){_browser->scrollStrip(steps);[self setNeedsDisplayInRect:_layout.strip];}
        else [self showIndex:_browser->index()+steps];
    }else if(dy && _frame){
        double steps=event.hasPreciseScrollingDeltas?dy/35.:std::clamp(double(dy),-3.,3.);
        _beforeFocus.reset();
        _browser->view.magnify(p.x,p.y-_layout.canvas.origin.y,std::pow(1.22,steps));
        [self zoomChanged];
    }
}


// AppKit does not include CAMetalLayer contents when caching a window. Use
// the same Metal pass at backing resolution, then composite only our views.
- (NSImage*)captureCanvas {
    if(!_renderer)return nil;
    auto& v=_browser->view;
    auto pixels=std::make_shared<Frame>();
    pixels->w=int(std::round(v.w*v.scale));
    pixels->h=int(std::round(v.h*v.scale));
    auto device=_surface.device;
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:pixels->w height:pixels->h mipmapped:NO];
    desc.storageMode=[device supportsFamily:MTLGPUFamilyApple1]?MTLStorageModeShared:MTLStorageModeManaged;
    desc.usage=MTLTextureUsageRenderTarget;
    auto target=[device newTextureWithDescriptor:desc];
    if(!_renderer->draw(_frame,[self drawableRect],target))throw Problem("Metal screenshot failed");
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
    auto key=[&](unichar code){
        auto str=[NSString stringWithCharacters:&code length:1];
        auto event=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:0
                                windowNumber:server.window.windowNumber context:nil characters:str
                                charactersIgnoringModifiers:str isARepeat:NO keyCode:0];
        [server keyDown:event];
    };
    auto save=[&](int w,int h,NSString* name){
        [server.window setContentSize:NSMakeSize(w,h)];
        [server arrange];
        [server.window displayIfNeeded];
        auto bounds=server.bounds;
        _snapshot=[server captureCanvas];_surface.hidden=YES;
        auto rep=[server bitmapImageRepForCachingDisplayInRect:bounds];
        [server cacheDisplayInRect:bounds toBitmapImageRep:rep];
        _snapshot=nil;_surface.hidden=!_renderer || !_frame;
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
        std::cout<<"PASS AppKit open, 64 arrows, double click, pan, pin, zoom, film strip selection, cancelled scan, renderer "
                 <<(_renderer?"Metal":"Core Graphics")<<", drawable submissions "<<_presented<<std::endl;
        return YES;
    }catch(const std::exception& e){
        std::cerr<<e.what()<<" count="<<b.count()<<" skipped="<<_skipped<<std::endl;
        return NO;
    }
}
@end
