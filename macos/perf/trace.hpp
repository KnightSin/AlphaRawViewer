#pragma once
#include "core.hpp"
#include <cstdlib>
#include <iostream>

#ifdef ALPHA_TRACE
// Main-thread only. These probes are compiled only into the diagnostic driver.
namespace probe {
using namespace c2;
inline std::string_view mode;
using Time=Clock::time_point;
inline Time launch;
struct Stages {
    Time begin{},drawable{},allocation{},upload{},mipmaps{},encoding{},present{},commit{};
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
inline void report(){
    std::cout<<"TRACE key from_launch queue input waiting drawable allocation upload mipmaps encoding present commit\n";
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
        std::cout<<"\n";
    }
}
} // namespace probe
#define PROBE_TIME(name) (probe::stage.name=c2::Clock::now())
#else
#define PROBE_TIME(name) ((void)0)
#endif
