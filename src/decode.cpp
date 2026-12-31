#include "cameras.hpp"
#include <emmintrin.h>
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
    if(cameraBrand(m.format)!=Brand::Sony){
        validateCamera(data,m);
        return;
    }
    auto model=wide(data.idata.model);
    if(!sonyCamera(wide(data.idata.make),model) ||
       !matchesRawModel(m.model,model) || !validResolution(data.sizes.raw_width,data.sizes.raw_height) ||
       !validResolution(data.sizes.width,data.sizes.height))
        throw Problem("无法验证 Sony RAW 的机型或传感器尺寸");
}
// The tested Insta360 DNGs contain no JPEG. LibRaw's half-size mode takes
// one RGB pixel from each 2x2 Bayer cell. Select the cells the final nearest
// resize would keep before the expensive color pass. Only the decoder's
// private, unpacked buffer changes. Leave cropped and non-Bayer files alone.
void compactInstaPreview(libraw_data_t& raw,const Meta& m,int edge,const Cancel& cancel){
    auto& d=raw.rawdata;
    auto& s=d.sizes;
    auto& c=d.color;
    const int w=s.raw_width,h=s.raw_height;
    const unsigned pattern=d.iparams.filters;
    if(!d.raw_image || !d.raw_alloc || d.iparams.colors!=3 || d.iparams.raw_count!=1 ||
       (pattern!=0xb4b4b4b4u && pattern!=0x4b4b4b4bu && pattern!=0xe1e1e1e1u) ||
       w!=m.width || h!=m.height || w!=s.width || h!=s.height || s.left_margin || s.top_margin ||
       (w&1) || (h&1) || s.raw_pitch!=unsigned(w)*2 || std::max(w,h)<=2*edge ||
       c.cblack[4]>2 || c.cblack[5]>2 || d.ioparams.fuji_width)return;
    const float scale=float(edge)/std::max(w,h);
    const int cols=int(w*scale),rows=int(h*scale);
    if(cols<32 || rows<32)return;
    auto* pixels=d.raw_image;
    // Always finish the first scanline of a cell row before writing the
    // second. This way each destination sample is at or behind its source.
    for(int y=0;y<2*rows;++y){
        if(!(y%64))checkpoint(cancel);
        const int sy=2*((y/2)*(h/2)/rows)+(y&1);
        const auto* src=pixels+size_t(sy)*w;
        auto* dst=pixels+size_t(y)*(2*cols);
        for(int x=0;x<cols;++x){
            const int sx=2*(x*(w/2)/cols);
            dst[2*x]=src[sx];dst[2*x+1]=src[sx+1];
        }
    }
    s.raw_width=s.width=static_cast<ushort>(cols*2);
    s.raw_height=s.height=static_cast<ushort>(rows*2);
    s.raw_pitch=unsigned(cols)*4;
    // dcraw_process restores its processing dimensions from rawdata.sizes.
    raw.sizes=s;
}
std::shared_ptr<Frame> develop(const Input& input,const Meta& m,const Cancel& cancel,int previewEdge) {
    const bool small=previewEdge>0;
#ifdef C2_OPENMP
    // The UI, catalog and embedded preview workers should never have to wait
    // for a full set of AHD threads. LibRaw uses this count for per-tile buffers.
    auto count=std::clamp(std::thread::hardware_concurrency()/2,1u,12u);
    omp_set_num_threads(int(count));
#endif
    if(input.version().size>256*MiB) throw Problem("RAW 文件超出 256 MiB 显影限制");
    // A 150 MP frame needs multiple full-size working buffers. Serialize only
    // these large developments, leaving the established preview pools untouched.
    static std::timed_mutex largeFrames;
    std::unique_lock lease(largeFrames,std::defer_lock);
    const bool large=uint64_t(m.width)*m.height>100000000;
    if(large)while(!lease.try_lock_for(25ms))checkpoint(cancel);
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
    raw->rawparams.max_raw_memory_mb=large?2048:1024;
    check(libraw_open_buffer(raw.get(),whole.data(),whole.size()));
    validateSensor(*raw,m);
    auto& p=raw->params;
    p.use_camera_wb=1; p.output_color=1; p.output_bps=8; p.user_flip=0;
    p.half_size=small; p.user_qual=small ? 0 : 3;
    p.gamm[0]=1./2.4; p.gamm[1]=12.92;
    check(libraw_unpack(raw.get()));
    if(small && m.rawPreviewOnly && m.format==RawFormat::Dng && m.brand()==Brand::Insta360)
        compactInstaPreview(*raw,m,previewEdge,cancel);
    // Apply the camera's default active-area crop before demosaicing; the sensor
    // buffers include optical margins that differ on full-frame and APS-C files.
    const auto& crop=raw->sizes.raw_inset_crops[0];
    int rafLeft=-1,rafTop=-1;
    if(m.format==RawFormat::Raf && !cameraCrop(raw->sizes,m.width,m.height)){
        const auto& s=raw->sizes;
        rafLeft=int(crop.cleft)+crop.cwidth-m.width-s.left_margin;
        rafTop=int(crop.ctop)+crop.cheight-m.height-s.top_margin;
    }else if(cameraBrand(m.format)!=Brand::Sony){
        auto mask=cameraCrop(raw->sizes,m.width,m.height);
        if(mask)libraw_adjust_to_raw_inset_crop(raw.get(),mask,0.6f);
    }else if(crop.cwidth==m.width && crop.cheight==m.height)
        libraw_adjust_to_raw_inset_crop(raw.get(),1,0.6f);
    check(libraw_dcraw_process(raw.get()));
    int err=0;
    std::unique_ptr<libraw_processed_image_t,decltype(&libraw_dcraw_clear_mem)> result(
        libraw_dcraw_make_mem_image(raw.get(),&err),libraw_dcraw_clear_mem);
    check(err);
    const bool mono=extendedFormat(m.format) && raw->idata.colors==1 && result && result->colors==1;
    if(!result || result->type!=LIBRAW_IMAGE_BITMAP || (!mono && result->colors!=3) || result->bits!=8 ||
       !validRawResolution(m.format,result->width,result->height) ||
       result->data_size!=size_t(result->width)*result->height*result->colors)
        throw Problem("无法获得 RAW 像素");
    auto f=std::make_shared<Frame>();
    f->w=result->width; f->h=result->height; f->quality=Quality::Develop;
    // Earlier NEX and RX files give the active size without the origin. Trim
    // narrow optical margins symmetrically, never rescale the sensor image.
    const int w=small?(m.width+1)/2:m.width,h=small?(m.height+1)/2:m.height;
    const bool narrowMargins=f->w-w<=128 && f->h-h<=128;
    const bool wideCrop=f->w-w<=128 && h>=f->h*0.7 && std::abs(w*9-h*16)<=128;
    if(small && rafLeft>=0 && rafTop>=0){rafLeft/=2;rafTop/=2;}
    bool trimRaf=m.format==RawFormat::Raf && rafLeft>=0 && rafTop>=0 &&
        rafLeft+w<=f->w && rafTop+h<=f->h;
    if(w>0 && h>0 && w<=f->w && h<=f->h && (narrowMargins || wideCrop || trimRaf)) {
        f->w=w; f->h=h;
    }
    int left=(result->width-f->w)/2, top=(result->height-f->h)/2;
    if(trimRaf){left=rafLeft;top=rafTop;}
    f->reducedRaw=small;
    f->color=L"RAW → sRGB";
    f->pixels.resize(size_t(f->w)*f->h*4);
    if(mono){
        f->color=L"单色 RAW → sRGB";
        for(int y=0;y<f->h;++y){
            if(!(y%64))checkpoint(cancel);
            auto src=result->data+size_t(y+top)*result->width+left;
            auto dst=f->pixels.data()+size_t(y)*f->w*4;
            for(int x=0;x<f->w;++x,dst+=4){dst[0]=dst[1]=dst[2]=src[x];dst[3]=255;}
        }
        return f;
    }
    for(int y=0;y<f->h;++y) {
        if(!(y%64)) checkpoint(cancel);
        auto s=result->data+(size_t(y+top)*result->width+left)*3;
        auto d=f->pixels.data()+size_t(y)*f->w*4;
        for(int x=0;x<f->w;++x,s+=3,d+=4) { d[0]=s[2];d[1]=s[1];d[2]=s[0];d[3]=255; }
    }
    return f;
}
std::shared_ptr<Frame> rgbPreview(View pixels,const Preview& p,int colorSpace,const Cancel& stop){
    if(!validResolution(p.width,p.height) || pixels.size()!=size_t(p.width)*p.height*3)
        throw Problem("嵌入 RGB 预览尺寸不符");
    auto f=std::make_shared<Frame>();
    f->w=p.width;f->h=p.height;
    f->pixels.resize(size_t(f->w)*f->h*4);
    for(int y=0;y<f->h;y++){
        if(!(y%64))checkpoint(stop);
        auto src=pixels.data()+size_t(y)*f->w*3;
        auto dst=f->pixels.data()+size_t(y)*f->w*4;
        for(int x=0;x<f->w;x++,src+=3,dst+=4){dst[0]=src[2];dst[1]=src[1];dst[2]=src[0];dst[3]=255;}
    }
    colorToSrgb(*f,{},colorSpace,stop);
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

namespace {
// Four BGRA pixels fit one SSE2 register on every Windows x64 target.
__m128i loadFour(const uint8_t* p){return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));}
void storeFour(uint8_t* p,__m128i v){_mm_storeu_si128(reinterpret_cast<__m128i*>(p),v);}
void reflectRow(uint8_t* row,int width){
    auto end=row+width*4;
    while(end-row>=32){
        end-=16;
        auto left=loadFour(row),right=loadFour(end);
        storeFour(row,_mm_shuffle_epi32(right,_MM_SHUFFLE(0,1,2,3)));
        storeFour(end,_mm_shuffle_epi32(left,_MM_SHUFFLE(0,1,2,3)));
        row+=16;
    }
    while(end-row>=8){end-=4;std::swap_ranges(row,row+4,end);row+=4;}
}
void transposeFour(const uint8_t* src,int pitch,uint8_t* dst,int step){
    auto a=loadFour(src),b=loadFour(src+pitch),c=loadFour(src+2*pitch),d=loadFour(src+3*pitch);
    auto ab=_mm_unpacklo_epi32(a,b),cd=_mm_unpacklo_epi32(c,d);
    storeFour(dst,_mm_unpacklo_epi64(ab,cd));
    storeFour(dst+step,_mm_unpackhi_epi64(ab,cd));
    ab=_mm_unpackhi_epi32(a,b);cd=_mm_unpackhi_epi32(c,d);
    storeFour(dst+2*step,_mm_unpacklo_epi64(ab,cd));
    storeFour(dst+3*step,_mm_unpackhi_epi64(ab,cd));
}
}
void rotatePixels(Frame& f,int o,const Cancel& cancel) {
    if(o<2||o>8) return;
    const int w=f.w,h=f.h;
    if(o<=4){
        // Non-transposed orientations need no second full-size frame.
        if(o!=2)for(int y=0;y<h/2;++y){
            if(!(y%32))checkpoint(cancel);
            auto row=f.pixels.data()+size_t(y)*w*4;
            std::swap_ranges(row,row+w*4,f.pixels.data()+size_t(h-y-1)*w*4);
        }
        if(o!=4)for(int y=0;y<h;++y){
            if(!(y%32))checkpoint(cancel);
            reflectRow(f.pixels.data()+size_t(y)*w*4,w);
        }
        return;
    }
    const bool mx=o==6||o==7,my=o==7||o==8;
    const int pitch=mx?-4*w:4*w,step=my?-4*h:4*h;
    Bytes out(f.size());
    // Keep both sides of the transpose cache-local. Signed strides handle
    // the mirrors without a separate pass or reordering color channels.
    for(int yy=0;yy<h;yy+=32){
        checkpoint(cancel);
        for(int xx=0;xx<w;xx+=32){
            int bottom=std::min(yy+32,h),right=std::min(xx+32,w);
            for(int y=yy;y<bottom;y+=4){
                int x=xx;
                if(y+4<=bottom)for(;x+4<=right;x+=4){
                    auto src=f.pixels.data()+(size_t(mx?y+3:y)*w+x)*4;
                    auto dst=out.data()+(size_t(my?w-1-x:x)*h+(mx?h-y-4:y))*4;
                    transposeFour(src,pitch,dst,step);
                }
                // Odd-sized crops can leave a partial row or column.
                for(;x<right;++x)for(int row=y;row<std::min(y+4,bottom);++row){
                    auto to=size_t(my?w-1-x:x)*h+(mx?h-1-row:row);
                    memcpy(out.data()+to*4,f.pixels.data()+(size_t(row)*w+x)*4,4);
                }
            }
        }
    }
    std::swap(f.w,f.h);
    f.pixels.swap(out);
}

FramePtr decode(const Photo& photo,Quality q,const Cancel& cancel) {
    checkpoint(cancel);
    Input file(photo.path);
    if(file.version()!=photo.file) throw Problem("照片已变化，请刷新目录");
    auto enriched=photo.meta.raw && (!photo.meta.rawPreviewOnly || (extendedFormat(photo.meta.format) && q==Quality::Thumb)) &&
        photo.meta.previews.empty() &&
        q!=Quality::Develop ? inspect(photo.path) : PhotoPtr{};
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
                if(p.rgb8){
                    frame=rgbPreview(file.read(p.offset,p.size),p,m.colorSpace,cancel);
                    if(q==Quality::Fast)reduce(*frame,1620);
                }else frame=decodeJPEG(file.read(p.offset,p.size),edge,m.colorSpace,cancel);
                frame->quality=q;
                break;
            } catch(const Problem&) { checkpoint(cancel); if(!m.raw) throw; }
        }
    }
    if(!frame && m.raw) {
        // Only explicitly classified RAW-only files may develop thumbnails.
        // Their jobs share the bounded RAW queue, never the JPEG worker pool.
        if(q==Quality::Thumb && !m.rawPreviewOnly) throw Problem("没有有效的相机缩略图");
        frame=develop(file,m,cancel,q==Quality::Thumb?416:q==Quality::Fast?1620:0);
        if(q==Quality::Thumb)frame->quality=q;
        if(q==Quality::Fast && m.rawPreviewOnly)reduce(*frame,1620);
    }
    if(!frame) throw Problem("没有可读取的照片");
    if(q==Quality::Thumb) reduce(*frame,416);
    if(!file.unchanged()) throw Problem("照片在解码时发生变化");
    rotatePixels(*frame,m.orientation,cancel);
    return frame;
}
} // namespace c2
