#include "perf/trace.hpp"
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
Painter::Painter():context_(NSGraphicsContext.currentContext.CGContext){
#ifdef ALPHA_TRACE
    const auto mode=probe::experiment;
    if(mode=="alpha" || mode=="gray" || mode=="rgba" || mode=="tiny"){
        static uint32_t pixels[1440*900]{};
        static CGContextRef ctx=[mode](){
            auto kind=mode=="rgba" ? kCGImageAlphaPremultipliedLast:
                mode=="gray"?kCGImageAlphaNone:kCGImageAlphaOnly;
            CGColorSpaceRef cs=mode=="rgba"?CGColorSpaceCreateWithName(kCGColorSpaceSRGB):
                mode=="gray"?CGColorSpaceCreateDeviceGray():nullptr;
            auto side=mode=="tiny"?48:1440;
            auto c=CGBitmapContextCreate(pixels,side,mode=="tiny"?48:900,8,side*(mode=="rgba"?4:1),cs,kind);
            if(cs)CGColorSpaceRelease(cs);
            return c;
        }();
        if(!ctx)throw Problem("scratch drawing");
        context_=ctx;
    }
    static bool once=false;
    if(!once){
        once=true;
        if(mode=="one-rect")CGContextFillRect(context_,CGRectMake(10,10,20,20));
        if(mode=="one-line"){
            CGContextMoveToPoint(context_,1,1);CGContextAddLineToPoint(context_,24,17);
            CGContextStrokePath(context_);
        }
        if(mode=="one-round"){
            rounded(context_,{10,10,45,30},5);CGContextFillPath(context_);
        }
    }
#endif
}
void Painter::clip(Box b){
    CGContextSaveGState(context_);
    CGContextClipToRect(context_,rect(b));
}
void Painter::unclip(){CGContextRestoreGState(context_);}
void Painter::fill(Box b,unsigned c,float radius,float alpha){
#ifdef ALPHA_TRACE
    auto mode=probe::experiment;
    if(mode=="no-shapes" || mode.starts_with("one-"))return;
    if(mode=="solid" || mode=="squares" || mode=="ellipses" || mode=="lines"){
        if(mode=="solid"||mode=="squares"){
            paintColor(context_,c,alpha,false);CGContextFillRect(context_,rect(b));
        }
        return;
    }
#endif
    if(!b.valid())return;
    paintColor(context_,c,alpha,false);
    rounded(context_,b,radius);
    CGContextFillPath(context_);
}
void Painter::stroke(Box b,unsigned c,float width,float radius,float alpha){
#ifdef ALPHA_TRACE
    auto mode=probe::experiment;
    if(mode=="no-shapes" || mode.starts_with("one-"))return;
    if(mode=="solid" || mode=="squares" || mode=="ellipses" || mode=="lines"){
        if(mode=="squares"){
            paintColor(context_,c,alpha,true);CGContextStrokeRectWithWidth(context_,rect(b),width);
        }
        return;
    }
#endif
    if(!b.valid())return;
    paintColor(context_,c,alpha,true);
    CGContextSetLineWidth(context_,width);
    rounded(context_,b,radius);
    CGContextStrokePath(context_);
}
void Painter::line(float x,float y,float x2,float y2,unsigned c,float width,float alpha){
#ifdef ALPHA_TRACE
    auto mode=probe::experiment;
    if(mode=="no-shapes" || mode.starts_with("one-"))return;
    if(mode=="solid" || mode=="squares" || mode=="ellipses" || mode=="lines"){
        if(mode=="lines"){
            paintColor(context_,c,alpha,true);CGContextSetLineWidth(context_,width);
            CGPoint p[]={{x,y},{x2,y2}};
            CGContextStrokeLineSegments(context_,p,2);
        }
        return;
    }
#endif
    paintColor(context_,c,alpha,true);
    CGContextSetLineWidth(context_,width);
    CGContextMoveToPoint(context_,x,y);
    CGContextAddLineToPoint(context_,x2,y2);
    CGContextStrokePath(context_);
}
void Painter::circle(float x,float y,float radius,unsigned c,float width,float alpha){
#ifdef ALPHA_TRACE
    auto mode=probe::experiment;
    if(mode=="no-shapes" || mode.starts_with("one-"))return;
    if(mode=="solid" || mode=="squares" || mode=="ellipses" || mode=="lines"){
        if(mode=="ellipses"){
            auto r=rect(x-radius,y-radius,radius*2,radius*2);
            paintColor(context_,c,alpha,width>0);
            if(width>0){CGContextSetLineWidth(context_,width);CGContextStrokeEllipseInRect(context_,r);}
            else CGContextFillEllipseInRect(context_,r);
        }
        return;
    }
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
    auto mode=probe::experiment;
    if(mode=="no-shapes" || mode.starts_with("one-"))return;
    if(mode=="solid" || mode=="squares" || mode=="ellipses" || mode=="lines"){

        return;
    }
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
