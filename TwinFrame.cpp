// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#include "desktop.h"
#include "images.h"
#include "app.h"
#include <shobjidl.h>

int run(int argc,wchar_t** argv){
    winCheck(SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) ||
        AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2),L"DPI awareness");
    Displays displays;
    if(argc==1 || (argc==2 && wstring(argv[1])==L"--arm")){
        SetCurrentProcessExplicitAppUserModelID(L"SuyashJevaria.TwinFrame.FlightLab");
        Handle one;one.value=CreateMutexW(nullptr,FALSE,L"Local\\TwinFrameFlightLab1");
        if(one.value && GetLastError()==ERROR_ALREADY_EXISTS){
            if(HWND old=FindWindowW(L"TwinFrameFlightLabPanel",nullptr)){ShowWindow(old,SW_RESTORE);SetForegroundWindow(old);}
            return 0;
        }
        Panel p(displays);return p.open(argc==2);
    }
    if(wstring(argv[1])==L"--list"){displays.list();return 0;}
    if(argc==5 && wstring(argv[1])==L"--pair"){
        if(displays.primary<0)fail(L"No primary monitor");
        Images io;
        Image a=io.load(argv[2]),b=io.load(argv[3]);
        const auto& m=displays.monitors.at(displays.primary);
        if(a.w!=b.w||a.h!=b.h||a.w>m.width()||a.h>m.height()||
           uint64_t(a.w)*m.height()!=uint64_t(a.h)*m.width())fail(L"Use two images matching the display aspect ratio");
        Gpu g(displays.adapters.at(m.adapter));
        FlightPass p(g,a.w,a.h,m.width(),m.height(),100);
        auto dst=g.make(m.width(),m.height(),RGBA);
        g.ctx->UpdateSubresource(p.now.tex.Get(),0,nullptr,a.bgra.data(),a.w*4,0);
        p.prepare();std::swap(p.prior,p.now);
        g.ctx->UpdateSubresource(p.now.tex.Get(),0,nullptr,b.bgra.data(),b.w*4,0);
        p.real(dst.uav.Get());auto real=readTexture(g,dst);
        io.save(wstring(argv[4])+L"_real.png",real);
        p.prepare();p.predict(dst.uav.Get(),.5f,false);auto extra=readTexture(g,dst);
        io.save(wstring(argv[4])+L"_predicted.png",extra);
        return 0;
    }
    if(argc==4 && wstring(argv[1])==L"--selftest"){
        int i=_wtoi(argv[2]);
        if(i<0||size_t(i)>=displays.adapters.size())fail(L"No such adapter");
        Gpu g(displays.adapters[i]);selfTest(g,argv[3]);return 0;
    }
    wprintf(L"TwinFrame Flight Lab by Suyash Jevaria | GPL-3.0-only\n--list | --selftest ADAPTER OUTPREFIX | --pair A.png B.png OUTPREFIX\n");
    return wstring(argv[1])==L"--help"?0:1;
}
int main() {
    int argc=0;
    auto args=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!args) return 1;
    if(argc>1 && wstring(args[1])!=L"--arm" && !GetConsoleWindow() && !GetStdHandle(STD_OUTPUT_HANDLE)){
        if(!AttachConsole(ATTACH_PARENT_PROCESS))AllocConsole();
        freopen("CONOUT$","w",stdout);freopen("CONOUT$","w",stderr);
    }
    HRESULT co=RoInitialize(RO_INIT_MULTITHREADED);
    int result=1;
    try {
        check(co,L"Initialize COM");
        result=run(argc,args);
    } catch(const Failure& e) {
        if(argc==1)MessageBoxW(nullptr,explain(e).c_str(),L"TwinFrame",MB_OK|MB_ICONERROR);
        wchar_t msg[512]{};
        if(e.code!=E_FAIL)
            FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,
                DWORD(e.code),0,msg,512,nullptr);
        fwprintf(stderr,L"ERROR: %ls (0x%08lX) %ls\n",e.message.c_str(),DWORD(e.code),msg);
    } catch(const std::exception& e) {
        fprintf(stderr,"ERROR: %s\n",e.what());
    }
    LocalFree(args);
    if(SUCCEEDED(co)) RoUninitialize();
    return result;
}
