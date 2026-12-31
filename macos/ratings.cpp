#include "ratings.hpp"
#include "sidecar.hpp"

namespace alpha {
namespace { const c2::LabelSet labels; }
Mark Tags::mark() const {
    return {std::max(0,rating),labels.index(label),flag};
}
void Tags::change(Field field,int v){
    switch(field){
    case Field::Flag:flag=std::clamp(v,-1,1);break;
    case Field::Stars:if(v!=std::max(0,rating))rating=std::clamp(v,0,5);break;
    case Field::Color:label=labels.name(std::clamp(v,0,5));break;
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
