#include "backing.hpp"
#import <AppKit/AppKit.h>
#import <QuartzCore/CATransaction.h>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool ok,const char* text){
    if(!ok)throw std::runtime_error(text);
}
IOSurfaceRef surface(CALayer* layer){
    check(layer.contents && CFGetTypeID((__bridge CFTypeRef)layer.contents)==IOSurfaceGetTypeID(),"expected IOSurface");
    return (__bridge IOSurfaceRef)layer.contents;
}
void pixels(IOSurfaceRef s,size_t factor){
    check(IOSurfaceGetWidth(s)==23*factor && IOSurfaceGetHeight(s)==12*factor,"backing resolution");
    check(IOSurfaceGetPixelFormat(s)==0x42475241,"pixel format");
    check(IOSurfaceLock(s,kIOSurfaceLockReadOnly,nullptr)==0,"read lock");
    auto base=static_cast<const uint8_t*>(IOSurfaceGetBaseAddress(s));
    auto sample=[&](size_t x,size_t y){
        auto p=base+y*IOSurfaceGetBytesPerRow(s)+x*4;
        return (uint32_t(p[3])<<24)|(p[2]<<16)|(p[1]<<8)|p[0];
    };
    bool ok=sample(0,0)==0xffff0000 && sample(23*factor-1,4*factor-1)==0xffff0000 &&
            sample(0,4*factor)==0xff0000ff && sample(23*factor-1,12*factor-1)==0xff0000ff;
    IOSurfaceUnlock(s,kIOSurfaceLockReadOnly,nullptr);
    check(ok,"flipped, opaque points and correct row stride");
}
}
int main()try{
    @autoreleasepool {
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        ui::WindowBacking backing;
        auto layer=[CALayer layer];
        auto bounds=CGSizeMake(23,12);
        auto draw=^{
            auto c=NSGraphicsContext.currentContext.CGContext;
            CGContextSetRGBFillColor(c,0,0,1,1);
            CGContextFillRect(c,CGRectMake(0,0,23,12));
            CGContextSetRGBFillColor(c,1,0,0,1);
            CGContextFillRect(c,CGRectMake(0,0,23,4));
        };
        auto previous=NSGraphicsContext.currentContext;
        check(!backing.update(layer,CGSizeZero,1,draw),"empty size");
        check(!backing.update(layer,bounds,0,draw),"invalid scale");
        check(backing.update(layer,bounds,1,draw),"1x allocation");
        pixels(surface(layer),1);
        check(backing.update(layer,bounds,2,draw),"2x allocation");
        pixels(surface(layer),2);
        check(NSGraphicsContext.currentContext==previous,"restore drawing context");

        // Reserve every slot, exactly as a slow compositor can do. Even
        // a transaction that has not reached WindowServer must stay intact.
        std::array<IOSurfaceRef,3> busy{};
        for(size_t i=0;i<busy.size();++i){
            if(i)check(backing.update(layer,bounds,2,draw),"spare surface");
            busy[i]=surface(layer);
            for(size_t n=0;n<i;++n)check(busy[n]!=busy[i],"reused a busy surface");
            IOSurfaceIncrementUseCount(busy[i]);
        }
        check(backing.update(layer,bounds,2,draw),"fallback drawing");
        check(CFGetTypeID((__bridge CFTypeRef)layer.contents)==CGImageGetTypeID(),"bitmap fallback");
        for(auto s:busy){
            pixels(s,2);
            IOSurfaceDecrementUseCount(s);
        }
        check(backing.update(layer,bounds,2,draw),"reuse after compositor release");
        auto reused=surface(layer);
        check(reused==busy[0] || reused==busy[1] || reused==busy[2],"allocated an unbounded pool");
        check(backing.update(layer,bounds,2,draw) && surface(layer)!=reused,"overwrote front buffer");
        backing.clear();
        pixels(surface(layer),2);
        check(backing.update(layer,bounds,1,draw),"recover after memory pressure");
        pixels(surface(layer),1);
        [CATransaction commit];
        std::cout<<"PASS 1x/2x sRGB backing, orientation, busy buffers, image fallback, reuse and trim\n";
    }
    return 0;
}catch(const std::exception& e){
    std::cerr<<e.what()<<std::endl;
    return 1;
}
