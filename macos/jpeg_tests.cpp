#include "../tests/check.hpp"
#include "browser.hpp"
#include <fstream>
#include <turbojpeg.h>
#include <unistd.h>

using namespace test;
namespace {
void writeJpeg(const fs::path& path,int w=640) {
    // Two solid regions exercise BGRA order and clockwise EXIF rotation.
    constexpr int h=320;
    Bytes rgb(w*h*3);
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)
        rgb[3*(y*w+x)+(x<w/2?0:2)]=255;
    std::unique_ptr<void,decltype(&tj3Destroy)> encoder(tj3Init(TJINIT_COMPRESS),tj3Destroy);
    CHECK(encoder && tj3Set(encoder.get(),TJPARAM_QUALITY,96)==0);
    CHECK(tj3Set(encoder.get(),TJPARAM_SUBSAMP,TJSAMP_444)==0);
    unsigned char* encoded=nullptr;
    size_t length=0;
    auto status=tj3Compress8(encoder.get(),rgb.data(),w,0,h,TJPF_RGB,&encoded,&length);
    std::unique_ptr<unsigned char,decltype(&tj3Free)> bytes(encoded,tj3Free);
    CHECK(status==0 && length>2);
    constexpr unsigned char exif[]{
        0xff,0xe1,0,34,'E','x','i','f',0,0,
        'I','I',42,0,8,0,0,0,1,0,0x12,1,3,0,1,0,0,0,6,0,0,0,0,0,0,0
    };
    std::ofstream file(path,std::ios::binary);
    file.write(reinterpret_cast<const char*>(encoded),2);
    file.write(reinterpret_cast<const char*>(exif),sizeof(exif));
    file.write(reinterpret_cast<const char*>(encoded+2),length-2);
    file.close();
    CHECK(file);
}

void continuous(const fs::path& dir) {
    // Each frame has a different long edge so a stale frame cannot pass.
    constexpr int count=40;
    std::vector<PhotoPtr> photos;
    for(int i=0;i<count;++i){
        auto path=dir/std::format("frame-{:02}.jpg",i);
        writeJpeg(path,640+i*16);
        photos.push_back(inspect(path));
    }
    alpha::Browser b([]{});
    b.strip(6);
    b.append(std::move(photos));
    b.finishScan();
    b.scrollStrip(count);
    CHECK(b.first()==count-6 && b.index()==0);
    auto visit=[&](int position){
        b.select(position);
        CHECK(b.index()==position);
        CHECK(b.first()<=position && position<b.first()+b.slots());
        auto end=Clock::now()+5s;
        while(!b.visible().ready() && Clock::now()<end)std::this_thread::sleep_for(1ms);
        auto frame=b.visible().frame;
        CHECK(frame && frame->w==320 && frame->h==b.current()->meta.width);
        CHECK(b.view.pixelsW==frame->w && b.view.pixelsH==frame->h);
    };
    for(int i=1;i<count;++i)visit(i);
    for(int i=count-2;i>=0;--i)visit(i);
    CHECK(!b.select(-1) && !b.view.zoom);
    std::cout<<"PASS "<<passes<<" continuous navigation checks across "<<count<<" rotated JPEGs\n";
}
}

int main(int argc,char** argv)try{
    auto dir=fs::temp_directory_path()/std::format("alpha-jpeg-{}-{}",getpid(),Clock::now().time_since_epoch().count());
    CHECK(fs::create_directory(dir));
    if(argc==2 && std::string_view(argv[1])=="--continuous"){continuous(dir);return 0;}
    auto path=dir/"样片.JpEg";
    writeJpeg(path);
    auto photo=inspect(path);
    CHECK(!photo->meta.raw && photo->meta.orientation==6);
    CHECK(photo->meta.width==640 && photo->meta.height==320);
    auto full=decode(*photo,Quality::Full);
    CHECK(full->w==320 && full->h==640);
    const auto& px=full->pixels;
    CHECK(px[0]<5 && px[2]>250 && px[3]==255);
    CHECK(px[px.size()-4]>250 && px[px.size()-2]<5 && px.back()==255);
    auto thumb=decode(*photo,Quality::Thumb);
    CHECK(thumb->w==160 && thumb->h==320);
    CHECK(Input(path).version()==photo->file);
    std::ofstream(path,std::ios::binary)<<"truncated";
    rejected([&]{decode(*photo,Quality::Fast);});
    rejected([&]{inspect(path);});
    std::cout<<"PASS "<<passes<<" JPEG checks\n";
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
