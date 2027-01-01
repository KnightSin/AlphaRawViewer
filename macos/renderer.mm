#include "renderer.hpp"
#include "mip_levels.hpp"
#include "perf/trace.hpp"
#import <dispatch/dispatch.h>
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
#if defined(__arm64__)
// Kick off the first mipmap kernel before compiling the photo pipeline.
// The two priming commands share one private queue, never a drawable,
// preview texture or dependency with the window's command queue.
id<MTLTexture> prepareMips(id<MTLDevice> device,id<MTLCommandQueue> queue){
    auto tile=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:16 height:16 mipmapped:YES];
    tile.storageMode=MTLStorageModeShared;
    tile.usage=MTLTextureUsageShaderRead;
    auto source=[device newTextureWithDescriptor:tile];
    if(!source)return nil;
    std::array<uint32_t,16*16> pixels{};
    [source replaceRegion:MTLRegionMake2D(0,0,16,16) mipmapLevel:0
                withBytes:pixels.data() bytesPerRow:16*4];
    auto command=[queue commandBuffer];
    auto blit=[command blitCommandEncoder];
    if(!blit)return nil;
    [blit generateMipmapsForTexture:source];
    [blit endEncoding];
#ifdef ALPHA_TRACE
    auto start=c2::Clock::now();
    probe::warmupStart=start;
    [command addCompletedHandler:^(id<MTLCommandBuffer> buffer){
        if(buffer.status==MTLCommandBufferStatusCompleted)
            probe::warmupMips=probe::duration(start,c2::Clock::now());
    }];
#endif
    [command commit];
    return source;
}

void prepareQueue(id<MTLDevice> device,id<MTLCommandQueue> queue,
                  id<MTLRenderPipelineState> pipeline,id<MTLTexture> source){
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:1 height:1 mipmapped:NO];
    desc.storageMode=MTLStorageModePrivate;
    desc.usage=MTLTextureUsageRenderTarget;
    auto target=[device newTextureWithDescriptor:desc];
    if(!target)return;
    auto command=[queue commandBuffer];
    if(!command)return;
    auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
    auto color=pass.colorAttachments[0];
    color.texture=target;
    color.loadAction=MTLLoadActionClear;
    color.storeAction=MTLStoreActionStore;
    color.clearColor=MTLClearColorMake(9./255,11./255,14./255,1);
    auto encoder=[command renderCommandEncoderWithDescriptor:pass];
    if(!encoder)return;
    float bounds[]{0.f,0.f,1.f,1.f};
    [encoder setRenderPipelineState:pipeline];
    [encoder setVertexBytes:bounds length:sizeof(bounds) atIndex:0];
    [encoder setFragmentTexture:source atIndex:0];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [encoder endEncoding];
#ifdef ALPHA_TRACE
    const auto start=probe::warmupStart;
    [command addCompletedHandler:^(id<MTLCommandBuffer> buffer){
        if(buffer.status==MTLCommandBufferStatusCompleted)
            probe::warmupDone=probe::duration(start,c2::Clock::now());
    }];
#endif
    [command commit];
}

// Start Metal-only work beside AppKit initialization. Only the main thread
// consumes this one-use renderer. dispatch_once also covers a launch where
// the viewer arrives before the worker, without scheduling a second compile.
std::unique_ptr<Renderer> firstRenderer;
void prepareFirstRenderer(){
    static dispatch_once_t once;
    dispatch_once(&once,^{
        @autoreleasepool {
            auto device=MTLCreateSystemDefaultDevice();
            if(device){
                try {
                    auto renderer=std::make_unique<Renderer>(device);
                    // The listener delivers on the main queue but needs no
                    // window or view to be created alongside the pipeline.
                    renderer->prepareProgress();
                    firstRenderer=std::move(renderer);
                }catch(const std::exception&){ /* Retry normally at view creation. */ }
            }
        }
    });
}
#endif
}
#if defined(__arm64__)
void Renderer::startPreparing(){
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        prepareFirstRenderer();
    });
}

std::unique_ptr<Renderer> Renderer::forWindow(id<MTLDevice> device){
    prepareFirstRenderer();
    auto first=std::move(firstRenderer);
    if(first && first->device_==device)return first;
    auto next=std::make_unique<Renderer>(device);
    next->prepareProgress();
    return next;
}
#endif

Renderer::Renderer(id<MTLDevice> device):device_(device),queue_([device newCommandQueue]) {
    require(queue_,nil);
#if defined(__arm64__)
    static dispatch_once_t prepared;
    __block id<MTLCommandQueue> priming=nil;
    dispatch_once(&prepared,^{priming=[device newCommandQueueWithMaxCommandBufferCount:2];});
    id<MTLTexture> source=priming?prepareMips(device,priming):nil;
#endif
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
#if defined(__arm64__)
    if(source)prepareQueue(device_,priming,pipeline_,source);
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
void Renderer::trim(){
    staged_=nil;
    stagedSerial_=0;
#if defined(__arm64__)
    for(auto& slot:slots_)slot.image=nil;
#endif
}

namespace {
#if defined(__arm64__)
unsigned levelsFor(const Frame& frame,Box rect){
    return mipLevels(unsigned(frame.w),unsigned(frame.h),rect.w,rect.h,frame.quality==Quality::Fast);
}
#endif
// Shrinking the window can require more levels of the same frame. Never
// sample past a previous preview's allocation just because its ID matches.
bool covers(const Frame& frame,Box rect,uint64_t serial,id<MTLTexture> texture){
    if(serial!=frame.serial || !texture)return false;
#if defined(__arm64__)
    return texture.mipmapLevelCount>=levelsFor(frame,rect);
#else
    return true;
#endif
}
}

void Renderer::stage(const FramePtr& frame,Box rect){
    if(!frame || covers(*frame,rect,serial_,image_) ||
       covers(*frame,rect,stagedSerial_,staged_))return;
    staged_=nil;
    stagedSerial_=0;
    if(frame->w<=0 || frame->h<=0 || frame->w>16384 || frame->h>16384)return;

#if defined(__arm64__)
    auto levels=levelsFor(*frame,rect);
    Slot* candidate=nullptr;
    // At most three 4-Mpixel previews including the active one. Never
    // recycle an image still on screen or referenced by an in-flight draw.
    if(frame->quality==Quality::Fast && size_t(frame->w)*frame->h<=4*1024*1024){
        for(auto& slot:slots_){
            if(slot.readers->load() || (slot.image && slot.image==image_))continue;
            if(slot.image && slot.image.width==NSUInteger(frame->w) &&
               slot.image.height==NSUInteger(frame->h) && slot.image.mipmapLevelCount==levels){
                staged_=slot.image;
                break;
            }
            if(!candidate || !slot.image)candidate=&slot;
        }
    }
#endif
    if(!staged_){
        auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
            width:frame->w height:frame->h mipmapped:YES];
#if defined(__arm64__)
        desc.mipmapLevelCount=levels;
#endif
        desc.storageMode=[device_ supportsFamily:MTLGPUFamilyApple1]?MTLStorageModeShared:MTLStorageModeManaged;
        desc.usage=MTLTextureUsageShaderRead;
        staged_=[device_ newTextureWithDescriptor:desc];
#if defined(__arm64__)
        // If all slots are busy, use a one-off allocation. Never wait here.
        if(candidate)candidate->image=staged_;
#endif
    }
    PROBE_TIME(allocation);
    if(!staged_)return;
    [staged_ replaceRegion:MTLRegionMake2D(0,0,frame->w,frame->h) mipmapLevel:0
                 withBytes:frame->pixels.data() bytesPerRow:size_t(frame->w)*4];
    PROBE_TIME(upload);
    stagedSerial_=frame->serial;
}

#if defined(__arm64__)
void FrameCompletions::useProgress(id<MTLSharedEvent> event){
    if(!event)return;
    listener_=[[MTLSharedEventListener alloc] initWithDispatchQueue:dispatch_get_main_queue()];
    if(listener_)progress_=event;
}

bool FrameCompletions::deferIfBusy(uint64_t version){
    if(!resume_ || !display_->deferIfBusy(version+1))return false;
    if(!encoded_)return true;
    // Use the preceding pass only when it actually carried a signal.
    // A solitary steady pass may have skipped it altogether.
    const uint64_t sequence=encoded_,threshold=threshold_;
    // A signal can precede this request, or the previous request's main
    // queue listener may be late. Read once. Never spin or release readers.
    if(progress_.signaledValue>=threshold){
        if(!display_->takeProgress(sequence))return true;
#if defined(ALPHA_TRACE) || defined(ALPHA_METAL_COUNTS)
        ++probe::immediate;
#endif
        return false;
    }
    // Arm once per submission. Its completion can still claim the ticket.
    if(armed_==sequence)return true;
    armed_=sequence;
    auto display=display_;
    auto resume=resume_;
#if defined(ALPHA_TRACE) || defined(ALPHA_METAL_COUNTS)
    ++probe::listening;
#endif
    // Both the newest submission and the current ticket must still match.
    [progress_ notifyListener:listener_ atValue:threshold block:^(id<MTLSharedEvent>,uint64_t){
        const auto ticket=display->takeProgress(sequence);
        if(!ticket)return;
#if defined(ALPHA_TRACE) || defined(ALPHA_METAL_COUNTS)
        ++probe::signaled;
#endif
#ifdef ALPHA_TRACE
        probe::retry.notify(ticket,Clock::now(),-1.,-1.);
#endif
        resume(ticket-1);
    }];
    return true;
}

void FrameCompletions::track(id<MTLCommandBuffer> command,bool onscreen,
                             std::shared_ptr<std::atomic<unsigned>> readers,bool signalSingle){
    auto display=(onscreen && resume_)?display_:nullptr;
    if(!readers && !display)return;
    if(readers)++(*readers);
    const auto sequence=display?display->submitted():0;
    // Prime even a solitary command at launch and the start of navigation.
    // At steady speed avoid a GPU event on an uncontended frame. A later
    // pair must never accept an older signal across this unmarked gap.
    if(display && progress_){
        if(signalSingle || display->overlapping()){
            threshold_=encoded_ && encoded_+1==sequence?encoded_:sequence;
            [command encodeSignalEvent:progress_ value:sequence];
            encoded_=sequence;
#ifdef ALPHA_TRACE
            ++probe::signals;
#endif
        }else encoded_=0;
    }
    auto resume=resume_;
    [command addCompletedHandler:^(id<MTLCommandBuffer> finished){
#ifdef ALPHA_TRACE
        auto arrived=CACurrentMediaTime();
#endif
        if(readers)--(*readers);
        if(!display)return;
        auto ticket=display->completed(finished.status==MTLCommandBufferStatusCompleted?sequence:0);
        if(!ticket)return;
#ifdef ALPHA_TRACE
        auto completedAt=Clock::now();
        // Only copy times for the command that released a pending redraw.
        // The main queue must not keep a command buffer or drawable alive.
        const auto start=finished.GPUStartTime,end=finished.GPUEndTime;
        const double gpu=start>0 && end>=start?1000.*(end-start):-1.;
        const double lag=end>0 && arrived>=end?1000.*(arrived-end):-1.;
#endif
        dispatch_async(dispatch_get_main_queue(),^{
            // The queue state may outlive the producer. A newer wake may
            // have superseded this ticket before the main queue ran.
            if(!display->takeReady(ticket))return;
#ifdef ALPHA_METAL_COUNTS
            ++probe::driverTotal;
#endif
#ifdef ALPHA_TRACE
            probe::retry.notify(ticket,completedAt,gpu,lag);
#endif
            resume(ticket-1);
        });
    }];
}
#endif

bool Renderer::draw(const FramePtr& frame,Box rect,id<MTLTexture> target,id<CAMetalDrawable> drawable,
                    const CubePtr& grade,[[maybe_unused]] bool signalSingle) {
    if(!target || (grade && !uploadGrade(*grade)))return false;
    auto cmd=[queue_ commandBuffer];
    if(!cmd)return false;
    if(!frame)clear();
    else if(!covers(*frame,rect,serial_,image_)){
        stage(frame,rect);
        auto texture=staged_;
        if(!texture)return false;
        staged_=nil;
        stagedSerial_=0;
        if(texture.mipmapLevelCount>1){
            auto blit=[cmd blitCommandEncoder];
            if(!blit)return false;
            [blit generateMipmapsForTexture:texture];
            [blit endEncoding];
        }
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
#if defined(__arm64__)
    // Count every submission, including redraws of the same frame. Releasing
    // cached references on memory pressure does not reset an in-flight count.
    std::shared_ptr<std::atomic<unsigned>> readers;
    for(auto& slot:slots_)if(slot.image && slot.image==image_){
        readers=slot.readers;
        break;
    }
    completions_.track(cmd,drawable!=nil,std::move(readers),signalSingle);
#endif
#ifdef ALPHA_TRACE
    if(drawable){
        probe::stage.levels=unsigned(image_.mipmapLevelCount);
        auto i=probe::issued++;
        auto stamp=c2::Clock::now();
        const double media=size_t(i)<probe::commands.size()?CACurrentMediaTime():0.;
        if(size_t(i)<probe::commands.size()){
            probe::commands[i].submit=stamp;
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
                const auto arrived=CACurrentMediaTime();
                auto start=finished.GPUStartTime,end=finished.GPUEndTime;
                if(start>0 && end>=start){
                    sample.gpu=1000.*(end-start);
                    if(start>=media)sample.beforeGpu=1000.*(start-media);
                    if(arrived>=end)sample.afterGpu=1000.*(arrived-end);
                }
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
