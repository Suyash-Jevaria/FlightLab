// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
struct LoadGuard {
    int cap=4;
    void update(const Snapshot& s){
        cap=(s.display>=90 || s.nearLimit || (s.ram>=0&&s.ram<1000))?2:4;
    }
    static bool stalled(LONGLONG now,LONGLONG since){
        return since>0 && now-since>frequency()/2;
    }
};
inline bool flightWindow(HWND w){
    if(!w)return false;
    wchar_t title[96]{},kind[64]{};
    GetWindowTextW(w,title,96);GetClassNameW(w,kind,64);
    return wcscmp(title,L"Kerbal Space Program")==0 && wcscmp(kind,L"UnityWndClass")==0;
}

// Captured pair A,B. Submit intermediate images in order, then B.
// Late slots are dropped, never replayed in a burst.
struct PairSchedule {
    double step=0;
    int total=1,next=1;
    void begin(double stable,double actual,int hz,int factor){
        double gap=std::clamp(actual,stable*.82,stable*1.12);
        total=std::min(factor,std::max(1,int(gap*hz/1000.)));
        if(actual>stable*1.7||actual<stable*.53)total=1;
        step=gap/total;next=1;
    }
    // 0 waits, 1 emits a generated frame, 2 emits the latest real frame.
    int decide(double age,double since,double refresh){
        if(total==1)return 2;
        while(next<total && age>(next-.26)*step)++next;
        double due=(next-1)*step;
        if(age+.45<due || (since<refresh*.85 && age<total*step))return 0;
        return next<total?1:2;
    }
    float phase()const{return float(next)/total;}
};
