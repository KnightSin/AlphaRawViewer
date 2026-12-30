#pragma once
#include "stacks.hpp"
namespace c2 {
struct MoveFileEntry {
    fs::path name;
    FileVersion version;
    bool operator==(const MoveFileEntry&) const=default;
};
struct MovePlan {
    fs::path parent;
    std::wstring folder;
    std::vector<MoveFileEntry> files;
    std::vector<Item> photos;
    uint64_t bytes=0;
    int visible=0;
    bool selection=false;
    fs::path existing;
    std::string parentId,existingId;
    fs::path target() const {return existing.empty()?parent/folder:existing;}
    void useExisting(const fs::path& destination);
};
MovePlan planMove(std::vector<Item> items);
bool validFolder(std::wstring_view name);
class Moves {
    fs::path db_;
public:
    explicit Moves(const fs::path& dir):db_(dir/L"move.sqlite3"){}
    std::wstring recover();
    void execute(MovePlan&,bool reverse=false,bool history=false,const std::function<void(size_t)>& progress={});
};
}
