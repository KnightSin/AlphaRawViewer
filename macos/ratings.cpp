#include "ratings.hpp"

namespace alpha {
namespace {
// Match the stock Windows label set. Keep these small lookups independent
// of the Windows crop / journal parser, which requires float from_chars.
constexpr std::string_view names[]{"","红色","黄色","绿色","蓝色","紫色"};
int labelIndex(const std::string& name){
    if(name.empty())return 0;
    for(int i=1;i<=5;++i)if(name==names[i] || name==names[i].substr(0,3))return i;
    constexpr std::wstring_view english[]{L"",L"red",L"yellow",L"green",L"blue",L"purple"};
    auto key=lower(wide(name));
    for(int i=1;i<=5;++i)if(key==english[i])return i;
    return 0;
}
}
Mark Tags::mark() const {
    return {std::max(0,rating),labelIndex(label),flag};
}
void Tags::change(Field field,int v){
    switch(field){
    case Field::Flag:flag=std::clamp(v,-1,1);break;
    case Field::Stars:if(v!=std::max(0,rating))rating=std::clamp(v,0,5);break;
    case Field::Color:label=names[std::clamp(v,0,5)];break;
    }
}
void Tags::copy(const Tags& from,Field field){
    switch(field){
    case Field::Flag:flag=from.flag;break;
    case Field::Stars:rating=from.rating;break;
    case Field::Color:label=from.label;break;
    }
}
bool Filter::match(const Photo& p,Mark m,bool companion) const {
    if(paired && !companion)return false;
    if(byMark() && (!p.meta.raw || m.stars<stars || (color && color!=m.color) ||
        (flags && flags!=7 && !selected(m.flag))))return false;
    return query.empty() || p.search.find(query)!=std::wstring::npos;
}
} // namespace alpha
