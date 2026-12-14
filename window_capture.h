// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gpu.h"
#include <roapi.h>
#include <winstring.h>
#ifdef __MINGW32__
// MinGW declares both IReference<byte> and IReference<boolean> for unsigned char.
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#endif
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.capture.h>
#include <windows.foundation.h>
#include <d3d11_4.h>
#include <memory>

extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*,IInspectable**);
struct SurfaceAccess : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID,void**)=0;
};
inline constexpr IID surfaceId={0xa9b3d012,0x3df2,0x4ee3,{0xb8,0xd1,0x86,0x95,0xf4,0x57,0xd3,0xc1}};
namespace wc=ABI::Windows::Graphics::Capture;
namespace wf=ABI::Windows::Foundation;
namespace wx=ABI::Windows::Graphics::DirectX;

template<class T> inline ComPtr<T> factoryFor(const wchar_t* name) {
    HSTRING_HEADER header{}; HSTRING h{};
    check(WindowsCreateStringReference(name,UINT(wcslen(name)),&header,&h),L"Capture class name");
    ComPtr<T> out;
    check(RoGetActivationFactory(h,IID_PPV_ARGS(&out)),L"Windows Graphics Capture is unavailable. Use Desktop mode.");
    return out;
}
template<class T> inline void closeRuntime(ComPtr<T>& ptr){
    if(ptr){
        ComPtr<wf::IClosable> closable;
        if(SUCCEEDED(ptr.As(&closable)))closable->Close();
        ptr.Reset();
    }
}

// Poll a free-threaded, two-surface pool. The newest available frame wins.
// Windows owns the capture surfaces. Only the private D3D texture survives this call.
struct GameCapture {
    ComPtr<wx::Direct3D11::IDirect3DDevice> runtimeDevice;
    ComPtr<wc::IGraphicsCaptureItem> item;
    ComPtr<wc::IDirect3D11CaptureFramePool> pool;
    ComPtr<wc::IGraphicsCaptureSession> session;
    Gpu& g;
    HWND source;
    UINT w,h;
    GameCapture(Gpu& gpu,HWND window,UINT width,UINT height):g(gpu),source(window),w(width),h(height) {
        auto interop=factoryFor<IGraphicsCaptureItemInterop>(L"Windows.Graphics.Capture.GraphicsCaptureItem");
        check(interop->CreateForWindow(window,IID_PPV_ARGS(&item)),L"Window capture failed. Try Desktop mode.");
        ABI::Windows::Graphics::SizeInt32 size{};
        check(item->get_Size(&size),L"Measure game window");
        if(UINT(size.Width)!=w || UINT(size.Height)!=h) fail(L"Set the game to borderless at the monitor resolution.");
        ComPtr<IDXGIDevice> dx;check(g.dev.As(&dx),L"Get DXGI device");
        ComPtr<IInspectable> wrapper;
        check(CreateDirect3D11DeviceFromDXGIDevice(dx.Get(),&wrapper),L"Wrap D3D device");
        check(wrapper.As(&runtimeDevice),L"Get capture device");
        ComPtr<ID3D11Multithread> lock;
        if(SUCCEEDED(g.ctx.As(&lock)))lock->SetMultithreadProtected(TRUE);
        auto statics=factoryFor<wc::IDirect3D11CaptureFramePoolStatics2>(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool");
        check(statics->CreateFreeThreaded(runtimeDevice.Get(),static_cast<wx::DirectXPixelFormat>(BGRA),2,size,&pool),L"Create capture pool");
        check(pool->CreateCaptureSession(item.Get(),&session),L"Create game capture");
        ComPtr<wc::IGraphicsCaptureSession2> withCursor;
        if(SUCCEEDED(session.As(&withCursor)))withCursor->put_IsCursorCaptureEnabled(false);
        check(session->StartCapture(),L"Start window capture. Try Desktop mode.");
    }
    ~GameCapture(){closeRuntime(session);closeRuntime(pool);}
    LONGLONG take(Texture& dest){
        ComPtr<wc::IDirect3D11CaptureFrame> frame;
        check(pool->TryGetNextFrame(&frame),L"Read game frame");
        if(!frame)return 0;
        ComPtr<wc::IDirect3D11CaptureFrame> newer;
        if(SUCCEEDED(pool->TryGetNextFrame(&newer)) && newer){closeRuntime(frame);frame=std::move(newer);}
        ABI::Windows::Graphics::SizeInt32 size{};
        wf::TimeSpan ts{};
        check(frame->get_ContentSize(&size),L"Read frame size");
        check(frame->get_SystemRelativeTime(&ts),L"Read capture time");
        if(UINT(size.Width)!=w || UINT(size.Height)!=h){closeRuntime(frame);return 0;}
        {
            ComPtr<wx::Direct3D11::IDirect3DSurface> surf;
            check(frame->get_Surface(&surf),L"Read frame surface");
            ComPtr<SurfaceAccess> access;
            check(surf->QueryInterface(surfaceId,reinterpret_cast<void**>(access.GetAddressOf())),L"Read surface interface");
            ComPtr<ID3D11Texture2D> texture;
            check(access->GetInterface(IID_PPV_ARGS(&texture)),L"Get game texture");
            D3D11_TEXTURE2D_DESC d{};texture->GetDesc(&d);
            if(d.Width<w || d.Height<h || d.Format!=BGRA)fail(L"Unexpected game texture. Use SDR and restart.");
            D3D11_BOX box{0,0,0,w,h,1};
            g.ctx->CopySubresourceRegion(dest.tex.Get(),0,0,0,0,texture.Get(),0,&box);
        }
        closeRuntime(frame);
        return ts.Duration;
    }
};
