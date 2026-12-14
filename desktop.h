// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "surfaces.h"
#include "window_capture.h"
#include <atomic>
#include <mmsystem.h>

inline LONGLONG counter(){LARGE_INTEGER v;QueryPerformanceCounter(&v);return v.QuadPart;}
inline LONGLONG frequency(){LARGE_INTEGER v;QueryPerformanceFrequency(&v);return v.QuadPart;}
inline int refreshRate(const Monitor& m){
    DEVMODEW mode{};mode.dmSize=sizeof(mode);
    return EnumDisplaySettingsW(m.desc.DeviceName,ENUM_CURRENT_SETTINGS,&mode) && mode.dmDisplayFrequency>1
        ?int(mode.dmDisplayFrequency):0;
}
struct TimerResolution{
    bool ok=timeBeginPeriod(1)==TIMERR_NOERROR;
    ~TimerResolution(){if(ok)timeEndPeriod(1);}
};
struct Controls {
    // A separate UI thread owns the launcher. Only the render worker touches DXGI.
    enum State { Idle,Starting,Waiting,Running,Paused,Recovering,Ended };
    std::atomic<int> state{Idle},mult{2},captured{0},shown{0},generated{0},p95x10{0},target{0};
    std::atomic<bool> stop{false},enabled{false},hud{true},measured{false};
    std::atomic<ULONGLONG> updated{0};
    bool steady=false;
    std::atomic<bool> quick{false};
    vector<LONGLONG> realAge;
    HWND testSource=nullptr;    // isolated benchmark input
    int seconds=0;              // zero in production
    vector<LONGLONG> samples;
    void clearReadings(){
        captured=shown=generated=p95x10=target=0;
        measured=false;updated=0;
    }
};

// Evenly distribute physical display refreshes. At 180 Hz, 45 * 2 gets
// exactly 2 ticks per output. 45 * 3 uses a repeating 1/1/2 sequence.
struct Cadence {
    int hz,carry=0;
    UINT advance(int target){
        if(!target || hz<target || hz>target*4) return 1;
        carry+=hz;
        int n=carry/target;carry%=target;
        return UINT(std::clamp(n,1,4));
    }
};
struct Rolling {
    struct Slice { double dt=0;int in=0,out=0,gen=0,sent=0,interpolated=0;bool valid=false;int gaps[256]{}; };
    Slice slices[6]{};
    int pos=0;
    void add(double dt,int inputs,const Meter& m,bool measured){
        auto& t=slices[pos++%6]; t.dt=dt;t.in=inputs;
        t.out=m.shown;t.gen=m.synth;t.sent=m.out;t.interpolated=m.interpolated;t.valid=measured;
        std::copy_n(m.gaps,256,t.gaps);
    }
    void read(Controls& c,int hz,int cap,bool measured)const{
        double dt=0; int n=0,out=0,g=0,gaps[256]{},total=0;
        for(auto& t:slices){
            if(t.dt && !t.valid)measured=false;
            dt+=t.dt;n+=t.in;out+=t.out;g+=t.gen;
            for(int j=1;j<256;j++){gaps[j]+=t.gaps[j];total+=t.gaps[j];}
        }
        if(dt<=0)return;
        if(!measured){
            out=g=0;
            for(auto& t:slices){out+=t.sent;g+=t.interpolated;}
        }
        int p95=0;
        if(hz && total && measured){
            int q=(total*95+99)/100;
            for(int j=1;j<256;j++)if((q-=gaps[j])<=0){p95=int(std::lround(j*10000.0/hz));break;}
        }
        c.measured=measured;c.p95x10=p95;c.captured=int(std::lround(n/dt));c.shown=int(std::lround(out/dt));
        c.generated=int(std::lround(g/dt));
        c.target=(cap?cap:c.captured.load())*c.mult.load();
        c.updated=GetTickCount64();
    }
};
struct GameWatch {
    HWND last=nullptr;
    DWORD pid=0;
    HWND match(const Monitor& m,int){
        HWND w=GetForegroundWindow();
        if(!w || (last && w!=last) || w==GetShellWindow() || w==GetDesktopWindow() ||
            IsIconic(w) || !IsWindowVisible(w) || MonitorFromWindow(w,MONITOR_DEFAULTTONULL)!=m.desc.Monitor)return nullptr;
        RECT r{};POINT origin{};DWORD id=0;GetWindowThreadProcessId(w,&id);
        if(!id||id==GetCurrentProcessId()||(last&&pid!=id)||!GetClientRect(w,&r)||
            UINT(r.right)!=m.width()||UINT(r.bottom)!=m.height()||!ClientToScreen(w,&origin)||
            origin.x!=m.desc.DesktopCoordinates.left||origin.y!=m.desc.DesktopCoordinates.top)return nullptr;
        last=w;pid=id;return w;
    }
    bool exited()const{
        DWORD id=0;if(last)GetWindowThreadProcessId(last,&id);
        return last&&id!=pid;
    }
};

struct ChangeCheck {
    Gpu& gpu;
    Texture changes;
    ComPtr<ID3D11Texture2D> result;
    bool busy=false;
    explicit ChangeCheck(Gpu& g):gpu(g),changes(g.make(1,1,DXGI_FORMAT_R32_UINT)){
        D3D11_TEXTURE2D_DESC d{};changes.tex->GetDesc(&d);
        d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(g.dev->CreateTexture2D(&d,nullptr,&result),L"Create change check");
    }
    int get(){
        D3D11_MAPPED_SUBRESOURCE map{};
        HRESULT hr=gpu.ctx->Map(result.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return -1;
        check(hr,L"Read change check");int count=int(*static_cast<UINT*>(map.pData));
        gpu.ctx->Unmap(result.Get(),0);busy=false;return count;
    }
};
