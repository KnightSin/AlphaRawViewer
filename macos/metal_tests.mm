#include "renderer.hpp"
#include "../tests/check.hpp"

using namespace test;
#if defined(__arm64__)
static void checkCompletions(id<MTLDevice> device){
    auto queue=[device newCommandQueue];
    auto first=[queue commandBuffer];
    auto second=[queue commandBuffer];
    CHECK(first && second);
    auto scratch=[device newBufferWithLength:64 options:MTLResourceStorageModeShared];
    CHECK(scratch);
    for(id<MTLCommandBuffer> cmd in @[first,second]){
        auto blit=[cmd blitCommandEncoder];
        CHECK(blit);
        [blit fillBuffer:scratch range:NSMakeRange(0,64) value:7];
        [blit endEncoding];
    }
    auto readers=std::make_shared<std::atomic<unsigned>>(0);
    __block NSUInteger wakes=0;
    __block uint64_t version=0;
    __block BOOL mainThread=NO;
    {
        // Make both commands outstanding before committing either. Destruction
        // of the producer must be safe even before the driver sees the work.
        alpha::FrameCompletions signals;
        signals.setResume(^(uint64_t ticket){
            mainThread=[NSThread isMainThread];
            ++wakes;
            version=ticket;
        });
        signals.track(first,true,readers);
        CHECK(!signals.deferIfBusy(1));
        signals.track(second,true,readers);
        CHECK(signals.deferIfBusy(2) && signals.deferIfBusy(3));
        CHECK(readers->load()==2);
    }
    [first commit];[second commit];[second waitUntilCompleted];
    [first waitUntilCompleted];
    CHECK(first.status==MTLCommandBufferStatusCompleted && second.status==MTLCommandBufferStatusCompleted);
    CHECK(readers->load()==0);
    __block BOOL drained=NO;
    dispatch_async(dispatch_get_main_queue(),^{drained=YES;});
    auto timeout=[NSDate dateWithTimeIntervalSinceNow:3];
    while(!drained && [timeout timeIntervalSinceNow]>0)
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
    CHECK(drained && mainThread && wakes==1 && version==3);
    std::cout<<"PASS Metal completion after producer teardown, latest ticket once on main\n";
}
#endif

int main() {
    @autoreleasepool {
        auto device=MTLCreateSystemDefaultDevice();
        if(!device){std::cout<<"SKIP no Metal device on this host\n";return 77;}
        try {
            std::cout<<"Metal device: "<<device.name.UTF8String<<std::endl;
#if defined(__arm64__)
            checkCompletions(device);
#endif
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
            auto look=makeGrade(9,1,{},Brand::Nikon);
            CHECK(renderer.draw(frame,{2,2,4,4},target,nil,look));
            auto reference=look->sample({117/255.f,126/255.f,110/255.f});
            auto graded=pixel(4,4);
            CHECK(std::abs(graded[0]-reference.b*255)<=2 && std::abs(graded[1]-reference.g*255)<=2 &&
                  std::abs(graded[2]-reference.r*255)<=2 && graded[3]==255);
            CHECK(renderer.draw(frame,{2,2,4,4},target));
            CHECK(pixel(4,4)==std::array<uint8_t,4>{110,126,117,255});
            std::cout<<"PASS Metal graded pixel matches v3.2.0 cube, bypass restores original\n";
            // Change pixels on every submission, including consecutive
            // same-sized previews. An abandoned upload must never win.
            for(int i=0;i<18;++i){
                auto next=std::make_shared<Frame>();
                next->w=i%5?4:6;
                next->h=4;
                std::array<uint8_t,4> color{uint8_t(12*i),uint8_t(220-i),uint8_t(44+i),255};
                for(int j=0;j<next->w*next->h;++j)
                    next->pixels.insert(next->pixels.end(),color.begin(),color.end());
                renderer.stage(next);
                if(i==4)renderer.clear();
                if(i==7){
                    // A pending selection can be superseded, then requested
                    // again before the GPU resume reaches the main queue.
                    renderer.stage(next);
                    CHECK(renderer.draw(frame,{2,2,4,4},target));
                    CHECK(pixel(4,4)==std::array<uint8_t,4>{110,126,117,255});
                    renderer.stage(next);
                }
                if(i==9)renderer.trim();
                if(i==13)renderer.stage(frame);
                CHECK(renderer.draw(next,{0,0,8,8},target));
                CHECK(pixel(4,4)==color);
                CHECK(renderer.draw(next,{-2,0,10,8},target));
                CHECK(pixel(3,5)==color);
            }
            CHECK(renderer.draw(frame,{2,2,4,4},target));
            CHECK(pixel(4,4)==std::array<uint8_t,4>{110,126,117,255});
            std::cout<<"PASS preview replacement, restaging, redraw and texture trim\n";
            CHECK(renderer.draw({}, {},target));
            CHECK(pixel(2,2)==std::array<uint8_t,4>{14,11,9,255});
            std::cout<<"PASS Metal draw, clipping, channel order, zoom and clear\n";
        } catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
    }
    return 0;
}
