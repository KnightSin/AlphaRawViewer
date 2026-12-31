#include "renderer.hpp"
#include "perf/trace.hpp"
#ifdef ALPHA_TRACE
#import <QuartzCore/CABase.h>
#endif
using namespace c2;
namespace alpha {
namespace {
constexpr char shader[]=R"metal(
#include <metal_stdlib>
using namespace metal;
struct Varying { float4 position [[position]]; float2 uv; };
vertex Varying photoVertex(uint i [[vertex_id]],constant float4& rect [[buffer(0)]]) {
    float2 uv=float2(i&1,i>>1);
    float2 point=rect.xy+uv*rect.zw;
    return {float4(point.x*2-1,1-point.y*2,0,1),uv};
}
fragment float4 photoPixel(Varying in [[stage_in]],texture2d<float> image [[texture(0)]]) {
    constexpr sampler linearSampler(coord::normalized,address::clamp_to_edge,
                                    filter::linear,mip_filter::linear);
    return float4(image.sample(linearSampler,in.uv).rgb,1);
}
fragment float4 gradePixel(Varying in [[stage_in]],texture2d<float> image [[texture(0)]],
                           texture3d<float> table [[texture(1)]]) {
    constexpr sampler preview(coord::normalized,address::clamp_to_edge,filter::linear,mip_filter::linear);
    constexpr sampler linear(coord::normalized,address::clamp_to_edge,filter::linear);
    float3 rgb=saturate(image.sample(preview,in.uv).rgb);
    float n=table.get_width();
    return float4(table.sample(linear,(rgb*(n-1)+.5)/n).rgb,1);
}
)metal";
void require(id object,NSError* error) {
    if(!object)throw Problem(error?error.localizedDescription.UTF8String:"无法初始化 Metal");
}
}
Renderer::Renderer(id<MTLDevice> device):device_(device),queue_([device newCommandQueue]) {
    require(queue_,nil);
    NSError* err=nil;
    auto library=[device newLibraryWithSource:[NSString stringWithUTF8String:shader] options:nil error:&err];
    require(library,err);
    library_=library;
    auto desc=[MTLRenderPipelineDescriptor new];
    desc.vertexFunction=[library newFunctionWithName:@"photoVertex"];
    desc.fragmentFunction=[library newFunctionWithName:@"photoPixel"];
    desc.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    pipeline_=[device newRenderPipelineStateWithDescriptor:desc error:&err];
    require(pipeline_,err);
#ifdef ALPHA_TRACE
    auto mode=probe::experiment;
    if(mode.starts_with("full-"))mode="full";
    if(mode=="empty"){
        [[queue_ commandBuffer] commit];
        return;
    }
    if(mode=="clear" || mode=="blit" || mode=="picture" || mode=="full"){
        auto command=[queue_ commandBuffer];
        auto make=[&](bool source,bool mip){
            auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                width:(source?64:16) height:(source?64:16) mipmapped:mip];
            d.storageMode=source?MTLStorageModeShared:MTLStorageModePrivate;
            d.usage=source?MTLTextureUsageShaderRead:MTLTextureUsageRenderTarget;
            return [device newTextureWithDescriptor:d];
        };
        bool blit=mode=="blit" || mode=="full";
        auto input=make(true,blit);
        auto output=make(false,false);
        std::array<uint32_t,64*64> zeros{};
        [input replaceRegion:MTLRegionMake2D(0,0,64,64) mipmapLevel:0 withBytes:zeros.data() bytesPerRow:64*4];
        if(blit){
            auto pass=[command blitCommandEncoder];
            [pass generateMipmapsForTexture:input];
            [pass endEncoding];
        }
        if(mode!="blit"){
            auto p=[MTLRenderPassDescriptor renderPassDescriptor];
            auto a=p.colorAttachments[0];a.texture=output;
            a.loadAction=MTLLoadActionClear;a.storeAction=MTLStoreActionStore;
            auto pass=[command renderCommandEncoderWithDescriptor:p];
            if(mode!="clear"){
                float bounds[]={0,0,1,1};
                [pass setRenderPipelineState:pipeline_];
                [pass setVertexBytes:bounds length:sizeof(bounds) atIndex:0];
                [pass setFragmentTexture:input atIndex:0];
                [pass drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
            [pass endEncoding];
        }
        auto start=c2::Clock::now();
        [command addCompletedHandler:^(id<MTLCommandBuffer> c){
            probe::primerGPU=1000.*(c.GPUEndTime-c.GPUStartTime);
            probe::primerFinished=probe::duration(start,c2::Clock::now());
        }];
        [command commit];
    }
#endif
}

bool Renderer::uploadGrade(const Cube& cube){
    if(!gradePipeline_){
        auto shader=[MTLRenderPipelineDescriptor new];
        shader.vertexFunction=[library_ newFunctionWithName:@"photoVertex"];
        shader.fragmentFunction=[library_ newFunctionWithName:@"gradePixel"];
        shader.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
        NSError* error=nil;
        gradePipeline_=[device_ newRenderPipelineStateWithDescriptor:shader error:&error];
        if(!gradePipeline_)return false;
    }
    if(gradeSerial_==cube.serial)return true;
    // A filterable 16-bit normalized texture works on both Intel and Apple
    // GPUs. Red is the innermost axis, matching the release C++ LUT builder.
    auto desc=[MTLTextureDescriptor new];
    desc.textureType=MTLTextureType3D;
    desc.width=desc.height=desc.depth=cube.size;
    desc.pixelFormat=MTLPixelFormatRGBA16Unorm;
    desc.storageMode=[device_ supportsFamily:MTLGPUFamilyApple1]?MTLStorageModeShared:MTLStorageModeManaged;
    desc.usage=MTLTextureUsageShaderRead;
    auto lut=[device_ newTextureWithDescriptor:desc];
    if(!lut)return false;
    std::vector<std::array<uint16_t,4>> texels;
    texels.reserve(cube.values.size());
    auto pack=[](float x){return uint16_t(std::round(std::clamp(x,0.f,1.f)*65535));};
    for(auto& v:cube.values)texels.push_back({pack(v.color.r),pack(v.color.g),pack(v.color.b),65535});
    auto stride=cube.size*sizeof(texels[0]);
    [lut replaceRegion:MTLRegionMake3D(0,0,0,cube.size,cube.size,cube.size) mipmapLevel:0 slice:0
             withBytes:texels.data() bytesPerRow:stride bytesPerImage:stride*cube.size];
    lookup_=lut;gradeSerial_=cube.serial;
    return true;
}
bool Renderer::draw(const FramePtr& frame,Box rect,id<MTLTexture> target,id<CAMetalDrawable> drawable,
                    const CubePtr& grade) {
    if(!target || (grade && !uploadGrade(*grade)))return false;
    auto cmd=[queue_ commandBuffer];
    if(!cmd)return false;
    if(!frame)clear();
    else if(frame->serial!=serial_){
        if(frame->w>16384 || frame->h>16384)return false;
        auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
            width:frame->w height:frame->h mipmapped:YES];
        desc.storageMode=[device_ supportsFamily:MTLGPUFamilyApple1]?MTLStorageModeShared:MTLStorageModeManaged;
        desc.usage=MTLTextureUsageShaderRead;
        auto texture=[device_ newTextureWithDescriptor:desc];
        PROBE_TIME(allocation);
        if(!texture)return false;
        [texture replaceRegion:MTLRegionMake2D(0,0,frame->w,frame->h) mipmapLevel:0
                     withBytes:frame->pixels.data() bytesPerRow:size_t(frame->w)*4];
        PROBE_TIME(upload);
        auto blit=[cmd blitCommandEncoder];
        if(!blit)return false;
        [blit generateMipmapsForTexture:texture];
        [blit endEncoding];
        image_=texture;
        serial_=frame->serial;
        PROBE_TIME(mipmaps);
    }
    auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
    auto color=pass.colorAttachments[0];
    color.texture=target;
    color.loadAction=MTLLoadActionClear;
    color.storeAction=MTLStoreActionStore;
    color.clearColor=MTLClearColorMake(9./255,11./255,14./255,1);
    auto encoder=[cmd renderCommandEncoderWithDescriptor:pass];
    if(!encoder){clear();return false;}
    if(image_ && rect.valid()){
        float bounds[]{rect.x/target.width,rect.y/target.height,rect.w/target.width,rect.h/target.height};
        [encoder setRenderPipelineState:grade?gradePipeline_:pipeline_];
        if(grade)[encoder setFragmentTexture:lookup_ atIndex:1];
        [encoder setVertexBytes:bounds length:sizeof(bounds) atIndex:0];
        [encoder setFragmentTexture:image_ atIndex:0];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
    [encoder endEncoding];
    PROBE_TIME(encoding);
#ifdef ALPHA_TRACE
    if(drawable){
        auto i=probe::issued++;
        auto stamp=c2::Clock::now();
        if(size_t(i)<probe::commands.size()){
            probe::commands[i].submit=stamp;
            const auto media=CACurrentMediaTime();
            [drawable addPresentedHandler:^(id<MTLDrawable> shown){
                auto& sample=probe::commands[i];
                sample.presented=shown.presentedTime>0?1000.*(shown.presentedTime-media):0.;
                sample.callback=probe::duration(stamp,c2::Clock::now());
            }];
            [cmd addScheduledHandler:^(id<MTLCommandBuffer>){
                probe::commands[i].scheduled=probe::duration(stamp,c2::Clock::now());
            }];
        }
        [cmd addCompletedHandler:^(id<MTLCommandBuffer> finished){
            if(size_t(i)<probe::commands.size()){
                auto& sample=probe::commands[i];
                sample.completed=probe::duration(stamp,c2::Clock::now());
                auto start=finished.GPUStartTime,end=finished.GPUEndTime;
                if(start>0 && end>=start)sample.gpu=1000.*(end-start);
                sample.success=(finished.status==MTLCommandBufferStatusCompleted);
            }
            ++probe::completed;
        }];
    }
#endif
    if(drawable)[cmd presentDrawable:drawable];
    else if(target.storageMode==MTLStorageModeManaged) {
        auto sync=[cmd blitCommandEncoder];
        [sync synchronizeResource:target];
        [sync endEncoding];
    }
    PROBE_TIME(present);
    [cmd commit];
    PROBE_TIME(commit);
    if(drawable)return true;
    [cmd waitUntilCompleted];
    return cmd.status==MTLCommandBufferStatusCompleted;
}
} // namespace alpha
