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
    using Time=std::chrono::steady_clock::time_point;
    Time previous_{},until_{};
    uint64_t blocked_{};
public:
    // A burst is a short change of pace after the user starts moving.
    // Once navigation is steady, keep chrome and photo updates together.
    // Consecutive keys do not extend the priority window.
    void step(Time now){
        using namespace std::chrono_literals;
        if(until_==Time{} || now-previous_>=150ms)until_=now+100ms;
        previous_=now;
    }
    bool starting(Time now) const {return now<until_;}
    // Only a full pair needs a compositor turn. A lone completion or
    // an idle queue can consume the dirty layer now. Successful submission
    // advances the ticket even if the next photo is requested immediately.
    void blocked(uint64_t ticket){blocked_=ticket;}
    bool useLayer(Time now,bool navigating,uint64_t ticket) const {
        return navigating && ticket && ticket==blocked_ && !starting(now);
    }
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

// Only merge requests to refresh the single-photo desktop. Once the
// previous paint is a display interval old, ask AppKit immediately.
// The photo surface, input and the first paint never use this timer.
class DesktopRefresh final {
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    using Nanos=std::chrono::nanoseconds;
    Time due_{};
    uint64_t selection_{};
    bool pending_{},armed_{};
public:
    void painted(Time start,int fps){
        // Screen information can be missing while moving between displays.
        due_=start+Nanos(1000000000LL/(fps>=60?fps:60));
        pending_=false;
    }
    // 0 = invalidate now, -1 = already armed, positive = arm once.
    int64_t request(Time now,uint64_t selection=0){
        // The first update of a new selection must keep its labels and
        // filmstrip in step. Merge later thumbnail or decode invalidations.
        const bool changed=selection && selection!=selection_;
        selection_=selection;
        if(changed || now>=due_){
            pending_=false;
            return 0;
        }
        pending_=true;
        if(std::exchange(armed_,true))return -1;
        return std::chrono::ceil<Nanos>(due_-now).count();
    }
    bool fire(){
        armed_=false;
        return std::exchange(pending_,false);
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
    // Only the main thread issues and consumes submission numbers. A GPU
    // completion may acknowledge one frame, but never veto a later repaint.
    uint64_t issued_{},progressed_{};
    std::atomic<uint64_t> confirmed_{0};
    uint64_t retry_{};
    // The layer is already dirty. A new submission can satisfy this
    // optional notification before the previous command completes.
    std::atomic<uint64_t> follow_{0};
    // A freed slot can have a main-queue delivery already on its way.
    // Distinguish that short interval from waiting on the GPU itself.
    std::atomic<uint64_t> ready_{0};
public:
    bool idle() const {return active_.load()==0;}
    bool overlapping() const {return active_.load()>=2;}
    bool pending(const PreviewStamp& old,const PreviewStamp& next) const {
        return old==next && !idle();
    }
    uint64_t submitted(){
        follow_.store(0);
        ++active_;
        return ++issued_;
    }
    // Only for a dirty fast preview. If AppKit draws first we don't need
    // a wake. Otherwise, resume as soon as a pending pass completes.
    bool followIfBusy(uint64_t ticket){
        if(!ticket || idle())return false;
        std::lock_guard guard(mutex_);
        if(idle())return false;
        if(retry_)retry_=ticket;
        else follow_.store(ticket);
        return true;
    }
    bool takeDuplicate(const PreviewStamp& old,const PreviewStamp& next){
        if(!(old==next) || !idle())return false;
        auto number=issued_;
        return number && confirmed_.compare_exchange_strong(number,uint64_t{});
    }

    // Main thread only. At least one of the two passes reached its signal
    // but a driver completion callback may still be waiting to run. Check
    // the pair is current. Neither the event nor its ticket owns a texture.
    uint64_t takeProgress(uint64_t sequence){
        if(!sequence || sequence!=issued_)return 0;
        std::lock_guard guard(mutex_);
        if(!retry_ || active_.load()!=2)return 0;
        progressed_=sequence;
        ready_.store(0);
        return std::exchange(retry_,uint64_t{});
    }
    bool deferIfBusy(uint64_t ticket){
        if(!overlapping())return false;
        std::lock_guard guard(mutex_);
        auto active=active_.load();
        // At most two unfinished passes. A signal for this pair can
        // provide a slot before a completion, and only for one new command.
        if(active<2 || (active==2 && progressed_==issued_))return false;
        follow_.store(0);
        retry_=ticket;
        return true;
    }
    uint64_t completed(uint64_t successful=0){
        std::lock_guard guard(mutex_);
        if(successful)confirmed_.store(successful);
        // A full-quality or split-pane draw can bypass the preview limit.
        // Keep the ticket until a retry can actually acquire a slot.
        if(--active_>=2)return 0;
        auto ticket=std::exchange(retry_,uint64_t{});
        if(!ticket)ticket=follow_.exchange(0);
        if(ticket)ready_.store(ticket);
        return ticket;
    }
    bool ready(uint64_t ticket) const {return ticket && ready_.load()==ticket;}
    bool takeReady(uint64_t ticket){
        return ticket && ready_.compare_exchange_strong(ticket,uint64_t{});
    }
};
} // namespace alpha
