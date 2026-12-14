// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#include "flight.h"
#include "images.h"
constexpr int W=384,H=216;
Image scene(int frame,int dx,int dy,bool alt){
    Image im(W,H);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        double u=x-(alt?196:187)-dx*frame,v=y-(alt?100:112)-dy*frame;
        double sky=16*sin(x*.055+y*.13)+9*sin(y*.36-x*.1);
        double r=47+sky,g=86+sky,b=132+sky;
        if(u<0 && u>-144){
            double t=-u/144;
            double core=v-(3+9*t)*sin(.092*u+frame*.72)*t;
            double a=exp(-core*core/(36+420*t))*pow(1-t,.48);
            a*=.85+.12*sin(u*.23+frame*1.35+v*.5);
            r+=(255-r)*a;g+=(211-116*t-g)*a;b+=(94-62*t-b)*a;
        }
        if((u>=0&&u<115&&fabs(v)<12)||(u>24&&u<30&&fabs(v)<40)||
           (u>=40&&u<98&&fabs(v-31*sin(.22*frame))<2)){
            double c=alt?150+56*sin(.16*u)+28*sin(.033*u*u)+14*cos(.75*v):(((int(u)/11)&1)?220:70);
            r=c;g=.94*c;b=.84*c;
        }
        if(x>145 && x<245 && y>67 && y<83)r=g=b=((x/3+y/5)&1)?244:11;
        auto p=&im.bgra[4*(y*W+x)];
        p[0]=Byte(b);p[1]=Byte(g);p[2]=Byte(r);p[3]=255;
    }
    return im;
}
int main(){
 try{
    check(RoInitialize(RO_INIT_MULTITHREADED),L"COM");Images io;
    Gpu g(Adapter{nullptr,L"Offline WARP"});
    for(UINT scale:{75u,100u}){
        FlightPass pass(g,W,H,W,H,scale);auto out=g.make(W,H,RGBA);
        for(int i:{4,8,12,16,3,7,11,15}){
            bool alt=(i%2)==1;
            int dy=i>=15?0:i-(alt?2:0);
            auto a=scene(-1,i,dy,alt),b=scene(1,i,dy,alt),truth=scene(0,i,dy,alt);
            pass.pipe.reset();
            g.ctx->UpdateSubresource(pass.now.tex.Get(),0,nullptr,a.bgra.data(),W*4,0);
            pass.prepare();std::swap(pass.now,pass.prior);
            g.ctx->UpdateSubresource(pass.now.tex.Get(),0,nullptr,b.bgra.data(),W*4,0);
            pass.compare();
            int summary=-1;
            while((summary=pass.change.get())<0)Sleep(1);
            pass.classify(summary);
            pass.prepare();pass.renderAt(out.uav.Get(),.5f,false);
            auto mid=readTexture(g,out);
            if(i==12&&scale==100){io.save(L"build/motion-mid.png",mid);io.save(L"build/motion-ideal.png",truth);}
            double err[3]={};int n[3]={},bad[3]={};
            for(int y=55;y<169;y++)for(int x=15;x<360;x++){
                int k=(x>146&&x<244&&y>68&&y<82)?2:x<187?0:1;
                for(int j=0;j<3;j++){
                    int h=4*(y*W+x)+j;
                    int d=abs(int(mid.bgra[h])-truth.bgra[h]);err[k]+=d;bad[k]+=d>65;++n[k];
                }
            }
            printf("%u%% shift %d plume %.3f (%d) edge %.3f (%d) HUD %.3f\n",scale,i,err[0]/n[0],bad[0],err[1]/n[1],bad[1],err[2]/n[2]);
            if(!std::isfinite(err[1]))return 2;
        }
    }
 }catch(Failure f){fwprintf(stderr,L"%ls %lx\n",f.message.c_str(),f.code);return 1;}
}
