#pragma once
#include "fixtures.hpp"
#include <turbojpeg.h>

namespace test {
// Known-size pixels let the lifetime test check the exact bytes left after
// eviction. Generating the inputs also keeps the repeated test small.
inline void cacheJpeg(const fs::path& file,int seed=0){
    constexpr int w=192,h=128;
    Bytes rgb(w*h*3);
    for(size_t i=0;i<rgb.size();i++)rgb[i]=uint8_t(i/3+seed);
    std::unique_ptr<void,decltype(&tj3Destroy)> codec(tj3Init(TJINIT_COMPRESS),tj3Destroy);
    CHECK(codec);
    CHECK(!tj3Set(codec.get(),TJPARAM_SUBSAMP,TJSAMP_444));
    CHECK(!tj3Set(codec.get(),TJPARAM_QUALITY,90));
    unsigned char* data=nullptr;
    size_t size=0;
    auto error=tj3Compress8(codec.get(),rgb.data(),w,0,h,TJPF_RGB,&data,&size);
    std::unique_ptr<unsigned char,decltype(&tj3Free)> compressed(data,tj3Free);
    CHECK(!error && compressed && size);
    std::ofstream stream(file,std::ios::binary);
    stream.write(reinterpret_cast<const char*>(compressed.get()),std::streamsize(size));
    stream.close();
    CHECK(stream.good());
}
}
