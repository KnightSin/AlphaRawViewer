#pragma once
#ifdef ALPHA_TRACE
#include "core.hpp"
#include <iostream>
#include <atomic>
#include <cstdlib>
#include <string_view>
// The diagnostic executable records input and encoding on the main thread.
// Driver callbacks only publish timing values into fixed, process-lifetime cells.
namespace probe {
using namespace c2;
using Time=Clock::time_point;
inline std::string_view variant="trace";
struct Startup {
    Time launched{},device{},window{},entered{},backend{},renderer{},surface{},buttons{},controls{},init{},view{},attached{},ordered{},opened{},scanning{},seed{},finish{},ready{},draw{},acquired{},sent{};
    double artwork=0;
    int earlyDraws=0;
};
inline Startup first;
inline void stamp(Time& value){if(value==Time{})value=Clock::now();}
#define OPEN_TIME(name) ::probe::stamp(::probe::first.name)
#if defined(__arm64__)
inline Time warmupStart{};
inline std::atomic<double> warmupDone{-1};
#endif
// Track the first 16 submissions including the first image before any input.
// Keep only scalars here, never references to command buffers or drawables.
struct Command {
    Time submit{};
    std::atomic<double> scheduled{-1},completed{-1},gpu{-1},presented{-1},callback{-1};
    std::atomic<int> success{-1};
};
inline std::array<Command,16> commands{};
inline int issued=0,fallback=0,reused=0;
inline std::atomic<int> completed{0};
struct Stages {
    Time begin{},drawable{},allocation{},upload{},mipmaps{},encoding{},present{},commit{};
    int submitted=0,finished=0,after=0;
    size_t updates=0,copies=0;
    double artwork=0;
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
    auto mark=[&](const char* name,Time t){
        std::cout<<"METRIC,start_"<<name<<",0,"<<(t==Time{}?-1.:duration(launch,t))<<"\n";
    };
    mark("launched",first.launched);
    mark("device",first.device);
    mark("window",first.window);
    mark("entered",first.entered);
    mark("backend",first.backend);
    mark("renderer",first.renderer);
    mark("surface",first.surface);
    mark("buttons",first.buttons);
    mark("controls",first.controls);
    mark("init",first.init);
    mark("view",first.view);
    mark("attached",first.attached);
    mark("ordered",first.ordered);
    mark("opened",first.opened);
    mark("scanning",first.scanning);
    mark("seed",first.seed);
    mark("finish",first.finish);
    mark("ready",first.ready);
    mark("draw",first.draw);
    mark("acquired",first.acquired);
    mark("sent",first.sent);
    std::cout<<"METRIC,reused,0,"<<reused<<"\n";
    std::cout<<"METRIC,paint_ms,0,"<<first.artwork<<"\n"
             <<"METRIC,early_draws,0,"<<first.earlyDraws<<"\n";
#if defined(__arm64__)
    std::cout<<"METRIC,warmup_start_ms,0,"<<duration(launch,warmupStart)<<"\n"
             <<"METRIC,warmup_done_ms,0,"<<warmupDone.load()<<"\n";
#endif
    std::cout<<"TRACE key from_launch queue input waiting drawable allocation upload mipmaps encoding present commit submitted completed completed_after updates copies paint_total\n";
    for(auto& s:samples){
        if(!s.index)continue;
        auto& d=s.draw;
        std::cout<<"TRACE "<<s.index;
        auto start=launch;
        // For early transfers, separate the drawable wait from the time
        // already spent preparing a texture before that call.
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
                 <<" "<<d.updates<<" "<<d.copies<<" "<<d.artwork<<"\n";
    }
    std::cout<<"BUFFER ordinal from_launch scheduled_ms completed_ms gpu_ms presented_ms callback_ms ok\n";
    int ordinal=0;
    for(auto& c:commands){
        if(!c.submit.time_since_epoch().count())break;
        std::cout<<"BUFFER "<<++ordinal<<" "<<duration(launch,c.submit)
                 <<" "<<c.scheduled.load()<<" "<<c.completed.load()<<" "<<c.gpu.load()
                 <<" "<<c.presented.load()<<" "<<c.callback.load()<<" "<<c.success.load()<<"\n";
    }
}
} // namespace probe
#define PROBE_TIME(name) (probe::stage.name=c2::Clock::now())
#else
#define PROBE_TIME(name) ((void)0)
#define OPEN_TIME(name) ((void)0)
#endif
