#pragma once
#include "ui/desktop.hpp"
#import <AppKit/AppKit.h>

namespace ui {
using namespace c2;
using alpha::Browser;
inline NSRect rect(double x,double y,double w,double h){return NSMakeRect(x,y,std::max(0.,w),std::max(0.,h));}
inline NSRect rect(Box b){return rect(b.x,b.y,b.w,b.h);}
inline Box box(NSRect r){return {float(NSMinX(r)),float(NSMinY(r)),float(NSWidth(r)),float(NSHeight(r))};}
NSColor* color(unsigned rgb,double alpha=1);
NSString* string(std::wstring_view text);
NSImage* image(const FramePtr& frame,const CubePtr& grade={});
void fill(NSRect r,unsigned rgb,double radius=0,double alpha=1);
void text(NSString* value,NSRect r,double size=12,unsigned rgb=0xe6eaf0,
          NSTextAlignment alignment=NSTextAlignmentLeft,bool strong=false);

// Point conversion only. All sizes, visibility thresholds and text/command
// positions come from the v3.2.0 C++ layout, including wrapped toolbars.
inline constexpr double paneInset=2;
struct Layout {
    NSRect header{},tools{},canvas{},filters{},strip{},panel{},footer{};
    double pitch=128,pad=12;
    int slots=0;
    void apply(const desktop::Layout& layout,int cells);
    NSRect pane(bool left) const;
};
class Painter final:public desktop::Graphics {
    CGContextRef context_;
public:
    Painter();
    void clip(Box) override;
    void unclip() override;
    void fill(Box,unsigned,float,float) override;
    void stroke(Box,unsigned,float,float,float) override;
    void line(float,float,float,float,unsigned,float,float) override;
    void circle(float,float,float,unsigned,float,float) override;
    void path(std::span<const desktop::Vec>,unsigned,float,float,bool) override;
    void text(std::wstring_view,Box,float,unsigned,desktop::Align,bool,float) override;
    void thumb(const FramePtr&,Box,float) override;
};
}

// Transparent AppKit targets retain VoiceOver labels, focus rings, keyboard
// activation and native click tracking. Their appearance belongs to PhotoView.
@interface ARButton : NSButton
@property BOOL active;
@property NSInteger arrow;
@property(nonatomic,assign) desktop::PhotoView* photoView;
@property(nonatomic) desktop::Command command;
@property NSInteger argument;
@end
