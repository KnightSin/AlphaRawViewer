#include "ui.hpp"

namespace c2 {
using namespace theme;

// Controls and text fields consume their own keys before this dispatch.
// Unchanged shortcuts are shared with the original Alpha layout.
bool PhotoView::classicKey(unsigned k,bool ctrl,bool shift,bool repeat,bool alt){
    auto& s=m.state;
    auto go=[&](Command id,int value=0){action({id,value,repeat});return true;};
    auto once=[&](Command id,int value=0){return repeat||go(id,value);};
    auto loupe=[&]{
        if(s.grid||m.split()||s.survey)go(Command::Single);
        if(!s.hand)go(Command::ExitArea);
    };
    auto develop=[&]{
        loupe();
        if(m.pairedView())go(Command::Raw);
        if(m.raw())go(Command::Develop);
        else m.feedback(L"RAW 预览仅适用于 RAW 原片");
        return true;
    };
    if(ctrl&&alt){
        if(k=='F')return once(shift?Command::Library:Command::ScreenNormal);
        if(k=='L'&&!shift)return once(Command::Lock);
        if(k=='U'&&!shift)return once(Command::LoadCube);
        if(k=='B'&&shift)return once(Command::Backup);
        if(k=='R'&&!shift&&m.quickCrop())return once(Command::ClearArea);
        if(k=='1'&&!shift)return s.grid||once(Command::Grid);
        if(k=='2'&&!shift)return repeat||develop();
        if(k=='0'&&!shift){
            if(s.grid||s.survey)go(Command::Single);
            if(s.zoom!=1)go(Command::Actual);
            return true;
        }
        return false;
    }
    if(ctrl){
        switch(k){
        case VK_LEFT:case VK_RIGHT:return go(k==VK_LEFT?Command::Prev:Command::Next);
        case VK_OEM_PLUS:case VK_ADD:case VK_OEM_MINUS:case VK_SUBTRACT:{
            bool in=k==VK_OEM_PLUS||k==VK_ADD;
            if(s.grid)return go(in?Command::GridLarger:Command::GridSmaller);
            if(!s.survey&&layout.image.valid())wheel(layout.viewport.cx(),layout.viewport.cy(),in?1.f:-1.f,false);
            return true;
        }
        case 'F':return once(shift?Command::ScreenClean:Command::Search);
        case 'B':return once(shift?Command::QuickClear:Command::QuickShow);
        case 'I':return once(Command::InfoOverlay,1);
        case 'L':return once(shift?Command::Lights:Command::ToggleFilters,shift?2:0);
        case 'R':return once(shift?Command::Refresh:Command::Reveal);
        case 'H':if(shift&&s.grid)return once(Command::GridStyle,1);break;
        }
        return false;
    }
    if(alt)return false;
    if(s.survey&&(k==VK_PRIOR||k==VK_NEXT)){
        int start=m.surveyStart()+(k==VK_NEXT?1:-1)*Workspace::surveyPageSize;
        auto& list=m.surveyIndices();
        if(start>=0&&start<int(list.size()))go(Command::Select,list[start]);
        return true;
    }
    if((k==VK_PRIOR||k==VK_NEXT)&&s.zoom>0&&!s.grid&&layout.image.valid()){
        auto im=layout.image,view=layout.viewport;
        float edge=std::min(.5f,view.h/(2*im.h));
        s.cy=std::clamp((view.cy()-im.y)/im.h+(k==VK_NEXT?1:-1)*1.8f*edge,edge,1-edge);
        return true;
    }
    if(k==VK_DOWN&&m.split())return once(Command::SwapSides);
    if(k==VK_OEM_3){
        if(!repeat){
            auto flag=m.commonMark().flag;
            action({Command::Flag,flag==1?-1:flag==-1?0:1,false,autoAdvance_!=shift});
        }
        return true;
    }
    if(k==VK_OEM_5){
        if(!s.grid&&!s.survey&&(s.develop||m.adjusted()))return once(Command::Compare);
        return once(Command::FilterBar);
    }
    if(k==VK_RETURN&&!s.hand&&!s.grid&&!m.split())return once(Command::ExitArea);
    // A protected RAW may open a temporary region instead. X must never
    // reject a photo while the user is working on a rectangle.
    if(!s.hand&&!s.grid&&!s.survey&&!m.split()){
        if(k=='A'&&!shift)return once(Command::RatioLock);
        if(k=='X')return once(Command::RatioFlip);
    }
    if(k==VK_SPACE){
        if(shift)return once(m.pairedView()?Command::Raw:Command::Jpeg);
        if(s.grid||s.survey||m.split()){if(!repeat)loupe();return true;}
        return once(Command::Actual);
    }
    switch(k){
    case 'N':return once(Command::Survey);
    case 'D':return repeat||develop();
    case 'C':return m.split()||once(Command::SideBySide);
    case 'E':case VK_RETURN:{
        bool leaveDevelop=k=='E'&&s.develop&&!s.look&&!s.grid&&!m.split()&&!s.survey;
        loupe();
        if(leaveDevelop&&m.raw()&&!m.pairedView())go(Command::Embedded);
        return true;
    }
    case 'B':
        if(!repeat)action({Command::QuickAdd,0,false,autoAdvance_!=shift});
        return true;
    case 'F':return once(shift?Command::Fullscreen:Command::ScreenPreview);
    case 'I':return once(Command::InfoOverlay);
    case 'L':return once(Command::Lights,shift?-1:1);
    case 'J':
        if(shift)return once(Command::Focus);
        if(s.grid)return once(Command::GridStyle);
        break;
    case 'T':return once(Command::Toolbar);
    case VK_TAB:return once(shift?Command::AllPanels:Command::Sidebar);
    case VK_F6:return once(Command::Strip);
    case VK_F8:return once(Command::Sidebar);
    case 'R':if(!shift&&m.quickCrop())return once(Command::ExitArea);break;
    }
    return false;
}

void PhotoView::screen(Command key){
    auto& s=m.state;
    bool exit=key==Command::ScreenNormal||s.immersive;
    if(exit){
        s.immersive=false;
        if(fullscreen&&external)external({Command::Fullscreen});
        if(key==Command::ScreenNormal){s.panelsHidden=false;s.lights=0;}
        auto previous=std::exchange(returnView_,Command::None);
        if(previous==Command::Grid&&!s.grid)m.run({Command::Grid});
        if(previous==Command::Survey&&m.pickedCount()>1)m.run({Command::Survey});
        if(previous==Command::SideBySide&&returnFixed_)
            m.resumePair(returnFixed_,returnOther_,returnLeft_);
        returnFixed_.reset();
        return;
    }
    s.lights=0;
    if(key==Command::ScreenPreview){
        if(!m.selected())return;
        returnView_=s.grid?Command::Grid:s.survey?Command::Survey:m.split()?Command::SideBySide:Command::Single;
        returnFixed_=m.otherPhoto();returnOther_=m.otherIndex();returnLeft_=m.activeLeft();
        m.run({Command::Single});
        if(!s.hand)m.run({Command::ExitArea});
    }
    s.immersive=true;
    if(!fullscreen&&external)external({Command::Fullscreen});
}

void PhotoView::drawInfo(){
    auto p=m.display();
    if(!p||m.state.grid||m.state.survey||!m.state.info||!layout.image.valid())return;
    auto& ex=p->meta;
    bool camera=m.state.info==2;
    auto r=layout.viewport;
    Box box{r.x+14,r.y+14,std::min(r.w-28,360.f),72};
    if(box.w<120)return;
    g().fill(box,black,5,.76f);
    auto line=[&](std::wstring text,int i){
        g().text(text,{box.x+11,box.y+5+i*20.f,box.w-22,21},i?12.f:14.f,high,Align::Left,!i);
    };
    line(camera?ex.cameraName():p->path.filename().native(),0);
    line(camera?ex.lens:ex.when,1);
    line(camera?ex.focalText()+L"    "+ex.apertureText()+L"    "+ex.shutterText()+L"    ISO "+ex.isoText():
        std::format(L"{} × {}    ·    {} / {}",ex.width,ex.height,m.index()+1,m.count()),2);
}

void PhotoView::dimSurroundings(){
    int lights=m.state.lights;
    if(!lights)return;
    auto all=layout.all;
    auto keep=m.state.grid||m.split()||m.state.survey||!layout.image.valid()?
        layout.canvas:intersection(layout.image,layout.viewport);
    auto shade=[&](Box r){if(r.valid())g().fill(r,0x000000,0,lights==1?.78f:1.f);};
    shade({0,0,all.w,keep.y});shade({0,keep.y+keep.h,all.w,all.h-keep.y-keep.h});
    shade({0,keep.y,keep.x,keep.h});shade({keep.x+keep.w,keep.y,all.w-keep.x-keep.w,keep.h});
}
void PhotoView::classicHelp(Box card){
    using Row=std::pair<std::wstring_view,std::wstring_view>;
    constexpr int rows=17;
    static constexpr Row library[]{
        {L"G  /  E  /  空格",L"网格 / 单张 / 单张与 100%"},
        {L"C  /  N",L"双图对比 / 多张筛选"},
        {L"↑  /  ↓   对比时",L"提升候选图 / 交换左右"},
        {L"←  /  →",L"上一张 / 下一张"},
        {L"Shift + 方向键",L"扩大或缩小选区"},
        {L"Ctrl + 单击",L"逐张增减，单击已选项切换主图"},
        {L"Shift + 单击",L"连续选择，加 Ctrl 追加范围"},
        {L"Ctrl + A / D",L"全选 / 全不选"},
        {L"Ctrl + Shift + D",L"仅保留主照片，按 / 移出主照片"},
        {L"Ctrl + Alt + A",L"选择留用照片"},
        {L"Ctrl+Alt+Shift+D",L"只保留选区内的留用照片"},
        {L"Ctrl + G",L"组合，Ctrl+Shift+G 解除分组"},
        {L"S  /  Shift + S",L"折叠或展开 / 设为封面"},
        {L"Ctrl + Shift + N",L"移动所选照片至新文件夹"},
        {L"Ctrl + R",L"在资源管理器定位原片"},
        {L"Ctrl + O",L"打开文件夹，加 Shift 打开照片"},
        {L"Ctrl+Alt+Shift+F",L"搜索本机所有磁盘的 RAW"},
        {L"P  /  U  /  X",L"留用 / 清除旗标 / 排除"},
        {L"Ctrl + ↑ / ↓",L"逐级提高或降低旗标状态"},
        {L"反引号   \x60",L"循环切换旗标"},
        {L"1 – 5  /  0",L"评星 / 清除星级"},
        {L"[   /   ]",L"降低或提高一星"},
        {L"6 – 9  /  V",L"红黄绿蓝 / 紫，再按一次清除"},
        {L"Caps Lock",L"单张打标后自动前进"},
        {L"Shift + 标记键",L"临时反转自动前进"},
        {L"Ctrl + Alt + L",L"开启或关闭防误标"},
        {L"B  /  Shift + B",L"切换快速收藏 / 切换后前进"},
        {L"Ctrl + B",L"查看当前来源快速收藏 / 返回"},
        {L"Ctrl + Shift + B",L"清空当前来源的快速收藏"},
        {L"Ctrl + F",L"搜索当前来源"},
        {L"\\   /   Ctrl + L",L"显示筛选栏 / 暂停或恢复筛选"},
        {L"Ctrl + Z",L"撤销一步，批量操作整批恢复"},
        {L"Ctrl + Shift + Z",L"重做一步，也可 Ctrl+Y"},
        {L"Esc",L"退出当前操作或返回网格"}
    };
    static constexpr Row display[]{
        {L"F  /  Shift + F",L"全屏看图 / 切换窗口全屏"},
        {L"Ctrl + Shift + F",L"无面板全屏，保留当前视图"},
        {L"Ctrl + Alt + F",L"恢复普通窗口"},
        {L"L  /  Shift + L",L"正向 / 反向切换熄灯模式"},
        {L"Ctrl + Shift + L",L"调暗 / 恢复周围界面"},
        {L"Tab  /  Shift + Tab",L"侧栏 / 所有面板"},
        {L"F6  /  F8",L"胶片带 / 右侧栏"},
        {L"T",L"显示或隐藏工具栏"},
        {L"I  /  Ctrl + I",L"轮换 / 显隐照片信息"},
        {L"J   网格时",L"切换网格信息样式"},
        {L"Z  /  Ctrl+Alt+0",L"切换缩放 / 直接查看 100%"},
        {L"Ctrl + = / −",L"放大或缩小，网格中也可用 = / −"},
        {L"PgUp / PgDn",L"翻页，放大后上下平移"},
        {L"Shift + J  /  J",L"显示对焦框 / 单张放大到焦点"},
        {L"K",L"切图时保持缩放和位置"},
        {L"Shift + 空格",L"切换同拍 RAW / JPEG"},
        {L"F5",L"刷新当前来源"},
        {L"D  /  Ctrl+Alt+2",L"进入 RAW 预览"},
        {L"E  /  Enter",L"返回单张浏览"},
        {L"\\   显影时",L"切换原始预览与当前效果"},
        {L"Ctrl + Alt + U",L"加载 .cube LUT"},
        {L"R  /  Q",L"正式裁切 / 临时框选"},
        {L"A   裁切时",L"切换比例锁定"},
        {L"X   裁切时",L"切换横竖构图"},
        {L"O   裁切时",L"切换构图辅助线"},
        {L"Ctrl + Alt + R",L"清除当前裁切"},
        {L"[   /   ]   裁切时",L"微调旋转角度，按 Shift 加快"},
        {L"Alt + 拖动边角",L"以选框中心对称缩放"},
        {L"H  /  Esc",L"退出裁切，保留已保存的构图"},
        {L"O  /  Shift + O",L"浏览时预览裁切 / 显隐裁切框"},
        {L"Shift + H",L"切换全图和局部直方图"},
        {L"Ctrl + Alt + Shift + B",L"备份标记缓存"},
        {L"Ctrl + /  或 F1",L"打开或关闭快捷键帮助"},
        {L"←  /  →   帮助中",L"切换快捷键页"}
    };
    static_assert(std::size(library)==rows*2&&std::size(display)==rows*2);
    auto keys=helpPage_?display:library;
    for(int i=0;i<2;++i)
        button({card.x+card.w-310+i*119.f,card.y+17,115,27},{Command::HelpPage,i},
            i?L"显示与裁切":L"选片与整理",Icon::None,helpPage_==i,true,{},accent,12,true);
    float step=(card.h-110)/rows;
    for(int i=0;i<rows*2;++i){
        float x=card.x+18+(i/rows)*(card.w-22)/2,y=card.y+57+i%rows*step;
        g().fill({x,y+2,124,step-5},control,4);
        g().text(keys[i].first,{x,y+2,124,step-5},11.2f,accent,Align::Middle,true);
        g().text(keys[i].second,{x+135,y,(card.w-22)/2-148,step},11.8f,high);
    }
    g().text(L"Lightroom Classic 键位     ·     ← → 翻页     ·     Esc 返回",{card.x+20,card.y+card.h-43,card.w-198,31},12,mid);
    button({card.x+card.w-166,card.y+card.h-41,146,26},{Command::KeyLayout},
        L"切换到 Alpha 2.1 键位",Icon::None,false,true,{},accent,11.5f);
}
} // namespace c2
