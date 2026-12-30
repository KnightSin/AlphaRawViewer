#include "ui.hpp"
namespace c2 {
using namespace theme;
namespace {
constexpr float settingsW=260.f,settingsH=289.f;
std::wstring sizeText(uint64_t bytes){
    if(bytes>=GiB)return std::format(L"{:.2f} GiB",double(bytes)/GiB);
    if(bytes>=MiB)return std::format(L"{:.1f} MiB",double(bytes)/MiB);
    return std::format(L"{} B",bytes);
}
}
std::wstring PhotoView::targetPath() const {
    if(!panel_.plan)return m.lastMove.native();
    if(panel_.mode==Command::MoveExisting)return panel_.text;
    auto path=panel_.plan->parent.native();
    if(!path.ends_with(L'\\'))path+=L'\\';
    return path+panel_.text;
}
void PhotoView::organizeAction(Action a){
    auto& p=panel_;
    m.state.searching=false;dismissCropMenu();hoverReady_=false;tipTime_={};
    try{
        if(m.scanning&&(a.id==Command::StackMode||a.id==Command::StackAuto||
            a.id==Command::StackInterval||a.id==Command::StackReset)){
            p.error=L"请等待照片扫描完成再修改分组";return;
        }
        switch(a.id){
        case Command::PanelClose:p={};return;
        case Command::StackSettings:case Command::StackMenu:{
            p={};p.mode=a.id;p.pos=a.value<0?m.index():a.value;
            p.selected=m.pickedCount();
            if(m.has(p.pos))p.photo=m.item(p.pos)->photo;
            if(auto group=m.stack(p.pos);a.id==Command::StackMenu&&group&&p.selected<=1){
                p.groupKey=group->key;p.groupSize=group->members.size();
                p.wholeGroup=group->collapsed;
            }
            p.x=px_;p.y=py_;
            p.stackMode=m.stacks.mode;p.stackInterval=m.stacks.interval;p.edited=false;
            p.text=std::to_wstring(m.stacks.interval);p.caret=int(p.text.size());
            if(a.id==Command::StackSettings){
                if(auto hit=find({Command::StackSettings})){
                    p.x=hit->box.x+hit->box.w-settingsW;p.y=hit->box.y-settingsH-8;
                }
            }
            return;
        }
        case Command::PanelEdit:p.select=true;p.caret=int(p.text.size());return;
        case Command::StackAuto:
            m.run(a);
            if(p.mode==Command::StackSettings)return;
            p={};return;
        case Command::StackMode:{
            auto before=m.stacks.mode;
            m.run(a);
            if(p.mode==Command::StackSettings){
                if(m.stacks.mode!=before || p.stackMode!=m.stacks.mode){
                    p.stackMode=m.stacks.mode;p.stackInterval=m.stacks.interval;
                    p.text=std::to_wstring(m.stacks.interval);
                    p.caret=int(p.text.size());p.select=true;p.edited=false;p.error.clear();
                }
                return;
            }
            p={};return;
        }
        case Command::StackReset:case Command::StackInterval:{
            if(a.id==Command::StackReset&&(!m.stacks.automatic||p.mode!=Command::StackSettings)){
                m.run(a);p={};return;
            }
            int ms=p.mode==Command::StackSettings?_wtoi(p.text.c_str()):a.value;
            if(ms<1 || ms>60000){
                if(p.mode==Command::StackSettings)p.error=L"间隔应为 1 至 60000 毫秒";
                return;
            }
            m.run({a.id,ms});p={};
            if(a.id==Command::StackReset)return;
            m.feedback(std::format(L"{} · {} 毫秒",
                m.stacks.mode==StackMode::Time?L"时间间隔":L"连拍模式",ms));
            return;
        }
        case Command::MoveScope:
            if(p.mode==Command::StackMenu&&p.groupSize>1)p.wholeGroup=a.value==1;
            return;
        case Command::MoveSuggested:
            if(p.mode==Command::SelectionMove&&p.plan){
                p.text=p.plan->folder;p.caret=int(p.text.size());p.select=false;
                p.error.clear();verifyMoveName();
            }
            return;
        case Command::SelectionMove:case Command::MoveExisting:{
            const bool existing=a.id==Command::MoveExisting;
            if(p.mode!=Command::StackMenu&&p.mode!=Command::MoveExisting){
                p={};p.pos=m.index();p.photo=m.primary();p.selected=m.pickedCount();
            }
            auto photo=p.photo;
            fs::path path;
            if(existing){
                if(!pickMoveFolder||!photo)return;
                auto start=p.plan&&!p.plan->existing.empty()?p.plan->existing:photo->path.parent_path();
                path=pickMoveFolder(start);
                if(path.empty())return;
            }
            if(!m.has(p.pos)||!photo||p.photo!=photo||m.item(p.pos)->photo->cache!=photo->cache||p.selected!=m.pickedCount())
                throw Problem("照片列表已改变，请重新选择");
            auto plan=m.previewMove(p.pos,!p.wholeGroup);
            if(p.wholeGroup){
                auto group=m.stack(p.pos);
                if(!group||p.groupKey!=group->key||p.groupSize!=group->members.size())
                    throw Problem("分组已改变，请重新选择");
            }
            p.plan=std::move(plan);p.mode=a.id;
            p.text=path.native();p.caret=0;p.select=false;p.copied=p.occupied=false;p.error.clear();
            if(existing)p.plan->useExisting(path);
            return;
        }
        case Command::MoveConfirm:{
            if(!p.plan||p.occupied)return;
            if(p.mode==Command::MoveExisting){
                if(p.plan->existing.empty()||!p.error.empty())return;
            }else{
                if(!validFolder(p.text))return;
                p.plan->folder=p.text;
            }
            auto count=p.plan->photos.size();
            m.commitMove(*p.plan);p={};p.mode=Command::MoveConfirm;
            p.selected=count;return;
        }
        case Command::MoveReveal:p={};if(external)external(a);return;
        case Command::CopyTarget:
            if(p.mode==Command::SelectionMove&&!validFolder(p.text))return;
            if(external){external(a);p.copied=true;}return;
        case Command::XmpRetry:m.retryXmp(true);return;
        default:
            if(p.mode==Command::StackMenu && p.photo && (!m.has(p.pos)||m.item(p.pos)->photo->cache!=p.photo->cache||p.selected!=m.pickedCount()))
                throw Problem("照片列表已改变，请重新选择");
            m.run(a);
            if(a.id==Command::MarkScope && p.mode==Command::StackMenu)return;
            p={};
            if(m.filter.query.empty())searchInput_.clear();
        }
    }catch(const std::exception& e){
        if(organizing())p.error=wide(e.what());else m.feedback(wide(e.what()),5000);
    }
}
void PhotoView::verifyMoveName(){
    auto& p=panel_;
    p.copied=false;
    p.occupied=p.plan && validFolder(p.text) &&
        GetFileAttributesW(extendedPath(p.plan->parent/p.text).c_str())!=INVALID_FILE_ATTRIBUTES;
}
void PhotoView::panelInput(std::wstring_view s){
    auto& p=panel_;
    if(p.mode!=Command::StackSettings && p.mode!=Command::SelectionMove)return;
    for(auto c:s){
        if(c<32||c==127||(p.mode==Command::StackSettings&&(c<L'0'||c>L'9')))continue;
        if(p.select){p.text.clear();p.caret=0;p.select=false;}
        if(p.text.size()>=(p.mode==Command::StackSettings?5u:200u))break;
        p.text.insert(size_t(p.caret++),1,c);p.error.clear();
        if(p.mode==Command::StackSettings){
            p.edited=true;p.stackMode=m.stacks.mode;p.stackInterval=m.stacks.interval;
        }
    }
    verifyMoveName();
}
bool PhotoView::panelKey(unsigned k,bool ctrl,bool shift){
    auto& p=panel_;
    if(k==VK_ESCAPE){p={};return true;}
    if(p.mode==Command::StackMenu&&ctrl&&shift&&k=='N'){
        organizeAction({Command::SelectionMove});return true;
    }
    if(k==VK_TAB&&p.mode==Command::SelectionMove){
        if(p.text.empty()&&!ctrl&&!shift)organizeAction({Command::MoveSuggested});
        return true;
    }
    if(ctrl && k=='C' && (p.mode==Command::SelectionMove||p.mode==Command::MoveExisting||p.mode==Command::MoveConfirm)){
        organizeAction({Command::CopyTarget});return true;
    }
    if(p.mode==Command::MoveConfirm && ctrl && k=='Z'){
        p={};action({Command::Undo});return true;
    }
    if(p.mode!=Command::StackSettings&&p.mode!=Command::SelectionMove){
        if(k==VK_RETURN && p.mode==Command::MoveConfirm)p={};
        return true;
    }
    if(k==VK_RETURN){
        if(p.mode==Command::StackSettings)organizeAction({Command::StackInterval});
        // A physical move always requires clicking the labelled confirmation.
        return true;
    }
    if(ctrl&&k=='A'){p.select=true;return true;}
    if(ctrl&&k=='V'){
        if(OpenClipboard(nullptr)){
            auto h=GetClipboardData(CF_UNICODETEXT);
            if(auto s=static_cast<const wchar_t*>(GlobalLock(h))){
                panelInput({s,wcsnlen(s,GlobalSize(h)/sizeof(wchar_t))});GlobalUnlock(h);
            }
            CloseClipboard();
        }
        return true;
    }
    int len=int(p.text.size());
    auto prev=[&]{return p.caret>1 && IS_LOW_SURROGATE(p.text[p.caret-1])?p.caret-2:std::max(0,p.caret-1);};
    auto next=[&]{return p.caret+1<len && IS_HIGH_SURROGATE(p.text[p.caret])?p.caret+2:std::min(len,p.caret+1);};
    if(k==VK_BACK||k==VK_DELETE){
        if(p.select){p.text.clear();p.caret=0;}
        else if(k==VK_BACK){int start=prev();p.text.erase(start,p.caret-start);p.caret=start;}
        else p.text.erase(p.caret,next()-p.caret);
        if(p.mode==Command::StackSettings){
            p.edited=true;p.stackMode=m.stacks.mode;p.stackInterval=m.stacks.interval;
        }
    }else if(k==VK_LEFT)p.caret=p.select?0:prev();
    else if(k==VK_RIGHT)p.caret=p.select?len:next();
    else if(k==VK_HOME)p.caret=0;
    else if(k==VK_END)p.caret=len;
    else return true;
    p.select=false;p.error.clear();verifyMoveName();return true;
}
void PhotoView::drawOrganize(){
    auto& p=panel_;
    bool settings=p.mode==Command::StackSettings,menu=p.mode==Command::StackMenu||settings;
    bool existing=p.mode==Command::MoveExisting;
    bool move=existing||p.mode==Command::SelectionMove,multi=p.mode==Command::StackMenu&&p.selected>1;
    auto group=m.stack(p.pos);
    bool jpeg=p.photo&&!p.photo->meta.raw;
    auto all=layout.all;
    float w=menu?(settings?settingsW:multi?286.f:252.f):std::min(all.w-36.f,460.f);
    float h=menu?(settings?settingsH:multi?(jpeg?192.f:343.f):group?253.f:106.f):
        move?(existing?274.f:346.f):206.f;
    if(settings){
        if(auto anchor=find({Command::StackSettings})){
            p.x=anchor->box.x+anchor->box.w-w;
            p.y=anchor->box.y-h-8;
        }
    }
    float x=menu?std::clamp(p.x,8.f,std::max(8.f,layout.canvas.w-w-8)):all.cx()-w/2;
    float y=menu?std::clamp(p.y,8.f,std::max(8.f,layout.bottom.y-h-8)):all.cy()-h/2;
    if(settings){x=std::round(x);y=std::floor(y);}
    Box b{x,y,w,h};p.bounds=b;
    hits_.clear();
    if(!menu)g().fill(all,black,0,.61f);
    popupSurface(b);
    x+=16;w-=32;
    auto text=[&](std::wstring_view value,float topOffset,Ink ink=mid,float font=12,bool bold=false){
        g().text(value,{x,y+topOffset,w,22},font,ink,Align::Left,bold);
    };
    auto line=[&](float v){g().line(x,y+v,x+w,y+v,border);};
    auto field=[&](Box f){
        hit(f,{Command::PanelEdit});g().fill(f,black,4);g().stroke(inset(f,.5f),blue,1,4);
        g().editText(p.text,inset(f,8,0),12.5f,high,accent,0x294d7c,p.caret,p.select);
    };
    auto btn=[&](float dx,float dy,float width,Action action,std::wstring_view label,bool activeNow=false,bool enabled=true,Ink tint=accent){
        button({x+dx,y+dy,width,28},action,label,Icon::None,activeNow,enabled,{},tint,12);
    };
    button({x+w-22,y+10,24,24},{Command::PanelClose},L"",Icon::Close,false,true,{},accent,12,true);
    if(settings){
        if(p.stackMode!=m.stacks.mode){
            p.stackMode=m.stacks.mode;p.stackInterval=m.stacks.interval;
            p.text=std::to_wstring(m.stacks.interval);p.caret=int(p.text.size());
            p.select=true;p.edited=false;p.error.clear();
        }else if(!p.edited && p.stackInterval!=m.stacks.interval){
            p.stackInterval=m.stacks.interval;
            p.text=std::to_wstring(m.stacks.interval);p.caret=int(p.text.size());
            p.select=true;
        }
        bool timeMode=m.stacks.mode==StackMode::Time;
        g().text(std::format(L"分组设置   ·   {} 组",m.stacks.count()),{x,y+11,w-26,22},13,high,Align::Left,true);
        bool ready=!m.scanning;
        toggleSwitch({x,y+42,w,26},{Command::StackAuto},L"自动分组",m.stacks.automatic,ready,
            L"按所选规则整理当前来源的全部 RAW。关闭后只显示手动分组。",Align::Left);
        segmentedPair({x,y+76,w,26},{Command::StackMode,0},{Command::StackMode,1},
            L"连拍模式",L"时间间隔",!timeMode,timeMode,ready,ready,
            L"优先按相机记录的连拍组和帧序号分组，信息不足时参考拍摄间隔。明确的单拍单独保留。",
            L"同一文件夹、同一机身的相邻照片，时间差不超过设定值就归为一组，单拍也可入组。");
        g().text(timeMode?L"相邻间隔":L"参考间隔",{x,y+110,56,28},12,mid);
        field({x+58,y+110,76,28});
        g().text(L"毫秒",{x+140,y+110,28,28},11.5f,mid);
        button({x+w-56,y+110,56,28},{Command::StackInterval},L"应用",Icon::None,p.edited,ready,
            m.stacks.automatic?L"应用到当前来源的全部 RAW，包括筛选隐藏的照片   Enter":L"记住间隔，开启自动分组后生效   Enter");
        std::wstring_view hint=!ready?L"扫描完成后可修改分组设置。":
            !m.stacks.automatic?L"仅显示手动分组。\n开启自动分组后使用上方规则。":
            timeMode?L"按相邻拍摄间隔分组，包含单拍。\n修改后应用于当前来源的全部 RAW。":
            L"优先按相机记录的连拍信息分组。\n修改后应用于当前来源的全部 RAW。";
        std::wstring_view note=p.error.empty()?hint:std::wstring_view(p.error);
        g().text(note,{x,y+144,w,36},11.5f,p.error.empty()?mid:amber,Align::Left,false,1,true);
        line(183);
        btn(0,190,111,{Command::StackExpand},L"全部展开",false,m.stacks.count()>0);
        btn(117,190,111,{Command::StackCollapse},L"全部折叠",false,m.stacks.count()>0);
        button({x,y+224,w,28},{Command::StackReset},L"重置分组",Icon::Refresh,false,ready&&m.total()>0,
            m.stacks.automatic?L"清除当前来源的手动分组、解组记录和封面设置，再按上方规则重新分组。":
            L"清除当前来源的全部分组、解组记录和封面设置。照片和标记不受影响。");
        text(m.stacks.automatic?L"重置会清除手动记录并重新分组":L"重置会清除当前来源的全部分组",257,mid,11.5f);
    }else if(menu){
        auto title=multi?std::format(L"已选 {} 张照片",p.selected):group?std::format(L"{}分组   ·   {} 张",
            group->manual?L"手动":group->key.starts_with("t:")?L"间隔":L"连拍",group->members.size()):L"整理照片";
        text(title,11,multi?accent:high,13,true);
        auto row=[&](Command id,int n,float y0,Icon glyph,std::wstring_view label,bool enabled=true,Ink tint=mid){
            menuRow({x-7,y+y0,w+14,26},{id,n},glyph,label,enabled,tint);
        };
        float start=40;
        if(multi&&!jpeg){
            markPanel({x,y+34,w,124});
            line(163);start=169;
        }else if(!multi&&group){
            segmentedPair({x,y+38,w,28},{Command::MoveScope,0},{Command::MoveScope,1},
                L"仅当前照片",L"整组照片",!p.wholeGroup,p.wholeGroup);
            start=74;
        }
        row(Command::SelectionMove,0,start,Icon::Plus,L"移到新文件夹…\tCtrl+Shift+N",true,accent);
        row(Command::MoveExisting,0,start+27,Icon::OpenFolder,L"移到已有文件夹…",true,accent);
        if(multi){
            row(Command::SideBySide,0,start+54,Icon::Split,L"对比所选照片\tC",!m.split());
            row(Command::Survey,0,start+81,Icon::Survey,m.state.classic?L"多张筛选视图\tN":L"多张筛选视图",!m.state.survey);
            if(!jpeg)row(Command::StackGroup,0,start+108,Icon::Plus,L"组合 / 合并分组\tCtrl+G");
            row(Command::StackClear,0,start+(jpeg?108:135),Icon::Single,L"仅保留主照片\tCtrl+Shift+D");
        }else if(group){
            line(131);
            row(Command::StackToggle,p.pos,137,group->collapsed?Icon::Right:Icon::Down,
                group->collapsed?L"展开此组":L"折叠此组");
            row(Command::StackDissolve,p.pos,163,Icon::Less,L"解除分组");
            row(Command::StackCover,p.pos,189,m.cover(p.pos)?Icon::Check:Icon::Photo,
                m.cover(p.pos)?L"当前封面":L"设为组封面",!m.cover(p.pos));
            row(Command::StackCompare,p.pos,215,Icon::Split,L"组内对比");
        }
        if(!p.error.empty()){
            hits_.clear();g().fill({x-8,y+38,w+16,h-43},control,4);
            g().text(p.error,{x,y+40,w,h-47},11.5f,amber,Align::Left,false,1,true);
            hit({x+w-22,y+10,24,24},{Command::PanelClose});
        }
    }else if(move && p.plan){
        auto& plan=*p.plan;
        auto scope=!plan.selection?L"整组照片":plan.photos.size()==1?L"当前照片":L"所选照片";
        text(std::format(L"将{}移到{}",scope,existing?L"已有文件夹":L"新文件夹"),14,high,15,true);
        if(existing){
            y-=72;
            button({x+w-158,y+119,80,23},{Command::MoveExisting},L"重新选择…",
                Icon::None,false,true,{},accent,11,true);
        }else{
            text(L"子文件夹名称",50);
            button({x+w-102,y+48,102,25},{Command::MoveSuggested},L"按推荐命名",
                Icon::None,false,p.text!=plan.folder,{},accent,11.5f);
            field({x,y+77,w,34});
            if(p.text.empty()){
                g().text(plan.folder,{x+12,y+77,w-64,34},12.5f,high,Align::Left,false,.52f);
                Box tab{x+w-43,y+84,34,20};
                g().fill(tab,control,4);g().stroke(inset(tab,.5f),border,1,4);
                g().text(L"Tab",tab,11,mid,Align::Middle);
            }
        }
        text(L"目标路径",121);
        button({x+w-74,y+119,74,23},{Command::CopyTarget},p.copied?L"已复制":L"复制路径",
            Icon::None,false,existing||validFolder(p.text),{},accent,11,true);
        g().text(targetPath(),{x,y+146,w,55},12,high,Align::Left,false,1,true);
        line(204);
        text(std::format(L"{} {} 张照片   ·   {} 个文件（含 {} 个关联文件）   ·   {}",
            plan.selection?L"所选":L"整组",plan.photos.size(),plan.files.size(),plan.files.size()-plan.photos.size(),sizeText(plan.bytes)),213,accent,12.5f,true);
        if(!p.error.empty())text(p.error,242,red);
        else if(!existing&&!p.text.empty()&&!validFolder(p.text))text(L"名称无效，请检查保留字、结尾空格或特殊字符",242,red);
        else if(p.occupied)text(L"目标名称已被占用，请修改名称",242,red);
        else if(!plan.selection&&plan.visible!=int(plan.photos.size())){
            g().fill({x-4,y+239,w+8,28},0x40321e,4);
            text(std::format(L"筛选命中 {} 张，仍将移动全部 {} 张及其关联文件",plan.visible,plan.photos.size()),242,amber);
        }
        else if(!existing&&p.text.empty())text(L"输入文件夹名称，或按 Tab 采用推荐名。",242);
        else if(plan.selection)text(p.groupSize?L"仅移动当前照片及关联文件，其他组员留在原处。":
            L"只移动所选照片及关联文件，可用 Ctrl+Z 撤销。",242);
        else text(L"包含配对 JPEG 和关联文件。不会覆盖文件，可用 Ctrl+Z 撤销。",242);
        text(L"已导入 Lightroom 的照片，移动后可能需要重新定位。",266,mid,11.5f);
        btn(w-218,300,90,{Command::PanelClose},L"取消");
        bool ready=existing?!plan.existing.empty()&&p.error.empty():validFolder(p.text)&&!p.occupied;
        btn(w-118,300,118,{Command::MoveConfirm},plan.selection?(plan.photos.size()==1?L"移动当前照片":L"移动所选照片"):L"移动整组",
            true,ready);
    }else{
        text(std::format(L"已移动 {} 张照片",p.selected),14,green,15,true);
        g().text(targetPath(),{x,y+54,w,60},12,high,Align::Left,false,1,true);
        text(L"Ctrl+Z 撤销移动    ·    Ctrl+Shift+Z 重做",118);
        btn(0,160,85,{Command::CopyTarget},p.copied?L"已复制":L"复制路径");
        btn(w-258,160,160,{Command::MoveReveal},L"在资源管理器中打开",true);
        btn(w-88,160,88,{Command::PanelClose},L"完成");
    }
}
}
