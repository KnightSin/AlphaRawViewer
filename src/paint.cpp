#include "graphics.hpp"

namespace c2 {
namespace {
D2D1_RECT_F rect(Box b) {return {b.x,b.y,b.x+b.w,b.y+b.h};}
}
ID2D1SolidColorBrush* Graphics::ink(Ink c,float alpha) {
    brush_->SetColor(D2D1::ColorF(c,alpha));
    return brush_.Get();
}
void Graphics::clip(Box r) {
    paint_->PushAxisAlignedClip(rect(r),D2D1_ANTIALIAS_MODE_ALIASED);
}
void Graphics::unclip(){paint_->PopAxisAlignedClip();}
void Graphics::dimOutside(const RegionFrame& image,Box frame,Ink color,float opacity) {
    // Fill a single even-odd path. Separate translucent polygons can leave
    // bright antialiasing seams, especially at fractional display scales.
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    if(FAILED(factory_->CreatePathGeometry(&path))||FAILED(path->Open(&sink)))return;
    sink->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
    auto quad=[&](const RegionFrame& shape){
        float w=shape.box.w/2,h=shape.box.h/2;
        auto vertex=[&](float x,float y){auto p=shape.point(x,y);return Vec{p.x,p.y};};
        sink->BeginFigure(vertex(-w,-h),D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(vertex(w,-h));sink->AddLine(vertex(w,h));sink->AddLine(vertex(-w,h));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    };
    quad(image);quad({frame,0});
    if(SUCCEEDED(sink->Close())){
        paint_->FillGeometry(path.Get(),ink(color,opacity));
    }
}
void Graphics::fill(Box r,Ink c,float radius,float alpha) {
    if(!r.valid())return;
    if(radius) paint_->FillRoundedRectangle(D2D1::RoundedRect(rect(r),radius,radius),ink(c,alpha));
    else paint_->FillRectangle(rect(r),ink(c,alpha));
}
void Graphics::stroke(Box r,Ink c,float width,float radius,float alpha) {
    if(!r.valid()) return;
    if(radius) paint_->DrawRoundedRectangle(D2D1::RoundedRect(rect(r),radius,radius),ink(c,alpha),width);
    else paint_->DrawRectangle(rect(r),ink(c,alpha),width);
}
void Graphics::line(float x1,float y1,float x2,float y2,Ink c,float width,float alpha) {
    paint_->DrawLine({x1,y1},{x2,y2},ink(c,alpha),width);
}
void Graphics::dashedLine(Vec from,Vec to,Ink c,float width,float alpha) {
    if(!dash_){
        auto style=D2D1::StrokeStyleProperties();
        style.dashStyle=D2D1_DASH_STYLE_CUSTOM;
        constexpr float pattern[]{5.f,3.f};
        factory_->CreateStrokeStyle(&style,pattern,2,dash_.GetAddressOf());
    }
    paint_->DrawLine(from,to,ink(c,alpha),width,dash_.Get());
}
void Graphics::circle(float x,float y,float radius,Ink c,float width,float alpha) {
    D2D1_ELLIPSE shape{{x,y},radius,radius};
    if(width>0) paint_->DrawEllipse(shape,ink(c,alpha),width);
    else paint_->FillEllipse(shape,ink(c,alpha));
}
void Graphics::path(std::span<const Vec> pts,Ink c,float width,float alpha,bool closed) {
    if(pts.size()<2) return;
    ComPtr<ID2D1PathGeometry> shape;
    if(FAILED(factory_->CreatePathGeometry(&shape))) return;
    ComPtr<ID2D1GeometrySink> sink;
    if(FAILED(shape->Open(&sink))) return;
    sink->BeginFigure(pts.front(),width>0 ? D2D1_FIGURE_BEGIN_HOLLOW : D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLines(pts.data()+1,UINT32(pts.size()-1));
    sink->EndFigure(closed || width==0 ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    if(FAILED(sink->Close())) return;
    if(width>0) paint_->DrawGeometry(shape.Get(),ink(c,alpha),width);
    else paint_->FillGeometry(shape.Get(),ink(c,alpha));
}
IDWriteTextFormat* Graphics::textFormat(float size,Align align,bool bold,bool wrap,bool pathEllipsis){
    int key=int(std::round(size*4.f))*32+int(align)*2+bold+(wrap?8:0)+(pathEllipsis?16:0);
    auto& format=formats_[key];
    if(!format) {
        verify(write_->CreateTextFormat(L"Microsoft YaHei UI",nullptr,
            bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,size,L"zh-CN",&format),"字体");
        format->SetWordWrapping(wrap?DWRITE_WORD_WRAPPING_WRAP:DWRITE_WORD_WRAPPING_NO_WRAP);
        format->SetTextAlignment(align==Align::Left?DWRITE_TEXT_ALIGNMENT_LEADING:
            align==Align::Middle?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_TRAILING);
        format->SetParagraphAlignment(wrap?DWRITE_PARAGRAPH_ALIGNMENT_NEAR:DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        ComPtr<IDWriteInlineObject> dots;
        if(SUCCEEDED(write_->CreateEllipsisTrimmingSign(format.Get(),&dots))) {
            // Keep the last directory visible even when several paths share a long prefix.
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,pathEllipsis?L'\\':0u,pathEllipsis?1u:0u};
            format->SetTrimming(&trim,dots.Get());
        }
    }
    return format.Get();
}
void Graphics::text(std::wstring_view label,Box r,float size,Ink c,Align align,bool bold,float alpha,bool wrap,bool pathEllipsis) {
    if(label.empty()||!r.valid()) return;
    auto format=textFormat(size,align,bold,wrap,pathEllipsis);
    // Bounded four-way cache. Evict one label at a time instead of clearing
    // the entire grid when scrolling across a capacity boundary.
    if(label.size()<=192){
        if(textRuns_.empty())textRuns_.resize(512);
        auto hash=std::hash<std::wstring_view>{}(label)^std::hash<IDWriteTextFormat*>{}(format);
        auto& set=textRuns_[hash%textRuns_.size()];
        auto* slot=&set.front();
        for(auto& entry:set){
            if(entry.format==format && entry.w==r.w && entry.h==r.h && entry.label==label){
                entry.used=++textStamp_;
                paint_->DrawTextLayout({r.x,r.y},entry.layout.Get(),ink(c,alpha),D2D1_DRAW_TEXT_OPTIONS_CLIP);
                return;
            }
            if(entry.used<slot->used)slot=&entry;
        }
        ComPtr<IDWriteTextLayout> run;
        if(SUCCEEDED(write_->CreateTextLayout(label.data(),UINT32(label.size()),format,r.w,r.h,&run))){
            *slot={std::wstring(label),format,r.w,r.h,++textStamp_,std::move(run)};
            paint_->DrawTextLayout({r.x,r.y},slot->layout.Get(),ink(c,alpha),D2D1_DRAW_TEXT_OPTIONS_CLIP);
            return;
        }
    }
    paint_->DrawText(label.data(),UINT32(label.size()),format,rect(r),ink(c,alpha),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
void Graphics::editText(std::wstring_view value,Box r,float size,Ink color,Ink caretColor,Ink selectionColor,
    int caret,bool selectAll,bool centered){
    if(!r.valid())return;
    // A drawn insertion point does not change the measured string or get
    // ellipsized. Use the same glyph positions for the selection and caret.
    ComPtr<IDWriteTextLayout> layout;
    auto format=textFormat(size,Align::Left,centered,false,false);
    verify(write_->CreateTextLayout(value.empty()?L"":value.data(),UINT32(value.size()),
        format,16384,r.h,&layout),"编辑框排版");
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    float width=metrics.widthIncludingTrailingWhitespace;
    float pos=width,y=0;
    if(!selectAll&&caret>=0&&size_t(caret)<value.size()){
        DWRITE_HIT_TEST_METRICS hit{};
        layout->HitTestTextPosition(UINT32(caret),FALSE,&pos,&y,&hit);
    }
    float x=r.x+(centered?std::max(0.f,(r.w-width)/2):0)-std::max(0.f,pos+2-r.w);
    clip(r);
    if(selectAll&&width>0)fill({x,r.cy()-8,width,16},selectionColor,2);
    paint_->DrawTextLayout({x,r.y},layout.Get(),ink(color));
    fill({std::floor(x+pos),r.cy()-7.5f,1.5f,15},caretColor);
    unclip();
}

void Graphics::thumb(const Frame& f,Box dest,float alpha,Projection map) {
    if(!dest.valid()) return;
    size_t capacity=warp_?384:std::clamp<size_t>(limit_/(2*MiB),384,2048);
    auto it=thumbs_.find(f.serial);
    if(it==thumbs_.end()){
        while(recency_.size()>=capacity){
            thumbs_.erase(recency_.back());recency_.pop_back();
        }
        ComPtr<ID2D1Bitmap> bitmap;
        auto props=D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
        verify(paint_->CreateBitmap({UINT32(f.w),UINT32(f.h)},f.pixels.data(),UINT32(f.w)*4,&props,&bitmap),"缩略图");
        recency_.push_front(f.serial);
        it=thumbs_.emplace(f.serial,Small{std::move(bitmap),recency_.begin()}).first;
    }else recency_.splice(recency_.begin(),recency_,it->second.position);
    auto& cached=it->second;
    auto w=float(f.w),h=float(f.h);
    if(map!=Projection{}){
        auto o=map.project(0,0),x=map.project(1,0),y=map.project(0,1);
        D2D1_MATRIX_3X2_F old;paint_->GetTransform(&old);
        clip(dest);
        paint_->SetTransform(D2D1::Matrix3x2F((x.x-o.x)*dest.w,(x.y-o.y)*dest.h,
            (y.x-o.x)*dest.w,(y.y-o.y)*dest.h,dest.x+o.x*dest.w,dest.y+o.y*dest.h));
        paint_->DrawBitmap(cached.bitmap.Get(),D2D1::RectF(0,0,1,1),alpha,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        paint_->SetTransform(old);unclip();return;
    }
    float scale=std::max(dest.w/w,dest.h/h);
    Box src{(w-dest.w/scale)/2,(h-dest.h/scale)/2,dest.w/scale,dest.h/scale};
    paint_->DrawBitmap(cached.bitmap.Get(),rect(dest),alpha,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,rect(src));
}
} // namespace c2
