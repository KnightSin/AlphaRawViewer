#include "core.hpp"
#include <shlobj.h>
#include <cwctype>

namespace c2 {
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
bool rawExtension(std::wstring_view ext) {
    if(ext.size()!=4)return false;
    for(auto suffix:rawExtensions)
        if(CompareStringOrdinal(ext.data(),4,suffix.data(),4,TRUE)==CSTR_EQUAL)return true;
    return false;
}
bool isRaw(const fs::path& p) { return rawExtension(p.extension().native()); }
bool sonyCamera(std::wstring_view make,std::wstring_view model) {
    if(make.size()!=4 || CompareStringOrdinal(make.data(),4,L"SONY",4,TRUE)!=CSTR_EQUAL ||
       model.size()>48 || !std::ranges::all_of(model,[](wchar_t c){
           return (c>=L'A' && c<=L'Z') || (c>=L'0' && c<=L'9') || c==L'-';
       }))return false;
    for(std::wstring_view family:{L"ILCE-",L"ILCA-",L"DSLR-",L"SLT-",L"NEX-",L"ZV-",
                                 L"DSC-",L"ILME-",L"ILX-",L"UMC-"})
        if(model.starts_with(family) && model.size()>family.size())return true;
    return false;
}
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
fs::path absolutePath(const fs::path& path) {
    std::error_code ec;
    auto full = fs::absolute(path,ec);
    if(ec) throw Problem("无效路径");
    return full.lexically_normal().make_preferred();
}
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
    version_.size = (uint64_t(info.nFileSizeHigh)<<32) | info.nFileSizeLow;
    version_.write = ticks(info.ftLastWriteTime);
    version_.created = ticks(info.ftCreationTime);
    const uint64_t id = (uint64_t(info.nFileIndexHigh)<<32) | info.nFileIndexLow;
    // A creation time protects against a recycled file reference after deletion.
    if (info.dwVolumeSerialNumber && id) {
        version_.id = std::format("{:08x}.{:016x}.{:016x}",info.dwVolumeSerialNumber,id,version_.created);
    } else {
        version_.id=std::format("p:{}:{:x}:{:x}",utf8(lower(path.native())),version_.created, version_.size);
    }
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
    if ((mode!=2 && mode!=3 && mode!=4 && mode!=6 && mode!=7) ||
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
    case 4: return L"AF-A"; case 6: return L"DMF"; case 7: return L"AF-D"; default:return L"—";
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
std::wstring Meta::typeText() const {
    if(!raw) return L"JPEG";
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
    search=lower(path.native()+L" "+meta.when+L" "+meta.lens+L" "+meta.focalText()+L" "+meta.model+
                 L" "+meta.cameraName()+L" ISO"+meta.isoText());
}
bool earlier(const PhotoPtr& a,const PhotoPtr& b) {
    const auto& l=a->meta; const auto& r=b->meta;
    if (l.when.empty()!=r.when.empty()) return !l.when.empty();
    if(l.when!=r.when) return l.when<r.when;
    if(l.subSecond!=r.subSecond) return l.subSecond<r.subSecond;
    if(l.when.empty() && a->file.write!=b->file.write) return a->file.write < b->file.write;
    return a->path.native()<b->path.native();
}
bool matchesPair(const Photo& r,const Photo& j) {
    return r.meta.raw && !j.meta.raw && samePath(r.path.parent_path(),j.path.parent_path()) &&
        samePath(r.path.stem(),j.path.stem()) && (j.meta.model.empty()||r.meta.model==j.meta.model) &&
        (r.meta.when.empty()||j.meta.when.empty()||r.meta.when==j.meta.when) &&
        (r.meta.subSecond.empty()||j.meta.subSecond.empty()||r.meta.subSecond==j.meta.subSecond);
}
Frame::Frame() { static std::atomic_uint64_t count{1}; serial=count.fetch_add(1,std::memory_order_relaxed); }
} // namespace c2
