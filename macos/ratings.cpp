#include "ratings.hpp"

namespace alpha {
ColorNames::ColorNames(std::string_view rest){
    for(int i=1;i<=5;++i){
        auto end=rest.find('\n');
        auto line=rest.substr(0,end);
        if(line.starts_with("\xef\xbb\xbf"))line.remove_prefix(3);
        if(line.ends_with('\r'))line.remove_suffix(1);
        auto name=wide(line);
        auto key=lower(name);
        auto last=keys_.begin()+i;
        if(name.empty() || name.size()>128 || utf8(name)!=line ||
           std::any_of(name.begin(),name.end(),[](wchar_t c){return c<32;}) ||
           std::find(keys_.begin()+1,last,key)!=last)
            throw Problem("请按红黄绿蓝紫的顺序填写五个不同的 UTF-8 标签名");
        keys_[i]=std::move(key);names_[i]=line;
        rest=end==rest.npos?std::string_view{}:rest.substr(end+1);
    }
}
int ColorNames::index(const std::string& name) const {
    if(name.empty())return 0;
    std::wstring key;
    if(custom()){
        key=lower(wide(name));
        for(int i=1;i<=5;++i)if(key==keys_[i])return i;
    }
    for(int i=1;i<=5;++i)if(name==stockColors.name(i) || name==std::string_view(stockColors.name(i)).substr(0,3))return i;
    constexpr std::wstring_view english[]{L"",L"red",L"yellow",L"green",L"blue",L"purple"};
    if(!custom())key=lower(wide(name));
    for(int i=1;i<=5;++i)if(key==english[i])return i;
    return 0;
}
Mark Tags::mark(const ColorNames& colors) const {
    return {std::max(0,rating),colors.index(label),flag};
}
void Tags::change(Field field,int v,const ColorNames& colors){
    switch(field){
    case Field::Flag:flag=std::clamp(v,-1,1);break;
    case Field::Stars:
        // Decreasing an unrated photo must leave absent and legacy -1
        // ratings alone. Clamp the step before deciding whether it changed.
        v=std::clamp(v,0,5);
        if(v!=std::max(0,rating))rating=v;
        break;
    case Field::Color:label=colors.name(std::clamp(v,0,5));break;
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
