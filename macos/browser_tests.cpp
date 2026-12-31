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
    // Windows uses 4 points above the image and 6 below.
    CHECK(v.rect()==Box{575,349,50,100});
    Viewport split{536,534,1,4256,2832};
    split.surfaceInset=2;
    CHECK(split.rect()==Box{6,92,524,349});
    CHECK(std::abs(split.fitZoom()-524./4256)<1e-7);
    split.pixelsW=2832;split.pixelsH=4256;
    CHECK(split.rect().y==2 && split.rect().h==528);
}
template<class F> void awaitReady(F test) {
    const auto end=Clock::now()+30s;
    while(!test()){
        if(Clock::now()>end)throw Problem("timed out waiting for active photo");
        std::this_thread::sleep_for(5ms);
    }
}
void gallery(const fs::path& dir){
    auto nef=inspect(dir/"iss030e122639.NEF");
    auto cr3=inspect(dir/"IMG_0483_craw.CR3");
    auto earlierPhoto=earlier(nef,cr3)?nef:cr3;
    auto later=earlierPhoto==nef?cr3:nef;
    Browser b([]{});
    CHECK(!b.mode(Mode::Grid) && !b.mode(Mode::Pair));
    b.append({later});
    CHECK(!b.mode(Mode::Pair));
    b.append({earlierPhoto});
    b.pick(Pick::Toggle,1);
    CHECK(b.selectedCount()==2 && b.current()==later);
    CHECK(b.mode(Mode::Pair) && b.left()==0 && b.index()==1);
    b.finishScan();
    CHECK(b.current()==earlierPhoto && b.at(b.other())==later && b.selectedCount()==2);
    CHECK(b.stepTo(b.other(),1)==b.index());
    awaitReady([&]{return b.visible().frame && b.visible(true).frame;});
    CHECK(b.visible().frame==b.images.get(earlierPhoto,Quality::Fast).frame);
    CHECK(b.visible(true).frame==b.images.get(later,Quality::Fast).frame);
    b.view.w=420;b.view.h=320;b.view.zoom=1;b.view.cx=.36;b.view.cy=.55;
    auto left=b.left(),right=b.right();
    CHECK(b.select(b.other()) && b.activeLeft() && b.left()==left && b.right()==right);
    CHECK(b.otherView().cx==b.view.cx && b.otherView().zoom==1 && b.view.cy==.55);
    b.swapSides();
    CHECK(!b.activeLeft() && b.left()==right && b.right()==left);
    b.promote();
    CHECK(b.left()==left && b.right()==right);
    b.reset();
    b.sizeGrid(1082,654);
    b.append({nef});
    CHECK(b.mode(Mode::Grid));
    // Unique directory entries backed by the two sample images. The pool may
    // share decoded frames, but selection and geometry must remain independent.
    std::vector<PhotoPtr> more;
    for(int i=1;i<10000;++i)more.push_back(std::make_shared<Photo>(*(i%2?cr3:nef)));
    b.append(std::move(more));
    CHECK(b.grid.columns==5 && b.grid.first()==0 && b.grid.end()<30);
    CHECK(b.grid.hit(20,20)==0 && b.grid.hit(1,1)==-1);
    b.select(9999);
    CHECK(b.grid.end()==10000 && b.grid.first()>9950);
    auto t=b.grid.tile(9999);
    CHECK(b.grid.hit(t.cx(),t.cy())==9999);
    auto gap=b.grid.tile(9998);
    CHECK(b.grid.hit(gap.x+gap.w+3,gap.cy())==-1);
    CHECK(b.grid.hit(t.cx(),t.y+t.h+8)==9999);
    CHECK(b.grid.hit(t.cx(),b.grid.height+1)==-1);
    auto handle=b.grid.thumb();
    CHECK(handle.valid() && std::abs(handle.y+handle.h-b.grid.height)<.01);
    b.scrollGrid(0);
    b.select(0);
    b.pick(Pick::Range,12);
    CHECK(b.selectedCount()==13 && b.index()==0 && b.cursor()==12);
    b.pick(Pick::Extend,4);
    CHECK(b.selectedCount()==5 && b.picked(4) && !b.picked(5));
    b.pick(Pick::Toggle,0);
    CHECK(b.index()==1 && b.selectedCount()==4);
    b.pick(Pick::AddRange,8);
    CHECK(b.selectedCount()==8 && b.picked(8) && b.index()==1);
    b.pick(Pick::Extend,0);
    CHECK(b.selectedCount()==2 && b.picked(0) && b.picked(1));
    b.pick(Pick::All);
    CHECK(b.selectedCount()==10000);
    b.pick(Pick::None);
    CHECK(!b.selectedCount());
    b.select(2);b.pick(Pick::Toggle,7);b.pick(Pick::Toggle,15);
    CHECK(b.index()==2 && b.selectedCount()==3);
    b.adjustGrid(20,2);CHECK(b.grid.size==372 && b.grid.caption>23);
    b.adjustGrid(-20,0);CHECK(b.grid.size==114 && !b.grid.caption);
    b.sizeGrid(700,404);
    CHECK(b.grid.columns==5);
    b.scrollGrid(1e9);
    CHECK(b.grid.scroll==b.grid.limit && b.grid.end()==10000);
    b.scrollGrid(0);
    awaitReady([&]{return b.visible().frame && !b.images.queued();});
    CHECK(b.visible().frame->quality==Quality::Thumb);
    auto starts=b.images.starts();
    b.detail(true);b.scrollGrid(1e6);b.scrollGrid(0);
    CHECK(b.images.starts()[int(Quality::Full)]==starts[int(Quality::Full)]);
    CHECK(b.mode(Mode::Pair) && b.left()==2 && b.right()==7);
    CHECK(b.stepTo(8,1)==15 && b.stepTo(6,-1)==7);
    CHECK(b.stepTo(0,1)==7 && b.stepTo(9999,-1)==15);
    b.promote();
    CHECK(b.left()==7 && b.right()==15 && !b.activeLeft());
    CHECK(b.stepTo(14,-1)==2);
    b.select(2);b.swapSides();
    CHECK(b.left()==2 && b.right()==7 && b.activeLeft());
    b.mode(Mode::Single);
    CHECK(!b.split() && b.index()==2 && !b.visible(true).frame);
    CHECK(!b.mode(Mode::Pair,2) && !b.mode(Mode::Pair,10000));
    CHECK(b.mode(Mode::Pair,27) && b.left()==2 && b.right()==27);
    CHECK(b.selectedCount()==1 && b.stepTo(28,1)==28);
    b.mode(Mode::Single);
    b.pick(Pick::Only);b.select(9999);
    CHECK(b.mode(Mode::Pair) && b.left()==9999 && b.right()==9998);
    b.reset();
    CHECK(b.count()==0 && !b.split() && !b.selectedCount());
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
    if(argc>2)gallery(argv[1]);
    else if(argc>1)navigation(argv[1]);
    std::cout<<"PASS "<<passes<<" viewport and navigation checks\n";
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
