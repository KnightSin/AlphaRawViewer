#pragma once
#include <bit>

namespace alpha {
// 'drawn' is the whole photo rectangle in drawable pixels before clipping.
// The shader maps the full [0,1] range linearly onto that rectangle. With
// at most eight source pixels per output pixel the footprint reaches LOD 3.
// Keep level 4 as a guard for trilinear filtering and rounding. Use the
// entire chain for stronger reductions, unknown geometry or non-previews.
constexpr unsigned mipLevels(unsigned w,unsigned h,float drawnW,float drawnH,bool preview){
    auto levels=unsigned(std::bit_width(w>h?w:h));
    if(preview && levels>5 && drawnW*8>=float(w) && drawnH*8>=float(h))return 5;
    return levels;
}
} // namespace alpha
