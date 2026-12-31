#include "browser.hpp"
#include "selection.hpp"

namespace alpha {
double Viewport::fitZoom() const {
    return ready()?std::min({(w+surfaceInset*2-16)*scale/pixelsW,(h+surfaceInset*2-10)*scale/pixelsH,1.}):0;
}
Box Viewport::rect() const {
    if(!ready())return {};
    const auto scale_=float(scale);
    const struct {float zoom,cx,cy;bool grid=false,survey=false;} s{float(zoom),float(cx),float(cy)};
    // Same rounding, crop-to-viewport and letterboxing as PhotoView::updateImage.
#include "release_projection.inc"
    auto d=float(surfaceInset);
    return project({-d,-d,float(w)+2*d,float(h)+2*d},{pixelsW,pixelsH});
}
void Viewport::actual(double x,double y) {
    auto r=rect();
    if(!r.valid())return;
    if(zoom==1){fit();return;}
    cx=std::clamp((x-r.x)/r.w,0.,1.);
    cy=std::clamp((y-r.y)/r.h,0.,1.);
    zoom=1;
}
void Viewport::magnify(double x,double y,double factor) {
    auto r=rect();
    if(!r.valid() || !std::isfinite(factor) || factor<=0)return;
    auto fitScale=fitZoom();
    double next=std::min(16.,(zoom?zoom:fitScale)*factor);
    if(next<=fitScale){fit();return;}
    if(!r.contains(float(x),float(y))){x=w/2;y=h/2;}
    cx=std::clamp((x-r.x)/r.w-(x-w/2)*scale/(pixelsW*next),0.,1.);
    cy=std::clamp((y-r.y)/r.h-(y-h/2)*scale/(pixelsH*next),0.,1.);
    zoom=next;
}
void Viewport::pan(double dx,double dy) {
    auto r=rect();
    if(!zoom || !r.valid())return;
    auto center=[](double size,double extent,double offset,double delta){
        if(size>=extent)return .5;
        double edge=.5*size/extent;
        return std::clamp((size/2-offset-delta)/extent,edge,1-edge);
    };
    cx=center(w,r.w,r.x,dx);
    cy=center(h,r.h,r.y,dy);
}

void GridLayout::arrange(double w,double h,int n) {
    count=n;width=w;height=h;
    pad=hostPad>0?hostPad:(w<900 || h<620)?10:12;
    columns=std::max(1,int((width-2*pad+10)/(size+10)));
    col=std::max(11.,(width-2*pad+10)/columns);
    caption=style==2?(col-10<134?89:57):style?23:0;
    row=(col-10)/1.5+caption+(style?17:14);
    limit=std::max(0.,((n+columns-1)/columns)*row+2*pad-height);
    scroll=std::clamp(scroll,0.,limit);
}
void GridLayout::reveal(int index) {
    if(index<0 || index>=count)return;
    double top=(index/columns)*row;
    if(top<scroll)scroll=top;
    else if(top+row+2*pad>scroll+height)scroll=std::min(top+row+2*pad-height,top+pad);
    scroll=std::clamp(scroll,0.,limit);
}
int GridLayout::first() const {return std::min(count,std::max(0,int((scroll-pad)/row))*columns);}
int GridLayout::end() const {return std::min(count,std::max(0,int(std::ceil((scroll+height-pad)/row)))*columns);}
Box GridLayout::tile(int i) const {
    return {float(pad+i%columns*col),float(pad+i/columns*row-scroll),float(col-10),float((col-10)/1.5)};
}
int GridLayout::hit(double x,double y) const {
    if(x<pad || x>=width || y<0 || y>=height || y+scroll<pad)return -1;
    int column=int((x-pad)/col),i=int((y+scroll-pad)/row)*columns+column;
    if(column>=columns || i>=count)return -1;
    auto r=tile(i);
    return x<r.x+r.w && y<r.y+r.h+caption?i:-1;
}
Box GridLayout::thumb() const {
    if(limit<=0 || height<=0)return {};
    double h=std::min(height,std::max(30.,height*height/(height+limit)));
    return {float(width-8),float(scroll/limit*(height-h)),6,float(h)};
}

void Browser::reset(bool refresh) {
    refreshPath_=refresh && current()?current()->path:fs::path{};
    refreshJpeg_=refresh && showingJpeg();
    undo_.clear();redo_.clear();reviews_.clear();companions_.clear();jpeg_.reset();all_.clear();
    common_.reset();filmBatch_=false;
    if(!refresh){filter_={};paused_.reset();reverse_=false;}
    picks_.clear();items_.clear();index_=other_=rangeEnd_=-1;first_=0;direction_=1;
    if(split())mode_=Mode::Single;
    activeLeft_=false;
    grid.scroll=0;grid.arrange(grid.width,grid.height,0);
    view.fit();view.pixelsW=view.pixelsH=0;detail_=raw=false;
    images.demand({});images.clearFailures();images.trimIdle();
}
void Browser::append(std::vector<PhotoPtr> batch) {
    if(batch.empty())return;
    for(auto& p:batch){
        if(accepts(p))items_.push_back(p);
        all_.push_back(std::move(p));
    }
    grid.arrange(grid.width,grid.height,count());
    if(index_<0)select(0);
    else demand();
}
void Browser::finishScan(bool preferJpeg) {
    if(all_.empty())return;
    // Only collapse an unambiguous pair, using the same model and EXIF
    // checks as the Windows viewer. Preserve independent JPEGs for browsing.
    struct Candidate {PhotoPtr raw,jpeg;bool ambiguous=false;};
    std::unordered_map<fs::path::string_type,Candidate> pairs;
    auto key=[](const PhotoPtr& p){return fs::path(p->path).replace_extension().native();};
    auto primary=current();
    PhotoPtr target;
    if(std::any_of(all_.begin(),all_.end(),[](auto& p){return p->meta.raw;})){
        for(auto& p:all_)if(!p->meta.raw){
            auto& pair=pairs[key(p)];
            if(pair.jpeg)pair.ambiguous=true;
            pair.jpeg=p;
        }
    }
    if(!pairs.empty()){
        for(auto& p:all_)if(p->meta.raw){
            auto it=pairs.find(key(p));
            if(it==pairs.end())continue;
            if(it->second.raw)it->second.ambiguous=true;
            it->second.raw=p;
        }
        std::erase_if(all_,[&](const PhotoPtr& p){
            if(p->meta.raw)return false;
            auto& pair=pairs.at(key(p));
            if(pair.ambiguous || !pair.raw || !matchesPair(*pair.raw,*p))return false;
            companions_[pair.raw.get()]=p;
            if(p==primary)target=pair.raw;
            if(picks_.erase(p.get()))picks_.insert(pair.raw.get());
            return true;
        });
    }
    std::stable_sort(all_.begin(),all_.end(),earlier);
    if(reverse_)std::reverse(all_.begin(),all_.end());
    if(!refreshPath_.empty()){
        auto found=std::find_if(all_.begin(),all_.end(),[&](auto& p){return p->path==refreshPath_;});
        if(found!=all_.end())target=*found;
        preferJpeg=refreshJpeg_;
        refreshPath_.clear();refreshJpeg_=false;
    }
    project(target);
    if(preferJpeg && target && current()==target)toggleCompanion();
}
bool Browser::toggleCompanion(){
    if(split() || inGrid())return false;
    auto it=companions_.find(current().get());
    if(it==companions_.end())return false;
    jpeg_=jpeg_?PhotoPtr{}:it->second;
    view.fit();refresh();
    return true;
}
void Browser::dimensions(Viewport& v,const PhotoPtr& p){
    if(!p){v.pixelsW=v.pixelsH=0;return;}
    auto& m=p->meta;
    v.pixelsW=m.width;v.pixelsH=m.height;
    if(m.orientation>=5 && m.orientation<=8)std::swap(v.pixelsW,v.pixelsH);
}
Viewport Browser::otherView() const {
    Viewport peer=view;
    if(view.peerWidth>0)peer.w=view.peerWidth;
    dimensions(peer,at(other_));
    return peer;
}
void Browser::activate(int next) {
    common_.reset();
    if(!picked(next)){filmBatch_=false;picks_.clear();picks_.insert(items_[next].get());}
    rangeEnd_=-1;
    if(next==index_)return;
    jpeg_.reset();
    if(next==other_){other_=index_;activeLeft_=!activeLeft_;}
    direction_=next>index_?1:-1;
    index_=next;
    if(!keepZoom && !split())view.fit();
}
void Browser::refresh(){
    dimensions(view,display());
    detail_=view.zoom>0;
    reveal();demand();
}
bool Browser::select(int position) {
    if(!count())return false;
    int next=std::clamp(position,0,count()-1);
    if(next==index_ && picked(next) && rangeEnd_<0)return false;
    activate(next);refresh();
    return true;
}
void Browser::pick(Pick how,int pos) {
    if(!count() || split())return;
    scope(false);
    if(how==Pick::Flagged || how==Pick::KeepFlagged){
        int first=-1;rangeEnd_=-1;
        for(int i=0;i<count();++i){
            auto& p=items_[i];
            if((how==Pick::Flagged || picked(i)) && review(p).tags.flag==1){
                picks_.insert(p.get());if(first<0)first=i;
            }else picks_.erase(p.get());
        }
        if(first>=0 && !picked(index_))activate(first);
    }else if(how==Pick::All || how==Pick::None || how==Pick::Only){
        picks_.clear();rangeEnd_=-1;
        if(how==Pick::All)for(auto& p:items_)picks_.insert(p.get());
        if(how==Pick::Only)picks_.insert(current().get());
    }else if(pos<0 || pos>=count())return;
    else if(how==Pick::Toggle){
        rangeEnd_=-1;
        if(picks_.empty())activate(pos);
        else if(!picks_.erase(items_[pos].get()))picks_.insert(items_[pos].get());
        else if(pos==index_ && !picks_.empty()){
            for(int k=1;k<count();++k)if(picked((pos+k)%count())){activate((pos+k)%count());break;}
        }
    }else{
        if(picks_.empty())activate(pos);
        if(how==Pick::Range)picks_.clear();
        int a=how==Pick::Extend?cursor():index_;
        for(int i=std::min(a,pos);i<=std::max(a,pos);++i){
            if(i<std::min(index_,pos)||i>std::max(index_,pos))picks_.erase(items_[i].get());
            else picks_.insert(items_[i].get());
        }
        rangeEnd_=pos;
    }
    refresh();
}
bool Browser::mode(Mode next,int pairWith) {
    if(!count() || (next==mode_ && pairWith<0))return false;
    scope(false);
    if(next==Mode::Pair){
        if(count()<2)return false;
        if(pairWith<0 && selectedCount()>1){
            for(int i=0;i<count();++i)if(i!=index_ && picked(i)){pairWith=i;break;}
        }
        if(pairWith<0)pairWith=index_+1<count()?index_+1:index_-1;
        if(pairWith==index_ || !at(pairWith))return false;
        jpeg_.reset();
        int fixed=index_;
        mode_=next;other_=-1;activate(pairWith);
        other_=fixed;activeLeft_=false;
    }else{
        mode_=next;other_=-1;activeLeft_=false;rangeEnd_=-1;
        if(inGrid()){jpeg_.reset();view.fit();}
        else if(picks_.empty())picks_.insert(current().get());
    }
    refresh();
    if(inGrid())images.trimIdle(true);
    return true;
}
int Browser::stepTo(int target,int direction) const {
    if(!count())return -1;
    int i=std::clamp(target,0,count()-1);
    if(!split())return i;
    for(;i>=0 && i<count();i+=direction<0?-1:1)
        if(i!=other_ && (selectedCount()<=2 || picked(i)))return i;
    return index_;
}
void Browser::swapSides(){
    if(split())activeLeft_=!activeLeft_;
}
void Browser::promote(){
    if(!split())return;
    int x=left(),y=right();
    auto candidate=[&](int i){return i!=x && (selectedCount()<=2 || picked(i));};
    int next=y+1;
    while(next<count() && !candidate(next))++next;
    if(next>=count()){
        next=y-1;
        while(next>=0 && !candidate(next))--next;
    }
    if(next<0)next=x;
    other_=-1;activate(next);other_=y;activeLeft_=false;
    direction_=next>y?1:-1;
    refresh();
}
void Browser::sizeGrid(double w,double h,double pad){
    if(grid.width==w && grid.height==h && grid.hostPad==pad)return;
    grid.hostPad=pad;
    grid.arrange(w,h,count());
    if(inGrid()){grid.reveal(cursor());demand();}
}
void Browser::adjustGrid(int steps,int style,double x,double y) {
    if(!inGrid())return;
    int anchor=grid.hit(x,y);
    double fraction=anchor<0?0:(y-grid.tile(anchor).y)/grid.row;
    if(style>=0)grid.style=std::clamp(style,0,2);
    grid.size=std::clamp(grid.size+steps*24.,114.,372.);
    grid.arrange(grid.width,grid.height,count());
    if(anchor<0)grid.reveal(cursor());
    else grid.scroll=std::clamp(grid.pad+(anchor/grid.columns+fraction)*grid.row-y,0.,grid.limit);
    demand();
}
void Browser::scrollGrid(double offset){
    double next=std::clamp(offset,0.,grid.limit);
    if(!inGrid() || next==grid.scroll)return;
    auto start=grid.first(),end=grid.end();
    grid.scroll=next;
    if(grid.first()!=start || grid.end()!=end)demand();
}
void Browser::reveal() {
    if(inGrid())grid.reveal(cursor());
    if(cursor()<first_ || cursor()>=first_+slots_)first_=cursor()-slots_/2;
    first_=std::clamp(first_,0,std::max(0,count()-slots_));
}
void Browser::strip(int slots) {
    if(slots==slots_)return;
    slots_=std::max(0,slots);
    reveal();demand();
}
void Browser::scrollStrip(int steps) {
    first_=std::clamp(first_+steps,0,std::max(0,count()-slots_));
    demand();
}
void Browser::detail(bool value) {
    if(inGrid() || (detail_==value && requestedRaw_==wantsRaw() && peerRaw_==needsRaw(at(other_))))return;
    detail_=value;demand();
}
void Browser::setRaw(bool value) {
    if(raw!=value){raw=value;demand();}
}
bool Browser::needsRaw(const PhotoPtr& p) const {
    return p && p->meta.raw && (raw || (view.zoom>0 && !p->meta.fullPreview));
}
bool Browser::wantsRaw() const {return needsRaw(display());}
static bool hasFull(const PhotoPtr& p){return !p->meta.raw || p->meta.fullPreview;}
void Browser::demand() {
    auto p=display();
    if(!p)return;
    if(inGrid()){
        // No invisible full resolution or RAW work. Visible cells have
        // priority, with one extra row at either end for trackpad scrolling.
        std::vector<Need> thumbs{{p,Quality::Thumb}};
        auto add=[&](int begin,int end){
            for(int i=begin;i<end;++i)if(i!=index_)thumbs.push_back({items_[i],Quality::Thumb});
        };
        add(grid.first(),grid.end());
        int start=std::max(0,grid.first()-grid.columns);
        int end=std::min(count(),grid.end()+grid.columns);
        if(slots_){
            // The grid and filmstrip share one cache. Never duplicate
            // requests for cells already inside the grid's prefetch range.
            int last=std::min(count(),first_+slots_+1);
            add(first_,std::min(start,last));
            add(std::max(end,first_),last);
        }
        add(grid.end(),end);
        add(start,grid.first());
        images.demand(thumbs);
        return;
    }
    std::vector<Need> tasks{{p,Quality::Fast}};
    auto peer=at(other_);
    if(peer)tasks.push_back({peer,Quality::Fast});
    requestedRaw_=wantsRaw();
    peerRaw_=needsRaw(peer);
    auto request=[&](const PhotoPtr& photo){
        if(needsRaw(photo))tasks.push_back({photo,Quality::Develop});
        else if(hasFull(photo))tasks.push_back({photo,Quality::Full,!detail_});
    };
    request(p);
    if(peer)request(peer);
    for(int step=1;step<=10;++step){
        for(int sign:{1,-1}){
            auto neighbor=at(index_+sign*direction_*step);
            if(!neighbor || neighbor==peer || (sign<0 && step>5))continue;
            if(step==1 || !neighbor->meta.rawPreviewOnly)tasks.push_back({neighbor,Quality::Fast});
            if(!peer && step==1 && detail_ && !raw && hasFull(neighbor) &&
               uint64_t(neighbor->meta.width)*neighbor->meta.height*4<=images.limit()/8)
                tasks.push_back({neighbor,Quality::Full});
        }
    }
    for(int i=first_;slots_ && i<std::min(count(),first_+slots_+1);++i)
        tasks.push_back({items_[i],Quality::Thumb});
    images.demand(tasks);
}
Loaded Browser::visible(bool peer) {
    auto p=peer?at(other_):display();
    if(!p)return {};
    if(inGrid())return images.get(p,Quality::Thumb);
    Loaded result;
    if(needsRaw(p))result=images.get(p,Quality::Develop);
    else if(detail_ && hasFull(p))result=images.get(p,Quality::Full);
    if(result.frame)return result;
    auto preview=images.get(p,Quality::Fast);
    if(!result.error.empty())preview.error=std::move(result.error);
    return preview;
}
} // namespace alpha
