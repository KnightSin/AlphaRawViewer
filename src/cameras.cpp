#include "cameras.hpp"

namespace c2 {
namespace {
template<size_t N> std::wstring field(const char (&s)[N]) {
    auto n=strnlen(s,N);
    while(n && uint8_t(s[n-1])<=32)--n;
    auto value=wide({s,n});
    for(auto& c:value)if(c<32)c=L' ';
    return value;
}
unsigned u16(const uint8_t* p,bool le) {
    return le ? p[0]+256u*p[1] : p[1]+256u*p[0];
}
int32_t i32(const uint8_t* p,bool le) {
    return int32_t(le?u16(p,le)+(u16(p+2,le)<<16):u16(p+2,le)+(u16(p,le)<<16));
}

// LibRaw restores the stream position after each callback. Only consume the
// exact, bounded fields we need. Retain local capture time without a TZ round trip.
struct Tags {
    char date[21]{},modified[21]{},fraction[17]{},focus[17]{},quality[17]{},lens[129]{};
    int colorSpace=0,saturation=-1;
    Focus grFocus;
    int primaryIso=0,primaryWb=-1;
    std::optional<double> primaryEv;
    int width=0,height=0,wb=-1,style=-1;
    double ev=0;
    bool hasEV=false;
};
void exif(void* context,int tag,int type,int count,unsigned order,void* stream,INT64) {
    auto& t=*static_cast<Tags*>(context);
    auto& in=*static_cast<LibRaw_abstract_datastream*>(stream);
    bool le=order==0x4949;
    if(tag==0x9003 && type==2 && count==20)in.read(t.date,1,20);
    else if(tag==0x100132 && type==2 && count==20)in.read(t.modified,1,20);
    else if(tag==0xa434 && type==2 && count>0 && count<=128)in.read(t.lens,1,count);
    else if(tag==0xa001 && type==3 && count==1){
        uint8_t v[2]{};
        if(in.read(v,2,1)==1)t.colorSpace=int(u16(v,le));
    }
    else if(tag==0x9291 && type==2 && count>0 && count<=16)in.read(t.fraction,1,count);
    else if((tag==0xa002 || tag==0xa003 || tag==0xa403) && count==1 && (type==3 || type==4)){
        uint8_t v[4]{};
        if(in.read(v,type==3?2:4,1)!=1)return;
        auto value=type==3?int(u16(v,le)):i32(v,le);
        if(tag==0xa002)t.width=value;
        else if(tag==0xa003)t.height=value;
        else t.wb=value;
    }else if(tag==0x9204 && type==10 && count==1){
        uint8_t v[8]{};
        if(in.read(v,8,1)!=1)return;
        auto den=i32(v+4,le);
        if(den){t.ev=double(i32(v,le))/den;t.hasEV=true;}
    }
}
// Some Insta360 firmwares put capture fields directly in IFD0. LibRaw
// prefixes these callbacks with 1 << 20. Keep them separate from EXIF and
// use them only after validating the DNG and its actual camera make.
void dngExif(void* context,int tag,int type,int count,unsigned order,void* stream,INT64 base){
    exif(context,tag,type,count,order,stream,base);
    if(count!=1 || (order!=0x4949 && order!=0x4d4d))return;
    auto& t=*static_cast<Tags*>(context);
    auto& in=*static_cast<LibRaw_abstract_datastream*>(stream);
    const bool le=order==0x4949;
    uint8_t buf[8]{};
    if((tag==0x108827 || tag==0x10a403) && type==3 && in.read(buf,2,1)==1){
        int n=u16(buf,le);
        if(tag==0x108827 && n>0 && n<65535)t.primaryIso=n;
        if(tag==0x10a403 && n<=1)t.primaryWb=n;
    }else if(tag==0x109204 && type==10 && in.read(buf,8,1)==1){
        int den=i32(buf+4,le);
        if(den)t.primaryEv=double(i32(buf,le))/den;
    }
}
void nikonTags(void* context,int tag,int type,int count,unsigned,void* stream,INT64) {
    auto& t=*static_cast<Tags*>(context);
    if((tag==4 || tag==7) && type==2 && count>0 && count<=16)
        static_cast<LibRaw_abstract_datastream*>(stream)->read(tag==4?t.quality:t.focus,1,count);
}
void canonTags(void* context,int tag,int type,int count,unsigned order,void* stream,INT64) {
    if(tag!=0xa0 || type!=3 || count<11)return;
    uint8_t data[22]{};
    if(static_cast<LibRaw_abstract_datastream*>(stream)->read(data,22,1)==1)
        static_cast<Tags*>(context)->style=int(u16(data+20,order==0x4949));
}

void dngTags(void* context,int tag,int type,int count,unsigned order,void* stream,INT64){
    // Ricoh GR III/IV use Pentax-style notes. Interpret these fields only
    // after LibRaw has confirmed the maker and model.
    auto& t=*static_cast<Tags*>(context);
    auto& in=*static_cast<LibRaw_abstract_datastream*>(stream);
    bool le=order==0x4949;
    if(tag==0x4f && type==3 && count==1){
        uint8_t b[2]{};
        if(in.read(b,2,1)==1)t.style=int(u16(b,le));
    }else if(tag==0x40c && type==7 && count>=28 && count<=4096){
        uint8_t b[28]{};
        if(in.read(b,28,1)!=1)return;
        auto word=[&](int i){return int(u16(b+i*2,le));};
        if(word(0)!=2 || !word(2) || word(2)>(count-14)/14 || word(3)!=1 || !(word(13)&4))return;
        Focus f;
        f.mode=Focus::unspecifiedAf;f.width=word(7);f.height=word(8);
        f.x=word(9);f.y=word(10);f.frameW=word(11);f.frameH=word(12);
        if(!validResolution(f.width,f.height) || !f.frameW || !f.frameH ||
           f.x*2<f.frameW || f.y*2<f.frameH ||
           f.x*2+f.frameW>f.width*2 || f.y*2+f.frameH>f.height*2)return;
        f.validFrame=true;t.grFocus=f;
    }
}
void fujiTags(void* context,int tag,int type,int count,unsigned order,void* stream,INT64) {
    if((tag!=0x1401 && tag!=0x1003) || type!=3 || count!=1)return;
    auto& t=*static_cast<Tags*>(context);
    uint8_t v[2]{};
    if(static_cast<LibRaw_abstract_datastream*>(stream)->read(v,2,1)==1)
        (tag==0x1401?t.style:t.saturation)=int(u16(v,order==0x4949));
}
std::wstring filmName(const Tags& t){
    // FilmMode 0 is valid. A missing tag is not evidence of PROVIA.
    if(t.saturation>=0x500 && t.saturation<=0x503)return L"ACROS";
    if(t.saturation>=0x300 && t.saturation<=0x303)return L"黑白";
    if(t.saturation==0x310)return L"棕褐";
    switch(t.style){
    case 0:return L"PROVIA";
    case 0x120:return L"ASTIA";
    case 0x200:case 0x400:return L"Velvia";
    case 0x500:return L"Pro Neg. Std";
    case 0x501:return L"Pro Neg. Hi";
    case 0x600:return L"Classic Chrome";
    case 0x700:return L"ETERNA";
    case 0x800:return L"Classic Neg.";
    case 0x900:return L"Bleach Bypass";
    case 0xa00:return L"Nostalgic Neg.";
    case 0xb00:return L"REALA ACE";
    default:return {};
    }
}
void fuji(const libraw_data_t& r,const Tags& t,Meta& m){
    const auto& f=r.makernotes.fuji;
    m.style=filmName(t);
    if(f.DriveMode==0)m.sequence=0;
    else if(f.DriveMode>0 && f.SequenceNumber>0)m.sequence=f.SequenceNumber;
    if(f.FocusMode==1)m.focus.mode=0;
    if(f.FocusMode!=0 || f.FocusWarning==1)return;
    auto& p=m.focus;
    auto mode=f.FocusSettings&15;
    p.mode=mode==1?2:mode==2?3:Focus::unspecifiedAf;
    // RAF uses the on-camera output size for FocusPixel, often much smaller
    // than the sensor. Normalize there before applying EXIF orientation.
    if(!validResolution(t.width,t.height) || (!f.FocusPixel[0] && !f.FocusPixel[1]) ||
       f.FocusPixel[0]>=t.width || f.FocusPixel[1]>=t.height)return;
    p.width=t.width;p.height=t.height;p.x=f.FocusPixel[0];p.y=f.FocusPixel[1];
}
void ricoh(const libraw_data_t& r,const Tags& t,Meta& m){
    if(m.model.starts_with(L"GR ") || m.model.starts_with(L"GRI")){
        constexpr std::wstring_view styles[]{L"标准",L"鲜艳",L"单色",L"柔和单色",L"硬调单色",
            L"高对比黑白",L"正片",L"漂白",L"怀旧",L"HDR 色调",L"交叉冲洗",L"负片"};
        constexpr std::wstring_view mono[]{L"标准单色",L"硬调单色",L"柔和单色",L"高对比黑白",L"颗粒单色",L"HDR 色调"};
        if(t.style>=256 && t.style<256+int(std::size(styles)))m.style=styles[t.style-256];
        if(t.style>=33024 && t.style<33024+int(std::size(mono)))m.style=mono[t.style-33024];
        int mode=r.shootinginfo.FocusMode&0x7fff;
        if(mode==3 || mode==12){m.focus.mode=mode==12?Focus::snap:0;return;}
        if(mode>=6 && mode<=11){
            m.focus=t.grFocus;
            m.focus.mode=mode==11?3:Focus::unspecifiedAf;
            if(m.focus.validFrame)return;
        }
    }
    const auto& n=r.makernotes.ricoh;
    if(n.AFStatus!=1 || n.AFAreaMode!=2)return;
    auto x=n.AFAreaXPosition[0],y=n.AFAreaYPosition[0];
    if(!x || !y || x>=unsigned(m.width) || y>=unsigned(m.height))return;
    m.focus.mode=Focus::unspecifiedAf;
    m.focus.width=m.width;m.focus.height=m.height;
    m.focus.x=int(x);m.focus.y=int(y);
}
void nikon(const libraw_data_t& r,const Tags& t,Meta& m){
    auto& n=r.makernotes.nikon;
    auto quality=field(t.quality);
    if((quality.starts_with(L"NRW") && m.format!=RawFormat::Nrw) ||
       (quality.starts_with(L"RAW") && m.format!=RawFormat::Nef))
        throw Problem("尼康 RAW 记录与扩展名不符");
    m.rawType=n.NEFCompression;
    m.style=field(n.PictureControlName);
    if(m.style.empty())m.style=field(n.PictureControlBase);
    auto mode=field(t.focus);
    if(mode==L"MANUAL" || mode==L"MF")m.focus.mode=0;
    else if(mode==L"AF-S")m.focus.mode=2;
    else if(mode==L"AF-C")m.focus.mode=3;
    else if(mode==L"AF-A")m.focus.mode=4;
    if(n.BurstTable_0x0056_len==16 && n.BurstTable_0x0056 && n.BurstTable_0x0056_gid){
        m.burstId=n.BurstTable_0x0056_gid;
        if(n.BurstTable_0x0056_fnum)m.sequence=n.BurstTable_0x0056_fnum;
    }
}
void canon(const libraw_data_t& r,const Tags& t,Meta& m){
    auto& c=r.makernotes.canon;
    m.rawType=m.format==RawFormat::Cr3?c.Quality:c.SRAWQuality;
    constexpr std::wstring_view styles[]{L"标准",L"人像",L"风光",L"中性",L"可靠设置",L"单色",L"自动",L"精致细节"};
    if(t.style>=0x81 && t.style<=0x88)m.style=styles[t.style-0x81];
    switch(r.shootinginfo.FocusMode) {
    case 0: case 256:m.focus.mode=Focus::oneShot;break;
    case 1: case 257:m.focus.mode=Focus::servo;break;
    case 2:m.focus.mode=Focus::aiFocus;break;
    case 3: case 6:m.focus.mode=0;break;
    }
    // ShotInfo counts from zero. A zero on its own does not prove a burst.
    if(c.ContinuousDrive==0)m.sequence=0;
    else if(c.ContinuousDrive>0 && r.other.shot_order<65535)m.sequence=int(r.other.shot_order)+1;
}
void checkContainer(const Input& file,RawFormat format){
    if(file.version().size<16 || file.version().size>256*MiB)throw Problem("RAW 文件大小超出范围");
    auto b=file.read(0,16);
    const bool tiff=!memcmp(b.data(),"II*\0",4) || !memcmp(b.data(),"MM\0*",4);
    const bool cr2=tiff && !memcmp(b.data()+8,"CR\2\0",4);
    const bool cr3=!memcmp(b.data()+4,"ftypcrx ",8);
    bool ok=tiff && !cr2;
    switch(format){
    case RawFormat::Cr3:ok=cr3;break;
    case RawFormat::Cr2:ok=cr2;break;
    case RawFormat::Raf:ok=!memcmp(b.data(),"FUJIFILMCCD-RAW ",16);break;
    case RawFormat::Rw2:case RawFormat::Rwl:ok=!memcmp(b.data(),"IIU\0",4);break;
    case RawFormat::Orf:ok=!memcmp(b.data(),"IIRO",4) || !memcmp(b.data(),"IIRS",4) || !memcmp(b.data(),"MMOR",4);break;
    case RawFormat::Iiq:ok=ok && (!memcmp(b.data()+8,"IIII",4) || !memcmp(b.data()+8,"MMMM",4));break;
    default:break;
    }
    if(!ok)throw Problem("RAW 文件头与扩展名不符");
}
bool validCrop(const libraw_image_sizes_t& s,const libraw_raw_inset_crop_t& c){
    return validLargeResolution(c.cwidth,c.cheight) && c.cleft+c.cwidth<=s.raw_width &&
        c.ctop+c.cheight<=s.raw_height && c.cwidth>=int(s.width*.6f) && c.cheight>=int(s.height*.6f);
}
// LibRaw aligns RAF insets to a 2x2 or 6x6 CFA boundary. Keep the original
// crop for post-demosaic trimming only when both agree on its right/bottom edge.
void rafCrop(const Input& file,const libraw_image_sizes_t& s,Meta& m){
    if(file.version().size<100)return;
    auto range=file.read(92,8);
    auto off=uint32_t(i32(range.data(),false)),length=uint32_t(i32(range.data()+4,false));
    if(!off || length<4 || length>128*1024 || uint64_t(off)+length>file.version().size)return;
    auto b=file.read(off,length);
    int n=i32(b.data(),false);
    if(n<=0 || n>128)return;
    int left=-1,top=-1,w=0,h=0;
    size_t pos=4;
    for(int i=0;i<n;i++){
        if(pos+4>b.size())return;
        unsigned tag=u16(b.data()+pos,false),len=u16(b.data()+pos+2,false);
        pos+=4;
        if(len>b.size()-pos)return;
        if(len==4 && (tag==0x110 || tag==0x111)){
            int y=u16(b.data()+pos,false),x=u16(b.data()+pos+2,false);
            if(tag==0x110){left=x;top=y;}else{w=x;h=y;}
        }
        pos+=len;
    }
    const auto& c=s.raw_inset_crops[0];
    if(!validCrop(s,c) || left<s.left_margin || top<s.top_margin ||
       left+w>s.left_margin+s.width || top+h>s.top_margin+s.height ||
       c.cleft-left<0 || c.cleft-left>5 || c.ctop-top<0 || c.ctop-top>5 ||
       left+w!=c.cleft+c.cwidth || top+h!=c.ctop+c.cheight)return;
    m.width=w;m.height=h;
}
} // namespace

void readCameraFocus(Meta& m,const libraw_afinfo_item_t& af) {
    auto& f=m.focus;
    if(f.mode==0 || !af.AFInfoData || af.AFInfoData_length>65536 ||
       (af.AFInfoData_order!=0x4949 && af.AFInfoData_order!=0x4d4d))return;
    View data(af.AFInfoData,af.AFInfoData_length);
    const bool le=af.AFInfoData_order==0x4949;
    auto word=[&](size_t i){return int(u16(data.data()+2*i,le));};
    Focus point;
    point.mode=f.mode==-1?Focus::unspecifiedAf:f.mode;
    if(m.brand()==Brand::Canon && m.model.starts_with(L"EOS ") &&
       (af.AFInfoData_tag==0x26 || af.AFInfoData_tag==0x3c)){
        // EOS AFInfo2: arrays of widths/heights and signed, center-relative
        // positions followed by a focus bit set. Never guess among multiple hits.
        if(data.size()<16 || size_t(word(0))!=data.size())return;
        int n=word(2),valid=word(3);
        if(n<1 || valid<1 || valid>n || size_t(8+4*n+(n+15)/16)>data.size()/2)return;
        int hit=-1;
        for(int i=0;i<n;i++)if(word(8+4*n+i/16)&(1<<(i%16))){
            if(hit>=0 || i>=valid)return;
            hit=i;
        }
        if(hit<0)return;
        point.width=word(6);point.height=word(7);
        point.frameW=word(8+hit);point.frameH=word(8+n+hit);
        point.x=point.width/2+int16_t(word(8+2*n+hit));
        point.y=point.height/2-int16_t(word(8+3*n+hit));
    }else if(m.brand()==Brand::Nikon && af.AFInfoData_tag==0xb7){
        // LibRaw removes the four version bytes from Nikon AFInfo2.
        auto ver=af.AFInfoData_version;
        int base=ver==300||ver==301?0x2a:ver>=400&&ver<=402?0x3e:0;
        if(!base || data.size()<size_t(base-4+12) || data[3]!=1)return;
        int i=(base-4)/2;
        point.width=word(i);point.height=word(i+1);
        point.x=word(i+2);point.y=word(i+3);
        point.frameW=word(i+4);point.frameH=word(i+5);
        if(!point.x && !point.y)return;
    }else return;
    if(!validResolution(point.width,point.height) || point.x<0 || point.y<0 ||
       point.x>=point.width || point.y>=point.height)return;
    point.validFrame=point.frameW>0 && point.frameH>0 && point.frameW<=point.width && point.frameH<=point.height;
    f=point;
}

namespace {
bool matchesMaker(const libraw_data_t& r,const Meta& m){
    const auto& id=r.idata;
    const auto maker=id.maker_index;
    if(m.format==RawFormat::Dng)return id.dng_version!=0;
    if(id.dng_version)return false;
    switch(m.format){
    case RawFormat::Nef:case RawFormat::Nrw:return maker==LIBRAW_CAMERAMAKER_Nikon;
    case RawFormat::Cr2:case RawFormat::Cr3:return maker==LIBRAW_CAMERAMAKER_Canon;
    case RawFormat::Raf:return maker==LIBRAW_CAMERAMAKER_Fujifilm;
    case RawFormat::Rw2:return maker==LIBRAW_CAMERAMAKER_Panasonic && brandFromMake(m.make)==Brand::Panasonic;
    // D-LUX variants have a Panasonic normalized maker but Leica EXIF identity.
    case RawFormat::Rwl:return (maker==LIBRAW_CAMERAMAKER_Leica || maker==LIBRAW_CAMERAMAKER_Panasonic) &&
                               brandFromMake(m.make)==Brand::Leica;
    case RawFormat::ThreeFr:case RawFormat::Fff:
        return maker==LIBRAW_CAMERAMAKER_Hasselblad &&
            r.makernotes.hasselblad.format==(m.format==RawFormat::ThreeFr?LIBRAW_HF_3FR:LIBRAW_HF_FFF);
    case RawFormat::Iiq:return maker==LIBRAW_CAMERAMAKER_PhaseOne || maker==LIBRAW_CAMERAMAKER_Leaf;
    case RawFormat::Orf:return maker==LIBRAW_CAMERAMAKER_Olympus || maker==LIBRAW_CAMERAMAKER_OmDigital;
    case RawFormat::Pef:return maker==LIBRAW_CAMERAMAKER_Pentax || maker==LIBRAW_CAMERAMAKER_Samsung;
    case RawFormat::Srw:return maker==LIBRAW_CAMERAMAKER_Samsung;
    default:return false;
    }
}
}
void validateCamera(const libraw_data_t& r,const Meta& m){
    const auto& id=r.idata;
    if(!matchesMaker(r,m) || !id.raw_count || m.model.empty() || field(id.model)!=m.model ||
       (extendedFormat(m.format) && field(id.make)!=m.make) ||
       !validRawResolution(m.format,r.sizes.raw_width,r.sizes.raw_height) ||
       !validRawResolution(m.format,r.sizes.width,r.sizes.height))
        throw Problem("RAW 品牌、机型或传感器尺寸与文件不符");
}
unsigned cameraCrop(const libraw_image_sizes_t& s,int width,int height){
    for(unsigned i=0;i<2;++i){
        auto& c=s.raw_inset_crops[i];
        if(c.cwidth==width && c.cheight==height && validCrop(s,c))return 1u<<i;
    }
    return 0;
}

void readCamera(const fs::path& path,const Input& file,Meta& m) {
    checkContainer(file,m.format);
    Tags t;
    std::unique_ptr<libraw_data_t,decltype(&libraw_close)> holder(libraw_init(0),libraw_close);
    if(!holder)throw Problem("无法启动 RAW 读取");
    auto& r=*holder;
    r.rawparams.max_raw_memory_mb=1024;
    const bool nik=m.format==RawFormat::Nef || m.format==RawFormat::Nrw;
    const bool canonRaw=m.format==RawFormat::Cr2 || m.format==RawFormat::Cr3;
    const bool extended=extendedFormat(m.format);
    libraw_set_exifparser_handler(&r,m.format==RawFormat::Dng?dngExif:exif,&t);
    if(nik || canonRaw)libraw_set_makernotes_handler(&r,nik?nikonTags:canonTags,&t);
    if(m.format==RawFormat::Raf)libraw_set_makernotes_handler(&r,fujiTags,&t);
    if(m.format==RawFormat::Dng)libraw_set_makernotes_handler(&r,dngTags,&t);
    int err=libraw_open_wfile(&r,extendedPath(path).c_str());
    if(err!=LIBRAW_SUCCESS)throw Problem(std::string("无法读取 RAW · ")+libraw_strerror(err));
    m.make=extended?field(r.idata.make):nik?L"NIKON":L"CANON";
    m.model=field(r.idata.model);
    if(extended){
        auto fn=libraw_unpack_function_name(&r);
        if(!fn || std::string_view(fn).find("placeholder")!=std::string_view::npos)
            throw Problem("当前解码器不支持该 RAW 压缩方式");
    }
    validateCamera(r,m);
    auto& s=r.sizes;
    m.width=s.width;m.height=s.height;
    if(cameraCrop(s,t.width,t.height)){
        m.width=t.width;m.height=t.height;
    }else if(validCrop(s,s.raw_inset_crops[0])){
        m.width=s.raw_inset_crops[0].cwidth;m.height=s.raw_inset_crops[0].cheight;
    }
    if(m.format==RawFormat::Raf)rafCrop(file,s,m);
    constexpr int orientation[]{1,2,4,3,5,8,6,7};
    if(s.flip>=0 && s.flip<8)m.orientation=orientation[s.flip];
    m.when=field(t.date);
    if(extended){
        if(m.when.empty())m.when=field(t.modified);
        if(m.when.size()==19 && m.when[10]==L'T')m.when[10]=L' ';
        if(m.when.size()==19 && m.when[4]==L'-' && m.when[7]==L'-')m.when[4]=m.when[7]=L':';
    }
    if(m.when.size()==19 && m.when[4]==L':' && m.when[7]==L':')m.when[4]=m.when[7]=L'-';
    else m.when.clear();
    m.subSecond=field(t.fraction);m.cameraSerial=field(r.shootinginfo.BodySerial);
    m.lens=field(r.lens.Lens);
    if(m.lens.empty())m.lens=field(r.lens.makernotes.Lens);
    if(extended && field(t.lens).size()>m.lens.size())m.lens=field(t.lens);
    auto& o=r.other;
    if(o.iso_speed>0 && o.iso_speed<10000000)m.iso=int(o.iso_speed+.5f);
    m.exposure=o.shutter;m.aperture=o.aperture;m.focal=o.focal_len;
    if(m.format==RawFormat::Dng && m.brand()==Brand::Insta360){
        if(!m.iso)m.iso=t.primaryIso;
        if(t.wb<0)t.wb=t.primaryWb;
        if(!t.hasEV && t.primaryEv){t.hasEV=true;t.ev=*t.primaryEv;}
    }
    m.hasEV=t.hasEV;m.ev=t.ev;
    auto& common=r.makernotes.common;
    m.colorSpace=common.ColorSpace;
    if(t.wb==0 || t.wb==1)m.whiteBalance=t.wb?L"手动":L"自动";
    if(extended){
        if(t.colorSpace==1 || t.colorSpace==2)m.colorSpace=t.colorSpace;
        const auto& id=r.idata;
        m.rawType=int(id.colors==1?SensorKind::Mono:id.filters==LIBRAW_XTRANS?SensorKind::XTrans:
                      id.filters?SensorKind::Bayer:SensorKind::Linear);
        if(m.format==RawFormat::Raf)fuji(r,t,m);
        if(m.brand()==Brand::Ricoh)ricoh(r,t,m);
        if(id.colors==1 && m.style.empty())m.style=L"单色传感器";
    }else{
        if(nik)nikon(r,t,m);else canon(r,t,m);
        for(int i=0;i<common.afcount && i<LIBRAW_AFDATA_MAXCOUNT;++i)readCameraFocus(m,common.afdata[i]);
    }
    // CR3 track dimensions can be zero. Verify JPEG headers in the same
    // bounded reader as Sony before making preview or crop decisions.
    for(int i=0;i<r.thumbs_list.thumbcount && i<LIBRAW_THUMBNAIL_MAXCOUNT;++i){
        auto& p=r.thumbs_list.thumblist[i];
        if(p.tformat==LIBRAW_INTERNAL_THUMBNAIL_JPEG && p.toffset>0 && p.tlength>=4 && p.tlength<=128*MiB)
            m.previews.push_back({uint64_t(p.toffset),p.tlength});
        // Some medium-format backs store an uncompressed chunky RGB preview.
        // Accept only an exact, bounded 8-bit triplet image, never planar or 16-bit data.
        if(extended && p.tformat==LIBRAW_INTERNAL_THUMBNAIL_PPM && p.tmisc==((3<<5)|8) &&
           p.toffset>0 && p.tlength<=48*MiB && validResolution(p.twidth,p.theight) &&
           uint64_t(p.twidth)*p.theight*3==p.tlength)
            m.previews.push_back({uint64_t(p.toffset),p.tlength,p.twidth,p.theight,true});
    }
}
} // namespace c2
