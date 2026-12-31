#pragma once
#include "core.hpp"
#include <condition_variable>
#include <deque>
#include <list>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace c2 {
struct Need {
    PhotoPtr photo;
    Quality quality;
    bool keepOnly=false; // Retain a running decode without starting a new one.
    bool notify=true; // Off-screen prefetches don't require a repaint.
    std::string key() const;
    Quality lane() const {return photo->meta.rawPreviewOnly?Quality::Develop:quality;}
};
struct Loaded {
    FramePtr frame;
    std::wstring error;
    bool ready() const { return bool(frame)||!error.empty(); }
};

// Demand is replaced as a unit on navigation. A finished background job
// populates the cache; it never makes a decision about the displayed photo.
class ImagePool {
    enum class Trim { None,Grid,Idle };
    struct Bucket {
        std::list<std::string> lru;
        size_t bytes=0;
    };
    struct CacheEntry {
        Loaded data;
        Quality quality;
        std::list<std::string>::iterator position;
    };
    struct Work {
        std::string key;
        Need request;
    };
    mutable std::mutex lock_;
    std::array<std::condition_variable,4> available_;
    std::array<std::deque<Work>,4> jobs_;
    std::array<uint64_t,4> started_{};
    size_t running_=0; // Includes cancelled decodes still unwinding after a retry.
    std::unordered_map<std::string,std::shared_ptr<std::atomic_bool>> active_;
    std::array<Bucket,4> buckets_;
    std::unordered_map<std::string,CacheEntry> cache_;
    // Current request wins if an in-flight prefetch becomes visible.
    std::unordered_map<std::string,bool> wanted_;
    std::function<void()> changed_;
    size_t bytes_=0, limit_;
    bool closing_=false;
    Trim pendingTrim_=Trim::None;
    std::vector<std::thread> threads_;
    void run(Quality lane);
    void trim(std::vector<FramePtr>& retired,Trim mode);
public:
    explicit ImagePool(std::function<void()> changed, size_t limit=0);
    ~ImagePool();
    void demand(const std::vector<Need>& requests);
    void prefetch(const PhotoPtr&);
    void trimIdle(bool keepThumbs=false);
    Loaded get(const PhotoPtr&, Quality);
    void clearFailures();
    void stop();
    size_t bytes() const;
    size_t limit() const { return limit_; }
    size_t queued() const;
    std::array<uint64_t,4> starts() const {std::lock_guard l(lock_);return started_;}
};
} // namespace c2
