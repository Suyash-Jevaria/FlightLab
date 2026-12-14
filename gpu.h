// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shellapi.h>
#include <d3d11.h>
#include <dxgi1_5.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>
#include <stdexcept>
#include <chrono>

using Microsoft::WRL::ComPtr;
using std::wstring;
using std::vector;
using Byte = unsigned char;
constexpr DXGI_FORMAT BGRA = DXGI_FORMAT_B8G8R8A8_UNORM;
constexpr DXGI_FORMAT RGBA = DXGI_FORMAT_R8G8B8A8_UNORM;
inline UINT divUp(UINT n, UINT d) { return (n+d-1)/d; }

struct Failure { HRESULT code; wstring message; };
[[noreturn]] inline void fail(const wstring& why, HRESULT hr=E_FAIL) {
    throw Failure{hr,why};
}
inline void check(HRESULT hr, const wchar_t* where) {
    if (FAILED(hr)) fail(where,hr);
}
inline void winCheck(BOOL ok, const wchar_t* where) {
    if (!ok) {
        DWORD e=GetLastError();
        fail(where,e ? HRESULT_FROM_WIN32(e) : E_FAIL);
    }
}
struct Handle {
    HANDLE value=nullptr;
    Handle()=default;
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    ~Handle() { if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value); }
};

struct Adapter {
    ComPtr<IDXGIAdapter1> ptr;
    wstring name;
};
struct Monitor {
    UINT adapter;
    ComPtr<IDXGIOutput> output;
    DXGI_OUTPUT_DESC desc;
    bool primary;
    UINT width() const { return UINT(desc.DesktopCoordinates.right-desc.DesktopCoordinates.left); }
    UINT height() const { return UINT(desc.DesktopCoordinates.bottom-desc.DesktopCoordinates.top); }
};
struct Displays {
    ComPtr<IDXGIFactory2> factory;
    vector<Adapter> adapters;
    vector<Monitor> monitors;
    int primary=-1;
    Displays() {
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),L"CreateDXGIFactory1");
        for(UINT i=0;;++i) {
            ComPtr<IDXGIAdapter1> a;
            auto hr=factory->EnumAdapters1(i,&a);
            if(hr==DXGI_ERROR_NOT_FOUND) break;
            check(hr,L"EnumAdapters1");
            DXGI_ADAPTER_DESC1 ad{};
            check(a->GetDesc1(&ad),L"GetDesc1");
            if(ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            UINT index=UINT(adapters.size());
            adapters.push_back({a,ad.Description});
            for(UINT j=0;;++j) {
                ComPtr<IDXGIOutput> o;
                hr=a->EnumOutputs(j,&o);
                if(hr==DXGI_ERROR_NOT_FOUND) break;
                check(hr,L"EnumOutputs");
                DXGI_OUTPUT_DESC d{};
                check(o->GetDesc(&d),L"Get output description");
                if(!d.AttachedToDesktop || !d.Monitor) continue;
                MONITORINFO mi{}; mi.cbSize=sizeof(mi);
                winCheck(GetMonitorInfoW(d.Monitor,&mi),L"GetMonitorInfo");
                bool mainDisplay=(mi.dwFlags & MONITORINFOF_PRIMARY)!=0;
                if(mainDisplay) primary=int(monitors.size());
                monitors.push_back({index,o,d,mainDisplay});
            }
        }
    }
    void list() const {
        for(UINT i=0;i<adapters.size();++i)
            wprintf(L"GPU %u   %ls\n",i,adapters[i].name.c_str());
        for(UINT i=0;i<monitors.size();++i) {
            auto& m=monitors[i];
            wprintf(L"Monitor %u   %ls  %ux%u  GPU %u  %ls%ls\n",i,m.desc.DeviceName,
                    m.width(),m.height(),m.adapter,adapters[m.adapter].name.c_str(),
                    m.primary?L"  (primary)":L"");
        }
    }
};

struct Texture {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11UnorderedAccessView> uav;
    UINT w=0,h=0;
};
struct Params {
    UINT w,h,gw,gh;
    float t=0;
    UINT debug=0, pad0=0,pad1=0;
};
static_assert(sizeof(Params)==32);
enum Kernel { Luma, Reduce, Coarse, Fine, Refine, Warp, Compare, Scale, Camera, Count };

struct Gpu {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Buffer> params;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11ComputeShader> kernels[Count];

    explicit Gpu(const Adapter& gpu) {
        wprintf(L"D3D11 device on %ls\n",gpu.name.c_str());
        if(gpu.name.find(L"GTX 1660")==wstring::npos)
            wprintf(L"WARNING: This is not the GTX 1660. Use --list to check display ownership.\n");
        D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
        check(D3D11CreateDevice(gpu.ptr.Get(),gpu.ptr?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_WARP,nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,&level,1,D3D11_SDK_VERSION,&dev,nullptr,&ctx),
            L"Create D3D11 feature-level 11 device");
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth=sizeof(Params); bd.Usage=D3D11_USAGE_DEFAULT;
        bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(dev->CreateBuffer(&bd,nullptr,&params),L"Create constants");
        D3D11_SAMPLER_DESC sd{};
        sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        sd.MaxAnisotropy=1; sd.MaxLOD=D3D11_FLOAT32_MAX;
        check(dev->CreateSamplerState(&sd,&sampler),L"Create bilinear sampler");
        ctx->CSSetConstantBuffers(0,1,params.GetAddressOf());
        ctx->CSSetSamplers(0,1,sampler.GetAddressOf());
        compile();
    }
    void compile() {
        wchar_t path[32768];
        DWORD n=GetModuleFileNameW(nullptr,path,32768);
        if(!n || n>=32768) fail(L"Cannot find program directory");
        wstring dir(path,n);
        wstring file=dir.substr(0,dir.find_last_of(L"\\/")+1)+L"motion.hlsl";
        Handle f;
        f.value=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        vector<char> source;
        if(f.value==INVALID_HANDLE_VALUE) {
            auto res=FindResourceW(nullptr,MAKEINTRESOURCEW(200),MAKEINTRESOURCEW(10));
            if(!res)fail(L"Missing embedded shaders and motion.hlsl");
            auto data=static_cast<const char*>(LockResource(LoadResource(nullptr,res)));
            if(!data)fail(L"Read embedded shader source");
            source.assign(data,data+SizeofResource(nullptr,res));
        }else{
        DWORD bytes=GetFileSize(f.value,nullptr),read=0;
        if(!bytes || bytes>1024*1024) fail(L"Invalid shader file size");
        source.resize(bytes);
        winCheck(ReadFile(f.value,source.data(),bytes,&read,nullptr),L"Read motion.hlsl");
        if(read!=bytes) fail(L"Incomplete read of motion.hlsl");
        }
        const char* names[Count]={"LUMA","REDUCE","COARSE","FINE","REFINE","WARP","COMPARE","SCALE","CAMERA"};
        for(int k=0;k<Count;++k) {
            D3D_SHADER_MACRO defines[]={{names[k],"1"},{nullptr,nullptr}};
            ComPtr<ID3DBlob> code,log;
            HRESULT hr=D3DCompile(source.data(),source.size(),"motion.hlsl",defines,nullptr,
                "main","cs_5_0",D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0,&code,&log);
            if(log) fprintf(stderr,"%s: %s\n",names[k],(const char*)log->GetBufferPointer());
            check(hr,L"D3DCompile failed");
            check(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),
                   nullptr,&kernels[k]),L"Create compute shader");
        }
    }
    Texture make(UINT w,UINT h,DXGI_FORMAT format,bool writable=true) {
        Texture r;
        r.w=w; r.h=h;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w; d.Height=h; d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=format;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|(writable?D3D11_BIND_UNORDERED_ACCESS:0);
        check(dev->CreateTexture2D(&d,nullptr,&r.tex),L"Create GPU texture");
        check(dev->CreateShaderResourceView(r.tex.Get(),nullptr,&r.srv),L"Create SRV");
        if(writable) check(dev->CreateUnorderedAccessView(r.tex.Get(),nullptr,&r.uav),L"Create UAV");
        return r;
    }
    void run(Kernel k,Params p,UINT width,UINT height,ID3D11UnorderedAccessView* dst,
             const Texture& a,const Texture* b=nullptr,const Texture* c=nullptr,const Texture* d=nullptr) {
        ID3D11ShaderResourceView* inputs[]={a.srv.Get(),b?b->srv.Get():nullptr,c?c->srv.Get():nullptr,d?d->srv.Get():nullptr};
        ctx->UpdateSubresource(params.Get(),0,nullptr,&p,0,0);
        ctx->CSSetShader(kernels[k].Get(),nullptr,0);
        ctx->CSSetShaderResources(0,4,inputs);
        ctx->CSSetUnorderedAccessViews(0,1,&dst,nullptr);
        if(k==Coarse) ctx->Dispatch(width,height,1);
        else ctx->Dispatch(divUp(width,8),divUp(height,8),1);
        ID3D11ShaderResourceView* empty[4]{};
        ID3D11UnorderedAccessView* none=nullptr;
        ctx->CSSetUnorderedAccessViews(0,1,&none,nullptr);
        ctx->CSSetShaderResources(0,4,empty);
    }
};

struct Pipeline {
    Gpu& gpu;
    UINT w,h;
    struct Frame { Texture rgb,y[3]; } frames[2];
    Texture raw[3],flow[3],camera;
    int current=0;
    bool ready=false, paired=false, broadMotion=false;
    Pipeline(Gpu& g,UINT width,UINT height,bool scaled=false):gpu(g),w(width),h(height) {
        camera=g.make(1,1,DXGI_FORMAT_R16G16_FLOAT);
        for(auto& f:frames) f.rgb=g.make(w,h,scaled?RGBA:BGRA,scaled);
        for(int i=0;i<3;++i) {
            width=divUp(width,2); height=divUp(height,2);
            for(auto& f:frames) f.y[i]=g.make(width,height,DXGI_FORMAT_R16_FLOAT);
            for(Texture* field:{&raw[i],&flow[i]})
                *field=g.make(divUp(width,8),divUp(height,8),DXGI_FORMAT_R16G16_FLOAT);
        }
    }
    void reset() { ready=paired=broadMotion=false; }
    // The caller owns this slot until commit(). No staging or CPU readback for live frames.
    Texture& input() { return frames[1-current].rgb; }
    void commit(bool defer=false) {
        current=1-current;
        paired=ready; ready=true;
        if(!defer) estimate();
    }
    void estimate() {
        auto& next=frames[current];
        auto& prev=frames[1-current];
        for(int i=0;i<3;++i) {
            auto& src=i?next.y[i-1]:next.rgb;
            auto& dst=next.y[i];
            gpu.run(i?Reduce:Luma,{dst.w,dst.h,src.w,src.h},dst.w,dst.h,dst.uav.Get(),src);
        }
        if(!paired) return;
        if(broadMotion)gpu.run(Camera,{w,h,0,0},1,1,camera.uav.Get(),prev.rgb,&next.rgb);
        for(int i=2;i>=0;--i) {
            auto& a=prev.y[i]; auto& b=next.y[i];
            auto& out=raw[i];
            auto* parent=i<2?&flow[i+1]:nullptr;
            gpu.run(i==2?Coarse:Fine,{a.w,a.h,parent?parent->w:0,parent?parent->h:0,0,0,UINT(broadMotion),UINT(i==0)},
                out.w,out.h,out.uav.Get(),a,&b,parent,broadMotion&&i==0?&camera:nullptr);
            gpu.run(Refine,{a.w,a.h,out.w,out.h,0,0,UINT(broadMotion)},out.w,out.h,flow[i].uav.Get(),a,&b,&out);
        }
    }
    void render(ID3D11UnorderedAccessView* dst,float t,bool debug) {
        auto& b=frames[current].rgb;
        auto& a=paired?frames[1-current].rgb:b;
        gpu.run(Warp,{w,h,flow[0].w,flow[0].h,paired?t:1.f,UINT(debug)|(broadMotion?2u:0u)},w,h,dst,a,&b,&flow[0]);
    }
};
