#pragma once
#include "core.hpp"
#include <unordered_map>
#include <unordered_set>

namespace alpha {
using namespace c2;

enum class Field {Flag,Stars,Color};

// Keep an absent rating distinct from zero, and preserve unknown Lightroom
// labels during edits to other fields, including undo of a batch.
struct Tags {
    int rating=-2, flag=0;
    std::string label;
    bool operator==(const Tags&) const = default;
    Mark mark() const;
    void change(Field field,int value);
    void copy(const Tags& from,Field field);
};
struct Review {
    Tags tags;
    std::string problem;
    fs::path sidecar;
    unsigned pending=0;
};
struct Filter {
    std::wstring query;
    unsigned flags=0;
    int stars=0,color=0;
    bool paired=false;
    void toggle(int flag){if(flag>=-1 && flag<=1)flags^=1u<<(1-flag);}
    bool selected(int flag) const {return flag>=-1 && flag<=1 && (flags&(1u<<(1-flag)));}
    bool byMark() const {return (flags && flags!=7) || stars || color;}
    bool active() const {return flags || stars || color || paired || !query.empty();}
    bool match(const Photo& p,Mark m,bool companion) const;
};
struct Edit {
    PhotoPtr photo;
    fs::path sidecar;
    Tags before,after;
};
struct Action {
    Field field{};
    std::vector<Edit> edits;
    PhotoPtr anchor;
    int skipped=0;
};
using Changes=std::shared_ptr<const Action>;
struct Outcome {
    Tags actual;
    std::string problem;
};

// The scan records the actual spelling of .xmp and .XMP. Two RAWs that
// would write the same sidecar are never silently coupled.
class Sidecars {
    struct Entry {int raws=0; fs::path xmp; bool duplicate=false;};
    std::unordered_map<std::wstring,Entry> entries_;
public:
    void add(const fs::path& name,bool xmp);
    Review read(const Photo& p) const;
};
Tags readTags(std::string_view xml);
std::string patchTags(std::string xml,const Tags& tags,Field field);
Outcome saveTags(const Edit& edit,Field field);
} // namespace alpha
