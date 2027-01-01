#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <utility>

namespace alpha {
// One main-thread stamp for a queued single-photo preview. Never reuse an
// in-flight submission for different pixels, grading, pan, zoom or scale.
struct PreviewStamp final {
    uint64_t frame,grade;
    double width,height;
    float x,y,w,h;
    bool operator==(const PreviewStamp&) const = default;
};

// One UI producer. Metal may complete an earlier command on another thread
// at any point, including while the UI registers its retry. Store only one
// wakeup for the latest pending repaint, never a view, image or drawable.
class DisplayQueue final {
    std::mutex mutex_;
    std::atomic<unsigned> active_{0};
    uint64_t retry_{};
public:
    bool idle() const {return active_.load()==0;}
    bool pending(const PreviewStamp& old,const PreviewStamp& next) const {
        return old==next && !idle();
    }
    void submitted(){++active_;}

    bool deferIfBusy(uint64_t ticket){
        // Leave one of the usual three drawable slots for the compositor.
        if(active_.load()<2)return false;
        std::lock_guard guard(mutex_);
        if(active_.load()<2)return false;
        retry_=ticket;
        return true;
    }
    uint64_t completed(){
        std::lock_guard guard(mutex_);
        // A full-quality or split-pane draw can bypass the preview limit.
        // Keep the ticket until a retry can actually acquire a slot.
        if(--active_>=2)return 0;
        return std::exchange(retry_,uint64_t{});
    }
};
} // namespace alpha
