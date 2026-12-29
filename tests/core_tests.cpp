#include "core.hpp"
#include <iostream>
#include <fstream>
#include <random>
#include <turbojpeg.h>

using namespace c2;
namespace {
int total=0;
#define CHECK(expression) do { ++total; if(!(expression)) throw Problem(std::format("line {} failed: {}",__LINE__,#expression)); } while(false)
template<class F> void reject(F f) {
    try { f(); } catch(const Problem&) { ++total; return; }
    throw Problem("expected error");
}
struct Temporary {
    fs::path dir=fs::temp_directory_path() / std::format("c2-tests-{}-{}",GetCurrentProcessId(),GetTickCount64());
    Temporary() { if(!fs::create_directories(dir)) throw Problem("temp dir"); }
    ~Temporary() { std::error_code ec; fs::remove_all(dir,ec); }
};
void save(const fs::path& path,View v) {
    std::ofstream f(path,std::ios::binary);
    f.write((const char*)v.data(),v.size());
    CHECK(f.good());
}
Bytes jpeg(int w,int h,int seed=0) {
    Bytes b(size_t(w)*h*3);
    for(size_t i=0;i<b.size();i++) b[i]=uint8_t(i/3+seed);
    auto codec=tj3Init(TJINIT_COMPRESS);
    tj3Set(codec,TJPARAM_SUBSAMP,TJSAMP_444);
    tj3Set(codec,TJPARAM_QUALITY,90);
    unsigned char* data=nullptr;size_t size=0;
    CHECK(!tj3Compress8(codec,b.data(),w,0,h,TJPF_RGB,&data,&size));
    Bytes result(data,data+size);
    tj3Free(data);tj3Destroy(codec);
    return result;
}
void geometry() {
    CHECK(wide(utf8(L"照片 ①🚲"))==L"照片 ①🚲");
    CHECK(isRaw(L"sample.ArW")); CHECK(isJpeg(L"旅行.JPG")); CHECK(isJpeg(L"旅行.JPEG"));
    CHECK(extendedPath(L"D:/照片/2026/../DSC00001.ARW")==L"\\\\?\\D:\\照片\\DSC00001.ARW");
    CHECK(extendedPath(L"//nas/profile/照片/DSC00001.ARW")==L"\\\\?\\UNC\\nas\\profile\\照片\\DSC00001.ARW");
    for(int o=1;o<=8;o++){
        Frame f;
        f.w=6; f.h=4; f.pixels.resize(6*4*4);
        for(int i=0;i<24;i++) f.pixels[4*i]=uint8_t(i);
        rotatePixels(f,o);
        for(int y=0;y<4;y++) for(int x=0;x<6;x++) {
            Box point=orient({(x+.5f)/6,(y+.5f)/4,0,0},o);
            int i=int(point.y*f.h)*f.w+int(point.x*f.w);
            CHECK(f.pixels.at(4*i)==y*6+x);
        }
    }
    Focus f{7008,4672,2398,1567,1095,769,4,true};
    CHECK(std::abs(f.normalized(1,1616,1080)->cx()-2398.f/7008)<0.00001f);
    CHECK(!f.normalized(1,1920,1080));
    f.mode=0;CHECK(!f.normalized(1,7008,4672));
    f.mode=3;f.x=f.width/2;f.y=f.height/2;
    CHECK(f.normalized(1,7008,4672)->valid());
    f.validFrame=false;CHECK(!f.normalized(1,7008,4672));
    CHECK(toPixels({0,0,.5f,.5f},100,100).height()==50);
    Meta sizes;sizes.raw=true;sizes.model=L"ILCE-7CM2";sizes.rawType=2;sizes.width=3504;sizes.height=2336;
    CHECK(sizes.typeText()==L"ARW · 无损 S");
    CHECK(matchesRawModel(L"ILCE-3500",L"ILCE-3000"));
    CHECK(matchesRawModel(L"ILCE-6001",L"ILCE-6000"));
    CHECK(matchesRawModel(L"DSLR-A390",L"DSLR-A380"));
    for(std::wstring_view model:{L"SLT-A55V",L"SLT-A65V",L"SLT-A77V",L"SLT-A99V"})
        CHECK(matchesRawModel(model,model.substr(0,model.size()-1)));
    CHECK(!matchesRawModel(L"ILCE-7M4",L"ILCE-7M5"));
    CHECK(!matchesRawModel(L"ILCE-7CM2",L"ILCE-6700"));
    sizes.width=3120;CHECK(sizes.typeText()==L"ARW · 无损");
    sizes.width=4608;sizes.height=3072;CHECK(sizes.typeText()==L"ARW · 无损 14M");
}
void basicFiles(const fs::path& tmp) {
    auto jpg=tmp/L"汉字 + 空格 01.JPEG";
    auto data=jpeg(1200,800);
    save(jpg,data);
    auto p=inspect(jpg);
    CHECK(!p->meta.raw && p->meta.width==1200 && p->meta.height==800);
    auto thumb=decode(*p,Quality::Thumb);CHECK(thumb->w==300);
    auto full=decode(*p,Quality::Full);CHECK(full->size()==1200*800*4);CHECK(full->pixels[3]==255);
    reject([&]{decode(*p,Quality::Full,[]{return true;});});
    data.resize(6);save(jpg,data);
    reject([&]{inspect(jpg);});reject([&]{decode(*p,Quality::Fast);});
    auto bad=tmp/L"bad.arw"; save(bad,jpeg(4,4));
    reject([&]{inspect(bad);});
    save(bad,Bytes{'I','I',42,0,8,0,0,0,255,255});
    reject([&]{inspect(bad);});
}
void samples(const fs::path& folder) {
    for(int i=6865; i<=6869;++i) {
        auto path=folder/std::format("{}.ARW",i);
        auto t=Clock::now();
        auto photo=inspect(path);
        const auto& m=photo->meta;
        CHECK(m.raw && m.model==L"ILCE-7CM2");
        CHECK(m.previews.size()==3);
        CHECK(m.focus.validFrame && m.focus.mode==4);
        CHECK(m.rawType==(i==6867?2:i<6867?1:0));
        CHECK(m.iso==100 && m.focal==24);
        CHECK(m.aperture>6 && m.exposure>0);
        CHECK(m.lens==L"FE 24-70mm F4 ZA OSS");
        auto lite=inspect(path,true);
        CHECK(lite->file==photo->file);
        CHECK(lite->meta.lens==m.lens && lite->meta.focus.x==m.focus.x);
        CHECK(lite->meta.when==m.when);
        CHECK(m.width==(i==6866 || i==6869?4608:7008));
        std::cout<<i<<": "<<utf8(m.when)<<" "<<utf8(m.typeText())<<" "<<utf8(m.style)<<" "<<m.focus.x<<","<<m.focus.y<<std::endl;
        for(auto q:{Quality::Thumb,Quality::Fast,Quality::Full,Quality::Develop}) {
            auto start=Clock::now();
            auto f=decode(*photo,q);
            if(q==Quality::Thumb) CHECK(f->w==404 && f->h==270 && f->quality==Quality::Thumb && !f->reducedRaw);
            if(q==Quality::Fast) CHECK(f->w==1616 && f->h==1080);
            if(q==Quality::Full) CHECK(f->w==m.width && f->h==m.height);
            CHECK(f->size()==size_t(f->w)*f->h*4);
            double dt=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            std::cout<<"  "<<f->w<<" x "<<f->h<<" "<<utf8(f->color)<<" "<<dt<<"ms"<<std::endl;
            if(q==Quality::Develop) CHECK(f->w==m.width && f->h==m.height);
        }
        CHECK(Clock::now()>=t);
    }
}
} // namespace

int wmain(int argc,wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    try {
        Temporary tmp;
        geometry(); basicFiles(tmp.dir);
        if(argc>1) samples(argv[1]);
        std::cout<<"PASS "<<total<<" assertions"<<std::endl;
        return 0;
    } catch(const std::exception& ex) { std::cerr<<"FAIL: "<<ex.what()<<std::endl;return 1; }
}
