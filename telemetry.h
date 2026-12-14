// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <pdh.h>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <numeric>

struct Series {
    std::deque<double> ms;
    LONGLONG last=0;
    void add(LONGLONG t){
        if(last && t>last){
            ms.push_back(1000.*(t-last)/frequency());
            if(ms.size()>240)ms.pop_front();
        }
        last=t;
    }
    double low()const{
        if(ms.size()<100)return 0;
        auto a=ms;std::sort(a.begin(),a.end(),std::greater<double>());
        int n=int((a.size()+99)/100);
        return 1000.*n/std::accumulate(a.begin(),a.begin()+n,0.);
    }
};
struct Snapshot {
    int game=-1,display=-1,peak=-1,ram=-1,pages=-1;
    bool nearLimit=false;
    wstring gpu=L"Waiting for GPU counters";
    wstring advice(double input,double output,double ratio)const{
        if(ram>=0 && ram<1200 && pages>100)return L"Low RAM + page-ins. Check memory pressure first.";
        if(nearLimit)return L"VRAM above 92%. Check texture memory.";
        if(display>=94 && output<input*1.8)return L"1660 busy. Lower prediction resolution or multiplier.";
        if(ratio>0 && ratio<.90)return L"Slow mission clock. Extra frames cannot fix physics.";
        if(game>=94)return L"2060 busy. Lower source resolution could help.";
        if(peak>=90 && game>=0 && game<80 && input<45)return L"Possible CPU limit. Compare 30 mission seconds.";
        return L"Adaptive prediction ready.";
    }
};
// Optional NVIDIA driver library, loaded only from the Windows system directory.
struct Hardware {
    std::mutex mutex;
    std::condition_variable cv;
    Snapshot snap;
    bool done=false;
    std::thread task;
    Hardware():task([this]{run();}){}
    ~Hardware(){
        {std::lock_guard<std::mutex> l(mutex);done=true;}
        cv.notify_one();task.join();
    }
    Snapshot read(){std::lock_guard<std::mutex> l(mutex);return snap;}
    void run(){
        HMODULE lib=LoadLibraryExW(L"nvml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        struct Usage {unsigned gpu,memory;};
        struct Mem {unsigned long long total,free,used;};
        auto symbol=[&](const char* name){return lib?GetProcAddress(lib,name):nullptr;};
        auto init=(int(*)())symbol("nvmlInit_v2");
        auto close=(int(*)())symbol("nvmlShutdown");
        auto handle=(int(*)(unsigned,void**))symbol("nvmlDeviceGetHandleByIndex_v2");
        auto name=(int(*)(void*,char*,unsigned))symbol("nvmlDeviceGetName");
        auto util=(int(*)(void*,Usage*))symbol("nvmlDeviceGetUtilizationRates");
        auto mem=(int(*)(void*,Mem*))symbol("nvmlDeviceGetMemoryInfo");
        bool ok=init&&close&&handle&&name&&util&&mem&&!init();
        PDH_HQUERY q=nullptr;
        PdhOpenQueryW(nullptr,0,&q);
        auto add=[&](wstring s){PDH_HCOUNTER c=nullptr;if(q)PdhAddEnglishCounterW(q,s.c_str(),0,&c);return c;};
        auto pages=add(L"\\Memory\\Pages Input/sec");
        vector<PDH_HCOUNTER> cores;
        for(DWORD i=0;i<GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);i++)
            cores.push_back(add(L"\\Processor("+std::to_wstring(i)+L")\\% Processor Time"));
        auto value=[](PDH_HCOUNTER c){
            PDH_FMT_COUNTERVALUE v{};
            if(!c||PdhGetFormattedCounterValue(c,PDH_FMT_DOUBLE,nullptr,&v)||v.CStatus>1)return -1;
            return int(std::lround(v.doubleValue));
        };
        if(q)PdhCollectQueryData(q);
        for(;;){
            Snapshot s;
            if(q)PdhCollectQueryData(q);
            s.pages=value(pages);
            for(auto c:cores)s.peak=std::max(s.peak,value(c));
            MEMORYSTATUSEX st{};st.dwLength=sizeof(st);
            if(GlobalMemoryStatusEx(&st))s.ram=int(st.ullAvailPhys>>20);
            wstring line;
            for(unsigned i=0;ok && i<8;i++){
                void* dev=nullptr;char n[128]{};Usage u{};Mem v{};
                if(handle(i,&dev))break;
                if(name(dev,n,sizeof(n))||util(dev,&u)||mem(dev,&v))continue;
                const wchar_t* label=L"GPU";
                if(strstr(n,"2060")){s.game=int(u.gpu);label=L"2060";}
                if(strstr(n,"1660")){s.display=int(u.gpu);label=L"1660";}
                s.nearLimit|=v.total && v.used>.92*v.total;
                wchar_t part[100];
                swprintf_s(part,100,L"%ls %u%% %llu/%lluMiB  ",label,u.gpu,v.used>>20,v.total>>20);line+=part;
            }
            s.gpu=line.empty()?L"GPU counters unavailable":line;
            std::unique_lock<std::mutex> l(mutex);snap=s;
            if(cv.wait_for(l,std::chrono::seconds(1),[&]{return done;}))break;
        }
        if(q)PdhCloseQuery(q);
        if(ok)close();
        if(lib)FreeLibrary(lib);
    }
};
