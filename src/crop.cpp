#include "workspace.hpp"
#include <numbers>
namespace c2 {
namespace {
constexpr float deg=std::numbers::pi_v<float>/180;
int inverse(int o){return o==6?8:o==8?6:o;}
int handed(int o){return o==2||o==4||o==5||o==7?-1:1;}
float aspect(const Meta& m,int o){
    float a=float(std::max(1,m.width))/std::max(1,m.height);
    return o>=5?1/a:a;
}
Box rotated(float dx,float dy,float a,float angle){
    float c=std::cos(angle*deg),s=std::sin(angle*deg);
    return {dx*c-dy*s/a,dy*c+dx*s*a};
}
Box centered(float x,float y,float w,float h){return {x-w/2,y-h/2,w,h};}
}
// ACR stores two opposite corners of the rotated rectangle. Undo the angle in
// active-area pixels before applying the EXIF transform to its upright extent.
Crop decodeCrop(const Metadata& meta,const Meta& m){
    if(!meta.crop.valid())return {};
    int o=meta.orientation?meta.orientation:m.orientation;
    auto b=meta.crop.rect;
    float angle=meta.crop.angle;
    auto d=rotated(b.w,b.h,aspect(m,1),-angle);
    if(d.x<=0||d.y<=0)return {};
    return {orient(centered(b.cx(),b.cy(),d.x,d.y),o),angle*handed(o)};
}
Crop encodeCrop(Crop display,const Meta& m,int orientation){
    if(!display.rect.valid())return {};
    int o=orientation?orientation:m.orientation;
    auto b=orient(display.rect,inverse(o));
    float angle=display.angle*handed(o);
    auto d=rotated(b.w,b.h,aspect(m,1),angle);
    return {centered(b.cx(),b.cy(),d.x,d.y),angle};
}
Projection projectCrop(const Meta& m,int orientation,Crop display){
    int o=orientation?orientation:m.orientation;
    if(o==m.orientation&&!display.valid())return {};
    Box b=display.valid()?display.rect:Box{0,0,1,1};
    auto point=[&](float u,float v){
        auto d=rotated((u-.5f)*b.w,(v-.5f)*b.h,aspect(m,o),display.angle);
        return orient(orient({b.cx()+d.x,b.cy()+d.y},inverse(o)),m.orientation);
    };
    auto a=point(0,0),x=point(1,0),y=point(0,1);
    return {{x.x-a.x,y.x-a.x,a.x},{x.y-a.y,y.y-a.y,a.y}};
}
Box Projection::source(float u,float v) const{return {x[0]*u+x[1]*v+x[2],y[0]*u+y[1]*v+y[2]};}
Box Projection::project(float u,float v) const{
    float det=x[0]*y[1]-x[1]*y[0];u-=x[2];v-=y[2];
    return {(u*y[1]-v*x[1])/det,(v*x[0]-u*y[0])/det};
}
Aspect Projection::size(Aspect image) const{
    if(!image.valid()||*this==Projection{})return image;
    auto length=[&](int i){return std::max(1,int(std::round(std::hypot(x[i]*image.w,y[i]*image.h))));};
    return {length(0),length(1)};
}
float Workspace::canvasAngle() const{
    if(quickCrop())return state.roiAngle;
    if(!state.straightenPreview||state.cropPreview||!browsingRaw())return 0;
    auto p=primary();
    auto it=metadata_.find(p->file.id);
    return it!=metadata_.end()&&!it->second.warped?decodeCrop(it->second,p->meta).angle:0;
}
Projection Workspace::projection(const PhotoPtr& p,bool preview,bool level) const{
    if(!p||!p->meta.raw)return {};
    auto it=metadata_.find(p->file.id);
    static const Metadata none;
    auto& meta=it==metadata_.end()?none:it->second;
    // R and levelled full-image browsing rotate the complete photograph.
    // Expand the output canvas to contain all four original corners. The
    // same inverse UV mapping straightens the final crop without a second pass.
    bool whole=preview&&!state.grid&&!split()&&(quickCrop()||!state.cropPreview);
    auto crop=whole||meta.warped?Crop{}:decodeCrop(meta,p->meta);
    if(whole&&level){
        float angle=canvasAngle();
        if(angle){
            float a=aspect(p->meta,meta.orientation?meta.orientation:p->meta.orientation);
            auto extent=RegionFrame({0,0,a,1},angle).bounds();
            crop={centered(.5f,.5f,extent.w/a,extent.h),angle};
        }
    }
    return projectCrop(p->meta,meta.orientation,crop);
}
Projection Workspace::regionProjection() const{
    auto p=primary();
    if(!quickCrop()||!state.roi.valid())return {};
    auto it=metadata_.find(p->file.id);
    int orientation=it==metadata_.end()?0:it->second.orientation;
    return projectCrop(p->meta,orientation,{state.roi,state.roiAngle});
}
Crop Workspace::viewableCrop() const{
    auto p=primary();
    if(!p||!p->meta.raw||jpeg_)return {};
    auto it=metadata_.find(p->file.id);
    return it!=metadata_.end()&&!it->second.warped?decodeCrop(it->second,p->meta):Crop{};
}
std::optional<std::array<Box,4>> Workspace::cropOutline() const{
    if(state.cropPreview||!state.showCropFrame||!browsingRaw()||!hasViewableCrop())return {};
    // The read-only outline has no editing handles. Go through sensor space
    // to include rotation and flips, just as for the saved crop histogram.
    auto p=primary();
    auto cropped=projection(p),full=projection(p,true);
    auto corner=[&](float u,float v){
        auto point=cropped.source(u,v);
        return full.project(point.x,point.y);
    };
    return std::array{corner(0,0),corner(1,0),corner(1,1),corner(0,1)};
}
std::wstring_view Workspace::cropProtection() const{
    if(!raw()||jpeg_)return L"JPEG 只读";
    if(state.locked)return L"防误标已开启";
    auto p=primary();
    auto it=metadata_.find(p->file.id);
    if(it!=metadata_.end()){
        auto& d=it->second;
        if(d.warped||(d.crop.valid()&&!decodeCrop(d,p->meta).valid()))
            return L"已保护不支持的 Lightroom 几何变换";
    }
    return {};
}
void Workspace::loadCropRegion(){
    if(!quickCrop())return;
    auto p=primary();
    auto it=metadata_.find(p->file.id);
    if(it==metadata_.end())return;
    auto& d=it->second;
    auto crop=decodeCrop(d,p->meta);
    if(!crop.valid()||d.warped)return;
    auto o=d.orientation?d.orientation:p->meta.orientation;
    auto a=aspect(p->meta,o);
    state.roi=crop.rect;state.roiAngle=crop.angle;
    state.syncRegionScope();
    Aspect extent{p->meta.width,p->meta.height};
    auto ratio=state.selection.ratio(o>=5?extent.swapped():extent);
    if(ratio.valid()&&std::abs(a*crop.rect.w/crop.rect.h-ratio.value())>.0002)
        state.selection.locked=false;
}
void Workspace::beginRegion(bool temporary){
    if(split()||state.grid)single();
    if(!primary())return;
    auto& s=state;
    if(!temporary){
        if(auto why=cropProtection();!why.empty()){
            temporary=true;
            feedback(std::wstring(why)+L" · 仅临时框选，不写入 XMP",3400);
        }
    }
    if(!s.hand&&s.temporary==temporary)return;
    bool switchMode=s.temporary!=temporary;
    if(switchMode)s.resetRegion();
    s.cropSync=CropSync::Idle;
    s.useHand(false);s.temporary=temporary;
    if(raw()&&!jpeg_&&metadata(*primary()).crop.valid()&&(switchMode||!temporary))s.fit();
    loadCropRegion();
}
void Workspace::commitRegion(Change kind,Position before){
    if(!quickCrop()||(before.roi==state.roi&&before.angle==state.roiAngle)){
        record({kind,std::move(before),position()});
        return;
    }
    auto p=primary();
    auto restore=[&]{
        state.roi=before.roi;state.roiAngle=before.angle;state.selection=before.selection;
        state.syncRegionScope();
    };
    if(auto why=cropProtection();!why.empty()){
        restore();feedback(std::wstring(why)+L" · 裁切未更改",3000);return;
    }
    auto prior=metadata(*p),next=prior;
    next.crop={};
    if(state.roi.valid()){
        // Coordinates are the centre and local spans on the upright source.
        // Serialize the two rotated diagonal corners in sensor coordinates.
        auto b=state.roi;
        if(state.roiAngle!=0||b.w<.999999f||b.h<.999999f)
            next.crop=encodeCrop({b,state.roiAngle},p->meta,prior.orientation);
    }
    std::shared_ptr<Edit> edit;
    if(prior.diff(next)&Framing){
        edit=std::make_shared<Edit>(Edit{prior,next,Framing});
        try{
            if(!changeMetadata(p,prior,next,Framing)){restore();return;}
        }catch(...){restore();throw;}
    }
    UndoEntry step{kind,std::move(before),position()};
    step.edit=std::move(edit);
    record(std::move(step));
}
} // namespace c2
