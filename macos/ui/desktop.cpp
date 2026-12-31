#include "desktop.hpp"
#include <utility>

namespace desktop {
using namespace theme;
using Source=Workspace::Source;
#define ALPHA_VERSION L"v3.2.0"
namespace {
std::wstring folderName(const fs::path& dir){
    return pathText(dir.has_filename()?dir.filename():dir.root_path());
}
const wchar_t* previewSource(const Frame& f,bool raw){
    if(!raw)return L"JPEG";
    if(f.reducedRaw)return L"RAW预览 · 快速";
    if(f.quality==Quality::Develop)return L"RAW预览";
    return f.quality==Quality::Full?L"机内预览 · 全尺寸":L"机内预览";
}
}
#include "release_draw.inc"
#undef ALPHA_VERSION

void Workspace::sync(){
    static_cast<alpha::Filter&>(filter)=browser.filter();
    state.grid=browser.inGrid();
    state.gridStyle=browser.grid.style;
    state.reverse=browser.reversed();
    state.locked=browser.locked;
    state.develop=browser.raw;
    state.zoom=float(browser.view.zoom);
    state.keepZoom=browser.keepZoom;
    if(inspecting)state.focusReturn.emplace();
    else state.focusReturn.reset();
    // A folder can mix standalone JPEGs with RAW. Always retain the filters
    // in this case, including when they have temporarily hidden every RAW.
    for(int i=1;i<=5;i++)if(labels.names[i].empty())labels.names[i]=wide(browser.colors.name(i));
}
Mark Workspace::Marks::get(const Photo& p) const{
    return browser.record(&p).tags.mark(browser.colors);
}
std::optional<Workspace::Item> Workspace::item(int i) const{
    auto p=browser.at(i);
    if(!p)return {};
    return Item{p,browser.paired(p)?L"JPEG":L""};
}
const Meta& Workspace::displayMeta(bool& fromRaw) const{
    static const Meta empty;
    auto p=display();
    fromRaw=p && pairedView() && p->meta.model.empty();
    return fromRaw?primary()->meta:p?p->meta:empty;
}
std::optional<Box> Workspace::focus(bool other) const{
    auto p=other?otherPhoto():primary();
    if(!p || !p->meta.raw || pairedView())return {};
    auto& info=p->meta;
    return info.focus.normalized(info.orientation,info.width,info.height);
}
bool Workspace::developing(const PhotoPtr& p) const{
    return p && p->meta.raw && (browser.raw || (browser.view.zoom>0 && !p->meta.fullPreview));
}
std::wstring Workspace::modeLabel() const{
    if(!frame)return issue.empty()?L"载入中":L"载入失败";
    if(pairedView())return L"同拍 JPEG · 标记写入 RAW 旁的 XMP";
    if(state.compare)return L"原始对比";
    if(developing() && frame->quality!=Quality::Develop && issue.empty())return L"正在生成 RAW预览";
    std::wstring text=previewSource(*frame,raw());
    if(grade())text+=L" · "+gradeLabel();
    return text;
}
std::wstring Workspace::gradeLabel() const {
    std::wstring result;
    auto append=[&](std::wstring_view name){if(!result.empty())result+=L" + ";result+=name;};
    if(raw() && !pairedView() && state.look)
        append(std::format(L"模拟 {}",cameraLooks(primary()->meta.brand()).names[state.look]));
    if(state.preset)append(presetNames[state.preset]);
    if(state.custom)append(state.customName);
    return result;
}
CubePtr Workspace::grade(bool peer) const{
    auto& picture=peer?otherFrame:frame;
    if(!picture || state.grid || state.compare || !state.hasGrade())return {};
    auto p=peer?otherPhoto():display();
    // Never apply a simulated camera look to its already-rendered JPEG.
    if(!p || !p->meta.raw || picture->quality!=Quality::Develop)return state.jpegGrade;
    return state.gradeFor(p->meta.brand());
}
void Workspace::changeGrade(int look,int preset,CubePtr lut,std::wstring name){
    auto& s=state;
    s.look=std::clamp(look,0,10);
    s.preset=std::clamp(preset,0,4);
    s.custom=std::move(lut);
    s.customName=std::move(name);
    s.compare=false;
    s.updateGrade();
}

void PhotoView::arrange(float w,float h,bool panel,bool film,bool bar){
    m.sync();
    m.state.strip=film;
    m.state.panel=panel && w>=820;
    m.state.filterBar=bar;
    layout.arrange({0,0,w,h},m,float(m.browser.grid.size));
    auto& l=layout;
    int slots=l.film.valid()?std::max(1,int((l.film.w-2*l.pad+8)/(l.tileW+8))):0;
    m.browser.sizeGrid(l.canvas.w,l.canvas.h,l.pad);
    m.browser.strip(slots);
}
void PhotoView::measure(){
    Graphics measure;
    draw(measure,nullptr,layout.all);
}
void PhotoView::draw(Graphics& graphics,const Histogram* stats,Box dirty){
    painter_=&graphics;hist_=stats;
    // Redrawing a hovered control or a notice must not erase hit targets in
    // the rest of the window. The next complete measure replaces them.
    const bool partial=intersection(layout.all,dirty)!=layout.all;
    if(partial)hits_.swap(partialHits_);
    hits_.clear();
    auto needs=[&](Box r){return intersection(r,dirty).valid();};
    if(needs(layout.bar))header();
    if(!m.selected() && needs(layout.canvas))empty();
    if(m.split() && (needs(layout.tools)||needs(layout.canvas)))splitOverlay();
    else if(m.selected() && needs(layout.tools))regionControls();
    if(needs(layout.filters))filterBar();
    if(stats){
        auto& b=m.browser;
        if(!b.inGrid())m.pendingCells[0].clear();
        if(!layout.film.valid())m.pendingCells[1].clear();
        if(b.inGrid() && needs(layout.canvas)){
            layout.first=b.grid.first();layout.last=b.grid.end()-1;
            gridScroll_=float(b.grid.scroll);
            m.beginCells(false);filmstrip(true);
        }
        if(needs(layout.film)){
            layout.filmFirst=b.first();
            // Include the partially visible last cell, exactly as on Windows.
            layout.filmLast=std::min(b.count()-1,b.first()+b.slots());
            m.beginCells(true);filmstrip(false);
        }
    }
    if(!m.state.grid && !m.split() && m.selected() && needs(layout.canvas)){
        for(int d:{-1,1})if(m.browser.at(m.index()+d))
            hit({d<0?9.f:layout.canvas.w-37,layout.canvas.cy()-25,28,50},
                {d<0?Command::Prev:Command::Next},d<0?L"上一张   ←":L"下一张   →");
    }
    if(needs(layout.sidebar))sidebar();
    if(needs(layout.bottom))footer();
    if(partial)hits_.swap(partialHits_);
    hist_=nullptr;painter_=nullptr;
}
bool PhotoView::hot(Action a) const{
    return !hits_.empty() && hits_.back().enabled && hits_.back().action==a &&
           hits_.back().box.contains(px_,py_);
}
const Hit* PhotoView::at(float x,float y) const{
    for(auto i=hits_.rbegin();i!=hits_.rend();++i)
        if(i->enabled && i->box.contains(x,y))return &*i;
    return nullptr;
}
void PhotoView::pointer(float x,float y,bool down){
    px_=x;py_=y;
    auto h=down?at(x,y):nullptr;
    down_=h?h->action:Action{};
}
void PhotoView::menu(Command page){
    panel_.mode=page;
    if(page==Command::FolderMenu)folderPopup_=m.currentFolder();
    else folderPopup_.reset();
}
bool PhotoView::available(Action a) const{
    switch(a.id){
    case Command::Area:case Command::Survey:return false;
    case Command::Look:return m.raw() && !m.pairedView();
    case Command::Strip:return layout.all.h>=610 && m.total()>0;
    case Command::Sidebar:return layout.all.w>=820;
    case Command::Sort:return m.total()>0 && !m.scanning;
    case Command::GridLarger:return !m.state.grid || m.browser.grid.size<372;
    case Command::GridSmaller:return !m.state.grid || m.browser.grid.size>114;
    case Command::Focus:case Command::Jump:return bool(m.focus()) && !m.state.grid;
    case Command::Compare:return !m.state.grid;
    default:return true;
    }
}
float PhotoView::windowTools(Box r,float y){
    // Keep the same 3 x 46 point caption allocation as Windows. AppKit
    // already supplies system buttons, so these are host actions.
    float x=r.w-137;
    if(!layout.sidebar.valid())
        button({x,y,30,26},{Command::StackMenu},L"标记",Icon::None,false,m.selected(),L"选片标记与评分",accent,11);
    else
        button({x,y,30,26},{Command::PinZoom},L"",Icon::Pin,m.state.keepZoom,!m.state.grid && m.selected(),L"保留缩放和位置   K");
    button({x+33,y,56,26},{Command::FilterBar},L"筛选栏",Icon::None,layout.filters.valid(),m.total()>0,L"显示或隐藏筛选栏   \\",accent,11.4f);
    button({x+93,y,34,26},{Command::Fullscreen},L"",m.fullScreen?Icon::Restore:Icon::Maximize,
           m.fullScreen,true,L"切换全屏   F");
    return r.w-146;
}
float PhotoView::previewTools(Box area){
    g().fill(area,0x0d1015);
    g().line(area.x,area.y+area.h-.5f,area.x+area.w,area.y+area.h-.5f,0x1e242d);
    float end=area.w-10;
    auto& v=m.browser.view;
    float y=area.y+5;
    if(area.w>=510){
        end-=27;
        button({end,y,27,26},{Command::GridLarger},L"",Icon::Plus,false,v.ready(),L"放大   +");
        end-=30;
        button({end,y,27,26},{Command::GridSmaller},L"",Icon::Less,false,v.ready(),L"缩小   −");
        end-=106;
        if(v.ready())g().text(std::format(L"{}{:.1f}%",v.zoom?L"":L"适应  ",(v.zoom?v.zoom:v.fitZoom())*100),
            {end,y,97,26},11.5f,m.state.keepZoom?accent:mid,Align::Right);
    }
    return end;
}
void PhotoView::pauseButton(Box box){
    bool paused=m.browser.paused();
    button(box,{Command::ToggleFilters},box.w<50?(paused?L"恢复":L"暂停"):(paused?L"恢复筛选":L"暂停筛选"),
           Icon::None,paused,paused||m.filter.active(),L"暂停或恢复筛选   ⌘L",accent,11);
}
void PhotoView::status(Box r,float edge){
    auto& b=m.browser;
    float center=r.w*(r.w<1040?.35f:.39f);
    auto summary=m.scanning?L"扫描中   ·   "+std::to_wstring(m.total())+L" 张可用":
        m.total()?std::format(L"{} 张 {}",m.total(),m.raw()?L"RAW":L"照片"):L"就绪   ·   RAW + JPEG";
    const auto& issue=m.issue.empty()?m.warning:m.issue;
    if(!m.scanning && !issue.empty())summary=issue;
    else if(m.interrupted)summary=L"已停止扫描";
    else if(m.skipped)summary+=std::format(L"   ·   跳过 {} 张",m.skipped);
    if(!m.scanning && m.selected())hit({edge+1,r.y,104,r.h},{Command::Reveal},L"在访达中显示当前照片");
    g().circle(edge+12,r.cy(),3,m.scanning?blue:(m.skipped || m.interrupted || !issue.empty())?amber:green);
    g().text(summary,{edge+22,r.y,center-edge-26,r.h},11,mid);
    std::wstring hint=m.state.grid?L"Shift 连选   ·   ⌘ 增减   ·   C 对比   ·   右键整理":
        m.split()?L"↑ 提升候选图   ·   ↓ 交换左右":L"拖动平移   ·   双击 100%   ·   滚轮缩放";
    if(!m.selected())hint=L"";
    if(m.deselected() && m.selected())hint=L"未选择照片   ·   单击选择";
    if(m.pairedView())hint=L"同拍 JPEG   ·   选片标记写入 RAW 旁的 XMP";
    if(m.pickedCount())hint=std::format(L"已选 {} 张 · {}",m.pickedCount(),m.batchMarks()?L"批量标记":L"仅当前");
    if(b.paused())hint=L"筛选已暂停   ·   ⌘L 恢复";
    if(!m.notice.empty())hint=m.notice;
    auto& detail=b.review(b.current()).problem;
    if(!detail.empty())hint=wide(detail);
    if(!m.failure.empty())hint=m.failure;
    bool error=!m.failure.empty() || !detail.empty();
    float space=r.w*.66f-center;
    auto color=error?amber:!m.notice.empty()?accent:mid;
    if(m.pickedCount() && !error && m.notice.empty() && !b.paused()){
        button({center,r.y+2,std::min(160.f,space-29),r.h-4},{Command::MarkScope,2},
               hint,Icon::None,true,true,L"所选照片操作",accent,11,true);
        button({center+std::min(160.f,space-29)+3,r.y+2,22,r.h-4},{Command::StackClear},
               L"",Icon::Close,false,true,L"仅保留主照片   ⇧⌘D",accent,11,true);
    }else g().text(hint,{center,r.y,space,r.h},11,color,Align::Middle);
    std::wstring right;
    if(m.frame && !m.state.grid && r.w>=860){
        auto& v=b.view;
        auto scale=v.zoom?std::format(L"{:.0f}%",v.zoom*100):L"适应";
        if(b.keepZoom)scale+=L" 锁定";
        right=std::format(L"{} × {}   ·   {}    ",v.pixelsW,v.pixelsH,scale);
    }
    right+=m.metal?L"Metal / sRGB":L"软件绘制";
    right+=m.pending?std::format(L"   ·   待保存 {} 份 XMP",m.pending):b.locked?L"   ·   防误标":L"   ·   原片只读";
    g().text(right,{r.w*.66f,r.y,r.w*.34f-12,r.h},11,b.locked?amber:mid,Align::Right);
}
void PhotoView::welcomeActions(Box r){
    if(m.scanning)button(r,{Command::Stop},L"停止扫描",Icon::Close,false,true,L"停止查找照片");
    else button(r,{Command::Help},L"快捷键与操作",Icon::Help,false,true,L"快捷键与操作   F1");
}
void PhotoView::focusOverlay(Graphics& graphics,Box image,Box area,bool peer){
    painter_=&graphics;
    (peer?layout.otherImage:layout.image)=image;
    auto photo=peer?m.otherPhoto():m.primary();
    if(photo){
        g().clip(area);
        drawFocus(focusFrame(peer),area,photo);
        g().unclip();
    }
    painter_=nullptr;
}
void PhotoView::arrow(Graphics& graphics,Box box,bool left,bool over){
    painter_=&graphics;
    g().fill(box,top,6,over?.94f:.28f);
    icon(left?Icon::Left:Icon::Right,box.cx(),box.cy(),18,high,over?.92f:.37f);
    painter_=nullptr;
}
} // namespace desktop
