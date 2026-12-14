// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gpu.h"
#include "hud.h"

inline LRESULT CALLBACK overlayProc(HWND window,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_ERASEBKGND: return 1;
        case WM_CLOSE: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(window,msg,wp,lp);
}
struct Window {
    HWND hwnd=nullptr;
    Window()=default;
    Window(const Window&)=delete;
    ~Window() { if(hwnd) DestroyWindow(hwnd); }
};
struct Overlay {
    Window window;
    ComPtr<IDXGISwapChain2> chain;
    ComPtr<ID3D11Texture2D> buffer;
    ComPtr<ID3D11UnorderedAccessView> target;
    Handle latency;
    bool visible=false;
    bool permit=false;

    Overlay(Displays& displays,const Monitor& m,Gpu& g) {
        WNDCLASSW c{};
        c.lpfnWndProc=overlayProc;
        c.hInstance=GetModuleHandleW(nullptr);
        c.lpszClassName=L"TwinFrameOverlay";
        if(!RegisterClassW(&c) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)fail(L"Register overlay class");
        constexpr DWORD style=WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_TRANSPARENT|
            WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_NOREDIRECTIONBITMAP;
        RECT r=m.desc.DesktopCoordinates;
        HWND w=window.hwnd=CreateWindowExW(style,c.lpszClassName,L"TwinFrame",WS_POPUP,
            r.left,r.top,int(m.width()),int(m.height()),nullptr,nullptr,c.hInstance,nullptr);
        winCheck(w!=nullptr,L"Create overlay");
        winCheck(SetLayeredWindowAttributes(w,0,255,LWA_ALPHA),L"Set overlay opacity");
        winCheck(SetWindowDisplayAffinity(w,WDA_EXCLUDEFROMCAPTURE),
            L"Capture exclusion failed. Stopping to avoid feedback. Use Windows 10 2004+ or 11 with DWM.");
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width=m.width(); d.Height=m.height();
        d.Format=RGBA; d.SampleDesc.Count=1;
        d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT|DXGI_USAGE_UNORDERED_ACCESS;
        d.BufferCount=2;
        d.Scaling=DXGI_SCALING_STRETCH;
        d.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        d.AlphaMode=DXGI_ALPHA_MODE_IGNORE;
        d.Flags=DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        ComPtr<IDXGISwapChain1> sc;
        check(displays.factory->CreateSwapChainForHwnd(g.dev.Get(),w,&d,nullptr,nullptr,&sc),
            L"Create RGBA flip-discard UAV swap chain");
        check(displays.factory->MakeWindowAssociation(w,DXGI_MWA_NO_ALT_ENTER),L"Disable DXGI Alt+Enter");
        check(sc.As(&chain),L"Query IDXGISwapChain2");
        check(chain->SetMaximumFrameLatency(1),L"Set frame latency");
        latency.value=chain->GetFrameLatencyWaitableObject();
        if(!latency.value) fail(L"DXGI returned no frame latency waitable object");
        // DXGI rotates D3D11 buffer zero automatically on each flip.
        check(chain->GetBuffer(0,IID_PPV_ARGS(&buffer)),L"Get back buffer");
        check(g.dev->CreateUnorderedAccessView(buffer.Get(),nullptr,&target),L"Create back-buffer UAV");
        DWORD affinity=0;
        winCheck(GetWindowDisplayAffinity(w,&affinity),L"Cannot verify capture exclusion");
        if(affinity!=WDA_EXCLUDEFROMCAPTURE) fail(L"Capture exclusion unavailable. Windows 10 2004+ required.");
    }
    void topmost() {
        winCheck(SetWindowPos(window.hwnd,HWND_TOPMOST,0,0,0,0,
            SWP_NOSIZE|SWP_NOMOVE|SWP_NOACTIVATE|SWP_SHOWWINDOW),L"Show topmost overlay");
        visible=true;
    }
    void hide() {
        if(visible) ShowWindow(window.hwnd,SW_HIDE);
        visible=false;
    }
    bool wait(DWORD timeout) {
        if(!permit) {
            DWORD s=WaitForSingleObject(latency.value,timeout);
            if(s==WAIT_TIMEOUT) return false;
            winCheck(s==WAIT_OBJECT_0,L"Wait for swap chain");
            permit=true;
        }
        return true;
    }
    bool present(UINT sync=1,bool display=true) {
        if(!permit) fail(L"No DXGI frame slot available");
        if(display && !visible) topmost();
        HRESULT hr=chain->Present(sync,0);
        permit=false;
        check(hr,L"Present");
        return hr==S_OK;
    }
};

struct Capture {
    Gpu& g;
    const Monitor& monitor;
    ComPtr<IDXGIOutputDuplication> duplication;
    vector<RECT> dirty;
    Capture(Gpu& device,const Monitor& m):g(device),monitor(m) {}
    void open() {
        duplication.Reset();
        DXGI_OUTPUT_DESC d{};
        check(monitor.output->GetDesc(&d),L"Read monitor description");
        if(!d.AttachedToDesktop || !EqualRect(&d.DesktopCoordinates,&monitor.desc.DesktopCoordinates))
            fail(L"Display layout changed. Restart and select the monitor with --list.");
        ComPtr<IDXGIOutput5> out5;
        HRESULT hr=monitor.output.As(&out5);
        if(SUCCEEDED(hr))
            hr=out5->DuplicateOutput1(g.dev.Get(),0,1,&BGRA,&duplication);
        if(FAILED(hr)) {
            ComPtr<IDXGIOutput1> out1;
            check(monitor.output.As(&out1),L"Query IDXGIOutput1");
            check(out1->DuplicateOutput(g.dev.Get(),duplication.ReleaseAndGetAddressOf()),
                L"Desktop Duplication failed. Run locally on an unlocked desktop. Check other capture apps.");
        }
        DXGI_OUTDUPL_DESC desc{};
        duplication->GetDesc(&desc);
        if(desc.Rotation!=DXGI_MODE_ROTATION_IDENTITY && desc.Rotation!=DXGI_MODE_ROTATION_UNSPECIFIED)
            fail(L"Rotated desktop capture is unsupported. Choose a landscape, unrotated output.");
        if(desc.ModeDesc.Width!=monitor.width() || desc.ModeDesc.Height!=monitor.height() ||
           desc.ModeDesc.Format!=BGRA)
            fail(L"Expected matching BGRA8 desktop. Turn off HDR and restart after a mode change.");
    }
    // Always release the acquired surface, including pointer-only events and error paths.
    LONGLONG acquire(Texture& dest,UINT ms) {
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> resource;
        HRESULT hr=duplication->AcquireNextFrame(ms,&info,&resource);
        if(hr==DXGI_ERROR_WAIT_TIMEOUT) return 0;
        check(hr,L"AcquireNextFrame");
        struct Lease {
            IDXGIOutputDuplication* dup;
            ~Lease(){ if(dup) dup->ReleaseFrame(); }
            void finish() {
                auto* ptr=std::exchange(dup,nullptr);
                check(ptr->ReleaseFrame(),L"ReleaseFrame");
            }
        } lease{duplication.Get()};
        LONGLONG stamp=0;
        if(info.LastPresentTime.QuadPart && info.TotalMetadataBufferSize) {
            size_t count=(size_t(info.TotalMetadataBufferSize)+sizeof(RECT)-1)/sizeof(RECT);
            if(dirty.size()<count) dirty.resize(count);
            UINT bytes=0;
            check(duplication->GetFrameDirtyRects(UINT(dirty.size()*sizeof(RECT)),dirty.data(),&bytes),
                L"GetFrameDirtyRects");
            if(bytes>=sizeof(RECT)) {
                ComPtr<ID3D11Texture2D> frame;
                check(resource.As(&frame),L"Query desktop texture");
                g.ctx->CopyResource(dest.tex.Get(),frame.Get());
                stamp=info.LastPresentTime.QuadPart;
            }
        }
        resource.Reset();
        lease.finish();
        return stamp;
    }
};

struct Hotkeys {
    const char* keys="FMVQH";
    Hotkeys(bool active=true) {
        if(!active){keys="";return;}
        for(int i=0;keys[i];++i)
            if(!RegisterHotKey(nullptr,i+1,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,UINT(keys[i]))) {
                DWORD err=GetLastError();
                fail(wstring(L"Cannot register Ctrl+Alt+")+wchar_t(keys[i])+
                    (err==ERROR_ACCESS_DENIED?L". Run in a regular interactive desktop session.":
                     L". Check for conflicting hotkeys."),
                    HRESULT_FROM_WIN32(err));
            }
        RegisterHotKey(nullptr,6,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,UINT('L'));
    }
    ~Hotkeys() { if(*keys)UnregisterHotKey(nullptr,6); for(int i=0;keys[i];++i) UnregisterHotKey(nullptr,i+1); }
};
