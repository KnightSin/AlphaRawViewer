#include "color.hpp"
#include <charconv>
#include <lcms2.h>

namespace c2 {
const Looks& cameraLooks(Brand brand) {
    static constexpr Looks sony{L"创意外观与预设",
        {L"拍摄时",L"ST",L"PT",L"NT",L"VV",L"VV2",L"FL",L"IN",L"SH",L"BW",L"SE"},
        {L"拍摄时",L"标准",L"人像",L"中性",L"鲜明",L"鲜明 2",L"胶片",L"即时",L"柔和",L"黑白",L"棕褐"}};
    static constexpr Looks nikon{L"尼康优化校准与预设",
        {L"拍摄时",L"SD",L"PT",L"NL",L"VI",L"LS",L"FL",L"梦幻",L"柔和",L"MC",L"棕褐"},
        {L"拍摄时",L"标准",L"人像",L"自然",L"鲜艳",L"风景",L"平面",L"梦幻",L"柔和",L"单色",L"棕褐"}};
    static constexpr Looks canon{L"佳能照片风格与预设",
        {L"拍摄时",L"标准",L"人像",L"中性",L"风光",L"精细",L"可靠",L"暖调",L"柔和",L"单色",L"棕褐"},
        {L"拍摄时",L"标准",L"人像",L"中性",L"风光",L"精致细节",L"可靠设置",L"暖调",L"柔和",L"单色",L"棕褐"}};
    static constexpr Looks fuji{L"富士胶片模拟与预设",
        {L"拍摄时",L"PROV",L"ASTIA",L"NS",L"Velvia",L"CC",L"ETER",L"NC",L"CN",L"ACROS",L"棕褐"},
        {L"拍摄时",L"PROVIA",L"ASTIA",L"Pro Neg. Std",L"Velvia",L"Classic Chrome",L"ETERNA",
         L"Nostalgic Neg.",L"Classic Neg.",L"ACROS",L"棕褐"}};
    static constexpr Looks lumix{L"松下照片格调与预设",
        {L"拍摄时",L"标准",L"人像",L"自然",L"生动",L"风景",L"平坦",L"影院 D",L"影院 V",L"L.单色",L"单色 D"},
        {L"拍摄时",L"标准",L"人像",L"自然",L"生动",L"风景",L"平坦",L"Cinelike D",L"Cinelike V",L"L.单色",L"L.单色 D"}};
    static constexpr Looks ricoh{L"理光影像控制与预设",
        {L"拍摄时",L"标准",L"人像",L"自然",L"鲜艳",L"正片",L"负片",L"怀旧",L"漂白",L"单色",L"硬黑白"},
        {L"拍摄时",L"标准",L"人像",L"自然",L"鲜艳",L"正片",L"负片",L"怀旧",L"漂白",L"单色",L"高对比黑白"}};
    static constexpr Looks leica{L"徕卡色彩与预设",
        {L"拍摄时",L"标准",L"人像",L"自然",L"鲜明",L"风景",L"经典",L"暖调",L"柔和",L"单色",L"强反差"},
        {L"拍摄时",L"标准",L"人像",L"自然",L"鲜明",L"风景",L"经典",L"暖调",L"柔和",L"单色",L"高对比单色"}};
    static constexpr Looks general{L"通用外观与预设",
        {L"拍摄时",L"标准",L"人像",L"自然",L"鲜明",L"风景",L"平坦",L"暖调",L"柔和",L"黑白",L"棕褐"},
        {L"拍摄时",L"标准",L"人像",L"自然",L"鲜明",L"风景",L"平坦",L"暖调",L"柔和",L"黑白",L"棕褐"}};
    switch(brand){
    case Brand::Sony:return sony;
    case Brand::Nikon:return nikon;
    case Brand::Canon:return canon;
    case Brand::Fujifilm:return fuji;
    case Brand::Panasonic:return lumix;
    case Brand::Ricoh:return ricoh;
    case Brand::Leica:return leica;
    default:return general;
    }
}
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
// Original sRGB simulations. Limit the tint to midtones so black and white
// stay neutral. Never apply a simulation to an embedded camera JPEG.
RGB nikonLook(RGB c,int look){
    float y=c.y(),mid=4*y*(1-y);
    float leaf=unit(4*(c.g-std::max(c.r,c.b))),sky=unit(3*(c.b-c.r));
    switch(look){
    case 1:return tone(sat(c,1.07f),.21f,.003f,.01f);
    case 2:return tone(sat(c,.96f),-.13f,.02f,.018f)+RGB{.019f,.006f,-.008f}*mid;
    case 3:return tone(sat(c,.91f),-.15f,.008f,.01f);
    case 4:return tone(sat(c,1.30f),.34f)+RGB{0,.008f,.012f}*mid;
    case 5:return tone(sat(c,1.14f+.22f*leaf+.13f*sky),.27f)+RGB{-.01f,.019f*leaf,.023f*sky}*mid;
    case 6:return tone(sat(c,.82f),-.48f,.032f,.05f);
    case 7:return tone(sat(c,.86f),-.20f,.085f,.01f)+RGB{.034f,.006f,.027f}*mid;
    case 8:return tone(sat(c,.9f),-.32f,.038f,.04f);
    case 9:return tone(gray(.28f*c.r+.62f*c.g+.10f*c.b),.32f);
    case 10:return tone(gray(y),.24f)+RGB{.11f,.028f,-.089f}*mid;
    default:return c;
    }
}
RGB canonLook(RGB c,int look){
    float y=c.y(),mid=4*y*(1-y);
    float warm=unit(4*(c.r-c.b)),sky=unit(3*(c.b-c.r));
    switch(look){
    case 1:return tone(sat(c,1.09f),.23f)+RGB{.013f,0,-.006f}*mid;
    case 2:return tone(sat(c,.99f-.1f*warm),-.11f,.018f,.023f)+RGB{.029f,.006f,.002f}*(warm*mid);
    case 3:return tone(sat(c,.9f),-.20f,.01f,.018f);
    case 4:return tone(sat(c,1.24f+.13f*sky),.31f)+RGB{-.014f*sky,.009f,.024f*sky}*mid;
    case 5:return tone(sat(c,1.045f),.29f,.006f,.025f);
    case 6:return tone(sat(c,.97f),-.075f)+RGB{.004f,0,-.005f}*mid;
    case 7:return tone(sat(c,1.055f),.075f,.025f,.012f)+RGB{.055f,.009f,-.036f}*mid;
    case 8:return tone(sat(c,.87f),-.25f,.043f,.025f)+RGB{.015f,.003f,.014f}*mid;
    case 9:return tone(gray(.31f*c.r+.59f*c.g+.10f*c.b),.265f);
    case 10:return tone(gray(y),.2f)+RGB{.115f,.018f,-.08f}*mid;
    default:return c;
    }
}
// Preview-only sRGB approximations. Each row follows the matching panel order.
// Express the adjustments as percentages so no camera LUTs have to ship.
RGB extendedLook(RGB c,Brand brand,int look){
    if(look<1 || look>10)return c;
    struct Curve {int saturation,contrast,black,rolloff,warmth=0,tint=0,split=0;};
    static constexpr Curve fuji[]{
        {105,18,0,1},{101,-8,2,3,2},{87,-16,1,3},{133,38,0,1,0,1},
        {80,41,3,3,0,-1,4},{74,-33,5,6,-1,0,1},{94,10,5,4,4,0,3},
        {88,55,2,4,0,-2,6},{0,48,1,1},{0,24,2,3,10,1}};
    static constexpr Curve lumix[]{
        {106,21,0,1},{98,-6,1,2,1,1},{93,-11,1,2},{126,36,0,1,0,-1},
        {118,32,0,1,-2,-1},{85,-45,4,6},{90,-33,3,5,1},{107,28,2,4,-1,0,2},
        {0,30,2,2},{0,61,0,2}};
    static constexpr Curve ricoh[]{
        {104,26,0,1},{98,-5,2,2,2},{92,-9,1,1},{129,36,0,0},{115,52,1,2,0,1,3},
        {84,-5,4,5,2,-1,4},{79,18,6,4,5},{43,62,2,3,-2,-1},{0,36,1,2},{0,95,0,0}};
    static constexpr Curve leica[]{
        {103,28,0,2,1},{99,-3,1,3,2},{92,-5,0,1},{122,39,0,2,1},
        {112,36,0,1,-1,-1},{92,43,2,3,1,0,2},{105,21,1,2,4},{91,-17,3,4,1},
        {0,40,0,2},{0,73,0,1}};
    static constexpr Curve general[]{
        {100,14,0,0},{95,-8,2,2,2},{94,-10,0,1},{121,28,0,0},{113,28,0,1,-1},
        {88,-34,4,5},{101,10,1,1,4},{88,-19,3,2},{0,27,0,0},{0,19,1,2,9,1}};
    const auto& p=(brand==Brand::Fujifilm?fuji:brand==Brand::Panasonic?lumix:
                   brand==Brand::Ricoh?ricoh:brand==Brand::Leica?leica:general)[look-1];
    float y=c.y(),mid=4*y*(1-y);
    float warm=.01f*(p.warmth+p.split*(2*y-1)),tint=.01f*p.tint;
    auto base=p.saturation?sat(c,.01f*p.saturation):gray(.27f*c.r+.62f*c.g+.11f*c.b);
    return tone(base,.01f*p.contrast,.01f*p.black,.01f*p.rolloff)+RGB{warm,-tint,-warm}*mid;
}
RGB apply(RGB c,int look,int preset,Brand brand) {
    // Original approximations for an sRGB rendering. Keep the camera JPEG untouched in mode 0.
    const float y=c.y(), shadows=unit(1-1.7f*y), light=unit((y-.35f)*1.6f);
    if(brand==Brand::Nikon)c=nikonLook(c,look);
    else if(brand==Brand::Canon)c=canonLook(c,look);
    else if(brand!=Brand::Sony)c=extendedLook(c,brand,look);
    else switch(look) {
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

CubePtr makeGrade(int look,int preset,const CubePtr& custom,Brand brand) {
    if(look==0 && preset==0 && !custom) return {};
    int n=custom ? std::max(33,custom->size) : 33;
    auto cube=std::make_shared<Cube>(n);
    size_t i=0;
    for(int b=0;b<n;b++)for(int g=0;g<n;g++)for(int r=0;r<n;r++) {
        auto c=apply(RGB{float(r),float(g),float(b)}*(1.f/(n-1)),look,preset,brand);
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
