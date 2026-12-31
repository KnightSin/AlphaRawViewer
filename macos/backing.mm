#include "backing.hpp"
#import <AppKit/AppKit.h>
#include <cmath>

namespace ui {
namespace {
IOSurfaceRef makeSurface(size_t w,size_t h){
    NSDictionary* attrs=@{
        (__bridge NSString*)kIOSurfaceWidth:@(w),
        (__bridge NSString*)kIOSurfaceHeight:@(h),
        (__bridge NSString*)kIOSurfacePixelFormat:@(0x42475241), // BGRA
        (__bridge NSString*)kIOSurfaceBytesPerElement:@4,
        (__bridge NSString*)kIOSurfaceBytesPerRow:@(IOSurfaceAlignProperty(kIOSurfaceBytesPerRow,4*w))};
    auto surface=IOSurfaceCreate((__bridge CFDictionaryRef)attrs);
    if(surface)IOSurfaceSetValue(surface,kIOSurfaceColorSpace,kCGColorSpaceSRGB);
    return surface;
}

CGContextRef bitmap(size_t w,size_t h,IOSurfaceRef surface){
    auto data=surface?IOSurfaceGetBaseAddress(surface):nullptr;
    if(surface && !data)return nullptr;
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto info=CGBitmapInfo(kCGImageAlphaPremultipliedFirst)|CGBitmapInfo(kCGBitmapByteOrder32Little);
    auto result=CGBitmapContextCreate(data,w,h,8,surface?IOSurfaceGetBytesPerRow(surface):0,space,info);
    CGColorSpaceRelease(space);
    return result;
}
}

void WindowBacking::clear(){
    for(auto& s:buffers_)if(s){CFRelease(s);s=nullptr;}
    next_=0;
}

IOSurfaceRef WindowBacking::acquire(size_t w,size_t h,id visible){
    for(auto s:buffers_)if(s && (IOSurfaceGetWidth(s)!=w || IOSurfaceGetHeight(s)!=h)){
        clear();
        break;
    }
    for(size_t i=0;i<buffers_.size();++i){
        auto& s=buffers_[next_];
        next_=(next_+1)%buffers_.size();
        // A new transaction can still reference the last front buffer even
        // before WindowServer increments its use count.
        if(s && ((__bridge id)s==visible || IOSurfaceIsInUse(s)))continue;
        if(!s)s=makeSurface(w,h);
        if(!s)break;
        if(IOSurfaceLock(s,kIOSurfaceLockAvoidSync,nullptr)==0)return s;
    }
    return nullptr;
}

bool WindowBacking::update(CALayer* layer,CGSize points,CGFloat scale,void (^paint)()){
    if(!layer || !paint || !(points.width>0 && points.height>0 && scale>0))return false;
    auto width=std::ceil(points.width*scale),height=std::ceil(points.height*scale);
    if(!(width>0 && height>0 && width<=INT32_MAX && height<=INT32_MAX))return false;
    auto w=size_t(width),h=size_t(height);
    auto surface=acquire(w,h,layer.contents);
    auto ctx=bitmap(w,h,surface);
    if(!ctx && surface){
        IOSurfaceUnlock(surface,0,nullptr);
        surface=nullptr;
        ctx=bitmap(w,h,nullptr);
    }
    if(!ctx)return false;
    // Match the flipped, point-based NSView. This includes text, clipping,
    // focus indicators and images produced by the shared drawing code.
    CGContextTranslateCTM(ctx,0,height);
    CGContextScaleCTM(ctx,width/points.width,-height/points.height);
    CGImageRef copy=nullptr;
    [NSGraphicsContext saveGraphicsState];
    @try {
        NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithCGContext:ctx flipped:YES];
        paint();
        // If every surface is busy, publish a one-off image instead of
        // waiting for the compositor or overwriting an in-flight frame.
        if(!surface)copy=CGBitmapContextCreateImage(ctx);
    } @finally {
        [NSGraphicsContext restoreGraphicsState];
        CGContextRelease(ctx);
        if(surface)IOSurfaceUnlock(surface,0,nullptr);
    }
    if(!surface && !copy)return false;
    layer.contents=surface?(__bridge id)surface:(__bridge id)copy;
    if(copy)CGImageRelease(copy);
    return true;
}
}
