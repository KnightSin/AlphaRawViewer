#include "sidecar.hpp"
#include <charconv>
#include <fstream>
#include <set>
namespace c2 {
std::string Metadata::pack() const{
    auto b=crop.rect;
    return std::format("{} {} {} {} {} {} {} {} {} {} {}\n{}{}",rating,flag,b.x,b.y,b.w,b.h,crop.angle,
        orientation,int(warped),int(lens),geometry.size(),geometry,label);
}
Metadata Metadata::unpack(const std::string& value){
    Metadata d;
    auto p=value.data(),end=p+value.size();
    auto read=[&](auto& item,char delim=' '){
        auto [next,ec]=std::from_chars(p,end,item);
        if(ec!=std::errc{}||next==end||*next!=delim)throw Problem("同步记录损坏，请核对侧车文件");
        p=next+1;
    };
    auto& b=d.crop.rect;
    int warpValue=0,lensValue=0;size_t size=0;
    read(d.rating);read(d.flag);read(b.x);read(b.y);read(b.w);read(b.h);read(d.crop.angle);
    read(d.orientation);read(warpValue);read(lensValue);read(size,'\n');
    if(size>size_t(end-p)||d.rating< -2||d.rating>5||d.flag< -1||d.flag>1||d.orientation<0||d.orientation>8||
       !std::isfinite(b.x+b.y+b.w+b.h+d.crop.angle))throw Problem("同步记录不完整");
    d.warped=warpValue!=0;d.lens=lensValue!=0;
    d.geometry.assign(p,size);d.label.assign(p+size,end);
    return d;
}
unsigned Metadata::diff(const Metadata& other) const{
    auto a=crop.rect,b=other.crop.rect;
    auto eq=[](float x,float y){return std::abs(x-y)<.000001f;};
    bool same=eq(a.x,b.x)&&eq(a.y,b.y)&&eq(a.w,b.w)&&eq(a.h,b.h)&&eq(crop.angle,other.crop.angle);
    return (rating!=other.rating?Rating:0u)|(label!=other.label?Label:0u)|
        (flag!=other.flag?Pick:0u)|(!same?Framing:0u);
}
void Metadata::overlay(const Metadata& other,unsigned fields){
    if(fields&Rating)rating=other.rating;
    if(fields&Label)label=other.label;
    if(fields&Pick)flag=other.flag;
    if(fields&Framing)crop=other.crop;
}
int LabelSet::index(const std::string& label) const{
    if(label.empty())return 0;
    static constexpr std::wstring_view en[]{L"red",L"yellow",L"green",L"blue",L"purple"};
    auto key=lower(wide(label));
    for(int i=0;i<5;++i)if(lower(names[i])==key)return i+1;
    static const LabelSet cn;
    for(int i=0;i<5;++i)if(en[i]==key || cn.names[i]==key || cn.names[i].substr(0,1)==key)return i+1;
    return 0;
}
void LabelSet::load(const fs::path& dir){
    auto path=dir/L"Lightroom-labels.txt";
    if(!fs::exists(path))return;
    std::ifstream in(path,std::ios::binary);
    auto values=names;
    std::set<std::wstring> used;
    for(auto& v:values){
        std::string line;
        if(!std::getline(in,line))throw Problem("颜色配置需要五行标签名");
        if(line.starts_with("\xef\xbb\xbf"))line.erase(0,3);
        if(line.ends_with('\r'))line.pop_back();
        v=wide(line);
        if(v.empty()||v.size()>128||utf8(v)!=line||!used.insert(lower(v)).second||v.find_first_of(L"\t\r\n")!=v.npos)
            throw Problem("颜色配置无效，请按红黄绿蓝紫填写五个不同名称");
    }
    names=std::move(values);
}
}
