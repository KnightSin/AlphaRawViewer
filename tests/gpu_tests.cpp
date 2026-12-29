#include "graphics.hpp"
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
    std::cout<<"PASS 1:1 render, GPU histogram/ROI vs CPU, LUT x 88, DPI, stale results"<<std::endl;
}
}
int main() {
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    try {check(false);check(true);CoUninitialize();return 0;}
    catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<std::endl;return 1;}
}
