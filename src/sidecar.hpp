#pragma once
#include "selection.hpp"
namespace c2 {
// Adobe crop bounds are normalized in the un-oriented active area. The UI
// works in upright coordinates. No preview buffer or window coordinates on disk.
struct Crop {
    Box rect;
    float angle=0;
    bool operator==(const Crop&) const=default;
    bool valid() const {return rect.valid()||(angle!=0&&(rect.w!=0||rect.h!=0));}
};
enum Field : unsigned { Rating=1, Label=2, Pick=4, Framing=8, AllFields=15 };
struct Metadata {
    int rating=-2; // absent, -1 (legacy reject), 0..5
    int flag=0;
    std::string label;
    Crop crop;
    int orientation=0;
    bool warped=false,lens=false;
    std::string geometry;
    bool operator==(const Metadata&) const=default;
    bool empty() const {return rating==-2&&!flag&&label.empty()&&!crop.valid()&&!orientation&&!warped&&!lens&&geometry.empty();}
    std::string pack() const;
    static Metadata unpack(const std::string&);
    unsigned diff(const Metadata&) const;
    void overlay(const Metadata&,unsigned fields);
};
struct Projection {
    std::array<float,4> x{1,0,0,0},y{0,1,0,0};
    bool operator==(const Projection&) const=default;
    Aspect size(Aspect image) const;
    Box source(float u,float v) const;
    Box project(float u,float v) const;
};
Crop decodeCrop(const Metadata&,const Meta&);
Crop encodeCrop(Crop display,const Meta&,int orientation);
Projection projectCrop(const Meta&,int orientation,Crop display);
struct LabelSet {
    std::array<std::wstring,5> names{L"红色",L"黄色",L"绿色",L"蓝色",L"紫色"};
    int index(const std::string& label) const;
    std::string name(int i) const {return i?utf8(names.at(i-1)):"";}
    Mark mark(const Metadata& data) const {return {std::max(0,data.rating),index(data.label),data.flag};}
    Metadata fromMark(Mark m) const {return {m.stars?m.stars:-2,m.flag,name(m.color)};}
    void load(const fs::path& dir);
};
Metadata readMetadata(std::string_view xml);
std::string patchMetadata(std::string xml,const Metadata&,unsigned fields);
struct RatingField {int value=-2;};
inline RatingField readRating(std::string_view xml){return {readMetadata(xml).rating};}
inline std::string ratedXml(std::string xml,int rating){
    if(rating< -1||rating>5)throw Problem("XMP 评分无效");
    return patchMetadata(std::move(xml),Metadata{rating},Rating);
}
}
