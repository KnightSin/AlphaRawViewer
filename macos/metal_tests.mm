#include "renderer.hpp"
#include "../tests/check.hpp"

using namespace test;
int main() {
    @autoreleasepool {
        auto device=MTLCreateSystemDefaultDevice();
        if(!device){std::cout<<"SKIP no Metal device on this host\n";return 77;}
        try {
            std::cout<<"Metal device: "<<device.name.UTF8String<<std::endl;
            alpha::Renderer renderer(device);
            auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                         width:8 height:8 mipmapped:NO];
            desc.storageMode=[device supportsFamily:MTLGPUFamilyApple1]?MTLStorageModeShared:MTLStorageModeManaged;
            desc.usage=MTLTextureUsageRenderTarget;
            auto target=[device newTextureWithDescriptor:desc];
            CHECK(target);
            auto frame=std::make_shared<Frame>();
            frame->w=frame->h=4;
            for(int y=0;y<4;++y)for(int x=0;x<4;++x)
                frame->pixels.insert(frame->pixels.end(),{uint8_t(x*55),uint8_t(y*63),uint8_t(117),255});
            auto pixel=[&](int x,int y){
                std::array<uint8_t,4> p{};
                [target getBytes:p.data() bytesPerRow:4 fromRegion:MTLRegionMake2D(x,y,1,1) mipmapLevel:0];
                return p;
            };
            CHECK(renderer.draw(frame,{2,2,4,4},target));
            CHECK(pixel(0,0)==std::array<uint8_t,4>{14,11,9,255});
            CHECK(pixel(2,2)==std::array<uint8_t,4>{0,0,117,255});
            CHECK(pixel(5,5)==std::array<uint8_t,4>{165,189,117,255});
            CHECK(renderer.draw(frame,{-4,-4,12,12},target));
            CHECK(pixel(0,0)==std::array<uint8_t,4>{55,63,117,255});
            CHECK(renderer.draw({}, {},target));
            CHECK(pixel(2,2)==std::array<uint8_t,4>{14,11,9,255});
            std::cout<<"PASS Metal draw, clipping, channel order, zoom and clear\n";
        } catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
    }
    return 0;
}
