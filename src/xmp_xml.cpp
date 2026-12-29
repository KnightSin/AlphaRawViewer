#include "sidecar.hpp"
#include <charconv>
#include <map>
#include <objbase.h>
#include <xmllite.h>
#include <shlwapi.h>
#include <wrl/client.h>
namespace c2 {
namespace {
constexpr std::wstring_view rdf=L"http://www.w3.org/1999/02/22-rdf-syntax-ns#";
constexpr std::wstring_view xmp=L"http://ns.adobe.com/xap/1.0/";
void requireXml(bool ok){if(!ok)throw Problem("XMP 损坏、格式不支持或字段不唯一，已保留原文件");}
bool space(char c){return c==' '||c=='\t'||c=='\r'||c=='\n';}
// XmlLite validates the document and resolves namespace aliases. Track the original
// UTF-8 token offsets in parallel; never round-trip Lightroom data through a DOM.
struct Token {
    size_t start,end,nameEnd;
};
Token nextTag(std::string_view s,size_t& cursor) {
    for(;;){
        size_t p=s.find('<',cursor);
        requireXml(p!=s.npos);
        auto tail=s.substr(p);
        std::string_view skip=tail.starts_with("<?")?"?>":tail.starts_with("<!--")?"-->":
            tail.starts_with("<![CDATA[")?"]]>":tail.starts_with("</")?">":"";
        if(!skip.empty()){
            auto e=s.find(skip,p+2);requireXml(e!=s.npos);cursor=e+skip.size();continue;
        }
        auto name=s.find_first_of(" \t\r\n/>",p+1);
        requireXml(name!=s.npos && !tail.starts_with("<!"));
        char quote=0;
        for(size_t i=name;i<s.size();++i){
            if(quote){if(s[i]==quote)quote=0;continue;}
            if(s[i]=='\''||s[i]=='"')quote=s[i];
            else if(s[i]=='>'){cursor=i+1;return {p,i,name};}
        }
        throw Problem("XMP 标签不完整");
    }
}
constexpr std::wstring_view dm=L"http://ns.adobe.com/xmp/1.0/DynamicMedia/";
constexpr std::wstring_view crs=L"http://ns.adobe.com/camera-raw-settings/1.0/";
constexpr std::wstring_view tiff=L"http://ns.adobe.com/tiff/1.0/";
constexpr std::wstring_view domains[]{xmp,dm,crs,tiff};
constexpr std::string_view aliases[]{"xmp","xmpDM","crs","tiff"};
enum Key {Rate,Color,PickValue,Good,HasCrop,Left,Top,Right,Bottom,Angle,Constrain,Unit,HasSettings,Orientation,KeyCount};
constexpr std::wstring_view keys[]{L"Rating",L"Label",L"pick",L"good",L"HasCrop",L"CropLeft",L"CropTop",L"CropRight",
    L"CropBottom",L"CropAngle",L"CropConstrainToWarp",L"CropConstrainToUnitSquare",L"HasSettings",L"Orientation"};
int domain(int k){return k<PickValue?0:k<HasCrop?1:k<Orientation?2:3;}
struct Slot {
    size_t start=0,end=0,first=0,last=0;
    std::string value;
    bool found() const {return end>start;}
};
struct Packet {
    Metadata data;
    size_t insert=0;
    std::array<std::string,4> prefix;
    Slot slots[KeyCount];
};
float number(const std::string& txt){
    float x{};
    auto s=txt.data(),e=s+txt.size();
    auto [p,rc]=std::from_chars(s+(txt.starts_with('+')?1:0),e,x);
    requireXml(p==e && rc==std::errc{} && std::isfinite(x));return x;
}
bool yes(std::string v){
    for(auto& c:v)if(c>='A'&&c<='Z')c+=32;
    requireXml(v=="1"||v=="0"||v=="true"||v=="false");
    return v=="1"||v=="true";
}
std::string escaped(const std::string& value){
    std::string out;
    for(auto c:value)switch(c){
        case '<':out+="&lt;";break;
        case '>':out+="&gt;";break;
        case '&':out+="&amp;";break;
        case '\'':out+="&apos;";break;
        case '"':out+="&quot;";break;
        default:out+=c;
    }
    return out;
}
Packet parse(std::string_view xml){
    requireXml(!xml.empty() && xml.size()<=64*MiB && xml.find('\0')==xml.npos &&
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,xml.data(),int(xml.size()),nullptr,0)>0);
    Microsoft::WRL::ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(xml.data()),UINT(xml.size())));
    Microsoft::WRL::ComPtr<IXmlReader> reader;
    requireXml(stream && SUCCEEDED(CreateXmlReader(IID_PPV_ARGS(&reader),nullptr)) &&
        SUCCEEDED(reader->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Prohibit)) &&
        SUCCEEDED(reader->SetProperty(XmlReaderProperty_MaxElementDepth,128)) &&
        SUCCEEDED(reader->SetInput(stream.Get())));
    auto name=[&]{
        const wchar_t *ns=nullptr,*local=nullptr;
        requireXml(SUCCEEDED(reader->GetNamespaceUri(&ns,nullptr)) && SUCCEEDED(reader->GetLocalName(&local,nullptr)));
        return std::pair{std::wstring_view(ns?ns:L""),std::wstring_view(local?local:L"")};
    };
    auto qualified=[&]{
        const wchar_t* q=nullptr;requireXml(SUCCEEDED(reader->GetQualifiedName(&q,nullptr))&&q);
        return utf8(q);
    };
    size_t offset=0;

    auto value=[&]{
        const wchar_t* v=nullptr;UINT len=0;
        requireXml(SUCCEEDED(reader->GetValue(&v,&len)));
        return len?utf8(std::wstring_view(v,len)):std::string{};
    };
    Packet packet;auto& data=packet.data;
    auto locate=[&](std::wstring_view uri,std::wstring_view field)->int{
        for(int i=0;i<KeyCount;++i)if(uri==domains[domain(i)]&&field==keys[i])return i;
        return -1;
    };
    auto record=[&](int key,Slot s){
        requireXml(!packet.slots[key].found() && s.first<=s.last && s.last<=xml.size());
        if(key!=Color){
            while(s.first<s.last&&space(xml[s.first]))++s.first;
            while(s.last>s.first&&space(xml[s.last-1]))--s.last;
            s.value=std::string(xml.substr(s.first,s.last-s.first));
        }
        packet.slots[key]=std::move(s);
    };
    XmlNodeType kind{};HRESULT hr;
    int root=-1,description=-1,child=-1;
    while((hr=reader->Read(&kind))==S_OK){
        if(child>=0){
            if(kind==XmlNodeType_Text||kind==XmlNodeType_Whitespace){
                if(child==Color)packet.slots[child].value+=value();
                continue;
            }
            requireXml(kind==XmlNodeType_EndElement);
            child=-1;
        }
        if(kind==XmlNodeType_XmlDeclaration && reader->MoveToAttributeByName(L"encoding",nullptr)==S_OK){
            requireXml(lower(wide(value()))==L"utf-8");reader->MoveToElement();
        }
        if(kind!=XmlNodeType_Element)continue;
        auto tag=nextTag(xml,offset);
        requireXml(xml.substr(tag.start+1,tag.nameEnd-tag.start-1)==qualified());
        UINT level=0;requireXml(SUCCEEDED(reader->GetDepth(&level)));
        int depth=int(level);
        auto [ns,key]=name();
        if(depth==0)requireXml((ns==rdf&&key==L"RDF")||
            (ns==L"adobe:ns:meta/"&&(key==L"xmpmeta"||key==L"xapmeta")));
        if(depth<=description)description=-1;
        if(depth<=root)root=-1;
        if(ns==rdf&&key==L"RDF"&&depth<=1){requireXml(!packet.insert);root=depth;}
        bool main=root>=0&&depth==root+1&&ns==rdf&&key==L"Description";
        bool first=main&&!packet.insert;
        if(main){description=depth;if(first)packet.insert=tag.nameEnd;}
        if(description>=0&&depth==description+1){
            int k=locate(ns,key);
            if(k>=0){
                if(reader->IsEmptyElement()){
                    requireXml(k==Color);
                    record(k,{tag.start,offset,offset,offset,{}});
                }else{
                    auto end=xml.find('<',offset);
                    requireXml(end!=xml.npos&&xml.substr(end,2)=="</");
                    auto close=xml.find('>',end);
                    requireXml(close!=xml.npos);
                    record(k,{tag.start,close+1,offset,end,{}});
                    child=k;
                }
            }else if(ns==crs&&(key.starts_with(L"Perspective")||key==L"LensProfileEnable"||key.starts_with(L"Upright"))){
                data.warped=true;
            }
        }
        if(!main)continue; // Never touch nested history, masks or snapshots.
        size_t i=tag.nameEnd;
        for(HRESULT a=reader->MoveToFirstAttribute();a==S_OK;a=reader->MoveToNextAttribute()){
            size_t start=i;
            while(i<tag.end&&space(xml[i]))++i;
            auto q=qualified();requireXml(xml.substr(i,q.size())==q);
            i=xml.find_first_of("\"'",i+q.size());requireXml(i<tag.end);
            auto end=xml.find(xml[i],i+1);requireXml(end<tag.end);
            auto [uri,field]=name();
            if(first&&q.starts_with("xmlns:")){
                auto nsValue=wide(value());
                for(int d=0;d<4;++d)if(nsValue==domains[d])packet.prefix[d]=q.substr(6);
            }
            int k=locate(uri,field);
            if(k>=0)record(k,{start,end+1,i+1,end,value()});
            if(uri==rdf&&field==L"about")requireXml(i+1==end);
            if(uri==crs){
                bool perspective=field.starts_with(L"Perspective");
                bool lens=field.starts_with(L"LensProfile")||field==L"LensManualDistortionAmount";
                if(perspective||lens||field.starts_with(L"Upright")||field==L"CropConstrainToWarp"){
                    auto v=value();
                    if(field!=L"CropConstrainToWarp")data.geometry+=q+"="+v+"\n";
                    if(field==L"LensProfileEnable")data.lens=yes(v);
                    if(perspective&&field!=L"PerspectiveUprightVersion"&&field!=L"PerspectiveUprightCenterMode"&&
                       number(v)!=(field==L"PerspectiveScale"?100.f:0.f))data.warped=true;
                    if((field==L"LensManualDistortionAmount"||field==L"CropConstrainToWarp")&&number(v)!=0)data.warped=true;
                }
            }
            i=end+1;
        }
        reader->MoveToElement();
    }
    requireXml(hr==S_FALSE&&packet.insert&&child<0);
    auto& v=packet.slots;
    auto integer=[&](Key k,int min,int max){
        float n=number(v[k].value);requireXml(n>=min&&n<=max&&float(int(n))==n);return int(n);
    };
    if(v[Rate].found())data.rating=integer(Rate,-1,5);
    data.label=v[Color].value;
    if(v[PickValue].found())data.flag=integer(PickValue,-1,1);
    if(v[Good].found()){
        int flag=yes(v[Good].value)?1:-1;
        requireXml(!v[PickValue].found()||flag==data.flag);
        data.flag=flag;
    }
    if(v[Orientation].found())data.orientation=integer(Orientation,1,8);
    if(v[HasCrop].found()?yes(v[HasCrop].value):(v[Left].found()&&v[Top].found()&&v[Right].found()&&v[Bottom].found())){
        float l=number(v[Left].value),t=number(v[Top].value),r=number(v[Right].value),b=number(v[Bottom].value);
        auto a=v[Angle].found()?number(v[Angle].value):0.f;
        requireXml(((l<r&&t<b)||(a!=0&&(l!=r||t!=b)))&&l>=-4&&t>=-4&&r<=5&&b<=5&&std::abs(a)<=360);
        if(std::min({l,t,r,b})<-.000001f||std::max({l,t,r,b})>1.000001f||std::abs(a)>45)data.warped=true;
        data.crop={{l,t,r-l,b-t},a};
    }
    return packet;
}
}
Metadata readMetadata(std::string_view xml){return parse(xml).data;}
std::string patchMetadata(std::string xml,const Metadata& desired,unsigned fields){
    if(xml.empty())xml=R"(<x:xmpmeta xmlns:x="adobe:ns:meta/">
 <rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">
  <rdf:Description rdf:about=""/>
 </rdf:RDF>
</x:xmpmeta>
)";
    auto packet=parse(xml);
    auto target=packet.data;target.overlay(desired,fields);
    struct Patch {size_t start,end;std::string text;};
    std::vector<Patch> edits;
    std::string attrs;
    auto set=[&](Key k,std::string value,bool remove=false){
        auto& slot=packet.slots[k];
        if(remove){
            if(slot.found())edits.push_back({slot.start,slot.end,{}});
            return;
        }
        if(slot.found() && slot.first!=slot.end){
            if(slot.value!=value)edits.push_back({slot.first,slot.last,escaped(value)});
            return;
        }
        if(slot.found())edits.push_back({slot.start,slot.end,{}});
        int d=domain(k);auto& p=packet.prefix[d];
        if(p.empty()){
            p=aliases[d];
            if(xml.find("xmlns:"+p)!=xml.npos){
                p="c2"+p;while(xml.find("xmlns:"+p)!=xml.npos)p+='x';
            }
            attrs+=" xmlns:"+p+"=\""+utf8(domains[d])+"\"";
        }
        attrs+=" "+p+":"+utf8(keys[k])+"=\""+escaped(value)+"\"";
    };
    if(fields&Rating)set(Rate,std::to_string(target.rating),target.rating==-2);
    if(fields&Label)set(Color,target.label,target.label.empty());
    if(fields&Pick){
        set(PickValue,std::to_string(target.flag));set(Good,target.flag>0?"true":"false",!target.flag);
    }
    if(fields&Framing){
        if(target.warped)throw Problem("已保留 Lightroom 几何变换，无法安全修改裁切");
        auto b=target.crop.rect;
        if(target.crop.valid()){
            set(HasSettings,"True");set(HasCrop,"True");
            set(Left,std::format("{}",b.x));set(Top,std::format("{}",b.y));
            set(Right,std::format("{}",b.x+b.w));set(Bottom,std::format("{}",b.y+b.h));
            set(Angle,std::format("{}",target.crop.angle));
            if(!packet.slots[Constrain].found())set(Constrain,"0");
            if(!packet.slots[Unit].found())set(Unit,"1");
        }else{
            for(auto k:{HasCrop,Left,Top,Right,Bottom,Angle,Constrain,Unit})set(k,{},true);
        }
    }
    if(!attrs.empty())edits.push_back({packet.insert,packet.insert,std::move(attrs)});
    std::sort(edits.begin(),edits.end(),[](auto& a,auto& b){return a.start!=b.start?a.start>b.start:a.end>b.end;});
    for(auto& e:edits)xml.replace(e.start,e.end-e.start,e.text);
    requireXml(readMetadata(xml).diff(target)==0);
    return xml;
}
}
