#include "core.hpp"
#import <Foundation/Foundation.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace c2 {
namespace {
static_assert(sizeof(wchar_t)==4);
NSString* stringFromWide(std::wstring_view value) {
    return [[NSString alloc] initWithBytes:value.data() length:value.size()*sizeof(wchar_t)
                                  encoding:NSUTF32LittleEndianStringEncoding];
}
std::wstring wideFromString(NSString* value) {
    NSData* data=[value dataUsingEncoding:NSUTF32LittleEndianStringEncoding];
    std::wstring result(data.length/sizeof(wchar_t),0);
    if(!result.empty())std::memcpy(result.data(),data.bytes,data.length);
    return result;
}
uint64_t nanoseconds(timespec t) {
    return uint64_t(t.tv_sec)*1000000000ull+uint64_t(t.tv_nsec);
}
FileVersion versionOf(const struct stat& st) {
    auto created=nanoseconds(st.st_birthtimespec);
    return {uint64_t(st.st_size),nanoseconds(st.st_mtimespec),created,
            std::format("{:x}.{:x}.{:x}",uint32_t(st.st_dev),st.st_ino,created)};
}
} // namespace

std::wstring wide(std::string_view value) {
    @autoreleasepool {
        NSString* text=[[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding];
        // Camera tags may include bytes from legacy firmware encodings.
        if(!text)text=[[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSISOLatin1StringEncoding];
        return wideFromString(text);
    }
}
std::string utf8(std::wstring_view value) {
    @autoreleasepool {
        NSData* bytes=[stringFromWide(value) dataUsingEncoding:NSUTF8StringEncoding];
        if(!bytes.length)return {};
        return std::string(static_cast<const char*>(bytes.bytes),bytes.length);
    }
}
std::wstring lower(std::wstring value) {
    @autoreleasepool {
        return wideFromString([stringFromWide(value) lowercaseString]);
    }
}
bool samePath(const fs::path& a,const fs::path& b) {
    // Do not conflate separate files on case-sensitive volumes.
    return a==b;
}
bool isJpeg(const fs::path& p) {
    const auto ext=lower(pathText(p.extension()));
    return ext==L".jpg" || ext==L".jpeg";
}

Input::Input(const fs::path& path) {
    fd_=::open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NONBLOCK);
    if(fd_<0)throw Problem("无法打开照片");
    try {
        struct stat st{};
        if(::fstat(fd_,&st)!=0 || !S_ISREG(st.st_mode) || st.st_size<0)
            throw Problem("无法读取文件属性");
        version_=versionOf(st);
    }catch(...){
        ::close(fd_);
        throw;
    }
}
Input::~Input() { ::close(fd_); }
Bytes Input::read(uint64_t offset,size_t count) const {
    if(offset>version_.size || count>version_.size-offset || count>512*MiB)
        throw Problem("文件长度或偏移无效");
    Bytes bytes(count);
    size_t done=0;
    while(done<count){
        auto n=::pread(fd_,bytes.data()+done,count-done,off_t(offset+done));
        if(n<0 && errno==EINTR)continue;
        if(n<=0)throw Problem("文件读取不完整");
        done+=size_t(n);
    }
    return bytes;
}
bool Input::unchanged() const {
    struct stat st{};
    return ::fstat(fd_,&st)==0 && versionOf(st)==version_;
}

int64_t Meta::captureTimeMs() const {
    // EXIF timestamps are local wall times. Keep the Windows epoch without a timezone conversion.
    using namespace std::chrono;
    if(when.size()<19)return -1;
    auto part=[&](size_t offset,size_t length){
        int n=0;
        for(auto c:std::wstring_view(when).substr(offset,length)){
            if(c<L'0' || c>L'9')return -1;
            n=n*10+int(c-L'0');
        }
        return n;
    };
    const int y=part(0,4),h=part(11,2),m=part(14,2),s=part(17,2);
    const auto date=year(y)/month(unsigned(part(5,2)))/day(unsigned(part(8,2)));
    if(!date.ok() || y<1601 || h<0 || h>=24 || m<0 || m>=60 || s<0 || s>=60)return -1;
    int ms=0,unit=100;
    for(auto c:subSecond){
        if(c<L'0' || c>L'9')return -1;
        ms+=unit*int(c-L'0');
        unit/=10;
        if(!unit)break;
    }
    auto elapsed=sys_days(date)-sys_days(year(1601)/January/1);
    return duration_cast<milliseconds>(elapsed+hours(h)+minutes(m)+seconds(s)).count()+ms;
}
} // namespace c2
