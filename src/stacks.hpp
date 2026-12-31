#pragma once
#include "library.hpp"

namespace c2 {
struct Stack {
    std::string key;
    std::vector<int> members; // indices in the unfiltered source, oldest first
    int cover=-1;
    bool collapsed=true,manual=false;
    int badgeOrder=0;
};
struct FileNo {std::wstring prefix,digits;int number=-1;};
FileNo fileNumber(const fs::path&);
bool sameBurst(const Photo&,const Photo&,int intervalMs);
void orderPhotos(std::vector<Item>&);
void prepareBurstHashes(std::span<Item>,const Cancel& cancel={});

enum class StackMode { Burst,Time };
class Stacks {
    struct Choice {std::string cover;bool collapsed=true;};
    std::unordered_map<std::string,std::string> manual_;
    // Automatic settings may temporarily supersede a hand-made group or
    // an explicit ungroup. Turning off automatic grouping restores them.
    std::unordered_set<std::string> manualOnly_;
    std::unordered_map<std::string,Choice> choices_;
    std::vector<int> mapping_;
    std::vector<Stack> groups_;
    Db db_;
    void save(const Stack&,std::span<const Item>);
public:
    bool automatic=true;
    StackMode mode=StackMode::Burst;
    bool pendingSamples=false;
    bool samplesEnabled() const {return automatic&&mode==StackMode::Burst;}
    const char* intervalKey() const {return mode==StackMode::Time?"stack.time.ms":"burst.ms";}
    int interval=500;
    explicit Stacks(const fs::path&);
    void remapIds(const std::unordered_map<std::string,std::string>& ids);
    void rebuild(std::span<const Item>,bool reversed);
    void reverse(std::span<const Item>,bool reversed);
    const Stack* get(int i) const;
    int count() const {return int(groups_.size());}
    void project(std::span<const Item>,bool reverse,const std::function<bool(const Item&)>&,
        std::vector<int>& result);
    void orderBadges(std::span<const int> visible,bool reverse);
    void assign(std::span<const Item>,const std::vector<int>& selected,bool dissolve);
    void applyRules(std::span<const Item>,bool reset);
    void fold(std::span<const Item>,int index,bool collapse);
    void cover(std::span<const Item>,int index);
};
}
