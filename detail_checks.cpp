// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#include "flight.h"
#include "images.h"
#include <cassert>
constexpr int W=352,H=192;
struct Move {double x,y;};
static Image patternAt(double phase,Move m){
    Image im(W,H);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        double u=x-m.x*phase,v=y-m.y*phase;
        double r=109+21*sin(.076*u+.048*v)+11*cos(.23*u-.147*v);
        double g=r+19,b=r+33;
        if(v<69){
            // Natural fine texture with frequencies below Nyquist.
            double c=31*sin(1.76*u+.62*v)+18*cos(1.13*u-2.06*v)+9*sin(.32*u+2.35*v);
            r+=c;g+=c;b+=c;
        }else if(v<137){
            // Oblique lines, rivets and thin painted edges with subpixel coverage.
            double z=sin(u*.18+v*.071);
            double c=86*tanh(9*z)+32*tanh(5*sin(.55*v+u*.17));
            r=126+c;g=124+.87*c;b=110+.68*c;
        }
        if(x>=136&&x<208&&y>=145&&y<167)r=g=b=((x/2+y/5)&1)?235:19;
        auto dst=&im.bgra[4*(y*W+x)];
        dst[0]=Byte(b);dst[1]=Byte(g);dst[2]=Byte(r);dst[3]=255;
    }
    return im;
}
struct Metric{
    double diff=0,grad=0,ref=0,mis=0;
    int n=0,large=0;
    void add(const Image& mid,const Image& ideal,int x,int y){
        int k=(y*W+x)*4+1;
        auto val=[&](const Image& im,int z){return int(im.bgra[k+z]);};
        int d=abs(val(mid,0)-val(ideal,0));diff+=d;n++;large+=d>45;
        for(int j:{4,W*4}){
            double a=val(mid,0)-val(mid,j),b=val(ideal,0)-val(ideal,j);
            grad+=fabs(a);ref+=fabs(b);mis+=fabs(a-b);
        }
    }
    void print(const char* name){
        printf("%s MAE %.4f  detail %.2f%%  gradient error %.4f  large errors %.4f%%\n",
            name,diff/n,100*grad/ref,mis/(2*n),100.*large/n);
    }
};
int main(){try{
    check(RoInitialize(RO_INIT_MULTITHREADED),L"COM");Images io;
    Gpu g(Adapter{nullptr,L"Offline WARP"});
    FlightPass pass(g,W,H,W,H,100);
    auto out=g.make(W,H,RGBA);
    Metric texture,angles,sky;
    int id=0;
    for(Move m: {Move{3,1},Move{5,2},Move{7,3},Move{2.5,-3.5},Move{8.25,-1.5},Move{-5.25,2.25},Move{12,4},Move{0,0}}){
        auto a=patternAt(-.5,m),b=patternAt(.5,m);
        pass.pipe.reset();
        g.ctx->UpdateSubresource(pass.now.tex.Get(),0,nullptr,a.bgra.data(),W*4,0);
        pass.prepare();std::swap(pass.now,pass.prior);
        g.ctx->UpdateSubresource(pass.now.tex.Get(),0,nullptr,b.bgra.data(),W*4,0);
        pass.real(out.uav.Get());assert(readTexture(g,out).bgra==b.bgra);
        pass.compare();
            int summary=-1;
            while((summary=pass.change.get())<0)Sleep(1);
            pass.classify(summary);
            pass.prepare();
        for(float t:{.5f,.33333333f,.66666667f}){
            auto ideal=patternAt(t-.5,m);
            pass.renderAt(out.uav.Get(),t,false);auto mid=readTexture(g,out);
            if(m.x==0){assert(mid.bgra==b.bgra);continue;}
            if(id==0&&t==.5f){io.save(L"build/detail/frame.png",mid);io.save(L"build/detail/ideal.png",ideal);}
            for(int y=12;y<H-12;y++)for(int x=16;x<W-16;x++){
                if(y<62)texture.add(mid,ideal,x,y);
                if(y>75&&y<130)angles.add(mid,ideal,x,y);
                if(y>145&&(x<120||x>225))sky.add(mid,ideal,x,y);
                if(y>=147&&y<=164&&x>=139&&x<=204)assert(mid.bgra[(y*W+x)*4]==ideal.bgra[(y*W+x)*4]);
            }
        }
        ++id;
    }
    texture.print("Texture");angles.print("Edges");sky.print("Sky");
    puts("PASS original frame, static scene and stationary overlay fidelity");
}catch(Failure f){fwprintf(stderr,L"%ls %lx\n",f.message.c_str(),f.code);return 1;}}
