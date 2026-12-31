#pragma once
#include <fstream>
#include <iomanip>

// Machine-readable results from the two real rendering paths. Layout and hits
// are captured in logical units, independently of the screenshot raster scale.
namespace parity {
template<class Layout,class Hits>
void record(std::ostream& out,std::string_view name,const Layout& l,const Hits& hits){
    auto emit=[&](const char* kind,int command,int value,auto box,bool enabled=true){
        out<<name<<','<<kind<<','<<command<<','<<value<<','<<std::fixed<<std::setprecision(3)
           <<box.x<<','<<box.y<<','<<box.w<<','<<box.h<<','<<int(enabled)<<'\n';
    };
    emit("bar",0,0,l.bar);
    emit("tools",0,0,l.tools);
    emit("canvas",0,0,l.canvas);
    emit("sidebar",0,0,l.sidebar);
    emit("filters",0,0,l.filters);
    emit("film",0,0,l.film);
    emit("bottom",0,0,l.bottom);
    emit("viewport",0,0,l.viewport);
    emit("other",0,0,l.otherViewport);
    emit("image",0,0,l.image);
    emit("otherImage",0,0,l.otherImage);
    for(auto& h:hits)if(int(h.action.id))emit("hit",int(h.action.id),h.action.value,h.box,h.enabled);
    out.flush();
    if(!out)throw std::runtime_error("Cannot write UI geometry");
}
} // namespace parity
