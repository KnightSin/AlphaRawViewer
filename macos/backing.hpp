#pragma once
#import <IOSurface/IOSurface.h>
#import <QuartzCore/CALayer.h>
#include <array>

namespace ui {
// Main-thread storage for the shared desktop artwork. The photo drawables
// remain owned by the two MTKViews. The layer retains its current contents.
class WindowBacking final {
    std::array<IOSurfaceRef,3> buffers_{};
    size_t next_=0;
    IOSurfaceRef acquire(size_t w,size_t h,id visible);
public:
    WindowBacking()=default;
    WindowBacking(const WindowBacking&)=delete;
    WindowBacking& operator=(const WindowBacking&)=delete;
    ~WindowBacking(){clear();}
    void clear();
    bool update(CALayer* layer,CGSize points,CGFloat scale,void (^paint)());
};
}
