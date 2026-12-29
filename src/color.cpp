#include "color.hpp"
#include <charconv>
#include <lcms2.h>

namespace c2 {
namespace {
float unit(float x) {return std::clamp(x,0.f,1.f);}
RGB mix(RGB a,RGB b,float f){return a+(b-a)*f;}
RGB gray(float v){return {v,v,v};}
RGB sat(RGB c,float s){return mix(gray(c.y()),c,s);}
RGB tone(RGB c,float contrast,float lift=0,float highlights=0) {
    auto map=[=](float x){
        x=unit(x);
        const float s=x*(1-x)*(2*x-1);
        return x+contrast*s + lift*(1-x)*(1-x) - highlights*x*x*x;
    };
    return {map(c.r),map(c.g),map(c.b)};
}
RGB apply(RGB c,int look,int preset) {
    // Original approximations for an sRGB rendering. Keep the camera JPEG untouched in mode 0.
    const float y=c.y(), shadows=unit(1-1.7f*y), light=unit((y-.35f)*1.6f);
    switch(look) {
        case 1: c=tone(sat(c,1.04f),.16f);break;
        case 2: c=tone(sat(c,.93f),-.08f,.018f,.012f)+RGB{.022f,.008f,-.012f}*(1-std::abs(2*y-1));break;
        case 3: c=tone(sat(c,.84f),-.18f,.015f,.02f);break;
        case 4: c=tone(sat(c,1.23f),.28f);break;
        case 5: c=tone(sat(c,1.34f),.24f,.014f)+RGB{.01f,.015f,.028f}*(1-y);break;
        case 6: {
            float foliage=unit((c.g-c.r)*3), sky=unit((c.b-c.r)*2);
            c=tone(sat(c,.82f+.2f*(foliage+sky)),.54f,.04f,.025f);
            c=c+RGB{-.028f,.012f,.033f}*shadows+RGB{.022f,.006f,-.035f}*light;
            break;
        }
        case 7: c=tone(sat(c,.78f),-.14f,.085f,.025f)+RGB{.032f,.007f,-.016f}*(.4f+.6f*light);break;
        case 8: c=tone(sat(c,.88f),-.24f,.04f)+gray(.072f*(1-y));break;
        case 9: c=tone(gray(y),.42f);break;
        case 10:c=tone(gray(y),.16f,.018f)+RGB{.10f,.02f,-.105f}*(1-std::abs(2*y-1));break;
    }
    c=c.clipped();
    switch(preset) {
        case 1: c=tone(sat(c,1.15f),.34f)+RGB{-.01f,.005f,.018f}*(1-y); break;
        case 2: c=tone(c,-.09f,.006f,.08f); break;
        case 3: c=tone(sat(c,.94f),.2f,.05f,.03f)+RGB{.037f,.006f,-.031f}*(1-.45f*y);break;
        case 4: c=tone(sat(c,.78f),.1f,.052f,.064f)+RGB{-.028f,.017f,.047f}*(1-y);break;
    }
    return c.clipped();
}
std::string_view field(std::string_view& line){
    constexpr std::string_view space=" \t\r\v\f";
    size_t start=line.find_first_not_of(space);
    if(start==line.npos){line={};return {};}
    line.remove_prefix(start);
    auto token=line.substr(0,line.find_first_of(space));
    line.remove_prefix(token.size());
    return token;
}
template<class T> bool number(std::string_view token,T& value){
    if(token.starts_with('+')){
        token.remove_prefix(1);
        if(token.starts_with('-'))return false;
    }
    if(token.empty())return false;
    auto end=token.data()+token.size();
    auto parsed=std::from_chars(token.data(),end,value);
    if(parsed.ec!=std::errc{} || parsed.ptr!=end)return false;
    if constexpr(std::is_floating_point_v<T>)return std::isfinite(value) && std::abs(value)<65536;
    return true;
}
bool triple(std::string_view& line,RGB& value){
    return number(field(line),value.r) && number(field(line),value.g) && number(field(line),value.b);
}
} // namespace
Cube::Cube(int n) :size(n) {
    static std::atomic_uint64_t id{1};
    serial=id.fetch_add(1);
    if(n<2 || n>65) throw Problem("3D LUT 边长应为 2–65");
    values.resize(size_t(n)*n*n);
}
RGB Cube::sample(RGB c) const {
    auto axis=[&](float x,float lo,float hi){return unit((x-lo)/(hi-lo))*(size-1);};
    float r=axis(c.r,low.r,high.r),g=axis(c.g,low.g,high.g),b=axis(c.b,low.b,high.b);
    int x=std::min(int(r),size-2),y=std::min(int(g),size-2),z=std::min(int(b),size-2);
    auto a=[&](int j,int k){
        size_t i=(size_t(k)*size+j)*size+x;
        return mix(values[i].color,values[i+1].color,r-x);
    };
    return mix(mix(a(y,z),a(y+1,z),g-y),mix(a(y,z+1),a(y+1,z+1),g-y),b-z);
}
CubePtr readLut(const fs::path& path,const Cancel& cancel) {
    checkpoint(cancel);
    if(lower(path.extension().native())!=L".cube") throw Problem("请选择 .cube 文件");
    Input file(path);
    if(file.version().size>32*MiB) throw Problem("LUT 超出 32 MiB");
    if(!file.version().size)throw Problem("LUT 文件为空");
    auto data=file.read(0,file.version().size);
    if(!file.unchanged())throw Problem("滤镜在读取时发生变化");
    std::string_view text(reinterpret_cast<const char*>(data.data()),data.size());
    if(text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    std::shared_ptr<Cube> lut;
    RGB lo{},hi{1,1,1};
    size_t count=0,lines=0;
    while(!text.empty()) {
        if((lines++&511)==0)checkpoint(cancel);
        auto line=text.substr(0,text.find('\n'));
        text.remove_prefix(std::min(text.size(),line.size()+1));
        line=line.substr(0,line.find('#'));
        auto values=line;
        auto key=field(line);
        if(key.empty() || key=="TITLE")continue;
        if(key=="LUT_3D_SIZE") {
            int n=0;
            if(lut || !number(field(line),n))throw Problem("无效 LUT 尺寸");
            lut=std::make_shared<Cube>(n);
        }else if(key=="DOMAIN_MIN" || key=="DOMAIN_MAX") {
            if(!triple(line,key=="DOMAIN_MIN"?lo:hi))throw Problem("无效 LUT 输入范围");
        }else if(key=="LUT_3D_INPUT_RANGE") {
            float a=0,b=0;
            if(!number(field(line),a) || !number(field(line),b))throw Problem("无效 LUT 输入范围");
            lo=gray(a);hi=gray(b);
        }else{
            line=values;
            RGB value{};
            if(!lut || count>=lut->values.size() || !triple(line,value))throw Problem("仅支持标准三维 .cube LUT");
            lut->values[count++].color=value;
        }
        if(!field(line).empty())throw Problem("LUT 行包含多余的值");
    }
    if(!lut||count!=lut->values.size()) throw Problem("LUT 数据点数量不符");
    if(hi.r-lo.r<1e-6f || hi.g-lo.g<1e-6f || hi.b-lo.b<1e-6f) throw Problem("无效 LUT 输入范围");
    lut->low=lo;lut->high=hi;
    return lut;
}

CubePtr makeGrade(int look,int preset,const CubePtr& custom) {
    if(look==0 && preset==0 && !custom) return {};
    int n=custom ? std::max(33,custom->size) : 33;
    auto cube=std::make_shared<Cube>(n);
    size_t i=0;
    for(int b=0;b<n;b++)for(int g=0;g<n;g++)for(int r=0;r<n;r++) {
        auto c=apply(RGB{float(r),float(g),float(b)}*(1.f/(n-1)),look,preset);
        cube->values[i++].color=custom?custom->sample(c).clipped():c;
    }
    return cube;
}
CubePtr monitorTransform(const fs::path& profile) {
    Input f(profile);
    if(f.version().size>16*MiB) return {};
    auto bytes=f.read(0,f.version().size);
    std::unique_ptr<void,decltype(&cmsCloseProfile)> src(cmsCreate_sRGBProfile(),cmsCloseProfile),
        dst(cmsOpenProfileFromMem(bytes.data(),cmsUInt32Number(bytes.size())),cmsCloseProfile);
    if(!src || !dst || cmsGetColorSpace(dst.get())!=cmsSigRgbData) return {};
    std::unique_ptr<void,decltype(&cmsDeleteTransform)> transform(
        cmsCreateTransform(src.get(),TYPE_RGB_FLT,dst.get(),TYPE_RGB_FLT,INTENT_RELATIVE_COLORIMETRIC,
            cmsFLAGS_BLACKPOINTCOMPENSATION),cmsDeleteTransform);
    if(!transform) return {};
    constexpr int n=33;
    std::vector<RGB> input;
    input.reserve(n*n*n);
    for(int b=0;b<n;b++)for(int g=0;g<n;g++)for(int r=0;r<n;r++) input.push_back(RGB{float(r),float(g),float(b)}*(1.f/32));
    std::vector<RGB> output(input.size());
    cmsDoTransform(transform.get(),input.data(),output.data(),cmsUInt32Number(input.size()));
    auto cube=std::make_shared<Cube>(n);
    for(size_t i=0;i<input.size();++i) cube->values[i].color=output[i].clipped();
    return cube;
}
void Histogram::summarize() {
    count=0;means={};black=white=0;
    for(size_t i=0;i<256;++i) {
        count+=bins[i];
        for(size_t c=0;c<4;++c) means[c]+=double(i)*bins[c*256+i];
    }
    if(count) {
        for(auto& mean:means) mean/=double(count);
        black=100.*bins[1024]/double(count); white=100.*bins[1025]/double(count);
    }
}
Histogram analyzeCPU(const Frame& f,Box region,const CubePtr& grade,int step) {
    Histogram hist;
    auto r=toPixels(region,f.w,f.h);
    step=std::max(1,step);
    hist.sampled=step>1;
    for(int y=r.top;y<r.bottom;y+=step)for(int x=r.left;x<r.right;x+=step) {
        auto p=f.pixels.data()+(size_t(y)*f.w+x)*4;
        RGB c{float(p[2]),float(p[1]),float(p[0])};
        if(grade) c=grade->sample(c*(1.f/255)).clipped()*255;
        auto R=int(std::nearbyint(c.r)),G=int(std::nearbyint(c.g)),B=int(std::nearbyint(c.b));
        hist.bins[R]++;hist.bins[256+G]++;hist.bins[512+B]++;hist.bins[768+(2126*R+7152*G+722*B+5000)/10000]++;
        if(std::max({R,G,B})<=2) hist.bins[1024]++;
        if(std::max({R,G,B})>=253) hist.bins[1025]++;
    }
    hist.summarize();
    return hist;
}
} // namespace c2
