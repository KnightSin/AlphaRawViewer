#pragma once
#if defined(ALPHA_TRACE) || (defined(ALPHA_METAL_COUNTS) && defined(__arm64__))
// Cumulative through the final submission. Increment on the main thread
// only, with no timestamps, extra listeners or changes to command lifetime.
namespace probe {
inline int listening=0,signaled=0,immediate=0,driverTotal=0;
}
#endif
#ifdef ALPHA_TRACE
#include "core.hpp"
#include <iostream>
#include <atomic>
// The diagnostic executable records input and encoding on the main thread.
// Driver callbacks only publish timing values into fixed, process-lifetime cells.
namespace probe {
using namespace c2;
using Time=Clock::time_point;
#if defined(__arm64__)
inline Time warmupStart{};
inline std::atomic<double> warmupMips{-1},warmupDone{-1};
#endif
// Track the first 16 submissions including the first image before any input.
// Keep only scalars here, never references to command buffers or drawables.
struct Command {
    Time submit{};
    std::atomic<double> scheduled{-1},completed{-1},gpu{-1},presented{-1},callback{-1};
    std::atomic<double> beforeGpu{-1},afterGpu{-1};
    std::atomic<int> success{-1};
};
inline std::array<Command,16> commands{};
inline int issued=0,fallback=0,deferred=0,resumed=0,coalesced=0,prioritized=0,confirmed=0;
inline int signals=0,followed=0;
inline std::atomic<int> completed{0};
// Only the main queue reads or changes this state. A driver completion
// captures its own timestamp by value before enqueuing the numeric ticket.
struct Retry {
    uint64_t ticket=0;
    Time registered{};
    double busy=0,dispatch=0,wakeGpu=-1,wakeLag=-1;
    void request(uint64_t id,Time start){
        if(ticket!=id)*this={id};
        if(registered==Time{})registered=start;
    }
    void notify(uint64_t id,Time completedAt,double gpu,double lag){
        if(ticket!=id || registered==Time{} || completedAt<registered)return;
        busy+=std::chrono::duration<double,std::milli>(completedAt-registered).count();
        dispatch+=std::chrono::duration<double,std::milli>(Clock::now()-completedAt).count();
        wakeGpu=gpu;
        wakeLag=lag;
        registered={};
    }
};
inline Retry retry;
struct Stages {
    Time begin{},drawable{},allocation{},upload{},mipmaps{},encoding{},present{},commit{};
    int submitted=0,finished=0,after=0;
    size_t updates=0,copies=0;
    unsigned levels=0;
    int deferred=0,resumed=0,coalesced=0,prioritized=0,confirmed=0;
    int signals=0,listening=0,signaled=0,followed=0,immediate=0;
    double busy=0,dispatch=0,wakeGpu=-1,wakeLag=-1;
};
inline Stages stage;
struct Sample {
    int index;
    Time post,receive,handled;
    Stages draw;
};
inline std::array<Sample,140> samples{};
inline double duration(Time a,Time b){
    return std::chrono::duration<double,std::milli>(b-a).count();
}
inline void report(Time launch){
#if defined(__arm64__)
    std::cout<<"METRIC,warmup_start_ms,0,"<<duration(launch,warmupStart)<<"\n"
             <<"METRIC,warmup_mips_ms,0,"<<warmupMips.load()<<"\n"
             <<"METRIC,warmup_done_ms,0,"<<warmupDone.load()<<"\n";
#endif
    std::cout<<"TRACE key from_launch queue input waiting drawable allocation upload mipmaps encoding present commit submitted completed completed_after updates copies deferred resumed coalesced busy_ms dispatch_ms wake_gpu_ms wake_lag_ms prioritized levels confirmed signals listening signaled followed immediate\n";
    for(auto& s:samples){
        if(!s.index)continue;
        auto& d=s.draw;
        std::cout<<"TRACE "<<s.index;
        auto start=launch;
        // Preserve the column order even when upload precedes acquisition.
        // Move the measured drawable interval in front of the two CPU stages.
        auto drawable=d.drawable,allocation=d.allocation,upload=d.upload;
        if(d.upload!=Time{} && d.upload<d.drawable){
            drawable=d.begin+(d.drawable-d.upload);
            allocation=drawable+(d.allocation-d.begin);
            upload=d.drawable;
        }
        for(auto end:{s.post,s.receive,s.handled,d.begin,drawable,allocation,upload,d.mipmaps,
                      d.encoding,d.present,d.commit}){
            if(end==Time{})end=start;
            std::cout<<" "<<duration(start,end);
            start=end;
        }
        std::cout<<" "<<d.submitted<<" "<<d.finished<<" "<<d.after
                 <<" "<<d.updates<<" "<<d.copies<<" "<<d.deferred<<" "<<d.resumed<<" "<<d.coalesced
                 <<" "<<d.busy<<" "<<d.dispatch<<" "<<d.wakeGpu<<" "<<d.wakeLag<<" "<<d.prioritized<<" "<<d.levels<<" "<<d.confirmed
                 <<" "<<d.signals<<" "<<d.listening<<" "<<d.signaled<<" "<<d.followed<<" "<<d.immediate<<"\n";
    }
    std::cout<<"BUFFER ordinal from_launch scheduled_ms completed_ms gpu_ms presented_ms callback_ms before_gpu_ms after_gpu_ms ok\n";
    int ordinal=0;
    for(auto& c:commands){
        if(!c.submit.time_since_epoch().count())break;
        std::cout<<"BUFFER "<<++ordinal<<" "<<duration(launch,c.submit)
                 <<" "<<c.scheduled.load()<<" "<<c.completed.load()<<" "<<c.gpu.load()
                 <<" "<<c.presented.load()<<" "<<c.callback.load()
                 <<" "<<c.beforeGpu.load()<<" "<<c.afterGpu.load()<<" "<<c.success.load()<<"\n";
    }
}
} // namespace probe
#define PROBE_TIME(name) (probe::stage.name=c2::Clock::now())
#else
#define PROBE_TIME(name) ((void)0)
#endif
