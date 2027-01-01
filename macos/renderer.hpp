#pragma once
#include "color.hpp"
#include <array>
#include <atomic>
#include <memory>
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
    id<MTLTexture> staged_=nil;
    uint64_t stagedSerial_=0;
#if defined(__arm64__)
    // The main thread owns all texture references. Completion handlers
    // retain only the counter, which can outlive the renderer.
    struct Slot {
        id<MTLTexture> image=nil;
        std::shared_ptr<std::atomic<unsigned>> readers=std::make_shared<std::atomic<unsigned>>(0);
    };
    std::array<Slot,3> slots_;
#endif
public:
    explicit Renderer(id<MTLDevice> device);
    void stage(const c2::FramePtr& frame);
    void trim();
    bool draw(const c2::FramePtr& frame,c2::Box rect, id<MTLTexture> target,
              id<CAMetalDrawable> drawable=nil,const c2::CubePtr& grade={});
    void clear(){trim();image_=nil;lookup_=nil;serial_=gradeSerial_=0;}
};
}
