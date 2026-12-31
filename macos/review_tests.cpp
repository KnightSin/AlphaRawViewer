#include "browser.hpp"
#include "../tests/check.hpp"

using namespace test;
using namespace alpha;
namespace {
PhotoPtr photo(std::string name,bool raw=true){
    auto p=std::make_shared<Photo>();
    p->path=name;p->cache=name;p->meta.raw=raw;
    p->search=lower(wide(name)+(raw?L" Sony 50mm ISO100":L" JPEG 35mm"));
    return p;
}
void done(Browser& b,Changes c){
    CHECK(c && !c->edits.empty());
    std::vector<Outcome> results;
    for(auto& e:c->edits)results.push_back({e.after,{}});
    b.complete(*c,results);
}
void largeSelection(){
    // Directory-sized bookkeeping test. All photos are synthetic and no
    // sidecar writes are submitted. Verify membership by file identity.
    Browser b([]{});
    b.sizeGrid(1082,650);
    std::vector<PhotoPtr> files;
    for(int i=0;i<10000;++i){
        auto p=photo(std::format("Frame-{:05}.NEF",i));
        files.push_back(p);
        b.load(p,{{i%6,i%3-1,i%2?"Red":"蓝色"}});
    }
    b.append(files);b.finishScan();b.mode(Mode::Grid);
    b.pick(Pick::All);
    Filter f;f.toggle(1);f.toggle(0);f.stars=4;f.color=1;
    auto start=Clock::now();
    b.filter(f);
    auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    CHECK(b.count()==1666 && b.selectedCount()==1666 && b.batch());
    CHECK(b.at(0)==files[5] && b.at(1665)==files[9995]);
    auto action=b.edit(Field::Flag,-1);
    CHECK(action && action->edits.size()==1666 && b.count()==0 && !b.canEdit());
    done(b,action);
    CHECK(b.review(files[4]).tags.flag==0 && b.review(files[5]).tags.flag==-1);
    done(b,b.history(false));
    CHECK(b.count()==1666 && b.review(files[5]).tags.flag==1 && b.review(files[9995]).tags.flag==1);
    f.query=L"frame-000";b.filter(f);
    CHECK(b.count()==16 && b.total()==10000);
    b.pick(Pick::All);
    b.filter({});CHECK(b.count()==10000 && b.selectedCount()==16);
    b.pick(Pick::KeepFlagged);CHECK(b.selectedCount()==16);
    b.pick(Pick::Flagged);CHECK(b.selectedCount()==3333);
    std::cout<<"PASS 10000 entries, 1666 filtered edits, undo and search, filter ms "<<elapsed<<std::endl;
}
void exercise(){
    auto a=photo("A.NEF"),b=photo("B.NEF"),c=photo("C.CR3"),d=photo("D.ARW"),jpg=photo("B.jpg",false);
    Browser view([]{});
    view.load(a,{{4,1,"Red"}});view.load(b,{{2,0,"蓝色"}});view.load(c,{{5,-1,"婚礼精选"}});
    view.append({a,b,c,d,jpg});
    view.finishScan();view.mode(Mode::Grid);
    CHECK(view.total()==5 && view.paired(b) && !view.paired(a));
    CHECK(view.commonMark()==Mark{4,1,1});
    Filter f;
    f.toggle(1);f.toggle(0);view.filter(f);
    CHECK(view.count()==3 && view.current()==a);
    f.stars=2;view.filter(f);CHECK(view.count()==2);
    f.color=4;view.filter(f);CHECK(view.count()==1 && view.current()==b);
    f.query=L"50mm";f.paired=true;view.filter(f);CHECK(view.count()==1);
    f.query=L"35mm";view.filter(f);
    CHECK(!view.count() && !view.current() && !view.canEdit() && view.total()==5);
    view.pauseFilter();CHECK(view.paused() && view.count()==5);
    view.pauseFilter();CHECK(!view.paused() && view.count()==0);
    view.filter({});CHECK(view.count()==5 && view.current() && view.selectedCount()==1);
    view.reverse();CHECK(view.reversed() && view.current()==a);
    view.reverse();
    f={};f.query=L"sony";view.filter(f);CHECK(view.count()==4 && view.current()==a);
    view.pick(Pick::Range,2);
    CHECK(view.batch() && view.commonMark()==Mark{-1,-1,-2});
    done(view,view.edit(Field::Color,3));
    CHECK(view.commonMark().color==3 && view.review(c).tags.label=="绿色");
    done(view,view.history(false));
    CHECK(view.review(c).tags.label=="婚礼精选" && view.review(a).tags.label=="Red");
    done(view,view.history(true));CHECK(view.commonMark().color==3);
    done(view,view.edit(Field::Stars,1,true));CHECK(view.review(a).tags.rating==5 && view.review(b).tags.rating==3);
    done(view,view.history(false));CHECK(view.review(b).tags.rating==2);
    view.mode(Mode::Single);CHECK(!view.batch() && view.selectedCount()==3);
    done(view,view.edit(Field::Stars,1));CHECK(view.review(a).tags.rating==1 && view.review(b).tags.rating==2);
    view.scope(true);CHECK(view.batch());
    done(view,view.edit(Field::Stars,4));CHECK(view.commonMark().stars==4);
    view.mode(Mode::Pair);CHECK(!view.batch() && view.current()==b && view.at(view.other())==a);
    done(view,view.edit(Field::Flag,-1));
    CHECK(view.review(b).tags.flag==-1 && view.review(a).tags.flag==1);
    f.toggle(-1);view.filter(f);CHECK(view.count()==2 && !view.split() && view.current()==b);
    view.mode(Mode::Grid);CHECK(view.selectedCount()==2 && view.batch());
    done(view,view.edit(Field::Flag,1));
    CHECK(!view.current() && !view.count() && !view.canEdit());
    done(view,view.history(false));
    CHECK(view.count()==2 && view.current()==b && view.review(c).tags.flag==-1);
    view.filter({});view.pick(Pick::Flagged);CHECK(view.selectedCount()==1 && view.current()==a);
    view.pick(Pick::All);view.pick(Pick::KeepFlagged);
    CHECK(view.selectedCount()==1 && view.current()==a);
    view.locked=true;
    CHECK(!view.edit(Field::Stars,2) && !view.history(false));
    view.locked=false;view.pick(Pick::None);
    CHECK(!view.edit(Field::Flag,-1));
    view.pick(Pick::All);
    auto all=view.edit(Field::Color,5);
    CHECK(all->skipped==1 && all->edits.size()==4);
    done(view,all);CHECK(view.review(jpg).tags==Tags{});
    view.pick(Pick::Only);
    view.reset();
    CHECK(!view.canUndo(false) && !view.canUndo(true) && !view.filter().active());
    view.append({a,b,c,d});view.finishScan();view.mode(Mode::Grid);
    f={};f.toggle(0);view.filter(f);
    done(view,view.edit(Field::Flag,1,false,true));
    CHECK(view.current()==b && view.count()==3);
    done(view,view.history(false));
    CHECK(view.current()==a && view.count()==4);
    view.filter({});
    auto first=view.edit(Field::Stars,5),second=view.edit(Field::Color,2);
    done(view,first);CHECK(view.review(a).tags.mark()==Mark{5,2,0} && view.review(a).pending==1);
    done(view,second);CHECK(!view.review(a).pending);
    auto conflict=view.edit(Field::Stars,3);
    view.complete(*conflict,{{{2,0,"黄色"},"changed"}});
    CHECK(!view.canEdit() && !view.canUndo(false) && view.review(a).tags.rating==2);
    view.select(1);CHECK(view.canEdit());
    view.mode(Mode::Pair);f={};f.query=L"nothing";view.filter(f);
    CHECK(!view.count() && !view.split() && !view.visible().frame);
}
}
int main()try{
    exercise();largeSelection();std::cout<<"PASS "<<passes<<" marker, scope, history and filter checks\n";
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
