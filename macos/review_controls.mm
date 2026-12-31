#include "review_controls.hpp"
using namespace ui;
int ui::reviewIndex(desktop::Action a){
    using C=desktop::Command;
    switch(a.id){
    case C::Flag:return Keep+1-a.value;
    case C::Stars:return Stars0+a.value;
    case C::Color:return Color0+a.value;
    case C::MarkScope:return a.value==2?-1:OnlyThis+a.value;
    case C::ResetFilter:return ResetFilters;
    case C::FlagFilter:return FlagKeep+1-a.value;
    case C::StarsFilter:return AtLeast1+a.value-1;
    case C::ColorFilter:return MatchRed+a.value-1;
    case C::PairFilter:return WithJpeg;
    case C::Sort:return ReverseOrder;
    case C::ToggleFilters:return PauseFilters;
    case C::Lock:return Protect;
    case C::FilterBar:return FilterBar;
    case C::StackMenu:return QuickMark;
    case C::Undo:return UndoMark;
    case C::Redo:return RedoMark;
    default:return -1;
    }
}

@implementation ARReviewControls
- (instancetype)initWithHost:(NSView<NSTextFieldDelegate>*)view action:(SEL)action {
    self=[super init];if(!self)return nil;
    search=[[NSTextField alloc] initWithFrame:NSZeroRect];
    search.bordered=NO;search.bezeled=NO;search.drawsBackground=NO;
    search.focusRingType=NSFocusRingTypeNone;search.textColor=color(0xe6eaf0);
    [(NSTextFieldCell*)search.cell setUsesSingleLineMode:YES];[(NSTextFieldCell*)search.cell setScrollable:YES];
    search.controlSize=NSControlSizeSmall;
    search.font=[NSFont systemFontOfSize:12];
    search.placeholderString=@"文件名 / 镜头…";
    search.lineBreakMode=NSLineBreakByTruncatingTail;
    search.delegate=view;
    search.toolTip=@"搜索文件名、机型、镜头、ISO 和拍摄时间    ⌘F";
    [search setAccessibilityLabel:@"搜索照片"];
    [view addSubview:search];
    auto button=[&](int i,NSString* title,NSString* tip){
        auto a=[[ARButton alloc] initWithFrame:NSZeroRect];
        a.bordered=NO;a.hidden=YES;a.title=title;a.toolTip=tip;a.tag=i;a.target=view;a.action=action;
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
            if(i==Selected){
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
        if(a.active!=on){a.active=on;[a setAccessibilityValue:@(on)];}
    }
}
@end
