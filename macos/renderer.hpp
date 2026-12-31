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
#ifdef ALPHA_TRACE
    struct Slot {
        id<MTLTexture> image=nil;
        std::shared_ptr<std::atomic<unsigned>> busy=std::make_shared<std::atomic<unsigned>>(0u);
    };
    std::array<Slot,3> spares_;
    id<MTLTexture> staged_;
    uint64_t stagedSerial_=0;
public:
    void stage(const c2::FramePtr& frame);
#endif
public:
    explicit Renderer(id<MTLDevice> device);
    bool draw(const c2::FramePtr& frame,c2::Box rect, id<MTLTexture> target,
              id<CAMetalDrawable> drawable=nil,const c2::CubePtr& grade={});
    void clear(){image_=nil;lookup_=nil;serial_=gradeSerial_=0;}
};
}
