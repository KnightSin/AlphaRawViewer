#include "desktop.hpp"
#include "decimal.hpp"
#include "../../tests/check.hpp"
#include <fstream>

using namespace desktop;
using test::passes;
namespace {
struct Audit final:Graphics {
    int depth=0,labels=0,paths=0;
    void clip(Box r) override{CHECK(r.valid());depth++;}
    void unclip() override{CHECK(--depth>=0);}
    void path(std::span<const Vec> points,Ink,float,float,bool) override{
        for(auto xy:points)CHECK(std::isfinite(xy.x)&&std::isfinite(xy.y));
        paths++;
    }
    void text(std::wstring_view value,Box r,float size,Ink,Align,bool,float) override{
        CHECK(std::isfinite(r.x+r.y+r.w+r.h+size));
        if(!value.empty())labels++;
    }
};
const Hit* get(const PhotoView& view,Command id,int value=0){
    for(auto& h:view.hits())if(h.action.id==id && h.action.value==value && h.box.valid())return &h;
    return nullptr;
}
void audit(PhotoView& view,int w,int h,bool side=true,bool strip=true,bool bar=true){
    auto& b=view.m.browser;
    view.arrange(w,h,side,strip,bar);
    view.measure();
    auto& l=view.layout;
    CHECK(l.canvas.valid() && l.canvas.y==l.bar.h+l.tools.h);
    CHECK(l.canvas.y+l.canvas.h==l.filters.y && l.filters.y+l.filters.h==l.film.y);
    CHECK(l.film.y+l.film.h==l.bottom.y && l.bottom.y+l.bottom.h==h);
    CHECK(l.canvas.w+l.sidebar.w==w);
    CHECK(get(view,Command::Menu) && get(view,Command::OpenFolder));
    CHECK(get(view,Command::FilterBar) && get(view,Command::Undo));
    CHECK(bool(get(view,Command::Search))==l.filters.valid());
    CHECK(bool(get(view,Command::Flag,1))==l.sidebar.valid());
    CHECK(!get(view,Command::Area) || !get(view,Command::Area)->enabled);
    CHECK(std::abs(b.grid.col-l.colW)<.01 && b.grid.columns==l.columns &&
          std::abs(b.grid.row-l.rowH)<.01 && b.grid.pad==l.pad);
    for(auto& item:view.hits()){
        if(!item.enabled || !item.box.valid())continue;
        auto r=item.box;
        CHECK(r.x>=0 && r.y>=0 && r.x+r.w<=w+.01f && r.y+r.h<=h+.01f);
        auto actual=view.at(r.cx(),r.cy());
        if(!actual || actual->action!=item.action)
            throw Problem(std::format("overlap at {}x{} command {} at {},{}",w,h,int(item.action.id),r.x,r.y));
    }
    Audit paint;
    Histogram hist;
    view.draw(paint,&hist,l.all);
    CHECK(!paint.depth && paint.labels>12 && paint.paths>4);
}
PhotoPtr photo(int n){
    auto p=std::make_shared<Photo>();
    p->path=std::format("exposure-with-a-long-name-{:04}.NEF",n);
    p->cache=p->path.string();p->meta.raw=true;p->meta.format=RawFormat::Nef;
    p->meta.width=6000;p->meta.height=4000;
    return p;
}
void exercise(){
    for(std::string_view sample:{"0","-2.125","3.12e-1","0.00001",".25","1."}){
        float value=0;
        auto end=sample.data()+sample.size();
        auto r=parseNumber(sample.data(),end,value);
        CHECK(r.ec==std::errc{} && r.ptr==end && std::isfinite(value));
    }
    for(std::string_view bad:{"0x10","1,2"," +3","-","2e","1e1000","nan","inf","1.0x"}){
        float value=0;
        auto end=bad.data()+bad.size();
        auto r=parseNumber(bad.data(),end,value);
        CHECK(r.ec!=std::errc{} || r.ptr!=end || !std::isfinite(value));
    }
    alpha::Browser b([]{});
    PhotoView view(b);
    audit(view,1366,768);
    CHECK(!view.layout.filters.valid() && !view.layout.film.valid());
    b.append({photo(1),photo(2),photo(3),photo(4),photo(5),photo(6)});
    b.finishScan();
    view.m.frame=std::make_shared<Frame>();
    audit(view,1366,768);
    CHECK(view.layout.canvas==Box{0,74,1082,538});
    CHECK(view.layout.sidebar==Box{1082,38,284,704});
    CHECK(view.layout.film==Box{0,646,1082,96});
    CHECK(get(view,Command::Flag,1)->enabled);
    CHECK(get(view,Command::Look,1)->enabled);
    CHECK(get(view,Command::Grid)->box.w==31);
    CHECK(get(view,Command::Embedded)->box.h==22);
    CHECK(get(view,Command::Raw) && !get(view,Command::Jpeg)->enabled);
    CHECK(!get(view,Command::Select,5)==(b.slots()<6));
    CHECK(b.mode(alpha::Mode::Grid));
    b.adjustGrid(0,2);
    b.pick(alpha::Pick::Range,2);
    audit(view,1366,768);
    CHECK(view.layout.captionH==57 && !view.layout.film.valid());
    CHECK(get(view,Command::GridLarger)->box.y>view.layout.canvas.h);
    CHECK(get(view,Command::Select,0) && get(view,Command::Select,5));
    CHECK(get(view,Command::Strip)->enabled);
    view.m.state.gridStrip=true;
    audit(view,1366,768);
    CHECK(view.layout.film.valid() && b.slots()>0 && b.inGrid());
    CHECK(std::count_if(view.hits().begin(),view.hits().end(),[](const Hit& h){
        return h.action.id==Command::Select && h.action.value==0;
    })==2);
    view.m.state.gridStrip=false;
    CHECK(b.mode(alpha::Mode::Single));
    audit(view,1366,768);
    CHECK(get(view,Command::MarkScope,0) && get(view,Command::MarkScope,1));
    CHECK(get(view,Command::MarkScope,2) && get(view,Command::StackClear));
    auto total=view.hits().size();
    Audit paint;
    Histogram hist;
    view.draw(paint,&hist,view.layout.sidebar);
    CHECK(view.hits().size()==total && get(view,Command::Menu) && get(view,Command::StackClear));
    view.m.notice=L"正在保存";
    view.measure();
    CHECK(!get(view,Command::MarkScope,2) && !get(view,Command::StackClear));
    view.m.notice.clear();
    view.measure();
    CHECK(get(view,Command::MarkScope,2) && get(view,Command::StackClear));
    b.locked=true;
    audit(view,1366,768);
    CHECK(!get(view,Command::Flag,1)->enabled && !get(view,Command::Color,3)->enabled);
    b.locked=false;
    for(auto mode:{alpha::Mode::Grid,alpha::Mode::Pair,alpha::Mode::Single}){
        b.mode(mode);
        for(int width:{720,819,820,899,900,929,930,954,955,999,1000,1059,1060,1129,1130,1159,1160,
                       1209,1210,1339,1340,1366,1449,1450,1879,1880,1920,2560}){
            for(int height:{470,609,610,739,740,759,760,990,1080})audit(view,width,height);
        }
        audit(view,1366,768,false,false,false);
        audit(view,1366,768);
        if(b.split()){
            CHECK(view.layout.otherViewport.x==0 && view.layout.viewport.x==542);
            CHECK(get(view,Command::SwapSides) && get(view,Command::Promote));
        }
    }
    audit(view,900,650);
    CHECK(view.scrollMax()>0);
    view.scroll(1000);CHECK(view.offset()==view.scrollMax());
    view.scroll(-1000);CHECK(view.offset()==0);
    alpha::Filter none;none.stars=5;b.filter(none);
    audit(view,720,510);
    CHECK(!b.current() && get(view,Command::ResetFilter)->enabled);
    b.filter({});
    view.m.changeGrade(1,2);
    view.m.sync();
    CHECK(view.m.state.grade && view.m.state.jpegGrade);
    view.m.changeGrade(0,0);
    CHECK(!view.m.state.grade && !view.m.state.jpegGrade);
}
}
int main()try{
    exercise();
    std::cout<<"PASS shared v3.2.0 layout, commands, clips, labels and hit tests, "<<passes<<" assertions\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
