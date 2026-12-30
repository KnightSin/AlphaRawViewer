#pragma once
#include "db.hpp"
#include <unordered_set>

namespace c2 {
// A journal cursor from the seven-format catalog would skip existing files
// with new extensions. Isolate the scan cache, never marks or queued XMP work.
inline constexpr auto catalogFile=L"index-v31.sqlite3";
struct Item {
    PhotoPtr photo;
    fs::path companion;
    std::string burstSample; // only populated for an ambiguous same-time pair
};
enum class Source { Folder,Jpeg,Library };
struct Browse {
    fs::path location;
    Source source=Source::Folder;
    std::vector<fs::path> roots; // Empty in production for the local drive set.
    bool refresh=false, live=true;
    std::vector<fs::path> linked; // photos moved out of this folder during this session
    bool sampleBursts=true;
    bool includeSubfolders=false;
    bool recursive() const {return source==Source::Library||includeSubfolders;}
};
struct ScanInfo {
    uint64_t directories=0, candidates=0, unreadable=0, rejected=0, reused=0, files=0, mft=0, journal=0;
    std::wstring current, warning;
};
enum class Update { First,More,Cache,Progress,Complete,Failed,Changed,Sidecar };
struct Message {
    uint64_t sequence=0;
    Update type{};
    std::vector<Item> items;
    ScanInfo info;
    Source source=Source::Folder;
    fs::path sidecar;
};
using Publish=std::function<void(Message&&)>;
struct Filter {
    std::wstring query;
    int stars=0, color=0;
    bool paired=false;
    bool operator==(const Filter&) const=default;
    void toggleFlag(int flag) {flagMask_^=flagBit(flag);}
    bool flagSelected(int flag) const {return (flagMask_&flagBit(flag))!=0;}
    bool needsMark() const {return restrictsFlags()||stars||color;}
    bool active() const {return !query.empty()||flagMask_||stars||color||paired;}
    bool match(const Item&,Mark) const;
private:
    // The photo still has one flag. Keep all three switches independent, even
    // when all are on and the result set needs no per-photo flag lookup.
    unsigned flagMask_=0;
    static constexpr unsigned flagBit(int flag) {
        return flag==1?1u:flag==0?2u:flag==-1?4u:0u;
    }
    bool restrictsFlags() const {return flagMask_!=0 && flagMask_!=0b111;}
};
struct FileHit {
    fs::path path;
    uint64_t bytes=0, write=0, created=0;
    std::optional<fs::path> companion; // nullopt if a direct lookup is still required
};
struct Journal {
    uint64_t id=0;
    int64_t next=0;
    bool valid() const {return id && next>0;}
};
struct VolumeScan {
    Journal cursor{};
    bool mft=false,unchanged=false;
};
using Found=std::function<void(FileHit&&)>;
using Pulse=std::function<void()>;
std::vector<fs::path> localVolumes();
VolumeScan fastVolume(const fs::path&,Journal previous,const Cancel&,const Found&,const Pulse&);
void enumerateDirectory(const fs::path&,bool recursive,bool jpeg,const Cancel&,const Found&,
    const Pulse&,ScanInfo&);
void scan(const Browse&,uint64_t seq,const fs::path& data,const Cancel&,const Publish&);

class Browser {
    fs::path data_;
    Publish send_;
    std::mutex lock_;
    std::optional<Browse> next_;
    std::atomic_uint64_t sequence_{0};
    std::atomic_bool closing_=false;
    Handle signal_;
    std::thread worker_;
    void run();
    void watch(const Browse&,uint64_t,const std::unordered_set<std::wstring>&);
public:
    Browser(fs::path data,Publish send);
    ~Browser();
    uint64_t open(Browse request);
    void cancel();
    void stop();
};
} // namespace c2
