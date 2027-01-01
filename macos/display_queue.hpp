#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <utility>

namespace alpha {
// One UI producer. Metal may complete an earlier command on another thread
// at any point, including while the UI registers its retry. Store only one
// wakeup for the latest pending repaint, never a view, image or drawable.
class DisplayQueue final {
    std::mutex mutex_;
    std::atomic<unsigned> active_{0};
    uint64_t retry_{};
public:
    bool idle() const {return active_.load()==0;}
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
        --active_;
        return std::exchange(retry_,uint64_t{});
    }
};
} // namespace alpha
