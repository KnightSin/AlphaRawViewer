#pragma once
#include "core.hpp"

namespace c2 {
inline constexpr std::array<std::wstring_view,11> lookNames{
    L"拍摄时",L"ST",L"PT",L"NT",L"VV",L"VV2",L"FL",L"IN",L"SH",L"BW",L"SE"};
inline constexpr std::array<std::wstring_view,11> lookLabels{
    L"拍摄时",L"标准",L"人像",L"中性",L"鲜明",L"鲜明 2",L"胶片",L"即时",L"柔和",L"黑白",L"棕褐"};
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
CubePtr makeGrade(int look,int preset,const CubePtr& custom={});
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
