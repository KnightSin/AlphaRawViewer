#include "review_controls.hpp"

using namespace ui;
namespace {
void ring(NSRect r,unsigned ink,CGFloat width=1){
    [color(ink) setStroke];
    auto p=[NSBezierPath bezierPathWithOvalInRect:r];p.lineWidth=width;[p stroke];
}
void star(CGFloat x,CGFloat y,CGFloat size,bool on,bool hot){
    auto path=[NSBezierPath bezierPath];
    for(int i=0;i<10;++i){
        double a=i*M_PI/5,r=size*(i%2?.23:.5);
        auto p=NSMakePoint(x+r*std::sin(a),y-r*std::cos(a));
        if(!i)[path moveToPoint:p];else [path lineToPoint:p];
    }
    [path closePath];
    if(on){[color(0xfac154) setFill];[path fill];}
    else {[color(hot?0xfac154:0x8491a5) setStroke];path.lineWidth=1;[path stroke];}
}
}
void ui::stars(NSRect r,int count,double size){
    for(int i=0;i<count;++i)star(NSMaxX(r)-size*(i+.5),NSMidY(r),size-.5,true,false);
}
@implementation ARReviewButton {
    NSTrackingArea* _tracking;
    BOOL _hot;
}
- (BOOL)isFlipped {return YES;}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if(_tracking)[self removeTrackingArea:_tracking];
    _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseEnteredAndExited|NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect
        owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}
- (void)mouseEntered:(NSEvent*)event {_hot=YES;self.needsDisplay=YES;}
- (void)mouseExited:(NSEvent*)event {_hot=NO;self.needsDisplay=YES;}
- (void)setEnabled:(BOOL)value {[super setEnabled:value];self.needsDisplay=YES;}
- (void)drawRect:(NSRect)dirty {
    auto r=self.bounds;
    int i=int(self.tag);
    auto cx=NSMidX(r),cy=NSMidY(r);
    bool hot=self.enabled && _hot;
    auto ctx=NSGraphicsContext.currentContext.CGContext;
    CGContextSaveGState(ctx);
    if(!self.enabled)CGContextSetAlpha(ctx,.43);
    unsigned ink=self.active?0x96c0ff:hot?0xffffff:0xbac6d7;
    bool panel=i<=Reject;
    int flag=panel?i:i>=FlagKeep && i<=FlagReject?i-FlagKeep:-1;
    if(flag>=0 && self.active)ink=flagInk[flag];
    if(i==Protect && self.active)ink=0xffc05c;
    if([self.cell isHighlighted])fill(r,0x34435a,4);
    else if(hot)fill(r,0x273140,4);
    else if(self.active && (i<=Reject || i==Stars0 || i==Color0 || (i>=OnlyThis && i<=FlagReject) || i>=WithJpeg)){
        fill(r,flag==0?0x163a31:flag==2?0x43242d:i==Protect?0x423428:0x26354d,4);
        auto edge=[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r,.5,.5) xRadius:4 yRadius:4];
        [color(ink,.5) setStroke];[edge stroke];
    }else if(i>=Protect)fill(r,0x1d222b,4);
    if(panel){
        auto cap=rect(NSMaxX(r)-23,cy-8,17,16);
        fill(cap,0x10151c,3);
        text((@[@"P",@"U",@"X"])[i],cap,10,0xbac6d7,NSTextAlignmentCenter,true);
        text(self.title,rect(1,0,r.size.width-24,r.size.height),12,ink,NSTextAlignmentCenter,true);
    }else if((i>Stars0 && i<=Stars5) || (i>=AtLeast1 && i<=AtLeast5)){
        star(cx,cy+.4,i<=Stars5?16:13,self.active,hot);
    }else if((i>=Color0 && i<=Color5) || (i>=MatchRed && i<=MatchPurple)){
        int v=i<=Color5?i-Color0:i-MatchRed+1;
        CGFloat d=i<=Color5?11:9;
        auto dot=rect(cx-d/2,cy-d/2,d,d);
        if(self.active || hot)ring(NSInsetRect(dot,-2.6,-2.6),0xe6eaf0,1.3);
        if(v)fill(dot,swatches[v],d/2);
        else{
            ring(dot,swatches[0],1.2);
            [color(swatches[0]) setStroke];
            [NSBezierPath strokeLineFromPoint:NSMakePoint(cx-4,cy+4) toPoint:NSMakePoint(cx+4,cy-4)];
        }
    }else if(i==ReverseOrder || i==PauseFilters || i==FilterBar || i==QuickMark || i==Protect || i==UndoMark || i==RedoMark){
        NSString* glyph=i==ReverseOrder?(self.active?@"arrow.up":@"arrow.down"):
            i==PauseFilters?(self.active?@"play.fill":@"pause.fill"):
            i==FilterBar?@"line.3.horizontal.decrease.circle":
            i==UndoMark?@"arrow.uturn.backward":i==RedoMark?@"arrow.uturn.forward":
            i==QuickMark?@"flag":self.active?@"lock.fill":@"lock.open";
        auto icon=[NSImage imageWithSystemSymbolName:glyph accessibilityDescription:self.title];
        auto config=[NSImageSymbolConfiguration configurationWithPaletteColors:@[color(ink)]];
        icon=[icon imageWithSymbolConfiguration:config];
        bool label=(i==Protect || i==UndoMark || i==RedoMark) && r.size.width>48;
        if(icon){
            auto scale=std::min(15/icon.size.height,15/icon.size.width);
            auto w=scale*icon.size.width,h=scale*icon.size.height;
            [icon drawInRect:rect((label?14:cx)-w/2,cy-h/2,w,h) fromRect:NSZeroRect
                operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
        }
        if(label)text(self.title,rect(23,0,r.size.width-27,r.size.height),11,ink,NSTextAlignmentCenter);
    }else text(self.title,r,11,ink,NSTextAlignmentCenter,self.active);
    CGContextRestoreGState(ctx);
}
@end

@implementation ARReviewControls
- (instancetype)initWithHost:(NSView<NSSearchFieldDelegate>*)view action:(SEL)action {
    self=[super init];if(!self)return nil;
    search=[[NSSearchField alloc] initWithFrame:NSZeroRect];
    search.controlSize=NSControlSizeSmall;
    search.font=[NSFont systemFontOfSize:12];
    search.placeholderString=@"文件名 / 镜头…";
    search.sendsSearchStringImmediately=YES;
    search.delegate=view;
    search.toolTip=@"搜索文件名、机型、镜头、ISO 和拍摄时间    ⌘F";
    [search setAccessibilityLabel:@"搜索照片"];
    [view addSubview:search];
    auto button=[&](int i,NSString* title,NSString* tip){
        auto a=[[ARReviewButton alloc] initWithFrame:NSZeroRect];
        a.bordered=NO;a.title=title;a.toolTip=tip;a.tag=i;a.target=view;a.action=action;
        a.focusRingType=NSFocusRingTypeExterior;
        [a setAccessibilityLabel:tip];
        buttons[i]=a;[view addSubview:a];
    };
    NSArray* names=@[@"留用",@"无旗标",@"排除"];
    for(int i=0;i<3;++i){
        button(Keep+i,names[i],(@[@"留用    P",@"清除旗标    U",@"排除，保留原片    X"])[i]);
        button(FlagKeep+i,names[i],[NSString stringWithFormat:@"筛选%@，可多选",names[i]]);
    }
    NSArray* colors=@[@"清除颜色",@"红色",@"黄色",@"绿色",@"蓝色",@"紫色"];
    for(int i=0;i<=5;++i){
        auto stars=[NSString stringWithFormat:@"%d 星",i];
        button(Stars0+i,i?stars:@"0",i?[NSString stringWithFormat:@"%@，再点一次清除",stars]:@"清除星级    0");
        button(Color0+i,colors[i],[NSString stringWithFormat:@"%@    %@",colors[i],(@[@"",@"6",@"7",@"8",@"9",@"V"])[i]]);
        if(!i)continue;
        button(AtLeast1+i-1,stars,[NSString stringWithFormat:@"至少 %@，再点一次取消",stars]);
        button(MatchRed+i-1,colors[i],[NSString stringWithFormat:@"只显示%@标签，再点一次取消",colors[i]]);
    }
    button(OnlyThis,@"仅当前",@"仅修改主照片");
    button(Selected,@"全部所选",@"修改全部所选 RAW");
    button(ResetFilters,@"全部",@"清除全部筛选和搜索");
    button(WithJpeg,@"含同名 JPG",@"只显示有同名 JPEG 的 RAW");
    button(ReverseOrder,@"排序",@"切换拍摄时间升序、降序");
    button(PauseFilters,@"暂停筛选",@"暂停或恢复筛选    ⌘L");
    button(Protect,@"防误标",@"锁定或解锁标记    ⌥⌘L");
    button(FilterBar,@"筛选栏",@"显示或隐藏筛选栏    \\");
    button(QuickMark,@"选片标记",@"选片标记与星级评定");
    button(UndoMark,@"撤销",@"撤销上一次选片标记    ⌘Z");
    button(RedoMark,@"重做",@"重做上一次选片标记    ⇧⌘Z");
    return self;
}
- (void)arrange:(const Layout&)l browser:(const Browser&)b right:(CGFloat)right {
    double width=l.header.size.width;
    bool panel=l.panel.size.width>0;
    auto frame=[&](int i,NSRect r,bool visible=true){
        auto a=buttons[i];a.hidden=!visible;a.frame=r;
    };
    double end=right-6;
    if(!panel){end-=33;frame(QuickMark,rect(end,7,30,26));}
    else buttons[QuickMark].hidden=YES;
    end-=33;frame(FilterBar,rect(end,7,30,26));
    double lockWidth=width>=1060?76:30;
    end-=lockWidth+3;frame(Protect,rect(end,7,lockWidth,26));
    folderEnd=end-10;
    double historyWidth=width<930?27:55;
    frame(UndoMark,rect(8,NSMinY(l.footer)+3,historyWidth,20));
    frame(RedoMark,rect(11+historyWidth,NSMinY(l.footer)+3,historyWidth,20));

    const double left=NSMinX(l.panel)+12,w=l.panel.size.width-24;
    bool scope=panel && b.selectedCount()>1 && !b.split() && !b.inGrid();
    frame(OnlyThis,rect(left+w-154,263,53,22),scope);
    frame(Selected,rect(left+w-100,263,100,22),scope);
    double bw=(w-8)/3;
    for(int i=0;i<3;++i)frame(Keep+i,rect(left+2+i*(bw+2),291,bw,29),panel);
    double step=std::min(29.,(w-70)/6);
    for(int i=0;i<=5;++i){
        double x=left+w-step*(6-i);
        frame(Stars0+i,rect(x,324,step,24),panel);
        frame(Color0+i,rect(x,350,step,24),panel);
    }

    auto area=l.filters;
    bool bar=area.size.height>0;
    search.hidden=!bar;
    if(!bar){
        for(int i=ResetFilters;i<=PauseFilters;++i)buttons[i].hidden=YES;
        return;
    }
    double span=area.size.width,cy=NSMidY(area),x=10;
    bool small=span<880;
    // Allow a five-digit numerator and denominator even when the
    // information panel first appears at a 930-point window width.
    double tw=std::min(std::clamp(span*(small?.16:.20),96.,264.),span-586.);
    tw=std::max(tw,80.);
    search.frame=rect(x,cy-11,tw,22);
    auto placeholder=small?@"搜索":@"文件名 / 镜头…";
    if(![search.placeholderString isEqualToString:placeholder])search.placeholderString=placeholder;
    x+=tw+9;
    auto cell=[&](int i,double width){
        frame(i,rect(x,cy-12,width,24));x+=width;
    };
    cell(ResetFilters,small?36:44);x+=3;
    for(int i=0;i<3;++i){cell(FlagKeep+i,(small?35:43)+(i==1?12:0));x+=2;}
    x+=9;
    starLabel=span>=974?rect(x,cy-12,32,24):NSZeroRect;x+=starLabel.size.width;
    for(int i=0;i<5;++i)cell(AtLeast1+i,small?17:21);
    x+=10;
    for(int i=0;i<5;++i)cell(MatchRed+i,small?17:21);
    x+=8;
    buttons[WithJpeg].title=small?@"+ JPG":@"含同名 JPG";
    cell(WithJpeg,small?45:74);
    x+=6;
    frame(ReverseOrder,rect(span-36,cy-12,28,24));
    frame(PauseFilters,rect(span-65,cy-12,28,24));
    countRect=rect(x,cy-12,span-69-x,24);
}
- (void)sync:(const Browser&)b busy:(BOOL)scanning {
    auto mark=b.commonMark();
    auto& f=b.filter();
    bool enabled=b.canEdit() && !scanning;
    bool raw=b.batch() || (b.current() && b.current()->meta.raw);
    bool picked=b.selectedCount() && raw;
    for(int i=0;i<ControlCount;++i){
        auto a=buttons[i];
        bool on=false,allow=true;
        if(i<=Color5)allow=enabled;
        if(i<=Reject)on=picked && mark.flag==flags[i];
        else if(i<=Stars5)on=picked && i>Stars0 && mark.stars>=i-Stars0;
        else if(i<=Color5)on=picked && i>Color0 && mark.color==i-Color0;
        else if(i==OnlyThis || i==Selected){
            on=(i==Selected)==b.batch();
            bool show=b.selectedCount()>1 && !b.split() && !b.inGrid() && !buttons[Keep].hidden;
            if(a.hidden==show)a.hidden=!show;
            if(show && i==Selected){
                auto title=[NSString stringWithFormat:@"全部所选 %d",b.selectedCount()];
                if(![a.title isEqualToString:title])a.title=title;
            }
        }else if(i==ResetFilters)on=!f.active() && !b.paused();
        else if(i<=FlagReject)on=f.selected(flags[i-FlagKeep]);
        else if(i<=AtLeast5)on=f.stars>=i-AtLeast1+1;
        else if(i<=MatchPurple)on=f.color==i-MatchRed+1;
        else if(i==WithJpeg)on=f.paired;
        else if(i==ReverseOrder){on=b.reversed();allow=b.total()>0 && !scanning;}
        else if(i==PauseFilters){on=b.paused();allow=on || f.active();}
        else if(i==Protect)on=b.locked;
        else if(i==UndoMark || i==RedoMark)allow=b.canUndo(i==RedoMark);
        else if(i==FilterBar)on=!search.hidden || f.active();
        else if(i==QuickMark)on=picked && (mark.stars>0 || mark.color>0 || mark.flag==1 || mark.flag==-1);
        if(a.enabled!=allow)a.enabled=allow;
        if(a.active!=on){a.active=on;a.needsDisplay=YES;[a setAccessibilityValue:@(on)];}
    }
}
- (void)drawStrip:(const Layout&)l browser:(const Browser&)b {
    auto r=l.filters;
    if(!r.size.height)return;
    fill(r,0x101318);
    fill(rect(0,NSMinY(r),r.size.width,1),0x2a303b);
    fill(rect(0,NSMaxY(r)-1,r.size.width,1),0x2a303b);
    text(@"星级",starLabel,11,0xa2afc1);
    for(int i:{AtLeast5,MatchPurple,FlagReject}){
        auto x=NSMaxX(buttons[i].frame)+4;
        fill(rect(x,NSMidY(r)-8,1,16),0x313745);
    }
    NSString* summary=[NSString stringWithFormat:@"%d / %d",b.count(),b.total()];
    if(countRect.size.width>154 && b.selectedCount()>1)
        summary=[NSString stringWithFormat:@"已选 %d 张     %@",b.selectedCount(),summary];
    if(b.paused() && countRect.size.width>112)summary=[@"已暂停    " stringByAppendingString:summary];
    text(summary,countRect,11,b.filter().active()?0x96c0ff:0xbac6d7,NSTextAlignmentRight);
}
@end
