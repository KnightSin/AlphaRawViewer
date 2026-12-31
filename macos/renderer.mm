#include "renderer.hpp"
#include "perf/trace.hpp"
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
    auto desc=[MTLRenderPipelineDescriptor new];
    desc.vertexFunction=[library newFunctionWithName:@"photoVertex"];
    desc.fragmentFunction=[library newFunctionWithName:@"photoPixel"];
    desc.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    pipeline_=[device newRenderPipelineStateWithDescriptor:desc error:&err];
    require(pipeline_,err);
}

bool Renderer::draw(const FramePtr& frame,Box rect,id<MTLTexture> target,id<CAMetalDrawable> drawable) {
    if(!target)return false;
    auto cmd=[queue_ commandBuffer];
    if(!cmd)return false;
    if(!frame)clear();
    else if(frame->serial!=serial_){
        if(frame->w>16384 || frame->h>16384)return false;
        bool mipmapped=true;
#ifdef ALPHA_TRACE
        mipmapped=probe::mode!="noMip";
#endif
        auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
            width:frame->w height:frame->h mipmapped:mipmapped];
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
        if(mipmapped)[blit generateMipmapsForTexture:texture];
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
        [encoder setRenderPipelineState:pipeline_];
        [encoder setVertexBytes:bounds length:sizeof(bounds) atIndex:0];
        [encoder setFragmentTexture:image_ atIndex:0];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
    [encoder endEncoding];
    PROBE_TIME(encoding);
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
