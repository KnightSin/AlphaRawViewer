#include "browser.hpp"
#include "../tests/check.hpp"
#include <fstream>
#include <unistd.h>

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
    // 10k virtual catalog entries. The 1666 eligible records have actual
    // XMPs and tiny stand-ins for originals in an isolated test directory.
    auto dir=fs::temp_directory_path()/std::format("alpha-review-{}-{}",getpid(),Clock::now().time_since_epoch().count());
    CHECK(fs::create_directory(dir));
    Tags before{5,1,"Red"};
    std::string packet;
    for(auto field:{Field::Stars,Field::Flag,Field::Color})packet=patchTags(packet,before,field);
    Sidecars sidecars;
    Browser b([]{});
    b.sizeGrid(1082,650);
    std::vector<PhotoPtr> files;
    for(int i=0;i<10000;++i){
        auto p=std::make_shared<Photo>(*photo(std::format("Frame-{:05}.NEF",i)));
        p->path=dir/p->path;
        if(i%6==5){
            auto path=fs::path(p->path).replace_extension(".xmp");
            std::ofstream(p->path,std::ios::binary)<<"synthetic file "<<i;
            std::ofstream(path,std::ios::binary)<<packet;
            p->file=Input(p->path).version();
            sidecars.add(p->path,false);sidecars.add(path,true);
            b.load(p,sidecars.read(*p));
        }else b.load(p,{{i%6,i%3-1,i%2?"Red":"蓝色"}});
        files.push_back(p);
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
    auto persist=[&](Changes op){
        CHECK(op && op->edits.size()==1666);
        auto begin=Clock::now();
        std::vector<Outcome> results;
        for(auto& edit:op->edits){
            results.push_back(saveTags(edit,op->field));
            if(!results.back().problem.empty())throw Problem(results.back().problem);
        }
        b.complete(*op,results);
        double ms=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
        for(auto& edit:op->edits){
            auto entry=sidecars.read(*edit.photo);
            if(!entry.problem.empty() || entry.tags!=edit.after || Input(edit.photo->path).version()!=edit.photo->file)
                throw Problem("XMP batch did not round-trip, or original changed");
        }
        return ms;
    };
    auto saving=persist(action);
    CHECK(b.review(files[4]).tags.flag==0 && b.review(files[5]).tags.flag==-1);
    auto undoing=persist(b.history(false));
    for(auto& edit:action->edits){
        std::ifstream in(edit.sidecar,std::ios::binary);
        if(std::string(std::istreambuf_iterator<char>(in),{})!=packet)
            throw Problem("undo did not restore the complete original XMP");
    }
    CHECK(!fs::exists(dir/"Frame-00004.xmp"));
    std::cout<<"PASS 1666 XMP writes and 1666 undos, exact bytes restored, originals unchanged, save ms "
             <<saving<<", undo ms "<<undoing<<std::endl;
    CHECK(b.count()==1666 && b.review(files[5]).tags.flag==1 && b.review(files[9995]).tags.flag==1);
    f.query=L"frame-000";b.filter(f);
    CHECK(b.count()==16 && b.total()==10000);
    b.pick(Pick::All);
    b.filter({});CHECK(b.count()==10000 && b.selectedCount()==16);
    b.pick(Pick::KeepFlagged);CHECK(b.selectedCount()==16);
    b.pick(Pick::Flagged);CHECK(b.selectedCount()==3333);
    std::cout<<"PASS 10000 entries, 1666 filtered edits, undo and search, filter ms "<<elapsed<<std::endl;
}
void ratingBounds(){
    for(int previous:{-2,-1,0}){
        Tags tags{previous};
        tags.change(Field::Stars,-1);CHECK(tags.rating==previous);
        tags.change(Field::Stars,0);CHECK(tags.rating==previous);
    }
    Browser b([]{});
    auto a=photo("A.NEF"),other=photo("B.NEF");
    b.load(a,{{-1}});b.append({a,other});b.finishScan();
    b.mode(Mode::Grid);b.pick(Pick::All);
    auto decrease=b.edit(Field::Stars,-1,true);
    CHECK(decrease && decrease->edits.empty() && !b.canUndo(false));
    done(b,b.edit(Field::Stars,1,true));CHECK(b.commonMark().stars==1);
    done(b,b.history(false));
    CHECK(b.review(a).tags.rating==-1 && b.review(other).tags.rating==-2);
}
void customLabels(){
    const ColorNames preset("\xef\xbb\xbf复核\r\nTest\n留档\nSend & print\n精选\n");
    CHECK(preset.custom() && preset.index("TEST")==2 && preset.index("精选")==5);
    CHECK(preset.index("Red")==1 && preset.index("绿")==3 && preset.index("蓝色")==4);
    for(auto bad:{"","1\n2\n3\n4","a\nA\nc\nd\ne","a\nb\n\t\nd\ne","a\nb\nc\n\nd\ne"})
        rejected([&]{ColorNames names(bad);});
    Browser b([]{});
    b.colors=preset;
    auto a=photo("A.NEF"),other=photo("B.NEF");
    b.load(a,{{3,0,"test"}});b.append({a,other});b.finishScan();
    CHECK(b.commonMark().color==2);
    Filter f;f.color=2;b.filter(f);CHECK(b.count()==1 && b.current()==a);
    done(b,b.edit(Field::Color,4));CHECK(b.count()==0 && b.review(a).tags.label=="Send & print");
    done(b,b.history(false));CHECK(b.count()==1 && b.review(a).tags.label=="test");
}
void pairedReview(){
    auto raw=photo("A.NEF"),jpg=photo("A.JPG",false);
    Browser b([]{});
    b.append({jpg,raw,photo("B.NEF")});
    b.finishScan(true); // opening a matched JPEG directly
    CHECK(b.total()==2 && b.current()==raw && b.showingJpeg() && b.display()==jpg);
    auto edit=b.edit(Field::Stars,5);
    CHECK(edit && edit->edits.size()==1 && edit->edits[0].photo==raw && edit->edits[0].sidecar=="A.xmp");
    done(b,edit);
    CHECK(b.review(jpg).tags==Tags{} && b.review(raw).tags.rating==5);
    Filter f;f.paired=true;f.stars=5;b.filter(f);
    CHECK(b.count()==1 && b.display()==jpg);
    b.reverse();b.reset(true);
    b.load(raw,{{5}});b.append({raw,jpg,photo("B.NEF")});b.finishScan();
    CHECK(b.count()==1 && b.display()==jpg && b.current()==raw && b.reversed());
    CHECK(!b.canUndo(false) && b.filter().paired && b.filter().stars==5);
    b.reverse();b.filter({});b.select(1);
    CHECK(!b.showingJpeg() && !b.toggleCompanion() && b.display()==b.current());
    b.select(0);CHECK(b.toggleCompanion() && b.display()==jpg);
    b.mode(Mode::Pair);CHECK(!b.showingJpeg() && !b.toggleCompanion());
    b.reset();b.append({raw,jpg,photo("A.jpeg",false)});b.finishScan();
    CHECK(b.count()==3 && !b.paired(raw));
    b.reset();b.append({raw,jpg,photo("A.CR3")});b.finishScan();
    CHECK(b.count()==3 && !b.paired(raw));
    auto other=std::make_shared<Photo>(*jpg);
    other->meta.model=L"Different camera";
    b.reset();b.append({raw,other});b.finishScan();
    CHECK(b.count()==2 && !b.paired(raw));
    b.reset();b.append({raw,photo("Other/A.jpg",false)});b.finishScan();
    CHECK(b.count()==2 && !b.paired(raw));
}
void navigationHistory(){
    auto a=photo("A.NEF"),b=photo("B.NEF"),c=photo("C.NEF"),d=photo("D.NEF");
    Browser v([]{});
    v.append({a,b,c,d});v.finishScan();
    CHECK(!v.canUndo(false));
    v.view.zoom=1;v.view.cx=.4;
    CHECK(v.navigate(1) && v.navigate(2,true) && v.navigate(3,true));
    CHECK(v.current()==d && v.navigationStep(false));
    v.reverse();
    v.locked=true;
    CHECK(v.canUndo(false) && v.replayNavigation(false) && v.current()==a && v.index()==3);
    CHECK(v.view.zoom==1 && v.view.cx==.4 && !v.canUndo(false));
    CHECK(v.replayNavigation(true) && v.current()==d);
    v.locked=false;
    done(v,v.edit(Field::Stars,3));
    CHECK(!v.navigationStep(false) && v.review(d).tags.rating==3);
    CHECK(v.navigate(1) && v.current()==c);
    CHECK(!v.history(false) && v.replayNavigation(false) && v.current()==d);
    CHECK(v.review(d).tags.rating==3);
    v.locked=true;
    CHECK(!v.canUndo(false) && !v.history(false));
    v.locked=false;
    done(v,v.history(false));
    CHECK(v.review(d).tags==Tags{} && v.navigationStep(false));
    done(v,v.history(true));CHECK(v.review(d).tags.rating==3);
    CHECK(v.replayNavigation(true) && v.current()==c);
    CHECK(v.mode(Mode::Pair,3) && v.current()==a);
    CHECK(v.navigate(0) && v.current()==d && v.at(v.other())==c);
    CHECK(v.mode(Mode::Single) && v.replayNavigation(false));
    CHECK(v.split() && v.current()==a && v.at(v.other())==c);
    CHECK(v.mode(Mode::Grid) && v.navigate(2) && !v.canUndo(true));
    Filter f;f.query=L"b.nef";v.filter(f);
    CHECK(v.count()==1 && v.current()==b && !v.replayNavigation(false));
    CHECK(v.current()==b && !v.review(b).pending && v.review(d).tags.rating==3);
    v.reset(true);
    CHECK(!v.canUndo(false) && !v.canUndo(true));
}
void exercise(){
    auto a=photo("A.NEF"),b=photo("B.NEF"),c=photo("C.CR3"),d=photo("D.ARW"),jpg=photo("E.jpg",false);
    Browser view([]{});
    view.load(a,{{4,1,"Red"}});view.load(b,{{2,0,"蓝色"}});view.load(c,{{5,-1,"婚礼精选"}});
    view.append({a,b,c,d,jpg,photo("B.jpg",false)});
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
    exercise();navigationHistory();ratingBounds();customLabels();pairedReview();largeSelection();std::cout<<"PASS "<<passes<<" marker, scope, history and filter checks\n";
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
