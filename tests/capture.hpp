#pragma once
#include "ui.hpp"
#include <wincodec.h>
namespace test {
using namespace c2;
inline void capture(const Frame& frame, const fs::path& path) {
    ComPtr<IWICImagingFactory> factory;
    verify(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)),"WIC");
    ComPtr<IWICStream> stream;
    verify(factory->CreateStream(&stream),"PNG stream");
    verify(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE),"PNG output");
    ComPtr<IWICBitmapEncoder> encoder;
    verify(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder),"PNG encoder");
    verify(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache),"PNG start");
    ComPtr<IWICBitmapFrameEncode> out;
    verify(encoder->CreateNewFrame(&out,nullptr),"PNG frame");
    verify(out->Initialize(nullptr),"PNG init");
    verify(out->SetSize(frame.w,frame.h),"PNG size");
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;
    verify(out->SetPixelFormat(&format),"PNG format");
    if(format!=GUID_WICPixelFormat32bppBGRA)throw Problem("unexpected pixel format");
    auto pixels=frame.pixels;
    for(size_t i=3;i<pixels.size();i+=4)pixels[i]=255;
    verify(out->WritePixels(frame.h,frame.w*4,UINT(pixels.size()),pixels.data()),"PNG pixels");
    verify(out->Commit(),"PNG frame end");
    verify(encoder->Commit(),"PNG end");
}
} // namespace test
