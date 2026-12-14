// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "desktop.h"
#include "telemetry.h"
#include "assistant.h"

struct Flight : Controls {
    std::mutex guard;
    wstring sensor,detail,recommendation;
    std::atomic<int> maxFactor{2},cpu{-1},avail{-1},pageIn{-1};
    std::atomic<bool> generation{true};
    std::atomic<double> inputLow{0},outputLow{0};
    UINT w=0,h=0,workScale=80;
    unsigned groups[5]{},fresh=0,synthetic=0,cuts=0,staticFrames=0,stalls=0,cancelled=0;
    void report(){
        wprintf(L"Real=%u generated=%u 1x=%u 2x=%u 3x=%u 4x=%u cut=%u still=%u gaps=%u cancelled=%u\n",
            fresh,synthetic,groups[1],groups[2],groups[3],groups[4],cuts,staticFrames,stalls,cancelled);
    }
};
struct Regulator{
    double ms=0,previous=0;
    int mult=1,candidate=0,stable=0;
    bool observe(double delta,int hz,int ceiling){
        if(delta<1 || delta>105 || (ms>0 && delta>std::max(ms*2.65,70.))){
            ms=previous=0;mult=1;stable=0;return false;
        }
        if(!ms)ms=delta;
        // Respond rapidly to sustained changes, reject a lone outlier.
        if((delta>ms*1.35 && previous>ms*1.35)||(delta<ms*.72 && previous<ms*.72))
            ms=(delta+previous)/2;
        else ms+=.24*(std::clamp(delta,ms*.55,ms*1.60)-ms);
        previous=delta;
        int demand=std::clamp(int(std::lround(ms*.1)),2,ceiling);
        int fit=std::max(1,int(std::floor(ms*hz*.001+.08)));
        demand=std::min(demand,fit);
        if(candidate!=demand){candidate=demand;stable=0;}
        if(++stable>=3 || mult==1 || fit<mult-1)mult=demand;
        mult=std::min(ceiling,mult);
        return true;
    }
};
struct FlightPass {
    Gpu& g;
    UINT w,h,W,H;
    bool reduced;
    Texture now,prior,warped;
    Pipeline pipe;
    ChangeCheck change;
    FlightPass(Gpu& gpu,UINT iw,UINT ih,UINT ow,UINT oh,UINT percent):
        g(gpu),w(iw),h(ih),W(ow),H(oh),reduced(iw==ow&&ih==oh&&percent<100),
        now(g.make(w,h,BGRA,false)),prior(g.make(w,h,BGRA,false)),
        warped(g.make(reduced?w*percent/100:w,reduced?h*percent/100:h,RGBA)),
        pipe(g,warped.w,warped.h,true),change(g){}
    void real(ID3D11UnorderedAccessView* dst){
        g.run(Scale,{W,H,w,h},W,H,dst,now);
    }
    void compare(){
        const UINT zeros[4]={};
        g.ctx->ClearUnorderedAccessViewUint(change.changes.uav.Get(),zeros);
        g.run(Compare,{w,h,128,72,0,1},128,72,change.changes.uav.Get(),prior,&now);
        g.ctx->CopyResource(change.result.Get(),change.changes.tex.Get());g.ctx->Flush();
        change.busy=true;
    }
    void classify(int summary){
        // Use the existing 128x72 comparison. Hysteresis limits switching on noisy frames.
        const int active=summary&16383;
        pipe.broadMotion=active>(pipe.broadMotion?3900:5100);
    }
    void prepare(){
        g.run(Scale,{pipe.w,pipe.h,w,h},pipe.w,pipe.h,pipe.input().uav.Get(),now);
        pipe.commit();
        g.ctx->Flush();
    }
    void predict(ID3D11UnorderedAccessView* dst,float amount,bool debug){
        renderAt(dst,1+amount,debug);
    }
    void renderAt(ID3D11UnorderedAccessView* dst,float phase,bool debug){
        // Estimate motion at reduced resolution but warp the original two captures.
        if(reduced && phase<1 && pipe.paired){
            auto& vectors=pipe.flow[0];
            g.run(Warp,{W,H,vectors.w,vectors.h,phase,UINT(debug)|(pipe.broadMotion?2u:0u),pipe.w,pipe.h},
                  W,H,dst,prior,&now,&vectors);
            return;
        }
        if(pipe.w==W&&pipe.h==H){pipe.render(dst,phase,debug);return;}
        pipe.render(warped.uav.Get(),phase,debug);
        g.run(Scale,{W,H,pipe.w,pipe.h,0,UINT(reduced&&!debug)},W,H,dst,warped,&now,&prior);
    }
};

inline void fly(Displays& d,const Monitor& mon,Gpu& g,Flight& f){
    bool test=f.testSource!=nullptr;
    int hz=refreshRate(mon);if(hz<20)hz=60;
    const auto freq=frequency();
    if(!f.w){f.w=mon.width();f.h=mon.height();}
    if(!test&&(f.w!=mon.width()||f.h!=mon.height()))fail(L"Live input must be one-to-one with display");
    FlightPass pass(g,f.w,f.h,mon.width(),mon.height(),f.workScale);
    Overlay out(d,mon,g);
    Hud hud(g,mon.width(),mon.height());
    Hotkeys keys(!test);
    TimerResolution precision;
    Hardware hw;
    Handle timer;timer.value=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_ALL_ACCESS);
    auto nap=[&](){
        LARGE_INTEGER delay{};delay.QuadPart=-5400;
        if(timer.value && SetWaitableTimer(timer.value,&delay,0,nullptr,nullptr,FALSE))WaitForSingleObject(timer.value,4);
        else Sleep(1);
    };
    GameWatch watch;
    std::unique_ptr<GameCapture> capture;
    Regulator governor;
    PairSchedule pair;
    bool blend=false;
    LoadGuard protection;
    LONGLONG deviceCheck=0;
    Meter meter;
    Rolling rolling;
    Controls stats;
    bool autoSelect=!test;
    Series input,output;
    bool enabled=test,debug=false,show=f.hud,generate=f.generation,have=false,waiting=false;
    int ceiling=f.maxFactor,m=1,inputs=0,page=0;
    LONGLONG begin=counter(),report=begin,last=0,arrival=0,pre=0;
    auto reset=[&]{
        out.hide();capture.reset();pass.pipe.reset();pass.change.busy=false;
        governor={};meter={};rolling={};input={};output={};
        m=1;inputs=0;last=arrival=0;have=waiting=false;blend=false;pre=0;report=counter();
    };
    auto present=[&](bool predicted){
        hud.show=show;hud.draw(out.buffer.Get(),mon.width(),mon.height());
        if(out.present(1,!test)){
            auto t=counter();
            meter.submit(out.chain.Get(),predicted);output.add(t);
            if(predicted)f.synthetic++;else f.fresh++;
            if(test){
                f.samples.push_back(t);
                if(!predicted&&f.samples.size()>40)f.realAge.push_back(t-arrival);
            }
        }
    };
    if(!test){
        wprintf(L"Idle. Focus an existing borderless window and press Ctrl+Alt+F.\n"
                L"F pause/resume | H HUD | M maximum multiplier | L generation | V tint | Q quit\n");
        fflush(stdout);
    }
    f.state=Controls::Paused;
    while(!f.stop){
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            if(msg.message==WM_QUIT)return;
            if(msg.message==WM_HOTKEY){
                switch(msg.wParam){
                    case 1:autoSelect=false;enabled=!enabled;reset();break;
                    case 2:ceiling=ceiling==4?2:ceiling+1;f.maxFactor=ceiling;break;
                    case 3:debug=!debug;break;
                    case 4:return;
                    case 5:show=!show;f.hud=show;break;
                    case 6:blend=false;generate=!generate;f.generation=generate;pass.pipe.reset();break;

                }
            }else{TranslateMessage(&msg);DispatchMessageW(&msg);}
        }
        auto now=counter();
        if(test&&now-begin>=freq*f.seconds)break;
        if(!test && (watch.exited() || (watch.last&&!IsWindow(watch.last))))break;
        if(autoSelect && flightWindow(GetForegroundWindow())){
            if(watch.match(mon,3)){enabled=true;autoSelect=false;}
        }
        HWND target=test?f.testSource:enabled?watch.match(mon,3):nullptr;
        if(!target){
            f.state=enabled?Controls::Waiting:Controls::Paused;
            if(capture)reset();
            if(enabled&&!watch.last){enabled=false;wprintf(L"Selection refused. Use a display-sized borderless window.\n");}
            MsgWaitForMultipleObjectsEx(0,nullptr,65,QS_ALLINPUT,MWMO_INPUTAVAILABLE);continue;
        }
        if(!capture){
            f.clearReadings();
            f.state=Controls::Running;
            capture=std::make_unique<GameCapture>(g,target,f.w,f.h);report=counter();
            hud.refresh(1,false,0,0,0,0,0,false,false);
            continue;
        }
        if(!test && now-deviceCheck>=freq/4){
            deviceCheck=now;
            HRESULT reason=g.dev->GetDeviceRemovedReason();
            if(FAILED(reason) || ((waiting||pass.change.busy) && LoadGuard::stalled(now,arrival))){
                out.hide();
                fail(L"Graphics device lost or frame queue stalled. Capture stopped. Leave prediction off.",
                    FAILED(reason)?reason:HRESULT_FROM_WIN32(ERROR_TIMEOUT));
            }
        }
        if(out.visible||test)meter.sample(out.chain.Get());
        if(now-report>=freq/2){
            bool dx=!test&&meter.available&&meter.shown>0;
            rolling.add(double(now-report)/freq,inputs,meter,dx);stats.mult=m;
            rolling.read(stats,hz,0,dx);auto sys=hw.read();
            double low=input.low(),outLow=output.low();
            wchar_t line[220];
            swprintf_s(line,220,L"Input %5.1f ms | 1%% low %.1f | Output low %.1f | Max %dx",
                input.ms.empty()?0.:input.ms.back(),low,outLow,ceiling);
            if(!test)protection.update(sys);
            wstring hint=!generate?L"Real frames only. Ctrl+Alt+L enables generation.":
                stats.generated>0?L"Buffered interpolation active.":
                L"Waiting for motion and a free display slot.";
            wprintf(L"%.2fs capture=%d generated=%d %ls=%d %dx | %ls | %ls | hotCPU=%d%% free=%dMiB pageIn=%d/s | %ls | %ls\n",
                double(now-begin)/freq,int(stats.captured),int(stats.generated),stats.measured?L"observed":L"sent",
                int(stats.shown),m,line,sys.gpu.c_str(),sys.peak,sys.ram,sys.pages,hint.c_str(),L"");fflush(stdout);
            f.mult=m;f.captured=stats.captured.load();f.shown=stats.shown.load();f.generated=stats.generated.load();
            f.inputLow=low;f.outputLow=outLow;f.cpu=sys.peak;f.avail=sys.ram;f.pageIn=sys.pages;
            f.measured=stats.measured.load();f.updated=GetTickCount64();
            {std::lock_guard<std::mutex> lock(f.guard);
                f.sensor=sys.gpu;f.detail=line;f.recommendation=hint;}
            hud.extra=(page/6)%2?sys.gpu:wstring(line);
            hud.advice=hint;
            hud.quick=false;
            hud.refresh(m,debug,stats.captured,stats.shown-stats.generated,stats.generated,stats.shown,
                std::min(hz,int(stats.target)),stats.measured,true,stats.p95x10*.1);
            if(out.visible&&!(++page%2))out.topmost();
            inputs=0;meter.next();report=now;
        }
        if(!waiting&&!pass.change.busy){
            // The native cursor and click positions are never transformed.
            auto stamp=capture->take(pass.prior);
            if(stamp && stamp>last){
                std::swap(pass.now,pass.prior);
                arrival=counter();
                double delta=(stamp-last)*.0001;
                bool valid=last&&governor.observe(delta,hz,std::min(ceiling,protection.cap));
                if(!valid){pass.pipe.reset();if(last)f.stalls++;}
                m=generate&&valid?governor.mult:1;
                last=stamp;++inputs;input.add(llround(double(stamp)*freq/1e7));
                pair.begin(valid?governor.ms:16.,valid?delta:16.,hz,m);
                m=pair.total;
                waiting=true;blend=false;
                if(have&&m>1)pass.compare();
                else {
                    pass.pipe.reset();
                    if(generate&&(!have||!valid))pass.prepare();
                    f.groups[1]++;
                }
            }
        }
        if(pass.change.busy){
            int code=pass.change.get();
            if(code<0){nap();continue;}
            pass.classify(code);
            bool still=(code&16383)<3,cut=(code>>14)>1800;
            if(!generate||cut||still||(counter()-arrival)*1000./freq>pair.step*.70){
                f.cuts+=cut;f.staticFrames+=still;pass.pipe.reset();
            }else{
                pass.prepare();
                blend=pass.pipe.paired;
            }
            if(!blend){m=1;f.groups[1]++;}else f.groups[m]++;
        }
        if(waiting){
            auto choose=[&](){
                auto t=counter();
                return blend&&generate?pair.decide((t-arrival)*1000./freq,pre?(t-pre)*1000./freq:1e6,1000./hz):2;
            };
            if(!choose()){nap();continue;}
            if(!out.wait(1))continue;
            if(!test&&GetForegroundWindow()!=target){reset();continue;}
            int action=choose();
            if(!action){nap();continue;}
            if(action==1){
                pass.renderAt(out.target.Get(),pair.phase(),debug);
                present(true);++pair.next;
            }else{
                pass.real(out.target.Get());present(false);
                waiting=false;have=true;blend=false;
            }
            pre=counter();continue;
        }
        if(arrival&&counter()-arrival>freq/3 && out.visible)out.hide();
        nap();
    }
    out.hide();
}
