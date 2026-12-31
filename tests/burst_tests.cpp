#include "fixtures.hpp"
#include "workspace.hpp"

using namespace test;
namespace c2 {
struct WorkspaceFixture {
    static void verifySidecarIndex(Workspace& ws,std::vector<Item> rows){
        auto first=rows.front().photo;
        auto key=lower(sidecar(first->path).native());
        auto load=[&](uint64_t sequence){
            auto index=ws.indexSidecars(rows);
            ws.handle({sequence,Update::Complete,rows},std::move(index));
        };
        ws.state.reverse=true;ws.state.grid=true;
        load(ws.sequence_);
        CHECK(ws.bySidecar_.at(key)==first && ws.total()==int(rows.size()));
        rows.front()=rows.back();
        load(ws.sequence_+1); // a result from a different folder request
        CHECK(ws.bySidecar_.at(key)==first);
        ws.handle({ws.sequence_+1,Update::Cache,rows},{});
        CHECK(ws.bySidecar_.at(key)==first && ws.total()==int(rows.size()));
        rows.resize(1);
        load(ws.sequence_);
        CHECK(ws.total()==1 && !ws.bySidecar_.contains(key));
    }
    static void verifyProjection(Workspace& ws,const std::vector<Item>& rows){
        ws.items_=rows;
        ws.stacks.rebuild(ws.items_,false);
        ws.marks.set(*rows.front().photo,Mark{5});
        for(auto text:{L"series",L"风光",L"missing",L""}){
            ws.filter.query=text;
            for(int stars:{0,3}){
                ws.filter.stars=stars;
                std::vector<int> serial;
                ws.stacks.project(ws.items_,false,[&](const Item& it){return ws.matches(it);},serial);
                ws.project();
                CHECK(ws.filtered_==serial);
            }
        }
    }
};
}
namespace {
Item shot(const fs::path& name,int frame,std::wstring fraction={},int group=-1){
    auto p=std::make_shared<Photo>();
    p->path=name;p->file.id=utf8(name.native());
    auto& m=p->meta;
    m.raw=true;m.make=L"SONY";m.model=L"ILCE-7M5";m.cameraSerial=L"body-A";
    m.when=L"2026-09-29 09:06:38";m.subSecond=std::move(fraction);
    m.sequence=frame;m.burstId=group;p->prepare();
    return {p};
}
void recognition(const fs::path& root){
    Stacks stacks(root);
    std::vector<Item> items{shot(L"起飞.ARW",1),shot(L"飞过海湾.ARW",3),shot(L"abc.ARW",2)};
    orderPhotos(items);prepareBurstHashes(items);stacks.rebuild(items,false);
    CHECK(stacks.count()==1&&stacks.get(0)->members.size()==3);
    for(int i=0;i<3;++i)CHECK(items[i].photo->meta.sequence==i+1&&items[i].burstSample.empty());
    std::reverse(items.begin(),items.end());stacks.reverse(items,true);
    CHECK(stacks.count()==1&&stacks.get(0)->members==std::vector<int>{2,1,0});

    auto a=*shot(L"z.ARW",1,L"950").photo,b=*shot(L"a.ARW",2,L"005").photo;
    b.meta.when=L"2026-09-29 09:06:39";
    CHECK(sameBurst(a,b,1));
    b.meta.sequence=4;CHECK(sameBurst(a,b,55)&&!sameBurst(a,b,54));
    b.meta.sequence=1;CHECK(!sameBurst(a,b,500));
    b.meta.sequence=0;CHECK(!sameBurst(a,b,500));
    a.meta.sequence=b.meta.sequence=-1;
    CHECK(sameBurst(a,b,55)&&!sameBurst(a,b,54)&&!sameBurst(b,a,500));
    b.meta.cameraSerial=L"body-B";CHECK(!sameBurst(a,b,500));
    b.meta.cameraSerial=a.meta.cameraSerial;
    b.path=L"其他目录/a.ARW";CHECK(!sameBurst(a,b,500));b.path=L"a.ARW";
    a.meta.burstId=42;b.meta.burstId=43;CHECK(!sameBurst(a,b,500));
    b.meta.burstId=42;CHECK(sameBurst(a,b,1));
    b.meta.when=L"2026-09-29 11:00:00";CHECK(!sameBurst(a,b,500));
    a.meta.when.clear();b.meta.when.clear();CHECK(sameBurst(a,b,1));
    a.meta.burstId=b.meta.burstId=-1;CHECK(!sameBurst(a,b,500));
    items={shot(L"DSC00001.ARW",1),shot(L"DSC00002.ARW",2),
           shot(L"DSC00003.ARW",1),shot(L"DSC00004.ARW",2)};
    orderPhotos(items);stacks.rebuild(items,false);
    CHECK(stacks.count()==2&&stacks.get(0)==stacks.get(1)&&stacks.get(2)==stacks.get(3));
    items={shot(L"z.ARW",1,L"100"),shot(L"single.ARW",0,L"150"),shot(L"a.ARW",2,L"200")};
    stacks.rebuild(items,false);CHECK(!stacks.count());
    items={shot(L"first.ARW",2,L"100",10),shot(L"lost.ARW",-1,L"150"),shot(L"other.ARW",3,L"200",11)};
    stacks.rebuild(items,false);CHECK(stacks.get(0)&&!stacks.get(2));
    items.back()=shot(L"reset.ARW",2,L"200");
    stacks.rebuild(items,false);CHECK(stacks.get(0)&&!stacks.get(2));
    items={shot(L"x.ARW",1,L"20",42),shot(L"z.ARW",1,L"2",43),
           shot(L"a.ARW",2,L"200",43),shot(L"y.ARW",2,L"200",42)};
    orderPhotos(items);stacks.rebuild(items,false);
    CHECK(stacks.count()==2&&stacks.get(0)==stacks.get(1)&&stacks.get(2)==stacks.get(3));
}
void modes(const fs::path& root){
    auto data=root/L"modes";fs::create_directory(data);
    Stacks s(data);
    // Two separate bursts only 100 ms apart and one single frame.
    std::vector<Item> items{shot(L"a.ARW",1,L"100",7),shot(L"b.ARW",2,L"150",7),
        shot(L"c.ARW",1,L"250",8),shot(L"d.ARW",2,L"300",8),shot(L"e.ARW",0,L"350")};
    s.interval=100;s.rebuild(items,false);CHECK(s.count()==2&&!s.get(4));
    s.cover(items,1);s.fold(items,1,false);
    s.mode=StackMode::Time;s.rebuild(items,false);
    CHECK(s.count()==1&&s.get(0)->members.size()==5&&s.get(0)->collapsed&&s.get(0)->cover==0);
    s.interval=99;s.rebuild(items,false);CHECK(s.count()==2&&s.get(2)==s.get(4));
    s.mode=StackMode::Burst;s.rebuild(items,false);
    CHECK(s.count()==2&&s.get(0)->cover==1&&!s.get(0)->collapsed);
    s.mode=StackMode::Time;s.interval=100;s.automatic=false;s.assign(items,{1,2},false);s.rebuild(items,false);
    CHECK(s.count()==1&&s.get(1)->manual&&s.get(1)==s.get(2));
    s.automatic=true;s.rebuild(items,false);
    CHECK(s.get(1)->manual&&s.get(2)!=s.get(3)&&s.get(3)==s.get(4));
    items={shot(L"f.ARW",0,L"000"),shot(L"g.ARW",0,L"050"),shot(L"dir/h.ARW",0,L"055")};
    s.rebuild(items,false);CHECK(s.count()==1&&!s.get(2));
    std::reverse(items.begin(),items.end());s.rebuild(items,true);
    CHECK(s.count()==1&&s.get(1)->members==std::vector<int>{2,1});
    auto unknown=std::make_shared<Photo>(*items[1].photo);unknown->meta.when.clear();
    items[1].photo=unknown;s.rebuild(items,true);CHECK(!s.count());
    auto prefs=root/L"settings";
    {
        Workspace w(prefs);
        CHECK(w.stacks.mode==StackMode::Burst&&w.stacks.interval==500);
        w.run({Command::StackInterval,180});w.run({Command::StackMode,1});
        CHECK(w.stacks.mode==StackMode::Time&&w.stacks.interval==500&&!w.browse.sampleBursts);
        w.run({Command::StackInterval,1750});w.run({Command::StackMode,0});
        CHECK(w.stacks.mode==StackMode::Burst&&w.stacks.interval==180&&w.browse.sampleBursts);
        w.run({Command::StackAuto});w.run({Command::StackMode,1});
        CHECK(!w.stacks.automatic&&w.stacks.interval==1750);
    }
    {
        Workspace w(prefs);
        CHECK(!w.stacks.automatic&&w.stacks.mode==StackMode::Time&&w.stacks.interval==1750);
        w.run({Command::StackMode,0});CHECK(w.stacks.interval==180&&!w.browse.sampleBursts);
    }
}
void resetGroups(const fs::path& root){
    auto dir=root/L"reset";fs::create_directory(dir);
    std::vector<Item> shots{shot(L"a.ARW",1,L"100",1),shot(L"b.ARW",2,L"150",1),
        shot(L"c.ARW",1,L"200",2),shot(L"d.ARW",2,L"250",2),shot(L"e.ARW",0,L"300")};
    std::vector<Item> elsewhere{shot(L"other/x.ARW",0),shot(L"other/y.ARW",0)};
    {
        Stacks s(dir);s.assign(elsewhere,{0,1},false);
        s.assign(shots,{0,1},true);s.assign(shots,{2,3,4},false);s.rebuild(shots,false);
        CHECK(s.count()==1&&!s.get(0)&&s.get(3)->manual);
        s.cover(shots,4);s.fold(shots,2,false);
        s.applyRules(shots,false);s.rebuild(shots,false);
        CHECK(s.count()==2&&s.get(0)==s.get(1)&&s.get(2)==s.get(3)&&!s.get(4));
        s.mode=StackMode::Time;s.interval=50;s.rebuild(shots,false);
        CHECK(s.count()==1&&s.get(0)->members.size()==5);
        s.cover(shots,4);s.fold(shots,0,false);
        auto moved=std::make_shared<Photo>(*shots[3].photo);
        moved->file.id="moved";s.remapIds({{shots[3].photo->file.id,moved->file.id}});
        shots[3].photo=moved;
    }
    {
        Stacks s(dir);s.rebuild(shots,false);
        CHECK(s.count()==2&&!s.get(3)->manual);
        s.automatic=false;s.rebuild(shots,false);
        CHECK(s.count()==1&&s.get(3)->manual&&s.get(3)->cover==4&&!s.get(3)->collapsed);
        s.automatic=true;s.mode=StackMode::Time;s.applyRules(shots,true);s.rebuild(shots,false);
        CHECK(s.count()==1&&s.get(0)->members.size()==5&&s.get(0)->cover==0&&s.get(0)->collapsed);
        s.automatic=false;s.rebuild(shots,false);CHECK(!s.count());
        s.assign(shots,{0,1,2},false);s.rebuild(shots,false);CHECK(s.count()==1);
        s.applyRules(shots,true);s.rebuild(shots,false);CHECK(!s.count());
    }
    Stacks s(dir);s.automatic=false;s.rebuild(shots,false);CHECK(!s.count());
    s.rebuild(elsewhere,false);CHECK(s.count()==1&&s.get(0)->manual);
}
void visibleBadges(const fs::path& root){
    Stacks stacks(root);
    std::vector<Item> items;
    for(int i=0;i<12;++i)items.push_back(shot(std::format(L"series-{}.ARW",i),i%2+1,L"030",i/2));
    stacks.rebuild(items,false);
    std::vector<int> visible;
    stacks.project(items,false,[](auto&){return true;},visible);
    CHECK(visible.size()==6);
    for(int i=0;i<6;++i)CHECK(stacks.get(visible[i])->badgeOrder==i);
    auto firstAndLast=[](const Item& it){return it.photo->meta.burstId==0||it.photo->meta.burstId==5;};
    stacks.fold(items,0,false);
    stacks.project(items,false,firstAndLast,visible);
    CHECK(visible==std::vector<int>{0,1,10});
    CHECK(stacks.get(0)==stacks.get(1)&&stacks.get(0)->badgeOrder==0&&stacks.get(10)->badgeOrder==1);
    std::reverse(items.begin(),items.end());stacks.rebuild(items,true);
    stacks.project(items,true,firstAndLast,visible);
    CHECK(visible==std::vector<int>{1,10,11});
    CHECK(stacks.get(1)->badgeOrder==1&&stacks.get(11)->badgeOrder==0);
}
void largeCatalog(const fs::path& root){
    Workspace ws(root);
    std::vector<Item> rows;
    for(int group=0;group<2050;++group)for(int member=0;member<4;++member){
        auto dir=member==2?L"other":L"风光";
        auto file=std::format(L"series-{}-{}.ARW",group,member);
        rows.push_back(shot(root/dir/file,member+1,L"100",group));
    }
    // A manual override in the middle of a run must invalidate its computed
    // adjacency, as must an interleaved photo from another directory.
    auto& stacks=ws.stacks;
    stacks.assign(rows,{4,5},false);
    stacks.assign(rows,{8,9},true);
    rows[13]=shot(root/L"风光"/L"single.ARW",0,L"100",3);
    rows[16]=shot(root/L"Case"/L"start.ARW",1,L"100",4);
    rows[17]=shot(root/L"case"/L"next.ARW",2,L"100",4);
    stacks.rebuild(rows,false);
    CHECK(stacks.get(0) && stacks.get(0)->members==std::vector<int>{0,1,3});
    CHECK(!stacks.get(2) && stacks.get(4)->manual && !stacks.get(7));
    CHECK(!stacks.get(8) && !stacks.get(9) && !stacks.get(11));
    CHECK(!stacks.get(12) && !stacks.get(13) && !stacks.get(15));
    CHECK(stacks.get(16) && stacks.get(16)==stacks.get(17));
    stacks.cover(rows,3);stacks.fold(rows,0,false);
    for(auto mode:{StackMode::Burst,StackMode::Time}){
        stacks.mode=mode;
        stacks.rebuild(rows,false);
        CHECK(stacks.get(0)!=stacks.get(2));
        CHECK(stacks.get(4)->manual);
        std::reverse(rows.begin(),rows.end());stacks.reverse(rows,true);
        std::vector<int> fast,reference;
        auto all=[](const Item&){return true;};
        stacks.project(rows,true,all,fast);
        auto cover=stacks.get(int(rows.size())-1)->cover;
        stacks.rebuild(rows,true);stacks.project(rows,true,all,reference);
        CHECK(fast==reference && stacks.get(int(rows.size())-1)->cover==cover);
        // More items may have arrived since the initial scan projection.
        stacks.rebuild(std::span(rows).first(300),true);
        stacks.reverse(rows,true);
        stacks.project(rows,true,all,reference);
        CHECK(fast==reference && stacks.get(int(rows.size())-1)->cover==cover);
        int last=int(rows.size())-1;
        CHECK(!stacks.get(last-8) && !stacks.get(last-9));
        CHECK(stacks.get(last-16) && stacks.get(last-16)==stacks.get(last-17));
        if(mode==StackMode::Burst)CHECK(!stacks.get(last-12) && !stacks.get(last-15));
        std::reverse(rows.begin(),rows.end());stacks.reverse(rows,false);
    }
    stacks.mode=StackMode::Burst;
    WorkspaceFixture::verifyProjection(ws,rows);
    auto jpeg=std::make_shared<Photo>();jpeg->path=root/L"other.jpg";jpeg->prepare();
    std::vector<Item> sidecars(4096,Item{jpeg});
    sidecars[0]=shot(root/L"same.ARW",0);
    sidecars[1]=shot(root/L"same.NEF",0);
    Workspace fresh(root/L"replaced");
    WorkspaceFixture::verifySidecarIndex(fresh,std::move(sidecars));
}
void fingerprints(const fs::path& root){
    Stacks stacks(root);
    auto file=[&](const wchar_t* name,char data){
        auto path=root/name;std::ofstream(path,std::ios::binary)<<std::string(65536,data);
        auto it=shot(path,Meta::continuous);
        auto p=std::make_shared<Photo>(*it.photo);p->file=Input(path).version();p->prepare();
        it.photo=p;return it;
    };
    std::vector<Item> items{file(L"任意命名.ARW",'x'),file(L"复制.ARW",'x'),file(L"下一帧.ARW",'y')};
    prepareBurstHashes(items);
    CHECK(items[0].burstSample.size()==32&&items[0].burstSample==items[1].burstSample);
    CHECK(items[1].burstSample!=items[2].burstSample);
    stacks.rebuild(items,false);CHECK(!stacks.get(0)&&stacks.get(1)==stacks.get(2)&&stacks.count()==1);
    for(size_t i=0;i<items.size();++i){
        auto p=std::make_shared<Photo>(*items[i].photo);
        p->meta.sequence=int(i)+1;items[i]={p};
    }
    prepareBurstHashes(items);
    for(auto& it:items)CHECK(it.burstSample.empty());
}
}
int wmain()try{
    Temp scratch;recognition(scratch.path);fingerprints(scratch.path);modes(scratch.path);resetGroups(scratch.path);
    visibleBadges(scratch.path);
    largeCatalog(scratch.path/L"catalog");
    std::cout<<passes<<" burst checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
