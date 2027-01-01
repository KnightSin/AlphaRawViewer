#pragma once
#include "loader.hpp"
#include <fstream>
#include <iostream>
#include <set>
#ifdef _WIN32
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

// Shared by the two native front ends. Only the test process owns this state.
namespace perf {
using namespace c2;
constexpr int count=36,steps=count-1,actions=4*steps,large=10000;
inline double ms(Clock::time_point start){
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}
inline void require(bool ok,const char* msg){if(!ok)throw Problem(msg);}
inline size_t peak(){
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS p{sizeof p};
    require(GetProcessMemoryInfo(GetCurrentProcess(),&p,sizeof p),"process memory");
    return p.PeakWorkingSetSize;
#else
    rusage usage{};
    require(getrusage(RUSAGE_SELF,&usage)==0,"getrusage");
    return usage.ru_maxrss;
#endif
}
inline void metric(const char* key,int i,double value){
    std::cout<<std::format("METRIC,{},{},{:.6f}\n",key,i,value);
}
inline void verifyScan(const std::vector<PhotoPtr>& items,bool raw,int errors,double first=0,double total=0){
    require(items.size()==large && errors==4,"incorrect scan counts");
    std::set<fs::path> paths;
    std::set<std::string> ids;
    for(auto& p:items){
        require(p->meta.raw==raw && p->meta.width>0,"invalid entry");
        paths.insert(p->path.filename());
        ids.insert(p->file.id);
    }
    for(int i=0;i<large;++i)
        require(paths.contains(fs::path(std::format("p{:05}.{}",i,raw?(i%2?"CR3":"NEF"):"jpg"))),"missing path");
    require(ids.size()==(raw?20:large),"unexpected file identities");
    if(!total)return;
    require(first>0 && first<=total,"first publication");
    metric("first_ms",0,first);
    metric("scan_ms",0,total);
    metric("peak_mib",0,double(peak())/MiB);
    std::cout<<"Validated "<<items.size()<<" paths, "<<ids.size()<<" IDs, "<<errors<<" rejects\n";
}

class Navigation {
    std::atomic_int goal_{-1};
    Clock::time_point sent_,first_;
    std::vector<double> times_;
    std::atomic_bool stopped_{false};
    std::thread keys_;
public:
#ifdef __APPLE__
    // Only the separate macOS saturation run opts out of pacing. Set once
    // before the input thread starts. Keep one confirmed photo per key.
    bool unpaced=false;
    // The sender reads these on its own thread and posts the values by
    // copy. Never change the deadline or the polling interval for timing.
    Clock::time_point observed{},deadline{};
#endif
    std::vector<PhotoPtr> expected;
    explicit Navigation(const fs::path& root){
        std::set<std::string> ids;
        for(auto& entry:fs::directory_iterator(root)){
            auto photo=inspect(entry.path());
            ids.insert(photo->file.id);
            expected.push_back(std::move(photo));
        }
        require(ids.size()==count && expected.size()==count,"navigation must use independent files");
        std::sort(expected.begin(),expected.end(),earlier);
        times_.reserve(actions);
    }
    ~Navigation(){
        stopped_=true;
        if(keys_.joinable())keys_.join();
    }
    bool started() const{return keys_.joinable();}
    // One outstanding key. Use a release/acquire handoff for its timestamp.
    void start(std::function<void(bool)> post){
        keys_=std::thread([this,post]{
            // Allow the initial selection to settle for one interval. The first
            // timed key still starts with only the normal browser prefetch.
            auto next=Clock::now()+16667us;
            for(int i=0;i<actions;++i){
                if(stopped_.load())return;
#ifdef __APPLE__
                observed=Clock::now();
                deadline=i && unpaced?observed:next;
                if(!i || !unpaced)
#endif
                    std::this_thread::sleep_until(next);
                bool forward=(i/steps)%2==0;
                int offset=i%steps+1;
                sent_=Clock::now();
                if(!i)first_=sent_;
                next=std::max(next+16667us,sent_);
                goal_.store(forward?offset:steps-offset,std::memory_order_release);
                post(forward);
                while(goal_.load(std::memory_order_acquire)>=0){
                    if(stopped_.load())return;
                    if(ms(sent_)>5000){std::cerr<<"No submitted frame at step "<<i<<std::endl;std::exit(2);}
                    std::this_thread::sleep_for(200us);
                }
            }
        });
    }
    bool presented(int index,const PhotoPtr& p,const FramePtr& frame,ImagePool& pool){
        int target=goal_.load(std::memory_order_acquire);
        if(target<0 || target!=index)return false;
        double elapsed=ms(sent_);
        auto& wanted=expected.at(target);
        require(p->path==wanted->path && p->meta.model==wanted->meta.model &&
                p->meta.width==wanted->meta.width && frame && frame==pool.get(p,frame->quality).frame,
                "incorrect submitted preview");
        times_.push_back(elapsed);
        goal_.store(-1,std::memory_order_release);
        if(times_.size()!=actions)return false;
        metric("elapsed_ms",0,ms(first_));
        metric("peak_mib",0,double(peak())/MiB);
        metric("cpu_cache_mib",0,double(pool.bytes())/MiB);
        metric("fast_starts",0,double(pool.starts()[int(Quality::Fast)]));
        for(int i=0;i<actions;++i)metric("key_ms",i,times_[i]);
        std::cout<<"Validated "<<actions<<" consecutive selections"<<std::endl;
        return true;
    }
    void decodeOnly(){
        for(int i=0;i<count;++i){
            auto start=Clock::now();
            auto frame=decode(*expected[i],Quality::Fast);
            double elapsed=ms(start);
            require(frame && frame->w==(expected[i]->meta.brand()==Brand::Nikon?2128:1620),"preview size");
            metric("decode_ms",i,elapsed);
        }
    }
};
} // namespace perf
