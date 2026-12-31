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
NSImage* image(const FramePtr& frame){
    if(!frame)return nil;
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
static void stroke(NSRect r,unsigned rgb,double radius,double width=1){
    auto path=[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r,width/2,width/2)
                                            xRadius:radius yRadius:radius];
    [color(rgb) setStroke];path.lineWidth=width;[path stroke];
}
void text(NSString* value,NSRect r,double size,unsigned rgb,NSTextAlignment alignment,bool strong){
    if(!value.length || r.size.width<4)return;
    auto font=[NSFont systemFontOfSize:size weight:strong?NSFontWeightSemibold:NSFontWeightRegular];
    auto style=[NSMutableParagraphStyle new];
    style.alignment=alignment;
    style.lineBreakMode=NSLineBreakByTruncatingTail;
    CGFloat h=ceil(font.ascender-font.descender+font.leading)+2;
    r.origin.y+=floor((r.size.height-h)/2)+1;
    r.size.height=h;
    [value drawInRect:r withAttributes:@{NSFontAttributeName:font,NSForegroundColorAttributeName:color(rgb),
                                          NSParagraphStyleAttributeName:style}];
}
void Layout::arrange(NSSize size,bool sidebar,bool film){
    double w=size.width,h=size.height,side=sidebar && w>=930?(w>=1240?284:258):0;
    double stripH=film && h>=510?(h>=720?96:82):0;
    header=rect(0,0,w,40);
    tools=rect(0,40,w-side,34);
    canvas=rect(0,74,w-side,h-74-26-stripH);
    strip=rect(0,NSMaxY(canvas),w-side,stripH);
    panel=rect(w-side,40,side,h-66);
    footer=rect(0,h-26,w,26);
    pitch=stripH>90?128:107;
    slots=stripH?std::max(1,int((strip.size.width-10)/pitch)):0;
}
void Histogram::sample(const Frame& frame){
    *this={};
    // Bound work on the UI thread. Never present these bins as full-pixel statistics.
    size_t n=frame.size()/4,step=std::max<size_t>(1,n/65536),count=0;
    uint64_t sum=0;
    for(size_t i=0;i<n;i+=step){
        auto p=&frame.pixels[i*4];
        for(int c=0;c<3;++c)peak=std::max(peak,++bins[c][p[2-c]]);
        sum+=54*p[2]+183*p[1]+19*p[0];++count;
    }
    if(count)mean=int(sum/(count*256));
}
void panel(const Layout& l,const PhotoPtr& p,const FramePtr& frame,const Histogram& hist){
    if(!l.panel.size.width)return;
    [NSGraphicsContext saveGraphicsState];
    NSRectClip(l.panel);
    auto x=l.panel.origin.x+12,w=l.panel.size.width-24;
    fill(l.panel,0x15181e);
    fill(rect(x-12,40,1,l.panel.size.height),0x2a303b);
    auto title=[&](NSString* name,int y){
        fill(rect(x-12,y,w+24,1),0x2a303b);
        text(name,rect(x,y+1,w,29),12,0xe6eaf0,NSTextAlignmentLeft,true);
    };
    title(@"RGB 直方图",40);
    text(frame?[NSString stringWithFormat:@"采样均值  %d",hist.mean]:@"—",rect(x,41,w,29),11,0x9faabd,NSTextAlignmentRight);
    NSRect graph=rect(x,72,w,88);
    fill(graph,0x0d1015,4);
    for(int i=1;i<5;++i)fill(rect(round(x+i*w/5),74,1,84),0x1d222b);
    if(frame){
        constexpr unsigned shades[]={0xef767b,0x69ce94,0x619ffc};
        for(int c=0;c<3;++c){
            auto path=[NSBezierPath bezierPath];
            [path moveToPoint:NSMakePoint(x,159)];
            for(int i=0;i<256;++i){
                double t=std::sqrt(double(hist.bins[c][i])/hist.peak);
                [path lineToPoint:NSMakePoint(x+w*i/255,159-t*84)];
            }
            [color(shades[c],.88) setStroke];path.lineWidth=.85;[path stroke];
            [path lineToPoint:NSMakePoint(x+w,159)];[path closePath];
            [color(shades[c],.16) setFill];[path fill];
        }
    }
    stroke(graph,0x2a303b,4);
    Meta empty;
    auto& m=p?p->meta:empty;
    title(@"曝光参数",171);
    text(string(m.focalText()),rect(x,172,w,29),12,0xb2bfd2,NSTextAlignmentRight);
    NSArray* values=@[string(m.apertureText()),string(m.shutterText()),string(m.isoText()),string(m.evText())];
    NSArray* labels=@[@"光圈",@"快门",@"ISO",@"补偿 EV"];
    for(int i=0;i<4;++i){
        auto left=x+(w+4)*i/4,width=(w+4)/4-4;
        auto r=rect(left,202,width,45);
        fill(r,0x0f1217,4);stroke(r,0x262d37,4);
        text(values[i],rect(left,205,width,19),12,0xe6eaf0,NSTextAlignmentCenter,true);
        text(labels[i],rect(left,224,width,18),10,0x9faabd,NSTextAlignmentCenter);
    }
    title(@"拍摄与对焦信息",259);
    int y=291;
    auto row=[&](NSString* label,NSString* value){
        text(label,rect(x,y,63,23),11,0x9faabd);
        text(value.length?value:@"—",rect(x+65,y,w-65,23),12);
        y+=24;
    };
    row(@"机身",p?string(m.cameraName()):nil);
    row(@"镜头",string(m.lens));
    row(@"拍摄时间",string(m.when));
    row(@"格式",p?string(m.typeText()):nil);
    row(@"照片尺寸",p?[NSString stringWithFormat:@"%d × %d",m.width,m.height]:nil);
    row(@"白平衡",string(m.whiteBalance));
    row(@"相机外观",string(m.style));
    row(@"对焦模式",p?string(m.focus.modeName()):nil);
    if(NSMaxY(l.panel)>=y+115){
        title(@"文件信息",y+10);y+=42;
        row(@"文件名",p?string(pathText(p->path.filename())):nil);
        row(@"文件大小",p?[NSString stringWithFormat:@"%.1f MB",p->file.size/1.e6]:nil);
        row(@"色彩空间",frame?string(frame->color):nil);
    }
    [NSGraphicsContext restoreGraphicsState];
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
void film(const Layout& l,Browser& b) {
    if(!l.slots)return;
    fill(l.strip,0x101318);
    fill(rect(0,l.strip.origin.y,l.strip.size.width,1),0x2a303b);
    for(int col=0;col<l.slots;++col){
        int pos=col+b.first();
        auto p=b.at(pos);
        if(!p)break;
        auto r=rect(9+col*l.pitch,l.strip.origin.y+7,l.pitch-7,l.strip.size.height-14);
        bool active=pos==b.index();
        fill(r,0x090b0e,4);
        auto thumb=b.images.get(p,Quality::Thumb);
        if(auto f=thumb.frame){
            double k=std::min((r.size.width-4)/f->w,(r.size.height-4)/f->h);
            auto dest=rect(NSMidX(r)-k*f->w/2,NSMidY(r)-k*f->h/2,k*f->w,k*f->h);
            [thumbnail(f) drawInRect:dest fromRect:NSZeroRect operation:NSCompositingOperationCopy fraction:1
                 respectFlipped:YES hints:nil];
        }else if(thumb.ready())text(@"无缩略图",r,11,0x9faabd,NSTextAlignmentCenter);
        auto badge=rect(r.origin.x+4,r.origin.y+4,pos<99?20:42,16);
        fill(badge,active?0x3768a6:0x090b0e,3,.88);
        text([NSString stringWithFormat:@"%d",pos+1],badge,10,0xffffff,NSTextAlignmentCenter,true);
        auto tag=rect(r.origin.x+3,NSMaxY(r)-19,r.size.width-6,16);
        fill(tag,0x090b0e,2,.8);
        text(string(pathText(p->path.filename())),NSInsetRect(tag,3,0),10,active?0xffffff:0xcfdaeb);
        stroke(r,active?0x96c0ff:0x2a303b,4,active?2:1);
    }
}
} // namespace ui

@implementation ARButton {
    BOOL _hover;
    NSTrackingArea* _tracking;
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if(_tracking)[self removeTrackingArea:_tracking];
    _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseEnteredAndExited|NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect
        owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}
- (void)mouseEntered:(NSEvent*)event {_hover=YES;self.needsDisplay=YES;}
- (void)mouseExited:(NSEvent*)event {_hover=NO;self.needsDisplay=YES;}
- (BOOL)isFlipped {return YES;}
- (void)drawRect:(NSRect)dirty {
    using namespace ui;
    const auto r=self.bounds;
    auto ink=!self.enabled?0x687181:self.active?0x96c0ff:_hover?0xffffff:0xbac6d7;
    auto bg=[self.cell isHighlighted]?0x333e50:self.active?0x26354d:_hover?0x252c38:0x1d222b;
    fill(r,bg,4,self.floating && !_hover?.55:1);
    if(self.active)stroke(r,0x577baa,4);
    if(self.glyph.length){
        auto icon=[NSImage imageWithSystemSymbolName:self.glyph accessibilityDescription:self.title];
        auto config=[NSImageSymbolConfiguration configurationWithPaletteColors:@[color(ink)]];
        icon=[icon imageWithSymbolConfiguration:config];
        if(icon){
            auto k=std::min(16/icon.size.width,16/icon.size.height);
            auto size=NSMakeSize(icon.size.width*k,icon.size.height*k);
            [icon drawInRect:rect(NSMidX(r)-size.width/2,NSMidY(r)-size.height/2,size.width,size.height)
                    fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
            return;
        }
    }
    text(self.title,r,12,ink,NSTextAlignmentCenter,self.active);
}
@end
