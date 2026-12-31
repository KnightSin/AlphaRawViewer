#include "core.hpp"
#include "loader.hpp"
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
    for(auto [w,h]:std::array{std::pair{6,4},std::pair{1,9},std::pair{7,1},
            std::pair{32,64},std::pair{65,37},std::pair{19,49}})for(int o=1;o<=8;o++){
        Frame f;
        f.w=w; f.h=h; f.pixels.resize(w*h*4);
        for(int i=0;i<w*h;i++)memcpy(f.pixels.data()+4*i,&i,4);
        rotatePixels(f,o);
        CHECK(f.w==(o>=5?h:w) && f.h==(o>=5?w:h));
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
            Box point=orient({(x+.5f)/w,(y+.5f)/h,0,0},o);
            int i=int(point.y*f.h)*f.w+int(point.x*f.w);
            int actual;
            memcpy(&actual,&f.pixels.at(4*i),4);
            CHECK(actual==y*w+x);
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
void imageCache(const fs::path& tmp) {
    // Four 4 MiB images exercise size limits without camera fixtures.
    std::array<PhotoPtr,4> photos;
    for(int i=0;i<4;i++){
        auto path=tmp/std::format("cache-{}.jpg",i);
        save(path,jpeg(1024,1024,i));
        photos[i]=inspect(path);
    }
    ImagePool pool([]{},32*MiB);
    auto wait=[&](auto ready){
        auto end=Clock::now()+5s;
        while(!ready() && Clock::now()<end)std::this_thread::sleep_for(1ms);
        CHECK(ready());
    };
    auto load=[&](int i,Quality q){
        pool.demand({{photos[i],q}});
        wait([&]{return !pool.queued();});
        CHECK(pool.get(photos[i],q).frame);
    };
    pool.demand({{photos[0],Quality::Full,true}});
    CHECK(!pool.queued() && !pool.get(photos[0],Quality::Full).ready());
    for(int i=0;i<4;i++)load(i,Quality::Fast);
    load(0,Quality::Full);load(1,Quality::Full);
    CHECK(pool.get(photos[0],Quality::Full).frame);
    load(2,Quality::Full);
    CHECK(!pool.get(photos[1],Quality::Full).ready());
    CHECK(pool.get(photos[0],Quality::Full).frame);
    CHECK(pool.bytes()==24*MiB);
    for(auto& photo:photos)CHECK(pool.get(photo,Quality::Fast).frame);

    // The current comparison and its lookahead can exceed the idle target.
    std::vector<Need> visible{{photos[0],Quality::Full},{photos[2],Quality::Full},
                             {photos[0],Quality::Fast},{photos[1],Quality::Fast},{photos[2],Quality::Fast}};
    pool.demand(visible);
    auto starts=pool.starts();
    // A renderer may still be reading pixels while the worker evicts a
    // cache entry. Only the last owner may free them.
    auto displayed=pool.get(photos[3],Quality::Fast).frame;
    CHECK(displayed && !displayed->pixels.empty());
    std::weak_ptr<const Frame> retired=displayed;
    auto pixel=displayed->pixels.back();
    pool.trimIdle();
    wait([&]{return pool.bytes()<=20*MiB;});
    CHECK(pool.bytes()==20*MiB && !pool.get(photos[3],Quality::Fast).ready());
    CHECK(displayed->pixels.back()==pixel);
    displayed.reset();
    wait([&]{return retired.expired();});
    for(auto& need:visible)CHECK(pool.get(need.photo,need.quality).frame);
    pool.demand(visible);
    CHECK(pool.starts()==starts && !pool.queued());
    load(3,Quality::Fast);
    CHECK(pool.bytes()==24*MiB);

    // RAW-only previews share the develop lane, but failed lookups must
    // leave the LRU for the requested quality when retrying a file.
    auto missing=std::make_shared<Photo>(*photos[0]);
    missing->path=tmp/L"missing.ARW";missing->cache+="missing";missing->meta.rawPreviewOnly=true;
    pool.demand({{missing,Quality::Thumb},{missing,Quality::Fast},{missing,Quality::Full}});
    wait([&]{return !pool.queued();});
    for(auto q:{Quality::Thumb,Quality::Fast,Quality::Full})CHECK(!pool.get(missing,q).error.empty());
    pool.clearFailures();
    for(auto q:{Quality::Thumb,Quality::Fast,Quality::Full})CHECK(!pool.get(missing,q).ready());
    CHECK(pool.bytes()==24*MiB);

    // A busy grid trims off-screen photos but keeps its whole thumbnail
    // cache. A later idle trim spans multiple batches and protects demand.
    std::vector<Need> thumbs;
    auto grid=[&](int count){
        while(int(thumbs.size())<count){
            auto path=tmp/std::format("grid-{}.jpg",thumbs.size());
            save(path,jpeg(256,256,int(thumbs.size())));
            thumbs.push_back({inspect(path),Quality::Thumb});
        }
        pool.demand(thumbs);
        wait([&]{return !pool.queued();});
        pool.demand({thumbs.front()});
    };
    grid(20);
    pool.trimIdle(true);
    wait([&]{return pool.bytes()<=17*MiB;});
    CHECK(pool.bytes()==17*MiB);
    for(auto& need:thumbs)CHECK(pool.get(need.photo,need.quality).frame);
    grid(100);
    CHECK(pool.bytes()>=25*MiB);
    starts=pool.starts();
    pool.trimIdle();
    wait([&]{return pool.bytes()<=12*MiB;});
    CHECK(pool.get(thumbs.front().photo,Quality::Thumb).frame && pool.starts()==starts);

    // Shutdown may race with queued decodes and a second reclamation batch.
    // Neither queued work nor the worker threads may outlive the pool.
    std::weak_ptr<const Frame> last;
    {
        ImagePool closing([]{},32*MiB);
        closing.demand({thumbs.front()});
        wait([&]{return !closing.queued();});
        last=closing.get(thumbs.front().photo,Quality::Thumb).frame;
        CHECK(!last.expired());
        closing.demand(thumbs);
        closing.trimIdle();
        closing.stop();
    }
    CHECK(last.expired());

    // demand() must preserve request priority in each bucket's LRU so the
    // current photo survives ahead of lower-priority neighbours. keepOnly must
    // protect cached entries without blocking later non-keepOnly requests,
    // duplicate prefetch() calls must not start duplicate decodes, and
    // thumb-only demands must not cancel Trim::Grid.
    {
        ImagePool ordered([]{},32*MiB);
        ordered.demand({{photos[0],Quality::Full},{photos[1],Quality::Full}});
        wait([&]{return !ordered.queued();});
        CHECK(ordered.get(photos[1],Quality::Full).frame);
        ordered.demand({{photos[0],Quality::Full},{photos[1],Quality::Full}});
        ordered.demand({{photos[2],Quality::Full}});
        wait([&]{return !ordered.queued();});
        CHECK(ordered.get(photos[0],Quality::Full).frame);
        CHECK(!ordered.get(photos[1],Quality::Full).ready());
        CHECK(ordered.get(photos[2],Quality::Full).frame);

        auto before=ordered.starts();
        ordered.demand({{photos[0],Quality::Full,true}});
        ordered.trimIdle();
        wait([&]{return ordered.bytes()<=4*MiB;});
        CHECK(ordered.bytes()==4*MiB && ordered.get(photos[0],Quality::Full).frame);
        CHECK(!ordered.get(photos[2],Quality::Full).ready() && ordered.starts()==before);

        ordered.demand({{photos[1],Quality::Full,true},{photos[1],Quality::Full,false}});
        wait([&]{return !ordered.queued();});
        CHECK(ordered.get(photos[1],Quality::Full).frame);

        auto fastBefore=ordered.starts()[int(Quality::Fast)];
        ordered.prefetch(photos[3]);
        ordered.prefetch(photos[3]);
        wait([&]{return !ordered.queued() && ordered.get(photos[3],Quality::Fast).frame;});
        CHECK(ordered.starts()[int(Quality::Fast)]==fastBefore+1);

        ordered.demand({{photos[0],Quality::Fast},{photos[1],Quality::Fast},{photos[2],Quality::Fast}});
        wait([&]{return !ordered.queued();});
        std::vector<Need> page(thumbs.begin(),thumbs.begin()+20);
        ordered.demand(page);
        wait([&]{return !ordered.queued();});
        ordered.trimIdle(true);
        ordered.demand(page);
        wait([&]{return ordered.bytes()<=17*MiB;});
        CHECK(ordered.bytes()==17*MiB);
        for(auto& need:page)CHECK(ordered.get(need.photo,need.quality).frame);

        ordered.demand(thumbs);
        wait([&]{return !ordered.queued();});
        ordered.demand({thumbs.front()});
        ordered.trimIdle();
        ordered.demand(thumbs);
        wait([&]{return !ordered.queued();});
        for(auto& need:thumbs)CHECK(ordered.get(need.photo,need.quality).frame);
    }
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
        if(argc==1) imageCache(tmp.dir);
        if(argc>1) samples(argv[1]);
        std::cout<<"PASS "<<total<<" assertions"<<std::endl;
        return 0;
    } catch(const std::exception& ex) { std::cerr<<"FAIL: "<<ex.what()<<std::endl;return 1; }
}
