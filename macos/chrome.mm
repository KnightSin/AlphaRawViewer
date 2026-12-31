#include "perf/trace.hpp"
#ifdef ALPHA_TRACE
#include "coverage.hpp"
#endif
#include "chrome.hpp"
namespace ui {
NSColor* color(unsigned rgb,double alpha){
    return [NSColor colorWithSRGBRed:((rgb>>16)&255)/255. green:((rgb>>8)&255)/255.
                               blue:(rgb&255)/255. alpha:alpha];
}
NSString* string(std::wstring_view value) {
    auto s=utf8(value);
    return [NSString stringWithUTF8String:s.c_str()] ?: @"";
}
NSImage* image(const FramePtr& frame,const CubePtr& grade){
    if(!frame)return nil;
    if(grade){
        // Rare software fallback. Never change a frame owned by the RAW cache.
        auto out=std::make_shared<Frame>();
        out->w=frame->w;out->h=frame->h;out->pixels=frame->pixels;
        for(size_t i=0;i<out->pixels.size();i+=4){
            auto* p=out->pixels.data()+i;
            auto c=grade->sample({p[2]/255.f,p[1]/255.f,p[0]/255.f}).clipped()*255;
            p[2]=uint8_t(std::round(c.r));p[1]=uint8_t(std::round(c.g));p[0]=uint8_t(std::round(c.b));
        }
        return image(out);
    }
    // Keep the decoded storage alive until AppKit finishes reading it.
    auto owner=new FramePtr(frame);
    auto data=CGDataProviderCreateWithData(owner,frame->pixels.data(),frame->size(),
        [](void* ptr,const void*,size_t){delete static_cast<FramePtr*>(ptr);});
    if(!data){delete owner;return nil;}
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto cg=CGImageCreate(frame->w,frame->h,8,32,frame->w*4,space,
        CGBitmapInfo(kCGBitmapByteOrder32Little)|CGBitmapInfo(kCGImageAlphaNoneSkipFirst),
        data,nullptr,true,kCGRenderingIntentDefault);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(data);
    if(!cg)return nil;
    auto result=[[NSImage alloc] initWithCGImage:cg size:NSMakeSize(frame->w,frame->h)];
    CGImageRelease(cg);
    return result;
}
void fill(NSRect r,unsigned rgb,double radius,double alpha){
    [color(rgb,alpha) setFill];
    if(radius)[[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] fill];
    else NSRectFill(r);
}
namespace {
void label(NSString* value,NSRect r,double size,unsigned rgb,NSTextAlignment alignment,bool strong,double opacity){
    if(!value.length || NSWidth(r)<=0 || NSHeight(r)<=0)return;
    // Cache immutable layout data on the main thread. The backing scale is
    // owned by AppKit, so geometry remains in points on Retina displays.
    static NSFont* fonts[2][201]{};
    static NSParagraphStyle* styles[3]{};
    auto index=std::clamp(int(std::round(size*10)),1,200);
    auto font=fonts[strong][index];
    if(!font)font=fonts[strong][index]=[NSFont systemFontOfSize:index*.1
        weight:strong?NSFontWeightSemibold:NSFontWeightRegular];
    int pos=alignment==NSTextAlignmentLeft?0:alignment==NSTextAlignmentCenter?1:2;
    if(!styles[pos]){
        auto style=[NSMutableParagraphStyle new];
        style.alignment=alignment;
        style.lineBreakMode=NSLineBreakByTruncatingTail;
        styles[pos]=[style copy];
    }
    CGFloat h=ceil(font.ascender-font.descender+font.leading)+2;
    r.origin.y+=floor((r.size.height-h)/2)+1;
    r.size.height=h;
    [value drawInRect:r withAttributes:@{NSFontAttributeName:font,NSForegroundColorAttributeName:color(rgb,opacity),
                                         NSParagraphStyleAttributeName:styles[pos]}];
}
void paintColor(CGContextRef ctx,unsigned rgb,float a,bool stroke){
    auto c=color(rgb,a);
    if(stroke)CGContextSetStrokeColorWithColor(ctx,c.CGColor);
    else CGContextSetFillColorWithColor(ctx,c.CGColor);
}
void rounded(CGContextRef ctx,Box b,float radius){
    if(radius<=0){CGContextAddRect(ctx,rect(b));return;}
    radius=std::min({radius,b.w*.5f,b.h*.5f});
    auto path=CGPathCreateWithRoundedRect(rect(b),radius,radius,nullptr);
    CGContextAddPath(ctx,path);
    CGPathRelease(path);
}
}
void text(NSString* value,NSRect r,double size,unsigned rgb,NSTextAlignment alignment,bool strong){
    label(value,r,size,rgb,alignment,strong,1);
}
static NSImage* thumbnail(const FramePtr& frame){
    static NSCache<NSNumber*,NSImage*>* cache=[]{
        NSCache<NSNumber*,NSImage*>* result=[NSCache new];
        result.countLimit=48;
        result.totalCostLimit=16*MiB;
        return result;
    }();
    auto key=@(frame->serial);
    if(auto hit=[cache objectForKey:key])return hit;
    auto picture=image(frame);
    if(picture)[cache setObject:picture forKey:key cost:frame->size()];
    return picture;
}
void Layout::apply(const desktop::Layout& l,int cells){
    header=rect(l.bar);tools=rect(l.tools);canvas=rect(l.canvas);filters=rect(l.filters);
    strip=rect(l.film);panel=rect(l.sidebar);footer=rect(l.bottom);
    pitch=l.tileW+8;pad=l.pad;slots=cells;
}
NSRect Layout::pane(bool left) const{
    const auto half=std::floor(NSWidth(canvas)/2);
    // Leave room for the 1.6 pt active-pane outline outside the CAMetalLayer.
    return NSInsetRect(rect(left?0:half+1,NSMinY(canvas),left?half-1:NSWidth(canvas)-half-1,
                            NSHeight(canvas)),paneInset,paneInset);
}
Painter::Painter():context_(NSGraphicsContext.currentContext.CGContext){}
void Painter::clip(Box b){
    CGContextSaveGState(context_);
    CGContextClipToRect(context_,rect(b));
}
void Painter::unclip(){CGContextRestoreGState(context_);}

#ifdef ALPHA_TRACE
// Receive a user-space CGPath including all original corners and joins.
// Render just its bounds, aligned to device pixels. Core Graphics does the
// clipping and applies the original sRGB ink to the mask.
static bool coverageMask(CGContextRef dst,CGPathRef outline){
    auto m=CGContextGetCTM(dst);
    auto logical=CGRectIntersection(CGPathGetBoundingBox(outline),CGContextGetClipBoundingBox(dst));
    if(CGRectIsEmpty(logical))return true;
    auto r=CGRectIntegral(CGRectApplyAffineTransform(logical,m));
    if(CGRectIsEmpty(r) || !std::isfinite(r.size.width+r.size.height))return true;
    if(r.size.width>16384 || r.size.height>16384 || r.size.width*r.size.height>16*1024*1024)return false;
    int w=int(r.size.width),h=int(r.size.height);
    auto size=size_t(w)*h;
    auto pixels=new(std::nothrow) uint8_t[size]{};
    if(!pixels)return false;
    if(probe::experiment=="quartz-mask" || probe::experiment=="quartz-whole"){
        auto ctx=CGBitmapContextCreate(pixels,w,h,8,w,nullptr,kCGImageAlphaOnly);
        if(!ctx){delete[] pixels;return false;}
        CGContextTranslateCTM(ctx,-r.origin.x,-r.origin.y);
        CGContextConcatCTM(ctx,m);
        CGContextAddPath(ctx,outline);
        CGContextFillPath(ctx);
        CGContextRelease(ctx);
        for(size_t i=0;i<size;i++)pixels[i]=255-pixels[i];
    }else{
    auto device=CGPathCreateCopyByTransformingPath(outline,&m);
    if(!device){delete[] pixels;return false;}
    auto flat=CGPathCreateCopyByFlattening(device,.06);
    CGPathRelease(device);
    if(!flat){delete[] pixels;return false;}
    thread_local Coverage coverage;
    coverage.reset();
    struct Move {
        CGPoint cursor{},first{};
        CGRect crop;
        Coverage* painter;
        void to(CGPoint p){
            painter->segment(cursor.x-crop.origin.x,CGRectGetMaxY(crop)-cursor.y,
                             p.x-crop.origin.x,CGRectGetMaxY(crop)-p.y);
            cursor=p;
        }
    } reader{{},{},r,&coverage};
    CGPathApply(flat,&reader,[](void* data,const CGPathElement* part){
        auto& next=*static_cast<Move*>(data);
        switch(part->type){
        case kCGPathElementMoveToPoint:next.cursor=next.first=part->points[0];break;
        case kCGPathElementAddLineToPoint:next.to(part->points[0]);break;
        case kCGPathElementCloseSubpath:next.to(next.first);break;
        default:break;
        }
    });
    CGPathRelease(flat);
    coverage.raster(pixels,w,h);
    }
    auto data=CGDataProviderCreateWithData(nullptr,pixels,size,
        [](void*,const void* memory,size_t){delete[] static_cast<const uint8_t*>(memory);});
    if(!data){delete[] pixels;return false;}
    auto mask=CGImageMaskCreate(w,h,8,8,w,data,nullptr,false);
    CGDataProviderRelease(data);
    if(!mask)return false;
    CGContextSaveGState(dst);
    CGContextConcatCTM(dst,CGAffineTransformInvert(m));
    CGContextDrawImage(dst,r,mask);
    CGContextRestoreGState(dst);
    CGImageRelease(mask);
    return true;
}
void shape(CGContextRef dst,CGPathRef path,unsigned c,float width,float alpha){
    if(!path)return;
    auto outline=width>0?CGPathCreateCopyByStrokingPath(path,nullptr,width,kCGLineCapButt,kCGLineJoinMiter,10.):nullptr;
    auto fill=outline?outline:path;
    paintColor(dst,c,alpha,false);
    if(probe::experiment=="clip"){
        CGContextSaveGState(dst);
        CGContextAddPath(dst,fill);CGContextClip(dst);
        CGContextFillRect(dst,CGPathGetBoundingBox(fill));
        CGContextRestoreGState(dst);
    }else if(probe::experiment=="paths"){
        // Isolate path creation without rasterization.
    }else if(probe::experiment=="outline" || !coverageMask(dst,fill)){
        CGContextAddPath(dst,fill);
        CGContextFillPath(dst);
    }
    if(outline)CGPathRelease(outline);
    CGPathRelease(path);
}
void trial_fill(CGContextRef context_,Box b,unsigned c,float radius,float alpha){
    if(!b.valid())return;
    if(!radius && !probe::experiment.ends_with("-whole")){
        paintColor(context_,c,alpha,false);
        CGContextFillRect(context_,rect(b));
        return;
    }
    radius=std::min({radius,b.w*.5f,b.h*.5f});
    auto p=radius>0?CGPathCreateWithRoundedRect(rect(b),radius,radius,nullptr):
                     CGPathCreateWithRect(rect(b),nullptr);
    shape(context_,p,c,0,alpha);
}
void trial_stroke(CGContextRef context_,Box b,unsigned c,float width,float radius,float alpha){
    if(!b.valid())return;
    radius=std::min({radius,b.w*.5f,b.h*.5f});
    auto p=radius>0?CGPathCreateWithRoundedRect(rect(b),radius,radius,nullptr):
                     CGPathCreateWithRect(rect(b),nullptr);
    shape(context_,p,c,width,alpha);
}
void trial_line(CGContextRef context_,float x,float y,float x2,float y2,unsigned c,float width,float alpha){
    if((x==x2 || y==y2) && !probe::experiment.ends_with("-whole")){
        auto area=x==x2?rect(x-width*.5f,std::min(y,y2),width,std::abs(y-y2)):
                        rect(std::min(x,x2),y-width*.5f,std::abs(x-x2),width);
        paintColor(context_,c,alpha,false);
        CGContextFillRect(context_,area);
        return;
    }
    auto path=CGPathCreateMutable();
    CGPathMoveToPoint(path,nullptr,x,y);
    CGPathAddLineToPoint(path,nullptr,x2,y2);
    shape(context_,path,c,width,alpha);
}
void trial_circle(CGContextRef context_,float x,float y,float radius,unsigned c,float width,float alpha){
    auto b=rect(x-radius,y-radius,radius*2,radius*2);
    shape(context_,CGPathCreateWithEllipseInRect(b,nullptr),c,width,alpha);
}
void trial_path(CGContextRef context_,std::span<const desktop::Vec> points,unsigned c,float width,float alpha,bool closed){
    if(points.size()<2)return;
    auto p=CGPathCreateMutable();
    CGPathMoveToPoint(p,nullptr,points.front().x,points.front().y);
    for(auto q:points.subspan(1))CGPathAddLineToPoint(p,nullptr,q.x,q.y);
    if(closed || width<=0)CGPathCloseSubpath(p);
    shape(context_,p,c,width,alpha);
}

#endif
void Painter::fill(Box b,unsigned c,float radius,float alpha){
#ifdef ALPHA_TRACE
    if(probe::experiment!="trace" && !probe::experiment.starts_with("full-")){trial_fill(context_,b,c,radius,alpha);return;}
#endif
    if(!b.valid())return;
    paintColor(context_,c,alpha,false);
    rounded(context_,b,radius);
    CGContextFillPath(context_);
}
void Painter::stroke(Box b,unsigned c,float width,float radius,float alpha){
#ifdef ALPHA_TRACE
    if(probe::experiment!="trace" && !probe::experiment.starts_with("full-")){trial_stroke(context_,b,c,width,radius,alpha);return;}
#endif
    if(!b.valid())return;
    paintColor(context_,c,alpha,true);
    CGContextSetLineWidth(context_,width);
    rounded(context_,b,radius);
    CGContextStrokePath(context_);
}
void Painter::line(float x,float y,float x2,float y2,unsigned c,float width,float alpha){
#ifdef ALPHA_TRACE
    if(probe::experiment!="trace" && !probe::experiment.starts_with("full-")){trial_line(context_,x,y,x2,y2,c,width,alpha);return;}
#endif
    paintColor(context_,c,alpha,true);
    CGContextSetLineWidth(context_,width);
    CGContextMoveToPoint(context_,x,y);
    CGContextAddLineToPoint(context_,x2,y2);
    CGContextStrokePath(context_);
}
void Painter::circle(float x,float y,float radius,unsigned c,float width,float alpha){
#ifdef ALPHA_TRACE
    if(probe::experiment!="trace" && !probe::experiment.starts_with("full-")){trial_circle(context_,x,y,radius,c,width,alpha);return;}
#endif
    auto b=rect(x-radius,y-radius,radius*2,radius*2);
    paintColor(context_,c,alpha,width>0);
    if(width>0){
        CGContextSetLineWidth(context_,width);
        CGContextStrokeEllipseInRect(context_,b);
    }else CGContextFillEllipseInRect(context_,b);
}
void Painter::path(std::span<const desktop::Vec> points,unsigned c,float width,float alpha,bool closed){
#ifdef ALPHA_TRACE
    if(probe::experiment!="trace" && !probe::experiment.starts_with("full-")){trial_path(context_,points,c,width,alpha,closed);return;}
#endif
    if(points.size()<2)return;
    paintColor(context_,c,alpha,width>0);
    CGContextMoveToPoint(context_,points.front().x,points.front().y);
    for(auto p:points.subspan(1))CGContextAddLineToPoint(context_,p.x,p.y);
    if(closed || width<=0)CGContextClosePath(context_);
    if(width>0){
        CGContextSetLineWidth(context_,width);
        CGContextStrokePath(context_);
    }else CGContextFillPath(context_);
}
void Painter::text(std::wstring_view value,Box b,float size,unsigned ink,desktop::Align a,bool bold,float alpha){
    auto alignment=a==desktop::Align::Middle?NSTextAlignmentCenter:
                   a==desktop::Align::Right?NSTextAlignmentRight:NSTextAlignmentLeft;
    label(string(value),rect(b),size,ink,alignment,bold,alpha);
}
void Painter::thumb(const FramePtr& picture,Box dest,float alpha){
    [thumbnail(picture) drawInRect:rect(dest) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver
        fraction:alpha respectFlipped:YES hints:nil];
}
} // namespace ui

@implementation ARButton {
    BOOL _hover;
    NSTrackingArea* _tracking;
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    // NSTrackingInVisibleRect follows resizes and scrolling automatically.
    // Don't replace every tracking area when a neighbouring button moves.
    if(_tracking)return;
    _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseEnteredAndExited|NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect
        owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}
- (void)refreshButton {
    if(self.arrow)self.needsDisplay=YES;
    else [self.superview setNeedsDisplayInRect:self.frame];
}
- (void)mouseEntered:(NSEvent*)event {_hover=YES;[self refreshButton];}
- (void)mouseExited:(NSEvent*)event {_hover=NO;[self refreshButton];}
- (BOOL)isFlipped {return YES;}
- (BOOL)isOpaque {return NO;}
- (void)highlight:(BOOL)flag {[super highlight:flag];[self refreshButton];}
- (void)mouseDown:(NSEvent*)event {
    if(!self.enabled || self.command!=desktop::Command::Compare){[super mouseDown:event];return;}
    // The release's "hold to compare" lasts only for the mouse gesture.
    self.argument=1;
    [self sendAction:self.action to:self.target];
    @try{[super mouseDown:event];}
    @finally{
        self.argument=0;
        [self sendAction:self.action to:self.target];
    }
}
- (void)drawRect:(NSRect)dirty {
    if(self.arrow && self.photoView){
        ui::Painter painter;
        self.photoView->arrow(painter,ui::box(self.bounds),self.arrow<0,_hover);
    }
}
@end
