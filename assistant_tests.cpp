// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#include "app.h"
#include <cassert>
int main(){
    Snapshot s;LoadGuard guard;Regulator governor;
    for(int i=0;i<5000;i++){
        s.nearLimit=i<2500;s.display=i<1000?99:-1;
        s.ram=i<1500?750:3000;s.pages=900;
        guard.update(s);assert(guard.cap==(i<2500?2:4));
        assert(governor.observe(40,180,guard.cap));
        assert(governor.mult>=2 && governor.mult<=guard.cap);
    }
    assert(!governor.observe(270,180,2));
    assert(governor.observe(42,180,2)&&governor.mult==2);
    assert(LoadGuard::stalled(frequency()*2,frequency()));
    assert(!LoadGuard::stalled(frequency()+1,frequency()));
    puts("PASS 5000 pressure samples, missing counters, 2x availability, gap recovery, stall trigger");
    PairSchedule p;
    p.begin(40,40,180,2);
    assert(p.decide(1,20,5.56)==1 && p.phase()==.5f);
    ++p.next;assert(!p.decide(5,4,5.56));assert(p.decide(20,19,5.56)==2);
    p.begin(40,40,180,2);
    assert(p.decide(25,20,5.56)==2);
    p.begin(28,80,180,2);assert(p.total==1);
    unsigned mids=0;
    for(int i=1;i<=10000;i++){
        double interval=27+(i%15);
        p.begin(33,interval,180,2+i%3);
        int real=0;double prev=-1000;float phase=0;
        for(double t=i%8;t<100;t+=.5){
            int action=p.decide(t,t-prev,1000./180);
            if(action==1){
                assert(p.phase()>phase&&p.phase()<1&&t-prev>=4.7);
                phase=p.phase();++p.next;prev=t;mids++;
            }
            if(action==2){++real;break;}
        }
        assert(real==1);
    }
    printf("PASS 10000 jittered frame pairs, %u ordered intermediate slots, gap and late-frame bypass\\n",mids);
}
