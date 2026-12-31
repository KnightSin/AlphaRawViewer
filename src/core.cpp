#include "core.hpp"
#ifdef _WIN32
#include <shlobj.h>
#endif
#include <cwctype>

namespace c2 {
#ifdef _WIN32
std::string utf8(std::wstring_view s) {
    if (s.empty()) return {};
    int n=WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    std::string out(n,0);
    if (n) WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),out.data(),n,nullptr,nullptr);
    return out;
}
std::wstring wide(std::string_view s) {
    if (s.empty()) return {};
    int n=MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),nullptr,0);
    std::wstring out(n,0);
    if(n) MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),out.data(),n);
    return out;
}
std::wstring lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(s.data(),DWORD(s.size()));
    return s;
}
bool samePath(const fs::path& a,const fs::path& b) {
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
static bool sameMake(std::wstring_view a,std::wstring_view b) {
    return a.size()==b.size() && CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_EQUAL;
}
#else
static bool sameMake(std::wstring_view a,std::wstring_view b) {
    return a.size()==b.size() && lower(std::wstring(a))==lower(std::wstring(b));
}
#endif
RawFormat rawFormat(std::wstring_view ext) {
    if(ext.size()!=4 || ext[0]!=L'.')return RawFormat::Unknown;
    auto ascii=[](wchar_t ch){return ch>=L'A' && ch<=L'Z'?wchar_t(ch+32):ch;};
    const wchar_t a=ascii(ext[1]),b=ascii(ext[2]),c=ascii(ext[3]);
    for(size_t i=0;i<std::size(rawExtensions);++i){
        auto suffix=rawExtensions[i];
        if(a==suffix[1] && b==suffix[2] && c==suffix[3])return RawFormat(i);
    }
    return RawFormat::Unknown;
}
Brand brandFromMake(std::wstring_view make){
    // LibRaw normally returns a canonical name. Handle retained EXIF names too.
    auto is=[&](std::wstring_view name){
        return sameMake(make,name);
    };
    if(is(L"Ricoh")||is(L"Ricoh Imaging Company, Ltd."))return Brand::Ricoh;
    if(is(L"Leica")||is(L"Leica Camera AG"))return Brand::Leica;
    if(is(L"DJI"))return Brand::DJI;
    if(is(L"Insta360")||is(L"Arashi Vision")||is(L"Arashi Vision Inc."))return Brand::Insta360;
    if(is(L"Hasselblad")||is(L"Victor Hasselblad AB"))return Brand::Hasselblad;
    if(is(L"Phase One")||is(L"Phase One A/S"))return Brand::PhaseOne;
    if(is(L"Fujifilm"))return Brand::Fujifilm;
    if(is(L"Panasonic"))return Brand::Panasonic;
    if(is(L"Sony"))return Brand::Sony;
    if(is(L"Nikon")||is(L"Nikon Corporation"))return Brand::Nikon;
    if(is(L"Canon"))return Brand::Canon;
    return Brand::Generic;
}
bool rawExtension(std::wstring_view ext) {return rawFormat(ext)!=RawFormat::Unknown;}
bool isRaw(const fs::path& p) { return rawExtension(p.extension().wstring()); }
bool sonyCamera(std::wstring_view make,std::wstring_view model) {
    if(!sameMake(make,L"SONY") ||
       model.size()>48 || !std::ranges::all_of(model,[](wchar_t c){
           return (c>=L'A' && c<=L'Z') || (c>=L'0' && c<=L'9') || c==L'-';
       }))return false;
    for(std::wstring_view family:{L"ILCE-",L"ILCA-",L"DSLR-",L"SLT-",L"NEX-",L"ZV-",
                                 L"DSC-",L"ILME-",L"ILX-",L"UMC-"})
        if(model.starts_with(family) && model.size()>family.size())return true;
    return false;
}
#ifdef _WIN32
bool isJpeg(const fs::path& p) {
    auto e = p.extension();
    return !_wcsicmp(e.c_str(),L".jpg") || !_wcsicmp(e.c_str(),L".jpeg");
}
bool skipAttributes(DWORD a) {
    // Avoid waking cloud placeholders and crossing a directory junction.
    return a==INVALID_FILE_ATTRIBUTES || (a & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS |
        FILE_ATTRIBUTE_RECALL_ON_OPEN)) || ((a&FILE_ATTRIBUTE_REPARSE_POINT) && (a&FILE_ATTRIBUTE_DIRECTORY));
}
uint64_t ticks(FILETIME t) { return (uint64_t(t.dwHighDateTime)<<32) | t.dwLowDateTime; }
std::wstring errorText(DWORD e) {
    wchar_t buf[512]{};
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,e,0,buf,512,nullptr);
    while (n && iswspace(buf[n-1])) --n;
    return n ? std::wstring(buf,n) : std::format(L"Windows 错误 {}",e);
}
fs::path appData() {
    PWSTR dir=nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_DONT_VERIFY,nullptr,&dir)))
        throw Problem("无法访问 LocalAppData");
    fs::path out(dir);
    CoTaskMemFree(dir);
    return out/L"AlphaRawViewer";
}
#endif
fs::path absolutePath(const fs::path& path) {
    std::error_code ec;
    auto full = fs::absolute(path,ec);
    if(ec) throw Problem("无效路径");
    return full.lexically_normal().make_preferred();
}
#ifdef _WIN32
std::wstring extendedPath(const fs::path& p) {
    const auto& s=p.native();
    // Win32's extended path prefix disables the usual slash normalization.
    if(s.find(L'/')!=std::wstring::npos)return extendedPath(p.lexically_normal().make_preferred());
    if(s.starts_with(L"\\\\?\\") || !p.is_absolute()) return s;
    return s.starts_with(L"\\\\") ? L"\\\\?\\UNC\\" + s.substr(2) : L"\\\\?\\"+s;
}

Input::Input(const fs::path& path) {
    auto name=extendedPath(path);
    h.reset(CreateFileW(name.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!h) throw Problem(utf8(errorText(GetLastError())));
    BY_HANDLE_FILE_INFORMATION info{};
    if(GetFileType(h.get())!=FILE_TYPE_DISK || !GetFileInformationByHandle(h.get(),&info) ||
       (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) throw Problem("无法读取文件属性");
    version_=fileVersion(info,path);
}
FileVersion fileVersion(const BY_HANDLE_FILE_INFORMATION& info,const fs::path& path){
    FileVersion version;
    version.size = (uint64_t(info.nFileSizeHigh)<<32) | info.nFileSizeLow;
    version.write = ticks(info.ftLastWriteTime);
    version.created = ticks(info.ftCreationTime);
    const uint64_t id = (uint64_t(info.nFileIndexHigh)<<32) | info.nFileIndexLow;
    // A creation time protects against a recycled file reference after deletion.
    if (info.dwVolumeSerialNumber && id) {
        version.id = std::format("{:08x}.{:016x}.{:016x}",info.dwVolumeSerialNumber,id,version.created);
    } else {
        version.id=std::format("p:{}:{:x}:{:x}",utf8(lower(path.native())),version.created, version.size);
    }
    return version;
}
Bytes Input::read(uint64_t off,size_t count) const {
    if(off>version_.size || count>version_.size-off || count>512*MiB) throw Problem("文件长度或偏移无效");
    Bytes buf(count);
    if (!count) return buf;
    LARGE_INTEGER pos{}; pos.QuadPart=off;
    if(!SetFilePointerEx(h.get(),pos,nullptr,FILE_BEGIN)) throw Problem(utf8(errorText(GetLastError())));
    DWORD read=0;
    if(!ReadFile(h.get(),buf.data(),DWORD(count),&read,nullptr) || read!=count) throw Problem("文件读取不完整");
    return buf;
}
bool Input::unchanged() const {
    BY_HANDLE_FILE_INFORMATION info{};
    return GetFileInformationByHandle(h.get(),&info) &&
        version_.write==ticks(info.ftLastWriteTime) &&
        version_.size==((uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow);
}
#endif
Box Box::clipped() const {
    const float a=std::clamp(x,0.f,1.f), b=std::clamp(y,0.f,1.f);
    return {a,b,std::clamp(x+w,a,1.f)-a,std::clamp(y+h,b,1.f)-b};
}
Box orient(Box r,int o) {
    if (o>=5 && o<=8) { std::swap(r.x,r.y);std::swap(r.w,r.h); }
    if (o==2||o==3||o==6||o==7) r.x=1-r.x-r.w;
    if (o==3||o==4||o==7||o==8) r.y=1-r.y-r.h;
    return r;
}
PixelRect toPixels(Box r,int w,int h) {
    if(w<1 || h<1) return {};
    if(!r.valid()) return {0,0,w,h};
    if(r.x<0 || r.y<0 || r.x+r.w>1 || r.y+r.h>1)r=r.clipped();
    // Round the span only once. Translating a box by a fraction of a pixel
    // must not add/remove rows or columns from its histogram.
    const int width=std::clamp(int(std::round(r.w*w)),1,w),height=std::clamp(int(std::round(r.h*h)),1,h);
    const int x=std::clamp(int(std::round(r.x*w)),0,w-width),y=std::clamp(int(std::round(r.y*h)),0,h-height);
    return {x,y,x+width,y+height};
}
std::optional<Box> Focus::normalized(int o,int iw,int ih) const {
    if ((mode!=2 && mode!=3 && mode!=4 && mode!=6 && mode!=7 &&
         mode!=unspecifiedAf && mode!=oneShot && mode!=servo && mode!=aiFocus) ||
        width<=0||height<=0||iw<=0||ih<=0||x<0||y<0||x>=width||y>=height) return {};
    // A preview may differ by a couple of padding pixels from the recorded 3:2 frame.
    if(std::abs(double(iw)*height/(double(ih)*width)-1.0)>0.015) return {};
    if(!validFrame && (x==width/2 && y==height/2)) return {};
    const bool box=validFrame && frameW>0 && frameH>0 && frameW<=width && frameH<=height;
    const float w=box ? float(frameW)/width : 0, h=box ? float(frameH)/height : 0;
    return orient({float(x)/width-w/2,float(y)/height-h/2,w,h},o);
}
std::wstring Focus::modeName() const {
    switch(mode) {
    case 0: return L"MF"; case 2: return L"AF-S"; case 3: return L"AF-C";
    case 4: return L"AF-A"; case 6: return L"DMF"; case 7: return L"AF-D";
    case unspecifiedAf:return L"AF"; case oneShot:return L"单次 AF";
    case servo:return L"伺服 AF"; case aiFocus:return L"AI AF"; case snap:return L"Snap"; default:return L"—";
    }
}
std::wstring Meta::apertureText() const {return aperture>0 ? std::format(L"f/{:.1f}",aperture) : L"—";}
std::wstring Meta::shutterText() const {
    if (exposure<=0) return L"—";
    if(exposure<0.25) return std::format(L"1/{:.0f}s",1/exposure);
    return std::format(L"{:.3g}s",exposure);
}
std::wstring Meta::isoText() const {return iso>0 ? std::to_wstring(iso) : L"—";}
std::wstring Meta::focalText() const {return focal>0 ? std::format(L"{:.4g} mm",focal) : L"—";}
std::wstring Meta::evText() const {return hasEV ? std::format(L"{:+.1f}",ev):L"—";}
bool matchesRawModel(std::wstring_view exif,std::wstring_view decoder) {
    // LibRaw normalizes several Sony camera IDs to a shared sensor name.
    // Preserve the EXIF spelling for search, pairing, and burst grouping.
    if(exif==decoder)return true;
    if(exif==L"ILCE-3500")return decoder==L"ILCE-3000";
    if(exif==L"ILCE-6001")return decoder==L"ILCE-6000";
    if(exif==L"DSLR-A390")return decoder==L"DSLR-A380";
    if(exif==L"SLT-A55V" || exif==L"SLT-A65V" || exif==L"SLT-A77V" || exif==L"SLT-A99V")
        return decoder==exif.substr(0,exif.size()-1);
    return false;
}
std::wstring Meta::cameraName() const {
    if(extendedFormat(format)){
        if(brand()==Brand::Insta360){
            if(model==L"Insta360 OneRS")return L"Insta360 ONE RS";
            return lower(model).starts_with(L"insta360")?model:L"Insta360 "+model;
        }
        if(make.empty() || lower(model).starts_with(lower(make)))return model;
        if(brand()==Brand::Hasselblad){
            auto sep=model.find_last_of(L'-');
            if(sep!=model.npos && sep+1<model.size() && lower(model.substr(0,sep)).ends_with(lower(model.substr(sep+1))))
                return make+L" "+model.substr(0,sep);
        }
        return make+L" "+model;
    }
    if(brand()==Brand::Canon)return L"Canon "+model;
    if(brand()==Brand::Nikon){
        auto name=model;
        if(name.starts_with(L"Z")){
            if(name.ends_with(L"_3"))name.replace(name.size()-2,2,L" III");
            else if(name.ends_with(L"_2"))name.replace(name.size()-2,2,L" II");
            if(name.size()>2 && name[1]==L' ' && iswdigit(name[2]))name.erase(1,1);
        }
        return L"Nikon "+name;
    }
    if(model.starts_with(L"ILCE-")) {
        auto name=L"A"+model.substr(5);
        if(name.starts_with(L"A7CM") || name.starts_with(L"A7RM") || name.starts_with(L"A7SM"))
            name.erase(3,1);
        return name;
    }
    if(model.starts_with(L"DSC-"))return model.substr(4);
    if(model.starts_with(L"ILCA-"))return L"A"+model.substr(5);
    if(model.starts_with(L"DSLR-"))return model.substr(5);
    if(model.starts_with(L"SLT-"))return model.substr(4);
    return model;
}
std::wstring Meta::cameraBadge() const {
    if(extendedFormat(format)){
        auto name=cameraName();
        if(name.size()<=13)return name;
        if(brand()==Brand::Insta360 && name.starts_with(L"Insta360 "))return name.substr(9);
        if(brand()==Brand::Panasonic && model.starts_with(L"DC-"))return L"LUMIX "+model.substr(3);
        if(brand()==Brand::Hasselblad && model.starts_with(L"X2D"))return model.substr(0,model.find(L'-'));
        if(model.ends_with(L" Monochrome"))return model.substr(0,model.size()-10)+L"Mono";
        return model;
    }
    if(brand()==Brand::Canon && model.starts_with(L"EOS ")){
        auto shortName=model.substr(4);
        auto mark=shortName.find(L" Mark ");
        if(mark!=std::wstring::npos)shortName.erase(mark,5);
        return L"Canon "+shortName;
    }
    if(brand()==Brand::Nikon && model.starts_with(L"COOLPIX "))return L"Nikon "+model.substr(8);
    return cameraName();
}
std::wstring Meta::typeText() const {
    if(!raw) return L"JPEG";
    if(extendedFormat(format)){
        auto name=std::wstring(rawExtensions[size_t(format)].substr(1));
        for(auto& c:name)c=wchar_t(towupper(c));
        if(format==RawFormat::Dng && brand()==Brand::Insta360 && rawType==int(SensorKind::Bayer)){
            if(model==L"Insta360 OneRS" && height==2*width)return name+L" · 上下双鱼眼";
            if(model==L"Insta360 X4" && width==2*height)return name+L" · 左右双鱼眼";
        }
        if(rawType==int(SensorKind::Mono))return name+L" · 单色";
        if(rawType==int(SensorKind::XTrans))return name+L" · X-Trans";
        if(rawType==int(SensorKind::Linear))return name+L" · 线性";
        if(format==RawFormat::Raf && rawType==int(SensorKind::Bayer))return name+L" · Bayer";
        return name;
    }
    if(brand()==Brand::Nikon){
        std::wstring name=format==RawFormat::Nrw?L"NRW":L"NEF";
        switch(rawType){
        case 1:case 4:return name+L" · 有损";
        case 2:return name+L" · 未压缩";
        case 3:return name+L" · 无损";
        case 8:return name+L" · sRAW";
        case 13:return name+L" · HE";
        case 14:return name+L" · HE*";
        default:return name;
        }
    }
    if(format==RawFormat::Cr3)return rawType==7?L"CR3 · C-RAW":rawType==4?L"CR3 · RAW":L"CR3";
    if(format==RawFormat::Cr2)return rawType==1?L"CR2 · mRAW":rawType==2?L"CR2 · sRAW":L"CR2";
    if(model==L"DSC-F828" || model==L"DSC-V3")return L"SRF";
    if(model==L"DSC-R1")return L"SR2";
    switch(rawType) {
        case 0:case 3:return L"ARW · 压缩";
        case 1:return L"ARW · 未压缩";
        case 2:
            if(model!=L"ILCE-7CM2")return L"ARW · 无损";
            if(width==7008 && height==4672)return L"ARW · 无损 L";
            if(width==3504 && height==2336)return L"ARW · 无损 S";
            // A 4608-pixel frame alone cannot distinguish M from an APS-C crop.
            if(width==4608 && height==3072)return L"ARW · 无损 14M";
            return L"ARW · 无损";
        default: return L"ARW";
    }
}
Preview Meta::choose(int edge) const {
    if(previews.empty()) return {};
    for (const auto& preview:previews) if(preview.longEdge()>=edge) return preview;
    return previews.back();
}
void Photo::prepare() {
    cache=file.cacheKey();
    search=lower(path.wstring()+L" "+meta.when+L" "+meta.lens+L" "+meta.focalText()+L" "+meta.model+
                 L" "+meta.cameraName()+L" ISO"+meta.isoText()+L" "+meta.make);
    if(extendedFormat(meta.format)){
        auto compact=lower(meta.model);
        std::erase(compact,L' ');std::erase(compact,L'-');
        search+=L" "+compact+L" "+lower(meta.typeText())+L" "+lower(meta.style);
        switch(meta.brand()){
        case Brand::Fujifilm:search+=L" 富士";break;
        case Brand::Panasonic:search+=L" 松下 lumix";break;
        case Brand::Ricoh:search+=L" 理光";break;
        case Brand::Leica:search+=L" 徕卡";break;
        case Brand::Hasselblad:search+=L" 哈苏";break;
        case Brand::PhaseOne:search+=L" 飞思 phaseone";break;
        case Brand::DJI:search+=L" 大疆";break;
        case Brand::Insta360:{
            search+=L" 影石 insta360";
            auto device=lower(meta.cameraBadge());
            std::erase(device,L' ');
            search+=L" "+device;
            break;
        }
        default:break;
        }
    }else if(meta.brand()==Brand::Nikon || meta.brand()==Brand::Canon){
        auto compact=lower(meta.model);
        std::erase(compact,L' ');
        std::erase(compact,L'_');
        auto shortName=lower(meta.cameraBadge());
        auto code=shortName.substr(shortName.find(L' ')+1);
        std::erase(code,L' ');
        search+=L" "+compact+L" "+shortName+L" "+code+L" "+lower(meta.typeText());
    }
}
bool earlier(const PhotoPtr& a,const PhotoPtr& b) {
    const auto& l=a->meta; const auto& r=b->meta;
    if (l.when.empty()!=r.when.empty()) return !l.when.empty();
    if(l.when!=r.when) return l.when<r.when;
    if(l.fraction()!=r.fraction()) return l.fraction()<r.fraction();
    if(l.burstId!=r.burstId)return l.burstId<r.burstId;
    if(l.when.empty()&&l.burstId<0&&a->file.write!=b->file.write)return a->file.write<b->file.write;
    if(l.sequence!=r.sequence)return l.sequence<r.sequence;
    return a->path.native()<b->path.native();
}
#ifdef _WIN32
int64_t Meta::captureTimeMs() const {
    if(when.size()<19)return -1;
    auto part=[&](size_t off,size_t n){
        WORD value=0;
        for(wchar_t c:std::wstring_view(when).substr(off,n)){
            if(c<L'0'||c>L'9')return WORD(65535);
            value=WORD(value*10+c-L'0');
        }
        return value;
    };
    SYSTEMTIME st{part(0,4),part(5,2),0,part(8,2),part(11,2),part(14,2),part(17,2)};
    int unit=100;
    for(auto c:subSecond){
        if(c<L'0' || c>L'9')return -1;
        st.wMilliseconds+=WORD(unit*(c-L'0'));unit/=10;if(!unit)break;
    }
    FILETIME ft{};
    return SystemTimeToFileTime(&st,&ft)?int64_t(ticks(ft)/10000):-1;
}
#endif
namespace {
// Ace Pro 2 can finish its same-shot JPEG two seconds after the DNG.
// A matching stem alone is never evidence for this exception, especially
// because file moves use the same predicate as the viewer.
bool delayedAceJpeg(const Meta& r,const Meta& j){
    if(r.format!=RawFormat::Dng || r.model!=L"Insta360 Ace Pro 2" || j.model!=r.model ||
       r.brand()!=Brand::Insta360 || brandFromMake(j.make)!=Brand::Insta360 ||
       !r.subSecond.empty() || !j.subSecond.empty() ||
       !validResolution(r.width,r.height) || r.width!=j.width || r.height!=j.height ||
       r.orientation!=j.orientation || r.iso<=0 || r.iso!=j.iso ||
       (!r.cameraSerial.empty() && !j.cameraSerial.empty() && r.cameraSerial!=j.cameraSerial))return false;
    if(!(r.aperture>0 && j.aperture>0 && std::abs(r.aperture-j.aperture)<.01 &&
         r.exposure>0 && j.exposure>0 && std::abs(r.exposure-j.exposure)<=r.exposure*.001))return false;
    auto a=r.captureTimeMs(),b=j.captureTimeMs();
    return a>=0 && b>a && b-a<=2000;
}
bool pairModel(const Meta& r,const Meta& j) {
    if(extendedFormat(r.format)){
        if(!j.make.empty() && lower(j.make)!=lower(r.make) &&
           (r.brand()==Brand::Generic || brandFromMake(j.make)!=r.brand()))return false;
        if(j.model.empty())return true;
        auto tidy=[](std::wstring model,const std::wstring& make){
            auto m=lower(model),prefix=lower(make)+L" ";
            if(m.starts_with(prefix))m.erase(0,prefix.size());
            std::erase(m,L' ');
            return m;
        };
        return tidy(r.model,r.make)==tidy(j.model,j.make) || tidy(r.model,r.make)==tidy(j.model,r.make);
    }
    if(r.brand()!=Brand::Nikon && r.brand()!=Brand::Canon)return j.model.empty()||r.model==j.model;
    auto make=lower(j.make);
    const std::wstring_view brand=r.brand()==Brand::Nikon?L"nikon":L"canon";
    if(!make.empty() && make!=brand && !(brand==L"nikon" && make==L"nikon corporation"))return false;
    if(j.model.empty())return true;
    auto model=lower(j.model);
    if(model.starts_with(brand) && model.size()>brand.size() && model[brand.size()]==L' ')
        model.erase(0,brand.size()+1);
    return lower(r.model)==model;
}
}
bool matchesPair(const Photo& r,const Photo& j) {
    return r.meta.raw && !j.meta.raw && samePath(r.path.parent_path(),j.path.parent_path()) &&
        samePath(r.path.stem(),j.path.stem()) && pairModel(r.meta,j.meta) &&
        (r.meta.when.empty()||j.meta.when.empty()||r.meta.when==j.meta.when || delayedAceJpeg(r.meta,j.meta)) &&
        (r.meta.subSecond.empty()||j.meta.subSecond.empty()||r.meta.subSecond==j.meta.subSecond);
}
Frame::Frame() { static std::atomic_uint64_t count{1}; serial=count.fetch_add(1,std::memory_order_relaxed); }
} // namespace c2
