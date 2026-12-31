#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// Convert a flattened, nonzero-winding outline into an 8-bit Quartz image mask.
// Coordinates are local device pixels, increasing toward the bottom of the mask.
namespace ui {
class Coverage {
    struct Edge {float lo,hi,left,dx; int winding;};
    struct Event {float bound;int winding;};
    std::vector<Edge> edges_;
    std::vector<Event> active_;
    std::vector<float> coverage_;
    static constexpr int steps=8;
public:
    void reset(){edges_.clear();}
    void segment(float x,float y,float X,float Y){
        if(y==Y)return; // Include the lower endpoint and exclude the upper one.
        if(y<Y)edges_.push_back({y,Y,x,(X-x)/(Y-y),1});
        else edges_.push_back({Y,y,X,(x-X)/(y-Y),-1});
    }
    void raster(uint8_t* mask,int width,int height){
        if(width<=0 || height<=0)return;
        coverage_.resize(width);
        auto add=[&](float from,float to){
            from=std::clamp(from,0.f,float(width));
            to=std::clamp(to,0.f,float(width));
            if(from>=to)return;
            int start=int(from),end=int(to);
            if(start==end){coverage_[start]+=to-from;return;}
            coverage_[start]+=float(start+1)-from;
            for(int x=start+1;x<end;x++)coverage_[x]+=1.f;
            if(end<width)coverage_[end]+=to-end;
        };
        for(int y=0;y<height;++y){
            std::fill(coverage_.begin(),coverage_.end(),0.f);
            for(int sy=0;sy<steps;++sy){
                float at=y+(sy+.5f)/steps;
                active_.clear();
                for(auto e:edges_)if(at>=e.lo && at<e.hi)
                    active_.push_back({e.left+(at-e.lo)*e.dx,e.winding});
                std::sort(active_.begin(),active_.end(),[](auto a,auto b){return a.bound<b.bound;});
                int winding=0;
                float start=0;
                for(auto e:active_){
                    if(!winding)start=e.bound;
                    winding+=e.winding;
                    if(!winding)add(start,e.bound);
                }
            }
            // Quartz mask values encode transparency (0 paints, 255 preserves).
            for(auto value:coverage_)*mask++=uint8_t(255-int(std::min(value,float(steps))*(255.f/steps)+.5f));
        }
    }
};
} // namespace ui
