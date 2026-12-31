#pragma once
#ifdef ALPHA_TRACE
#include "core.hpp"
#include <iostream>
// Main-thread only. These probes are compiled only into the diagnostic driver.
namespace probe {
using namespace c2;
using Time=Clock::time_point;
inline std::string_view experiment;
inline std::atomic<int> completed{0},presented{0},scheduled{0};
inline int issued=0,blanks=0,missed=0;
struct Counts {
    int issued,scheduled,completed,presented,blanks,missed;
};
inline Counts counts(){
    return {issued,scheduled.load(),completed.load(),presented.load(),blanks,missed};
}
struct Stages {
    Time begin{},drawable{},allocation{},upload{},mipmaps{},encoding{},present{},commit{};
    Counts before{},after{};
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
    std::cout<<"TRACE key from_launch queue input waiting drawable allocation upload mipmaps encoding present commit issued scheduled completed shown blanks missed scheduled_after completed_after shown_after\n";
    for(auto& s:samples){
        if(!s.index)continue;
        auto& d=s.draw;
        std::cout<<"TRACE "<<s.index;
        auto start=launch;
        for(auto end:{s.post,s.receive,s.handled,d.begin,d.drawable,d.allocation,d.upload,d.mipmaps,
                      d.encoding,d.present,d.commit}){
            if(end==Time{})end=start;
            std::cout<<" "<<duration(start,end);
            start=end;
        }
        auto a=d.before,b=d.after;
        for(int n:{a.issued,a.scheduled,a.completed,a.presented,a.blanks,a.missed,b.scheduled,b.completed,b.presented})
            std::cout<<" "<<n;
        std::cout<<"\n";
    }
}
} // namespace probe
#define PROBE_TIME(name) (probe::stage.name=c2::Clock::now())
#else
#define PROBE_TIME(name) ((void)0)
#endif
