#include "browser.hpp"

namespace alpha {
double Viewport::fitZoom() const {
    return ready()?std::min({(w-16)*scale/pixelsW,(h-10)*scale/pixelsH,1.}):0;
}
Box Viewport::rect() const {
    if(!ready())return {};
    auto snap=[&](double x){return std::round(x*scale)/scale;};
    double z=zoom>0?zoom:fitZoom();
    double width=std::max(1/scale,snap(pixelsW*z/scale));
    double height=std::max(1/scale,snap(pixelsH*z/scale));
    auto origin=[&](double size,double extent,double center){
        return float(snap(size>=extent?(size-extent)*.5:
                          std::clamp(size*.5-center*extent,size-extent,0.)));
    };
    return {origin(w,width,cx),origin(h,height,cy),float(width),float(height)};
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

void Browser::reset() {
    items_.clear();index_=-1;first_=0;direction_=1;
    view.fit();view.pixelsW=view.pixelsH=0;detail_=raw=false;
    images.demand({});images.clearFailures();images.trimIdle();
}
void Browser::append(std::vector<PhotoPtr> batch) {
    if(batch.empty())return;
    items_.insert(items_.end(),std::make_move_iterator(batch.begin()),std::make_move_iterator(batch.end()));
    if(index_<0)select(0);
    else demand();
}
void Browser::finishScan() {
    if(items_.empty())return;
    auto anchor=current();
    std::stable_sort(items_.begin(),items_.end(),earlier);
    index_=int(std::find(items_.begin(),items_.end(),anchor)-items_.begin());
    reveal();demand();
}
bool Browser::select(int position) {
    if(!count())return false;
    int next=std::clamp(position,0,count()-1);
    if(next==index_)return false;
    direction_=next>index_?1:-1;
    index_=next;
    if(!keepZoom)view.fit();
    auto& m=items_[index_]->meta;
    view.pixelsW=m.width;view.pixelsH=m.height;
    if(m.orientation>=5 && m.orientation<=8)std::swap(view.pixelsW,view.pixelsH);
    detail_=view.zoom>0;
    reveal();demand();
    return true;
}
void Browser::reveal() {
    if(index_<first_ || index_>=first_+slots_)first_=index_-slots_/2;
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
    if(detail_==value && requestedRaw_==wantsRaw())return;
    detail_=value;demand();
}
void Browser::setRaw(bool value) {
    if(raw!=value){raw=value;demand();}
}
bool Browser::wantsRaw() const {
    auto p=current();
    return p && p->meta.raw && (raw || (view.zoom>0 && !p->meta.fullPreview));
}
static bool hasFull(const PhotoPtr& p){return !p->meta.raw || p->meta.fullPreview;}
void Browser::demand() {
    auto p=current();
    if(!p)return;
    std::vector<Need> tasks{{p,Quality::Fast}};
    requestedRaw_=wantsRaw();
    if(requestedRaw_)tasks.push_back({p,Quality::Develop});
    else if(hasFull(p))tasks.push_back({p,Quality::Full,!detail_});
    for(int step=1;step<=10;++step){
        for(int sign:{1,-1}){
            auto neighbor=at(index_+sign*direction_*step);
            if(!neighbor || (sign<0 && step>5))continue;
            if(step==1 || !neighbor->meta.rawPreviewOnly)tasks.push_back({neighbor,Quality::Fast});
            if(step==1 && detail_ && !raw && hasFull(neighbor) &&
               uint64_t(neighbor->meta.width)*neighbor->meta.height*4<=images.limit()/8)
                tasks.push_back({neighbor,Quality::Full});
        }
    }
    for(int i=first_;i<std::min(count(),first_+slots_);++i)
        tasks.push_back({items_[i],Quality::Thumb});
    images.demand(tasks);
}
Loaded Browser::visible() {
    auto p=current();
    if(!p)return {};
    Loaded result;
    if(wantsRaw())result=images.get(p,Quality::Develop);
    else if(detail_ && hasFull(p))result=images.get(p,Quality::Full);
    if(result.frame)return result;
    auto preview=images.get(p,Quality::Fast);
    if(!result.error.empty())preview.error=std::move(result.error);
    return preview;
}
} // namespace alpha
