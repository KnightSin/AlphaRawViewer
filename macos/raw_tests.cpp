#include "../tests/check.hpp"
#include <CommonCrypto/CommonDigest.h>

using namespace test;
namespace {
std::string digest(const Frame& frame) {
    uint8_t result[CC_SHA256_DIGEST_LENGTH]{};
    CC_SHA256(frame.pixels.data(),CC_LONG(frame.size()),result);
    std::string hex;
    for(auto byte:result)hex+=std::format("{:02x}",byte);
    return hex;
}
void validate(const Photo& photo,Quality quality,int width,int height,std::string_view expected,
              std::array<double,3> windowsBgr={}) {
    auto frame=decode(photo,quality);
    CHECK(frame && frame->quality==quality && !frame->reducedRaw);
    CHECK(frame->w==width && frame->h==height && frame->size()==size_t(width)*height*4);
    auto hash=digest(*frame);
    std::cout<<width<<"x"<<height<<" SHA256 "<<hash<<std::endl;
    // Full demosaicing may round differently on ARM. Check embedded JPEGs byte for byte.
    if(quality!=Quality::Develop)CHECK(hash==expected);
    std::array<uint64_t,3> sums{};
    uint8_t lo=255,hi=0;
    for(size_t i=0;i<frame->size();i+=4){
        if(frame->pixels[i+3]!=255)throw Problem("Unexpected alpha");
        for(size_t c=0;c<3;++c)sums[c]+=frame->pixels[i+c];
        lo=std::min(lo,frame->pixels[i+1]);
        hi=std::max(hi,frame->pixels[i+1]);
    }
    CHECK(hi-lo>64);
    if(quality==Quality::Develop){
        std::cout<<"Windows full-frame SHA256 match: "<<(hash==expected?"yes":"no")<<std::endl;
        // Mean in 8-bit channel levels, measured on Windows v3.2.0. This test
        // catches color drift but does not imply per-pixel equivalence.
        for(size_t c=0;c<3;++c){
            double mean=double(sums[c])/(width*height);
            std::cout<<std::format("Mean {} {:.7f}, delta {:+.7f}","BGR"[c],mean,mean-windowsBgr[c])<<std::endl;
            CHECK(std::abs(mean-windowsBgr[c])<0.01);
        }
    }
}
} // namespace

int main(int argc,char** argv)try{
    CHECK(argc==2);
    auto photo=inspect(argv[1]);
    auto& m=photo->meta;
    std::cout<<utf8(m.make)<<" "<<utf8(m.model)<<std::endl;
    CHECK(m.raw && !m.rawPreviewOnly && m.orientation==1);
    CHECK(inspect(argv[1],true)->file==photo->file);
    // Reference hashes from docs/benchmarks/brand-pixels-3.0.0.txt.
    if(photo->path.filename()=="iss030e122639.NEF"){
        CHECK(m.brand()==Brand::Nikon && m.model==L"D3S" && m.width==4256 && m.height==2832);
        validate(*photo,Quality::Thumb,285,188,"383c9b68d3ebfc56aa6c581a27ad079a19553ad11b8f2524ddf80fd6d402104a");
        validate(*photo,Quality::Fast,2128,1416,"b54f5cda67f514901bf6f12bc3f5f8c02e070fc1eb5af32dca879e8db8f413db");
        validate(*photo,Quality::Develop,m.width,m.height,"e29f956db356bcd906c0b94dd6dc85760bc6feee569aea07c0abcb2a2fa398c1",
                 {79.9980964,77.2685932,84.7868797});
    }else{
        CHECK(photo->path.filename()=="IMG_0483_craw.CR3");
        CHECK(m.brand()==Brand::Canon && m.model==L"EOS M50" && m.width==6000 && m.height==4000);
        validate(*photo,Quality::Thumb,405,270,"ecaeb1d0d2f55263a3cdd66a7ee88313d5f427f12eec48ad4057a6c3ea7ba04f");
        validate(*photo,Quality::Fast,1620,1080,"f6392b94ca857a6a17163bf1f280e7e4cd43ab4783419fb0f2b6f0cbc6dfeb61");
        validate(*photo,Quality::Develop,m.width,m.height,"33e78a7a4ad2104a728e24de155d55e902dc04c22b4ff1f7c3c7f615141e5648",
                 {170.0244129,141.3895016,124.1874447});
    }
    CHECK(Input(photo->path).version()==photo->file);
    rejected([&]{decode(*photo,Quality::Fast,[]{return true;});});
    std::cout<<"PASS "<<passes<<" RAW checks\n";
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
