#pragma once
#include "core.hpp"

namespace c2 {
// All selection coordinates are normalized to the oriented image. A ratio
// refers to the pixels of that image, never to the window or the unit square.
struct Aspect {
    int w=0,h=0;
    bool valid() const { return w>0 && h>0; }
    bool operator==(const Aspect&) const=default;
    double value() const { return valid()?double(w)/h:0.; }
    Aspect swapped() const { return {h,w}; }
};

inline constexpr std::array<Aspect,16> commonRatios{{
    {},{1,1},{3,2},{2,3},
    {4,3},{3,4},{5,4},{4,5},
    {16,9},{9,16},{16,10},{10,16},
    {2,1},{1,2},{21,9},{9,21}
}};
std::wstring ratioText(Aspect value);
std::optional<Aspect> parseRatio(std::wstring_view width,std::wstring_view height);
struct SelectionOptions {
    bool locked=true,localHistogram=false;
    // 3:2 is fixed even on portrait photos. 0 follows the image and -1 uses the custom ratio.
    int preset=2;
    Aspect custom{7,5};
    bool reverseSource=false;
    bool operator==(const SelectionOptions&) const=default;
    Aspect ratio(Aspect source) const;
    void flip();
};

struct Grip {
    enum Kind { None, Create, Move, Resize, Rotate, Angle };
    Kind kind=None;
    int x=0,y=0; // -1 = left/top, 0 = centre, +1 = right/bottom
    bool operator==(const Grip&) const=default;
    bool turning() const {return kind==Rotate || kind==Angle;}
    bool editing() const {return kind==Move || kind==Resize || turning();}
};
Box projectRegion(Box region,Box image);
Grip regionHit(Box screenRect,float x,float y);
// Angles are clockwise in image pixels, never in the normalized unit square.
struct RegionFrame {
    Box box;
    float c,s;
    RegionFrame(Box rect,float angle);
    Box point(float dx,float dy) const; // offsets from the centre on the local axes
    Box local(float x,float y) const;
    Box bounds() const;
    Box handle(Box canvas) const;
};
Box fitRotation(Box region,Aspect source,float angle);
Box fitAspect(Box region,Aspect source,Aspect ratio,float angle=0);

struct RegionDrag {
    Grip grip;
    Box initial;
    Box image;    // the viewport transform at pointer-down, in DIPs
    Aspect source;
    Aspect ratio;
    float startX=0,startY=0;
    float angle=0;
    float angleAt(float x,float y,bool snap) const;
    Box update(float x,float y,bool symmetric) const;
};
} // namespace c2
