#pragma once
#include "color.hpp"
#include "sidecar.hpp"
#include <d3d11.h>
#include <d2d1_1.h>
#include <d2d1_1helper.h>
#include <dwrite.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <list>
#include <map>
#include <unordered_map>

namespace c2 {
using Microsoft::WRL::ComPtr;
using Ink=uint32_t;
using Vec=D2D1_POINT_2F;
enum class Align { Left, Middle, Right };
void verify(HRESULT hr,const char* step);
struct GraphicsFailure : Problem {
    HRESULT code;
    GraphicsFailure(HRESULT hr,const std::string& text):Problem(text),code(hr){}
};
struct DeviceInit {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    bool software=false;
    std::wstring diagnostics;
};
DeviceInit prepareGraphics(bool forceSoftware=false);

class Graphics {
    friend struct GraphicsFixture;
    struct Surface {
        ComPtr<ID3D11ShaderResourceView> view;
        int w=0,h=0;
        bool detail=false;
        size_t bytes=0;
        uint64_t stamp=0;
        std::list<uint64_t>::iterator position;
    };
    struct Small {
        ComPtr<ID2D1Bitmap> bitmap;
        std::list<uint64_t>::iterator position;
    };
    struct Lookup {
        ComPtr<ID3D11ShaderResourceView> view;
        uint64_t serial=0;
    };
    struct Pending {
        ComPtr<ID3D11Buffer> staging;
        uint64_t revision=0;
        bool sampled=false;
    };
    struct Settings {
        float left=0,top=0,right=0,bottom=0;
        float grade=0,monitor=0,pixelWidth=0,padding=0;
        uint32_t crop[4]{};
        uint32_t stride=1,mapped=0;
        float outW=0,outH=0;
        Projection map;
    };
    ComPtr<ID3D11Device> gpu_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGIAdapter3> adapter_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID3D11Texture2D> target_;
    ComPtr<ID3D11RenderTargetView> view_;
    ComPtr<ID3D11VertexShader> vert_;
    ComPtr<ID3D11PixelShader> pixel_;
    ComPtr<ID3D11ComputeShader> hist_;
    ComPtr<ID3D11SamplerState> linear_, point_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11Buffer> constants_, bins_;
    ComPtr<ID3D11UnorderedAccessView> uav_;
    std::array<Pending,3> pending_{};
    ComPtr<ID2D1Factory1> factory_;
    ComPtr<ID2D1DeviceContext> paint_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1StrokeStyle> dash_;
    ComPtr<ID2D1Bitmap1> output_;
    ComPtr<IDWriteFactory> write_;
    std::map<int,ComPtr<IDWriteTextFormat>> formats_;
    // Layouts are immutable. Position, colour and opacity can change each
    // frame without shaping the same labels and filenames again.
    struct TextRun {
        std::wstring label;
        IDWriteTextFormat* format=nullptr; // owned by formats_
        float w=0,h=0;
        uint64_t used=0;
        ComPtr<IDWriteTextLayout> layout;
    };
    std::vector<std::array<TextRun,4>> textRuns_;
    uint64_t textStamp_=0;
    struct UploadQueue;
    std::unique_ptr<UploadQueue> uploads_;
    std::unordered_map<uint64_t,Surface> images_;
    struct TextureCache {
        std::list<uint64_t> lru;
        size_t bytes=0;
    };
    TextureCache previews_,details_;
    std::unordered_map<uint64_t,Small> thumbs_;
    std::list<uint64_t> recency_;
    uint64_t stamp_=0,frames_=0;
    size_t used_=0, limit_=512*MiB;
    Lookup grade_,display_;
    bool warp_=false;
    std::wstring deviceName_,diagnostics_;
    int width_=0,height_=0;
    float dpi_=96;
    void pipeline();
    void evict(TextureCache&,Surface* replacement=nullptr);
    size_t stagingBytes() const;
    void makeRoom(size_t bytes,Surface* replacement=nullptr);
    ID3D11ShaderResourceView* upload(const Frame& f);
    void lookup(Lookup& dest,const CubePtr& lut);
    ID2D1SolidColorBrush* ink(Ink c,float alpha=1);
    IDWriteTextFormat* textFormat(float size,Align align,bool bold,bool wrap,bool pathEllipsis);
public:
    Graphics(HWND window,int width,int height,float dpi,bool forceSoftware=false);
    Graphics(HWND window,int width,int height,float dpi,DeviceInit init);
    ~Graphics();
    bool software() const { return warp_; }
    size_t gpuBytes() const { return used_; }
    uint64_t localVideoBytes() const;
    size_t budget() const {return limit_;}
    const std::wstring& deviceName() const { return deviceName_; }
    const std::wstring& diagnostics() const { return diagnostics_; }
    float scale() const {return dpi_/96.f;}
    Box bounds() const { return {0,0,width_/scale(),height_/scale()}; }
    void resize(int width,int height,float dpi);
    void clear();
    void enableBackgroundUploads(std::function<void()> wake);
    std::array<bool,2> prepareDetails(const FramePtr& current,const FramePtr& other);
    void warm(const FramePtr&,bool uploadMissing=true);
    bool trimIdle(bool keepThumbs=false);
    void image(const Frame& f,Box dest,Box clip,const CubePtr& grade={},const CubePtr& monitor={},Projection map={});
    bool requestHistogram(const Frame& f,Box roi,const CubePtr& grade,uint64_t revision,int stride,Projection map={});
    bool pendingHistogram() const;
    std::optional<Histogram> collect(uint64_t revision,bool wait=false);
    void begin();
    void end();
    void present();
    void flush();
    void finish();
    FramePtr readback();
    void clip(Box r);
    void unclip();
    void dimOutside(const RegionFrame& image,Box frame,Ink color,float opacity);
    void fill(Box r,Ink c,float radius=0,float alpha=1);
    void stroke(Box r,Ink c,float width=1,float radius=0,float alpha=1);
    void line(float x1,float y1,float x2,float y2,Ink c,float width=1,float alpha=1);
    void dashedLine(Vec from,Vec to,Ink c,float width=1,float alpha=1);
    void circle(float x,float y,float radius,Ink c,float stroke=0,float alpha=1);
    void path(std::span<const Vec> pts,Ink c,float stroke=0,float alpha=1,bool closed=false);
    void text(std::wstring_view label,Box r,float size,Ink color,Align align=Align::Left,bool bold=false,
        float alpha=1,bool wrap=false,bool pathEllipsis=false);
    void editText(std::wstring_view value,Box r,float size,Ink color,Ink caretColor,Ink selectionColor,
        int caret,bool selectAll,bool centered=false);
    void thumb(const Frame&,Box dest,float alpha=1,Projection map={});
};
} // namespace c2
