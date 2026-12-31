#include "ratings.hpp"
#include <libxml/xmlreader.h>
#include <charconv>
#include <map>

// Match the Windows 3.2.0 packet format, including namespace aliases and
// element form. Use libxml2 for XML validation and namespace resolution,
// retaining byte ranges to avoid reserializing unrelated Lightroom settings.
namespace alpha {
namespace {
constexpr std::string_view rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#";
constexpr std::string_view domains[]{"http://ns.adobe.com/xap/1.0/","http://ns.adobe.com/xmp/1.0/DynamicMedia/"};
constexpr std::string_view names[]{"Rating","Label","pick","good"};
enum Key {Rating,Label,PickValue,Good};
struct Slot {
    size_t start=0,end=0,first=0,last=0;
    std::string value;
    bool found() const {return end>start;}
};
struct Packet {
    Tags tags;
    Slot slots[4];
    size_t insert=0;
    std::string prefix[2];
};
void require(bool ok){
    if(!ok)throw Problem("XMP 损坏、格式不支持或字段不唯一，已保留原文件");
}
bool space(char c){return c==' ' || c=='\t' || c=='\r' || c=='\n';}
std::string_view text(const xmlChar* s){
    return s?reinterpret_cast<const char*>(s):"";
}
int identify(std::string_view uri,std::string_view name){
    for(int i=0;i<4;++i)if(uri==domains[i/2] && name==names[i])return i;
    return -1;
}
std::string escaped(std::string_view value){
    std::string out;
    for(auto c:value)switch(c){
        case '<':out+="&lt;";break;
        case '>':out+="&gt;";break;
        case '&':out+="&amp;";break;
        case '\'':out+="&apos;";break;
        case '"':out+="&quot;";break;
        case '\r':out+="&#13;";break;
        case '\n':out+="&#10;";break;
        case '\t':out+="&#9;";break;
        default:out+=c;
    }
    return out;
}
struct Tag {
    size_t start,nameEnd,end;
};
Tag nextTag(std::string_view s,size_t& cursor){
    for(;;){
        auto p=s.find('<',cursor);
        require(p!=s.npos);
        auto tail=s.substr(p);
        std::string_view terminator=tail.starts_with("<?")?"?>":tail.starts_with("<!--")?"-->":
            tail.starts_with("<![CDATA[")?"]]>":tail.starts_with("</")?">":"";
        if(!terminator.empty()){
            auto e=s.find(terminator,p+2);require(e!=s.npos);
            cursor=e+terminator.size();continue;
        }
        auto name=s.find_first_of(" \t\r\n/>",p+1);
        require(name!=s.npos && !tail.starts_with("<!"));
        char quote=0;
        for(size_t i=name;i<s.size();++i){
            if(quote){if(s[i]==quote)quote=0;continue;}
            if(s[i]=='\'' || s[i]=='"')quote=s[i];
            else if(s[i]=='>'){cursor=i+1;return {p,name,i};}
        }
        throw Problem("XMP 标签不完整");
    }
}
Packet parse(std::string_view xml){
    require(!xml.empty() && xml.size()<=64*MiB && xml.find('\0')==xml.npos &&
        xml.find("<!DOCTYPE")==xml.npos && xml.find("<!ENTITY")==xml.npos);
    constexpr int options=XML_PARSE_NONET|XML_PARSE_NOERROR|XML_PARSE_NOWARNING;
    std::unique_ptr<xmlTextReader,decltype(&xmlFreeTextReader)> owner(
        xmlReaderForMemory(xml.data(),int(xml.size()),nullptr,nullptr,options),xmlFreeTextReader);
    auto r=owner.get();
    require(r!=nullptr);
    Packet packet;
    auto record=[&](int key,Slot slot){
        require(!packet.slots[key].found() && slot.first<=slot.last && slot.last<=xml.size());
        if(key!=Label){
            while(slot.first<slot.last && space(xml[slot.first]))++slot.first;
            while(slot.first<slot.last && space(xml[slot.last-1]))--slot.last;
            slot.value=std::string(xml.substr(slot.first,slot.last-slot.first));
        }
        packet.slots[key]=std::move(slot);
    };
    auto uri=[&]{return text(xmlTextReaderConstNamespaceUri(r));};
    auto local=[&]{return text(xmlTextReaderConstLocalName(r));};
    auto qualified=[&]{return text(xmlTextReaderConstName(r));};
    auto value=[&]{return text(xmlTextReaderConstValue(r));};
    size_t cursor=0;
    int root=-1,description=-1,child=-1,status=0;
    while((status=xmlTextReaderRead(r))==1){
        int depth=xmlTextReaderDepth(r),kind=xmlTextReaderNodeType(r);
        require(depth>=0 && depth<128 && kind!=XML_READER_TYPE_DOCUMENT_TYPE &&
                kind!=XML_READER_TYPE_ENTITY_REFERENCE);
        if(child>=0){
            if(kind==XML_READER_TYPE_TEXT || kind==XML_READER_TYPE_WHITESPACE ||
               kind==XML_READER_TYPE_SIGNIFICANT_WHITESPACE){
                if(child==Label)packet.slots[child].value+=value();
                continue;
            }
            require(kind==XML_READER_TYPE_END_ELEMENT);
            child=-1;
        }
        if(kind!=XML_READER_TYPE_ELEMENT)continue;
        auto tag=nextTag(xml,cursor);
        require(xml.substr(tag.start+1,tag.nameEnd-tag.start-1)==qualified());
        if(depth==0){
            auto encoding=text(xmlTextReaderConstEncoding(r));
            require(encoding.empty() || lower(wide(encoding))==L"utf-8");
            require((uri()==rdf && local()=="RDF") ||
                    (uri()=="adobe:ns:meta/" && (local()=="xmpmeta" || local()=="xapmeta")));
        }
        if(depth<=description)description=-1;
        if(depth<=root)root=-1;
        if(uri()==rdf && local()=="RDF" && depth<=1){require(!packet.insert);root=depth;}
        bool main=root>=0 && depth==root+1 && uri()==rdf && local()=="Description";
        if(description>=0 && depth==description+1){
            int key=identify(uri(),local());
            if(key>=0){
                if(xmlTextReaderIsEmptyElement(r)){
                    require(key==Label);
                    record(key,{tag.start,cursor,cursor,cursor,{}});
                }else{
                    auto end=xml.find('<',cursor);
                    require(end!=xml.npos && xml.substr(end,2)=="</");
                    auto close=xml.find('>',end);require(close!=xml.npos);
                    record(key,{tag.start,close+1,cursor,end,{}});
                    child=key;
                }
            }
        }
        if(!main)continue;
        description=depth;
        bool first=!packet.insert;
        if(first)packet.insert=tag.nameEnd;
        // libxml2 may return xmlns declarations before ordinary attributes.
        // Match by qualified name rather than assuming source order.
        std::map<std::string_view,Slot> attrs;
        for(size_t i=tag.nameEnd;i<tag.end;){
            size_t start=i;
            while(i<tag.end && space(xml[i]))++i;
            if(i==tag.end || xml[i]=='/')break;
            auto stop=xml.find_first_of("= \t\r\n",i);require(stop<tag.end);
            auto name=xml.substr(i,stop-i);
            auto quote=xml.find_first_of("\"'",stop);require(quote<tag.end);
            auto end=xml.find(xml[quote],quote+1);require(end<tag.end);
            require(attrs.emplace(name,Slot{start,end+1,quote+1,end,{}}).second);
            i=end+1;
        }
        for(int a=xmlTextReaderMoveToFirstAttribute(r);a==1;a=xmlTextReaderMoveToNextAttribute(r)){
            auto q=qualified();auto it=attrs.find(q);
            require(it!=attrs.end());
            if(first && q.starts_with("xmlns:"))
                for(int i=0;i<2;++i)if(value()==domains[i])packet.prefix[i]=q.substr(6);
            int key=identify(uri(),local());
            if(key>=0){
                auto slot=it->second;
                if(key==Label)slot.value=value();
                record(key,std::move(slot));
            }
            if(uri()==rdf && local()=="about")require(value().empty());
        }
        xmlTextReaderMoveToElement(r);
    }
    require(status==0 && packet.insert && child<0);
    auto& slots=packet.slots;
    auto integer=[&](int key,int maximum){
        auto& v=slots[key].value;
        auto begin=v.data(),end=begin+v.size();
        if(v.starts_with('+'))++begin;
        int n=0;
        auto [p,ec]=std::from_chars(begin,end,n);
        require(ec==std::errc{} && n>=-1 && n<=maximum);
        // Some editors emit an integral decimal such as 4.0.
        if(p!=end && *p=='.'){
            ++p;require(p!=end);
            while(p!=end && *p=='0')++p;
        }
        require(p==end);
        return n;
    };
    if(slots[Rating].found())packet.tags.rating=integer(Rating,5);
    packet.tags.label=slots[Label].value;
    if(slots[PickValue].found())packet.tags.flag=integer(PickValue,1);
    if(slots[Good].found()){
        auto s=lower(wide(slots[Good].value));
        require(s==L"true" || s==L"false" || s==L"1" || s==L"0");
        int flag=s==L"true" || s==L"1"?1:-1;
        require(!slots[PickValue].found() || packet.tags.flag==flag);
        packet.tags.flag=flag;
    }
    return packet;
}
} // namespace
Tags readTags(std::string_view xml){return parse(xml).tags;}
std::string patchTags(std::string xml,const Tags& desired,Field field){
    if(xml.empty())xml=R"(<x:xmpmeta xmlns:x="adobe:ns:meta/">
 <rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">
  <rdf:Description rdf:about=""/>
 </rdf:RDF>
</x:xmpmeta>
)";
    auto packet=parse(xml);
    auto target=packet.tags;target.copy(desired,field);
    require(target.rating>=-2 && target.rating<=5 && target.flag>=-1 && target.flag<=1);
    struct Patch {size_t start,end;std::string text;};
    std::vector<Patch> patches;
    std::string attrs;
    auto set=[&](int key,const std::string& value,bool remove=false){
        auto& slot=packet.slots[key];
        if(slot.found()){
            if(remove || slot.first==slot.end)patches.push_back({slot.start,slot.end,{}});
            else {
                if(slot.value!=value)patches.push_back({slot.first,slot.last,escaped(value)});
                return;
            }
        }
        if(remove)return;
        auto& prefix=packet.prefix[key/2];
        if(prefix.empty()){
            prefix=key/2?"xmpDM":"xmp";
            // Keep the stock Windows writer's namespace spelling when
            // a flag is written first (xmlns:xmpDM precedes xmlns:xmp).
            if(xml.find("xmlns:"+prefix)!=xml.npos){
                prefix="c2"+prefix;
                while(xml.find("xmlns:"+prefix)!=xml.npos)prefix+='x';
            }
            attrs+=" xmlns:"+prefix+"=\""+std::string(domains[key/2])+"\"";
        }
        attrs+=" "+prefix+":"+std::string(names[key])+"=\""+escaped(value)+"\"";
    };
    switch(field){
    case Field::Stars:set(Rating,std::to_string(target.rating),target.rating==-2);break;
    case Field::Color:set(Label,target.label,target.label.empty());break;
    case Field::Flag:
        set(PickValue,std::to_string(target.flag));
        set(Good,target.flag>0?"true":"false",target.flag==0);
        break;
    }
    std::sort(patches.begin(),patches.end(),[](auto& a,auto& b){return a.start>b.start;});
    for(auto& p:patches)xml.replace(p.start,p.end-p.start,p.text);
    xml.insert(packet.insert,attrs);
    require(readTags(xml)==target);
    return xml;
}
} // namespace alpha
