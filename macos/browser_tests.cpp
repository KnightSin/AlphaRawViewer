#include "browser.hpp"
#include "../tests/check.hpp"

using namespace test;
using namespace alpha;
namespace {
void geometry(){
    Viewport v{1200,800,2,6000,4000};
    CHECK(v.rect().w==1184 && v.rect().x==8);
    v.actual(600,400);
    CHECK(v.zoom==1 && v.rect().w==3000 && v.rect().x==-900);
    auto r=v.rect();
    double x=413,y=510;
    v.magnify(x,y,1.22);
    auto out=v.rect();
    CHECK(std::abs((x-r.x)/r.w-(x-out.x)/out.w)<.0002);
    CHECK(std::abs((y-r.y)/r.h-(y-out.y)/out.h)<.0002);
    v.pan(1e6,1e6);
    CHECK(v.rect().x==0 && v.rect().y==0);
    v.pan(-1e6,-1e6);
    CHECK(v.rect().x+v.rect().w==1200 && v.rect().y+v.rect().h==800);
    v.magnify(100,200,100);
    CHECK(v.zoom==16);
    v.magnify(100,200,.0001);
    CHECK(!v.zoom && v.cx==.5 && v.cy==.5);
    v.pixelsW=100;v.pixelsH=200;
    CHECK(v.rect()==Box{575,350,50,100});
}
template<class F> void awaitReady(F test) {
    const auto end=Clock::now()+30s;
    while(!test()){
        if(Clock::now()>end)throw Problem("timed out waiting for active photo");
        std::this_thread::sleep_for(5ms);
    }
}
void navigation(const fs::path& dir) {
    std::atomic_uint events=0;
    Browser b([&]{++events;});
    auto nef=inspect(dir/"iss030e122639.NEF");
    auto cr3=inspect(dir/"IMG_0483_craw.CR3");
    CHECK(!b.select(0));
    b.strip(4);
    b.append({cr3,nef});
    b.finishScan();
    CHECK(b.current()==cr3);
    for(int i=0;i<150;++i){
        b.select(i%2);
        auto f=b.visible().frame;
        if(f)CHECK(f->w==(b.current()==cr3?1620:2128));
    }
    auto ready=[&]{return bool(b.visible().frame);};
    awaitReady(ready);
    CHECK(b.index()==1 && !b.select(999));
    b.view.zoom=1;b.view.cx=.37;b.view.cy=.29;
    b.keepZoom=true;
    b.select(0);
    CHECK(b.view.zoom==1 && b.view.cx==.37 && b.view.cy==.29);
    b.keepZoom=false;
    b.select(1);
    CHECK(!b.view.zoom && b.view.cx==.5);
    awaitReady([&]{return ready() && !b.images.queued();});
    CHECK(events>0);
    auto starts=b.images.starts();
    for(int i=0;i<120;++i){
        b.select(i%2);
        auto frame=b.visible().frame;
        CHECK(frame && frame->w==(b.current()==cr3?1620:2128));
    }
    CHECK(starts==b.images.starts());
    b.setRaw(true);
    CHECK(b.wantsRaw());
    awaitReady([&]{auto f=b.visible().frame;return f && f->quality==Quality::Develop;});
    b.reset();
    CHECK(!b.visible().frame && !b.current() && b.count()==0);
}
}
int main(int argc,char** argv)try{
    geometry();
    if(argc>1)navigation(argv[1]);
    std::cout<<"PASS "<<passes<<" viewport and navigation checks\n";
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
