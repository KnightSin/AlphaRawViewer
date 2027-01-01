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
    auto progress=[device newSharedEvent];
    __block NSUInteger wakes=0;
    __block uint64_t version=0;
    __block BOOL mainThread=NO;
    {
        // Make both commands outstanding before committing either. Destruction
        // of the producer must be safe even before the driver sees the work.
        alpha::FrameCompletions signals;
        signals.useProgress(progress);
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
    if(progress)CHECK(progress.signaledValue==2);
    __block BOOL drained=NO;
    dispatch_async(dispatch_get_main_queue(),^{drained=YES;});
    auto timeout=[NSDate dateWithTimeIntervalSinceNow:3];
    while(!drained && [timeout timeIntervalSinceNow]>0)
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
    CHECK(drained && mainThread && wakes==1 && version==3);
    std::cout<<"PASS Metal completion after producer teardown, latest ticket once on main\n";
    alpha::FrameCompletions live;
    live.setResume(^(uint64_t){++wakes;});
    auto third=[queue commandBuffer];
    auto encoder=[third blitCommandEncoder];
    CHECK(third && encoder);
    [encoder fillBuffer:scratch range:NSMakeRange(0,64) value:9];
    [encoder endEncoding];
    const alpha::PreviewStamp stamp{71,0,320,240,0,0,320,240};
    live.track(third,true,readers);
    CHECK(!live.idle() && !live.takeDuplicate(stamp,stamp));
    [third commit];
    [third waitUntilCompleted];
    CHECK(third.status==MTLCommandBufferStatusCompleted && live.idle() && readers->load()==0);
    auto moved=stamp;
    ++moved.x;
    CHECK(!live.takeDuplicate(stamp,moved) && live.takeDuplicate(stamp,stamp));
    CHECK(!live.takeDuplicate(stamp,stamp) && wakes==1);
    std::cout<<"PASS Metal success permits one unchanged preview repeat without a wake\n";
    auto single=[queue commandBuffer];
    auto fillOne=[single blitCommandEncoder];
    CHECK(single && fillOne);
    [fillOne fillBuffer:scratch range:NSMakeRange(0,64) value:13];
    [fillOne endEncoding];
    __block uint64_t followed=0;
    __block NSUInteger deliveries=0;
    {
        alpha::FrameCompletions optional;
        optional.setResume(^(uint64_t ticket){
            mainThread=[NSThread isMainThread];
            ++deliveries;
            followed=ticket;
        });
        CHECK(!optional.followIfBusy(20));
        optional.track(single,true,readers);
        CHECK(optional.followIfBusy(20) && optional.followIfBusy(21));
        CHECK(!optional.deferIfBusy(21) && readers->load()==1);
    }
    [single commit];[single waitUntilCompleted];
    timeout=[NSDate dateWithTimeIntervalSinceNow:3];
    drained=NO;
    dispatch_async(dispatch_get_main_queue(),^{drained=YES;});
    while(!drained && [timeout timeIntervalSinceNow]>0)
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
    CHECK(drained && mainThread && deliveries==1 && followed==21);
    CHECK(single.status==MTLCommandBufferStatusCompleted && readers->load()==0);
    std::cout<<"PASS Metal single completion resumes dirty layer after teardown\n";
    if(!progress){
        std::cout<<"PASS Metal completion fallback without shared events\n";
        return;
    }
    // Drive an isolated listener before the two test commands can invoke
    // their CPU callbacks. A signal must never release either reader.
    auto gate=[device newSharedEvent];
    CHECK(gate);
    alpha::FrameCompletions pair;
    pair.useProgress(gate);
    pair.setResume(^(uint64_t ticket){
        mainThread=[NSThread isMainThread];
        ++wakes;
        version=ticket;
    });
    auto a=[queue commandBuffer];
    auto b=[queue commandBuffer];
    CHECK(a && b);
    for(id<MTLCommandBuffer> cmd in @[a,b]){
        auto fill=[cmd blitCommandEncoder];
        CHECK(fill);
        [fill fillBuffer:scratch range:NSMakeRange(0,64) value:11];
        [fill endEncoding];
        pair.track(cmd,true,readers);
    }
    CHECK(pair.deferIfBusy(5) && pair.deferIfBusy(6));
    // One pass reached its signal. The second pass has no signal yet.
    gate.signaledValue=1;
    timeout=[NSDate dateWithTimeIntervalSinceNow:3];
    while(wakes==1 && [timeout timeIntervalSinceNow]>0)
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
    CHECK(mainThread && wakes==2 && version==6 && readers->load()==2 && !pair.idle());
    CHECK(!pair.deferIfBusy(6));
    [a commit];[b commit];[b waitUntilCompleted];[a waitUntilCompleted];
    CHECK(a.status==MTLCommandBufferStatusCompleted && b.status==MTLCommandBufferStatusCompleted);
    drained=NO;
    dispatch_async(dispatch_get_main_queue(),^{drained=YES;});
    timeout=[NSDate dateWithTimeIntervalSinceNow:3];
    while(!drained && [timeout timeIntervalSinceNow]>0)
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
    CHECK(drained && pair.idle() && wakes==2 && readers->load()==0 && gate.signaledValue==2);
    std::cout<<"PASS preceding GPU signal resumes a full pair with both readers retained\n";
    // A lone submission later in the burst must carry a signal too.
    // Build a fresh pair after draining the first two completions.
    auto fillCommand=^id<MTLCommandBuffer>{
        auto cmd=[queue commandBuffer];
        auto blit=[cmd blitCommandEncoder];
        CHECK(cmd && blit);
        [blit fillBuffer:scratch range:NSMakeRange(0,64) value:17];
        [blit endEncoding];
        return cmd;
    };
    auto later=fillCommand();
    pair.track(later,true,readers);
    [later commit];[later waitUntilCompleted];
    CHECK(later.status==MTLCommandBufferStatusCompleted && gate.signaledValue==3 &&
          pair.idle() && !readers->load());
    auto front=fillCommand();
    auto back=fillCommand();
    pair.track(front,true,readers);
    pair.track(back,true,readers);
    // The already completed third signal must not unlock the new pair.
    CHECK(pair.deferIfBusy(8));
    gate.signaledValue=4;
    // Do not service the main queue in between. A new draw should take
    // the slot immediately, making the queued notification obsolete.
    CHECK(!pair.deferIfBusy(9) && !pair.idle() && readers->load()==2);
    CHECK(!pair.deferIfBusy(9) && wakes==2);
    [front commit];[back commit];[back waitUntilCompleted];[front waitUntilCompleted];
    drained=NO;
    dispatch_async(dispatch_get_main_queue(),^{drained=YES;});
    timeout=[NSDate dateWithTimeIntervalSinceNow:3];
    while(!drained && [timeout timeIntervalSinceNow]>0)
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
    CHECK(drained && gate.signaledValue==5 && pair.idle() && readers->load()==0 && wakes==2);
    CHECK(front.status==MTLCommandBufferStatusCompleted && back.status==MTLCommandBufferStatusCompleted);
    std::cout<<"PASS previous progress consumed inline before an armed listener without double delivery\n";
    // The previous signal cannot cross an unmarked steady frame. Force
    // a new pair before committing either member, and verify that even
    // the first member completing does not fabricate a GPU event.
    auto ordinary=fillCommand();
    pair.track(ordinary,true,readers,false);
    [ordinary commit];[ordinary waitUntilCompleted];
    CHECK(ordinary.status==MTLCommandBufferStatusCompleted && pair.idle() &&
          gate.signaledValue==5 && !readers->load());
    auto solo=fillCommand();
    auto overlap=fillCommand();
    pair.track(solo,true,readers,false);
    pair.track(overlap,true,readers,false);
    CHECK(pair.deferIfBusy(10) && readers->load()==2);
    [solo commit];[solo waitUntilCompleted];
    CHECK(solo.status==MTLCommandBufferStatusCompleted && gate.signaledValue==5 &&
          readers->load()==1 && !pair.idle());
    [overlap commit];[overlap waitUntilCompleted];
    CHECK(overlap.status==MTLCommandBufferStatusCompleted && gate.signaledValue==8);
    drained=NO;
    dispatch_async(dispatch_get_main_queue(),^{drained=YES;});
    timeout=[NSDate dateWithTimeIntervalSinceNow:3];
    while(!drained && [timeout timeIntervalSinceNow]>0)
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
    CHECK(drained && mainThread && version==10 && wakes==3 && pair.idle() && !readers->load());
    std::cout<<"PASS steady single skips the event, next overlap signals without stale credit\n";
    std::cout<<"PASS Metal GPU signal, main-thread listener and delayed completion ownership\n";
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
#if defined(__arm64__)
            // Compare every output byte against the same pixels with a
            // complete chain. Force both an active and a staged texture to
            // grow without changing the preview's identity.
            auto fast=std::make_shared<Frame>();
            auto full=std::make_shared<Frame>();
            fast->w=full->w=179;
            fast->h=full->h=131;
            full->quality=Quality::Full;
            for(int y=0;y<fast->h;++y)for(int x=0;x<fast->w;++x)
                fast->pixels.insert(fast->pixels.end(),{uint8_t(91*x+17*y),uint8_t(x*3+y*11),
                    uint8_t((x/13+y/9)%2?255:0),255});
            full->pixels=fast->pixels;
            alpha::Renderer fullChain(device);
            auto capture=[&](alpha::Renderer& r,const FramePtr& p,Box rect,const CubePtr& grade){
                CHECK(r.draw(p,rect,target,nil,grade));
                std::array<uint8_t,8*8*4> rgba{};
                [target getBytes:rgba.data() bytesPerRow:8*4
                     fromRegion:MTLRegionMake2D(0,0,8,8) mipmapLevel:0];
                return rgba;
            };
            auto match=[&](Box rect,const CubePtr& grade={}){
                auto expected=capture(fullChain,full,rect,grade);
                CHECK(capture(renderer,fast,rect,grade)==expected);
            };
            Box normal{-8,-6,24,18},small{1,1,5,4};
            renderer.clear();
            renderer.stage(fast,normal);
            match(normal);
            match({-13.25f,-7.5f,31.5f,22.75f},look);
            match(small);
            match(normal);
            renderer.clear();
            renderer.stage(fast,normal);
            match(small);
            auto dot=std::make_shared<Frame>();
            dot->w=dot->h=1;
            dot->pixels={13,17,117,255};
            CHECK(renderer.draw(dot,{0,0,8,8},target));
            CHECK(pixel(1,5)==std::array<uint8_t,4>{13,17,117,255});
            std::cout<<"PASS Metal reduced mip chain matches full pixels, grading, resize and staged replacement\n";
#endif
            CHECK(renderer.draw({}, {},target));
            CHECK(pixel(2,2)==std::array<uint8_t,4>{14,11,9,255});
            std::cout<<"PASS Metal draw, clipping, channel order, zoom and clear\n";
        } catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
    }
    return 0;
}
