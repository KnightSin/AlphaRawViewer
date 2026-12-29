#pragma once
#include "core.hpp"

namespace c2 {
struct Looks {
    std::wstring_view title;
    std::array<std::wstring_view,11> names,labels;
};
const Looks& cameraLooks(Brand brand);
inline constexpr std::array<std::wstring_view,5> presetNames{
    L"无预设",L"风光通透",L"高光柔化",L"暖调胶片",L"冷雾青灰"};

struct RGB {
    float r=0,g=0,b=0;
    RGB operator+(RGB s) const {return {r+s.r,g+s.g,b+s.b};}
    RGB operator-(RGB s) const {return {r-s.r,g-s.g,b-s.b};}
    RGB operator*(float s) const {return {r*s,g*s,b*s};}
    RGB clipped() const { return {std::clamp(r,0.f,1.f),std::clamp(g,0.f,1.f),std::clamp(b,0.f,1.f)}; }
    float y() const {return .2126f*r+.7152f*g+.0722f*b;}
};
struct Node { RGB color; float alpha=1; };
struct Cube {
    uint64_t serial;
    int size;
    RGB low{},high{1,1,1};
    std::vector<Node> values;
    explicit Cube(int size);
    RGB sample(RGB in) const;
};
using CubePtr=std::shared_ptr<const Cube>;
CubePtr readLut(const fs::path& path,const Cancel& cancel={});
CubePtr makeGrade(int look,int preset,const CubePtr& custom={},Brand brand=Brand::Sony);
CubePtr monitorTransform(const fs::path& profile);
struct Histogram {
    // RGB and luma, followed by the number of near-black and clipped pixels.
    std::array<uint32_t,1026> bins{};
    std::array<double,4> means{};
    double black=0, white=0;
    uint64_t count=0;
    uint64_t revision=0;
    bool sampled=false;
    void summarize();
};
Histogram analyzeCPU(const Frame&,Box region={},const CubePtr& grade={},int step=1);
} // namespace c2
