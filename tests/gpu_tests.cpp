#include "graphics_fixture.hpp"
#include <iostream>
#include <random>
using namespace c2;
namespace {
#define VERIFY(test) do { if(!(test)) throw Problem(std::format("line {}: {}",__LINE__,#test)); } while(false)
void check(bool software) {
    Graphics g(nullptr,513,401,96,software);
    std::cout<<"D3D11 "<<utf8(g.deviceName())<<" "<<utf8(g.diagnostics())<<" · "<<g.budget()/MiB<<" MiB"<<std::endl;
    Frame f; f.w=513; f.h=401;
    std::mt19937 gen(109);
    for(int i=0;i<f.w*f.h;i++) {
        f.pixels.push_back(uint8_t(gen()));f.pixels.push_back(uint8_t(gen()));f.pixels.push_back(uint8_t(gen()));f.pixels.push_back(255);
    }
    g.clear(); g.image(f,g.bounds(),g.bounds());
    auto read=g.readback();
    for(size_t i=0;i<read->size();i+=4)
        VERIFY(!memcmp(read->pixels.data()+i,f.pixels.data()+i,3));
    uint64_t id=1;
    for(const auto& region:{Box{},Box{.1f,.5f,.47f,.45f},Box{.95f,.94f,1,1},Box{0,0,.001f,.001f}}) {
        for(int step:{1,3}) {
            auto reference=analyzeCPU(f,region,{},step);
            VERIFY(g.requestHistogram(f,region,{},id,step));
            auto result=g.collect(id++,true);
            VERIFY(result && reference.count==result->count);
            VERIFY(reference.bins==result->bins);
            VERIFY(reference.black==result->black && reference.white==result->white);
            VERIFY(std::abs(reference.means[3]-result->means[3])<.01);
        }
    }
    for(auto brand:{Brand::Sony,Brand::Nikon,Brand::Canon,Brand::Fujifilm,Brand::Panasonic,
                    Brand::Ricoh,Brand::Leica,Brand::Generic})for(int look=0;look<=10;++look) {
        auto grade=makeGrade(look,look%5,{},brand);
        g.clear();g.image(f,g.bounds(),g.bounds(),grade);
        auto rendered=g.readback();
        auto reference=analyzeCPU(*rendered);
        VERIFY(g.requestHistogram(f,{},grade,id,1));
        auto result=g.collect(id++,true);
        VERIFY(result && result->count==reference.count);
        for(size_t i=0;i<4;++i) {
            if(std::abs(reference.means[i]-result->means[i])>=.05)
                std::cout<<"look "<<look<<" channel "<<i<<" render "<<reference.means[i]<<" gpu "<<result->means[i]<<std::endl;
            VERIFY(std::abs(reference.means[i]-result->means[i])<.05);
        }
    }
    VERIFY(g.requestHistogram(f,{}, {},id,1));
    VERIFY(!g.collect(id+1,true));
    g.resize(1280,720,144);
    g.clear();g.begin();
    g.fill({1,2,40,40},0xff0000);g.thumb(f,{100,100,120,90});
    g.text(L"α7C II · 选片测试",{300,200,180,40},13,0xffffff);
    g.end();
    auto ui=g.readback();VERIFY(ui->pixels.at((15*1280+15)*4+2)==255);
    // Idle eviction must keep the hot comparison textures, and an evicted
    // serial must be safe to upload again on both hardware and WARP.
    std::array<Frame,6> photos;
    auto before=g.gpuBytes();
    for(auto& photo:photos){
        photo.w=f.w;photo.h=f.h;photo.quality=Quality::Full;photo.pixels=f.pixels;
        g.image(photo,g.bounds(),g.bounds());
    }
    g.image(photos.front(),g.bounds(),g.bounds());
    while(g.trimIdle()){}
    auto hot=g.gpuBytes();
    VERIFY(hot==before+3*(f.size()*4/3));
    g.image(photos.front(),g.bounds(),g.bounds());
    g.image(photos.back(),g.bounds(),g.bounds());
    VERIFY(g.gpuBytes()==hot);
    g.image(photos[1],g.bounds(),g.bounds());
    VERIFY(g.gpuBytes()==hot+f.size()*4/3);
    // Force replacement even on a large adapter. GPU completion must see
    // the new pixels at full size and in the smaller mip levels.
    Frame a,b;
    a.w=b.w=f.w;a.h=b.h=f.h;a.pixels=f.pixels;b.pixels=f.pixels;
    for(size_t i=0;i<b.size();i+=4){
        b.pixels[i]=25;b.pixels[i+1]=99;b.pixels[i+2]=211;
    }
    g.resize(128,100,96);g.clear();
    GraphicsFixture::limit(g,a.size()*4/3);
    g.image(a,g.bounds(),g.bounds());
    auto slot=GraphicsFixture::view(g,a);
    g.image(b,g.bounds(),g.bounds());
    VERIFY(g.gpuBytes()==a.size()*4/3 && GraphicsFixture::view(g,b)==slot);
    auto smaller=g.readback();
    for(size_t i=0;i<smaller->size();i+=4)VERIFY(!memcmp(smaller->pixels.data()+i,b.pixels.data(),3));
    VERIFY(g.requestHistogram(b,{}, {},++id,1));
    auto h=g.collect(id,true);
    VERIFY(h && h->bins==analyzeCPU(b).bins);
    Frame portrait;
    portrait.w=b.h;portrait.h=b.w;portrait.pixels=f.pixels;
    g.image(portrait,g.bounds(),g.bounds());
    VERIFY(GraphicsFixture::view(g,portrait)!=slot);
    // Warm with uploadMissing=false must refresh already-cached textures even
    // when they reach limit_/4, without allocating missing frames.
    auto makeFrame=[](int w,int h){
        auto frame=std::make_shared<Frame>();
        frame->w=w;frame->h=h;frame->quality=Quality::Full;
        frame->pixels.assign(size_t(w)*h*4,180);
        return frame;
    };
    auto large=makeFrame(64,64);
    std::array<FramePtr,3> smallFrames{makeFrame(16,16),makeFrame(16,16),makeFrame(16,16)};
    auto missingLarge=makeFrame(64,64),missingSmall=makeFrame(16,16);
    GraphicsFixture::limit(g,large->size()*4);
    g.image(*large,g.bounds(),g.bounds());
    auto largeView=GraphicsFixture::view(g,*large);
    for(const auto& s:smallFrames)g.image(*s,g.bounds(),g.bounds());
    VERIFY(GraphicsFixture::cached(g,*large) && GraphicsFixture::cached(g,*smallFrames[0]));
    g.warm(large,false);
    // Grid reclamation keeps thumbnails while discarding cold full-size images.
    g.begin();
    for(int i=0;i<260;++i){
        auto thumb=makeFrame(16,16);
        thumb->quality=Quality::Thumb;
        g.thumb(*thumb,{0,0,16,16});
    }
    g.end();
    const auto thumbCount=GraphicsFixture::thumbs(g);
    VERIFY(thumbCount>=260);
    while(g.trimIdle(true)){}
    VERIFY(GraphicsFixture::thumbs(g)==thumbCount);
    GraphicsFixture::verifyState(g);
    auto keptBytes=large->size()*4/3+2*(smallFrames[0]->size()*4/3);
    VERIFY(GraphicsFixture::cached(g,*large) && GraphicsFixture::view(g,*large)==largeView);
    VERIFY(!GraphicsFixture::cached(g,*smallFrames[0]) && GraphicsFixture::cached(g,*smallFrames[1]) && GraphicsFixture::cached(g,*smallFrames[2]));
    VERIFY(g.gpuBytes()==keptBytes);
    while(g.trimIdle()){}
    VERIFY(GraphicsFixture::thumbs(g)==256 && GraphicsFixture::cached(g,*large));
    GraphicsFixture::verifyState(g);
    g.warm(missingSmall,false);
    g.warm(missingLarge,false);
    g.warm(missingLarge,true);
    VERIFY(!GraphicsFixture::cached(g,*missingSmall) && !GraphicsFixture::cached(g,*missingLarge));
    VERIFY(g.gpuBytes()==keptBytes);
    g.warm(missingSmall,true);
    VERIFY(GraphicsFixture::cached(g,*missingSmall) && g.gpuBytes()==keptBytes+missingSmall->size()*4/3);
    GraphicsFixture::verifyState(g);
    std::cout<<"PASS 1:1 render, GPU histogram/ROI vs CPU, LUT x 88, DPI, stale results"<<std::endl;
}
}
int main() {
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    try {check(false);check(true);CoUninitialize();return 0;}
    catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<std::endl;return 1;}
}
