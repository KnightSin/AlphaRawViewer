#include "fixtures.hpp"
#include "workspace.hpp"

using namespace test;
namespace c2 {
struct WorkspaceFixture {
    static void pacing(const fs::path& data,const PhotoPtr& photo){
        Workspace m(data,{},512*MiB);
        m.items_.push_back({photo});
        m.project();m.index_=0;
        m.state.develop=true;
        // Simulate a 12 Hz wheel without relying on Windows timer precision.
        m.lastSelection_=Clock::now()-83ms;
        m.changed(false);
        CHECK(m.rapidNavigation() && !m.settled());
        CHECK(until([&]{return m.images.queued()==0;}));
        CHECK(m.images.get(photo,Quality::Fast).frame);
        auto starts=m.images.starts();
        CHECK(!starts[int(Quality::Full)] && !starts[int(Quality::Develop)]);
        // No new key arrives. The timer must resume the selected photo even
        // when there is no decoder notification left to wake the window.
        m.settled_=Clock::now();
        m.tick();
        CHECK(!m.rapidNavigation() && m.settled());
        CHECK(until([&]{return m.images.starts()[int(Quality::Develop)]==1;}));
    }
};
}
static void marks(const fs::path& data) {
    Photo raw;raw.path=L"风景.ARW";raw.meta.raw=true;raw.file.id="one";
    Photo another=raw;another.file.id="two";
    Photo jpeg=raw;jpeg.meta.raw=false;
    fs::path backup;
    {
        MarkStore store(data);
        CHECK(store.count()==0);
        CHECK(store.get(raw)==Mark{});
        rejected([&]{store.set(jpeg,{1,1,0});});
        rejected([&]{store.set(raw,{6,0,0});});
        for(int i=0;i<3000;i++) store.set(raw,{i%6,(i/6)%6,(i%3)-1});
        store.set(raw,{4,3,1});
        CHECK(store.get(raw)==Mark{4,3,1});
        store.setting("recent",L"目录");
        backup=store.backup();
        CHECK(fs::file_size(backup)>0);
        store.set(raw,{});
        store.set(another,{2,1,-1});
    }
    {
        MarkStore store(data);
        CHECK(store.get(raw)==Mark{});
        CHECK(store.get(another)==Mark{2,1,-1});
        CHECK(store.setting("recent")==L"目录");
        CHECK(store.restore(backup)==1);
        CHECK(store.get(raw)==Mark{4,3,1});
        CHECK(store.count()==2);
        rejected([&]{store.restore(data/L"marks.sqlite3");});
        std::ofstream(data/L"invalid.sqlite3")<<"Invalid file";
        rejected([&]{store.restore(data/L"invalid.sqlite3");});
        CHECK(store.count()==2);
        CHECK(!store.saving() && store.flush());
    }
}
static void gallery(const fs::path& src,const fs::path& root) {
    auto folder=root/L"影集",db=root/L"data",child=folder/L"2026";
    makeGallery(src,folder);
    fs::create_directory(child);
    fs::copy_file(folder/L"DSC02415.ARW",child/L"更名.arw");
    fs::copy_file(folder/L"旁观.jpeg",folder/L"错误.ARW");
    fs::copy_file(folder/L"旁观.jpeg",child/L"旁观.JPEG");
    fs::create_directories(folder/L"空");
    auto run=[&](const Browse& b){
        std::vector<Message> messages;
        scan(b,42,db,{},[&](Message&& m){messages.push_back(std::move(m));});
        CHECK(!messages.empty() && messages.back().type==Update::Complete);
        for(auto& m:messages)CHECK(m.sequence==42 && m.info.warning.empty());
        return messages;
    };
    auto dir=run({folder});
    auto& list=dir.back().items;
    CHECK(list.size()==5 && dir.back().info.rejected==1);
    size_t pairs=0;
    Filter filter;filter.query=L"dsc024";filter.stars=3;filter.paired=true;filter.color=2;filter.toggleFlag(1);
    for(auto& entry:list) {
        CHECK(entry.photo->meta.raw);
        CHECK(!filter.match(entry,{4,1,1}) && !filter.match(entry,{2,2,1}) && !filter.match(entry,{3,2,-1}));
        if(entry.companion.empty()) {CHECK(!filter.match(entry,{4,2,1}));continue;}
        ++pairs;
        CHECK(filter.match(entry,{4,2,1}));
        auto combined=filter;
        combined.toggleFlag(0);
        CHECK(combined.match(entry,{4,2,1})&&combined.match(entry,{3,2,0})&&!combined.match(entry,{5,2,-1}));
        CHECK(!combined.match(entry,{2,2,0})&&!combined.match(entry,{4,1,1}));
        CHECK(!combined.match({entry.photo},{4,2,0}));
        combined.query=L"never-matches";
        CHECK(!combined.match(entry,{5,2,1})&&!combined.match(entry,{5,2,0}));
        CHECK(matchesPair(*entry.photo,*inspect(entry.companion)));
        CHECK(!matchesPair(*entry.photo,*inspect(folder/L"旁观.jpeg")));
    }
    CHECK(pairs==1);
    auto direct=run({folder/L"DSC02417.ARW"});
    CHECK(direct.front().type==Update::First && direct.front().items.size()==1);
    CHECK(direct.back().items.size()==5);
    Browse refresh{folder,Source::Folder,{},true,false};
    CHECK(run(refresh).back().items.size()==5);
    // Refresh retains only explicitly linked moves, without scanning their folders.
    refresh.linked={child/L"更名.arw"};
    auto linked=run(refresh);
    CHECK(linked.back().items.size()==6&&linked.back().info.directories==1);
    refresh.includeSubfolders=true;
    auto nested=run(refresh);
    CHECK(nested.back().items.size()==6&&nested.back().info.directories==3);
    CHECK(std::ranges::count_if(nested.back().items,[&](auto& it){return it.photo->path==refresh.linked.front();})==1);
    refresh.linked.clear();
    CHECK(run(refresh).back().items.size()==6);
    Browse nestedJpeg{folder/L"旁观.jpeg"};nestedJpeg.includeSubfolders=true;
    auto allJpegs=run(nestedJpeg);
    CHECK(allJpegs.back().source==Source::Jpeg&&allJpegs.back().items.size()==3);
    CHECK(run({folder}).back().items.size()==5);
    auto jpg=run({folder/L"旁观.jpeg"});
    CHECK(jpg.front().source==Source::Jpeg && jpg.back().items.size()==2);
    CHECK(run({folder/L"空"}).back().items.empty());
    Browse library{{},Source::Library,{folder}};
    auto scan1=run(library);
    CHECK(scan1.back().items.size()==6 && scan1.back().info.reused==0);
    auto scan2=run(library);
    CHECK(scan2.front().type==Update::Cache && scan2.back().info.reused==6);
    for(size_t i=0;i<6;i++) {
        auto pa=scan1.back().items[i].photo,pb=scan2.back().items[i].photo;
        CHECK(pa->file==pb->file && pa->path==pb->path && pa->meta.focus.x==pb->meta.focus.x);
        CHECK(pa->search==pb->search && pa->meta.iso==pb->meta.iso && pa->meta.lens==pb->meta.lens);
    }
    library.refresh=true;
    CHECK(run(library).back().info.reused==0);
    auto original=child/L"更名.arw",renamed=child/L"改过名称.ArW";
    auto p=inspect(original);
    {
        MarkStore store(db);
        store.set(*p,{5,4,1});
        fs::rename(original,renamed);
        CHECK(store.get(*inspect(renamed))==Mark{5,4,1});
        CHECK(store.get(*inspect(folder/L"DSC02415.ARW"))==Mark{});
    }
    rejected([&]{decode(*p,Quality::Fast);});
    library.refresh=false;
    auto updated=run(library);
    CHECK(updated.back().info.reused==5 && updated.back().items.size()==6);
    CHECK(run(library).back().info.reused==6);
    auto second=root/L"次盘",third=root/L"读卡器";
    fs::create_directories(second/L"2025"/L"人像");
    fs::create_directory(third);
    fs::copy_file(src/L"6868.ARW",second/L"2025"/L"人像"/L"新相片.ArW");
    fs::copy_file(src/L"6866.ARW",third/L"相片.ARW");
    fs::copy_file(folder/L"旁观.jpeg",third/L"相片.JPG");
    Browse drives{{},Source::Library,{folder,second,third}};
    auto merged=run(drives);
    CHECK(merged.back().info.reused==6 && merged.back().items.size()==8);
    CHECK(merged.front().type==Update::Cache && merged.front().items.size()==6);
    CHECK(run(drives).back().info.reused==8);
    fs::rename(third,root/L"离线");
    auto offline=run(drives);
    CHECK(offline.back().items.size()==7 && offline.back().info.unreadable==1);
    fs::rename(root/L"离线",third);
    CHECK(run(drives).back().items.size()==8);
    int batches=0;
    bool cutoff=false;
    try {
        scan(drives,17,db,[&]{return cutoff;},[&](Message&& m){
            batches++;
            if(m.type==Update::Cache)cutoff=true;
        });
    }catch(const Cancelled&){}
    CHECK(cutoff && batches==1);CHECK(run(drives).back().items.size()==8);
    bool cancelled=false;
    try{scan(library,13,db,[]{return true;},[](Message&&){});}
    catch(const Cancelled&){cancelled=true;}
    CHECK(cancelled);
    WorkspaceFixture::pacing(root/L"pacing",inspect(second/L"2025"/L"人像"/L"新相片.ArW"));
    std::atomic_uint notifications=0;
    {
        ImagePool loader([&]{++notifications;},64*MiB);
        auto a=list.front().photo,b=list.back().photo;
        for(int i=0;i<80;i++) loader.demand({{i%2 ? a : b,Quality::Fast}});
        loader.demand({{a,Quality::Fast},{b,Quality::Thumb},{p,Quality::Fast}});
        CHECK(until([&]{return !loader.queued() && notifications.load()>=3;}));
        CHECK(loader.get(a,Quality::Fast).frame && loader.get(b,Quality::Thumb).frame);
        CHECK(loader.get(p,Quality::Fast).ready() && !loader.get(p,Quality::Fast).frame);
        CHECK(loader.bytes()>0 && loader.bytes()<64*MiB);
        loader.clearFailures();
        CHECK(!loader.get(p,Quality::Fast).ready());
    }
    notifications=0;
    {
        ImagePool loader([&]{++notifications;},64*MiB);
        auto a=list.front().photo,b=list.back().photo;
        loader.demand({{a,Quality::Fast,false,false},{b,Quality::Full,true}});
        CHECK(until([&]{return !loader.queued();}));
        CHECK(loader.get(a,Quality::Fast).frame && !loader.get(b,Quality::Full).ready());
        CHECK(loader.starts()[int(Quality::Full)]==0);
        // One visible request must win over an overlapping silent prefetch,
        // with no duplicate decode and no wake for an off-screen thumbnail.
        loader.demand({{b,Quality::Thumb,false,false},{a,Quality::Thumb,false,false},{a,Quality::Thumb}});
        CHECK(until([&]{return !loader.queued() && notifications.load();}));
        CHECK(loader.get(a,Quality::Thumb).frame && loader.get(b,Quality::Thumb).frame);
        CHECK(loader.starts()[int(Quality::Thumb)]==2);
    }
    CHECK(notifications==1);
    std::atomic_uint64_t completed=0,changed=0;
    {
        Browser watch(db,[&](Message&& m){
            if(m.type==Update::Complete) completed=m.sequence;
            if(m.type==Update::Changed) changed=m.sequence;
        });
        for(int i=0;i<20;i++) watch.open(library);
        auto seq=watch.open({folder});
        CHECK(until([&]{return completed==seq;}));
        for(int i=0;i<8 && changed==0;i++) {
            std::this_thread::sleep_for(25ms);
            std::ofstream(folder/L"新建.arw",std::ios::app)<<"data";
        }
        CHECK(until([&]{return changed==seq;}));
        refresh.live=true;
        seq=watch.open(refresh);
        CHECK(until([&]{return completed==seq;}));
        for(int i=0;i<8&&changed!=seq;++i){
            std::this_thread::sleep_for(25ms);
            std::ofstream(child/L"子目录新增.arw",std::ios::app)<<"data";
        }
        CHECK(until([&]{return changed==seq;}));
        seq=watch.open(nestedJpeg);
        CHECK(until([&]{return completed==seq;}));
        for(int i=0;i<8&&changed!=seq;++i){
            std::this_thread::sleep_for(25ms);
            std::ofstream(child/L"新增独立照片.jpeg",std::ios::app)<<"data";
        }
        CHECK(until([&]{return changed==seq;}));
        seq=watch.open({child});
        CHECK(until([&]{return completed==seq;}));
        seq=watch.open({folder});
        CHECK(until([&]{return completed==seq;}));
    }
}
int wmain(int argc,wchar_t** argv) try {
    Temp temp;
    marks(temp.path/L"marks");
    if(argc>1) gallery(argv[1],temp.path);
    std::cout<<"Library and storage checks passed: "<<passes<<"\n";
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
