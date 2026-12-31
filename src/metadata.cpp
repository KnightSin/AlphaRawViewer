#include "cameras.hpp"
#include <climits>
#include <cstring>
#include <deque>
#include <set>

namespace c2 {
namespace {
uint16_t be(const uint8_t* p) { return uint16_t((p[0]<<8)|p[1]); }

struct Tag {
    unsigned type=0, count=0;
    View data{};
    size_t offset=0;
    bool empty() const { return data.empty(); }
};
struct Directory {
    std::vector<std::pair<unsigned,Tag>> tags;
    unsigned next=0;
    Tag get(unsigned id) const {
        for (auto& [n,t]:tags) if(n==id) return t;
        return {};
    }
};
class Tiff {
    View b;
    bool intel;
    const Input* file;
    // Some early Sony bodies append IFD0 to the end of the file. Keep views
    // stable without mapping an entire RAW or following unbounded offsets.
    struct Page { size_t start; Bytes data; };
    mutable std::deque<Page> pages;
    static bool fits(View v, size_t off,size_t length) {
        return off<=v.size() && length<=v.size()-off;
    }
    View region(size_t off,size_t length) const {
        if(fits(b,off,length))return b.subspan(off,length);
        if(!file || length>32768)return {};
        for(auto& page:pages)
            if(off>=page.start && fits(page.data,off-page.start,length))
                return View(page.data).subspan(off-page.start,length);
        auto end=file->version().size;
        if(pages.size()>=16 || off>end || length>end-off)return {};
        auto count=std::min<size_t>(end-off,std::max<size_t>(4096,length));
        pages.push_back({off,file->read(off,count)});
        return View(pages.back().data).first(length);
    }
    uint16_t u16(View s, size_t i=0) const {
        if(!fits(s,i,2)) throw Problem("TIFF 数据不完整");
        return intel ? uint16_t(s[i] | (s[i+1]<<8)) : be(s.data()+i);
    }
    uint32_t u32(View s,size_t i=0) const {
        const uint32_t a=u16(s,i), z=u16(s,i+2);
        return intel ? (a|(z<<16)) : ((a<<16)|z);
    }
    Directory dir(unsigned p) const {
        Directory d;
        if(!p)return d;
        auto header=region(p,2);
        if(header.empty())return d;
        const auto n=u16(header);
        if(n>2048)return d;
        auto entries=region(p,2+n*12ULL+4);
        if(entries.empty())return d;
        d.tags.reserve(n);
        for (size_t index=0;index<n;index++) {
            const size_t start=2+12*index;
            const auto id=u16(entries,start), type=u16(entries,start+2);
            const unsigned count=u32(entries,start+4);
            static constexpr unsigned units[]{0,1,1,2,4,8,1,1,2,4,8,4,8,4};
            if(!type || type>=std::size(units) || !count) continue;
            const size_t bytes=size_t(count)*units[type];
            const size_t off=bytes<=4 ? size_t(p)+start+8 : u32(entries,start+8);
            View data;
            if(bytes<=4)data=entries.subspan(start+8,bytes);
            else if(fits(b,off,bytes))data=b.subspan(off,bytes);
            else if(id==0x927c)data=region(off,std::min<size_t>(bytes,12));
            else if(bytes<=512 && (type==2 || type==5 || type==10 || id==0x2027 || id==0x2037))
                data=region(off,bytes);
            if(!data.empty())d.tags.emplace_back(id,Tag{type,count,data,off});
        }
        d.next=u32(entries,2+12*n);
        return d;
    }
    unsigned value(Tag t,unsigned def=0) const {
        if(t.empty()) return def;
        switch(t.type) {
            case 1:return t.data[0];
            case 3:return u16(t.data);
            case 4:case 13:return u32(t.data);
            default:return def;
        }
    }
    double rational(Tag t) const {
        if((t.type!=5 && t.type!=10) || t.data.size()<8) return 0;
        auto a=u32(t.data), d=u32(t.data,4);
        if(!d) return 0;
        return t.type==10 ? double(int32_t(a))/int32_t(d) : double(a)/d;
    }
    static std::wstring stringTag(Tag t) {
        if(t.type!=2||t.empty()||t.data.size()>512) return {};
        auto s=std::string_view(reinterpret_cast<const char*>(t.data.data()),t.data.size());
        s=s.substr(0,s.find('\0'));
        while(!s.empty() && uint8_t(s.back())<=32) s.remove_suffix(1);
        std::wstring out=wide(s);
        for(auto& c:out) if(c<32) c=L' ';
        return out;
    }
    // LUMIX stores its photo style, lens and AF area inside the preview's
    // EXIF. All offsets below are relative to that bounded TIFF payload.
    void lumix(Tag t,Meta& m) const {
        if(t.type!=7 || t.data.size()<14 || memcmp(t.data.data(),"Panasonic\0\0\0",12))return;
        auto tags=dir(unsigned(t.offset+12));
        auto lens=stringTag(tags.get(0x51));
        if(!lens.empty() && lens!=L"N/A")m.lens=std::move(lens);
        constexpr std::wstring_view styles[]{L"自动",L"标准 / 自定义",L"生动",L"自然",L"单色",L"风景",L"人像",
            L"",L"Cinelike D",L"Cinelike V",L"",L"L.单色",L"Like709",L"",L"",L"L.单色 D",L"平坦",
            L"V-Log",L"Cinelike D2",L"Cinelike V2",L"L.单色 S",L"L.经典 Neo",L"Leica 单色"};
        auto style=value(tags.get(0x89),UINT_MAX);
        if(style<std::size(styles))m.style=styles[style];
        auto mode=value(tags.get(7));
        if(mode==2){m.focus.mode=0;return;}
        if(mode!=1 && mode!=4 && mode!=5 && mode!=6 && mode!=7 && mode!=8)return;
        auto& f=m.focus;
        f.mode=mode==6?2:mode==5||mode==7?3:Focus::unspecifiedAf;
        auto pos=tags.get(0x4d);
        if(pos.type!=5 || pos.count!=2 || pos.data.size()!=16 || !validResolution(m.width,m.height))return;
        auto dx=u32(pos.data,4),dy=u32(pos.data,12);
        if(!dx || !dy)return;
        double x=double(u32(pos.data))/dx,y=double(u32(pos.data,8))/dy;
        if(x<=0 || x>=1 || y<=0 || y>=1)return;
        f.width=m.width;f.height=m.height;f.x=int(x*f.width+.5);f.y=int(y*f.height+.5);
    }
    void sony(Tag t,Meta& m) const {
        if(t.type!=7 || t.data.size()<2 || !sonyCamera(m.make,m.model) || t.offset>UINT_MAX-12) return;
        auto off=unsigned(t.offset);
        if(t.data.size()>=12 && !memcmp(t.data.data(),"SONY DSC ",9)) off+=12;
        auto d=dir(off);
        auto seq=d.get(0xb04a);
        if(seq.type==3 && seq.count==1 && value(seq)!=65535)m.sequence=int(value(seq));
        // ReleaseMode can survive an export that omits SequenceNumber. An
        // explicit single frame (zero) always wins over the drive setting.
        auto mode=d.get(0xb049);
        if(m.sequence==-1&&mode.type==3&&mode.count==1&&value(mode)==2)m.sequence=Meta::continuous;
        m.rawType=int(value(d.get(0x2029),UINT_MAX));
        m.style=stringTag(d.get(0xb020));
        m.focus.mode=int(value(d.get(0x201b),UINT_MAX));
        auto pos=d.get(0x2027), size=d.get(0x2037);
        if(pos.type==3 && pos.count==4 && pos.data.size()==8) {
            auto& f=m.focus;
            f.width=u16(pos.data); f.height=u16(pos.data,2); f.x=u16(pos.data,4); f.y=u16(pos.data,6);
            if(size.data.size()==6 && u16(size.data,4)) {
                f.frameW=u16(size.data); f.frameH=u16(size.data,2);
                f.validFrame=f.frameW>0 && f.frameH>0 && f.frameW<=f.width && f.frameH<=f.height;
            }
        }
    }
public:
    explicit Tiff(View v,const Input* input=nullptr):b(v),intel(v.size()>=2 && v[0]=='I' && v[1]=='I'),file(input) {}
    void read(Meta& m,bool catalog=false,std::wstring_view extension={}) const {
        if(b.size()<8 || (!intel && (b[0]!='M'||b[1]!='M')) || u16(b,2)!=42)
            throw Problem("无法识别 TIFF 头");
        unsigned first=u32(b,4);
        auto root=dir(first);
        m.make=stringTag(root.get(0x010f)); m.model=stringTag(root.get(0x0110));
        if(m.raw) {
            const auto sub=value(root.get(0x14a));
            const bool srf=m.model==L"DSC-F828" || m.model==L"DSC-V3";
            const bool sr2=m.model==L"DSC-R1";
            if(!sonyCamera(m.make,m.model) || !root.get(0xc612).empty() ||
               srf!=(extension==L".srf") || sr2!=(extension==L".sr2") ||
               (!srf && (!sub || sub>=file->version().size)))
                throw Problem("无法识别 Sony RAW 文件，请检查机型、格式和文件完整性");
            m.make=L"SONY";
        }
        m.orientation=int(value(root.get(0x112),1));
        if(m.orientation<1||m.orientation>8) m.orientation=1;
        auto ex=dir(value(root.get(0x8769)));
        m.lens=stringTag(ex.get(0xa434));
        m.when=stringTag(ex.get(0x9003));
        if(m.when.empty()) m.when=stringTag(root.get(0x132));
        if(m.when.size()>=10 && m.when[4]==L':' && m.when[7]==L':') m.when[4]=m.when[7]=L'-';
        m.subSecond=stringTag(ex.get(0x9291));
        m.cameraSerial=stringTag(ex.get(0xa431));
        m.aperture=rational(ex.get(0x829d)); m.exposure=rational(ex.get(0x829a));
        m.focal=rational(ex.get(0x920a)); m.ev=rational(ex.get(0x9204));
        m.hasEV=!ex.get(0x9204).empty();
        m.iso=int(value(ex.get(0x8827)));
        if(m.iso==65535 || !m.iso) m.iso=int(value(ex.get(0x8833),value(ex.get(0x8831),m.iso)));
        m.width=int(value(ex.get(0xa002))); m.height=int(value(ex.get(0xa003)));
        m.colorSpace=int(value(ex.get(0xa001)));
        if(m.colorSpace==65535) {
            auto inter=dir(value(ex.get(0xa005)));
            if(stringTag(inter.get(1))==L"R03") m.colorSpace=2;
        }
        if(!ex.get(0xa403).empty()) m.whiteBalance=value(ex.get(0xa403)) ? L"手动" : L"自动";
        if(!m.raw && m.format==RawFormat::Rw2)lumix(ex.get(0x927c),m);
        else sony(ex.get(0x927c),m);
        if(!m.raw) return;
        std::set<unsigned> seen;
        for (unsigned p=first; p && seen.size()<12 && seen.insert(p).second; ) {
            auto d=p==first?std::move(root):dir(p);
            uint32_t off=value(d.get(0x201)), len=value(d.get(0x202));
            if(off && len>=4 && len<=128*MiB && uint64_t(off)+len<=file->version().size) {
                if(!catalog)m.previews.push_back({off,len});
                else if(m.coversImage(int(value(d.get(0x100))),int(value(d.get(0x101)))) &&
                        value(d.get(0x103))==7)m.fullPreview=true;
            }
            p=d.next;
        }
    }
};

// Inspect JPEG marker lengths and SOF without allocating an image or trusting EXIF dimensions.
bool jpegHeader(View b,Preview& p,Meta* m=nullptr) {
    if(b.size()<4 || b[0]!=255 || b[1]!=216) return false;
    size_t off=2;
    while(off+4<=b.size()) {
        if(b[off]!=255) return false;
        while(off<b.size() && b[off]==255) ++off;
        if(off+3>b.size()) break;
        const auto marker=b[off++];
        if(marker==0xda || marker==0xd9) break;
        if(marker==1 || (marker>=0xd0 && marker<0xd8)) continue;
        unsigned len=be(b.data()+off);
        if(len<2 || len>b.size()-off) break;
        auto payload=b.subspan(off+2,len-2);
        if(m && marker==0xe1 && payload.size()>14 && !memcmp(payload.data(),"Exif\0\0",6)) {
            try { Tiff(payload.subspan(6)).read(*m); } catch(const Problem&) { /* EXIF is optional for JPEG. */ }
        }
        if(marker>=0xc0 && marker<=0xcf && marker!=0xc4 && marker!=0xc8 && marker!=0xcc && payload.size()>=6) {
            p.height=be(payload.data()+1); p.width=be(payload.data()+3);
            if(p.width<1 || p.height<1 || uint64_t(p.width)*p.height>100000000) return false;
            return true;
        }
        off+=len;
    }
    return false;
}
} // namespace

PhotoPtr inspect(const fs::path& path,bool catalogOnly) {
    auto photo=std::make_shared<Photo>();
    photo->path=path.is_absolute()?path.lexically_normal().make_preferred():absolutePath(path);
    auto& m=photo->meta;
    m.format=rawFormat(pathText(path.extension()));
    m.raw=m.format!=RawFormat::Unknown;
    if(!m.raw && !isJpeg(path)) throw Problem("请选择支持的相机 RAW 或 JPEG");
    Input file(photo->path);
    photo->file=file.version();
    const auto n=photo->file.size;
    if(n<8) throw Problem("文件不完整");
    if(m.raw) {
        Bytes head;
        const bool sony=cameraBrand(m.format)==Brand::Sony;
        if(sony) {
            // Keep Sony's bounded TIFF reader independent of LibRaw for ARW browsing.
            head=file.read(0,size_t(std::min<uint64_t>(n,catalogOnly?64*1024:224*1024)));
            Tiff(head,&file).read(m,catalogOnly,rawExtensions[size_t(m.format)]);
            if(m.format!=RawFormat::Arw || !m.width || !m.height) {
                if(n>256*MiB)throw Problem("RAW 文件过大");
                readRawSize(photo->path,m);
            }
        } else readCamera(photo->path,file,m);
        if(!validRawResolution(m.format,m.width,m.height))throw Problem("RAW 像素尺寸超出范围");
        if(!catalogOnly || !sony) {
            std::erase_if(m.previews,[&](Preview& p){
                if(p.offset>n || p.size>n-p.offset) return true;
                if(p.rgb8)return false;
                if(p.offset<head.size() && jpegHeader(View(head).subspan(size_t(p.offset),
                    std::min<size_t>(p.size,head.size()-p.offset)),p)) return false;
                auto bytes=file.read(p.offset,std::min<size_t>(p.size,8192));
                if(jpegHeader(bytes,p)) return false;
                if(p.size>bytes.size()) return !jpegHeader(file.read(p.offset,std::min<size_t>(p.size,512*1024)),p);
                return true;
            });
            std::sort(m.previews.begin(),m.previews.end(),[](auto a,auto b){return a.longEdge()<b.longEdge();});
            auto best=m.choose(INT_MAX);
            if(m.format==RawFormat::Rw2 && best.size && !best.rgb8){
                Meta extra;
                extra.format=m.format;
                if(jpegHeader(file.read(best.offset,std::min<size_t>(best.size,128*1024)),best,&extra) &&
                   brandFromMake(extra.make)==Brand::Panasonic && lower(extra.model)==lower(m.model)){
                    if(!extra.lens.empty())m.lens=extra.lens;
                    m.style=extra.style;m.focus=extra.focus;
                    m.whiteBalance=extra.whiteBalance;
                    if(extra.colorSpace==1 || extra.colorSpace==2)m.colorSpace=extra.colorSpace;
                    if(!m.hasEV && extra.hasEV){m.hasEV=true;m.ev=extra.ev;}
                }
            }
            // Older NEFs have no default crop tag. Trust only a full-size
            // camera JPEG within the decoder's narrow optical margins.
            if(cameraBrand(m.format)==Brand::Nikon && best.width<=m.width && best.height<=m.height &&
               m.width-best.width<=128 && m.height-best.height<=128 &&
               m.coversImage(best.width,best.height)){
                m.width=best.width;m.height=best.height;
            }
            m.fullPreview=m.coversImage(best.width,best.height);
            // Some CR3 HDR files contain HEVC tracks labelled as JPEG by LibRaw.
            // Never send these to the JPEG workers or a system codec.
            m.rawPreviewOnly=!sony && best.longEdge()<512;
            if(catalogOnly)m.previews.clear();
        }
    } else {
        if(n>512*MiB) throw Problem("JPEG 文件过大");
        Preview p{0,n};
        if(!jpegHeader(file.read(0,std::min<size_t>(n,128*1024)),p,&m) &&
           !jpegHeader(file.read(0,std::min<size_t>(n,8*MiB)),p,&m)) throw Problem("JPEG 数据不完整或像素尺寸超出范围");
        m.previews.push_back(p);
        m.width=p.width; m.height=p.height;
    }
    if(!file.unchanged()) throw Problem("照片在读取过程中发生变化");
    photo->prepare();
    return photo;
}
} // namespace c2
