#pragma once
#include "color.hpp"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

namespace alpha {
// The same draw pass renders the onscreen drawable and offscreen test targets.
class Renderer {
    id<MTLDevice> device_;
    id<MTLCommandQueue> queue_;
    id<MTLRenderPipelineState> pipeline_;
    id<MTLLibrary> library_;
    id<MTLRenderPipelineState> gradePipeline_;
    id<MTLTexture> image_,lookup_;
    uint64_t gradeSerial_=0;
    bool uploadGrade(const c2::Cube& cube);
    uint64_t serial_=0;
public:
    explicit Renderer(id<MTLDevice> device);
    bool draw(const c2::FramePtr& frame,c2::Box rect, id<MTLTexture> target,
              id<CAMetalDrawable> drawable=nil,const c2::CubePtr& grade={});
    void clear(){image_=nil;lookup_=nil;serial_=gradeSerial_=0;}
};
}
