#include "review_controls.hpp"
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
NSRect Layout::pane(bool left) const {
    const double half=std::floor(canvas.size.width/2);
    return rect(left?2:canvas.size.width-half+2,canvas.origin.y+2,half-4,canvas.size.height-4);
}
void Layout::arrange(NSSize size,bool sidebar,bool film,bool grid,bool bar){
    double w=size.width,h=size.height,side=sidebar && w>=930?(w>=1240?284:258):0;
    double stripH=!grid && film && h>=510?(h>=720?96:82):0;
    header=rect(0,0,w,40);
    tools=rect(0,40,w-side,grid?0:34);
    double filterH=bar?34:0;
    canvas=rect(0,NSMaxY(tools),w-side,h-NSMaxY(tools)-26-stripH-filterH);
    filters=rect(0,NSMaxY(canvas),w-side,filterH);
    strip=rect(0,NSMaxY(filters),w-side,stripH);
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
void panel(const Layout& l,const PhotoPtr& p,const FramePtr& frame,const Histogram& hist,const Browser& browser){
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
    auto side=browser.split()?(browser.activeLeft()?@" · X":@" · Y"):@"";
    title([@"RGB 直方图" stringByAppendingString:browser.inGrid()?@" · 缩略图":side],40);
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
    title([@"曝光参数" stringByAppendingString:side],171);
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
    auto& b=browser;
    auto mark=b.commonMark();
    bool scope=b.selectedCount()>1 && !b.split() && !b.inGrid();
    auto& entry=b.review(p);
    NSString* heading=b.batch() && b.inGrid()?[NSString stringWithFormat:@"批量标记   ·   %d 张",b.selectedCount()]:
        scope?@"选片标记":b.locked?@"选片标记   ·   已锁定":!b.selectedCount()?@"选片标记   ·   未选择照片":
        p && !p->meta.raw?@"选片标记   ·   JPEG 只读":
        b.showingJpeg()?@"选片标记   ·   对应 RAW":[@"选片标记" stringByAppendingString:side];
    title(heading,259);
    if(!scope && mark.flag==-2)text(@"旗标不一",rect(x+154,260,w-154,29),11,0xb4c0d3,NSTextAlignmentRight);
    else if(!scope && entry.pending)text(@"正在保存",rect(x+154,260,w-154,29),11,0x96c0ff,NSTextAlignmentRight);
    else if(!scope && !entry.problem.empty())text(@"XMP 异常",rect(x+154,260,w-154,29),11,0xffbd5b,NSTextAlignmentRight);
    fill(rect(x,289,w,33),0x0c0f14,5);
    text(mark.stars<0?@"星级不一":@"星级评定",rect(x,324,70,24),11,0xacb8c9);
    bool custom=!mark.color && !entry.tags.label.empty() && b.selectedCount();
    text(mark.color<0?@"颜色不一":custom?@"自定义标签":@"颜色标签",rect(x,350,70,24),11,custom?0xffbd5b:0xacb8c9);
    if(NSMaxY(l.panel)<435){[NSGraphicsContext restoreGraphicsState];return;}
    title(@"拍摄与对焦信息",384);
    int y=416;
    auto row=[&](NSString* label,NSString* value){
        if(y+22>NSMaxY(l.panel))return;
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
static void tile(Browser& b,int pos,NSRect r,bool grid,const FramePtr& primary={},bool failed=false){
    auto p=b.at(pos);
    if(!p)return;
    bool current=b.index()==pos && (b.picked(pos)||b.split());
    bool pair=b.split() && (current || b.other()==pos);
    bool extras=!grid || b.grid.style!=0;
    bool multi=b.selectedCount()>1 && b.picked(pos);
    auto& review=b.review(p);
    auto mark=review.tags.mark(b.colors);
    if(multi){
        auto cell=NSInsetRect(r,-3,-3);
        if(grid)cell.size.height+=b.grid.caption;
        fill(cell,current?0x395475:0x1c304a,4);
    }
    fill(r,0x1d222b,3);
    // Use the same primary snapshot as the sidebar. The next main-thread
    // callback publishes the thumbnail and its histogram in one display pass.
    bool mainCell=grid && b.index()==pos;
    auto thumb=mainCell?Loaded{}:b.images.get(p,Quality::Thumb);
    if(auto f=mainCell?primary:thumb.frame){
        double k=std::min((r.size.width-2)/f->w,(r.size.height-2)/f->h);
        auto dest=rect(NSMidX(r)-k*f->w/2,NSMidY(r)-k*f->h/2,k*f->w,k*f->h);
        [thumbnail(f) drawInRect:dest fromRect:NSZeroRect operation:NSCompositingOperationSourceOver
                 fraction:mark.flag<0?.44:1 respectFlipped:YES hints:nil];
    }else text((mainCell?failed:thumb.ready())?@"无缩略图":@"正在读取…",r,11,0x9faabd,NSTextAlignmentCenter);
    double x=NSMinX(r),y=NSMinY(r),w=r.size.width;
    if(extras){
        auto number=pair?(pos==b.left()?@"X":@"Y"):multi?(current?@"主":@"✓"):
            [NSString stringWithFormat:@"%d",pos+1];
        auto badge=rect(x+5,y+5,std::max(18.,10.+number.length*7),16);
        unsigned tint=pair?(current?0x96c0ff:0xe6eaf0):multi?(current?0xe7f1ff:0x96c0ff):0x090b0e;
        fill(badge,tint,3,pair || multi?1:.84);
        text(number,badge,multi?11:10,pair || multi?0x090b0e:0xffffff,NSTextAlignmentCenter,true);
        if(!grid)fill(rect(x+1,NSMaxY(r)-19,w-2,18),0x090b0e,0,.83);
        auto line=rect(x+5,NSMaxY(r)+(grid?2:-19),w-10,18);
        auto label=line;
        double size=grid?12:10;
        label.size.width-=mark.stars*size;
        auto name=string(pathText(p->path.filename()));
        if(!grid && mark.stars){
            // Keep the frame number visible with a five-star rating. Never
            // cut a Unicode filename in the middle of a composed character.
            name=name.stringByDeletingPathExtension;
            auto font=[NSFont systemFontOfSize:10 weight:current?NSFontWeightSemibold:NSFontWeightRegular];
            if([name sizeWithAttributes:@{NSFontAttributeName:font}].width>label.size.width){
                auto tail=[NSMutableParagraphStyle new];
                tail.lineBreakMode=NSLineBreakByTruncatingHead;
                [name drawInRect:NSInsetRect(label,0,2) withAttributes:@{NSFontAttributeName:font,
                    NSParagraphStyleAttributeName:tail,NSForegroundColorAttributeName:color(current?0xffffff:0xcfdaeb)}];
                name=nil;
            }
        }
        text(name,label,grid?12:10,current?0xffffff:0xcfdaeb,NSTextAlignmentLeft,current);
        stars(line,mark.stars,size);
        auto right=NSMaxX(r)-5;
        auto badgeRight=[&](NSString* title,unsigned tint,double width){
            if(right-width<NSMaxX(badge)+2)return;
            auto box=rect(right-width,y+5,width,16);
            fill(box,0x080b10,3,.88);text(title,box,width<20?12:10,tint,NSTextAlignmentCenter,true);
            right-=width+3;
        };
        if(mark.flag)badgeRight(mark.flag>0?@"✓":@"×",mark.flag>0?flagInk[0]:flagInk[2],18);
        if(!review.problem.empty())badgeRight(@"!",0xffbd5b,18);
        if(b.paired(p))badgeRight(@"JPG",0xd5e0ef,29);
    }
    if(grid && b.grid.style==2){
        const auto& m=p->meta;
        double top=NSMaxY(r)+20;
        auto line=[&](NSString* value,unsigned ink){
            text(value,rect(x+5,top,w-10,16),11,ink);
            top+=16;
        };
        auto exposure=string(m.shutterText()+L"   "+m.apertureText());
        auto iso=m.iso?string(L"ISO "+m.isoText()):@"";
        if(w<134){
            line(m.when.size()>=10?string(m.when.substr(0,10)):@"—",0x9faabd);
            line(m.when.size()>=19?string(m.when.substr(11,8)):@"无拍摄时间",0xe6eaf0);
            line(exposure,0xb4c0d3);line(iso,0xb4c0d3);
        }else{
            line(m.when.empty()?@"无拍摄时间":string(m.when.substr(0,19)),0xe6eaf0);
            line([NSString stringWithFormat:@"%@   %@",exposure,iso],0xb4c0d3);
        }
    }
    if(mark.color)fill(rect(x+3,y+2,w-6,3),swatches[mark.color],1);
    stroke(r,current?0xe7f1ff:pair?0xe6eaf0:multi?0x7298ca:0x2a303b,3,current?1.6:1);
    if(current)stroke(NSInsetRect(r,-2,-2),0x5798ff,4,1.5);
}
void contactSheet(const Layout& l,Browser& b,NSRect dirty,const FramePtr& primary,bool failed){
    [NSGraphicsContext saveGraphicsState];
    NSRectClip(l.canvas);
    const auto& g=b.grid;
    for(int i=g.first();i<g.end();++i){
        auto t=g.tile(i);
        auto r=rect(t.x,l.canvas.origin.y+t.y,t.w,t.h);
        if(NSIntersectsRect(dirty,rect(t.x-3,r.origin.y-3,t.w+6,t.h+g.caption+6)))tile(b,i,r,true,primary,failed);
    }
    if(auto t=g.thumb();t.valid())fill(rect(t.x,l.canvas.origin.y+t.y,t.w,t.h),0x59687e,2.5);
    [NSGraphicsContext restoreGraphicsState];
}
void film(const Layout& l,Browser& b) {
    if(!l.slots)return;
    fill(l.strip,0x101318);
    fill(rect(0,l.strip.origin.y,l.strip.size.width,1),0x2a303b);
    for(int col=0;col<l.slots;++col){
        int pos=col+b.first();
        if(pos>=b.count())break;
        tile(b,pos,rect(9+col*l.pitch,l.strip.origin.y+7,l.pitch-7,l.strip.size.height-14),false);
    }
}
void compareBar(const Layout& l,Browser& b,NSString* issue,NSString* peerIssue){
    auto w=std::floor(l.tools.size.width/2);
    for(bool left:{true,false}){
        bool active=left==b.activeLeft();
        double x=left?8:w+54,end=left?w-52:2*w-10;
        auto badge=rect(x,46,24,22);
        fill(badge,active?0x26354d:0x1d222b,4);
        text(left?@"X":@"Y",badge,13,active?0x96c0ff:0xabb8cb,NSTextAlignmentCenter,true);
        text(active?@"当前":@"固定",rect(x+31,40,35,34),11,active?0x96c0ff:0x9faabd,NSTextAlignmentLeft,true);
        auto p=b.at(left?b.left():b.right());
        auto problem=active?issue:peerIssue;
        double extra=end-x>=348?82:0;
        auto mark=b.review(p).tags.mark(b.colors);
        auto right=end-extra;
        if(mark.stars){
            text([NSString stringWithFormat:@"%d ★",mark.stars],rect(right-34,40,32,34),11,0xfac154,NSTextAlignmentCenter,true);
            right-=35;
        }
        if(mark.color){fill(rect(right-14,52,10,10),swatches[mark.color],5);right-=18;}
        if(mark.flag){
            text(mark.flag>0?@"✓":@"×",rect(right-18,40,17,34),13,mark.flag>0?flagInk[0]:flagInk[2],NSTextAlignmentCenter,true);
            right-=18;
        }
        text(string(pathText(p->path.filename())),rect(x+66,40,right-x-69,34),12,
             active?0xe6eaf0:0xb4c0d3,NSTextAlignmentLeft,active);
        if(extra){
            NSString* mode=problem.length?@"读取失败":!p->meta.raw?@"JPEG":
                (b.raw || (b.view.zoom && !p->meta.fullPreview))?@"RAW 显影":@"机内预览";
            text(mode,rect(end-extra,40,extra,34),11,problem.length?0xf4bb52:0x9faabd,NSTextAlignmentRight);
        }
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
    if([self.glyph isEqualToString:@"compareXY"]){
        auto icon=rect(NSMidX(r)-10,NSMidY(r)-6,20,12);
        stroke(icon,ink,1);
        fill(rect(NSMidX(r),NSMinY(icon),1,12),ink);
        text(@"X",rect(NSMinX(icon),0,10,r.size.height),8,ink,NSTextAlignmentCenter,true);
        text(@"Y",rect(NSMidX(icon),0,10,r.size.height),8,ink,NSTextAlignmentCenter,true);
        return;
    }
    if([self.glyph isEqualToString:@"gridDetails"]){
        text(self.title,rect(0,0,r.size.width-34,r.size.height),12,ink,NSTextAlignmentCenter,self.active);
        auto track=rect(NSMaxX(r)-34,NSMidY(r)-6,26,12);
        fill(track,self.active?0x488cf1:0x515e70,6);
        fill(rect(NSMinX(track)+(self.active?15:1),NSMinY(track)+1,10,10),0xffffff,5);
        return;
    }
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
