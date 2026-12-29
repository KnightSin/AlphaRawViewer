#include "fixtures.hpp"
#include "selection.hpp"
#include <random>

using namespace test;
namespace {
constexpr Box image{17,71,900,600},base{.24f,.28f,.32f,.30f};
constexpr Aspect size{7008,4672};
bool closeEnough(float a,float b) {return std::abs(a-b)<.000002f;}
void valid(Box b){
    CHECK(b.valid() && b.x>=0 && b.y>=0 && b.x+b.w<=1.000001 && b.y+b.h<=1.000001);
}
void aspect(Box b,Aspect source,Aspect ratio) {
    valid(b);
    double actual=double(b.w)*source.w/(double(b.h)*source.h);
    CHECK(std::abs(actual/ratio.value()-1)<.000003);
}
void freeForm(){
    auto box=projectRegion(base,image);
    CHECK(regionHit(box,box.cx(),box.cy())==Grip{Grip::Move});
    CHECK(regionHit(box,box.x-8,box.cy()).kind==Grip::None);
    CHECK(regionHit({0,0,9,6},4.5f,3.f).kind==Grip::Move);
    for(int sx:{-1,0,1})for(int sy:{-1,0,1}){
        if(!sx && !sy)continue;
        float x=box.cx()+sx*box.w/2,y=box.cy()+sy*box.h/2;
        auto grip=regionHit(box,x,y);
        CHECK(grip==Grip{Grip::Resize,sx,sy});
        RegionDrag drag{grip,base,image,size,{},x,y};
        for(bool shift:{false,true}){
            auto result=drag.update(x+45,y+30,shift);valid(result);
            CHECK(closeEnough(result.w,base.w+.05f*sx*(shift?2:1)));
            CHECK(closeEnough(result.h,base.h+.05f*sy*(shift?2:1)));
            CHECK(closeEnough(result.x,base.x+(shift?-.05f*sx:sx<0?.05f:0.f)));
            CHECK(closeEnough(result.y,base.y+(shift?-.05f*sy:sy<0?.05f:0.f)));
            if(!sx)CHECK(base.x==result.x && base.w==result.w);
            if(!sy)CHECK(base.y==result.y && base.h==result.h);
            if(shift)CHECK(closeEnough(base.cx(),result.cx()) && closeEnough(base.cy(),result.cy()));
            CHECK(drag.update(x,y,shift)==base);
            if(!sx || !sy)CHECK(drag.update(x+sy*25.f,y+sx*25.f,shift)==base);
            auto edge=drag.update(x+sx*3000.f,y+sy*3000.f,shift);valid(edge);
            auto collapsed=drag.update(x-sx*3000.f,y-sy*3000.f,shift);valid(collapsed);
            CHECK(collapsed.w*size.w>=15.999f && collapsed.h*size.h>=15.999f);
            if(shift)CHECK(closeEnough(base.cx(),edge.cx()) && closeEnough(base.cy(),edge.cy()));
        }
    }
    RegionDrag move{{Grip::Move},base,image,size,{},box.cx(),box.cy()};
    auto corner=move.update(-300,3000,true);
    CHECK(closeEnough(corner.x,0) && closeEnough(corner.y+corner.h,1));
    CHECK(corner.w==base.w && corner.h==base.h);
    auto a=toPixels(base,size.w,size.h),b=toPixels(corner,size.w,size.h);
    CHECK(a.width()==b.width() && a.height()==b.height());
    for(int i=16;i<1400;i+=7){
        const auto width=(i+.5f)/size.w;
        const auto expected=toPixels({0,0,width,.5f},size.w,size.h).width();
        for(float left:{0.f,.1234f,.3333f,.6667f,1.f-width})
            CHECK(toPixels({left,0,width,.5f},size.w,size.h).width()==expected);
    }
    RegionDrag draw{{Grip::Create},base,image,size,{},image.cx(),image.cy()};
    CHECK(draw.update(image.cx()+1,image.cy()+1,false)==base);
    for(int sx:{-1,1})for(int sy:{-1,1}){
        auto r=draw.update(image.cx()+90*sx,image.cy()+60*sy,false);
        CHECK(closeEnough(r.w,.1f) && closeEnough(r.h,.1f));
        CHECK(closeEnough(r.cx(),.5f+.05f*sx) && closeEnough(r.cy(),.5f+.05f*sy));
    }
    std::cout<<"PASS four corners + four edges, both Shift modes, new, move, small grips and bounds\n";
}
void rotation(){
    std::mt19937 rng(7123);
    std::uniform_real_distribution<float> delta(-2000,2000);
    for(Aspect src:{size,size.swapped()})for(float angle:{-45.f,-23.f,-.1f,8.3f,32.f,45.f}){
        Box screen{51,73,src.w/8.f,src.h/8.f};
        auto fits=[&](Box b){
            auto bounds=RegionFrame(projectRegion(b,screen),angle).bounds();
            CHECK(bounds.valid()&&bounds.x>=screen.x-.001f&&bounds.y>=screen.y-.001f&&
                  bounds.x+bounds.w<=screen.x+screen.w+.001f&&bounds.y+bounds.h<=screen.y+screen.h+.001f);
        };
        auto full=fitRotation({0,0,1,1},src,angle);
        fits(full);CHECK(closeEnough(full.cx(),.5f)&&closeEnough(full.cy(),.5f)&&closeEnough(full.w,full.h));
        auto moved=RegionDrag{{Grip::Move},full,screen,src,{},0,0,angle}.update(1800,-800,false);
        fits(moved);CHECK(moved.w==full.w&&moved.h==full.h);
        for(auto ratio:{Aspect{},Aspect{3,2},Aspect{2,3},Aspect{21,9}}){
            auto box=fitAspect(fitRotation(base,src,angle),src,ratio,angle);
            fits(box);
            RegionFrame f(projectRegion(box,screen),angle);
            for(int sx:{-1,0,1})for(int sy:{-1,0,1})if(sx||sy){
                auto pt=f.point(sx*f.box.w/2,sy*f.box.h/2);
                auto local=f.local(pt.x,pt.y);
                CHECK(regionHit(f.box,local.x,local.y)==Grip{Grip::Resize,sx,sy});
                RegionDrag drag{{Grip::Resize,sx,sy},box,screen,src,ratio,pt.x,pt.y,angle};
                for(bool symmetric:{false,true})for(int i=0;i<24;++i){
                    auto b=drag.update(pt.x+delta(rng),pt.y+delta(rng),symmetric);
                    fits(b);
                    RegionFrame next(projectRegion(b,screen),angle);
                    auto anchor=[&](const RegionFrame& frame){
                        return frame.point(symmetric?0:-sx*frame.box.w/2,symmetric?0:-sy*frame.box.h/2);
                    };
                    auto p=anchor(f),q=anchor(next);
                    CHECK(std::hypot(p.x-q.x,p.y-q.y)<.001f);
                    if(ratio.valid())CHECK(std::abs(b.w/b.h*src.value()/ratio.value()-1)<.00001);
                    else CHECK((sx||b.w==box.w)&&(sy||b.h==box.h));
                }
            }
        }
    }
    std::cout<<"PASS tilted frame corners, locked/free resize, Shift, centre, bounds and portrait rotation\n";
}
void fixed(){
    CHECK(parseRatio(L"239",L"100")==Aspect{239,100});
    CHECK(parseRatio(L"0001",L"9999")==Aspect{1,9999});
    for(auto bad:{L"0",L"0000",L"-5",L"+5",L"10000",L"0.3",L" ",L"abc",L""}){
        CHECK(!parseRatio(bad,L"2") && !parseRatio(L"3",bad));
    }
    SelectionOptions options;
    CHECK(options.locked && !options.localHistogram && options.ratio(size)==Aspect{3,2});
    CHECK(options.ratio(size.swapped())==Aspect{3,2});
    options.locked=false;
    CHECK(!options.ratio(size).valid());
    options.locked=true;
    for(int i=-1;i<int(commonRatios.size());++i){
        options.preset=i;
        auto ratio=options.ratio(size);CHECK(ratio.valid());
        options.flip();CHECK(options.ratio(size)==ratio.swapped());options.flip();CHECK(options.ratio(size)==ratio);
    }
    std::mt19937 gen(24702);
    std::uniform_real_distribution<float> delta(-1600,1600);
    for(auto dims:{size,size.swapped(),Aspect{4608,3072},Aspect{1616,1080},Aspect{17,10}}){
        for(int i=-1;i<int(commonRatios.size());++i) {
            options.preset=i;
            Aspect target=options.ratio(dims);
            auto b=fitAspect(base,dims,target);
            aspect(b,dims,target);
            CHECK(closeEnough(base.cx(),b.cx()) && closeEnough(base.cy(),b.cy()));
            auto display=projectRegion(b,image);
            for(int sx:{-1,0,1})for(int sy:{-1,0,1}){
                if(!sx && !sy)continue;
                auto x=display.cx()+sx*display.w/2,y=display.cy()+sy*display.h/2;
                RegionDrag resize{{Grip::Resize,sx,sy},b,image,dims,target,x,y};
                for(bool shift:{false,true})for(int n=0;n<32;++n){
                    auto res=resize.update(x+delta(gen),y+delta(gen),shift);aspect(res,dims,target);
                    int ax=shift?0:sx,ay=shift?0:sy;
                    CHECK(closeEnough(b.cx()-ax*b.w/2,res.cx()-ax*res.w/2));
                    CHECK(closeEnough(b.cy()-ay*b.h/2,res.cy()-ay*res.h/2));
                }
            }
            RegionDrag draw{{Grip::Create},{},image,dims,target,image.cx(),image.cy()};
            for(int sx:{-1,1})for(int sy:{-1,1}){
                auto res=draw.update(image.cx()+800*sx,image.cy()+1150*sy,false);
                aspect(res,dims,target);
                CHECK(closeEnough(res.cx()-sx*res.w/2,.5f) && closeEnough(res.cy()-sy*res.h/2,.5f));
            }
        }
    }
    std::cout<<"PASS fixed ratios including portrait and original, custom parser, swapping, caps and opposite anchors\n";
}
}
int main()try{
    freeForm();fixed();rotation();std::cout<<"PASS "<<passes<<" selection checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
