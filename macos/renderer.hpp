#pragma once
#include "color.hpp"
#include "display_queue.hpp"
#import <dispatch/dispatch.h>
#include <array>
#include <atomic>
#include <memory>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

namespace alpha {
#if defined(__arm64__)
#define ALPHA_EARLY_METAL 1
// The renderer owns one copied main-queue callback. Each GPU command retains
// only the state needed to release its texture and forward a numeric ticket.
class FrameCompletions final {
    std::shared_ptr<DisplayQueue> display_=std::make_shared<DisplayQueue>();
    void (^resume_)(uint64_t)=nil;
    id<MTLSharedEvent> progress_=nil;
    MTLSharedEventListener* listener_=nil;
    uint64_t encoded_{},threshold_{},armed_{};
public:
    void setResume(void (^handler)(uint64_t)){resume_=[handler copy];}
    void useProgress(id<MTLSharedEvent> event);
    bool pending(const PreviewStamp& old,const PreviewStamp& next) const {
        return display_->pending(old,next);
    }
    bool idle() const {return display_->idle();}
    bool takeDuplicate(const PreviewStamp& old,const PreviewStamp& next){
        return display_->takeDuplicate(old,next);
    }
    bool resumeReady(uint64_t version) const {return display_->ready(version+1);}
    bool followIfBusy(uint64_t version){return resume_ && display_->followIfBusy(version+1);}
    bool deferIfBusy(uint64_t version);
    void track(id<MTLCommandBuffer> command, bool onscreen,
               std::shared_ptr<std::atomic<unsigned>> readers,bool signalSingle=true);
};
#endif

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
    FrameCompletions completions_;
#endif
public:
    explicit Renderer(id<MTLDevice> device);
#if defined(__arm64__)
    static void startPreparing();
    static std::unique_ptr<Renderer> forWindow(id<MTLDevice> device);
#endif
    void stage(const c2::FramePtr& frame,c2::Box rect={});
    void trim();
#if defined(__arm64__)
    bool pending(const PreviewStamp& old,const PreviewStamp& next) const {
        return completions_.pending(old,next);
    }
    void prepareProgress(){completions_.useProgress([device_ newSharedEvent]);}
    void setResume(void (^handler)(uint64_t)){completions_.setResume(handler);}
    bool idle() const {return completions_.idle();}
    bool followIfBusy(uint64_t version){return completions_.followIfBusy(version);}
    bool takeDuplicate(const PreviewStamp& old,const PreviewStamp& next){
        return completions_.takeDuplicate(old,next);
    }
    bool resumeReady(uint64_t version) const {return completions_.resumeReady(version);}
    bool deferIfBusy(uint64_t version){return completions_.deferIfBusy(version);}
#endif
    bool draw(const c2::FramePtr& frame,c2::Box rect, id<MTLTexture> target,
              id<CAMetalDrawable> drawable=nil,const c2::CubePtr& grade={},bool signalSingle=true);
    void clear(){trim();image_=nil;lookup_=nil;serial_=gradeSerial_=0;}
};
}
