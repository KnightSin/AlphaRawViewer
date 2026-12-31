#include "loader.hpp"
#ifdef __APPLE__
#include <pthread/qos.h>
#include <sys/sysctl.h>
#else
#include <psapi.h>
#endif

namespace c2 {
std::string Need::key() const { return photo->cache + char('0'+int(quality)); }
static size_t defaultBudget() {
#ifdef __APPLE__
    // Reserve headroom for LibRaw scratch space and Metal's unified-memory textures.
    uint64_t ram=0;
    size_t n=sizeof ram;
    if(sysctlbyname("hw.memsize",&ram,&n,nullptr,0))return 512*MiB;
    return std::clamp<size_t>(ram/8,512*MiB,2*GiB);
#else
    MEMORYSTATUSEX m{}; m.dwLength=sizeof m;
    if (!GlobalMemoryStatusEx(&m)) return 4*GiB;
    return std::clamp<size_t>(m.ullTotalPhys/3,512*MiB,16*GiB);
#endif
}

ImagePool::ImagePool(std::function<void()> changed,size_t limit)
    :changed_(std::move(changed)),limit_(limit ? limit : defaultBudget()) {
    unsigned cores=std::max(1u,std::thread::hardware_concurrency());
    try {
        for (auto [q,count]:std::array{
#ifdef __APPLE__
            // Keep an adjacent preview progressing when a single decoder exceeds 16 ms.
            std::pair{Quality::Fast,std::clamp(cores/4,cores>=4?2u:1u,4u)},
#else
            std::pair{Quality::Fast,std::clamp(cores/4,1u,4u)},
#endif
            std::pair{Quality::Full,cores>=8?2u:1u},
            std::pair{Quality::Thumb,std::clamp(cores/4,1u,6u)},
            // Each LibRaw decoder uses up to twelve OpenMP threads. Leave CPU
            // headroom for input, thumbnails and D3D when developing a pair.
            std::pair{Quality::Develop,cores>=28 && limit_>=4*GiB?2u:1u}}) {
            for(unsigned i=0;i<count;i++) threads_.emplace_back([this,q]{run(q);});
        }
    } catch(...) {
        stop();
        for(auto& thread:threads_) thread.join();
        throw;
    }
}
void ImagePool::stop() {
    {
        std::lock_guard l(lock_);
        closing_=true;
        for(auto& [_,flag]:active_) *flag=true;
        for(auto& queue:jobs_) queue.clear();
    }
    for(auto& lane:available_) lane.notify_all();
}
ImagePool::~ImagePool() {
    stop();
    for(auto& thread:threads_) if(thread.joinable()) thread.join();
}
size_t ImagePool::bytes() const { std::lock_guard l(lock_);return bytes_; }
size_t ImagePool::queued() const {
    std::lock_guard l(lock_);
    size_t n=running_; for(auto& queue:jobs_) n+=queue.size();
    return n;
}
Loaded ImagePool::get(const PhotoPtr& p,Quality q) {
    if(!p) return {};
    std::lock_guard l(lock_);
    auto found=cache_.find(Need{p,q}.key());
    if(found==cache_.end()) return {};
    auto& lru=buckets_[int(q)].lru;
    lru.splice(lru.begin(),lru,found->second.position);
    return found->second.data;
}
void ImagePool::clearFailures() {
    std::lock_guard l(lock_);
    std::erase_if(cache_,[&](auto& it){
        if(it.second.data.frame) return false;
        buckets_[int(it.second.quality)].lru.erase(it.second.position);
        return true;
    });
}
void ImagePool::prefetch(const PhotoPtr& photo) {
    if(!photo)return;
    Need need{photo,Quality::Fast};
    auto key=need.key();
    const auto lane=int(need.lane());
    {
        std::lock_guard l(lock_);
        if(closing_||cache_.contains(key)||active_.contains(key)||visible_.contains(key))return;
        jobs_[lane].push_front({std::move(key),std::move(need)});
    }
    available_[lane].notify_one();
}
void ImagePool::demand(const std::vector<Need>& requests) {
    std::array<size_t,4> pending{};
    {
        std::lock_guard l(lock_);
        if(closing_) return;
        if(pendingTrim_==Trim::Idle)pendingTrim_=Trim::None;
        for(auto& q:jobs_) q.clear();
        visible_.clear();
        // Insert hits in request order, ahead of the first untouched entry.
        // Repeatedly splicing at begin() would make distant neighbours newest.
        std::array<std::list<std::string>::iterator,4> front;
        for(size_t i=0;i<buckets_.size();++i) front[i]=buckets_[i].lru.begin();
        for (auto& request:requests) {
            if(!request.photo) continue;
            if(request.quality!=Quality::Thumb)pendingTrim_=Trim::None;
            auto key=request.key();
            if(auto it=cache_.find(key);it!=cache_.end()){
                if(!visible_.insert(key).second)continue;
                const auto q=int(request.quality);
                auto& lru=buckets_[q].lru;
                if(it->second.position==front[q]) ++front[q];
                else lru.splice(front[q],lru,it->second.position);
                continue;
            }
            auto running=active_.find(key);
            bool live=running!=active_.end() && !running->second->load();
            // A cancelled job cannot satisfy a later request for the same key.
            if(request.keepOnly && !live)continue;
            if(!visible_.insert(key).second || live)continue;
            const auto lane=int(request.lane());
            jobs_[lane].push_back({key,request});
            ++pending[lane];
        }
        for(auto& [key,flag]:active_) if(!visible_.contains(key)) *flag=true;
    }
    // A cached navigation should not wake idle decoders or contend for lock_.
    for(size_t i=0;i<pending.size();++i) {
        if(pending[i]==1) available_[i].notify_one();
        else if(pending[i]>1) available_[i].notify_all();
    }
}

void ImagePool::trimIdle(bool keepThumbs) {
    // Reuse a thumbnail worker. Releasing gigabytes of pixels on the window
    // thread would stall the first keypress after a pause.
    {
        std::lock_guard l(lock_);
        if(closing_ || !bytes_ || pendingTrim_==Trim::Idle || (keepThumbs && pendingTrim_==Trim::Grid))return;
        pendingTrim_=keepThumbs?Trim::Grid:Trim::Idle;
    }
    available_[int(Quality::Thumb)].notify_one();
}
void ImagePool::trim(std::vector<FramePtr>& retired,Trim mode) {
    bool idle=mode!=Trim::None;
    size_t budget=limit_;
#ifdef __APPLE__
    // The host requests an idle trim on dispatch memory-pressure notifications.
    if(idle)budget=std::min(budget,512*MiB);
#else
    MEMORYSTATUSEX m{};m.dwLength=sizeof m;
    PROCESS_MEMORY_COUNTERS_EX proc{};
    proc.cb=sizeof(proc);
    bool pressure=GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&proc),sizeof(proc))
        && proc.PrivateUsage>24*GiB;
    if(pressure || (GlobalMemoryStatusEx(&m) && (m.ullAvailPhys<3*GiB || m.dwMemoryLoad>88 || m.ullAvailPageFile<2*GiB))) {
        budget=std::min<size_t>(budget,std::max<size_t>(512*MiB,bytes_*3/4));
    }
#endif
    // Full-size JPEGs and developed RAWs can each cost hundreds of MiB.
    // Give them separate limits so one pass cannot evict the previews used
    // to navigate back, or let one quality monopolize the whole pool.
    auto remove=[&](Quality q,size_t target,bool protect=true) {
        auto& bucket=buckets_[int(q)];
        auto& lru=bucket.lru;
        auto at=lru.end();
        while((bucket.bytes>target || bytes_>budget || cache_.size()>16000) && at!=lru.begin()) {
            // Drop the lock between batches. A new demand cancels the rest.
            if(idle && retired.size()>=64){pendingTrim_=mode;return;}
            --at;
            if(protect && visible_.contains(*at)) continue;
            auto it=cache_.find(*at);
            if(auto& frame=it->second.data.frame) {
                bytes_-=frame->size();
                bucket.bytes-=frame->size();
                retired.emplace_back(std::move(frame));
            }
            cache_.erase(it);
            at=lru.erase(at);
        }
    };
    remove(Quality::Full,idle?std::min(limit_/8,256*MiB):std::min(limit_/4,GiB));
    remove(Quality::Develop,idle?std::min(limit_/4,384*MiB):std::min(limit_/2,3*GiB));
    remove(Quality::Fast,idle?std::min(limit_/4,512*MiB):limit_);
    if(mode!=Trim::Grid)remove(Quality::Thumb,idle?std::min(limit_/8,128*MiB):std::min(limit_,GiB));
    if(!idle && bytes_>std::max(limit_,512*MiB)+512*MiB)
        for(auto q:{Quality::Full,Quality::Develop,Quality::Fast,Quality::Thumb})remove(q,limit_,false);
}

void ImagePool::run(Quality lane) {
#ifdef __APPLE__
    pthread_set_qos_class_self_np(lane==Quality::Thumb?QOS_CLASS_UTILITY:QOS_CLASS_USER_INITIATED,0);
#else
    if(lane!=Quality::Fast) SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
#endif
    auto& queue=jobs_[int(lane)];
    for(;;) {
        Work work;
        auto abort=std::make_shared<std::atomic_bool>(false);
        std::vector<FramePtr> retired;
        {
            std::unique_lock l(lock_);
            available_[int(lane)].wait(l,[&]{return closing_||!queue.empty()||(lane==Quality::Thumb && pendingTrim_!=Trim::None);});
            if(closing_) return;
            if(queue.empty()){
                trim(retired,std::exchange(pendingTrim_,Trim::None));
                continue; // The lock goes out of scope before retired.
            }
            work=std::move(queue.front());queue.pop_front();
            if(cache_.contains(work.key)) continue;
            if(auto it=active_.find(work.key);it!=active_.end() && !it->second->load()) continue;
            active_[work.key]=abort;
            ++running_;
            ++started_[int(lane)];
        }
        Loaded value;
        try {
            value.frame=decode(*work.request.photo,work.request.quality,[&]{return abort->load(std::memory_order_relaxed);});
        } catch (const std::exception& e) { value.error=wide(e.what()); }
        bool notify=false;
        {
            std::lock_guard l(lock_);
            --running_;
            auto active=active_.find(work.key);
            if(active!=active_.end() && active->second==abort) active_.erase(active);
            if(closing_) return;
            if(!abort->load() && !cache_.contains(work.key)) {
                // A RAW-only preview can report Develop but is indexed by
                // the requested quality, even if its decoder lane differs.
                auto q=work.request.quality;
                auto& bucket=buckets_[int(q)];
                bucket.lru.push_front(work.key);
                if(value.frame){
                    bytes_+=value.frame->size();
                    bucket.bytes+=value.frame->size();
                }
                cache_.emplace(work.key,CacheEntry{std::move(value),q,bucket.lru.begin()});
                trim(retired,Trim::None);
                notify=visible_.contains(work.key);
            }
        }
        if(notify) changed_();
    }
}
} // namespace c2
