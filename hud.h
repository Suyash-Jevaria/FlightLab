// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gpu.h"

// Rasterize a small opaque label once per sample. Copy it to the back buffer
// after the warp, so it never goes through motion estimation or color blending.
struct Hud {
    static constexpr int W=520,H=134;
    wstring extra,advice;
    Gpu& gpu;
    Texture tile;
    HDC dc=nullptr;
    HBITMAP bmp=nullptr;
    HGDIOBJ oldBmp=nullptr;
    UINT* bits=nullptr;
    HFONT big=nullptr,medium=nullptr,small=nullptr;
    bool show=true,quick=false;
    UINT right,top;
    explicit Hud(Gpu& g,UINT w,UINT h):gpu(g),tile(g.make(W,H,RGBA,false)),
        right(w>W+18?w-W-18:0),top(h>H+18?18:0) {
        dc=CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=W;info.bmiHeader.biHeight=-H;
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        void* mem=nullptr;
        bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&mem,nullptr,0);
        bits=static_cast<UINT*>(mem);
        if(!dc || !bmp || !bits) fail(L"Create FPS label");
        oldBmp=SelectObject(dc,bmp);
        SetBkMode(dc,TRANSPARENT);
        auto font=[](int pixels,int weight) {
            return CreateFontW(-pixels,0,0,0,weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        };
        big=font(26,FW_BOLD);medium=font(18,FW_SEMIBOLD);small=font(15,FW_NORMAL);
        refresh(2,false,0,0,0,0,0,false,false);
    }
    Hud(const Hud&)=delete;
    ~Hud(){
        if(dc) {SelectObject(dc,oldBmp);DeleteDC(dc);}
        DeleteObject(bmp);DeleteObject(big);DeleteObject(medium);DeleteObject(small);
    }
    void text(int x,int y,HFONT f,COLORREF color,const wchar_t* str){
        auto prev=SelectObject(dc,f);
        SetTextColor(dc,color); TextOutW(dc,x,y,str,int(wcslen(str)));
        SelectObject(dc,prev);
    }
    void refresh(int mult,bool debug,int in,int real,int generated,int shown,int target,
                 bool haveStats,bool sampled=true,double slowMs=0) {
        const auto mint=RGB(95,239,196),yellow=RGB(255,202,104),white=RGB(246,249,255);
        auto accent=sampled && (!haveStats || shown+3<target)?yellow:mint;
        std::fill_n(bits,W*H,0x000d1521u);
        wchar_t line[128];
        swprintf_s(line,128,L"FLIGHT LAB   %dx%ls",mult,debug?L"   TINT":quick?L"   LOW LAG":L"");
        text(17,9,medium,white,line);
        if(sampled){
            swprintf_s(line,128,L"%d FPS",shown);
            text(390,2,big,accent,line);
            swprintf_s(line,128,L"%d captured    %d real + %d generated / sec",in,real,generated);
            text(17,32,medium,white,line);
            if(haveStats && slowMs>0)
                swprintf_s(line,128,L"DXGI shown    /    Target %d FPS    /    P95 gap %.1f ms",target,slowMs);
            else swprintf_s(line,128,L"%ls    /    Target %d FPS    /    Ctrl+Alt+H to hide",
                         haveStats?L"DXGI shown":L"Submitted",target);
            text(17,55,small,RGB(173,194,218),line);
        } else text(17,39,medium,accent,L"Measuring frame rate...");
        text(17,79,small,white,extra.c_str());
        text(17,103,small,mint,advice.c_str());
        GdiFlush();
        // GDI uses BGRA, swap chain expects RGBA.
        for(int i=0;i<W*H;++i) {
            UINT v=bits[i];
            bits[i]=i%W<4?(0xff000000u|accent):
               (0xff000000u|((v&255)<<16)|(v&0xff00)|((v>>16)&255));
        }
        gpu.ctx->UpdateSubresource(tile.tex.Get(),0,nullptr,bits,W*4,0);
    }
    void draw(ID3D11Texture2D* buffer,UINT w,UINT h){
        if(show && w>=W && h>=H)
            gpu.ctx->CopySubresourceRegion(buffer,0,right,top,0,tile.tex.Get(),0,nullptr);
    }
};

// Count each new DXGI presentation ID only once. Map displayed IDs back to
// the actual item type, not an estimate based on the requested multiplier.
struct Meter {
    struct Item {UINT id=0;bool generated=false;};
    Item sent[32]{};
    UINT last=0,refresh=0;
    int shown=0,synth=0,out=0,interpolated=0,spacing[6]{};
    int gaps[256]{},gapCount=0;
    double p95(UINT hz) const {
        if(!hz || !gapCount)return 0;
        int remaining=(gapCount*95+99)/100;
        for(int i=1;i<256;++i) if((remaining-=gaps[i])<=0)return 1000.0*i/hz;
        return 0;
    }
    bool available=false;
    void submit(IDXGISwapChain2* chain,bool generated){
        ++out; if(generated)++interpolated;
        UINT id=0;
        if(SUCCEEDED(chain->GetLastPresentCount(&id))) sent[id%32]={id,generated};
    }
    void sample(IDXGISwapChain2* chain){
        DXGI_FRAME_STATISTICS st{};
        if(FAILED(chain->GetFrameStatistics(&st)) || !st.PresentCount || st.PresentCount==last) return;
        if(last) {
            UINT diff=st.PresentRefreshCount-refresh;
            ++spacing[std::min(5u,diff)];
            if(diff>0 && diff<256){++gaps[diff];++gapCount;}
        }
        last=st.PresentCount;refresh=st.PresentRefreshCount;
        auto& item=sent[last%32];
        if(item.id!=last) return;
        available=true;
        ++shown;
        if(item.generated)++synth;
    }
    void next(){
        shown=synth=out=interpolated=0;
        for(int& n:spacing)n=0;
        for(int& n:gaps)n=0;
        gapCount=0;
    }
};
