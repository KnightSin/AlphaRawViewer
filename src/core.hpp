#pragma once
#ifdef _WIN32
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace c2 {
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
using View = std::span<const uint8_t>;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Cancel = std::function<bool()>;
inline bool stopped(const Cancel& f) { return f && f(); }
inline constexpr size_t MiB = 1024ULL * 1024;
inline constexpr size_t GiB = MiB * 1024;

struct Problem : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct Cancelled : Problem { Cancelled() : Problem("cancelled") {} };
inline void checkpoint(const Cancel& f) { if (stopped(f)) throw Cancelled{}; }

std::string utf8(std::wstring_view s);
std::wstring wide(std::string_view s);
std::wstring lower(std::wstring s);
bool samePath(const fs::path& a, const fs::path& b);
#ifdef _WIN32
inline const std::wstring& pathText(const fs::path& path) {return path.native();}
#else
inline std::wstring pathText(const fs::path& path) {return wide(path.native());}
#endif
enum class Brand { Sony, Nikon, Canon, Fujifilm, Panasonic, Ricoh, Leica, Hasselblad, PhaseOne, DJI, Insta360, Generic, Unknown };
enum class RawFormat { Arw, Sr2, Srf, Nef, Nrw, Cr2, Cr3, Raf, Rw2, Rwl, Dng, ThreeFr, Fff, Iiq, Orf, Pef, Srw, Unknown };
inline constexpr std::wstring_view rawExtensions[]{
    L".arw",L".sr2",L".srf",L".nef",L".nrw",L".cr2",L".cr3",L".raf",L".rw2",L".rwl",
    L".dng",L".3fr",L".fff",L".iiq",L".orf",L".pef",L".srw"};
static_assert(std::size(rawExtensions)==size_t(RawFormat::Unknown));
RawFormat rawFormat(std::wstring_view ext);
constexpr Brand cameraBrand(RawFormat format) {
    switch(format) {
    case RawFormat::Arw: case RawFormat::Sr2: case RawFormat::Srf: return Brand::Sony;
    case RawFormat::Nef: case RawFormat::Nrw: return Brand::Nikon;
    case RawFormat::Cr2: case RawFormat::Cr3: return Brand::Canon;
    case RawFormat::Raf:return Brand::Fujifilm;
    case RawFormat::Rw2:return Brand::Panasonic;
    case RawFormat::Rwl:return Brand::Leica;
    case RawFormat::ThreeFr:case RawFormat::Fff:return Brand::Hasselblad;
    case RawFormat::Iiq:return Brand::PhaseOne;
    case RawFormat::Orf:case RawFormat::Pef:case RawFormat::Srw:return Brand::Generic;
    default: return Brand::Unknown;
    }
}
// DNG is shared by many manufacturers. Use the maker stored in the file or index.
Brand brandFromMake(std::wstring_view make);
constexpr bool extendedFormat(RawFormat format){return format>=RawFormat::Raf && format<RawFormat::Unknown;}
enum class SensorKind { Bayer, XTrans, Mono, Linear };
bool rawExtension(std::wstring_view ext);
bool sonyCamera(std::wstring_view make,std::wstring_view model);
bool matchesRawModel(std::wstring_view exif,std::wstring_view decoder);
inline bool validResolution(int w,int h) {
    return w>0 && h>0 && w<=16384 && h<=16384 && uint64_t(w)*h<=100000000;
}
inline bool validLargeResolution(int w,int h) {
    return w>0 && h>0 && w<=16384 && h<=16384 && uint64_t(w)*h<=160000000;
}
inline bool validRawResolution(RawFormat format,int w,int h) {
    return extendedFormat(format)?validLargeResolution(w,h):validResolution(w,h);
}
bool isRaw(const fs::path& path);
bool isJpeg(const fs::path& path);
fs::path absolutePath(const fs::path&);
#ifdef _WIN32
bool skipAttributes(DWORD attr);
uint64_t ticks(FILETIME ft);
std::wstring errorText(DWORD e);
fs::path appData();
std::wstring extendedPath(const fs::path&);

class Handle {
    HANDLE handle_ = INVALID_HANDLE_VALUE;
public:
    Handle() = default;
    explicit Handle(HANDLE h): handle_(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : handle_(other.release()) {}
    Handle& operator=(Handle&& other) noexcept { reset(other.release()); return *this; }
    ~Handle() { reset(); }
    HANDLE release() { return std::exchange(handle_, INVALID_HANDLE_VALUE); }
    explicit operator bool() const { return handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr; }
    void reset(HANDLE h = INVALID_HANDLE_VALUE) { if (*this) CloseHandle(handle_); handle_ = h; }
    HANDLE get() const { return handle_; }
};

#endif

struct FileVersion {
    uint64_t size = 0, write = 0, created = 0;
    std::string id;
    bool operator==(const FileVersion&) const = default;
    std::string cacheKey() const { return std::format("{}-{:x}-{:x}", id, size, write); }
};
#ifdef _WIN32
FileVersion fileVersion(const BY_HANDLE_FILE_INFORMATION& info,const fs::path& path);
#endif

class Input {
#ifdef _WIN32
    Handle h;
#else
    int fd_ = -1;
#endif
    FileVersion version_;
public:
    explicit Input(const fs::path& path);
    const FileVersion& version() const { return version_; }
#ifdef _WIN32
    HANDLE handle() const { return h.get(); }
#else
    ~Input();
    Input(const Input&) = delete;
    Input& operator=(const Input&) = delete;
#endif
    Bytes read(uint64_t offset, size_t count) const;
    bool unchanged() const;
};

struct Box {
    float x = 0, y = 0, w = 0, h = 0;
    bool valid() const { return w > 0 && h > 0; }
    bool contains(float px,float py) const { return px >= x && py >= y && px < x+w && py < y+h; }
    float cx() const { return x + w/2; }
    float cy() const { return y + h/2; }
    Box clipped() const;
    bool operator==(const Box&) const = default;
};
Box orient(Box rect,int orientation);
struct Focus {
    // Keep the native, non-negative Sony mode values intact.
    static constexpr int unspecifiedAf=-3,oneShot=-4,servo=-5,aiFocus=-6,snap=-7;
    int width=0, height=0, x=0, y=0, frameW=0, frameH=0, mode=-1;
    bool validFrame=false;
    bool operator==(const Focus&) const=default;
    // A zero-sized valid result represents a point without a trustworthy extent.
    std::optional<Box> normalized(int orientation, int imageW, int imageH) const;
    std::wstring modeName() const;
};
struct Preview {
    uint64_t offset=0, size=0;
    int width=0, height=0;
    bool rgb8=false;
    bool operator==(const Preview&) const=default;
    int longEdge() const { return std::max(width,height); }
};
struct Meta {
    std::wstring cameraSerial;
    static constexpr int continuous=-3; // continuous drive, no frame ordinal
    int sequence=-1; // -2 stale index, -1 unknown, 0 single, 1.. burst
    int burstId=-1;
    RawFormat format=RawFormat::Unknown;
    Brand brand() const {return format==RawFormat::Dng?brandFromMake(make):cameraBrand(format);}
    std::wstring make, model, lens, when, subSecond, style, whiteBalance;
    int orientation=1, width=0, height=0, iso=0, rawType=-1, colorSpace=0;
    double exposure=0, aperture=0, focal=0, ev=0;
    bool hasEV=false, raw=false, fullPreview=false, rawPreviewOnly=false;
    Focus focus;
    std::vector<Preview> previews;
    bool operator==(const Meta&) const=default;
    int64_t captureTimeMs() const;
    std::wstring_view fraction() const {
        return std::wstring_view(subSecond).substr(0,subSecond.find_last_not_of(L'0')+1);
    }
    std::wstring apertureText() const;
    std::wstring shutterText() const;
    std::wstring isoText() const;
    std::wstring focalText() const;
    std::wstring typeText() const;
    std::wstring cameraName() const;
    std::wstring cameraBadge() const;
    bool coversImage(int w,int h) const {
        return validRawResolution(format,width,height) && validResolution(w,h) &&
            w*1.02>=width && h*1.02>=height;
    }
    std::wstring evText() const;
    Preview choose(int edge) const;
};
struct Photo {
    fs::path path;
    FileVersion file;
    Meta meta;
    std::wstring search;
    std::string cache;
    void prepare();
};
using PhotoPtr = std::shared_ptr<const Photo>;
PhotoPtr inspect(const fs::path& path, bool catalogOnly=false);
void readRawSize(const fs::path& path,Meta& meta);
bool earlier(const PhotoPtr& a,const PhotoPtr& b);
bool matchesPair(const Photo& raw,const Photo& jpg);
struct Mark {
    int stars=0, color=0, flag=0; // none, 1..5 ; none, 1..5 ; -1 / 0 / +1
    bool operator==(const Mark&) const = default;
    bool valid() const { return stars>=0 && stars<=5 && color>=0 && color<=5 && flag>=-1 && flag<=1; }
};
struct PixelRect {
    int left=0, top=0, right=0, bottom=0;
    int width() const { return right-left; }
    int height() const { return bottom-top; }
};
PixelRect toPixels(Box rect,int w,int h);

enum class Quality { Thumb, Fast, Full, Develop };
struct Frame {
    int w=0, h=0;
    uint64_t serial=0;
    Quality quality=Quality::Fast;
    bool reducedRaw=false;
    std::wstring color;
    Bytes pixels; // top down, BGRA, opaque, sRGB
    Frame();
    Frame(const Frame&)=delete;
    Frame& operator=(const Frame&)=delete;
    size_t size() const { return pixels.size(); }
};
using FramePtr = std::shared_ptr<const Frame>;
FramePtr decode(const Photo& photo, Quality quality, const Cancel& cancel={});
std::shared_ptr<Frame> decodeJPEG(View data, int edge, int colorSpace, const Cancel& cancel={});
void rotatePixels(Frame& f, int orientation, const Cancel& cancel={});
} // namespace c2
