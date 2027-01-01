#pragma once
#include <atomic>
#include <chrono>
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

// A pending fast preview already has a main-queue turn. When an existing
// desktop is valid, let the preview run before one expensive parent paint.
// The following paint is unconditional so rapid keys can't starve the UI.
class PaintOrder final {
    enum class State { Available, Waiting, Due };
    State state_=State::Available;
public:
    bool yieldToPhoto(bool ready){
        if(ready && state_==State::Available){
            state_=State::Waiting;
            return true;
        }
        state_=State::Available;
        return false;
    }
    bool restore(){
        if(state_!=State::Waiting)return false;
        state_=State::Due;
        return true;
    }
};

// Main-thread state only. Automatic detail follows a submitted preview. The
// bounded fallback also covers hidden windows and failures to decode or draw.
// A rearmed dispatch timer may still deliver an earlier event, so consult
// both the current selection and the deadline before starting a full decode.
class DetailDeadline final {
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    using Millis=std::chrono::milliseconds;
    uint64_t selection_{};
    Time due_{};
    Millis quiet_{};
    bool waiting_=false;
public:
    void select(uint64_t selection,Time now,int quietMs,bool waitForPreview){
        selection_=selection;
        quiet_=Millis{quietMs};
        waiting_=waitForPreview;
        due_=now+(waiting_?Millis{600}:quiet_);
    }
    bool preview(uint64_t selection,Time now){
        if(!selection || selection!=selection_ || !waiting_)return false;
        waiting_=false;
        if(now+quiet_>=due_)return false;
        due_=now+quiet_;
        return true;
    }
    // -1 ignores stale events, 0 starts detail exactly once. A positive
    // value rearms the one-shot timer, rounding up to avoid early wakeups.
    int next(uint64_t selection,Time now){
        if(!selection || selection!=selection_)return -1;
        if(now<due_)return int(std::chrono::ceil<Millis>(due_-now).count());
        selection_=0;
        waiting_=false;
        return 0;
    }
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
