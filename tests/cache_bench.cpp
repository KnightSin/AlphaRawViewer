#include "cache_fixture.hpp"
#include "graphics.hpp"
#include "loader.hpp"
#include <psapi.h>
// Opt-in lifetime check. Exercise many evictions under small budgets without
// exhausting system memory or interfering with other GPU workloads.
using namespace test;
namespace c2 {
struct GraphicsFixture {
    static void limit(Graphics& g){g.limit_=24*MiB;}
    static void verifyState(Graphics& g){
        size_t used=0;
        auto inspect=[&](auto& bucket){
            size_t n=0;
            for(auto it=bucket.lru.begin();it!=bucket.lru.end();++it){
                auto& surface=g.images_.at(*it);
                CHECK(surface.position==it && surface.view);
                n+=surface.bytes;
            }
            CHECK(n==bucket.bytes);
            used+=n;
        };
        inspect(g.details_);inspect(g.previews_);
        CHECK(used==g.gpuBytes() && g.images_.size()==g.details_.lru.size()+g.previews_.lru.size());
        CHECK(g.thumbs_.size()==g.recency_.size());
        for(auto it=g.recency_.begin();it!=g.recency_.end();++it){
            auto& s=g.thumbs_.at(*it);
            CHECK(s.position==it && s.bitmap);
        }
    }
    static size_t thumbs(const Graphics& g){return g.thumbs_.size();}
};
}
namespace {
using Weak=std::weak_ptr<const Frame>;
struct Sample { Weak ptr;size_t bytes; };
size_t alive(const std::vector<Sample>& refs){
    size_t total=0;
    for(auto& r:refs)if(!r.ptr.expired())total+=r.bytes;
    return total;
}
void emit(std::string_view stage,int round,Graphics* gpu,ImagePool* pool,size_t alive_bytes){
    auto proc=GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX mem{sizeof(mem)};
    CHECK(GetProcessMemoryInfo(proc,reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&mem),sizeof(mem)));
    DWORD handles=0;CHECK(GetProcessHandleCount(proc,&handles));
    auto gdi=GetGuiResources(proc,GR_GDIOBJECTS),user=GetGuiResources(proc,GR_USEROBJECTS);
    std::cout<<std::format("sample,{},{},{},{},{},{},{},{},{},{},{},{}",stage,round,mem.WorkingSetSize,mem.PrivateUsage,handles,gdi,user,
        gpu?gpu->localVideoBytes():0,gpu?gpu->gpuBytes():0,gpu?GraphicsFixture::thumbs(*gpu):0,pool?pool->bytes():0,alive_bytes)<<std::endl;
}
void run(const PhotoPtr& source,int count){
    std::vector<Sample> previous;
    emit("before",0,nullptr,nullptr,0);
    {
        Graphics gpu(nullptr,192,128,96,true);
        GraphicsFixture::limit(gpu);
        // A whole generation fits the active budget. Every quality exceeds
        // its individual idle target, so each must retire old references.
        ImagePool pool([]{},48*MiB);
        std::array<size_t,3> limits{6*MiB,12*MiB,6*MiB};
        for(int round=1;round<=count;++round){
            // Every generation uses new identities so that hits cannot
            // disguise leaked pixel buffers or obsolete descriptors.
            std::vector<Need> jobs,pin;
            std::vector<Sample> current;
            std::array<size_t,3> sizes{};
            for(auto [q,n]:std::array{std::pair{Quality::Thumb,272},std::pair{Quality::Fast,150},std::pair{Quality::Full,78}}){
                for(int i=0;i<n;i++){
                    auto p=std::make_shared<Photo>(*source);
                    p->cache+=std::format("-lifetime-{}-{}",round,i);
                    jobs.push_back({p,q});
                    if(i==n-1)pin.push_back(jobs.back());
                }
            }
            pool.demand(jobs);
            CHECK(until([&]{return !pool.queued();},90000));
            FramePtr outside;
            gpu.clear();gpu.begin();
            bool grid=true;
            int index=0;
            for(auto& req:jobs){
                auto frame=pool.get(req.photo,req.quality).frame;
                CHECK(frame && !frame->pixels.empty());
                if(!outside && req.quality==Quality::Fast)outside=frame;
                current.push_back({frame,frame->size()});
                sizes[int(req.quality)]+=frame->size();
                if(req.quality==Quality::Thumb){
                    gpu.thumb(*frame,{float((index%20)*9),float((index/20)*8),9,8});
                }else{
                    if(grid){gpu.end();grid=false;gpu.finish();}
                    gpu.image(*frame,gpu.bounds(),gpu.bounds());
                    if(index%12==0 || req.quality!=Quality::Fast)gpu.finish();
                }
                ++index;
            }
            if(grid)gpu.end();
            for(size_t i=0;i<sizes.size();++i)CHECK(sizes[i]>limits[i]);
            gpu.finish();
            GraphicsFixture::verifyState(gpu);
            emit("active",round,&gpu,&pool,alive(current)+alive(previous));
            auto starts=pool.starts();
            auto serial=outside->serial;
            uint8_t r=outside->pixels.at(10);
            pool.demand(pin);
            pool.trimIdle(true);
            pool.trimIdle(false);
            while(gpu.trimIdle()){}
            gpu.finish();
            size_t target=0;
            for(auto& job:pin){
                auto f=pool.get(job.photo,job.quality).frame;
                CHECK(f && f->size()==192*128*4);
                target+=limits[int(job.quality)]/f->size()*f->size();
                CHECK(sizes[int(job.quality)]%f->size()==0);
            }
            // Each quality has a uniform size in this fixture. Validate the
            // precise whole-frame target and the strong owners independently.
            CHECK(until([&]{return pool.bytes()<=target;},8000));
            CHECK(pool.bytes()==target && pool.starts()==starts);
            // The first preview has been evicted, but an outside shared_ptr
            // still owns it. It must stay readable until that owner releases it.
            CHECK(outside->serial==serial && outside->pixels.at(10)==r);
            auto detached=Weak(outside);
            outside.reset();
            CHECK(until([&]{return detached.expired() && alive(previous)==0 && alive(current)==target;},8000));
            CHECK(GraphicsFixture::thumbs(gpu)==256);
            GraphicsFixture::verifyState(gpu);
            previous=std::move(current);
            std::this_thread::sleep_for(90ms);
            CHECK(HeapValidate(GetProcessHeap(),0,nullptr));
            emit("idle",round,&gpu,&pool,alive(previous));
            if(round%8==0 && count>1) {
                std::this_thread::sleep_for(1500ms);
                CHECK(pool.starts()==starts && pool.bytes()==alive(previous));
                emit("rested",round,&gpu,&pool,alive(previous));
            }
        }
        if(count>1) {
            // The shorter observations can include deferred driver work.
            // Observe the same device for another 15 s without evicting more.
            auto starts=pool.starts();
            for(int s=1;s<=15;s++){
                std::this_thread::sleep_for(1s);
                CHECK(pool.starts()==starts && pool.bytes()==alive(previous));
                emit("settle",s,&gpu,&pool,alive(previous));
            }
        }
        pool.stop();
    }
    CHECK(!alive(previous));previous.clear();
    std::this_thread::sleep_for(400ms);
    CHECK(HeapValidate(GetProcessHeap(),0,nullptr));
    emit("destroyed",count,nullptr,nullptr,0);
    std::cout<<"PASS "<<count<<" cycles, "<<passes<<" checks, every tracked frame expired after shutdown"<<std::endl;
}
}
int wmain(int argc,wchar_t** argv)try{
    if(argc<2 || argc>3)throw Problem("Usage: c2_cache_bench rounds [--recreate]");
    int rounds=std::stoi(argv[1]);
    CHECK(rounds>=1 && rounds<=1000);
    bool recreate=argc==3;
    if(recreate && std::wstring_view(argv[2])!=L"--recreate")throw Problem("Unknown benchmark option");
    verify(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM");
    Temp tmp;
    auto file=tmp.path/L"input.jpg";
    cacheJpeg(file);
    auto source=inspect(file);
    std::cout<<"type,phase,iteration,working_bytes,private_bytes,handles,gdi,user,local_vram_bytes,texture_bytes,thumbs,cache_bytes,live_bytes"<<std::endl;
    if(recreate){
        for(int i=1;i<=rounds;i++){
            std::cout<<"# device,"<<i<<std::endl;
            run(source,1);
        }
    }else run(source,rounds);
    CoUninitialize();return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
