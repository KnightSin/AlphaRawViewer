#include "fixtures.hpp"
#include "workspace.hpp"
#include <psapi.h>
using namespace test;
namespace {
uint64_t cpu(){
    FILETIME start,end,k,u;CHECK(GetProcessTimes(GetCurrentProcess(),&start,&end,&k,&u));return ticks(k)+ticks(u);
}
uint64_t memory(){
    PROCESS_MEMORY_COUNTERS_EX c{sizeof(c)};
    CHECK(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c),sizeof(c)));
    return c.PrivateUsage;
}
template<class F> void measure(std::string_view name,int count,F execute){
    auto ram=memory(),before=cpu();auto start=Clock::now();
    execute();
    double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    double cores=(cpu()-before)/(ms*10000.);
    auto now=memory();
    std::cout<<std::format("{},{},{:.3f},{:.2f},{:.2f},{:.2f},{:.2f}\n",name,count,ms,count*1000/ms,
        cores*100/GetActiveProcessorCount(ALL_PROCESSOR_GROUPS),now/double(MiB),(double(now)-ram)/MiB)<<std::flush;
}
std::string read(const fs::path& f){
    std::ifstream in(f,std::ios::binary);return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
void large(const fs::path& root){
    Temp tmp;
    auto body=read(root/L"xmp-probe"/L"angle5.xmp");
    auto data=readMetadata(body);
    CHECK(data.crop.valid()&&data.lens);
    constexpr int n=10000;
    std::vector<PhotoPtr> images;images.reserve(n);
    std::cout<<"phase,count,wall_ms,per_second,cpu_pct,private_end_MiB,private_delta_MiB\n";
    measure("prepare_real_xmp_copies",n,[&]{
        for(int i=0;i<n;++i){
            auto p=std::make_shared<Photo>();
            p->meta.raw=true;p->meta.width=7008;p->meta.height=4672;
            p->path=tmp.path/std::format(L"DSC{:05}.ARW",i);
            std::ofstream(p->path)<<"synthetic raw identity only";
            p->file=Input(p->path).version();p->prepare();
            std::ofstream(sidecar(p->path),std::ios::binary)<<body;
            images.push_back(p);
        }
    });
    for(bool warm:{false,true}){
        XmpSync sync(tmp.path);
        measure(warm?"cached_xmp":"cold_xmp",n,[&]{
            for(auto& p:images)sync.submit(p,{});
            sync.flush(true);
            auto replies=sync.take();
            CHECK(replies.size()==n);
            for(auto& r:replies)CHECK(r.problem.empty()&&r.external==data);
        });
        CHECK(sync.parsed==(warm?0:n));CHECK(sync.hits==(warm?n:0));
        std::cout<<"# parses "<<sync.parsed<<", hits "<<sync.hits<<", bytes each "<<body.size()<<std::endl;
        if(!warm)continue;
        auto next=data;
        next.rating=5;next.label="绿色";next.flag=-1;next.crop={{.1f,.1f,.8f,.8f},0};
        std::vector<double> latency;
        measure("patch_lr_all_four",500,[&]{
            for(int i=0;i<500;++i){
                auto start=Clock::now();
                sync.submit(images[i],next,SyncOp::Edit,data,AllFields);
                latency.push_back(std::chrono::duration<double,std::micro>(Clock::now()-start).count());
            }
            sync.flush(true);
            auto replies=sync.take();CHECK(replies.size()==500&&sync.writes==500);
            for(auto& r:replies)CHECK(r.problem.empty()&&r.external.diff(next)==0);
        });
        std::sort(latency.begin(),latency.end());
        std::cout<<std::format("# 4-field edit submit p50 {:.2f} us, p95 {:.2f} us, p99 {:.2f} us\n",latency[250],latency[475],latency[495]);
    }
}
void matrix(const fs::path& root){
    auto dir=root/L"xmp-probe";
    const char* names[]{"none0u","red1p","yellow2x","green3u","blue4p","none5x","purple0u","fixed","angle5","portrait","reset","free"};
    auto shot=inspect(root/L"6868.ARW");
    auto meta=shot->meta;LabelSet labels;
    for(auto name:names){
        auto value=readMetadata(read(dir/(std::string(name)+".xmp")));
        auto b=decodeCrop(value,meta);
        std::cout<<std::format("{} rating {} label {} pick {} crop {:.5f} x {:.5f} angle {} protected {}\n",
            name,value.rating,labels.index(value.label),value.flag,b.rect.w*meta.width,b.rect.h*meta.height,-b.angle,value.warped)<<std::flush;
        CHECK(!value.warped);
        auto back=value;back.crop=encodeCrop(b,meta,value.orientation);
        CHECK(!back.diff(value));
        if(name==std::string("angle5"))CHECK(std::abs(b.rect.w/b.rect.h-1)<.001f);
    }
    Temp tmp;
    auto raw=tmp.path/L"sample.ARW";
    fs::copy_file(root/L"6868.ARW",raw);
    auto p=inspect(raw);auto file=sidecar(raw);
    fs::create_directories(dir/L"out");
    XmpSync sync(tmp.path);
    Crop crops[]{{},{{.1f,.21f,.7f,.62f}},{{.2f,.2f,.6f,.6f}},{{.22f,.22f,.56f,.56f},-5.f},
        {{.3f,.05f,.4f,.9f}},{{.3f,.2f,.4f,.6f}},{{.3f,.3f,.4f,.4f},2.5f}};
    for(int i=0;i<7;++i){
        auto xml=i==6?std::string{}:read(dir/(i?L"reset.xmp":L"angle5.xmp"));
        if(i==4)xml.replace(xml.find("tiff:Orientation=\"1\""),20,"tiff:Orientation=\"6\"");
        if(i==6)fs::remove(file);else std::ofstream(file,std::ios::binary)<<xml;
        auto before=xml.empty()?Metadata{}:readMetadata(xml);auto next=before;
        next.rating=i%6;next.flag=(i%3==0?0:i%3==1?1:-1);next.label=labels.name(i%6);
        next.crop=encodeCrop(crops[i],meta,next.orientation);
        sync.submit(p,next,SyncOp::Edit,before,AllFields);sync.flush();
        auto replies=sync.take();
        CHECK(replies.size()==1);
        if(!replies[0].problem.empty())throw Problem(utf8(replies[0].problem));
        auto after=readMetadata(read(file));
        CHECK((!next.diff(after)||(i==0&&next.diff(after)==Rating&&after.rating==-2)));
        fs::copy_file(file,dir/L"out"/std::format(L"case{}.xmp",i),fs::copy_options::overwrite_existing);
    }
}
void interop(const fs::path& fixtures){
    // Local, opt-in Lightroom integration. Refuse everything except a separate,
    // byte-identical copy of the public 6868 sample, in our dedicated fixture folder.
    auto gallery=fixtures/L"lr-interchange",raw=gallery/L"C2TEST.ARW",file=sidecar(raw);
    CHECK(fs::is_regular_file(raw)&&fs::hard_link_count(raw)==1 && read(raw)==read(fixtures/L"6868.ARW"));
    Temp tmp;
    Workspace m(tmp.path);
    m.open({raw,Source::Folder,{},false,true});
    CHECK(until([&]{m.tick();return m.frame&&!m.scanning;}));
    m.xmp.flush(true);m.tick();m.shown(true);
    CHECK(!m.problemCount());
    std::cout<<"AlphaRawViewer read "<<m.mark().stars<<" stars\n";
    if(!fs::exists(file)){
        m.run({Command::Stars,2});m.xmp.flush(true);m.tick();
        CHECK(readRating(read(file)).value==2);
        std::cout<<"AlphaRawViewer created sidecar with 2 stars\n";
    }else{
        auto old=read(file);
        CHECK(readRating(old).value==4 && m.mark().stars==4);
        m.run({Command::Stars,5});m.xmp.flush(true);m.tick();
        auto current=read(file);CHECK(current.size()==old.size()&&readRating(current).value==5);
        int changed=0;for(size_t i=0;i<old.size();++i)changed+=old[i]!=current[i];
        CHECK(changed==1&&ratedXml(current,4)==old&&read(raw)==read(fixtures/L"6868.ARW"));
        std::cout<<"Lightroom XMP bytes "<<old.size()<<", AlphaRawViewer changed 1 byte, 4 to 5. Original unchanged.\n";
    }
}
// Re-run the current XML writer against the saved two sides of the real
// Lightroom round trip entirely in memory. Never reopen the catalog here.
void verifyInterop(const fs::path& fixtures){
    auto gallery=fixtures/L"lr-interchange";
    auto before=read(fixtures/L"C2TEST-before.xmp");
    auto after=read(gallery/L"C2TEST.xmp");
    CHECK(readRating(before).value==4 && readRating(after).value==5);
    CHECK(ratedXml(before,5)==after && ratedXml(after,4)==before);
    CHECK(before.size()==after.size());
    size_t delta=0;
    for(size_t i=0;i<before.size();++i)delta+=before[i]!=after[i];
    CHECK(delta==1);
    auto sample=read(fixtures/L"6868.ARW");
    CHECK(!sample.empty() && sample==read(gallery/L"C2TEST.ARW"));
    std::cout<<"Current writer in memory: Lightroom XMP "<<before.size()
        <<" bytes, "<<delta<<" changed byte, reversible. ARW "<<sample.size()<<" bytes, exact match.\n";
}
std::vector<Item> syntheticShots(const fs::path& folder,int n,bool searchable){
    std::vector<Item> shots;
    shots.reserve(n);
    for(int i=0;i<n;++i){
        auto p=std::make_shared<Photo>();
        p->file.id=std::to_string(i);p->meta.model=L"ILCE-7CM2";p->meta.make=L"SONY";
        p->meta.raw=true;p->meta.when=L"2026-12-27 15:30:25";p->meta.sequence=i%10+1;
        p->meta.subSecond=std::to_wstring(100+80*(i%10));
        p->path=folder/std::format(L"DSC{:06}.ARW",i);
        if(searchable){p->file.size=i+1;p->prepare();}
        shots.push_back({p});
    }
    return shots;
}
void stress(){
    Temp tmp;
    Stacks stacks(tmp.path);
    constexpr int n=100000,files=2000;
    auto shots=syntheticShots(tmp.path,n,false);
    std::cout<<"phase,count,wall_ms,per_second,cpu_pct,private_end_MiB,private_delta_MiB\n";
    std::vector<int> result;
    measure("group_camera",n,[&]{
        stacks.rebuild(shots,false);
        stacks.project(shots,false,[](auto&){return true;},result);
        CHECK(result.size()==n/10);
    });
    for(auto& shot:shots)std::const_pointer_cast<Photo>(shot.photo)->meta.sequence=-1;
    measure("group_fallback",n,[&]{
        stacks.rebuild(shots,false);stacks.project(shots,false,[](auto&){return true;},result);
        CHECK(result.size()==n/10);
    });
    for(int i=0;i<files;++i){
        auto p=std::const_pointer_cast<Photo>(shots[i].photo);
        std::ofstream(p->path)<<"synthetic file identity fixture only";
        p->file=Input(p->path).version();p->prepare();
    }
    XmpSync sync(tmp.path);
    std::vector<double> times;
    measure("coalesced_edits",files*5,[&]{
        for(int i=0;i<files;++i)for(int j=1;j<=5;++j){
            auto t=Clock::now();sync.enqueue(shots[i].photo,j,SyncOp::Edit,j-1);
            times.push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());
        }
    });
    measure("create_and_flush",files,[&]{sync.flush(true);});
    CHECK(sync.writes==files&&sync.take().size()==files);
    measure("replace_and_flush",files,[&]{
        for(int i=0;i<files;++i)sync.enqueue(shots[i].photo,3,SyncOp::Edit,5);
        sync.flush(true);
    });
    CHECK(sync.writes==files*2&&sync.take().size()==files);
    auto parses=sync.parsed.load();
    measure("cached_reopen",files,[&]{
        for(int i=0;i<files;++i)sync.enqueue(shots[i].photo,3);
        sync.flush(true);
    });
    CHECK(sync.parsed==parses);
    std::sort(times.begin(),times.end());
    std::cout<<std::format("# Enqueue p50 {:.3f} us p95 {:.3f} us p99 {:.3f} us, {} writes, cached XML parses 0\n",
        times[times.size()/2],times[times.size()*95/100],times[times.size()*99/100],sync.writes.load());
}
}
namespace c2 {
struct WorkspaceFixture {
    static void timeline(int count){
        Temp tmp;
        Workspace m(tmp.path/L"db");
        m.items_=syntheticShots(tmp.path,count,true);
        auto& shots=m.items_;
        measure("rebuild",count,[&]{m.stacks.rebuild(shots,false);});
        measure("project",count,[&]{m.project();});
        CHECK(m.count()==count/10 && m.stacks.count()==count/10);
        auto first=m.item(0)->photo;
        m.state.grid=true;
        measure("reverse",count,[&]{m.run({Command::Sort});});
        CHECK(m.item(m.count()-1)->photo==first);
        measure("reverse2",count,[&]{m.run({Command::Sort});});
        CHECK(m.item(0)->photo==first);
        // Time the scanner's work separately from the UI. No actual RAW or
        // sidecar files are created, and no edits are submitted.
        measure("index_worker",count,[&]{m.bySidecar_=m.indexSidecars(shots);});
        CHECK(m.bySidecar_.size()==shots.size());
        measure("watch",count,[&]{m.watchRatings(true);});
        measure("cancel",count,[&]{m.xmp.cancelChecks();});
        measure("release_ui",count,[&]{m.retireCatalog(shots,m.bySidecar_);});
        CHECK(shots.empty() && m.bySidecar_.empty());
    }
};
}
int wmain(int argc,wchar_t** argv)try{
    if(argc==2 && std::wstring_view(argv[1])==L"--timeline"){
        std::cout<<"phase,count,wall_ms,per_second,cpu_pct,private_end_MiB,private_delta_MiB\n";
        for(int n:{2500,10000,100000})WorkspaceFixture::timeline(n);
    }
    else if(argc==3 && std::wstring_view(argv[1])==L"--large")large(absolutePath(argv[2]));
    else if(argc==3 && std::wstring_view(argv[1])==L"--matrix")matrix(absolutePath(argv[2]));
    else if(argc==3 && std::wstring_view(argv[1])==L"--lightroom")interop(absolutePath(argv[2]));
    else if(argc==3 && std::wstring_view(argv[1])==L"--verify-lightroom")verifyInterop(absolutePath(argv[2]));
    else stress();
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
