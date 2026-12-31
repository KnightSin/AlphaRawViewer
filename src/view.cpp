#include "ui.hpp"
#include "version_badge.hpp"

namespace c2 {
using namespace theme;
void Layout::arrange(Box b,const Workspace& m,float size) {
    all=b;
    compactSize=b.w<1160 || b.h<740;big=b.w>=1880 && b.h>=990;
    pad=compactSize?10.f:big?16.f:12.f;
    titleH=big?42.f:38.f;
    // With a high display scale, the desktop can be narrower than the 900 DIP window minimum.
    const auto& s=m.state;
    bool panels=!s.panelsHidden&&!s.immersive;
    const float topH=s.immersive?0:titleH+(b.w<1000?32.f:0.f),footH=s.immersive?0:big?29.f:26.f;
    const bool browse=m.total()>0 || m.filter.active();
    const float sideW=panels&&s.panel?(b.w<1130?260.f:big?320.f:284.f):0;
    const bool wrapFilters=b.w-sideW<540&&m.source!=Source::Jpeg;
    const float filterH=browse&&panels&&s.filterBar?(wrapFilters?62.f:big?38.f:34.f):0.f;
    const bool strip=s.grid?s.classic&&s.gridStrip:s.strip;
    const float filmH=browse&&panels&&strip&&b.h>=610 ? (big?118.f:b.h<760?82.f:96.f):0;
    bar={0,0,b.w,topH};bottom={0,b.h-footH,b.w,footH};
    sidebar={b.w-sideW,topH,sideW,b.h-topH-footH};
    film={0,bottom.y-filmH,b.w-sideW,filmH};
    filters={0,film.y-filterH,film.w,filterH};
    const bool singlePhoto=m.selected()&&!s.grid&&!s.immersive&&(s.toolbar||!s.hand);
    const bool controls=!m.state.hand || m.state.roi.valid();
    float toolsH=singlePhoto?(film.w<(m.quickCrop()?640:535) && controls && !m.split()?66.f:36.f):0;
    tools={0,topH,film.w,toolsH};
    previewGap={};angleTag={};
    canvas={0,topH+toolsH,film.w,filters.y-topH-toolsH};
    viewport=canvas;otherViewport=otherImage=gridBar={};
    if(m.split()){
        float seam=std::floor(canvas.w/2);
        Box left{canvas.x,canvas.y,seam-1,canvas.h};
        Box right{canvas.x+seam+1,canvas.y,canvas.w-seam-1,canvas.h};
        viewport=m.activeLeft()?left:right;
        otherViewport=m.activeLeft()?right:left;
    }
    tileH=filmH-(big?18.f:16.f);tileW=std::round(1.5f*tileH);
    columns=std::max(1,int((canvas.w-2*pad+10)/(size+10)));
    colW=(canvas.w-2*pad+10)/columns;
    narrowDetails=colW-10<134;
    captionH=s.gridStyle==2?(narrowDetails?89.f:57.f):s.gridStyle?23.f:0.f;
    rowH=(colW-10)/1.5f+captionH+(s.gridStyle?17.f:14.f);
    gridMax=std::max(0.f,((m.count()+columns-1)/columns)*rowH+pad*2-canvas.h);
    image={};first=0;last=filmFirst=filmLast=-1;
}
void PhotoView::visibility(bool force) {
    if(m.index()<0)return;
    auto& l=layout;
    int focus=m.selectionEnd();
    if(force||lastIndex_!=focus||previousCount_!=m.count()||lastGrid_!=m.state.grid) {
        if(m.state.grid) {
            float y=float(focus/l.columns)*l.rowH;
            if(y<gridScroll_)gridScroll_=y;
            if(y+l.rowH+l.pad*2>gridScroll_+l.canvas.h)gridScroll_=y+l.rowH+l.pad*2-l.canvas.h;
        }
        if(l.film.valid()) {
            int columns=std::max(1,int((l.film.w-2*l.pad+8)/(l.tileW+8)));
            if(focus<stripStart_ || focus>=stripStart_+columns)
                stripStart_=std::max(0,focus-columns/2);
        }
    }
    gridScroll_=std::clamp(gridScroll_,0.f,l.gridMax);
    lastIndex_=focus;previousCount_=m.count();lastGrid_=m.state.grid;
}
void PhotoView::arrange() {
    auto& l=layout;
    bool changed=l.all!=g().bounds();
    auto oldFilm=l.film;
    l.arrange(g().bounds(),m,gridSize_);
    visibility(changed || l.film!=oldFilm);
    if(m.state.grid) {
        l.first=std::max(0,int((gridScroll_-l.pad)/l.rowH))*l.columns;
        l.last=std::min(m.count()-1,(int((gridScroll_+l.canvas.h)/l.rowH)+1)*l.columns-1);
    }
    if(l.film.valid()) {
        int columns=std::max(1,int((l.film.w-2*l.pad+8)/(l.tileW+8)));
        stripStart_=std::clamp(stripStart_,0,std::max(m.count()-columns,0));
        l.filmFirst=stripStart_;l.filmLast=std::min(m.count()-1,l.filmFirst+columns);
        if(!m.state.grid){l.first=l.filmFirst;l.last=l.filmLast;}
    }
    // Use a stable number of rows: a partial row entering or leaving the
    // viewport must not cancel and restart work at the far edge of prefetch.
    int margin=m.state.grid?std::clamp(l.columns*int(std::ceil(l.canvas.h/(2*l.rowH))),8,96):3;
    m.thumbnails(l.last<0?-1:l.first,l.last,margin,m.state.grid?l.filmFirst:-1,m.state.grid?l.filmLast:-1);
    updateImage();
}
Box Layout::region(Box normalized) const {
    if(!normalized.valid())return {};
    auto rect=projectRegion(normalized,photo.box);
    if(!photo.s)return rect;
    auto center=photo.point(rect.cx()-photo.box.cx(),rect.cy()-photo.box.cy());
    return {center.x-rect.w/2,center.y-rect.h/2,rect.w,rect.h};
}
void PhotoView::updateImage() {
    auto& l=layout;
    auto& s=m.state;
    auto project=[&](Box r,Aspect source)->Box{
        if(!source.valid() || s.grid || s.survey)return {};
        float w=float(source.w),h=float(source.h);
        if(s.zoom<=0) {r.y+=4;r.h-=10;r.x+=8;r.w-=16;}
        float dpi=scale_;
        float scale=s.zoom<=0? std::min({r.w/w,r.h/h,1.f/dpi}):s.zoom/dpi;
        auto snap=[dpi](float n){return std::round(n*dpi)/dpi;};
        w=snap(w*scale);h=snap(h*scale);
        auto origin=[](float c,float size,float imageSize,float focus){
            if(size>=imageSize)return c+(size-imageSize)/2;
            return std::clamp(c+size/2-focus*imageSize,c+size-imageSize,c);
        };
        float x=origin(r.x,r.w,w,s.cx),y=origin(r.y,r.h,h,s.cy);
        return {snap(x),snap(y),w,h};
    };
    l.image=project(l.viewport,m.canvasSize());
    l.photo={l.image,0};
    float angle=m.canvasAngle();
    if(drag_==Drag::Roi&&regionDrag_.grip.turning()&&sameRegionPhoto()){
        // Pin the crop centre and magnification throughout the gesture. Rotate
        // the image underneath, then fit all four image corners on release.
        auto initial=regionDrag_.initial,plane=regionDrag_.image;
        RegionFrame turn(plane,-angle);
        auto projected=turn.point((initial.cx()-.5f)*plane.w,(initial.cy()-.5f)*plane.h);
        auto anchor=projectRegion(initial,plane);
        plane.x+=anchor.cx()-projected.x;plane.y+=anchor.cy()-projected.y;
        l.photo={plane,-angle};
        l.image=l.photo.bounds();
    }else if(angle&&l.image.valid()){
        auto src=m.imageSize();
        auto bounds=RegionFrame({0,0,float(src.w),float(src.h)},angle).bounds();
        float w=l.image.w*src.w/bounds.w,h=l.image.h*src.h/bounds.h;
        l.photo={{l.image.cx()-w/2,l.image.cy()-h/2,w,h},-angle};
    }
    l.otherImage=m.split()?project(l.otherViewport,m.imageSize(true)):Box{};
}
void PhotoView::invalidateDevice(){
    hist_.reset();histFrame_=0;histWaiting_=false;
    idleTrim_={};
    gridTrim_=m.state.grid?Reclaim{Clock::now()+8s}:Reclaim{};
}
void PhotoView::reclaim(Graphics& device,bool keepThumbs){
    auto& work=keepThumbs?gridTrim_:idleTrim_;
    if(!work.started){
        // A jump or direction change can leave nearby photos behind distant
        // ones in the LRU. Touch cached neighbours, never decode or upload.
        if(!m.state.survey && m.selected()){
            for(int i=24;i>0;--i){
                device.warm(m.neighbor(i),false);
                device.warm(m.neighbor(-i),false);
            }
            device.warm(m.neighbor(0),false);
            device.warm(m.otherFrame,false);
            device.warm(m.frame,false);
        }
        m.images.trimIdle(keepThumbs);
    }
    work.started=device.trimIdle(keepThumbs);
    work.at=work.started?Clock::now()+20ms:Clock::time_point{};
}
void PhotoView::updateHistogram(bool wait) {
    auto grade=m.applied();
    auto frame=m.frame;
    if(!frame || !layout.sidebar.valid()) {
        histWaiting_=false;hist_.reset();histFrame_=0;
        if(g().pendingHistogram())g().collect(0);
        return;
    }
    bool local=m.state.selection.localHistogram&&m.canUseLocalHistogram();
    Box roi=local?m.state.roi:Box{};
    // Global statistics cover only real source pixels. Exclude the empty
    // corners of the canvas around a straightened full-image preview.
    auto map=m.projection(m.display(),true,false);
    if(local&&m.browsingRaw()){
        // A saved crop remains available while browsing the original. The
        // outline's screen bounds would include pixels outside a rotated crop.
        auto crop=m.viewableCrop();
        if(!m.state.cropPreview&&crop.angle==0)roi=crop.rect;
        else{map=m.projection(m.display());roi={};}
    }else if(local&&m.quickCrop()&&m.state.roiAngle){
        // Histogram and the straightened preview share the same output
        // rectangle and affine map, even during a drag before XMP is written.
        map=drag_==Drag::Roi?m.regionProjection():m.projection(m.display());
        roi={};
    }
    int step=1;
    if((drag_==Drag::Roi && local) || !m.settled()) {
        auto size=map.size({frame->w,frame->h});
        auto region=toPixels(roi,size.w,size.h);
        int edge=std::max(region.width(),region.height());
        step=std::max(1,edge/(g().software()?850:1600));
    }
    if(histProjection_!=map || histFrame_!=frame->serial || histArea_!=roi || histGrade_!=(grade?grade->serial:0) || histStep_!=step) {
        histProjection_=map;histFrame_=frame->serial;histGrade_=grade?grade->serial:0;histArea_=roi;histStep_=step;
        ++histRevision_;hist_.reset();
    }
    if(auto h=g().collect(histRevision_,wait))hist_=std::move(h);
    if(!hist_) {
        g().requestHistogram(*frame,roi,grade,histRevision_,step,map);
        if(wait)hist_=g().collect(histRevision_,true);
    }
    histWaiting_=!hist_.has_value();
}
void PhotoView::render(Graphics& graphics,bool sync) {
    gr_=&graphics;scale_=graphics.scale();
    hits_.clear();
    arrange();
    g().clear();
    if(m.state.survey)drawSurvey(true);
    if(m.otherFrame && layout.otherImage.valid())
        g().image(*m.otherFrame,layout.otherImage,layout.otherViewport,m.applied(true),monitor,m.projection(m.otherPhoto(),true));
    if(m.frame && layout.image.valid())
        g().image(*m.frame,layout.image,layout.viewport,m.applied(),monitor,m.projection(m.display(),true));
    updateHistogram(sync);
    g().begin();
    if(layout.bar.valid())header();
    if(!m.selected())empty();
    else if(m.state.survey)drawSurvey(false);
    else if(m.split())splitOverlay();
    else if(!m.state.grid&&!m.state.immersive)overlay();
    if(layout.filters.valid())filterBar();
    if(m.state.grid)filmstrip(true);
    if(layout.film.valid())filmstrip(false);
    if(layout.sidebar.valid())sidebar();
    if(layout.bottom.valid())footer();
    else if(!m.toast.empty()&&m.toastOpacity()>0){
        auto b=layout.all;
        Box message{b.cx()-std::min(300.f,b.w*.45f),b.h-52,std::min(600.f,b.w*.9f),32};
        g().fill(message,black,5,.8f*m.toastOpacity());
        g().text(m.toast,message,12,high,Align::Middle,false,m.toastOpacity());
    }
    dimSurroundings();drawInfo();
    if(ratioOpen())drawRatioMenu();
    else if(cropPopup_.menu==Command::GuideMenu)drawGuideMenu();
    if(m.state.help)drawHelp();
    if(menuOpen())drawMainMenu();
    else if(organizing()){
        drawOrganize();
        if(panel_.mode==Command::StackSettings&&hoverReady_)drawTip();
    }
    else if(folderPopup_){
        drawFolderMenu();
        if(hoverReady_ && m.toast.empty())drawTip();
    }
    else drawTip();
    g().end();
    g().present();
    m.shown(m.state.grid?bool(m.frame && find({Command::Select,m.index()})):bool(m.frame));
    if(!m.state.grid && !m.state.survey && !g().software() && m.frame) {
        g().warm(m.neighbor(1));
        g().warm(m.neighbor(-1));
    }
    auto now=Clock::now();
    idleTrim_={now+8s};
    // Scrolling keeps the contact sheet busy, but no full-size photo has
    // been used for eight seconds. Retire only those caches after Present.
    if(!m.state.grid)gridTrim_=idleTrim_;
    else if(gridTrim_.at!=Clock::time_point{} && now>=gridTrim_.at)reclaim(graphics,true);
}

namespace {
std::wstring folderName(const fs::path& path) {
    return path.has_filename()?path.filename().native():path.root_path().native();
}
}
void PhotoView::segmentedPair(Box r,Action a,Action b,std::wstring_view left,std::wstring_view right,
    bool activeL,bool activeR,bool enL,bool enR,std::wstring_view hintL,std::wstring_view hintR,
    Icon i,Icon j) {
    g().fill(r,black,5);
    float half=(r.w-5)/2;
    button({r.x+2,r.y+2,half,r.h-4},a,left,i,activeL,enL,hintL,accent,11.5f,true);
    button({r.x+3+half,r.y+2,half,r.h-4},b,right,j,activeR,enR,hintR,accent,11.5f,true);
}
void PhotoView::header() {
    auto r=layout.bar;
    r.h=layout.titleH;
    auto& s=m.state;
    bool ready=m.count()>0;
    bool compact=r.w<1340, narrow=r.w<1210;
    g().fill(layout.bar,top);g().line(0,layout.bar.h-.5f,r.w,layout.bar.h-.5f,border);
    float y=(r.h-26)/2;
    bool stacked=layout.bar.h>r.h;
    float x=8;
    if(stacked || r.w>=1060){
        icon(Icon::Logo,x+9,r.cy(),19,accent);
        if(!narrow)g().text(L"Alpha RAW Viewer",{x+25,0,138,r.h},14,high,Align::Left,true);
        x+=narrow?26.f:166.f;
    }
    button({x,y,29,26},{Command::Menu},L"",Icon::Menu,menuOpen(),true,L"主菜单   F10");x+=34;
    if(r.w>=1450) {
        auto current=m.primary();
        auto camera=current?current->meta.cameraBadge():L"RAW";
        g().fill({x,r.cy()-9,78,18},0x191f27,4);
        g().text(camera.empty()?L"JPEG":camera,{x,0,78,r.h},10,mid,Align::Middle,true);x+=86;
    }
    float end=r.w;
    if(!fullscreen) {
        for(int i=0;i<3;i++){
            Icon symbol=i==0?Icon::Close:i==1?maximized?Icon::Restore:Icon::Maximize:Icon::Minimize;
            Action a{i==0?Command::Close:i==1?Command::Maximize:Command::Minimize};
            Box area{end-46,0,46,r.h-1};hit(area,a,i==1?(maximized?L"向下还原":L"最大化"):i?L"最小化":L"关闭");
            if(hot(a))g().fill(area,i?hover:0xc42b32);
            icon(symbol,area.cx(),area.cy(),15,high);end-=46;
        }
        end-=8;
    }else end-=10;
    end-=28;button({end,y,28,26},{Command::Help},L"",Icon::Help,s.help,true,L"快捷键与操作   F1   ·   " ALPHA_VERSION);
    end-=32;button({end,y,28,26},{Command::Sidebar},L"",Icon::Info,layout.sidebar.valid(),true,s.classic?L"信息面板   F8 / Tab":L"信息面板   I");
    if(r.w>=955){end-=32;button({end,y,28,26},{Command::Strip},L"",Icon::Strip,layout.film.valid(),ready&&(s.classic||!s.grid),s.classic?L"胶片带   F6":L"胶片带   B");}
    float lockWidth=compact?30.f:76.f;
    end-=lockWidth+4;button({end,y,lockWidth,26},{Command::Lock},compact?L"":s.locked?L"已锁定":L"防误标",
        s.locked?Icon::Lock:Icon::Unlock,s.locked,true,s.classic?L"防误标   Ctrl+Alt+L":L"防误标   L",amber);
    end-=10;
    bool toolIcons=!compact||stacked;
    float toolsW=toolIcons?119.f:66.f;
    float focusW=compact?31.f:62.f;
    // Reserve room for the view controls before sizing the folder selector.
    // Its width never changes with the name or the number of recent folders.
    float room=end-x-5-32-(narrow?0:32)-39;
    float fileW=85,previewW=145,zoomW=91,gap=8;
    constexpr float sourceGap=6,zoomGap=10;
    float viewsW=99;
    auto width=[&](){return viewsW+fileW+previewW+zoomW+toolsW+focusW+3*gap+sourceGap+zoomGap;};
    float available=stacked?r.w-layout.pad*2:room;
    if(available-width()-(s.classic?32:0)<(stacked?0:104)){
        fileW=75;previewW=129;zoomW=81;gap=6;
    }
    if(s.classic && available-width()-32>=(stacked?0:82))viewsW+=32;
    float folderW=std::min(200.f,std::floor(room-(stacked?0:width())));
    auto folder=m.currentFolder();
    bool library=m.source==Source::Library;
    auto label=library?L"全盘 RAW":folder.empty()?L"最近打开":folderName(folder);
    Box field{x,y,folderW,26};
    bool nested=m.browse.includeSubfolders&&!library;
    hit(field,{Command::FolderMenu},folder.empty()?L"切换最近打开的文件夹":
        nested?folder.native()+L"   ·   包含子文件夹":folder.native());
    bool expanded=folderPopup_.has_value();
    g().fill(field,expanded||nested?active:hot({Command::FolderMenu})?hover:control,4);
    if(expanded||nested)g().stroke(inset(field,.5f),accent,1,4,.55f);
    float textX=folderW>=102?26.f:8.f;
    if(folderW>=102)icon(library?Icon::Disk:Icon::Folder,x+13,r.cy(),15,accent);
    g().text(label,{x+textX,y,folderW-textX-21,26},12,nested?accent:high,Align::Left,true);
    icon(expanded?Icon::Up:Icon::Down,x+folderW-11,r.cy(),14,expanded?accent:mid);
    x+=folderW+5;
    button({x,y,29,26},{Command::OpenFolder},L"",Icon::OpenFolder,false,true,L"打开文件夹   Ctrl+O");x+=32;
    if(!narrow) {button({x,y,29,26},{Command::OpenFile},L"",Icon::Photo,false,true,L"打开照片   Ctrl+Shift+O");x+=32;}
    auto cmd=m.scanning?Command::Stop:Command::Refresh;
    button({x,y,29,26},{cmd},L"",m.scanning?Icon::Close:Icon::Refresh,false,
        m.scanning||!m.browse.location.empty()||library,m.scanning?L"停止扫描":L"重新扫描   F5");
    x+=39;
    if(stacked){
        x=layout.pad;end=r.w-layout.pad;y=r.h+1;
    }
    float groupW=width();
    x=std::clamp(std::round((r.w-groupW)/2),x,std::max(x,end-groupW));
    g().fill({x,y,viewsW,26},black,5);
    button({x+2,y+2,31,22},{Command::Grid},L"",Icon::Grid,s.grid,m.total()>0,
        L"网格视图   G   ·   Ctrl + 滚轮调整缩略图",accent,12,true);
    button({x+34,y+2,31,22},{Command::Single},L"",Icon::Single,!s.grid&&!s.survey&&!m.split(),ready,
        L"单张视图   E   ·   查看当前照片",accent,12,true);
    button({x+66,y+2,31,22},{Command::SideBySide},L"",Icon::Split,m.split(),m.count()>=2,
        m.count()<2?L"对比视图   C   ·   至少需要两张照片":L"对比视图   C   ·   先 Ctrl 单击选中两张照片",accent,12,true);
    if(viewsW>99)button({x+98,y+2,31,22},{Command::Survey},L"",Icon::Survey,s.survey,m.pickedCount()>1,
        s.classic?L"筛选视图   N   ·   并排查看多张所选照片":L"筛选视图   ·   并排查看多张所选照片",accent,12,true);
    x+=viewsW+gap;
    auto pair=[&](float w,float after,Action a,Action b,std::wstring_view left,std::wstring_view right,bool activeL,bool activeR,
        bool enL,bool enR,std::wstring_view hintL,std::wstring_view hintR,Icon i=Icon::None,Icon j=Icon::None){
        segmentedPair({x,y,w,26},a,b,left,right,activeL,activeR,enL,enR,hintL,hintR,i,j);
        x+=w+after;
    };
    bool fromRAW=m.raw()&&!m.pairedView(),single=ready&&!s.grid&&!s.survey;
    pair(fileW,sourceGap,{Command::Raw},{Command::Jpeg},L"RAW",L"JPG",fromRAW,ready&&!fromRAW,
        m.raw(),(!m.split()&&m.hasPair())||(!m.raw()&&ready),
        m.hasPair()?(s.classic?L"查看 RAW   ·   Shift+空格切换同拍文件":L"查看 RAW   ·   空格切换同拍文件"):m.raw()?L"当前文件为 RAW":L"请打开 RAW 照片",
        m.split()&&m.hasPair()?L"按 E 返回单张后可切换同拍 JPEG":m.hasPair()?(s.classic?L"查看同拍 JPEG   ·   Shift+空格切换同拍文件":L"查看同拍 JPEG   ·   空格切换同拍文件"):ready&&!m.raw()?L"当前为独立 JPEG":L"没有同拍 JPEG");
    auto disabled=m.pairedView()?L"当前显示同拍 JPEG，预览模式仅适用于 RAW。":
        ready?L"当前是独立 JPEG，预览模式仅适用于 RAW。":L"打开 RAW 照片后可切换预览模式。";
    bool rawOnly=fromRAW && m.primary()->meta.rawPreviewOnly;
    pair(previewW,zoomGap,{Command::Embedded},{Command::Develop},rawOnly?L"快速预览":L"机内预览",L"RAW预览",fromRAW&&(s.grid||!m.developing()),
         !s.grid&&m.developing(),fromRAW,fromRAW,
         !fromRAW?disabled:rawOnly?L"机内预览过小或不可用，使用缩小的 RAW 画面。":
         s.grid?L"单张和网格优先使用相机保存的预览。":
         extendedFormat(m.primary()->meta.format)?L"快速显示相机保存在 RAW 内的预览，保留拍摄风格。":
         L"快速显示 RAW 内的相机 JPEG，保留拍摄风格。",
         !fromRAW?disabled:s.grid?L"在单张视图生成 RAW预览，缩略图保持原样。":L"软件解析传感器数据，色彩可能与机内不同。");
    const float separator=x-zoomGap/2+.5f;
    g().line(separator,y+5,separator,y+21,border);
    pair(zoomW,gap,{Command::Fit},{Command::Actual},L"适应",L"100%",s.zoom==0&&ready,s.zoom==1,single,single,L"适应窗口   单击鼠标中键",L"原始像素   Z");
    if(s.grid){
        toggleSwitch({x,y,toolsW+gap+focusW,26},{Command::GridDetails},L"详细参数",s.gridStyle==2,true,
            s.classic?L"显示拍摄日期、时间、快门、光圈和 ISO   ·   J 轮换网格样式":
                      L"显示拍摄日期、时间、快门、光圈和 ISO");
        return;
    }
    pair(toolsW,gap,{Command::Area},{Command::Hand},L"裁切",L"浏览",!s.hand&&!m.split(),s.hand||m.split(),
        single&&!m.split(),single,m.split()?L"按 E 返回单张后可裁切":
        !fromRAW?L"JPEG 仅支持临时框选，不写入 XMP":L"裁切   R   ·   拖动圆柄旋转，双击归零。松手写入 XMP，Q 临时框选",
        m.split()?L"浏览   ·   两张照片同步平移和缩放":L"浏览   H   ·   拖动平移，滚轮缩放，裁切框只读",
        toolIcons?Icon::Crop:Icon::None,toolIcons?Icon::Move:Icon::None);
    button({x,y,focusW,26},{Command::Focus},compact?L"":L"AF",Icon::Focus,s.focus&&m.focus().has_value(),
        m.raw()&&single&&m.focus().has_value(),m.focus()?(s.classic?L"显示对焦框   Shift+J   ·   J 查看焦点或返回":L"显示对焦框   F   ·   J 查看焦点或返回"):L"照片没有可验证的对焦位置",green);
}
void PhotoView::drawFolderMenu() {
    auto anchor=find({Command::FolderMenu});
    if(!anchor){dismissFolderMenu();return;}
    auto& popup=*folderPopup_;
    int count=int(popup.folders.size());
    float w=std::min(366.f,layout.all.w-16);
    float x=std::min(anchor->box.x,layout.all.w-w-8),y=anchor->box.y+anchor->box.h+5;
    constexpr float optionH=42;
    float rowH=std::min(44.f,std::floor((layout.all.h-y-84-optionH)/std::max(1,count)));
    float listH=count?count*rowH:42;
    Box b{x,y,w,76+optionH+listH};
    popup.bounds=b;
    hit(b,{},L"",false);
    popupSurface(b);
    Box toggle{x+10,y+9,w-20,28};
    toggleSwitch(toggle,{Command::Subfolders},L"包含子文件夹",m.browse.recursive(),m.canToggleSubfolders(),
        m.source==Source::Library?L"全盘搜索始终包含子文件夹":m.browse.location.empty()?L"请先打开文件夹":
        L"同时浏览当前文件夹及其下级目录。打开其他文件夹时默认关闭。",Align::Left);
    if(popup.focus==0)g().stroke(inset(toggle,.5f),blue,1,4);
    y+=optionH;
    g().text(L"最近打开的文件夹",{x+15,y+2,w-30,30},12,mid,Align::Left,true);
    auto current=m.currentFolder();
    auto row=[&](Box r,int i,Action a,bool selected,std::wstring_view tip){
        hit(r,a,tip);
        bool over=popup.focus<0 && hot(a);
        if(selected||over)g().fill(r,selected?active:hover,4);
        if(popup.focus==i)g().stroke(inset(r,.5f),blue,1,4);
        return selected?accent:over||popup.focus==i?high:mid;
    };
    if(!count)g().text(L"还没有打开过照片文件夹",{x+15,y+32,w-30,listH},12,mid);
    for(int i=0;i<count;++i){
        const auto& entry=popup.folders[i];
        bool selected=samePath(current,entry.path);
        Box r{x+6,y+32+i*rowH,w-12,rowH-2};
        Ink tint=row(r,i+1,{Command::Recent,i},selected,entry.path.native());
        icon(Icon::Folder,r.x+16,r.cy(),15,tint);
        if(selected)icon(Icon::Check,r.x+r.w-16,r.cy(),15,accent);
        auto parent=entry.path.parent_path();
        bool twoLines=r.h>=36 && parent!=entry.path;
        float nameW=twoLines||parent==entry.path?r.w-62:std::floor(r.w*.44f);
        g().text(folderName(entry.path),{r.x+32,r.y+(twoLines?2:0),nameW,twoLines?20.f:r.h},
            12.5f,selected?accent:high,Align::Left,true);
        if(parent!=entry.path){
            Box pathBox=twoLines?Box{r.x+32,r.y+20,r.w-62,r.h-21}:
                Box{r.x+40+nameW,r.y,r.w-70-nameW,r.h};
            g().text(parent.native(),pathBox,11.5f,mid,Align::Left,false,1,false,true);
        }
    }
    float foot=y+listH+35;
    g().line(x+12,foot,x+w-12,foot,border);
    Box other{x+6,foot+5,w-12,30};
    auto tint=row(other,count+1,{Command::OpenFolder},false,L"打开文件夹   Ctrl+O");
    icon(Icon::OpenFolder,other.x+16,other.cy(),15,tint);
    g().text(count?L"打开其他文件夹…":L"打开文件夹…",{other.x+32,other.y,w-122,other.h},12,high);
    g().text(L"Ctrl+O",{other.x+other.w-78,other.y,66,other.h},11.5f,mid,Align::Right);
}
void PhotoView::empty() {
    auto r=layout.canvas;
    bool filtered=m.filter.active()&&m.count()==0;
    float width=std::min(466.f,r.w-48);
    bool recent=!m.recentFolders().empty()&&r.h>385;
    float height=std::min(r.h-28,filtered?173.f:recent?348.f:298.f);
    Box card{std::round(r.cx()-width/2),std::round(r.cy()-height/2),width,height};
    g().fill(card,0x101318,10);
    g().stroke(inset(card,.5f),border,1,10);
    float x=card.x+25,y=card.y+20,w=width-50;
    auto status=filtered?L"没有符合条件的照片":m.scanning?L"正在查找照片":
        !m.warning.empty()?L"未能打开照片":m.interrupted?L"扫描已停止":
        !m.browse.location.empty()||m.source==Source::Library?L"没有找到可浏览的照片":nullptr;
    icon(filtered?Icon::Search:Icon::Logo,x+12,y+15,26,accent);
    constexpr std::wstring_view welcome=L"打开照片，开始选片";
    Box title{x+35,y-2,w-35,34};
    if(!status&&title.w>=welcome.size()*19.f+12+versionWidth){
        title.w-=versionWidth+12;
        drawVersion(g(),x+w-versionWidth,title.cy(),w<340);
    }
    g().text(status?status:welcome,title,19,high,Align::Left,true);
    y+=39;
    auto detail=filtered?L"试试其他关键词，或清除当前筛选条件。":m.scanning?L"边扫描边显示，可随时停止。":
        m.source==Source::Library?L"全盘索引收录支持的 RAW 和 DNG 照片。":
        m.canToggleSubfolders()&&!m.interrupted&&!m.browse.includeSubfolders?
            L"可在顶栏的文件夹菜单中开启「包含子文件夹」。":L"多品牌自动识别   ·   RAW + JPEG   ·   原片只读";
    g().text(m.warning.empty()?detail:m.warning,{x,y,w,24},12,mid);y+=38;
    if(filtered){
        button({x,y,w,36},{Command::ResetFilter},L"清除筛选",Icon::None,true,true);return;
    }
    constexpr float gap=8;
    const float openWidth=(w-gap)/2;
    auto openButton=[&](float left,Command id,std::wstring_view label,Icon glyph){
        Box box{left,y,openWidth,39};
        bool primary=id==Command::OpenFolder;
        // Center the label on the whole button, independent of the leading icon.
        button(box,{id},label,Icon::None,primary,true,{},accent,13);
        icon(glyph,left+13,box.cy(),14,primary?accent:hot({id})?high:mid);
    };
    openButton(x,Command::OpenFolder,L"打开文件夹",Icon::Folder);
    openButton(x+openWidth+gap,Command::OpenFile,L"打开文件",Icon::Photo);
    y+=47;
    button({x,y,w,36},{m.scanning?Command::Stop:Command::Library},
        m.scanning?L"停止扫描":L"搜索所有本地磁盘的 RAW",m.scanning?Icon::Close:Icon::Disk,false,true,L"查找 ARW、NEF、CR3、RAF、RW2、DNG 等 RAW，跳过独立 JPEG");
    y+=47;
    if(recent) {
        const auto& path=m.recentFolders().front().path;
        button({x,y,w,33},{Command::Recent},L"最近打开     "+folderName(path),Icon::Folder,false,true,path.native(),accent,12,true);
        y+=43;
    }
    if(y+66<card.y+card.h){
        g().stroke({x,y,w,34},border,1,5);
        g().text(L"拖放 RAW、JPEG 或文件夹到窗口",{x,y,w,34},12,mid,Align::Middle);
        g().text(L"P / X   选片       1–5   评分       J   查看焦点       F1   快捷键",{x,y+45,w,24},11,low,Align::Middle);
    }
}
Box PhotoView::focusFrame(bool other) const {
    auto focus=m.focus(other);
    auto im=other?layout.otherImage:layout.image;
    if(!m.state.focus || !im.valid() || !focus)return {};
    float cx=im.x+focus->cx()*im.w,cy=im.y+focus->cy()*im.h;
    if(!focus->valid())return {cx-11,cy-11,22,22};
    auto f=projectRegion(*focus,im);
    return f.w<10 || f.h<10?Box{cx-6,cy-6,12,12}:f;
}
void PhotoView::drawFocus(Box f,Box r,const PhotoPtr& photo) {
    if(f.valid()) {
        auto cx=f.cx(),cy=f.cy();
        g().stroke(f,black,3.5f,1,.8f);g().stroke(f,green,1.6f,1);
        for(float d:{-1.f,1.f}){
            g().line(cx+d,cy,cx+d*8,cy,black,3.5f);
            g().line(cx,cy+d,cx,cy+d*8,black,3.5f);
            g().line(cx+d*1.5f,cy,cx+d*7.5f,cy,green,1.5f);
            g().line(cx,cy+d*1.5f,cx,cy+d*7.5f,green,1.5f);
        }
        if(f.y+f.h>r.y&&f.y<r.y+r.h&&f.x+f.w>r.x&&f.x<r.x+r.w&&r.w>=48){
            auto tag=photo->meta.focus.modeName();
            float x=std::clamp(f.x,r.x+3.f,r.x+r.w-45);
            auto selection=layout.region(m.state.roi);
            for(Box spot:std::array<Box,5>{{{x,f.y-21,41,18},{x,f.y+f.h+4,41,18},
                    {f.x+f.w+4,f.y+3,41,18},{f.x-45,f.y+3,41,18},{x+4,f.y+4,41,18}}}){
                if(spot.y<r.y+2||spot.y+20>r.y+r.h||spot.x<r.x+2||spot.x+43>r.x+r.w)continue;
                if(selection.valid()){
                    bool inside=inset(selection,5).contains(spot.x,spot.y)&&inset(selection,5).contains(spot.x+41,spot.y+18);
                    if(!inside&&selection.contains(cx,cy))continue;
                    if(!inside&&spot.x+46>selection.x&&spot.x<selection.x+selection.w+5&&
                       spot.y+23>selection.y&&spot.y<selection.y+selection.h+5)continue;
                }
                g().fill(spot,0x051911,3,.94f);g().text(tag,spot,10,green,Align::Middle,true);break;
            }
        }
    }
}
void PhotoView::splitOverlay() {
    auto bar=layout.tools;
    if(!bar.valid()){
        g().stroke(inset(layout.viewport,.8f),blue,1.6f);return;
    }
    g().fill(bar,0x0e1116);
    g().line(bar.cx(),layout.canvas.y,bar.cx(),layout.filters.y,border,2);
    for(bool other:{true,false}){
        auto r=other?layout.otherViewport:layout.viewport;
        bool left=r.x<bar.cx();
        auto p=other?m.otherPhoto():m.primary();
        auto& picture=other?m.otherFrame:m.frame;
        auto& error=other?m.otherIssue:m.issue;
        auto mark=m.marks.get(*p);
        Box label{r.x+(left?8.f:54.f),bar.y+5,r.w-62,26};
        if(other)hit(label,{Command::SwitchSide},m.state.classic?L"单击切换到此照片，另一张保持固定":L"切换到此照片，另一张保持固定   Tab");
        float x=label.x,end=x+label.w;
        g().fill({x,bar.y+7,24,22},other?control:active,4);
        g().text(left?L"X":L"Y",{x,bar.y+7,24,22},13,other?mid:accent,Align::Middle,true);
        x+=31;
        if(mark.color){g().circle(end-6,bar.cy(),4,labels[mark.color]);end-=17;}
        if(mark.flag){
            icon(mark.flag>0?Icon::Check:Icon::Close,end-7,bar.cy(),15,mark.flag>0?green:red);
            end-=18;
        }
        if(mark.stars){
            icon(Icon::Star,end-9,bar.cy(),12,amber,1,true);
            g().text(std::to_wstring(mark.stars),{end-25,bar.y,10,bar.h},11,amber,Align::Middle,true);end-=29;
        }
        if(end-x>215 && picture) {
            bool generating=m.developing(p) &&
                picture->quality!=Quality::Develop && error.empty();
            auto source=generating?L"生成 RAW预览…":m.state.compare?L"原始对比":previewSource(*picture,p->meta.raw);
            g().text(source,{end-108,bar.y,104,bar.h},10.8f,mid,Align::Right);
            end-=116;
        }
        if(end-x>138){
            g().text(other?L"固定":L"当前",{x,bar.y,34,bar.h},11,other?mid:accent,Align::Left,true);
            x+=34;
        }
        g().text(p->path.filename().native(),{x,bar.y,end-x-2,bar.h},12,other?mid:high,Align::Left,!other);
        g().clip(r);
        if(picture)drawFocus(focusFrame(other),r,p);
        if(!error.empty() || !picture){
            Box msg{r.x+12,picture?r.y+8:r.cy()-16,r.w-24,32};
            if(picture)g().fill(msg,black,4,.85f);
            g().text(error.empty()?L"正在载入…":error,msg,12,error.empty()?mid:amber,Align::Middle);
        }
        if(!other)g().stroke(inset(r,.8f),blue,1.6f);
        g().unclip();
    }
    button({bar.cx()-44,bar.y+6,32,24},{Command::SwapSides},L"",Icon::Flip,false,true,m.state.classic?L"交换左右照片   ↓":L"交换左右照片   S");
    button({bar.cx()-8,bar.y+6,52,24},{Command::Promote},L"Y → X",Icon::None,false,true,
        L"将右图设为左图，继续与下一张对比   ↑",accent,11.5f);
}
void PhotoView::overlay() {
    auto& l=layout;auto& s=m.state;auto r=l.canvas;
    if(l.tools.valid())regionControls();
    g().clip(r);
    if(l.image.valid()){
        auto f=focusFrame();
        if(auto outline=m.cropOutline()){
            // In Browse the camera and crop overlays are independent of all
            // editing, and share the displayed image's pan and zoom.
            auto pixel=[&](Box p){return Vec{l.image.x+p.x*l.image.w,l.image.y+p.y*l.image.h};};
            g().clip(l.image);
            auto a=pixel(outline->back());
            for(auto p:*outline){
                auto b=pixel(p);
                g().line(a.x,a.y,b.x,b.y,black,2.6f,.76f);
                g().dashedLine(a,b,0xe8f1ff,1.35f,.97f);
                a=b;
            }
            g().unclip();
        }
        if(s.roi.valid())drawRegion(f);
        drawFocus(f,r,m.primary());
    }else{
        g().text(m.issue.empty()?L"正在载入…":m.issue,{12,r.cy()-16,r.w-24,32},14,m.issue.empty()?mid:red,Align::Middle);
    }
    // Never place a previous/next button over an editable selection.
    RegionFrame frame(l.region(s.roi),0);
    auto region=frame.bounds(),handle=frame.handle(l.canvas);
    for(int d:{-1,1}) if(m.has(m.index()+d)){
        Box nav{d<0?9.f:r.w-37,r.cy()-25,28,50};
        if(m.quickCrop()&&((handle.valid()&&inset(nav,-12).contains(handle.cx(),handle.cy()))||
            (l.angleTag.valid()&&inset(nav,-27).contains(l.angleTag.cx(),l.angleTag.cy()))))continue;
        if(region.valid() && !s.hand && nav.x<region.x+region.w+8 && nav.x+nav.w>region.x-8 &&
           nav.y<region.y+region.h+8 && nav.y+nav.h>region.y-8)continue;
        Action a{d<0?Command::Prev:Command::Next};
        hit(nav,a,d<0?L"上一张   ←":L"下一张   →");
        bool over=hot(a);
        g().fill(nav,top,6,over?.94f:.28f);
        icon(d<0?Icon::Left:Icon::Right,nav.cx(),nav.cy(),18,high,over?.92f:.37f);
    }
    g().unclip();
}
} // namespace c2
