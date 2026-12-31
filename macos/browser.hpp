#pragma once
#include "loader.hpp"

namespace alpha {
using namespace c2;

// Logical points, top-left origin. A 1:1 zoom maps one photo pixel to one
// display pixel even if a smaller preview is still supplying the texture.
struct Viewport {
    double w=0,h=0,scale=1;
    int pixelsW=0,pixelsH=0;
    double zoom=0,cx=.5,cy=.5;
    void fit(){zoom=0;cx=cy=.5;}
    bool ready() const {return w>16 && h>10 && pixelsW>0 && pixelsH>0;}
    double fitZoom() const;
    Box rect() const;
    void actual(double x,double y);
    void magnify(double x,double y,double factor);
    void pan(double dx,double dy);
};

class Browser {
    std::vector<PhotoPtr> items_;
    int index_=-1,direction_=1,first_=0,slots_=0;
    bool detail_=false,requestedRaw_=false;
    void reveal();
    void demand();
public:
    Viewport view;
    bool keepZoom=false,raw=false;
    ImagePool images;
    explicit Browser(std::function<void()> changed):images(std::move(changed)){}
    int index() const {return index_;}
    int count() const {return int(items_.size());}
    int first() const {return first_;}
    int slots() const {return slots_;}
    PhotoPtr at(int i) const {return i>=0 && i<count()?items_[i]:PhotoPtr{};}
    PhotoPtr current() const {return at(index_);}
    void reset();
    void append(std::vector<PhotoPtr> batch);
    void finishScan();
    bool select(int position);
    void strip(int slots);
    void scrollStrip(int steps);
    void detail(bool value);
    void setRaw(bool value);
    bool wantsRaw() const;
    Loaded visible();
};
} // namespace alpha
