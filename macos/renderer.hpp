#pragma once
#include "core.hpp"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

namespace alpha {
// The same draw pass renders the onscreen drawable and offscreen test targets.
class Renderer {
    id<MTLDevice> device_;
    id<MTLCommandQueue> queue_;
    id<MTLRenderPipelineState> pipeline_;
    id<MTLTexture> image_;
    uint64_t serial_=0;
public:
    explicit Renderer(id<MTLDevice> device);
    bool draw(const c2::FramePtr& frame,c2::Box rect, id<MTLTexture> target,
              id<CAMetalDrawable> drawable=nil);
    void clear(){image_=nil;serial_=0;}
};
}
