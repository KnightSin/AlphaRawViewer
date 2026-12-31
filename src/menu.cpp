#include "ui.hpp"

namespace c2 {
using namespace theme;
namespace {
constexpr std::array<std::wstring_view,3> tabs{L"文件",L"视图",L"工具"};
}

std::vector<PhotoView::MenuRow> PhotoView::menuRows() const {
    auto& s=m.state;
    bool classic=s.classic,photo=m.selected()!=nullptr,loaded=m.total()>0;
    std::vector<MenuRow> rows;
    auto add=[&](Command id,std::wstring_view label,Icon glyph=Icon::None,bool enabled=true,bool checked=false){
        rows.push_back({id,label,glyph,enabled,checked});
    };
    auto divider=[&]{add(Command::None,{},Icon::None,false);};
    if(menu_.page==0){
        add(Command::OpenFolder,L"打开文件夹…\tCtrl+O",Icon::OpenFolder);
        add(Command::OpenFile,L"打开照片…\tCtrl+Shift+O",Icon::Photo);
        add(Command::Library,classic?L"搜索所有本地磁盘的 RAW\tCtrl+Alt+Shift+F":L"搜索所有本地磁盘的 RAW\tCtrl+Shift+F",Icon::Disk);
        add(m.scanning?Command::Stop:Command::Refresh,m.scanning?L"停止扫描":L"重新扫描\tF5",
            m.scanning?Icon::Close:Icon::Refresh,m.scanning||m.source==Source::Library||!m.browse.location.empty());
        divider();
        add(Command::Search,L"查找当前来源…\tCtrl+F",Icon::Search,loaded||m.filter.active());
        add(Command::Reveal,classic?L"在资源管理器中定位\tCtrl+R":L"在资源管理器中定位\tCtrl+E",Icon::Folder,photo);
        add(Command::CopyName,L"复制照片路径\tCtrl+C",Icon::Restore,photo);
        add(Command::SelectionMove,L"移到新文件夹…\tCtrl+Shift+N",Icon::Move,photo&&!m.deselected()&&!m.scanning);
        add(Command::MoveExisting,L"移到已有文件夹…",Icon::OpenFolder,photo&&!m.deselected()&&!m.scanning);
        if(!m.lastMove.empty())add(Command::MoveReveal,L"打开上次移动的文件夹",Icon::OpenFolder);
        divider();
        add(Command::Close,L"退出\tAlt+F4",Icon::Close);
    }else if(menu_.page==1){
        add(Command::Grid,L"网格视图\tG",Icon::Grid,loaded,s.grid);
        add(Command::Single,L"单张视图\tE",Icon::Single,photo,!s.grid&&!m.split()&&!s.survey&&photo);
        add(Command::SideBySide,L"对比视图\tC",Icon::Split,m.count()>=2,m.split());
        add(Command::Survey,classic?L"筛选视图\tN":L"筛选视图",Icon::Survey,m.pickedCount()>1,s.survey);
        add(Command::GridDetails,L"网格详细参数",Icon::Info,s.grid,s.gridStyle==2);
        divider();
        add(Command::Jump,s.focusReturn?L"退出查看焦点\tJ":classic&&s.grid?L"查看焦点":L"查看焦点\tJ",
            Icon::Focus,s.focusReturn||m.focus().has_value(),bool(s.focusReturn));
        add(Command::PinZoom,L"切图保留缩放和位置\tK",Icon::Pin,true,s.keepZoom);
        divider();
        add(Command::Sidebar,classic?L"信息面板\tF8":L"信息面板\tI",Icon::Info,true,!s.panelsHidden&&s.panel);
        add(Command::Strip,classic?L"胶片带\tF6":L"胶片带\tB",Icon::Strip,!s.grid||classic,
            !s.panelsHidden&&(s.grid?classic&&s.gridStrip:s.strip));
        add(Command::Fullscreen,L"全屏\tF11",Icon::Maximize,true,fullscreen);
    }else{
        add(Command::StackSettings,L"分组设置…",Icon::Grid,loaded&&m.source!=Source::Jpeg);
        add(Command::LoadCube,classic?L"加载 .cube LUT…\tCtrl+Alt+U":L"加载 .cube LUT…\tCtrl+L",Icon::Plus,photo);
        divider();
        if(m.problemCount())add(Command::XmpRetry,L"重试 XMP 同步",Icon::Refresh);
        add(Command::Backup,classic?L"备份标记缓存\tCtrl+Alt+Shift+B":L"备份标记缓存\tCtrl+B",Icon::Disk);
        add(Command::Restore,L"导入旧版标记…",Icon::OpenFolder,!s.locked);
        add(Command::MoveRecover,L"检查并恢复中断的移动",Icon::Undo);
        add(Command::DataFolder,L"打开本地数据目录",Icon::Folder);
        divider();
        add(Command::KeyLayout,L"使用 Lightroom Classic 键位",Icon::Unchecked,true,classic);
        add(Command::Help,L"快捷键与操作\tF1",Icon::Help);
        divider();
        add(Command::CheckUpdate,downloading?L"取消下载更新":L"检查更新…",Icon::Refresh);
        add(Command::AutoUpdate,L"启动时自动检查更新",Icon::Unchecked,true,autoUpdate);
    }
    return rows;
}

void PhotoView::popupSurface(Box b){
    for(int i=7;i>0;--i)g().fill(inset(b,-float(i)),black,9,.08f);
    g().fill(b,top,7);
    g().stroke(inset(b,.5f),0x3c4655,1,7);
}
void PhotoView::menuRow(Box r,Action action,Icon glyph,std::wstring_view label,bool enabled,Ink tint,bool checked,bool focused){
    hit(r,action,{},enabled);
    bool over=enabled&&(focused||((!menuOpen()||menu_.focus==Command::None)&&hot(action)));
    if(checked||over)g().fill(r,over?hover:active,4);
    if(focused)g().stroke(inset(r,.5f),blue,1,4);
    auto color=!enabled?low:checked?accent:over?high:tint;
    float alpha=enabled?1.f:.6f;
    if(checked||glyph!=Icon::None)icon(checked?Icon::Check:glyph,r.x+14,r.cy(),14,color,alpha);
    auto key=label.find(L'\t');
    float keys=key==label.npos?0.f:std::max(32.f,float(label.size()-key-1)*7.4f+8);
    if(keys)g().text(label.substr(key+1),{r.x+r.w-keys-10,r.y,keys,r.h},11,enabled?mid:low,Align::Right,false,alpha);
    g().text(label.substr(0,key),{r.x+28,r.y,r.w-keys-40,r.h},12,color,Align::Left,checked,alpha);
}
void PhotoView::drawMainMenu(){
    auto rows=menuRows();
    auto& menu=menu_;
    auto anchor=find({Command::Menu});
    auto all=layout.all;
    float w=std::min(330.f,all.w-16),height=52;
    int count=0;
    for(auto& row:rows)if(row.id==Command::None)height+=9;else ++count;
    float step=std::min(29.f,std::floor((all.h-16-height)/count));
    height+=count*step;
    float x=menu.bounds.x,y=menu.bounds.y;
    if(!menu.atPointer&&anchor){x=anchor->box.x;y=anchor->box.y+anchor->box.h+6;}
    x=std::clamp(x,8.f,all.w-w-8);
    y=std::clamp(y,8.f,all.h-height-8);
    menu.bounds={x,y,w,height};
    // The popup owns hit testing. Never operate on a photo behind it.
    hits_.clear();
    if(anchor)hit(anchor->box,{Command::Menu});
    popupSurface(menu.bounds);
    x+=9;y+=9;w-=18;
    g().fill({x,y,w,28},black,5);
    float tab=(w-6)/tabs.size();
    for(int i=0;i<int(tabs.size());++i)
        button({x+2+i*(tab+1),y+2,tab,24},{Command::MenuTab,i},tabs[i],Icon::None,menu.page==i,true,{},accent,12,true);
    y+=34;
    for(auto& row:rows){
        if(row.id==Command::None){g().line(x+6,y+4.5f,x+w-6,y+4.5f,border);y+=9;continue;}
        menuRow({x,y,w,step-1},{row.id},row.glyph,row.label,row.enabled,high,row.checked,menu.focus==row.id);
        y+=step;
    }
}

void PhotoView::menuKey(unsigned k,bool shift,bool repeat){
    if(k==VK_ESCAPE||k==VK_F10){if(!repeat)dismissMainMenu();return;}
    if(k==VK_LEFT||k==VK_RIGHT||k==VK_TAB){
        int count=int(tabs.size()),direction=k==VK_LEFT||(k==VK_TAB&&shift)?-1:1;
        action({Command::MenuTab,(menu_.page+direction+count)%count});return;
    }
    auto rows=menuRows();
    int index=-1,n=int(rows.size());
    for(int i=0;i<n;++i)if(rows[i].enabled&&rows[i].id==menu_.focus)index=i;
    if(k==VK_RETURN||k==VK_SPACE){
        if(index>=0&&!repeat)action({rows[index].id});
        return;
    }
    if(k!=VK_HOME&&k!=VK_END&&k!=VK_UP&&k!=VK_DOWN)return;
    int direction=k==VK_UP||k==VK_END?-1:1;
    if(index<0||k==VK_HOME||k==VK_END)index=direction>0?-1:0;
    for(int i=0;i<n;++i){
        index=(index+direction+n)%n;
        if(rows[index].enabled){menu_.focus=rows[index].id;return;}
    }
}
} // namespace c2
