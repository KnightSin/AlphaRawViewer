#pragma once
#include "library.hpp"

namespace c2 {
struct Stack {
    std::string key;
    std::vector<int> members; // indices in the unfiltered source, oldest first
    int cover=-1;
    bool collapsed=true,manual=false;
};
struct FileNo {std::wstring prefix,digits;int number=-1;};
FileNo fileNumber(const fs::path&);
bool sameBurst(const Photo&,const Photo&,int intervalMs);

class Stacks {
    struct Choice {std::string cover;bool collapsed=true;};
    std::unordered_map<std::string,std::string> manual_;
    std::unordered_map<std::string,Choice> choices_;
    std::vector<int> mapping_;
    std::vector<Stack> groups_;
    Db db_;
    void save(const Stack&,std::span<const Item>);
public:
    bool automatic=true;
    int interval=500;
    explicit Stacks(const fs::path&);
    void rebuild(std::span<const Item>,bool reversed);
    const Stack* get(int i) const;
    int count() const {return int(groups_.size());}
    void project(std::span<const Item>,bool reverse,const std::function<bool(const Item&)>&,
        std::vector<int>& result) const;
    void assign(std::span<const Item>,const std::vector<int>& selected,bool dissolve);
    void fold(std::span<const Item>,int index,bool collapse);
    void cover(std::span<const Item>,int index);
};
}
