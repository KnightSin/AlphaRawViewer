#include "ui.hpp"

namespace c2 {
using namespace theme;
namespace {
constexpr std::array<Ink,4> channels{0xff7779,0x54d393,0x6ba7ff,0xdedfe5};
constexpr std::array<std::wstring_view,5> modes{L"RGB 直方图",L"红色通道",L"绿色通道",L"蓝色通道",L"亮度直方图"};
constexpr std::array<std::wstring_view,6> swatches{L"清除颜色",L"红色",L"黄色",L"绿色",L"蓝色",L"紫色"};
}
void PhotoView::sidebar() {
    auto area=layout.sidebar;
    float pad=layout.pad;
    float h=area.h;
    float extra=std::clamp(h-703.f,0.f,400.f);
    float histH=137+extra*.30f,exposureH=79+extra*.07f,markH=124+extra*.10f,
          toneH=181+extra*.12f,metaH=180+extra*.30f;
    if(layout.all.w<1040)toneH+=30;
    float height=histH+exposureH+markH+toneH+metaH;
    scrollMax_=std::max(0.f,height-h);
    scroll_=std::clamp(scroll_,0.f,scrollMax_);
    g().fill(area,panel);g().line(area.x+.5f,area.y,area.x+.5f,area.y+area.h,border);
    g().clip(area);
    size_t first=hits_.size();
    float y=area.y-scroll_;
    auto section=[&](float size) {
        Box out{area.x+pad,y,area.w-2*pad,size};
        y+=size;
        g().line(area.x+1,y-.5f,area.x+area.w,y-.5f,border);
        return out;
    };
    plot(histMode_,section(histH));
    infoPanel(section(exposureH));
    markPanel(section(markH));
    tonePanel(section(toneH));
    metaPanel(section(metaH));
    for(size_t i=first;i<hits_.size();i++) {
        auto& b=hits_[i].box;
        float end=std::min(b.y+b.h,area.y+area.h);
        b.y=std::max(area.y,b.y);b.h=std::max(0.f,end-b.y);
    }
    if(scrollMax_>0) {
        float trackH=h-16;
        float bar=trackH*h/height;
        for(int i=0;i<22;i++) {
            float opacity=std::clamp((i+1)/17.f,0.f,1.f);
            if(scroll_<scrollMax_-.5f)g().fill({area.x+1,area.y+area.h-22+i,area.w-1,1.2f},panel,0,opacity);
            if(scroll_>.5f)g().fill({area.x+1,area.y+21-i,area.w-1,1.2f},panel,0,opacity);
        }
        g().fill({area.x+area.w-7,area.y+2,5,trackH},canvas,2);
        g().fill({area.x+area.w-7,area.y+2+scroll_*(trackH-bar)/scrollMax_,5,bar},mid,2,.76f);
        if(scroll_<scrollMax_-.5f)icon(Icon::Down,area.x+area.w-5,area.y+area.h-7,12,accent);
    }
    if(m.total()==0 && !m.filter.active())g().fill(area,panel,0,.4f);
    g().unclip();
}
void PhotoView::plot(int mode,Box r) {
    const bool enabled=m.frame && !m.state.grid && !m.state.survey && !m.split();
    const bool available=m.canUseLocalHistogram();
    const bool local=available && m.state.selection.localHistogram;
    float titleW=m.split()?103.f:84.f;
    auto title=std::wstring(modes[mode]);
    if(m.split())title+=m.activeLeft()?L" · X":L" · Y";
    hit({r.x,r.y,titleW,29},{Command::HistChannel},L"切换 RGB、单通道和亮度");
    g().text(title,{r.x,r.y,titleW,30},12.5f,mode?channels[mode-1]:high,Align::Left,true);
    auto hint=!m.frame?L"等待载入":m.state.grid?L"缩略图":!hist_?L"统计中":
        hist_->sampled?(local?L"选区采样":L"采样中"):(local?L"选区像素":L"全像素");
    g().text(hint,{r.x+titleW-2,r.y,r.w-titleW-82,30},10.6f,local?accent:mid,Align::Middle);
    float modeX=r.x+r.w-82;
    g().fill({modeX,r.y+3,82,24},black,5);
    button({modeX+2,r.y+5,38,20},{Command::HistScope,0},L"全图",Icon::None,!local,enabled,
        L"统计当前画面，保留选框。返回浏览时自动切回全图",accent,11.4f,true);
    button({modeX+42,r.y+5,38,20},{Command::HistScope,1},L"局部",Icon::None,local,available,
        !enabled?L"局部直方图仅在单张视图可用":!available?L"先画出裁切框或临时选框":
        L"仅统计裁切框或临时选框内的像素   Shift+H",accent,11.4f,true);
    Box plotArea{r.x,r.y+30,r.w,r.h-57};
    g().fill(plotArea,0x0d1015,4);
    g().stroke(inset(plotArea,.5f),local?blue:border,1,4,local?.8f:1);
    Box chart=inset(plotArea,3,3);
    for(int i=1;i<5;i++) {
        float x=chart.x+i*chart.w/5;
        g().line(x,chart.y,x,chart.y+chart.h,0x252933,1,.66f);
    }
    hit(plotArea,{Command::HistChannel},L"显示图像的 sRGB 分布，点击切换通道。暗区取 RGB 最大值 ≤ 2，高光取任一通道 ≥ 253");
    if(!hist_||!hist_->count){
        g().text(m.frame?L"统计中…":L"—",chart,12,low,Align::Middle);
        g().text(L"均值  —        暗部  —        高光  —",{r.x,r.y+r.h-26,r.w,23},10.7f,low);
        return;
    }
    const auto& stats=*hist_;
    float peak=1;
    for(int c=0;c<4;c++)if(!mode||mode==c+1) {
        for(int i=1;i<255;i++) peak=std::max(peak,float(stats.bins[256*c+i]));
    }
    std::array<Vec,258> points{};
    points[0]={chart.x,chart.y+chart.h};points[257]={chart.x+chart.w,chart.y+chart.h};
    for(int c=0;c<4;c++)if(!mode || mode==c+1) {
        for(int i=0;i<256;i++) {
            float v=float(stats.bins[256*c+i]);
            points[i+1]={chart.x+chart.w*i/255,chart.y+chart.h*(1.f-std::min(1.f,v/peak))};
        }
        g().path(points,channels[c],0,mode?.34f:c==3?.15f:.24f);
        g().path(std::span(points).subspan(1,256),channels[c],mode?1.4f:1,mode?.98f:.8f);
    }
    for(int k=0;k<2;k++) {
        float x=k?r.x+r.w-9:r.x+9;
        g().circle(x,plotArea.y+9,3.5f,(k?stats.white:stats.black)>=.5?amber:0x313745);
    }
    auto text=std::format(L"均值 {:.0f}   暗 {:.1f}%   高 {:.1f}%",stats.means[mode?mode-1:3],stats.black,stats.white);
    Box label{r.x,r.y+r.h-26,r.w-86,23};
    g().text(text,label,10.6f,mid);
    for(int i=0;i<3;i++){
        float x=r.x+r.w-(3-i)*29;
        g().circle(x+2,label.cy(),2.3f,channels[i]);
        g().text(std::format(L"{:.0f}",stats.means[i]),{x+6,label.y,23,23},10.4f,high);
    }
}
void PhotoView::infoPanel(Box r) {
    auto p=m.display();
    bool fromRaw=false;
    auto exif=m.displayMeta(fromRaw);
    g().text(m.split()?(m.activeLeft()?L"曝光参数   ·   X":L"曝光参数   ·   Y"):L"曝光参数",{r.x,r.y,r.w/2,29},12.5f,high,Align::Left,true);
    g().text((fromRaw?L"参考 RAW  ·  ":L"")+exif.focalText(),{r.cx(),r.y,r.w/2,29},11,mid,Align::Right);
    const auto fields=std::array{exif.apertureText(),exif.shutterText(),exif.isoText(),exif.evText()};
    constexpr std::array fieldsNames{L"光圈",L"快门",L"ISO",L"补偿 EV"};
    float cell=(r.w-12)/4;
    for(int i=0;i<4;i++){
        Box box{r.x+i*(cell+4),r.y+29,cell,r.h-38};
        g().fill(box,0x0f1217,4);g().stroke(inset(box,.5f),border,1,4,.8f);
        g().text(fields[i],{box.x,box.cy()-17,cell,19},layout.big?14.f:12.f,p?high:low,Align::Middle,true);
        g().text(fieldsNames[i],{box.x,box.cy()+2,cell,17},10.3f,mid,Align::Middle);
    }
}
void PhotoView::markPanel(Box r) {
    bool locked=m.state.locked;
    bool enabled=m.raw()&&!locked&&!m.deselected();
    auto mark=m.deselected()?Mark{}:m.commonMark();
    bool batch=m.batchMarks();
    float a=enabled?1:.38f;
    float y=r.y+5;
    std::wstring title=locked?L"选片标记   ·   已锁定":m.deselected()?L"选片标记   ·   未选择照片":
        m.split()?(m.activeLeft()?L"选片标记   ·   X":L"选片标记   ·   Y"):L"选片标记";
    bool scope=m.pickedCount()>1 && m.raw() && !m.split() && !m.state.survey && !locked;
    if(m.state.survey&&enabled)title=L"选片标记   ·   仅当前";
    if(scope && m.state.grid)title=panel_.mode==Command::StackMenu?L"批量标记":std::format(L"批量标记   ·   {} 张",m.pickedCount());
    g().text(title,{r.x,y,r.w,22},12.5f,locked?amber:batch?accent:high,Align::Left,true);
    if(scope && !m.state.grid){
        float wide=std::min(155.f,r.w-71),x=r.x+r.w-wide;
        g().fill({x,y,wide,22},black,4);
        button({x+1,y+1,54,20},{Command::MarkScope,0},L"仅当前",Icon::None,!batch,true,
            L"仅修改主照片的旗标、星级和颜色",accent,11,true);
        button({x+56,y+1,wide-57,20},{Command::MarkScope,1},std::format(L"全部所选 {}",m.pickedCount()),
            Icon::None,batch,true,L"将旗标、星级和颜色应用到全部所选照片",accent,11,true);
    }else if(scope && mark.flag==-2)
        g().text(L"旗标不一",{r.x+r.w-76,y,76,22},11,mid,Align::Right);
    y+=27;
    float flagH=std::clamp(r.h*.23f,32.f,36.f);
    g().fill({r.x,y,r.w,flagH},black,5);
    float w=(r.w-8)/3;
    for(int i=0;i<3;++i) {
        const auto& opt=flagOptions[i];
        Box cell{r.x+2+i*(w+2),y+2,w,flagH-4};
        Action action{Command::Flag,opt.value};
        hit(cell,action,opt.tip,enabled);
        bool on=m.raw()&&!m.deselected()&&mark.flag==opt.value;
        bool over=enabled&&hot(action);
        if(on||over)g().fill(cell,over&&down_==action?0x333e50:on?opt.background:hover,4,a);
        if(on)g().stroke(inset(cell,.5f),opt.tint,1,4,.45f*a);
        Ink color=on?(opt.value==0?high:opt.tint):over?high:0xc2cad7;
        Box shortcut{cell.x+cell.w-24,cell.cy()-8,17,16};
        g().text(opt.label,{cell.x+5,cell.y,cell.w-31,cell.h},12,color,Align::Middle,true,a);
        keycap(shortcut,opt.key,a);
    }
    y+=flagH+3;
    float row=(r.y+r.h-y-5)/2,step=std::min(28.f,(r.w-73)/6);
    g().text(mark.stars<0?L"星级不一":L"星级评定",{r.x,y,79,row},11.6f,mid,Align::Left,false,a);
    auto caption=m.primary()?m.metadata(*m.primary()).label:std::string{};
    bool custom=!m.deselected()&&!mark.color&&!caption.empty();
    g().text(mark.color<0?L"颜色不一":custom?L"自定义标签":L"颜色标签",{r.x,y+row,79,row},11.6f,custom?amber:mid,Align::Left,false,a);
    if(custom)hit({r.x,y+row,70,row},{},L"Lightroom 标签 · "+wide(caption),false);
    for(int i=0;i<=5;i++) {
        float x=r.x+r.w-step*(6-i);
        Action star{Command::Stars,i},color{Command::Color,i};
        hit({x,y,step,row},star,i?std::format(L"{} 星   {}",i,i):L"清除星级   0",enabled);
        if(i==0)g().text(L"0",{x,y,step,row},11,hot(star)?high:mid,Align::Middle,false,a);
        else icon(Icon::Star,x+step/2,y+row/2,16,i<=mark.stars||hot(star)?amber:low,a,i<=mark.stars);
        auto shortcut=i==5?L"V":std::to_wstring(i+5);
        hit({x,y+row,step,row},color,i?m.labels.names[i]+L"   "+shortcut+L"   ·   再按一次清除":std::wstring(swatches[i]),enabled);
        float cy=y+row*1.5f;
        if((mark.color==i&&i)||hot(color))g().circle(x+step/2,cy,9.1f,high,1.2f,a);
        g().circle(x+step/2,cy,5.6f,labels[i],i?0:1.2f,a);
        if(!i)g().line(x+step/2-4,cy+4,x+step/2+4,cy-4,low,1,a);
    }
    if(locked)hit(r,{Command::Lock},m.state.unlockHint(),false);
}
void PhotoView::tonePanel(Box r) {
    auto& s=m.state;
    float y=r.y+5;
    auto activeGrade=m.adjusted() && !s.grid;
    auto brand=m.raw()?m.primary()->meta.brand():Brand::Unknown;
    const auto& looks=cameraLooks(brand);
    g().text(m.split()?L"外观与预设 · 双图同步":looks.title,{r.x,y,r.w-102,23},12.5f,high,Align::Left,true);
    button({r.x+r.w-99,y,53,22},{Command::Compare},L"按住对比",Icon::None,s.compare,activeGrade,L"按住对比原始预览   \\",accent,10.7f);
    button({r.x+r.w-42,y,42,22},{Command::ResetGrade},L"复位",Icon::None,false,activeGrade,L"清除预设和 LUT，回到原始预览",accent,11);
    y+=26;
    bool fromRaw=m.raw()&&!m.pairedView();
    auto tone=m.gradeLabel();
    std::wstring label=!fromRaw?L"模拟外观仅适用于 RAW":
        !tone.empty()?tone:s.develop?L"RAW预览   ·   无模拟外观":
        m.primary()->meta.rawPreviewOnly?L"快速预览   ·   缩小的 RAW 画面":L"机内预览   ·   下方为模拟外观";
    if(s.grid)label=L"缩略图保持原貌，选择预设进入单张视图";else if(s.compare)label=L"正在对比原始预览";
    g().text(label,{r.x,y,r.w,19},11,mid);
    y+=24;
    bool narrow=layout.all.w<1040;
    float h=(r.h-77-(narrow?30:0))/4;
    float cell=(r.w-16)/5;
    for(int i=0;i<10;i++) {
        Box b{r.x+(i%5)*(cell+4),y+(i/5)*(h+4),cell,h};
        button(b,{Command::Look,i+1},looks.names[i+1],Icon::None,s.look==i+1,fromRaw,
            std::format(L"{}   {}  ·  模拟预览",looks.names[i+1],looks.labels[i+1]),accent,11.6f);
    }
    y+=h*2+10;
    for(int i=0;i<5;i++) {
        auto name=i==0?L"无预设":presetNames[i];
        int columns=narrow?(i<3?3:2):5;
        float width=(r.w+4)/columns-4;
        int col=narrow&&i>=3?i-3:i;
        button({r.x+col*(width+4),y+(narrow&&i>=3?30:0),width,h},{Command::Preset,i},name,Icon::None,s.preset==i,m.selected()!=nullptr,
               presetNames[i],accent,narrow?11.5f:11);
    }
    y+=h+6+(narrow?30:0);
    float cubeW=s.custom?r.w-31:r.w;
    button({r.x,y,cubeW,h},{Command::LoadCube},s.custom?s.customName:L"加载 .cube LUT",Icon::Plus,bool(s.custom),m.selected()!=nullptr,
        s.custom?s.customName:s.classic?L"加载 sRGB 三维查找表   Ctrl+Alt+U":L"加载 sRGB 三维查找表   Ctrl+L",accent,11.3f);
    if(s.custom)button({r.x+r.w-27,y,27,h},{Command::ClearCube},L"",Icon::Close,false,true,L"移除 LUT");
}
void PhotoView::metaPanel(Box r) {
    auto p=m.display();bool fallback=false;
    const auto meta=m.displayMeta(fallback);
    float y=r.y+3;
    auto title=m.split()?(m.activeLeft()?L"拍摄与对焦信息 · X":L"拍摄与对焦信息 · Y"):
        fallback?L"拍摄信息 · RAW 补充":L"拍摄与对焦信息";
    g().text(title,{r.x,y,r.w-92,25},12.5f,high,Align::Left,true);
    auto af=m.focus();
    const bool inspecting=m.state.focusReturn.has_value();
    button({r.x+r.w-88,y+2,88,21},{Command::Jump},inspecting?L"退出查看  J":
        m.state.classic&&m.state.grid?L"查看焦点":L"查看焦点  J",Icon::Focus,inspecting,inspecting||af.has_value(),
        inspecting?L"返回查看前的缩放和位置   J":af?L"放大到对焦点 100%，再次点击返回":
        L"相机未记录可验证的对焦点",accent,10.5f);
    y+=26;
    float step=(r.h-35)/7;
    const bool moreBelow=scroll_<scrollMax_-.5f;
    const float lowerEdge=layout.sidebar.y+layout.sidebar.h-(moreBelow?14.f:0.f);
    auto row=[&](std::wstring_view key,std::wstring text,Ink color=high){
        // Reserve the bottom scroll affordance. Do not expose a clipped value or its hit area.
        if(y+step>lowerEdge)return;
        auto value=text.empty()?L"—":text;
        float left=r.w>268?74.f:64.f;
        g().text(key,{r.x,y,left,step},11.2f,mid);
        g().text(value,{r.x+left,y,r.w-left,step},11.4f,p?color:low);
        hit({r.x+left,y,r.w-left,step},{},value,false);
        y+=step;
    };
    auto camera=meta.cameraName();
    row(L"机身",extendedFormat(meta.format) || meta.brand()==Brand::Nikon || meta.brand()==Brand::Canon ? camera : camera!=meta.model ? camera+L"    /    "+meta.model : meta.model);
    row(L"镜头",meta.lens);
    row(L"拍摄时间",meta.when);
    auto size=meta.orientation>=5 ? std::pair{meta.height,meta.width} : std::pair{meta.width,meta.height};
    row(L"格式 / 尺寸",p?std::format(L"{}    {} × {}",meta.typeText(),size.first,size.second):L"");
    row(L"白平衡",meta.whiteBalance);
    row(L"相机外观",meta.style);
    std::wstring summary;
    if(m.raw()) {
        auto& f=m.primary()->meta.focus;
        summary=af?std::format(L"{}    ({}, {})",f.modeName(),f.x,f.y):
            f.mode==0?L"MF   ·   手动对焦":f.mode==Focus::snap?L"Snap   ·   固定距离":f.modeName()+L"   ·   无可靠记录";
    }
    row(m.pairedView()?L"RAW 焦点":L"对焦位置",summary,af?green:mid);
}
} // namespace c2
