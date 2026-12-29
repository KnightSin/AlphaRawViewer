#include "ui.hpp"

namespace c2 {
// A CPU surface is only needed before the first DXGI swap chain is ready.
// It shows the same selected file at the same coordinates, without waiting for
// the graphics driver or an expensive RAW demosaic to initialize.
bool PhotoView::firstFrame(HWND window,int width,int height,float scale) {
    scale_=scale;
    layout.arrange({0,0,width/scale,height/scale},m,gridSize_);
    updateImage();
    HDC output=GetDC(window);
    if(!output)return false;
    HDC dc=CreateCompatibleDC(output);
    BITMAPINFO back{};back.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    back.bmiHeader.biWidth=width;back.bmiHeader.biHeight=-height;
    back.bmiHeader.biPlanes=1;back.bmiHeader.biBitCount=32;back.bmiHeader.biCompression=BI_RGB;
    void* pixelsOut=nullptr;
    HBITMAP bitmap=CreateDIBSection(dc,&back,DIB_RGB_COLORS,&pixelsOut,nullptr,0);
    if(!dc||!bitmap){
        if(dc)DeleteDC(dc);if(bitmap)DeleteObject(bitmap);ReleaseDC(window,output);return false;
    }
    auto previous=SelectObject(dc,bitmap);
    auto pixels=[&](float v){return LONG(std::round(v*scale));};
    auto area=[&](Box b){return RECT{pixels(b.x),pixels(b.y),pixels(b.x+b.w),pixels(b.y+b.h)};};
    auto fill=[&](Box b,COLORREF color){
        auto r=area(b);SetDCBrushColor(dc,color);FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    };
    fill(layout.all,RGB(9,11,14));
    fill(layout.bar,RGB(18,21,26));
    fill(layout.bottom,RGB(18,21,26));
    if(layout.sidebar.valid())fill(layout.sidebar,RGB(21,24,30));
    if(layout.filters.valid())fill(layout.filters,RGB(18,21,26));
    if(layout.film.valid())fill(layout.film,RGB(16,18,23));
    HFONT font=CreateFontW(-pixels(13),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    auto priorFont=SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(208,217,232));
    auto text=[&](Box b,const std::wstring& title) {
        auto r=area(b);DrawTextW(dc,title.c_str(),int(title.size()),&r,
            DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
    };
    hits_.clear();
    text({15,0,163,layout.titleH},L"Alpha RAW Viewer");
    if(!fullscreen) {
        auto end=layout.bar.w;
        for(auto [cmd,title]:std::array{std::pair{Command::Close,L"×"},std::pair{Command::Maximize,L"□"},std::pair{Command::Minimize,L"—"}}) {
            end-=46;hit({end,0,46,layout.titleH},{cmd});
            text({end+17,0,29,layout.titleH},title);
        }
    }
    bool drew=false;
    auto p=m.display();
    if(m.frame && p && layout.image.valid() && !m.applied() && !m.state.grid) {
        auto frame=m.images.get(p,Quality::Fast).frame;
        if(!frame)frame=m.frame;
        auto dest=area(layout.image),clip=area(layout.canvas);
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=frame->w;info.bmiHeader.biHeight=-frame->h;
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        SaveDC(dc);
        IntersectClipRect(dc,clip.left,clip.top,clip.right,clip.bottom);
        SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
        int n=StretchDIBits(dc,dest.left,dest.top,dest.right-dest.left,dest.bottom-dest.top,
            0,0,frame->w,frame->h,frame->pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
        RestoreDC(dc,-1);
        drew=n>0;
        auto& exif=p->meta;
        text({15,layout.bar.h+1,layout.canvas.w-30,30},p->path.filename().native());
        if(layout.sidebar.valid()){
            text({layout.sidebar.x+14,layout.sidebar.y+12,layout.sidebar.w-28,28},
                std::format(L"{}     {}     ISO {}",exif.apertureText(),exif.shutterText(),exif.isoText()));
        }
        auto mark=m.mark();
        auto source=previewSource(*frame,p->meta.raw);
        text({14,layout.bottom.y,layout.bottom.w-28,layout.bottom.h},
            std::format(L"{} / {}    ·    {}    ·    原片只读     {}",m.index()+1,m.count(),source,
                mark.stars?std::to_wstring(mark.stars)+L" 星":L""));
    }else {
        text({15,layout.bottom.y,layout.bottom.w-28,layout.bottom.h},L"正在载入…");
    }
    bool ok=BitBlt(output,0,0,width,height,dc,0,0,SRCCOPY)!=FALSE;
    GdiFlush();
    SelectObject(dc,priorFont);DeleteObject(font);SelectObject(dc,previous);
    DeleteObject(bitmap);DeleteDC(dc);ReleaseDC(window,output);
    m.shown(drew&&ok);
    return drew&&ok;
}
} // namespace c2
