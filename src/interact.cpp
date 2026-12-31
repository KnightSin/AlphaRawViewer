#include "ui.hpp"
#include "version_badge.hpp"
#include <cwctype>

namespace c2 {
using namespace theme;
namespace {
constexpr auto never=Clock::time_point{};
int previousChar(const std::wstring& s,int i) {
    if(!i)return 0;
    if(i>1 && IS_LOW_SURROGATE(s[i-1]) && IS_HIGH_SURROGATE(s[i-2]))return i-2;
    return i-1;
}
int nextChar(const std::wstring& s,int i) {
    if(i>=int(s.size()))return int(s.size());
    if(i+1<int(s.size()) && IS_HIGH_SURROGATE(s[i]) && IS_LOW_SURROGATE(s[i+1]))return i+2;
    return i+1;
}
}
std::optional<Hit> PhotoView::at(float x,float y) const {
    for(auto i=hits_.rbegin();i!=hits_.rend();++i)if(i->box.contains(x,y))return *i;
    return {};
}
std::optional<Hit> PhotoView::find(Action command) const {
    for(auto& h:hits_)if(h.action==command && h.box.valid()) return h;
    return {};
}
void PhotoView::showHint() {
    hoverReady_=false;tipTime_=never;
    if(auto h=at(px_,py_);h&&!h->tip.empty() && drag_==Drag::Idle && !m.state.help)
        tipTime_=Clock::now()+540ms;
}
void PhotoView::startSearch() {
    if(!m.total()&&!m.filter.active()) {m.feedback(L"请先打开照片或开始全盘搜索");return;}
    if(m.state.immersive)screen(Command::ScreenNormal);
    m.state.panelsHidden=false;m.state.filterBar=true;
    if(lower(searchInput_)!=m.filter.query)searchInput_=m.filter.query;
    m.state.searching=true;selectAll_=true;caret_=int(searchInput_.size());
}
void PhotoView::editQuery() {
    selectAll_=false;m.filterText(searchInput_);
    gridScroll_=0;stripStart_=0;
}
void PhotoView::input(std::wstring_view input) {
    if(organizing()){panelInput(input);return;}
    if(ratioOpen()){ratioInput(input);return;}
    if(!m.state.searching || m.state.help)return;
    bool changed=false;
    for(auto c:input)if(c>=32&&c!=127) {
        if(selectAll_) {caret_=0;searchInput_.clear();selectAll_=false;}
        if(searchInput_.size()>=240)break;
        searchInput_.insert(searchInput_.begin()+caret_++,c);changed=true;
    }
    if(changed)editQuery();
}
void PhotoView::resetPosition() {
    returnView_=Command::None;returnFixed_.reset();
    panel_={};
    dismissCropMenu();dismissFolderMenu();dismissMainMenu();
    scroll_=gridScroll_=0;stripStart_=0;lastIndex_=-1;previousCount_=0;
    searchInput_.clear();caret_=0;selectAll_=false;hoverReady_=false;tipTime_=never;
    cancelDrag();invalidateDevice();
}
void PhotoView::action(Action command) {
    if(command.id==Command::MenuTab){
        if(menuOpen()){menu_.page=command.value;menu_.focus=Command::None;}
        return;
    }
    if(menuOpen()){
        dismissMainMenu();
        if(command.id==Command::Menu||(command.id==Command::Grid&&m.state.grid)||
           (command.id==Command::SideBySide&&m.split())||(command.id==Command::Survey&&m.state.survey))return;
    }
    if(panel_.mode==Command::StackMenu && command.id<Command::StackMenu){
        if(panel_.selected!=m.pickedCount() || !m.has(panel_.pos) || !panel_.photo ||
           panel_.photo->cache!=m.item(panel_.pos)->photo->cache){
            panel_={};m.feedback(L"选择已变化，请重新操作");return;
        }
        panel_={};
    }
    if(command.id>=Command::StackMenu){organizeAction(command);return;}
    auto& s=m.state;
    if(s.immersive && (command.id==Command::Grid||command.id==Command::SideBySide||
        command.id==Command::Survey||command.id==Command::Area||command.id==Command::Fullscreen)){
        returnView_=Command::None;screen(Command::ScreenNormal);
        if(command.id==Command::Fullscreen)return;
    }
    if(drag_==Drag::Roi&&command.id!=Command::CropGuide)cancelDrag();
    hoverReady_=false;tipTime_=never;
    if(command.id!=Command::Search && command.id!=Command::ClearSearch && command.id!=Command::Back)
        s.searching=false;
    switch(command.id){
    case Command::GuideMenu:
        if(cropPopup_.menu==Command::GuideMenu)dismissCropMenu();
        else if(m.quickCrop()&&m.frame){
            cropPopup_={};cropPopup_.menu=Command::GuideMenu;
        }
        return;
    case Command::RatioLock:case Command::RatioMenu:case Command::RatioField:
    case Command::RatioPreset:case Command::RatioFlip:case Command::RatioApply:
        ratioAction(command);return;
    default:dismissCropMenu();break;
    }
    if(command.id==Command::FolderMenu){
        if(folderPopup_)dismissFolderMenu();
        else folderPopup_=FolderPopup{m.recentFolders()};
        return;
    }
    if(command.id==Command::Recent){
        const auto& folders=folderPopup_?folderPopup_->folders:m.recentFolders();
        if(command.value>=0 && command.value<int(folders.size()) && m.openRecent(folders[command.value]))
            resetPosition();
        dismissFolderMenu();
        return;
    }
    dismissFolderMenu();
    switch(command.id) {
    case Command::KeyLayout:
        if(s.immersive)screen(Command::ScreenNormal);
        autoAdvance_=false;helpPage_=0;break;
    case Command::Help:helpPage_=0;break;
    case Command::HelpPage:helpPage_=command.value;return;
    case Command::ScreenPreview:case Command::ScreenClean:case Command::ScreenNormal:screen(command.id);return;
    case Command::AllPanels:s.panelsHidden=!s.panelsHidden;return;
    case Command::Toolbar:s.toolbar=!s.toolbar;return;
    case Command::FilterBar:s.filterBar=!s.filterBar;s.panelsHidden=false;return;
    case Command::Lights:s.lights=command.value==2?(s.lights==1?0:1):(s.lights+command.value+3)%3;return;
    case Command::InfoOverlay:
        s.info=command.value?(s.info?0:infoLast_):(s.info+1)%3;
        if(s.info)infoLast_=s.info;
        return;
    case Command::GridStyle:case Command::GridDetails:
        if(!s.grid)return;
        if(command.id==Command::GridDetails){
            if(s.gridStyle==2)s.gridStyle=s.simpleGridStyle;
            else{s.simpleGridStyle=s.gridStyle;s.gridStyle=2;}
        }else{
            if(s.gridStyle==1)s.simpleGridStyle=1;
            s.gridStyle=command.value?!s.gridStyle:(s.gridStyle+1)%3;
        }
        lastIndex_=-1;return;
    case Command::Strip:case Command::Sidebar:
        if(s.panelsHidden){
            s.panelsHidden=false;
            if(command.id==Command::Sidebar)s.panel=true;
            else if(s.grid)s.gridStrip=true;
            else s.strip=true;
            return;
        }
        break;
    case Command::Menu:
        menu_.page=0;menu_.bounds={px_,py_};menu_.atPointer=command.value!=0;return;
    case Command::OpenFolder:case Command::OpenFile:case Command::LoadCube:
    case Command::Minimize:case Command::Maximize:case Command::Close:case Command::Fullscreen:
    case Command::AutoUpdate:case Command::CheckUpdate:
    case Command::Reveal:case Command::DataFolder:case Command::Restore:case Command::CopyName:
        if(external) external(command);return;
    case Command::Search:startSearch();return;
    case Command::ClearSearch:
        searchInput_.clear();caret_=0;editQuery();return;
    case Command::ResetFilter:searchInput_.clear();caret_=0;selectAll_=false;break;
    case Command::Library:resetPosition();break;
    case Command::GridLarger:case Command::GridSmaller:
        gridSize_=std::clamp(gridSize_+(command.id==Command::GridLarger?24.f:-24.f),114.f,372.f);
        lastIndex_=-1;return;
    case Command::HistChannel:histMode_=(histMode_+1)%5;return;
    case Command::Back:
        if(fullscreen && !s.help&&!s.searching&&!s.roi.valid()&&!s.grid&&!m.split()&&!s.compare&&!s.zoom) {
            if(external)external({Command::Fullscreen});return;
        }
        break;
    default:break;
    }
    m.run(command);
    if(command.id==Command::Undo || command.id==Command::Redo || command.id==Command::ToggleFilters || command.id==Command::KeyLayout){
        if(m.filter.query!=lower(searchInput_))searchInput_=m.filter.query;
        caret_=int(searchInput_.size());selectAll_=false;
    }
    if(m.filter.query.empty()&&!searchInput_.empty()) {searchInput_.clear();caret_=0;selectAll_=false;}
}
bool PhotoView::tick(Graphics* timerDevice) {
    bool changed=m.tick();
    if(drag_==Drag::Roi && !sameRegionPhoto()){cancelDrag();changed=true;}
    if(cropPopup_.open() && (!m.frame||m.state.grid||m.split()||
            (ratioOpen()?!m.state.selection.locked:!m.quickCrop()))){
        dismissCropMenu();changed=true;
    }
    if(tipTime_!=never && Clock::now()>=tipTime_) {hoverReady_=true;tipTime_=never;changed=true;}
    // Only service idle work from the window timer, never along the input
    // or paint path. A new render cancels any remaining batches.
    if(timerDevice && idleTrim_.at!=never && Clock::now()>=idleTrim_.at){
        if(changed || histWaiting_ || dragging() || m.scanning || m.images.queued()){
            idleTrim_={Clock::now()+1s};
        }else{
            gridTrim_={};
            reclaim(*timerDevice,false);
        }
    }
    return changed||histWaiting_;
}
int PhotoView::timer() const {
    int ms=m.timer();
    auto shortest=[&](int n){if(!ms||n<ms)ms=n;};
    // A repeated key will repaint the next photo anyway. Avoid submitting a
    // second whole window just for the previous frame's transient histogram.
    if(histWaiting_)shortest(m.rapidNavigation()?32:10);
    for(auto t:{tipTime_,idleTrim_.at})if(t!=never)
        shortest(std::max(1,int(std::chrono::duration_cast<std::chrono::milliseconds>(t-Clock::now()).count())));
    return ms;
}
bool PhotoView::handCursor(float x,float y) const {
    if(folderPopup_ && !folderPopup_->bounds.contains(x,y) && y>=layout.titleH)return false;
    if(cropPopup_.open() && !cropPopup_.bounds.contains(x,y))return false;
    if(auto h=at(x,y);h&&h->enabled)return true;
    if(menuOpen()||organizing())return false;
    return (m.split() && layout.canvas.contains(x,y)) ||
        (m.state.hand && layout.image.contains(x,y) && layout.canvas.contains(x,y));
}
bool PhotoView::pointer(float x,float y,bool left,bool shift) {
    auto old=at(px_,py_);
    auto before=gripAt(px_,py_);
    auto& s=m.state;
    px_=x;py_=y;
    if(drag_!=Drag::Idle && left) {
        if(drag_==Drag::Scroll) {
            float h=layout.sidebar.h;
            scroll_=std::clamp(startCY_+(y-startY_)*(h+scrollMax_)/std::max(1.f,h-16),0.f,scrollMax_);
        }else if(drag_==Drag::GridScroll){
            float travel=std::max(1.f,layout.canvas.h-layout.gridBar.h);
            gridScroll_=std::clamp(startCY_+(y-startY_)*layout.gridMax/travel,0.f,layout.gridMax);
        }else if(drag_==Drag::Roi){
            if(!sameRegionPhoto()){cancelDrag();return true;}
            symmetric_=shift;
            if(regionDrag_.grip.turning()){
                s.roiAngle=regionDrag_.angleAt(x,y,shift);
                s.roi=s.roiAngle==regionDrag_.angle?regionDrag_.initial:
                    fitRotation(regionDrag_.initial,regionDrag_.source,s.roiAngle);
            }else{
                s.roi=regionDrag_.update(x,y,shift);
                s.roiAngle=regionDrag_.angle;
            }
            s.syncRegionScope();
        }else if(drag_==Drag::MiddlePress || drag_==Drag::Pan){
            if(drag_==Drag::MiddlePress){
                // Wait out small click jitter in DIPs. Once panning, even a
                // return to the press point must not turn the drag into a fit.
                if(std::abs(x-startX_)<4 && std::abs(y-startY_)<4)return true;
                drag_=Drag::Pan;
            }
            bool other=m.split() && layout.otherViewport.contains(startX_,startY_);
            auto& r=other?layout.otherImage:layout.image;
            auto& c=other?layout.otherViewport:layout.viewport;
            if(s.zoom>0 && r.valid()){
                if(x!=startX_||y!=startY_)s.leaveFocus();
                float dx=std::min(.5f,c.w/r.w/2),dy=std::min(.5f,c.h/r.h/2);
                s.cx=std::clamp(startCX_-(x-startX_)/r.w,dx,1-dx);
                s.cy=std::clamp(startCY_-(y-startY_)/r.h,dy,1-dy);
            }
        }
        return true;
    }
    auto now=at(x,y);
    bool changed=bool(old)!=bool(now) || (old&&now&&(old->action!=now->action || old->box!=now->box));
    if(menuOpen()){
        if(changed)menu_.focus=Command::None;
        return changed;
    }
    if(folderPopup_){
        if(changed){
            folderPopup_->focus=-1;
            if(now && (now->action.id==Command::Recent||now->action.id==Command::Subfolders)
                && folderPopup_->bounds.contains(x,y))showHint();
            else {hoverReady_=false;tipTime_=never;}
        }
        return changed;
    }
    if(!changed && !left && now && (panel_.mode==Command::StackSettings||
       now->action.id==Command::Embedded || now->action.id==Command::Develop)){
        // These tips have fixed anchors. Motion inside the same button should not restart the delay.
        if(hoverReady_ || tipTime_!=never)return false;
        showHint();
        return tipTime_!=never;
    }
    if(changed || hoverReady_ || before!=gripAt(x,y)) {showHint();return true;}
    return false;
}
void PhotoView::zoom(float sx,float sy,float z) {
    bool other=m.split() && layout.otherViewport.contains(sx,sy);
    auto im=other?layout.otherImage:layout.image,r=other?layout.otherViewport:layout.viewport;
    if(!im.valid())return;
    if(z<0) {m.state.fit();return;}
    auto source=m.canvasSize(other);
    if(!source.valid())return;
    float w=float(source.w),h=float(source.h);
    float fit=std::min({(r.w-16)*scale_/w,(r.h-10)*scale_/h,1.f});
    if(z<fit*.999f){m.state.fit();return;}
    z=std::min(z,16.f);
    float fx=(sx-im.x)/im.w,fy=(sy-im.y)/im.h;
    float cx=fx-(sx-r.cx())*scale_/(w*z),cy=fy-(sy-r.cy())*scale_/(h*z);
    m.zoomAt(z,cx,cy);
}
bool PhotoView::press(float x,float y,bool twice,bool middle,bool shift,bool ctrl) {
    if(drag_!=Drag::Idle)cancelDrag();
    px_=x;py_=y;down_={};hoverReady_=false;tipTime_=never;
    if(menuOpen()){
        auto h=at(x,y);
        if(!menu_.bounds.contains(x,y))dismissMainMenu();
        else if(h&&h->enabled&&!middle)down_=h->action;
        return true;
    }
    if(folderPopup_){
        auto h=at(x,y);
        if(folderPopup_->bounds.contains(x,y)){
            if(h && h->enabled && !middle)down_=h->action;
            return true;
        }
        dismissFolderMenu();
        // An outside click dismisses the list without selecting or marking a photo.
        if(!h || y>=layout.titleH || h->action.id==Command::FolderMenu)return true;
    }
    if(organizing()){
        auto h=at(x,y);
        if(!panel_.bounds.contains(x,y))panel_={};
        else if(h && h->enabled && !middle)down_=h->action;
        return true;
    }
    auto& s=m.state;
    if(s.help){
        if(auto h=at(x,y);h&&(h->action.id==Command::HelpPage||h->action.id==Command::KeyLayout))action(h->action);
        else action({Command::Help});
        return true;
    }
    if(s.lights==2&&!layout.canvas.contains(x,y)){s.lights=0;return true;}
    if(cropPopup_.open()) {
        auto target=at(x,y);
        auto id=target?target->action.id:Command::None;
        if(!cropPopup_.bounds.contains(x,y) && id!=Command::GuideMenu && id!=Command::RatioMenu && id!=Command::RatioFlip && id!=Command::RatioLock){
            dismissCropMenu();return true;
        }
        if(middle)return true;
    }
    if(layout.sidebar.valid() && x>=layout.sidebar.x+layout.sidebar.w-9 && layout.sidebar.contains(x,y) && scrollMax_>0) {
        drag_=Drag::Scroll;startY_=y;startCY_=scroll_;return true;
    }
    if(s.grid && layout.gridBar.valid() && layout.canvas.contains(x,y) && x>=layout.gridBar.x){
        auto b=layout.gridBar;
        if(!b.contains(x,y)){
            auto travel=std::max(1.f,layout.canvas.h-b.h);
            gridScroll_=std::clamp((y-layout.canvas.y-b.h/2)*layout.gridMax/travel,0.f,layout.gridMax);
        }
        drag_=Drag::GridScroll;startY_=y;startCY_=gridScroll_;return true;
    }
    auto h=at(x,y);
    if(!h||h->action.id!=Command::Search)s.searching=false;
    if(h && !middle) {
        if(!h->enabled) {
            if(h->action.id==Command::Undo || h->action.id==Command::Redo){
                action(h->action);return true;
            }
            if(s.locked && (h->action.id==Command::Lock||h->action.id==Command::Stars||
                h->action.id==Command::Color||h->action.id==Command::Flag))m.feedback(s.unlockHint());
            return true;
        }
        if((ctrl||shift) && (h->action.id==Command::Select || h->action.id==Command::StackToggle)){
            auto command=shift?(ctrl?Command::StackAddRange:Command::StackRange):Command::StackSelect;
            m.run({command,h->action.value});return true;
        }
        if(h->action.id==Command::Select) {
            // Clicking a selected image activates it. Its outer cell border
            // is the explicit gesture for keeping this photo alone.
            auto box=h->box;
            if(m.pickedCount() && !s.survey && !inset(box,4).contains(x,y))m.run({Command::StackClear});
            action({twice?Command::Enter:Command::Select,h->action.value});return true;
        }
        if((h->action.id==Command::Grid && s.grid) || (h->action.id==Command::SideBySide && m.split()))return true;
        down_=h->action;
        if(down_.id==Command::Compare && !s.compare)action(down_);
        return true;
    }
    // Middle-button gestures control the linked view without selecting a pane.
    if(middle && (s.grid || s.survey || h))return true;
    bool other=m.split() && layout.otherViewport.contains(x,y);
    if(other && !middle){
        action({Command::SwitchSide});
        std::swap(layout.viewport,layout.otherViewport);
        std::swap(layout.image,layout.otherImage);
        other=false;
    }
    auto& viewport=other?layout.otherViewport:layout.viewport;
    auto im=other?layout.otherImage:layout.image;
    auto grip=gripAt(x,y);
    if(!viewport.contains(x,y) || !(other?m.otherFrame:m.frame) || !im.valid())return true;
    if(!middle && !im.contains(x,y) && !grip.editing())return true;
    if(twice) {
        if(grip.turning()){action({Command::RotateCrop});return true;}
        if(s.zoom==1)s.fit();
        else m.zoomAt(1,(x-im.x)/im.w,(y-im.y)/im.h);
        return true;
    }
    startX_=x;startY_=y;
    if(middle||s.hand||m.split()){
        drag_=middle?Drag::MiddlePress:Drag::Pan;
        startCX_=(viewport.cx()-im.x)/im.w;startCY_=(viewport.cy()-im.y)/im.h;
    }else{
        if(grip.kind==Grip::None)return true;
        auto size=m.imageSize();
        drag_=Drag::Roi;symmetric_=shift;
        regionPhoto_=m.display()->cache;
        regionGeometry_=s.geometryRevision;
        auto plane=layout.photo.box;
        if(s.roiAngle){
            // Map the pointer-down reference to source coordinates. Subsequent
            // deltas are along the horizontal and vertical axes of the crop.
            if(grip.kind==Grip::Create){
                auto p=layout.photo.local(x,y);
                plane.x+=x-p.x;plane.y+=y-p.y;
            }else{
                auto b=layout.region(s.roi);
                plane.x=b.cx()-s.roi.cx()*plane.w;plane.y=b.cy()-s.roi.cy()*plane.h;
            }
        }
        regionDrag_={grip,s.roi,plane,size,s.selection.ratio(size),x,y,s.roiAngle};
    }
    return true;
}
bool PhotoView::release(float x,float y,bool shift) {
    if(drag_!=Drag::Idle)pointer(x,y,true,shift);
    bool fit=drag_==Drag::MiddlePress && !m.state.grid && !m.state.survey;
    if(drag_==Drag::Roi && sameRegionPhoto())m.finishRegion(regionDrag_);
    drag_=Drag::Idle;regionPhoto_.clear();symmetric_=false;
    auto command=std::exchange(down_,{});
    if(fit){action({Command::Fit});return true;}
    if(command.id==Command::Compare) {
        if(m.state.compare)action(command);
        return true;
    }
    auto h=at(x,y);
    if(h&&h->enabled&&command.id!=Command::None&&command==h->action){
        if(command.id==Command::Stars && m.commonMark().stars==command.value)command.value=0;
        if(command.id==Command::Color && m.commonMark().color==command.value)command.value=0;
        if(m.state.classic&&(command.id==Command::Stars||command.id==Command::Color||command.id==Command::Flag))
            command.advance=autoAdvance_!=shift;
        action(command);
    }
    return true;
}
void PhotoView::cancelDrag(){
    if(drag_==Drag::Roi && sameRegionPhoto()){
        m.state.roi=regionDrag_.initial;m.state.roiAngle=regionDrag_.angle;
        m.state.syncRegionScope();
    }
    drag_=Drag::Idle;regionPhoto_.clear();symmetric_=false;
    if(down_.id==Command::Compare && m.state.compare)m.run(down_);
    down_={};
}
void PhotoView::right(float x,float y){
    if(menuOpen()){dismissMainMenu();return;}
    if(folderPopup_){dismissFolderMenu();return;}
    if(organizing()){panel_={};return;}
    if(cropPopup_.open()){dismissCropMenu();return;}
    if(dragging()){cancelDrag();return;}
    if(!m.state.help){
        px_=x;py_=y;
        if(auto h=at(x,y);h && (h->action.id==Command::Select||h->action.id==Command::StackToggle)
            &&m.has(h->action.value)){
            if(!m.picked(h->action.value))m.select(h->action.value);
            action({Command::StackMenu,h->action.value});return;
        }
        bool single=!m.state.grid&&!m.state.survey&&!m.split()&&m.selected();
        if(!m.state.grid&&layout.canvas.contains(x,y)&&
           ((single&&m.state.hand&&layout.image.contains(x,y))||
            (!m.state.roi.valid()&&(m.stack(m.index())||m.pickedCount())))){
            action({Command::StackMenu,m.index()});return;
        }
    }
    if(m.state.help)action({Command::Help});
    else if(layout.canvas.contains(x,y)&&!m.state.hand&&m.state.roi.valid())action({Command::ClearArea});
    else if(!m.state.searching)action({Command::Menu,1});
}
void PhotoView::wheel(float x,float y,float delta,bool ctrl,bool shift) {
    if(organizing()||folderPopup_||menuOpen())return;
    auto& l=layout;
    if(m.state.help || cropPopup_.open() || drag_!=Drag::Idle || delta==0)return;
    hoverReady_=false;tipTime_=never;
    if(l.sidebar.contains(x,y)) {scroll_=std::clamp(scroll_-delta*72,0.f,scrollMax_);return;}
    if(l.film.contains(x,y)) {
        stripStart_=std::max(0,stripStart_-int(std::copysign(std::ceil(std::abs(delta)*2),delta)));return;
    }
    if(m.state.grid) {
        if(ctrl) {
            // Keep the photo under the wheel on the same screen row instead
            // of jumping back to the selection, which may be far offscreen.
            auto anchor=at(x,y);
            action({delta>0?Command::GridLarger:Command::GridSmaller});
            if(anchor && anchor->action.id==Command::Select && m.has(anchor->action.value)){
                auto next=l;next.arrange(l.all,m,gridSize_);
                int index=anchor->action.value;
                float offset=y-l.canvas.y-l.pad;
                float fraction=(gridScroll_+offset)/l.rowH-float(index/l.columns);
                gridScroll_=std::clamp((index/next.columns+fraction)*next.rowH-offset,0.f,next.gridMax);
                lastIndex_=m.index();
            }
        }else gridScroll_=std::clamp(gridScroll_-delta*l.rowH*.72f,0.f,l.gridMax);
        return;
    }
    if(gripAt(x,y).kind==Grip::Angle){
        action({Command::RotateCrop,(delta>0?1:-1)*(shift?10:1)});return;
    }
    if(shift){action({delta>0?Command::Prev:Command::Next});return;}
    bool other=m.split() && l.otherViewport.contains(x,y);
    auto im=other?l.otherImage:l.image;
    if(!l.canvas.contains(x,y)||!im.valid())return;
    if(!im.contains(x,y)){x=(other?l.otherViewport:l.viewport).cx();y=(other?l.otherViewport:l.viewport).cy();}
    float current=m.state.zoom;
    if(current<=0){
        current=im.w*scale_/std::max(1,m.canvasSize(other).w);
    }
    zoom(x,y,current*std::pow(1.22f,delta));
}
void PhotoView::folderKey(unsigned key){
    hoverReady_=false;tipTime_=never;
    auto& popup=*folderPopup_;
    const int first=m.canToggleSubfolders()?0:1;
    const int last=int(popup.folders.size())+1; // Option, recent folders, folder picker.
    int& row=popup.focus;
    switch(key){
    case VK_ESCAPE:dismissFolderMenu();break;
    case VK_HOME:row=first;break;
    case VK_END:row=last;break;
    case VK_DOWN:
        if(row<0)row=last>2&&samePath(m.currentFolder(),popup.folders.front().path)?2:1;
        else row=row==last?first:row+1;
        break;
    case VK_UP:row=row<0?first:row==first?last:row-1;break;
    case VK_RETURN:case VK_SPACE:
        if(row==0)action({Command::Subfolders});
        else if(row==last)action({Command::OpenFolder});
        else if(row>=1)action({Command::Recent,row-1});
        break;
    }
}
bool PhotoView::key(unsigned k,bool ctrl,bool shift,bool repeat,bool alt,bool caps) {
    capsState(caps);
    if(menuOpen()){menuKey(k,shift,repeat);return true;}
    if(folderPopup_){
        if(ctrl&&k=='O'&&!repeat)action({shift?Command::OpenFile:Command::OpenFolder});
        else folderKey(k);
        return true;
    }
    if(organizing())return panelKey(k,ctrl,shift);
    auto& s=m.state;
    if(k==VK_F10&&!ctrl&&!shift&&!alt&&!s.help&&!dragging()){
        if(!repeat)action({Command::Menu});
        return true;
    }
    if(ratioOpen())return ratioKey(k,ctrl,shift);
    if(cropPopup_.menu==Command::GuideMenu){
        auto& row=cropPopup_.guideRow;
        if(k==VK_ESCAPE)dismissCropMenu();
        else if(k==VK_DOWN||k==VK_UP){
            int current=row<0?int(s.guide):row;
            row=(current+(k==VK_DOWN?1:-1)+int(Guide::Count))%int(Guide::Count);
        }else if(k==VK_RETURN||k==VK_SPACE)action({Command::CropGuide,row<0?int(s.guide):row});
        else if(k=='O'&&!ctrl&&!repeat)action({Command::CropGuide,-1});
        return true;
    }
    if(k==VK_SHIFT || k==VK_LSHIFT || k==VK_RSHIFT)return modifier(true);
    if(k==VK_CAPITAL&&s.classic&&!s.searching&&!s.help){
        m.feedback(caps?L"自动前进已开启  ·  按住 Shift 暂停一次":L"自动前进已关闭",1250);return true;
    }
    auto go=[&](Command command,int value=0){action({command,value,repeat});return true;};
    if(k==VK_F1 || (ctrl&&k==VK_OEM_2))return repeat||go(Command::Help);
    if(s.help){
        if(k==VK_ESCAPE||k==VK_RETURN)go(Command::Help);
        else if(s.classic&&(k==VK_LEFT||k==VK_RIGHT||k==VK_TAB))helpPage_=1-helpPage_;
        return true;
    }
    if(k==VK_ESCAPE&&dragging()){
        bool region=drag_==Drag::Roi;
        cancelDrag();
        if(region && !s.roi.valid())go(Command::ExitArea);
        return true;
    }
    if(dragging() && ctrl && (k=='Z' || k=='Y'))return true;
    if(k==VK_ESCAPE&&!s.searching&&s.focusReturn)return go(Command::Jump);
    if(k==VK_ESCAPE&&!s.searching&&s.classic){
        if(s.lights){s.lights=0;return true;}
        if(s.immersive||fullscreen)return go(Command::ScreenNormal);
        if(s.compare)return go(Command::Compare);
        if(s.survey||m.split())return go(Command::Grid);
        if(s.hand&&!s.grid&&s.zoom>0)return go(Command::Fit);
        if(s.hand&&!s.grid&&m.primary())return go(Command::Grid);
        if(s.grid&&!m.pickedCount())return true;
    }
    if(k==VK_ESCAPE&&!s.hand&&!s.searching&&!s.grid&&!m.split()&&!s.compare)return go(Command::ExitArea);
    if(k==VK_ESCAPE&&!s.searching&&!m.split()&&m.pickedCount())return go(Command::StackClear);
    if(k==VK_ESCAPE)return go(Command::Back);
    if(ctrl&&k=='F'&&!alt&&(!shift||!s.classic))return go(shift?Command::Library:Command::Search);
    if(s.searching) {
        auto& text=searchInput_;
        if(k==VK_RETURN || k==VK_TAB){s.searching=false;return true;}
        if(ctrl&&k=='A'){selectAll_=true;return true;}
        if(ctrl&&k=='V'){
            if(OpenClipboard(nullptr)){
                if(auto data=GetClipboardData(CF_UNICODETEXT)) {
                    auto len=std::min<size_t>(GlobalSize(data)/sizeof(wchar_t),240);
                    if(auto ptr=static_cast<const wchar_t*>(GlobalLock(data))) {
                        input(std::wstring_view(ptr,wcsnlen(ptr,len)));
                        GlobalUnlock(data);
                    }
                }
                CloseClipboard();
            }
            return true;
        }
        if(k==VK_BACK||k==VK_DELETE) {
            if(selectAll_||ctrl){text.clear();caret_=0;}
            else if(k==VK_BACK&&caret_>0) {
                int i=previousChar(text,caret_);text.erase(i,caret_-i);caret_=i;
            }else if(k==VK_DELETE&&caret_<int(text.size()))text.erase(caret_,nextChar(text,caret_)-caret_);
            editQuery();return true;
        }
        if(k==VK_HOME||k==VK_END||k==VK_LEFT||k==VK_RIGHT) {
            if(k==VK_HOME||((ctrl||selectAll_)&&k==VK_LEFT))caret_=0;
            else if(k==VK_END||((ctrl||selectAll_)&&k==VK_RIGHT))caret_=int(text.size());
            else caret_=k==VK_LEFT?previousChar(text,caret_):nextChar(text,caret_);
            selectAll_=false;
        }
        return true;
    }
    if(s.classic&&classicKey(k,ctrl,shift,repeat,alt))return true;
    if(ctrl&&alt){
        if(k=='A'&&!shift)return go(Command::SelectFlagged);
        if(k=='D'&&shift)return go(Command::KeepFlagged);
        return false;
    }
    if(ctrl) {
        switch(k) {
        case 'A':return go(Command::SelectAll);
        case 'D':return go(shift?Command::StackClear:Command::SelectNone);
        case 'N':return shift?go(Command::SelectionMove,m.index()):false;
        case VK_UP:case VK_DOWN:return go(Command::StepFlag,k==VK_UP?1:-1);
        case 'O':return go(shift?Command::OpenFile:Command::OpenFolder);
        case 'L':return go(Command::LoadCube);
        case 'Z':return go(shift?Command::Redo:Command::Undo);
        case 'Y':return go(Command::Redo);
        case 'B':return !s.classic&&go(Command::Backup);
        case 'C':return go(Command::CopyName);
        case 'R':return go(Command::Refresh);
        case 'E':return go(Command::Reveal);
        case 'G':return go(shift?Command::StackDissolve:Command::StackGroup,m.index());
        case '0':return go(Command::Fit);
        case '1':return go(Command::Actual);
        case 'W':return go(Command::Close);
        default:return false;
        }
    }
    if(shift && !m.split() && (k==VK_LEFT || k==VK_RIGHT || k==VK_UP || k==VK_DOWN || k==VK_HOME || k==VK_END)){
        if(!m.count())return true;
        int step=(s.grid && (k==VK_UP||k==VK_DOWN))?layout.columns:1;
        int target=k==VK_HOME?0:k==VK_END?m.count()-1:m.selectionEnd()+((k==VK_LEFT||k==VK_UP)?-step:step);
        return go(Command::ExtendRange,std::clamp(target,0,m.count()-1));
    }
    switch(k) {
    case VK_OEM_4:case VK_OEM_6:
        if((s.grid||s.hand)&&!dragging()&&!shift)return go(Command::StepStars,k==VK_OEM_6?1:-1);
        if(!m.quickCrop()||!s.roi.valid()||dragging())return false;
        return go(Command::RotateCrop,(k==VK_OEM_6?1:-1)*(shift?10:1));
    case VK_LEFT:return go(Command::Prev);
    case VK_RIGHT:return go(Command::Next);
    case VK_HOME:return go(Command::First);
    case VK_END:return go(Command::Last);
    case VK_UP:case VK_DOWN:case VK_PRIOR:case VK_NEXT:{
        if(m.split() && k==VK_UP)return repeat?true:go(Command::Promote);
        int dir=(k==VK_UP||k==VK_PRIOR)?-1:1;
        int rows=k==VK_PRIOR||k==VK_NEXT?std::max(1,int(layout.canvas.h/layout.rowH)):1;
        int step=s.grid?rows*layout.columns:(k==VK_PRIOR||k==VK_NEXT?10:1);
        return go(Command::Select,m.stepTo(m.index()+dir*step,dir));
    }
    case VK_OEM_PLUS:case VK_ADD:case VK_OEM_MINUS:case VK_SUBTRACT:{
        bool plus=k==VK_OEM_PLUS||k==VK_ADD;
        if(s.grid)return go(plus?Command::GridLarger:Command::GridSmaller);
        wheel(layout.viewport.cx(),layout.viewport.cy(),plus?1.f:-1.f,false);return true;
    }
    default:break;
    }
    if(repeat)return true;
    if(k>=VK_NUMPAD0&&k<=VK_NUMPAD9)k='0'+k-VK_NUMPAD0;
    auto mark=[&](Command id,int value){
        if(id==Command::Color && m.commonMark().color==value)value=0;
        action({id,value,false,shift!=autoAdvance_});return true;
    };
    if(k>='0'&&k<='5')return mark(Command::Stars,int(k-'0'));
    if(k>='6'&&k<='9')return mark(Command::Color,int(k-'5'));
    switch(k){
    case VK_OEM_2:case VK_DIVIDE:return go(shift?Command::Help:Command::DropActive);
    case 'V':return mark(Command::Color,5);
    case 'P':return mark(Command::Flag,1);
    case 'U':return mark(Command::Flag,0);
    case 'X':return mark(Command::Flag,-1);
    case 'L':return go(Command::Lock);
    case 'F':return go(Command::Focus);
    case 'O':
        if(m.quickCrop()&&!shift)return go(Command::CropGuide,-1);
        if(!m.browsingRaw()||dragging())return false;
        return go(shift?Command::CropFrame:Command::CropPreview);
    case 'J':return go(Command::Jump);
    case 'G':return s.grid||go(Command::Grid);
    case 'E':return go(Command::Single);
    case 'C':return go(Command::SideBySide);
    case 'S':if(m.split())return go(Command::SwapSides);
        return m.stack(m.index())?go(shift?Command::StackCover:Command::StackToggle,m.index()):false;
    case VK_RETURN:if(s.grid||m.split())return go(Command::Enter,m.index());
        return go(s.hand?Command::Fullscreen:Command::ExitArea);
    case 'B':return !s.classic&&go(Command::Strip);
    case 'I':return go(Command::Sidebar);
    case 'Z':return go(Command::Actual);
    case 'K':return go(Command::PinZoom);
    case 'D':return go(!s.grid&&m.developing()?Command::Embedded:Command::Develop);
    case 'H':return shift?go(Command::HistScope,!s.selection.localHistogram):go(Command::Hand);
    case 'R':
        if(shift)return go(Command::RatioLock);
        if(m.quickCrop()||(!s.hand&&s.temporary&&!s.grid&&!m.split()&&!m.cropProtection().empty()))
            return go(Command::ExitArea);
        return go(Command::Area);
    case 'Q':return !s.hand&&s.temporary&&!s.grid&&!m.split()?go(Command::ExitArea):go(Command::Area,1);
    case VK_SPACE:return go(m.pairedView()?Command::Raw:Command::Jpeg);
    case VK_F5:return go(Command::Refresh);
    case VK_F11:return go(Command::Fullscreen);
    case VK_OEM_5:if(!s.compare)return go(Command::Compare);return true;
    case VK_TAB:if(m.split())return go(Command::SwitchSide);
        s.panel=!s.panel;s.strip=s.panel;return true;
    default:return false;
    }
}

void PhotoView::drawHelp(){
    auto r=layout.all;
    g().fill(r,0x030509,0,.74f);
    float width=std::min(768.f,r.w-42),h=std::min(570.f,r.h-38);
    Box card{r.cx()-width/2,r.cy()-h/2,width,h};
    g().fill(card,panel,10);g().stroke(card,0x3a4454,1,10);
    icon(Icon::Logo,card.x+33,card.y+32,21,accent);
    // Leave the page tabs (or the legacy close button) their full hit area.
    float space=card.w-54-(m.state.classic?310.f:50.f)-16;
    Box heading{card.x+54,card.y+10,space,43};
    constexpr float brandWidth=154,captionWidth=52;
    if(space>=brandWidth+8+versionWidth+12+captionWidth){
        g().text(L"Alpha RAW Viewer",{heading.x,heading.y,brandWidth,heading.h},16,high,Align::Left,true);
        float tagX=heading.x+brandWidth+8;
        drawVersion(g(),tagX,card.y+31);
        g().text(L"快捷键",{tagX+versionWidth+12,heading.y,captionWidth,heading.h},16,high,Align::Left,true);
    }else g().text(L"Alpha RAW Viewer     快捷键",heading,16,high,Align::Left,true);
    button({card.x+card.w-50,card.y+18,28,26},{Command::Help},L"",Icon::Close,false,true,L"关闭   Esc");
    if(m.state.classic){classicHelp(card);return;}
    constexpr int columnRows=19;
    std::array<std::pair<std::wstring_view,std::wstring_view>,columnRows*2> rows{{
        {L"Ctrl + O",L"打开文件夹"},{L"Ctrl + Shift + O",L"打开照片"},{L"Ctrl + Shift + F",L"搜索全盘 RAW"},
        {L"Ctrl + F",L"在当前结果中查找"},{L"←   /   →",L"上一张 / 下一张"},{L"Shift + 滚轮 / K",L"切图 / 切图保留缩放和位置"},
        {L"G   /   E   /   C",L"网格 / 单张 / 对比视图"},
        {L"Shift + 单击",L"从主照片连选，Ctrl 追加范围"},
        {L"Ctrl + 单击",L"逐张增减，点已选照片切换主图"},
        {L"Ctrl+A / Ctrl+D",L"全选可见照片 / 全不选"},
        {L"Ctrl + Shift + D",L"只选主照片，按 / 移出主照片"},
        {L"Ctrl + Shift + N",L"移动所选照片到新文件夹"},
        {L"Ctrl + G",L"组合照片，按 Ctrl+Shift+G 解组"},
        {L"Shift + 标记键",L"单张打标后前往下一张"},
        {L"Space",L"切换同拍 RAW / JPEG"},{L"D",L"机内预览 / RAW预览"},{L"Z   /   双击",L"适应窗口 / 100%"},
        {L"F   /   J",L"显示对焦框 / 查看焦点或返回"},{L"R   /   Q",L"裁切 / 临时框选，再按退出"},{L"H   /   中键",L"浏览 / 单击适应窗口，拖动平移"},
        {L"O   /   Shift + O",L"浏览时预览裁切 / 显隐裁切框"},{L"Shift+R / Shift+H",L"切换比例锁定 / 直方图范围"},
        {L"框内 / 边 / 角",L"移动 / 单轴 / 双轴缩放"},{L"Shift + 拖边角",L"以中心对称缩放"},
        {L"P   /   U   /   X",L"留用 / 无旗标 / 排除"},{L"0   –   5",L"清除星级 / 评星"},
        {L"6 – 9   /   V",L"红黄绿蓝 / 紫，再按一次清除"},{L"L",L"开关防误标"},
        {L"Ctrl + Z",L"后退一步"},{L"Ctrl + Shift + Z",L"前进一步，亦可 Ctrl + Y"},
        {L"Esc   /   右键",L"退出裁切 / 清除当前框"},{L"O   ·   裁切时",L"切换构图辅助线"},
        {L"Ctrl + L",L"加载三维 .cube LUT"},{L"按住    \\",L"对比原始预览"},
        {L"I   /   B",L"开关信息栏 / 胶片带"},{L"F11   /   Esc",L"切换全屏 / 返回"},
        {L"Ctrl + E",L"在资源管理器中定位"},{L"Tab   /   S   /   ↑",L"切换当前图 / 交换 / Y 升为 X"}
    }};
    float step=(h-112)/columnRows;
    for(int i=0;i<int(rows.size());i++) {
        float x=card.x+23+(i/columnRows)*(width-20)/2,y=card.y+62+i%columnRows*step;
        g().fill({x,y+2,113,step-5},control,4);
        g().text(rows[i].first,{x,y+2,113,step-5},11.5f,accent,Align::Middle,true);
        g().text(rows[i].second,{x+127,y,(width-20)/2-148,step},12,high);
    }
    g().text(L"Alpha 2.1 键位   ·   Enter 保存裁切并退出，Q 临时框选不写盘",{card.x+24,card.y+h-45,width-224,34},12,mid);
    button({card.x+width-210,card.y+h-41,193,26},{Command::KeyLayout},
        L"切换到 Lightroom Classic 键位",Icon::None,false,true,{},accent,11.5f);
}
void PhotoView::previewTip(const Hit& h){
    // Anchor to the control, so pointer movement can't cover the selected mode.
    constexpr float w=284;
    float center=h.box.cx();
    float right=std::max(8.f,layout.canvas.w-w-8);
    Box b{std::clamp(std::round(center-w/2),8.f,right),layout.bar.h+4,w,h.enabled?75.f:56.f};
    if(layout.tools.valid()){
        auto gap=layout.previewGap;
        if(gap.w>=w && center>=gap.x+12 && center<=gap.x+gap.w-12)
            b.x=std::clamp(b.x,gap.x,gap.x+gap.w-w);
        else b.y=layout.canvas.y+4;
    }
    g().fill(b,0x1c2330,6);
    g().stroke(inset(b,.5f),0x445065,1,6);
    auto title=h.action.id==Command::Develop?L"RAW预览":
        m.raw() && m.primary()->meta.rawPreviewOnly?L"快速预览":L"机内预览";
    g().text(title,{b.x+12,b.y+5,130,21},12,high,Align::Left,true);
    if(h.enabled || m.pairedView()){
        float keyW=h.enabled?18.f:40.f;
        float keyRight=b.x+w-12;
        float labelW=h.enabled?46.f:54.f;
        keycap({keyRight-labelW-6-keyW,b.y+8,keyW,16},h.enabled?L"D":L"Space");
        g().text(h.enabled?L"切换预览":L"切回 RAW",{keyRight-labelW,b.y+5,labelW,21},11,accent,Align::Right);
    }
    g().text(h.tip,{b.x+12,b.y+27,w-24,21},11.5f,0xc2cad7);
    if(h.enabled){
        auto effects=h.action.id==Command::Develop?L"支持通用预设和模拟外观。":
            m.state.look?L"切回后关闭模拟外观，保留预设和 LUT。":L"支持通用预设，模拟外观需用 RAW预览。";
        g().text(effects,{b.x+12,b.y+47,w-24,19},11.5f,mid);
    }
}
void PhotoView::drawTip(){
    if(m.state.help || cropPopup_.open())return;
    if(panel_.mode==Command::StackSettings){
        auto target=at(px_,py_);
        if(!target||target->tip.empty())return;
        auto box=panel_.bounds;
        float width=std::min(282.f,std::max(box.x,layout.all.w-box.x-box.w)-16);
        if(width<140)return;
        float rows=std::ceil((target->tip.size()+2)*12.f/(width-24));
        float height=20+18*rows;
        float x=box.x>width+15?box.x-width-8:box.x+box.w+8;
        Box tip{x,std::clamp(target->box.cy()-height/2,8.f,layout.all.h-height-8),width,height};
        g().fill(tip,hover,5);g().stroke(inset(tip,.5f),0x3b475c,1,5);
        g().text(target->tip,inset(tip,11,9),12,high,Align::Left,false,1,true);
        return;
    }
    if(!m.toast.empty() && m.historyNotice){
        auto r=layout.canvas;
        auto alpha=m.toastOpacity();
        float textWidth=0;
        for(auto ch:m.toast)textWidth+=ch>=0x2e80?13.f:ch==L' '?4.f:8.f;
        float w=std::clamp(textWidth+50,150.f,std::min(368.f,r.w-32));
        Box b{r.cx()-w/2,r.y+r.h-(layout.all.h<620?46.f:54.f),w,34.f};
        if(auto frame=focusFrame();frame.valid()){
            if(frame.x<b.x+b.w && frame.x+std::max(41.f,frame.w)>b.x && frame.y-21<b.y+b.h && frame.y+frame.h>b.y)
                b.y=std::max(r.y+12,frame.y-65);
        }
        g().fill(b,0x121720,8,.93f*alpha);
        g().stroke(inset(b,.5f),0x4b607e,1,8,.8f*alpha);
        icon(m.historyNotice>0?Icon::Redo:Icon::Undo,b.x+20,b.cy(),17,accent,alpha);
        g().text(m.toast,{b.x+37,b.y,w-46,b.h},12.7f,high,Align::Left,true,alpha);
    }else if(!m.toast.empty()){
        auto r=layout.canvas;
        float w=std::min(std::max(160.f,m.toast.size()*13.f+32),r.w-36);
        Box b{r.cx()-w/2,r.y+r.h-50,w,32};
        g().fill(b,0x171d26,6,.97f);g().stroke(b,0x3b475c,1,6);
        g().text(m.toast,inset(b,9,0),12.5f,high,Align::Middle,true);
    }else if(hoverReady_&&drag_==Drag::Idle) {
        auto h=at(px_,py_);
        if(!h||h->tip.empty())return;
        if(h->action.id==Command::Embedded || h->action.id==Command::Develop){
            previewTip(*h);
            return;
        }
        if(h->action.id==Command::FolderMenu || h->action.id==Command::Recent || h->action.id==Command::Subfolders){
            // Anchor the path outside the row, leaving the list and pointer unobstructed.
            float width=24;
            for(auto ch:h->tip)width+=ch>=0x2e80?12.f:7.5f;
            auto r=h->box;
            float x=folderPopup_?folderPopup_->bounds.x+folderPopup_->bounds.w+6:r.x;
            float w=std::min({width,layout.all.w-x-8,720.f});
            float lines=std::ceil((width-16)/std::max(1.f,w-16));
            float height=std::min(layout.all.h-16,10+18*lines);
            float y=folderPopup_?r.cy()-height/2:r.y+r.h+5;
            Box b{x,std::clamp(y,8.f,layout.all.h-height-8),w,height};
            g().fill(b,0x242c38,4);g().stroke(b,0x3b475c,1,4);
            g().text(h->tip,inset(b,8,5),11.6f,high,Align::Left,false,1,lines>1,true);
            return;
        }
        float w=std::clamp(h->tip.size()*11.6f+22.f,66.f,layout.all.w-20);
        float x=std::clamp(px_+8,8.f,layout.all.w-w-8);
        float y=py_+45>layout.all.h?py_-32:py_+19;
        Box b{x,y,w,26};
        g().fill(b,0x242c38,4);g().stroke(b,0x3b475c,1,4);
        g().text(h->tip,inset(b,6,0),11.6f,high,Align::Middle);
    }
}
} // namespace c2
