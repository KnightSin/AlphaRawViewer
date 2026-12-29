#pragma once
#include "graphics.hpp"

namespace c2 {
// Allow another digit in any part of the version without trimming the text.
inline constexpr float versionWidth=6.f+7.f*std::wstring_view(ALPHA_VERSION).size();

inline void drawVersion(Graphics& g,float left,float cy,bool plain=false){
    Box tag{left,cy-10,versionWidth,20};
    if(!plain){
        g.fill(tag,0x1a202b,5);
        g.stroke({left+.5f,tag.y+.5f,tag.w-1,tag.h-1},0x2a3342,1,5);
    }
    g.text(ALPHA_VERSION,tag,11.5f,0x8e99aa,plain?Align::Right:Align::Middle);
}
} // namespace c2
