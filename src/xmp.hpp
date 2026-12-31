#pragma once
#include "db.hpp"
#include "sidecar.hpp"
namespace c2 {
fs::path sidecar(fs::path raw);
enum class SyncOp { Check,Watch,Edit,Migrate };
struct RatingResult {
    PhotoPtr photo;
    std::wstring problem;
    Metadata local,external;
    unsigned fields=0;
    bool skippedCrop=false;
    unsigned retries=0;
    Clock::time_point retryAt{};
};
class XmpSync {
    struct Work {
        PhotoPtr photo;
        Metadata local,base;
        unsigned fields=0;
        SyncOp op=SyncOp::Check;
        Clock::time_point due{};
        std::string version;
        uint64_t serial=0;
        bool failed=false;
    };
    // Read-only inspections need neither an edit journal nor a baseline.
    // Most photos have no cached metadata at all.
    struct Check {
        PhotoPtr photo;
        std::unique_ptr<Metadata> local;
        uint64_t serial;
        SyncOp op;
    };
    struct Lane {
        std::deque<Check> checks;
        PhotoPtr checking;
        std::deque<std::string> order;
        std::unordered_map<std::string,Work> edits;
        std::condition_variable signal;
        std::thread thread;
    };
    fs::path database_;
    Db journal_;
    std::unique_ptr<Statement> intentWrite_,intentErase_;
    std::function<void()> wake_;
    std::mutex lock_;
    std::condition_variable idle_;
    bool stop_=false,flush_=false;
    unsigned busy_=0;
    std::array<Lane,4> lanes_;
    std::unordered_map<std::string,Work> intents_;
    std::unordered_map<std::string,uint64_t> latest_;
    uint64_t serial_=0;
    std::vector<RatingResult> replies_;
    void loop(Lane&);
    void persist(const std::string&,const Work&);
    RatingResult process(Statement&,Statement&,const Work&);
public:
    std::atomic_uint64_t parsed=0,writes=0,hits=0;
    std::atomic_size_t pending=0;
    XmpSync(const fs::path& dir,std::function<void()> wake={});
    ~XmpSync();
    void enqueue(PhotoPtr,int local,SyncOp=SyncOp::Check,int previous=0);
    bool submit(PhotoPtr,Metadata local,SyncOp=SyncOp::Check,Metadata base={},unsigned fields=0);
    void cancelChecks();
    bool checking(const std::unordered_map<std::string,PhotoPtr>& photos);
    void flush(bool includeChecks=false);
    std::vector<RatingResult> take();
};
}
