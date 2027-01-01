#pragma once
#include <cstddef>
#include <mutex>
#include <utility>
#include <vector>

namespace alpha {
// One serial scan producer, one main-thread attachment. A small roll can
// already have a seed, one metadata batch and an end marker when the window
// opens. Publish those now. For a larger roll show only the seed immediately
// and post the rest in order, ahead of any further results from the producer.
template<class T>
class OpeningQueue final {
    std::mutex mutex_;
    std::vector<T> pending_;
    bool attached_=false;
public:
    bool hold(const T& update){
        std::lock_guard guard(mutex_);
        if(attached_)return false;
        pending_.push_back(update);
        return true;
    }

    // post only enqueues work. Never call the UI or wait for the scanner here.
    template<class Post>
    std::vector<T> attach(Post post){
        std::vector<T> ready;
        std::lock_guard guard(mutex_);
        ready.swap(pending_);
        if(ready.size()>3){
            for(std::size_t i=1;i<ready.size();++i)post(ready[i]);
            ready.resize(1);
        }
        attached_=true;
        return ready;
    }
};
} // namespace alpha
