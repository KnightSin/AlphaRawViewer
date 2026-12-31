#include "graphics.hpp"
#include <dxgi1_6.h>
#include "drawVertex.h"
#include "drawPixel.h"
#include "histogram.h"
#include <condition_variable>
#include <thread>
#include <utility>

namespace c2 {
namespace {
D2D1_COLOR_F color(Ink c,float a=1) {return D2D1::ColorF(c,a);}
constexpr DXGI_FORMAT format=DXGI_FORMAT_B8G8R8A8_UNORM;
}

// Only use the thread-safe device here. Present, the immediate context, mip
// generation and texture eviction stay on the window thread. There is no FIFO
// of obsolete photos: the active and reference panes each get one slot.
struct Graphics::UploadQueue {
    struct Slot {
        uint64_t serial=0;
        size_t bytes=0;
        FramePtr request;
        ComPtr<ID3D11Texture2D> pixels;
        bool done=false;
    };
    std::array<Slot,2> slots;
    std::mutex mutex;
    std::condition_variable available;
    uint64_t inFlight=0;
    size_t inFlightBytes=0;
    bool stop=false;
    std::thread worker;
    UploadQueue(ID3D11Device* device,std::function<void()> wake)
        :worker([this,device,wake=std::move(wake)]{
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            for(;;){
                FramePtr frame;
                {
                    std::unique_lock lock(mutex);
                    available.wait(lock,[&]{return stop || slots[0].request || slots[1].request;});
                    if(stop)return;
                    frame=std::move(slots[slots[0].request?0:1].request);
                    inFlight=frame->serial;
                    inFlightBytes=frame->size();
                }
                D3D11_TEXTURE2D_DESC d{};
                d.Width=frame->w;d.Height=frame->h;d.MipLevels=d.ArraySize=1;
                d.Format=format;d.SampleDesc.Count=1;
                d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                D3D11_SUBRESOURCE_DATA initial{frame->pixels.data(),UINT(frame->w*4),0};
                ComPtr<ID3D11Texture2D> texture;
                // If creation fails, unblock the normal synchronous path.
                device->CreateTexture2D(&d,&initial,&texture);
                bool publish=false;
                {
                    std::lock_guard lock(mutex);
                    if(stop)return;
                    inFlight=0;
                    inFlightBytes=0;
                    for(auto& slot:slots)if(slot.serial==frame->serial){
                        slot.pixels=std::move(texture);slot.done=true;publish=true;
                        break;
                    }
                }
                if(publish)wake();
            }
        }){}
    ~UploadQueue(){
        {std::lock_guard lock(mutex);stop=true;}
        available.notify_one();
        worker.join();
    }
    size_t reserved(){
        std::lock_guard lock(mutex);
        // CreateTexture2D cannot be cancelled. Count an abandoned upload
        // until the worker returns, but never count an active slot twice.
        bool orphan=inFlight && inFlight!=slots[0].serial && inFlight!=slots[1].serial;
        return slots[0].bytes+slots[1].bytes+(orphan?inFlightBytes:0);
    }
    std::array<bool,2> prepare(const std::array<FramePtr,2>& frames,Graphics& graphics){
        std::array<Slot,2> retired{};
        std::array<bool,2> ready{true,true},enqueue{};
        {
            std::lock_guard lock(mutex);
            // Reconcile both panes at once. A cached pane must not cancel a
            // pending or completed upload moving to the opposite pane.
            if(!frames[0] && !frames[1] && !slots[0].serial && !slots[1].serial)return ready;
            retired.swap(slots);
            for(size_t i=0;i<slots.size();++i){
                const auto& frame=frames[i];
                if(!frame)continue;
                if(i && slots[0].serial==frame->serial){ready[i]=ready[0];continue;}
                auto& slot=slots[i];
                for(auto& prior:retired)if(prior.serial==frame->serial){
                    slot=std::exchange(prior,{});
                    break;
                }
                if(!slot.serial){
                    slot.serial=frame->serial;
                    slot.bytes=frame->size();
                    // A quick return can reattach to the worker's current job.
                    enqueue[i]=slot.serial!=inFlight;
                }
                ready[i]=slot.done;
            }
        }
        if(enqueue[0] || enqueue[1]){
            // Release stale resources and evict cold cache entries outside
            // the queue lock, before the worker can see the new requests.
            retired={};
            graphics.makeRoom(0);
            {
                std::lock_guard lock(mutex);
                for(size_t i=0;i<slots.size();++i)if(enqueue[i])slots[i].request=frames[i];
            }
            available.notify_one();
        }
        return ready;
    }
    ComPtr<ID3D11Texture2D> take(uint64_t serial){
        std::lock_guard lock(mutex);
        for(auto& slot:slots)if(slot.serial==serial)
            return std::exchange(slot,Slot{}).pixels;
        return {};
    }
};

void Graphics::enableBackgroundUploads(std::function<void()> wake){
    D3D11_FEATURE_DATA_THREADING support{};
    if(warp_ || !wake || FAILED(gpu_->CheckFeatureSupport(D3D11_FEATURE_THREADING,&support,sizeof support)) ||
        !support.DriverConcurrentCreates)return;
    try{uploads_=std::make_unique<UploadQueue>(gpu_.Get(),std::move(wake));}
    catch(const std::system_error&){ /* Thread unavailable. Keep synchronous uploads. */ }
}
std::array<bool,2> Graphics::prepareDetails(const FramePtr& current,const FramePtr& other){
    if(!uploads_)return {true,true};
    const size_t allowance=std::min<size_t>(256*MiB,limit_/8);
    auto stage=[&](const FramePtr& f)->FramePtr{
        if(!f || f->size()<16*MiB || f->size()>allowance || images_.contains(f->serial))return {};
        return f;
    };
    std::array<FramePtr,2> frames{stage(current),stage(other)};
    if(frames[0] || frames[1]){
        // Protect the cached pane when its partner needs staging space.
        if(!frames[0])warm(current,false);
        if(!frames[1])warm(other,false);
    }
    return uploads_->prepare(frames,*this);
}
size_t Graphics::stagingBytes() const {
    return uploads_?uploads_->reserved():0;
}

void verify(HRESULT hr,const char* step) {
    if(FAILED(hr)) throw GraphicsFailure(hr,std::format("{} (0x{:08X})",step,uint32_t(hr)));
}
DeviceInit prepareGraphics(bool forceSoftware) {
    DeviceInit resultDevice;
    auto& gpu_=resultDevice.device;
    auto& ctx_=resultDevice.context;
    auto& diagnostics_=resultDevice.diagnostics;
    D3D_FEATURE_LEVEL features[]{D3D_FEATURE_LEVEL_11_0};
    auto create=[&](D3D_DRIVER_TYPE type,IDXGIAdapter* chosen=nullptr){
        return D3D11CreateDevice(chosen,type,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,features,1,D3D11_SDK_VERSION,
            gpu_.ReleaseAndGetAddressOf(),nullptr,ctx_.ReleaseAndGetAddressOf());
    };
    if(!forceSoftware) {
        ComPtr<IDXGIFactory1> base;
        ComPtr<IDXGIFactory6> preferred;
        if(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&base)))) {
            base.As(&preferred);
            for(UINT i=0;i<16;++i) {
                ComPtr<IDXGIAdapter1> device;
                auto result=preferred?preferred->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                    IID_PPV_ARGS(&device)):base->EnumAdapters1(i,&device);
                if(FAILED(result))break;
                DXGI_ADAPTER_DESC1 desc{};
                if(FAILED(device->GetDesc1(&desc))||(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
                result=create(D3D_DRIVER_TYPE_UNKNOWN,device.Get());
                if(SUCCEEDED(result))break;
                diagnostics_+=std::format(L"{} 0x{:08X} ",desc.Description,uint32_t(result));
            }
        }
        if(!gpu_){
            auto fallback=create(D3D_DRIVER_TYPE_HARDWARE);
            if(FAILED(fallback))diagnostics_+=std::format(L"default 0x{:08X}",uint32_t(fallback));
        }
    }
    if(!gpu_) {
        verify(create(D3D_DRIVER_TYPE_WARP),"D3D11 · WARP");resultDevice.software=true;
    }
    return resultDevice;
}
Graphics::Graphics(HWND window,int width,int height,float dpi,bool forceSoftware)
    :Graphics(window,width,height,dpi,prepareGraphics(forceSoftware)){}
Graphics::Graphics(HWND window,int width,int height,float dpi,DeviceInit init)
    :gpu_(std::move(init.device)),ctx_(std::move(init.context)),warp_(init.software),
     diagnostics_(std::move(init.diagnostics)) {
    ComPtr<IDXGIDevice1> dxgi; verify(gpu_.As(&dxgi),"DXGI");
    ComPtr<IDXGIAdapter> adapter; verify(dxgi->GetAdapter(&adapter),"DXGI adapter");
    DXGI_ADAPTER_DESC desc{};adapter->GetDesc(&desc);deviceName_=desc.Description;
    adapter.As(&adapter_);
    if(!warp_) limit_=std::clamp<size_t>(desc.DedicatedVideoMemory/4,256*MiB,4*GiB);
    if(window) {
        ComPtr<IDXGIFactory2> factory;
        verify(adapter->GetParent(IID_PPV_ARGS(&factory)),"DXGI factory");
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Format=format;d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.SampleDesc.Count=1; d.Width=UINT(width);d.Height=UINT(height);
        d.BufferCount=2; d.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        d.AlphaMode=DXGI_ALPHA_MODE_IGNORE;d.Scaling=DXGI_SCALING_STRETCH;
        verify(factory->CreateSwapChainForHwnd(gpu_.Get(),window,&d,nullptr,nullptr,&swap_),"DXGI flip");
        factory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER);
        dxgi->SetMaximumFrameLatency(1);
    }
    verify(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory_.GetAddressOf()),"Direct2D");
    ComPtr<ID2D1Device> device;
    verify(factory_->CreateDevice(dxgi.Get(),&device),"D2D device");
    verify(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&paint_),"D2D context");
    verify(paint_->CreateSolidColorBrush(color(0xffffff),&brush_),"D2D solid brush");
    verify(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(write_.GetAddressOf())),"DirectWrite");
    pipeline();
    resize(width,height,dpi);
}
Graphics::~Graphics() {
    uploads_.reset();
    if(paint_) paint_->SetTarget(nullptr);
    if(ctx_) {ctx_->ClearState();ctx_->Flush();}
}
void Graphics::pipeline() {
    verify(gpu_->CreateVertexShader(c2_drawVertex,sizeof c2_drawVertex,nullptr,&vert_),"顶点着色器");
    verify(gpu_->CreatePixelShader(c2_drawPixel,sizeof c2_drawPixel,nullptr,&pixel_),"照片着色器");
    verify(gpu_->CreateComputeShader(c2_histogram,sizeof c2_histogram,nullptr,&hist_),"直方图计算");
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD=D3D11_FLOAT32_MAX; sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
    verify(gpu_->CreateSamplerState(&sd,&linear_),"双线性纹理采样");
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    verify(gpu_->CreateSamplerState(&sd,&point_),"单像素采样");
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode=D3D11_FILL_SOLID; rd.CullMode=D3D11_CULL_NONE;
    rd.DepthClipEnable=TRUE; rd.ScissorEnable=TRUE;
    verify(gpu_->CreateRasterizerState(&rd,&raster_),"光栅状态");
    D3D11_BUFFER_DESC bd{};
    static_assert(sizeof(Settings)==96);
    bd.ByteWidth=sizeof(Settings);
    bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER; bd.Usage=D3D11_USAGE_DEFAULT;
    verify(gpu_->CreateBuffer(&bd,nullptr,&constants_),"绘制常量");
    bd.ByteWidth=sizeof(Histogram::bins);bd.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED; bd.StructureByteStride=4;
    verify(gpu_->CreateBuffer(&bd,nullptr,&bins_),"直方图缓冲区");
    D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
    u.Format=DXGI_FORMAT_UNKNOWN; u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
    u.Buffer.NumElements=bd.ByteWidth/4;
    verify(gpu_->CreateUnorderedAccessView(bins_.Get(),&u,&uav_),"直方图计数器");
    bd.Usage=D3D11_USAGE_STAGING;bd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    bd.BindFlags=bd.MiscFlags=bd.StructureByteStride=0;
    for(auto& slot:pending_) verify(gpu_->CreateBuffer(&bd,nullptr,&slot.staging),"直方图读回");
}
void Graphics::resize(int width,int height,float dpi) {
    if(width<1||height<1||(width==width_&&height==height_&&dpi==dpi_))return;
    paint_->SetTarget(nullptr);
    ctx_->OMSetRenderTargets(0,nullptr,nullptr);
    view_.Reset();output_.Reset();target_.Reset();
    if(swap_) {
        if(width_ && (width!=width_ || height!=height_))
            verify(swap_->ResizeBuffers(0,width,height,DXGI_FORMAT_UNKNOWN,0),"调整窗口");
        verify(swap_->GetBuffer(0,IID_PPV_ARGS(&target_)),"显示缓冲区");
    } else {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;d.MipLevels=d.ArraySize=1;
        d.Format=format;d.SampleDesc.Count=1;d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        verify(gpu_->CreateTexture2D(&d,nullptr,&target_),"离屏缓冲区");
    }
    dpi_=dpi; width_=width;height_=height;
    verify(gpu_->CreateRenderTargetView(target_.Get(),nullptr,&view_),"D3D surface");
    ComPtr<IDXGISurface> surface;verify(target_.As(&surface),"DXGI surface");
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(format,D2D1_ALPHA_MODE_IGNORE),dpi,dpi);
    verify(paint_->CreateBitmapFromDxgiSurface(surface.Get(),&props,&output_),"D2D surface");
    paint_->SetDpi(dpi,dpi);
    paint_->SetTarget(output_.Get());
    paint_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
}
uint64_t Graphics::localVideoBytes() const {
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if(!adapter_ || warp_ || FAILED(adapter_->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&info)))return 0;
    return info.CurrentUsage;
}
void Graphics::clear() {
    static const float bg[]{9/255.f,11/255.f,14/255.f,1};
    ctx_->ClearRenderTargetView(view_.Get(),bg);
    if(!warp_ && adapter_ && frames_++%90==0) {
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if(SUCCEEDED(adapter_->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&info)) && info.Budget>0) {
            auto remaining=info.Budget>info.CurrentUsage?info.Budget-info.CurrentUsage:0;
            auto available=std::min<uint64_t>(info.Budget,remaining+used_+stagingBytes());
            limit_=std::clamp<size_t>(size_t(available/4),256*MiB,8*GiB);
        }
    }
}
void Graphics::evict(TextureCache& cache,Surface* replacement) {
    auto it=images_.find(cache.lru.back());
    // Same-sized photographs can reuse the retiring texture and its mip chain.
    // UpdateSubresource and GenerateMips below replace every level in order.
    auto& old=it->second;
    if(replacement && !replacement->view && old.w==replacement->w && old.h==replacement->h)
        replacement->view=std::move(old.view);
    used_-=it->second.bytes;
    cache.bytes-=it->second.bytes;
    cache.lru.pop_back();
    images_.erase(it);
}
void Graphics::makeRoom(size_t bytes,Surface* replacement) {
    // Keep the hot cache usable right up to its budget. Only actual pending
    // uploads need space, including while their mip chains are allocated.
    bytes+=stagingBytes();
    while(!images_.empty() && used_+bytes>limit_) {
        auto earlier=[&](const TextureCache& c){return images_.at(c.lru.back()).stamp;};
        bool full=previews_.lru.empty() || (!details_.lru.empty() && earlier(details_)<earlier(previews_));
        evict(full?details_:previews_,replacement);
    }
}
bool Graphics::trimIdle(bool keepThumbs) {
    // The two staging slots belong to visible panes, not the texture cache.
    // Only a new pane request or upload may retire them. Discarding a pending
    // slot here could also swallow the last wakeup of a slow upload.
    // D3D resources belong to the render thread. Bound each batch and leave
    // room for the last comparison, a survey page and the warm neighbours.
    auto until=Clock::now()+(keepThumbs?250us:2ms);
    do {
        if(details_.lru.size()>3)evict(details_);
        else if(previews_.lru.size()>16 && previews_.bytes>256*MiB)evict(previews_);
        else if(!keepThumbs && thumbs_.size()>256){
            thumbs_.erase(recency_.back());
            recency_.pop_back();
        }else{
            // There may be no subsequent Present for minutes. Submit the
            // deferred releases before the first keypress after the pause.
            ctx_->Flush();
            return false;
        }
    }while(Clock::now()<until);
    return true;
}
ID3D11ShaderResourceView* Graphics::upload(const Frame& f) {
    if(auto it=images_.find(f.serial);it!=images_.end()) {
        auto& hit=it->second.detail?details_:previews_;
        it->second.stamp=++stamp_;
        hit.lru.splice(hit.lru.begin(),hit.lru,it->second.position);
        return it->second.view.Get();
    }
    bool detail=f.quality==Quality::Full || (f.quality==Quality::Develop && !f.reducedRaw);
    auto& cache=detail?details_:previews_;
    Surface s;
    s.w=f.w;s.h=f.h;
    s.detail=detail;
    s.stamp=++stamp_;
    s.bytes=f.size()*4/3;
    // Leave fast browsing free to use the adapter's dynamic budget. A
    // smaller fixed ceiling here causes repeated uploads on long sweeps.
    if(detail)while(!cache.lru.empty() && cache.bytes+s.bytes>2*GiB)evict(cache,&s);
    makeRoom(s.bytes,&s);
    ComPtr<ID3D11Resource> texture;
    if(s.view)s.view->GetResource(&texture);
    else{
        D3D11_TEXTURE2D_DESC d{};
        d.Width=f.w; d.Height=f.h;d.MipLevels=0;d.ArraySize=1;d.Format=format;
        d.SampleDesc.Count=1; d.Usage=D3D11_USAGE_DEFAULT;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> fresh;
        verify(gpu_->CreateTexture2D(&d,nullptr,&fresh),"照片纹理");
        texture=std::move(fresh);
        verify(gpu_->CreateShaderResourceView(texture.Get(),nullptr,&s.view),"照片取样");
    }
    auto staged=detail&&uploads_?uploads_->take(f.serial):ComPtr<ID3D11Texture2D>{};
    if(staged)ctx_->CopySubresourceRegion(texture.Get(),0,0,0,0,staged.Get(),0,nullptr);
    else ctx_->UpdateSubresource(texture.Get(),0,nullptr,f.pixels.data(),UINT(f.w*4),0);
    ctx_->GenerateMips(s.view.Get());
    auto& surface=images_.emplace(f.serial,std::move(s)).first->second;
    cache.lru.push_front(f.serial);
    surface.position=cache.lru.begin();
    cache.bytes+=surface.bytes;
    used_+=surface.bytes;
    return surface.view.Get();
}
void Graphics::warm(const FramePtr& frame,bool uploadMissing) {
    // Only new uploads need the size guard. A hit just refreshes recency,
    // even when the adapter budget shrank after the texture was created.
    if(frame && ((uploadMissing && frame->size()<limit_/4) || images_.contains(frame->serial)))upload(*frame);
}
void Graphics::lookup(Lookup& dest,const CubePtr& lut) {
    if(!lut || dest.serial==lut->serial) return;
    D3D11_TEXTURE3D_DESC d{};
    d.Width=d.Height=d.Depth=lut->size;
    d.MipLevels=1;d.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
    d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    static_assert(sizeof(Node)==16);
    D3D11_SUBRESOURCE_DATA data{lut->values.data(),UINT(lut->size*sizeof(Node)),UINT(lut->size*lut->size*sizeof(Node))};
    ComPtr<ID3D11Texture3D> tex;
    verify(gpu_->CreateTexture3D(&d,&data,&tex),"3D LUT");
    verify(gpu_->CreateShaderResourceView(tex.Get(),nullptr,dest.view.ReleaseAndGetAddressOf()),"LUT 取样");
    dest.serial=lut->serial;
}
void Graphics::image(const Frame& f,Box dest,Box area,const CubePtr& grade,const CubePtr& monitor,Projection map) {
    if(!dest.valid()||!area.valid()) return;
    auto source=upload(f);
    lookup(grade_,grade);lookup(display_,monitor);
    Settings cfg{};cfg.map=map;
    // Only expanded, rotated full-image canvases expose the sensor edges.
    // Normal images and finished crops retain the fast opaque pixel path.
    cfg.mapped=std::abs(map.x[0])+std::abs(map.x[1])>1.00001f||
               std::abs(map.y[0])+std::abs(map.y[1])>1.00001f;
    auto b=bounds();
    cfg.left=2*dest.x/b.w-1;cfg.right=2*(dest.x+dest.w)/b.w-1;
    cfg.top=1-2*dest.y/b.h;cfg.bottom=1-2*(dest.y+dest.h)/b.h;
    cfg.grade=grade?float(grade->size):0;cfg.monitor=monitor?float(monitor->size):0;
    ctx_->UpdateSubresource(constants_.Get(),0,nullptr,&cfg,0,0);
    ctx_->OMSetRenderTargets(1,view_.GetAddressOf(),nullptr);
    ctx_->OMSetBlendState(nullptr,nullptr,0xffffffff);
    ctx_->OMSetDepthStencilState(nullptr,0);
    ctx_->RSSetState(raster_.Get());
    D3D11_VIEWPORT vp{0,0,float(width_),float(height_),0,1};
    ctx_->RSSetViewports(1,&vp);
    auto s=scale();
    D3D11_RECT r{LONG(std::round(area.x*s)),LONG(std::round(area.y*s)),
        LONG(std::round((area.x+area.w)*s)),LONG(std::round((area.y+area.h)*s))};
    ctx_->RSSetScissorRects(1,&r);
    ctx_->IASetInputLayout(nullptr);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx_->VSSetShader(vert_.Get(),nullptr,0);
    ctx_->VSSetConstantBuffers(0,1,constants_.GetAddressOf());
    ctx_->PSSetShader(pixel_.Get(),nullptr,0);
    ctx_->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
    ID3D11ShaderResourceView* resources[]{source,grade_.view.Get(),display_.view.Get()};
    ID3D11SamplerState* samplers[]{linear_.Get(),map==Projection{} && dest.w*s>=f.w-.01f ? point_.Get() : linear_.Get()};
    ctx_->PSSetSamplers(0,2,samplers);
    ctx_->PSSetShaderResources(0,3,resources);
    ctx_->Draw(4,0);
    ID3D11ShaderResourceView* none[3]{};
    ctx_->PSSetShaderResources(0,3,none);
    ctx_->OMSetRenderTargets(0,nullptr,nullptr);
}
bool Graphics::requestHistogram(const Frame& f,Box roi,const CubePtr& grade,uint64_t revision,int stride,Projection map) {
    Pending* dest=nullptr;
    for(auto& s:pending_) {
        if(s.revision==revision) return true;
        if(!s.revision) dest=&s;
    }
    if(!dest || !revision) return false;
    auto source=upload(f);
    lookup(grade_,grade);
    auto size=map.size({f.w,f.h});
    auto pix=toPixels(roi,size.w,size.h);
    Settings cfg{};
    cfg.map=map;cfg.mapped=map!=Projection{};
    cfg.outW=float(size.w);cfg.outH=float(size.h);
    cfg.crop[0]=pix.left;cfg.crop[1]=pix.top;cfg.crop[2]=pix.right;cfg.crop[3]=pix.bottom;
    cfg.stride=std::max(1,stride);
    cfg.grade=grade?float(grade->size):0;
    ctx_->UpdateSubresource(constants_.Get(),0,nullptr,&cfg,0,0);
    ctx_->CSSetShader(hist_.Get(),nullptr,0);
    ctx_->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
    ctx_->CSSetSamplers(0,1,linear_.GetAddressOf());
    ID3D11ShaderResourceView* inputs[]{source,grade_.view.Get()};
    ctx_->CSSetShaderResources(0,2,inputs);
    UINT zero[4]{};
    ctx_->ClearUnorderedAccessViewUint(uav_.Get(),zero);
    ctx_->CSSetUnorderedAccessViews(0,1,uav_.GetAddressOf(),nullptr);
    UINT step=64*cfg.stride;
    ctx_->Dispatch((pix.width()+step-1)/step,(pix.height()+step-1)/step,1);
    ID3D11UnorderedAccessView* none=nullptr;
    ctx_->CSSetUnorderedAccessViews(0,1,&none,nullptr);
    inputs[0]=inputs[1]=nullptr;
    ctx_->CSSetShaderResources(0,2,inputs);
    ctx_->CopyResource(dest->staging.Get(),bins_.Get());
    dest->revision=revision;dest->sampled=cfg.stride>1;
    return true;
}
bool Graphics::pendingHistogram() const {
    return std::any_of(pending_.begin(),pending_.end(),[](auto& x){return x.revision!=0;});
}
std::optional<Histogram> Graphics::collect(uint64_t revision,bool wait) {
    std::optional<Histogram> result;
    for(auto& slot:pending_) {
        if(!slot.revision) continue;
        D3D11_MAPPED_SUBRESOURCE map{};
        auto hr=ctx_->Map(slot.staging.Get(),0,D3D11_MAP_READ,wait?0:D3D11_MAP_FLAG_DO_NOT_WAIT,&map);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING) continue;
        verify(hr,"直方图读回");
        if(slot.revision==revision) {
            auto& h=result.emplace();
            memcpy(h.bins.data(),map.pData,sizeof h.bins);
            h.revision=revision;h.sampled=slot.sampled;
            h.summarize();
        }
        ctx_->Unmap(slot.staging.Get(),0);
        slot.revision=0;
    }
    return result;
}
void Graphics::begin() {paint_->BeginDraw();paint_->SetTransform(D2D1::Matrix3x2F::Identity());}
void Graphics::end() {verify(paint_->EndDraw(),"绘制界面");}
void Graphics::present() { if(swap_) verify(swap_->Present(0,0),"提交画面");else flush(); }
void Graphics::flush() {ctx_->Flush();}
void Graphics::finish() {
    // Only used by the benchmark to distinguish submission from GPU completion.
    D3D11_QUERY_DESC d{D3D11_QUERY_EVENT,0};
    ComPtr<ID3D11Query> query;
    verify(gpu_->CreateQuery(&d,&query),"GPU event");
    ctx_->End(query.Get());ctx_->Flush();
    auto until=Clock::now()+5s;
    for(;;) {
        auto hr=ctx_->GetData(query.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(hr==S_OK)break;
        verify(hr,"GPU synchronization");
        if(Clock::now()>until)throw Problem("GPU 同步超时");
        SwitchToThread();
    }
}
FramePtr Graphics::readback() {
    D3D11_TEXTURE2D_DESC d{};target_->GetDesc(&d);
    d.BindFlags=0; d.MiscFlags=0;d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> tmp;
    verify(gpu_->CreateTexture2D(&d,nullptr,&tmp),"测试读回");
    ctx_->CopyResource(tmp.Get(),target_.Get());
    auto f=std::make_shared<Frame>();f->w=width_;f->h=height_;
    f->pixels.resize(size_t(width_)*height_*4);
    D3D11_MAPPED_SUBRESOURCE map{};
    verify(ctx_->Map(tmp.Get(),0,D3D11_MAP_READ,0,&map),"测试映射");
    for(int y=0;y<height_;y++) {
        memcpy(f->pixels.data()+size_t(y)*width_*4,(const uint8_t*)map.pData+size_t(y)*map.RowPitch,size_t(width_)*4);
    }
    ctx_->Unmap(tmp.Get(),0);
    return f;
}
} // namespace c2
