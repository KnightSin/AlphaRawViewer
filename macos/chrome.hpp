#pragma once
#include "browser.hpp"
#import <AppKit/AppKit.h>

namespace ui {
using namespace c2;
using alpha::Browser;
inline NSRect rect(double x,double y,double w,double h){return NSMakeRect(x,y,std::max(0.,w),std::max(0.,h));}
NSColor* color(unsigned rgb,double alpha=1);
NSString* string(std::wstring_view text);
NSImage* image(const FramePtr& frame);
void fill(NSRect r,unsigned rgb,double radius=0,double alpha=1);
void text(NSString* value,NSRect r,double size=12,unsigned rgb=0xe6eaf0,
          NSTextAlignment alignment=NSTextAlignmentLeft,bool strong=false);
struct Layout {
    NSRect header{},tools{},canvas{},strip{},panel{},footer{};
    double pitch=128;
    int slots=0;
    void arrange(NSSize size,bool sidebar,bool film);
};
struct Histogram {
    std::array<std::array<int,256>,3> bins{};
    int peak=1,mean=0;
    void sample(const Frame& frame);
};
void panel(const Layout& l,const PhotoPtr& p,const FramePtr& frame,const Histogram& hist);
void film(const Layout& l,Browser& browser);
}

@interface ARButton : NSButton
@property(copy) NSString* glyph;
@property BOOL active;
@property BOOL floating;
@end
