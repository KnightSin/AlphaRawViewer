#pragma once
#include <atomic>
#include <mutex>
#include <utility>

namespace alpha {
// One UI producer. Metal may complete an earlier command on another thread
// at any point, including while the UI registers its retry. Store only one
// wakeup for the latest pending repaint, never a view, image or drawable.
template<class Wake>
class DisplayQueue final {
    std::mutex mutex_;
    std::atomic<unsigned> active_{0};
    Wake retry_{};
public:
    bool idle() const {return active_.load()==0;}
    void submitted(){++active_;}

    bool deferIfBusy(Wake wake){
        // Leave one of the usual three drawable slots for the compositor.
        if(active_.load()<2)return false;
        std::lock_guard guard(mutex_);
        if(active_.load()<2)return false;
        retry_=std::move(wake);
        return true;
    }
    Wake completed(){
        std::lock_guard guard(mutex_);
        --active_;
        return std::exchange(retry_,Wake{});
    }
};
} // namespace alpha
