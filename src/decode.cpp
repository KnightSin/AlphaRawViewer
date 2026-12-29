#include "core.hpp"
#include <turbojpeg.h>
#include <lcms2.h>
#include <libraw/libraw.h>
#ifdef C2_OPENMP
#include <omp.h>
#include <thread>
#endif

namespace c2 {
namespace {
using Profile = std::unique_ptr<void,decltype(&cmsCloseProfile)>;
Profile adobeRGB() {
    cmsCIExyY white{0.3127,0.3290,1};
    cmsCIExyYTRIPLE primaries{{0.64,0.33,1},{0.21,0.71,1},{0.15,0.06,1}};
    auto gamma=cmsBuildGamma(nullptr,563./256.);
    if (!gamma) return {nullptr,cmsCloseProfile};
    cmsToneCurve* curves[]{gamma,gamma,gamma};
    auto profile=cmsCreateRGBProfile(&white,&primaries,curves);
    cmsFreeToneCurve(gamma);
    return {profile,cmsCloseProfile};
}
void colorToSrgb(Frame& frame, View profile, int space, const Cancel& stop) {
    frame.color = space==1 ? L"sRGB" : L"sRGB（默认）";
    Profile src(nullptr,cmsCloseProfile);
    if(!profile.empty() && profile.size()<=8*MiB) src.reset(cmsOpenProfileFromMem(profile.data(),cmsUInt32Number(profile.size())));
    bool adobe=false;
    if(!src && space==2) { src=adobeRGB(); adobe=true; }
    if(!src || cmsGetColorSpace(src.get())!=cmsSigRgbData) return;
    Profile dest(cmsCreate_sRGBProfile(),cmsCloseProfile);
    if(!dest) return;
    std::unique_ptr<void,decltype(&cmsDeleteTransform)> trans(
        cmsCreateTransform(src.get(),TYPE_BGRA_8,dest.get(),TYPE_BGRA_8,INTENT_RELATIVE_COLORIMETRIC,
            cmsFLAGS_COPY_ALPHA|cmsFLAGS_BLACKPOINTCOMPENSATION),cmsDeleteTransform);
    if(!trans) return;
    for (size_t pos=0; pos<frame.size();pos+=MiB) {
        checkpoint(stop);
        auto p=frame.pixels.data()+pos;
        cmsDoTransform(trans.get(),p,p,cmsUInt32Number(std::min(frame.size()-pos,MiB)/4));
    }
    frame.color=adobe ? L"Adobe RGB → sRGB" : L"ICC → sRGB";
}
void validateSensor(const libraw_data_t& data,const Meta& m) {
    auto model=wide(data.idata.model);
    if(!sonyCamera(wide(data.idata.make),model) ||
       !matchesRawModel(m.model,model) || !validResolution(data.sizes.raw_width,data.sizes.raw_height) ||
       !validResolution(data.sizes.width,data.sizes.height))
        throw Problem("无法验证 Sony RAW 的机型或传感器尺寸");
}
std::shared_ptr<Frame> develop(const Input& input,const Meta& m,const Cancel& cancel,bool small=false) {
#ifdef C2_OPENMP
    // The UI, catalog and embedded preview workers should never have to wait
    // for a full set of AHD threads. LibRaw uses this count for per-tile buffers.
    auto count=std::clamp(std::thread::hardware_concurrency()/2,1u,12u);
    omp_set_num_threads(int(count));
#endif
    if(input.version().size>256*MiB) throw Problem("RAW 文件超出 256 MiB 显影限制");
    auto whole=input.read(0,input.version().size);
    checkpoint(cancel);
    std::unique_ptr<libraw_data_t,decltype(&libraw_close)> raw(libraw_init(0),libraw_close);
    if(!raw) throw Problem("无法启动 RAW 显影");
    auto check=[&](int err) {
        checkpoint(cancel);
        if(err!=LIBRAW_SUCCESS) throw Problem(std::string("RAW 显影失败 · ")+libraw_strerror(err));
    };
    libraw_set_progress_handler(raw.get(),[](void* data,LibRaw_progress,int,int){
        return stopped(*static_cast<const Cancel*>(data))?1:0;
    },const_cast<Cancel*>(&cancel));
    raw->rawparams.max_raw_memory_mb=1024;
    check(libraw_open_buffer(raw.get(),whole.data(),whole.size()));
    validateSensor(*raw,m);
    auto& p=raw->params;
    p.use_camera_wb=1; p.output_color=1; p.output_bps=8; p.user_flip=0;
    p.half_size=small; p.user_qual=small ? 0 : 3;
    p.gamm[0]=1./2.4; p.gamm[1]=12.92;
    check(libraw_unpack(raw.get()));
    // Apply the camera's default active-area crop before demosaicing; the sensor
    // buffers include optical margins that differ on full-frame and APS-C files.
    const auto& crop=raw->sizes.raw_inset_crops[0];
    if(crop.cwidth==m.width && crop.cheight==m.height)
        libraw_adjust_to_raw_inset_crop(raw.get(),1,0.6f);
    check(libraw_dcraw_process(raw.get()));
    int err=0;
    std::unique_ptr<libraw_processed_image_t,decltype(&libraw_dcraw_clear_mem)> result(
        libraw_dcraw_make_mem_image(raw.get(),&err),libraw_dcraw_clear_mem);
    check(err);
    if(!result || result->type!=LIBRAW_IMAGE_BITMAP || result->colors!=3 || result->bits!=8 ||
       !validResolution(result->width,result->height) || result->data_size!=size_t(result->width)*result->height*3)
        throw Problem("无法获得 RAW 像素");
    auto f=std::make_shared<Frame>();
    f->w=result->width; f->h=result->height; f->quality=Quality::Develop;
    // Earlier NEX and RX files give the active size without the origin. Trim
    // narrow optical margins symmetrically, never rescale the sensor image.
    const int w=small?(m.width+1)/2:m.width,h=small?(m.height+1)/2:m.height;
    const bool narrowMargins=f->w-w<=128 && f->h-h<=128;
    const bool wideCrop=f->w-w<=128 && h>=f->h*0.7 && std::abs(w*9-h*16)<=128;
    if(w>0 && h>0 && w<=f->w && h<=f->h && (narrowMargins || wideCrop)) {
        f->w=w; f->h=h;
    }
    int left=(result->width-f->w)/2, top=(result->height-f->h)/2;
    f->reducedRaw=small;
    f->color=L"RAW → sRGB";
    f->pixels.resize(size_t(f->w)*f->h*4);
    for(int y=0;y<f->h;++y) {
        if(!(y%64)) checkpoint(cancel);
        auto s=result->data+(size_t(y+top)*result->width+left)*3;
        auto d=f->pixels.data()+size_t(y)*f->w*4;
        for(int x=0;x<f->w;++x,s+=3,d+=4) { d[0]=s[2];d[1]=s[1];d[2]=s[0];d[3]=255; }
    }
    return f;
}
void reduce(Frame& frame,int edge) {
    if(std::max(frame.w,frame.h)<=edge) return;
    float ratio=float(edge)/std::max(frame.w,frame.h);
    int w=std::max(1,int(frame.w*ratio)),h=std::max(1,int(frame.h*ratio));
    Bytes pixels(size_t(w)*h*4);
    for(int y=0;y<h;y++) {
        int sy=y*frame.h/h;
        for(int x=0;x<w;x++) {
            int sx=x*frame.w/w;
            memcpy(&pixels[(size_t(y)*w+x)*4],&frame.pixels[(size_t(sy)*frame.w+sx)*4],4);
        }
    }
    frame.w=w; frame.h=h; frame.pixels=std::move(pixels);
}
} // namespace

void readRawSize(const fs::path& path,Meta& meta) {
    std::unique_ptr<libraw_data_t,decltype(&libraw_close)> raw(libraw_init(0),libraw_close);
    if(!raw)throw Problem("无法启动 RAW 读取");
    raw->rawparams.max_raw_memory_mb=1024;
    if(libraw_open_wfile(raw.get(),extendedPath(path).c_str())!=LIBRAW_SUCCESS)
        throw Problem("无法读取 Sony RAW 的像素尺寸");
    validateSensor(*raw,meta);
    meta.width=raw->sizes.width;meta.height=raw->sizes.height;
}

std::shared_ptr<Frame> decodeJPEG(View data,int edge,int colorSpace,const Cancel& cancel) {
    checkpoint(cancel);
    std::unique_ptr<void,decltype(&tj3Destroy)> codec(tj3Init(TJINIT_DECOMPRESS),tj3Destroy);
    auto h=codec.get();
    if(!h) throw Problem("无法启动 JPEG 解码");
    auto check=[h](int res) {
        if(res<0 && tj3GetErrorCode(h)!=TJERR_WARNING)
            throw Problem(std::string("JPEG 解码失败 · ")+tj3GetErrorStr(h));
    };
    check(tj3Set(h,TJPARAM_MAXMEMORY,512)); check(tj3Set(h,TJPARAM_MAXPIXELS,100000000));
    check(tj3Set(h,TJPARAM_SCANLIMIT,128)); check(tj3Set(h,TJPARAM_SAVEMARKERS,2));
    check(tj3DecompressHeader(h,data.data(),data.size()));
    int w=tj3Get(h,TJPARAM_JPEGWIDTH), hh=tj3Get(h,TJPARAM_JPEGHEIGHT);
    if(w<=0 || hh<=0 || uint64_t(w)*hh>100000000) throw Problem("无效的 JPEG 尺寸");
    unsigned char* rawProfile=nullptr;
    size_t length=0;
    if(tj3GetICCProfile(h,&rawProfile,&length)<0 || !rawProfile) length=0;
    std::unique_ptr<unsigned char,decltype(&tj3Free)> icc(rawProfile,tj3Free);
    tjscalingfactor scale{1,1};
    if(edge>0 && !tj3Get(h,TJPARAM_LOSSLESS)) {
        for(int denom : {8,4,2}) {
            if(std::max(w,hh)/denom>=edge) { scale={1,denom}; break; }
        }
        check(tj3SetScalingFactor(h,scale));
    }
    auto frame=std::make_shared<Frame>();
    frame->w=TJSCALED(w,scale); frame->h=TJSCALED(hh,scale);
    if(frame->w>16384 || frame->h>16384) throw Problem("JPEG 超出显卡纹理尺寸");
    frame->pixels.resize(size_t(frame->w)*frame->h*4);
    checkpoint(cancel);
    if(tj3Get(h,TJPARAM_COLORSPACE)==TJCS_CMYK || tj3Get(h,TJPARAM_COLORSPACE)==TJCS_YCCK) {
        check(tj3Decompress8(h,data.data(),data.size(),frame->pixels.data(),0,TJPF_CMYK));
        for(size_t i=0;i<frame->size();i+=4){
            uint8_t* p=frame->pixels.data()+i;
            uint8_t k=p[3],c=p[0];
            p[0]=uint8_t(p[2]*k/255); p[1]=uint8_t(p[1]*k/255);p[2]=uint8_t(c*k/255);p[3]=255;
        }
        frame->color=L"CMYK · 近似";
    } else {
        check(tj3Decompress8(h,data.data(),data.size(),frame->pixels.data(),0,TJPF_BGRA));
        colorToSrgb(*frame,View(rawProfile,length),colorSpace,cancel);
    }
    return frame;
}

void rotatePixels(Frame& f,int o,const Cancel& cancel) {
    if(o<2||o>8) return;
    int w=f.w, h=f.h;
    if(o>=5) std::swap(f.w,f.h);
    bool mx=o==2||o==3||o==6||o==7, my=o==3||o==4||o==7||o==8;
    Bytes out(f.size());
    for(int yy=0; yy<h; yy+=32) {
        checkpoint(cancel);
        for(int xx=0; xx<w; xx+=32)
            for(int y=yy; y<std::min(yy+32,h); ++y)
                for(int x=xx; x<std::min(xx+32,w); ++x) {
                    int dx=o>=5?y:x,dy=o>=5?x:y;
                    if(mx) dx=f.w-1-dx;
                    if(my) dy=f.h-1-dy;
                    memcpy(&out[(size_t(dy)*f.w+dx)*4],&f.pixels[(size_t(y)*w+x)*4],4);
                }
    }
    f.pixels.swap(out);
}

FramePtr decode(const Photo& photo,Quality q,const Cancel& cancel) {
    checkpoint(cancel);
    Input file(photo.path);
    if(file.version()!=photo.file) throw Problem("照片已变化，请刷新目录");
    auto enriched=photo.meta.raw && photo.meta.previews.empty() && q!=Quality::Develop ? inspect(photo.path) : PhotoPtr{};
    if(enriched && enriched->file!=photo.file) throw Problem("照片已变化，请刷新目录");
    const auto& m=enriched?enriched->meta:photo.meta;
    // Prefer the medium preview over a small letterboxed EXIF thumbnail.
    const int edge=q==Quality::Thumb?256:q==Quality::Fast?1200:0;
    std::shared_ptr<Frame> frame;
    if(q!=Quality::Develop || !m.raw) {
        auto choice=m.choose(edge ? edge : INT_MAX);
        if(q==Quality::Full && m.raw && !m.coversImage(choice.width,choice.height))choice={};
        for(const auto& p:m.previews) {
            if(!choice.size || p.longEdge()<choice.longEdge() || (q!=Quality::Thumb && m.raw && p.longEdge()<512)) continue;
            try {
                checkpoint(cancel);
                frame=decodeJPEG(file.read(p.offset,p.size),edge,m.colorSpace,cancel);
                frame->quality=q;
                break;
            } catch(const Problem&) { checkpoint(cancel); if(!m.raw) throw; }
        }
    }
    if(!frame && m.raw) {
        // Never start dozens of full developments for missing thumbnails.
        if(q==Quality::Thumb) throw Problem("没有有效的相机缩略图");
        frame=develop(file,m,cancel,q==Quality::Fast);
    }
    if(!frame) throw Problem("没有可读取的照片");
    if(q==Quality::Thumb) reduce(*frame,416);
    if(!file.unchanged()) throw Problem("照片在解码时发生变化");
    rotatePixels(*frame,m.orientation,cancel);
    return frame;
}
} // namespace c2
