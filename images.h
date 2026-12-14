// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gpu.h"

struct Image {
    UINT w,h;
    vector<Byte> bgra;
    Image(UINT width,UINT height):w(width),h(height) {
        if(!w || !h || w>16384 || h>16384) fail(L"Image dimensions must be between 1 and 16384");
        bgra.resize(size_t(w)*h*4);
    }
};
struct Images {
    ComPtr<IWICImagingFactory> factory;
    Images() {
        check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&factory)),L"Create WIC factory");
    }
    Image load(const wchar_t* file) {
        ComPtr<IWICBitmapDecoder> decoder;
        check(factory->CreateDecoderFromFilename(file,nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,
            &decoder),L"WIC cannot open input image");
        ComPtr<IWICBitmapFrameDecode> frame;
        check(decoder->GetFrame(0,&frame),L"Decode input frame");
        UINT w,h;
        check(frame->GetSize(&w,&h),L"Read image size");
        Image im(w,h);
        ComPtr<IWICFormatConverter> cv;
        check(factory->CreateFormatConverter(&cv),L"WIC converter");
        check(cv->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,
            nullptr,0,WICBitmapPaletteTypeCustom),L"Convert input to BGRA");
        check(cv->CopyPixels(nullptr,w*4,UINT(im.bgra.size()),im.bgra.data()),L"Read image pixels");
        return im;
    }
    void save(const wstring& file,Image& im) {
        ComPtr<IWICStream> stream;
        check(factory->CreateStream(&stream),L"Create PNG stream");
        check(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE),L"Open output PNG for writing");
        ComPtr<IWICBitmapEncoder> enc;
        check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&enc),L"Create PNG encoder");
        check(enc->Initialize(stream.Get(),WICBitmapEncoderNoCache),L"Initialize PNG");
        ComPtr<IWICBitmapFrameEncode> frame;
        check(enc->CreateNewFrame(&frame,nullptr),L"Create PNG frame");
        check(frame->Initialize(nullptr),L"Initialize PNG frame");
        check(frame->SetSize(im.w,im.h),L"Set PNG dimensions");
        WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;
        check(frame->SetPixelFormat(&format),L"Set PNG format");
        if(!IsEqualGUID(format,GUID_WICPixelFormat32bppBGRA)) fail(L"PNG encoder rejected BGRA");
        check(frame->WritePixels(im.h,im.w*4,UINT(im.bgra.size()),im.bgra.data()),L"Write PNG");
        check(frame->Commit(),L"Finish PNG frame");
        check(enc->Commit(),L"Finish PNG file");
        wprintf(L"Wrote %ls\n",file.c_str());
    }
};

inline void upload(Pipeline& p,const Image& im) {
    p.gpu.ctx->UpdateSubresource(p.input().tex.Get(),0,nullptr,im.bgra.data(),im.w*4,0);
    p.commit();
}
inline Image readTexture(Gpu& g,Texture& target) {
    D3D11_TEXTURE2D_DESC d{};
    target.tex->GetDesc(&d);
    d.Usage=D3D11_USAGE_STAGING; d.BindFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(g.dev->CreateTexture2D(&d,nullptr,&staging),L"Create readback resource");
    g.ctx->CopyResource(staging.Get(),target.tex.Get());
    Image im(target.w,target.h);
    D3D11_MAPPED_SUBRESOURCE m{};
    check(g.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m),L"Map shader output");
    for(UINT y=0;y<target.h;++y) {
        auto row=static_cast<Byte*>(m.pData)+y*m.RowPitch;
        auto dst=im.bgra.data()+y*target.w*4;
        for(UINT x=0;x<target.w*4;x+=4) {
            dst[x]=row[x+2]; dst[x+1]=row[x+1]; dst[x+2]=row[x]; dst[x+3]=row[x+3];
        }
    }
    g.ctx->Unmap(staging.Get(),0);
    return im;
}
inline Image readFrame(Pipeline& p,float time) {
    auto target=p.gpu.make(p.w,p.h,RGBA);
    p.render(target.uav.Get(),time,false);
    return readTexture(p.gpu,target);
}
inline void interpolate(Gpu& g,const wchar_t* pathA,const wchar_t* pathB,const wstring& prefix) {
    Images io;
    Image a=io.load(pathA),b=io.load(pathB);
    if(a.w!=b.w || a.h!=b.h) fail(L"Input images must have the same dimensions");
    Pipeline p(g,a.w,a.h);
    upload(p,a); upload(p,b);
    auto mid=readFrame(p,0.5f);
    io.save(prefix+L"_mid.png",mid);
}

// Deterministic test scene with textured tiles. The second image moves 32 px right
// and 16 px down. Odd dimensions exercise partial blocks and WIC row pitches.
inline Image pattern(int dx,int dy) {
    Image im(641,361);
    for(UINT y=0;y<im.h;++y) for(UINT x=0;x<im.w;++x) {
        UINT u=x+64-dx,v=y+64-dy;
        uint32_t r=(u/9u)*0x85ebca6bu^(v/9u)*0xc2b2ae35u;
        r=(r^(r>>16))*0x7feb352du; r^=r>>15;
        auto pixel=im.bgra.data()+4*(y*im.w+x);
        pixel[0]=Byte(r); pixel[1]=Byte(r>>8); pixel[2]=Byte(r>>16); pixel[3]=255;
    }
    return im;
}
inline void selfTest(Gpu& g,const wstring& prefix) {
    Images io;
    auto a=pattern(0,0), b=pattern(32,16), ideal=pattern(16,8);
    auto pathA=prefix+L"_a.png",pathB=prefix+L"_b.png";
    io.save(pathA,a); io.save(pathB,b);
    interpolate(g,pathA.c_str(),pathB.c_str(),prefix);
    auto mid=io.load((prefix+L"_mid.png").c_str());
    if(mid.w!=ideal.w || mid.h!=ideal.h) fail(L"Unexpected PNG dimensions");
    double error=0;
    for(UINT y=64;y<mid.h-64;++y) for(UINT x=64;x<mid.w-64;++x)
        for(UINT k=0;k<3;++k) {
            UINT idx=4*(y*mid.w+x)+k;
            error+=std::abs(int(mid.bgra[idx])-int(ideal.bgra[idx]));
        }
    error/=3.0*(mid.w-128)*(mid.h-128);
    wprintf(L"Midpoint interior mean channel error: %.4f / 255\n",error);
    if(error>3.0) fail(L"Translation check failed");
    Pipeline p(g,a.w,a.h);
    upload(p,a); upload(p,a);
    if(readFrame(p,0.5f).bgra!=a.bgra) fail(L"Static frame check failed");
    upload(p,b);
    if(readFrame(p,1.f).bgra!=b.bgra) fail(L"Real frame copy check failed");
    auto predicted=readFrame(p,1.5f),future=pattern(48,24);
    double predictionError=0;
    for(UINT y=80;y<future.h-80;y++) for(UINT x=96;x<future.w-96;x++)for(UINT c=0;c<3;c++){
        auto i=4*(y*future.w+x)+c;
        predictionError+=std::abs(int(predicted.bgra[i])-int(future.bgra[i]));
    }
    predictionError/=3.*(future.w-192)*(future.h-160);
    wprintf(L"Prediction interior mean channel error: %.4f / 255\n",predictionError);
    if(predictionError>3)fail(L"Forward prediction failed");
    wprintf(L"PASS: prediction, translation, static image, exact real-frame copy and WIC round trip.\n");
}
