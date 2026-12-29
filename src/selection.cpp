#include "selection.hpp"
#include <numbers>

namespace c2 {
std::wstring ratioText(Aspect r){return std::format(L"{}:{}",r.w,r.h);}
std::optional<Aspect> parseRatio(std::wstring_view width,std::wstring_view height) {
    auto parse=[](std::wstring_view text){
        if(text.empty() || text.size()>4)return 0;
        int n=0;
        for(auto c:text){
            if(c<L'0' || c>L'9')return 0;
            n=n*10+int(c-L'0');
        }
        return n;
    };
    Aspect value{parse(width),parse(height)};
    if(!value.valid())return {};
    return value;
}
Aspect SelectionOptions::ratio(Aspect source) const {
    if(!locked)return {};
    if(preset==-1)return custom;
    if(!preset)return reverseSource?source.swapped():source;
    return commonRatios.at(preset);
}
void SelectionOptions::flip(){
    if(preset==-1)custom=custom.swapped();
    else if(!preset)reverseSource=!reverseSource;
    else {
        auto opposite=commonRatios.at(preset).swapped();
        for(int i=1;i<int(commonRatios.size());++i)if(commonRatios[i]==opposite){preset=i;break;}
    }
}
Box projectRegion(Box region,Box image){
    if(!region.valid() || !image.valid())return {};
    return {image.x+region.x*image.w,image.y+region.y*image.h,region.w*image.w,region.h*image.h};
}

namespace {
constexpr float radians=std::numbers::pi_v<float>/180;
Box centeredAt(float x,float y,float w,float h){return {x-w*.5f,y-h*.5f,w,h};}
}
RegionFrame::RegionFrame(Box rect,float angle):box(rect),c(std::cos(angle*radians)),s(std::sin(angle*radians)){}
Box RegionFrame::point(float dx,float dy) const {
    return {box.cx()+dx*c-dy*s,box.cy()+dx*s+dy*c};
}
Box RegionFrame::local(float x,float y) const {
    float dx=x-box.cx(),dy=y-box.cy();
    return {box.cx()+dx*c+dy*s,box.cy()+dy*c-dx*s};
}
Box RegionFrame::bounds() const {
    if(!s)return box;
    return centeredAt(box.cx(),box.cy(),box.w*std::abs(c)+box.h*std::abs(s),
        box.w*std::abs(s)+box.h*std::abs(c));
}
Box RegionFrame::handle(Box canvas) const {
    if(!box.valid())return {};
    // Prefer the outside of the top edge. Keep the handle reachable when
    // the image touches the viewport, including at 100% zoom.
    for(int side:{-1,1,0}){
        if(!side && box.h<62)continue;
        float offset=side?side*(box.h/2+26):-box.h/2+26;
        auto p=point(0,offset);
        if(canvas.contains(p.x-11,p.y-11)&&canvas.contains(p.x+11,p.y+11))
            return centeredAt(p.x,p.y,22,22);
    }
    return {};
}
Box fitRotation(Box r,Aspect source,float angle){
    if(!r.valid()||!source.valid())return r;
    // Preserve the centre. Shrink both spans together only as far as necessary
    // to keep all four rotated corners on actual image pixels.
    auto bounds=RegionFrame({0,0,r.w*source.w,r.h*source.h},angle).bounds();
    float x=r.cx(),y=r.cy();
    float k=std::min({1.f,2*std::min(x,1-x)*source.w/bounds.w,2*std::min(y,1-y)*source.h/bounds.h});
    return k>=1?r:centeredAt(x,y,r.w*k,r.h*k);
}
float RegionDrag::angleAt(float x,float y,bool snap) const {
    auto b=projectRegion(initial,image);
    if(grip.kind==Grip::Angle){
        if(x==startX)return angle;
        float step=snap?5.f:.1f;
        return std::clamp(std::round((angle+(x-startX)*.1f)/step)*step,-45.f,45.f);
    }
    float dx=startX-b.cx(),dy=startY-b.cy(),u=x-b.cx(),v=y-b.cy();
    if(!b.valid() || u*u+v*v<16 || (x==startX && y==startY))return angle;
    // The user turns the photo. The stored angle describes the opposite
    // rotation of the same rectangle on the original, unlevelled image.
    float delta=-std::atan2(dx*v-dy*u,dx*u+dy*v)/radians;
    if(std::abs(angle+delta)<.35f)return 0;
    float step=snap?5.f:.1f;
    return std::clamp(std::round((angle+delta)/step)*step,-45.f,45.f);
}

Grip regionHit(Box b,float x,float y) {
    constexpr float margin=7.f;
    if(!b.valid() || x<b.x-margin || x>b.x+b.w+margin || y<b.y-margin || y>b.y+b.h+margin)return {};
    // Leave a draggable centre even for a very small selection.
    auto side=[](float p,float low,float width){
        float reach=std::min(7.f,width*.27f);
        return p<=low+reach?-1:p>=low+width-reach?1:0;
    };
    int sx=side(x,b.x,b.w),sy=side(y,b.y,b.h);
    return sx||sy ? Grip{Grip::Resize,sx,sy}:Grip{Grip::Move};
}

namespace {
Box normalized(double x,double y,double w,double h,Aspect source){
    if(w<=0 || h<=0 || !source.valid())return {};
    float width=std::min(float(w/source.w),1.f),height=std::min(float(h/source.h),1.f);
    return {std::clamp(float(x/source.w),0.f,1.f-width),std::clamp(float(y/source.h),0.f,1.f-height),width,height};
}
struct Axis {
    double anchor,position,span,maximum;
    double origin() const {return anchor-position*span;}
};
Axis axis(double start,double size,int sign,double change,double limit,bool symmetric){
    // Position of the fixed point inside this axis, expressed as a fraction.
    double k=(!sign || symmetric)?.5:(sign>0?0.:1.);
    double anchor=std::clamp(start+k*size,0.,limit);
    double maximum=k==.5?2*std::min(anchor,limit-anchor):k==0?limit-anchor:anchor;
    return {anchor,k,size+sign*change*(symmetric?2.:1.),maximum};
}
double bound(double value,double maximum){
    return std::clamp(value,std::min(16.,maximum),maximum);
}
void constrain(Axis& x,Axis& y,double ratio,double proposedHeight) {
    double maxH=std::min(y.maximum,x.maximum/ratio);
    // Shrink both axes together when one axis meets the source boundary.
    y.span=std::clamp(proposedHeight,std::min(maxH,std::max(16.,16./ratio)),maxH);
    x.span=y.span*ratio;
}
}
Box fitAspect(Box region,Aspect source,Aspect ratio,float angle) {
    if(!region.valid() || !source.valid() || !ratio.valid())return region;
    const double r=ratio.value();
    if(angle){
        float h=float(std::sqrt(double(region.w)*source.w*region.h*source.h/r));
        return fitRotation(centeredAt(region.cx(),region.cy(),float(h*r)/source.w,h/source.h),source,angle);
    }
    auto x=axis(double(region.x)*source.w,double(region.w)*source.w,0,0,source.w,true);
    auto y=axis(double(region.y)*source.h,double(region.h)*source.h,0,0,source.h,true);
    constrain(x,y,r,std::sqrt(x.span*y.span/r));
    return normalized(x.origin(),y.origin(),x.span,y.span,source);
}

Box RegionDrag::update(float px,float py,bool symmetric) const {
    if(!image.valid() || !source.valid() || grip.kind==Grip::None)return initial;
    const double dx=double(px-startX)/image.w,dy=double(py-startY)/image.h;
    if(grip.turning())return initial; // Rotation updates both spans and angle together.
    if(grip.kind==Grip::Move) {
        if(!dx&&!dy)return initial;
        if(angle){
            RegionFrame frame({0,0,initial.w*source.w,initial.h*source.h},angle);
            auto b=frame.bounds();
            float w=std::min(.5f,b.w/(2*source.w)),h=std::min(.5f,b.h/(2*source.h));
            float tx=float(dx*frame.c-dy*frame.s*source.h/source.w);
            float ty=float(dy*frame.c+dx*frame.s*source.w/source.h);
            return centeredAt(std::clamp(initial.cx()+tx,w,1-w),
                std::clamp(initial.cy()+ty,h,1-h),initial.w,initial.h);
        }
        return {std::clamp(initial.x+float(dx),0.f,1.f-initial.w),
                std::clamp(initial.y+float(dy),0.f,1.f-initial.h),initial.w,initial.h};
    }
    int sx=grip.x,sy=grip.y;
    Box base=initial;
    bool creating=grip.kind==Grip::Create;
    if(creating){
        auto smallX=std::abs(px-startX)<3,smallY=std::abs(py-startY)<3;
        if(ratio.valid()?(smallX && smallY):(smallX || smallY))return initial;
        base={std::clamp((startX-image.x)/image.w,0.f,1.f),std::clamp((startY-image.y)/image.h,0.f,1.f),0,0};
        sx=dx<0 || (dx==0 && base.x>.5f)?-1:1;
        sy=dy<0 || (dy==0 && base.y>.5f)?-1:1;
        symmetric=false;
    }else if(!base.valid() || ((!sx || !dx) && (!sy || !dy)))return initial;
    if(angle){
        // Work on the tilted axes in source pixels, keeping the opposite grip
        // fixed (the centre for Shift). Constrain the entire drag by the first
        // corner to meet an image edge, not by the unrotated bounding box.
        RegionFrame frame({0,0,base.w*source.w,base.h*source.h},angle);
        double u=dx*source.w,v=dy*source.h;
        double w=frame.box.w,h=frame.box.h;
        double nw=w+sx*u*(symmetric?2:1),nh=h+sy*v*(symmetric?2:1);
        if(ratio.valid()){
            double r=ratio.value();
            nh=std::max(std::max(16.,16./r),!sx?nh:!sy?nw/r:(r*nw+nh)/(r*r+1));
            nw=r*nh;
        }else{
            nw=std::max(nw,creating?16.:std::min(w,16.));nh=std::max(nh,creating?16.:std::min(h,16.));
        }
        double dw=nw-w,dh=nh-h;
        double mx=symmetric?0:sx*dw/2,my=symmetric?0:sy*dh/2;
        double cx=base.cx()*source.w,cy=base.cy()*source.h;
        double k=1;
        auto limit=[&](double start,double delta,double end){
            if(delta>0)k=std::min(k,(end-start)/delta);
            if(delta<0)k=std::min(k,-start/delta);
        };
        for(int i:{-1,1})for(int j:{-1,1}){
            double x=mx+i*dw/2,y=my+j*dh/2;
            limit(cx+(i*w*frame.c-j*h*frame.s)/2,x*frame.c-y*frame.s,source.w);
            limit(cy+(i*w*frame.s+j*h*frame.c)/2,x*frame.s+y*frame.c,source.h);
        }
        if(k<=0||(creating&&(k*dw<1||k*dh<1)))return initial;
        return centeredAt(float((cx+k*(mx*frame.c-my*frame.s))/source.w),
                          float((cy+k*(mx*frame.s+my*frame.c))/source.h),
                          dw?float((w+k*dw)/source.w):initial.w,
                          dh?float((h+k*dh)/source.h):initial.h);
    }
    auto x=axis(double(base.x)*source.w,double(base.w)*source.w,sx,dx*source.w,source.w,symmetric);
    auto y=axis(double(base.y)*source.h,double(base.h)*source.h,sy,dy*source.h,source.h,symmetric);
    if(ratio.valid()) {
        double r=ratio.value();
        // A corner projects onto the permitted diagonal. An edge follows only
        // its own axis, and keeps the opposite edge's midpoint stationary.
        double height=!sx?y.span:!sy?x.span/r:(r*x.span+y.span)/(r*r+1.);
        constrain(x,y,r,height);
    }else{
        x.span=bound(x.span,x.maximum);
        y.span=bound(y.span,y.maximum);
    }
    auto result=normalized(x.origin(),y.origin(),x.span,y.span,source);
    if(!result.valid())return initial;
    if(!ratio.valid()){
        if(!sx){result.x=initial.x;result.w=initial.w;}
        if(!sy){result.y=initial.y;result.h=initial.h;}
    }
    return result;
}
} // namespace c2
