#include "ui.hpp"

namespace c2 {
using namespace theme;
void PhotoView::tile(int pos,Box r,bool grid) {
    auto item=m.item(pos);
    if(!item)return;
    auto p=item->photo;
    auto mark=m.marks.get(*p);
    auto thumbnail=m.thumb(pos);
    float captionH=grid?layout.captionH:0.f;
    auto box=intersection({r.x,r.y,r.w,r.h+captionH},grid?layout.canvas:layout.film);
    if(!box.valid())return;
    Action a{Command::Select,pos};
    auto tip=p->path.filename().native();
    const bool details=grid&&m.state.gridStyle==2;
    auto& ex=p->meta;
    bool timed=details&&ex.captureTimeMs()>=0;
    if(details)tip+=timed?L"   ·   "+ex.when.substr(0,19):L"   ·   无拍摄时间";
    tip+=L"   ·   Shift 连选   ·   Ctrl 增减   ·   右键整理";
    hit(box,a,tip);
    bool over=hot(a),selected=m.index()==pos&&!m.deselected();
    auto color=mark.color ? labels[mark.color]:border;
    auto stack=m.stack(pos);
    bool picked=m.picked(pos);
    bool extras=!grid||m.state.gridStyle!=0;
    if(picked){
        Box cell{r.x-3,r.y-3,r.w+6,r.h+captionH+6};
        g().fill(cell,selected?0x395475:0x1c304a,4);
    }
    if(stack && stack->collapsed){
        for(int d:{4,2}){
            Box layer{r.x+float(d),r.y+float(d),r.w,r.h};
            g().fill(layer,control,3);g().stroke(layer,0x536581,1,3);
        }
    }
    g().fill(r,control,3);
    if(thumbnail) {
        Box draw=inset(r,1);
        auto map=m.projection(p);
        float ratio=float(map.size({thumbnail->w,thumbnail->h}).value());
        if(draw.h*ratio<draw.w){draw.x+=(draw.w-draw.h*ratio)/2;draw.w=draw.h*ratio;}
        else {draw.y+=(draw.h-draw.w/ratio)/2;draw.h=draw.w/ratio;}
        g().thumb(*thumbnail,draw,mark.flag<0?.44f:1.f,map);
    }else icon(Icon::Photo,r.cx(),r.cy(),18,low);
    if(over)g().fill(r,high,3,.055f);
    bool paired=m.split() && (selected || m.otherIndex()==pos);
    auto no=paired?std::wstring(selected==m.activeLeft()?L"X":L"Y"):std::to_wstring(pos+1);
    float nw=std::max(18.f,9+6.5f*no.size());
    if(extras){
        g().fill({r.x+5,r.y+6,nw,16},paired?(selected?accent:high):black,3,paired?1.f:.8f);
        g().text(no,{r.x+5,r.y+6,nw,16},paired?11.f:10.f,paired?black:high,Align::Middle,true);
    }
    float right=r.x+r.w-5;
    if(extras&&mark.flag) {
        right-=18;
        g().fill({right,r.y+6,18,16},black,3,.85f);
        icon(mark.flag>0?Icon::Check:Icon::Close,right+9,r.y+14,13,mark.flag>0?green:red);
        right-=3;
    }
    if(extras&&!item->companion.empty() && right-29>r.x+nw+6) {
        g().fill({right-29,r.y+6,29,16},black,3,.8f);
        g().text(L"JPG",{right-29,r.y+6,29,16},9.5f,high,Align::Middle,true);
    }
    if(!grid)g().fill({r.x+1,r.y+r.h-19,r.w-2,18},black,0,.83f);
    auto name=grid?p->path.filename().native():p->path.stem().native();
    if(!grid && name.size()>5) name=name.substr(name.size()-5);
    float stars=mark.stars*(grid?12.f:10.f);
    float y=grid?r.y+r.h+12:r.y+r.h-10;
    if(extras)g().text(name,{r.x+5,y-9,r.w-stars-12,18},grid?11.7f:10.2f,selected?high:0xc8cfdb,Align::Left,selected);
    if(details){
        Box row{r.x+5,y+10,r.w-10,16};
        auto exposure=ex.shutterText()+L"   "+ex.apertureText();
        auto iso=L"ISO "+ex.isoText();
        if(layout.narrowDetails){
            if(timed)g().text(ex.when.substr(0,10),row,11,mid);
            row.y+=16;
            g().text(timed?ex.when.substr(11,8):L"无拍摄时间",row,11.5f,timed?high:mid);
            row.y+=16;g().text(exposure,row,10.5f,mid);
            row.y+=16;g().text(iso,row,10.5f,mid);
        }else{
            g().text(timed?ex.when.substr(0,19):L"无拍摄时间",row,11.5f,timed?high:mid);
            row.y+=16;g().text(exposure+L"   "+iso,row,10.5f,mid);
        }
    }
    if(extras)for(int i=0;i<mark.stars;i++)
        icon(Icon::Star,r.x+r.w-10-i*(grid?12.f:10.f),y,grid?12.f:10.f,amber,1,true);
    g().stroke(r,selected?0xe7f1ff:paired?high:over?mid:border,selected?1.6f:1.f,3);
    if(selected)g().stroke(inset(r,-2),blue,1.3f,4);
    if(stack){
        struct Badge {Ink fill,edge;};
        // Alternate lightness within the theme. Hue remains a photo label.
        static constexpr Badge palette[]={{0x122036,0x7093c2},{0x354e72,accent}};
        auto tint=palette[stack->badgeOrder%std::size(palette)];
        auto label=std::to_wstring(stack->members.size());
        float w=29+6.5f*label.size();
        Box badge{r.x+5,r.y+r.h-(grid?27.f:43.f),w,21};
        Action toggle{Command::StackToggle,pos};
        hit(intersection(badge,box),toggle,std::format(L"{}整组 · {} 张{}",
            stack->collapsed?L"展开":L"折叠",stack->members.size(),m.cover(pos)?L" · 封面":L""));
        g().fill(badge,tint.fill,4,.97f);
        if(hot(toggle))g().fill(badge,tint.edge,4,.2f);
        g().stroke(inset(badge,.75f),tint.edge,m.cover(pos)?1.5f:1.f,4,m.cover(pos)?1.f:.65f);
        icon(stack->collapsed?Icon::Right:Icon::Down,badge.x+10,badge.cy(),13,tint.edge);
        g().text(label,{badge.x+17,badge.y,w-20,badge.h},11,high,Align::Middle,true);
    }
    if(picked&&!paired){
        g().stroke(inset(r,2),selected?high:accent,selected?1.8f:1.4f,3);
        g().fill({r.x+5,r.y+6,nw,16},selected?high:accent,3);
        if(selected)g().text(L"主",{r.x+5,r.y+6,nw,16},10.5f,black,Align::Middle,true);
        else icon(Icon::Check,r.x+5+nw/2,r.y+14,13,black);
    }
    if(m.ratingProblem(pos)){
        float dotY=r.y+r.h-(grid?15.f:32.f);
        g().circle(r.x+r.w-12,dotY,5,black);
        g().circle(r.x+r.w-12,dotY,3.5f,red);
    }
    if(extras&&mark.color) {
        g().fill({r.x+3,r.y+2,r.w-6,4},black,1,.6f);
        g().fill({r.x+3,r.y+2.5f,r.w-6,3},color,1);
    }
}
void PhotoView::filmstrip(bool grid) {
    auto& l=layout;
    auto area=grid?l.canvas:l.film;
    int first=grid?l.first:l.filmFirst,last=grid?l.last:l.filmLast;
    if(first<0)return;
    if(!grid)g().fill(area,0x101217);
    g().clip(area);
    for(int i=first;i<=last;i++) {
        Box r=grid? Box{l.pad+(i%l.columns)*l.colW,l.canvas.y+l.pad+(i/l.columns)*l.rowH-gridScroll_,l.colW-10,(l.colW-10)/1.5f}:
            Box{l.pad+(i-first)*(l.tileW+8),l.film.cy()-l.tileH/2,l.tileW,l.tileH};
        tile(i,r,grid);
    }
    if(grid && l.gridMax>0) {
        float size=std::max(30.f,area.h*area.h/(area.h+l.gridMax));
        l.gridBar={area.w-10,area.y+(area.h-size)*gridScroll_/l.gridMax,10,size};
        g().fill(inset(l.gridBar,2,0),drag_==Drag::GridScroll?accent:low,3,.8f);
    }
    g().unclip();
}
void PhotoView::filterBar() {
    auto r=layout.filters;
    auto& f=m.filter;
    g().fill(r,top);
    g().line(0,r.y+.5f,r.w,r.y+.5f,border);
    g().line(0,r.y+r.h-.5f,r.w,r.y+r.h-.5f,border);
    bool wrapped=r.h>40;
    if(wrapped)r.h/=2;
    bool compactSize=r.w<970, tiny=r.w<770, tight=r.w<570;
    float x=layout.pad,y=r.cy()-11.5f;
    float tw=tight?74.f:tiny?(r.w<640?87.f:112.f):compactSize?142.f:std::clamp(r.w*.184f,170.f,292.f);
    if(wrapped)tw=r.w-2*layout.pad-167;
    bool editing=m.state.searching;
    Box search{x,y,tw,23};
    hit(search,{Command::Search},L"文件名、镜头、目录或拍摄信息   Ctrl+F");
    g().fill(search,black,4);
    g().stroke(inset(search,.5f),editing?blue:border,1,4);
    icon(Icon::Search,x+12,r.cy(),13,editing?accent:mid);
    auto input=Box{x+23,y,tw-(f.query.empty()?28:46),23};
    if(editing)g().editText(searchInput_,input,11.5f,high,accent,0x294d7c,caret_,selectAll_);
    else if(f.query.empty())g().text(tiny?L"搜索":L"文件名 / 镜头…",input,11.5f,low);
    else g().text(searchInput_.empty()?f.query:searchInput_,input,11.5f,high);
    if(!f.query.empty()){
        button({x+tw-22,y+1,21,21},{Command::ClearSearch},L"",Icon::Close,false,true,L"清除搜索",accent,11,true);
    }
    x+=tw+9;
    auto cell=[&](float w,Action a,std::wstring_view text,bool enabled,bool selected,Ink tint=accent,std::wstring_view tip={}){
        button({x,y,w,23},a,text,Icon::None,selected,enabled,tip,tint,11.3f,true);
        x+=w+2;
    };
    bool raw=m.source!=Source::Jpeg;
    cell(tiny?36.f:43.f,{Command::ResetFilter},L"全部",true,!f.active(),accent,L"重置全部筛选条件");
    if(raw) {
        for(const auto& opt:flagOptions){
            float w=opt.value==0?(tiny?46.f:52.f):(tiny?34.f:42.f);
            cell(w,{Command::FlagFilter,opt.value},opt.label,true,f.flagSelected(opt.value),
                opt.value==0?accent:opt.tint,opt.filterTip);
        }
        if(wrapped){r.y+=r.h;y+=r.h;x=layout.pad;}
        else{x+=4;g().line(x,y+4,x,y+19,border);x+=7;}
        if(!compactSize){g().text(L"星级",{x,y,31,23},11,mid);x+=31;}
        for(int i=1;i<=5;i++){
            float w=tight?14.f:tiny?15.f:19.f;
            Action a{Command::StarsFilter,i};
            hit({x,y,w,23},a,std::format(L"至少 {} 星",i));
            icon(Icon::Star,x+w/2,r.cy(),tiny?12.f:14.f,f.stars>=i||hot(a)?amber:low,1,f.stars>=i);
            x+=w;
        }
        x+=6;
        g().line(x,y+4,x,y+19,border);x+=7;
        for(int i=1;i<=5;i++){
            float w=tight?14.f:tiny?16.f:19.f;
            Action a{Command::ColorFilter,i};
            hit({x,y,w,23},a,L"筛选颜色标签，再次点击取消");
            if(hot(a)||f.color==i)g().circle(x+w/2,r.cy(),tight?6.5f:7.f,high,1);
            g().circle(x+w/2,r.cy(),4.5f,labels[i]);x+=w;
        }
        x+=5;
        cell(tiny?43.f:68.f,{Command::PairFilter},tiny?L"+ JPG":L"含同名 JPG",true,f.paired,accent,L"只显示有同名 JPEG 的 RAW");
    }
    float end=r.w-layout.pad;
    end-=28;button({end,y,28,23},{Command::Sort},L"",Icon::Sort,m.state.reverse,true,
        m.state.reverse?L"改为拍摄时间升序":L"改为拍摄时间降序",accent,11,true);
    if(raw && end-x>=36){
        float w=end-x>=170?86.f:end-x>=78?59.f:36.f;end-=w;
        auto label=w<80?L"分组":std::format(L"分组  {}",m.stacks.count());
        bool open=panel_.mode==Command::StackSettings;
        button({end,y,w-3,23},{Command::StackSettings},L"",Icon::None,open,true,
            L"分组设置、展开与折叠 · Ctrl 增减，Shift 连选",accent,11);
        g().text(label,{end,y,w-(w<50?3:16),23},11,open?accent:mid,Align::Middle,open);
        if(w>=50)icon(open?Icon::Down:Icon::Up,end+w-14,r.cy(),12,open?accent:mid);
    }
    if(m.state.grid && end-x>80) {
        end-=28;button({end,y,26,23},{Command::GridLarger},L"",Icon::Plus,false,true,L"放大缩略图");
        end-=28;button({end,y,26,23},{Command::GridSmaller},L"",Icon::Less,false,true,L"缩小缩略图");
    }
    if(end-x>65)g().text(std::format(L"{} / {} 张",m.count(),m.total()),{x,y,end-x-6,23},11,mid,Align::Right);
}
void PhotoView::footer() {
    auto r=layout.bottom;
    g().fill(r,top);g().line(0,r.y+.5f,r.w,r.y+.5f,border);
    bool shortButtons=r.w<1020;
    float width=shortButtons?26.f:56.f;
    Box group{7,r.cy()-11,width*2+3,22};
    g().fill(group,0x161b24,5);g().stroke(inset(group,.5f),0x2a3342,1,5);
    g().line(group.cx(),group.y+4,group.cx(),group.y+18,border);
    for(int i=0;i<2;i++){
        auto enabled=i?m.canRedo():m.canUndo();
        button({group.x+1+i*(width+1),group.y+1,width,20},{i?Command::Redo:Command::Undo},
            shortButtons?L"":i?L"前进":L"后退",i?Icon::Redo:Icon::Undo,false,enabled,m.historyHint(i!=0),accent,11.4f,true);
    }
    float edge=group.x+group.w+9;
    g().line(edge,r.y+6,edge,r.y+r.h-6,border);
    float leftWidth=r.w<1040?.35f:.39f;
    auto color=green;std::wstring left;
    auto error=m.marks.problem();
    if(!error.empty()) {
        color=red;left=L"缓存未更新，点此重试  ·  "+error;
        hit({edge+1,r.y,r.w*leftWidth-edge-1,r.h},{Command::Retry},error);
    }else if(m.scanning) {
        color=blue;
        left=std::format(L"扫描中   {}   ·   {} 个候选   ·   {} 张可用",m.info.current,m.info.candidates,m.total());
    }else if(!m.warning.empty()||!m.issue.empty()) {
        color=amber;left=m.issue.empty()?m.warning:m.issue;
    }else if(m.interrupted) {color=amber;left=L"已停止扫描";}
    else if(m.total()) {
        left=std::format(L"{} 张 {}",m.total(),m.source==Source::Jpeg?L"JPEG":L"RAW");
        if(m.source!=Source::Library&&m.selected())
            hit({edge+1,r.y,104,r.h},{Command::Reveal},L"在资源管理器中定位当前照片");
        if(m.info.unreadable||m.info.rejected){
            left=std::format(L"{} 张   ·   {} 个目录不可读   ·   {} 个文件跳过",m.total(),m.info.unreadable,m.info.rejected);
            color=amber;
        }
    }else left=L"就绪   ·   RAW + JPEG";
    g().circle(edge+12,r.cy(),3,color);
    g().text(left,{edge+22,r.y,r.w*leftWidth-edge-26,r.h},11,mid);
    if(auto issue=m.ratingProblem(m.index(),true)){
        auto tip=issue->photo->path.filename().native()+L" · "+issue->problem+L"。点击重试所有失败项";
        button({r.w*leftWidth,r.y+2,r.w*(.66f-leftWidth),r.h-4},{Command::XmpRetry},
            std::format(L"XMP 同步失败  {}   ·   重试",m.problemCount()),Icon::None,true,true,tip,red,11);
    }else if(m.pickedCount()){
        float x=r.w*leftWidth,available=r.w*(.66f-leftWidth);
        float moveW=available<236?86.f:122.f;
        float infoW=std::min(available-moveW-32,160.f);
        auto summary=std::format(L"已选 {} 张",m.pickedCount());
        if(infoW>=133 && m.raw())summary+=m.batchMarks()?L" · 批量标记":L" · 仅当前";
        button({x,r.y+2,infoW,r.h-4},{Command::StackMenu,m.index()},summary,Icon::None,true,true,
            L"所选照片操作   ·   Ctrl+D 取消全选",accent,11,true);
        x+=infoW+4;
        button({x,r.y+2,moveW,r.h-4},{Command::SelectionMove},
            moveW<100?L"新文件夹…":L"移到新文件夹…",Icon::Folder,false,true,
            L"新建子文件夹并移动所选照片及关联文件   Ctrl+Shift+N",accent,11);
        button({x+moveW+3,r.y+2,22,r.h-4},{Command::StackClear},L"",Icon::Close,false,true,
            L"仅保留主照片   Ctrl+Shift+D 或 Esc",accent,11,true);
    }else if(m.deselected()){
        g().text(L"未选择照片   ·   单击选择",{r.w*leftWidth,r.y,r.w*(.66f-leftWidth),r.h},11,mid,Align::Middle);
    }else if(m.frame) {
        std::wstring hint=r.w<1040?L"R 裁切   ·   Ctrl+Z 后退":L"拖动平移   ·   双击 100%   ·   滚轮缩放";
        if(m.state.zoom>0)hint=r.w<1040?L"滚轮缩放   ·   中键适应窗口":L"拖动平移   ·   滚轮缩放   ·   中键适应窗口";
        if(m.browsingRaw()&&m.hasViewableCrop()){
            if(m.state.cropPreview)hint=L"已裁切   ·   O 查看全图   ·   R 编辑";
            else hint=m.state.showCropFrame?L"裁切框只读   ·   Shift+O 隐藏   ·   R 编辑":L"Shift+O 显示裁切框   ·   O 裁切预览";
        }
        if(!m.state.hand){
            if(!m.quickCrop())hint=r.w<1040?L"临时框选   ·   不写入 XMP":L"临时框选   ·   不写入 XMP   ·   Esc 退出";
            else if(!m.cropProtection().empty())hint=L"裁切受保护   ·   Q 临时框选";
            else if(drag_==Drag::Roi&&regionDrag_.grip.turning())
                hint=r.w<1040?L"Shift 5°   ·   Esc 取消":L"Shift 每 5° 吸附   ·   松手写入 XMP   ·   Esc 取消";
            else if(gripAt(px_,py_).turning())
                hint=r.w<1040?L"双击归零   ·   [ ] 微调":L"拖动旋转   ·   双击归零   ·   [ ] 微调 0.1°";
            else if(drag_!=Drag::Roi&&m.state.cropSync==CropSync::Writing)hint=L"正在写入 XMP   ·   可继续调整";
            else if(drag_!=Drag::Roi&&m.state.cropSync==CropSync::Saved){
                if(!m.state.roi.valid())hint=L"已清除裁切   ·   Ctrl+Z 撤销";
                else hint=r.w<1040?L"Enter 保存裁切":L"拖圆柄旋转   ·   双击归零   ·   Enter 保存裁切";
            }
            else if(m.state.roi.valid())hint=r.w<1040?L"Enter 保存裁切":L"拖圆柄旋转   ·   O 辅助线   ·   Enter 保存裁切";
            else hint=r.w<1040?L"O 辅助线   ·   Esc 退出":L"松手写入 XMP   ·   O 辅助线   ·   Esc 退出";
        }
        if(m.state.grid)hint=r.w<1040?L"Shift 连选   ·   Ctrl 增减":L"Shift 连选   ·   Ctrl 增减   ·   C 对比   ·   右键整理";
        if(m.split())hint=m.state.classic?L"↑ 提升候选图   ·   ↓ 交换左右":L"联动缩放   ·   Tab 切换当前图";
        if(autoAdvance_&&m.state.classic&&m.raw())hint=L"Caps Lock   ·   打标后自动前进";
        if(m.filtersPaused())hint=L"筛选已暂停   ·   Ctrl+L 恢复";
        g().text(hint,{r.w*leftWidth,r.y,r.w*(.66f-leftWidth),r.h},11,mid,Align::Middle);
    }
    auto scale=m.state.zoom>0?std::format(L"{:.0f}%",m.state.zoom*100):L"适应";
    if(m.state.keepZoom && m.state.zoom>0)scale+=L" 锁定";
    std::wstring right;
    if(m.frame && !m.state.grid&&!m.state.survey)
        right=std::format(L"{} × {}   ·   {}    ",m.imageSize().w,m.imageSize().h,scale);
    right+=g().software()?L"软件渲染":monitor?L"GPU / ICC":L"GPU / sRGB";
    right+=m.xmp.pending?L"   ·   同步 XMP 中":L"   ·   原片只读";
    g().text(right,{r.w*.66f,r.y,r.w*.34f-12,r.h},11,mid,Align::Right);
}
} // namespace c2
