// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
// TwinFrame. One entry point per compilation. All coordinates are pixel centered.
// Flow on each grid is a full interval displacement in pixels of that level.
cbuffer Params : register(b0) {
    uint2 sizePx;       // destination for downsample, luma for search, screen for warp
    uint2 grid;         // dimensions of input vector field, or input image on downsample
    float timeT;
    uint debugView;
    uint2 reserved;
};
SamplerState linearClamp : register(s0);
#ifdef COMPARE
Texture2D<float4> oldImage : register(t0);
Texture2D<float4> newImage : register(t1);
RWTexture2D<uint> countOut : register(u0);
[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID) {
    if(debugView!=0) {
        uint2 q=((id*2+1)*sizePx)/(2*grid);
        float3 delta=abs(oldImage[q].rgb-newImage[q].rgb);
        if(any(delta>0.003)) InterlockedAdd(countOut[uint2(0,0)],1u+(any(delta>0.26)?16384u:0u));
        return;
    }
    // Check the entire desktop, including small moving objects and odd borders.
    // Only a single integer is read back. Ignore alpha on the BGRA desktop.
    [loop] for(uint y=id.y; y<sizePx.y; y+=grid.y)
    [loop] for(uint x=id.x; x<sizePx.x; x+=grid.x) {
        uint2 q=uint2(x,y);
        if(any(oldImage[q].rgb!=newImage[q].rgb)) {
            InterlockedAdd(countOut[uint2(0,0)],1);
            return;
        }
    }
}
#endif
float luma(float3 rgb) { return dot(rgb, float3(0.2126, 0.7152, 0.0722)); }

#if defined(LUMA) || defined(REDUCE)
#ifdef LUMA
Texture2D<float4> source : register(t0);
float readY(uint2 p) { return luma(source[min(p, grid - 1)].rgb); }
#else
Texture2D<float> source : register(t0);
float readY(uint2 p) { return source[min(p, grid - 1)]; }
#endif
RWTexture2D<float> dest : register(u0);
[numthreads(8,8,1)]
void main(uint2 p : SV_DispatchThreadID) {
    if (any(p >= sizePx)) return;
    uint2 q = 2*p;
    dest[p] = 0.25 * (readY(q) + readY(q+uint2(0,1)) +
                      readY(q+uint2(1,0)) + readY(q+1));
}
#endif

#if defined(COARSE) || defined(FINE) || defined(REFINE)
Texture2D<float> Y0 : register(t0);
Texture2D<float> Y1 : register(t1);
RWTexture2D<float2> field : register(u0);
#endif

#ifdef COARSE
// All possible symmetric reads land on the half-texel grid from -8 to 15.
// Cache both 47x47 tiles once per block, using hardware bilinear filtering.
groupshared float tile0[2209], tile1[2209];
groupshared float scores[64];
groupshared int2 vectors[64];

bool better(float a, int2 v, float b, int2 old) {
    return a < b || (a == b && dot(v,v) < dot(old,old));
}
[numthreads(64,1,1)]
void main(uint2 block : SV_GroupID, uint lane : SV_GroupIndex) {
    float2 inv = rcp(float2(sizePx));
    [loop] for (uint i=lane; i<2209; i+=64) {
        float2 uv = (float2(block*8) - 7.5 + 0.5*float2(i%47,i/47))*inv;
        tile0[i] = Y0.SampleLevel(linearClamp,uv,0);
        tile1[i] = Y1.SampleLevel(linearClamp,uv,0);
    }
    GroupMemoryBarrierWithGroupSync();
    float best=1e10;
    int2 bestV=0;
    [loop] for (uint c=lane; c<289; c+=64) {
        int2 v = int2(c%17,c/17)-8;
        int delta = v.x + v.y*47;
        float sad=0,activity=0;
        [unroll] for (int y=0; y<8; ++y)
        [unroll] for (int x=0; x<8; ++x) {
            int k = (16 + y*2)*47 + 16 + x*2;
            float a=tile0[k-delta],b=tile1[k+delta];
            sad += abs(a-b);
            activity+=min(.25,min(abs(a-tile1[k-delta]),abs(b-tile0[k+delta])));
        }
        float cost = (sad-(reserved.x!=0?0:1.15)*activity)/64.0+.00016*(abs(v.x)+abs(v.y));
        if (better(cost,v,best,bestV)) { best=cost; bestV=v; }
    }
    scores[lane]=best;
    vectors[lane]=bestV;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint s=32; s>0; s>>=1) {
        if (lane<s) {
            float alt=scores[lane+s];
            int2 v=vectors[lane+s];
            if (better(alt,v,scores[lane],vectors[lane])) {
                scores[lane]=alt;
                vectors[lane]=v;
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (lane==0) field[block]=float2(vectors[0]);
}
#endif

#if defined(FINE) || defined(REFINE)
Texture2D<float2> prior : register(t2);
Texture2D<float2> camera : register(t3);
int2 offset9(uint i) { return int2(i%3,i/3)-1; }
float2 atBlock(int2 p) { return prior[clamp(p, int2(0,0), int2(grid)-1)]; }
float length1(float2 v) { return abs(v.x)+abs(v.y); }

float mad8(float2 center, float2 v) {
    float2 inv = rcp(float2(sizePx));
    float2 a=(center-v*0.5)*inv, b=(center+v*0.5)*inv;
    float total=0;
    [loop] for (int y=0; y<8; ++y) {
        [unroll] for (int x=0; x<8; ++x) {
            float2 d=float2(x,y)*inv;
            float left=Y0.SampleLevel(linearClamp,a+d,0),right=Y1.SampleLevel(linearClamp,b+d,0);
            total+=abs(left-right);
            if(reserved.x==0 && (x&3)==0 && (y&1)==0){
                float old=Y0.SampleLevel(linearClamp,b+d,0),now=Y1.SampleLevel(linearClamp,a+d,0);
                total-=5.0*min(.25,min(abs(old-right),abs(now-left)));
            }
        }
    }
    return total*(1.0/64.0);
}
void consider(float2 center, float2 v, float2 pred, inout float best, inout float2 win) {
    if (all(v==win) || all(v==0)) return; // zero was scored first
    float score=mad8(center,v)+0.0018*length1(v-pred);
    if (score<best) { best=score; win=v; }
}
[numthreads(8,8,1)]
void main(uint2 block : SV_DispatchThreadID) {
    if (any(block*8>=sizePx)) return;
    float2 center=float2(block*8)+0.5;
    float2 win=0;
    float best=mad8(center,0)*0.95-0.0005;
    if (best<=0 && all(atBlock(int2(block*grid/((sizePx+7)/8)))==0)) { field[block]=0; return; }
#ifdef FINE
    int2 parent=int2(block/2);
    float2 pred=2*atBlock(parent);
    if(reserved.x!=0 && reserved.y!=0){
        float2 pan=camera[uint2(0,0)];
        if(any(pan!=0)){
            float error=mad8(center,pan);
            if(error<best+.018){best=error-.018;win=pan;pred=pan;}
        }
    }
    consider(center,pred,pred,best,win);
    [loop] for (int i=0; i<9; ++i) {
        float2 v=2*atBlock(parent+offset9(i));
        if (any(v!=pred)) consider(center,v,pred,best,win);
    }
    [loop] for (int roundId=0; roundId<3; ++roundId) {
        float2 anchor=roundId==0?pred:win;
        float stepSize=roundId==2 ? 0.5 : roundId==0 ? 2.0 : 1.0;
        [loop] for (int j=0; j<9; ++j)
            if (j!=4) consider(center,anchor+stepSize*offset9(j),pred,best,win);
    }
#else
    // L1 vector median (medoid). It is a prediction, never an unconditional filter.
    float2 n[9];
    [unroll] for (int i=0; i<9; ++i) n[i]=atBlock(int2(block)+offset9(i));
    float minimum=1e10;
    float2 pred=0;
    [unroll] for (int j=0; j<9; ++j) {
        float sum=0;
        [unroll] for (int k=0; k<9; ++k) sum+=length1(n[j]-n[k]);
        if (sum<minimum) { minimum=sum; pred=n[j]; }
    }
    consider(center,pred,pred,best,win);
    [loop] for (int m=0; m<9; ++m)
        if (any(n[m]!=pred)) consider(center,n[m],pred,best,win);
#endif
    field[block]=win;
}
#endif

#ifdef CAMERA
// Estimate one optional pan candidate using a sparse grid on the two originals.
// The 1x1 output stays on the device. Local matches can still win.
Texture2D<float4> cameraA:register(t0);
Texture2D<float4> cameraB:register(t1);
RWTexture2D<float2> panResult:register(u0);
groupshared float panCosts[256];
groupshared int2 panOffsets[256];
[numthreads(256,1,1)]
void main(uint lane:SV_GroupIndex){
    float cost=1e7; int2 win=0;
    int2 extent=int2(sizePx)-1;
    [loop] for(uint k=lane;k<1089;k+=256){
        int2 offset=int2(k%33,k/33)-16;
        float err=.00001*dot(float2(offset),float2(offset));
        [loop] for(uint n=0;n<72;n++){
            int2 at=int2(((n%12)*2+1)*sizePx.x/24,((n/12)*2+1)*sizePx.y/12);
            int2 match=clamp(at+offset,int2(0,0),extent);
            err+=min(.12,abs(luma(cameraA[at].rgb)-luma(cameraB[match].rgb)));
        }
        if(err<cost){win=offset;cost=err;}
    }
    panCosts[lane]=cost;panOffsets[lane]=win;GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint span=128;span>0;span>>=1){
        if(lane<span){ if(panCosts[lane+span]<panCosts[lane]){
            panCosts[lane]=panCosts[lane+span];panOffsets[lane]=panOffsets[lane+span]; }
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if(lane==0)panResult[uint2(0,0)]=(panCosts[0]<2.8)?float2(panOffsets[0])*.5:float2(0,0);
}
#endif
#ifdef WARP
Texture2D<float4> prevImage : register(t0);
Texture2D<float4> nextImage : register(t1);
Texture2D<float2> flow : register(t2);
RWTexture2D<unorm float4> outputImage : register(u0);
[numthreads(8,8,1)]
void main(uint2 p : SV_DispatchThreadID) {
    if (any(p>=sizePx)) return;
    if (timeT==1) { outputImage[p]=float4(nextImage[p].rgb,1); return; }
    // Hold stationary high-contrast glyphs when the entire cross stays still.
    float3 here0=nextImage[p].rgb;
    if ((debugView&1)==0 && all(abs(here0-prevImage[p].rgb)<0.013)) {
        float edge=0, change=0;
        [unroll] for(int n=0;n<4;++n) {
            int2 offset=n==0?int2(1,0):n==1?int2(-1,0):n==2?int2(0,1):int2(0,-1);
            int2 pt=clamp(int2(p)+offset,int2(0,0),int2(sizePx)-1);
            float3 sampleNow=nextImage[pt].rgb;
            edge=max(edge,abs(luma(sampleNow)-luma(here0)));
            change=max(change,abs(luma(sampleNow)-luma(prevImage[pt].rgb)));
        }
        if ((edge>0.12 && change<0.019) || (change<0.009)) {outputImage[p]=float4(here0,1);return;}
    }
    float2 pos=float2(p)+0.5;
    // Each vector covers 16 screen pixels. Normalize by padded block count.
    float2 ratio=reserved.x>0?float2(reserved)/float2(sizePx):float2(1,1);
    float2 cell=pos*ratio/16.0;
    int2 base=int2(floor(cell-0.5));
    float2 inv=rcp(float2(sizePx));
    float best=1e10, diff=0;
    float2 velocity=0;
    float3 a=0, b=0;
    [unroll] for (int i=0; i<5; ++i) {
        int2 q=clamp(base+int2(i&1,(i>>1)&1),int2(0,0),int2(grid)-1);
        float2 v=(2.0/ratio)*(i==4 ? flow.SampleLevel(linearClamp,cell/float2(grid),0) : flow[q]);
        float2 src0=pos-timeT*v,src1=pos+(1-timeT)*v;
        bool outside=any(min(src0,src1)<.5)||any(max(src0,src1)>float2(sizePx)-.5);
        if(timeT<1 && outside)v=0;
        float3 x=prevImage.SampleLevel(linearClamp,(pos-timeT*v)*inv,0).rgb;
        float3 y=nextImage.SampleLevel(linearClamp,(pos+(1-timeT)*v)*inv,0).rgb;
        float d=abs(luma(x)-luma(y));
        float3 residual=abs(x-y);
        float colorErr=max(residual.r,max(residual.g,residual.b));
        float cost=(timeT>1 ? colorErr : .6*colorErr+.4*d)+(i==4 ? 0 : 0.014);
        if (cost<best) { best=cost; diff=d; velocity=v; a=x; b=y; }
    }
    float conf=saturate((diff-0.06)/0.12);
    float3 rgb=lerp(lerp(a,b,timeT),timeT<0.5 ? a : b,conf);
    if (timeT<1) {

        float3 mismatch=abs(a-b);
        float e=max(mismatch.r,max(mismatch.g,mismatch.b));

        float3 shifted=lerp(a,b,timeT);
        float disagree=length(velocity-2*flow[uint2(cell)]/ratio);
        float fallback=smoothstep(.06,.25,e);
        fallback=max(fallback,smoothstep(7,25,disagree)*smoothstep(.01,.09,e));
        float3 safe=shifted;
        [branch] if(fallback>0.01) {
            float3 aa=nextImage.SampleLevel(linearClamp,(pos-timeT*velocity)*inv,0).rgb;
            float3 bb=prevImage.SampleLevel(linearClamp,(pos+(1-timeT)*velocity)*inv,0).rgb;
            float da=length(aa-a),db=length(bb-b);
            // In an occlusion prefer the stable surface, not a second silhouette.
            float bias=smoothstep(-.09,.09,da-db);
            safe=lerp(a,b,bias);
            // When one endpoint uncovered a stationary background use its native pixel.
            float stable=1-smoothstep(.008,.04,min(da,db));
            float3 nativeSurface=lerp(here0,prevImage[p].rgb,bias);
            safe=lerp(safe,nativeSurface,stable*smoothstep(.04,.2,abs(da-db)));
        }
        rgb=lerp(shifted,safe,fallback);
        // Undo some bilinear attenuation only for matching, fractional samples.
        float2 f=frac(velocity*(1-timeT));
        float2 strength=f*(1-f);
        float trust=(1-fallback)*(1-smoothstep(.04,.16,e));
        // Bit 1 enables texture recovery for broad motion only. Local plumes keep the existing filter.
        [branch] if ((debugView&2)!=0 && trust*max(strength.x,strength.y)>.01) {
            float2 uv=(pos+(1-timeT)*velocity)*inv;
            float2 dx=float2(inv.x,0),dy=float2(0,inv.y);
            float3 l=nextImage.SampleLevel(linearClamp,uv-dx,0).rgb;
            float3 r=nextImage.SampleLevel(linearClamp,uv+dx,0).rgb;
            float3 u=nextImage.SampleLevel(linearClamp,uv-dy,0).rgb;
            float3 d=nextImage.SampleLevel(linearClamp,uv+dy,0).rgb;
            float3 boost=(2*b-l-r)*strength.x+(2*b-u-d)*strength.y;
            float contrast=max(abs(luma(l)-luma(r)),abs(luma(u)-luma(d)));
            float fine=smoothstep(.025,.09,contrast)*(1-smoothstep(.42,.72,contrast));
            rgb+=trust*fine*clamp(boost*.95,-.08,.08);
        }
    }
    if (timeT>1) {
        // Sample the latest image and reject unreliable predictions.
        float2 past=pos-timeT*velocity;
        bool valid=all(past>=0.5) && all(past<=float2(sizePx)-0.5);
        float3 here=nextImage[p].rgb;
        float3 delta=abs(a-b);
        float err=max(delta.r,max(delta.g,delta.b));
        float trust=valid ? 1-smoothstep(0.035,0.145,err) : 0;
        // Limit long extrapolations in low-confidence regions such as plumes.
        trust*=1-smoothstep(24.,62.,length(velocity)*(timeT-1));
        if (max(here.r,max(here.g,here.b))>.93 && err>.06) trust*=.24;
        float2 local=flow[p/16];
        // Suppress stray motion vectors where neighboring surfaces disagree.
        float mismatch=length(velocity-2*local);
        trust*=1-.80*smoothstep(4.,20.,mismatch)*smoothstep(.01,.09,err);
        if (all(local==0) && all(abs(here-prevImage[p].rgb)<0.008)) trust=0;
        rgb=lerp(here,b,trust);
    }
    if ((debugView&1)!=0) {
        float3 tint=0.5+0.5*cos(atan2(velocity.y,velocity.x+1e-6)+float3(0,2.0944,4.1888));
        rgb=lerp(rgb,tint,0.7*saturate(length(velocity)/12.0));
    }
    outputImage[p]=float4(rgb,1);
}
#endif

#ifdef SCALE
Texture2D<float4> img:register(t0);
Texture2D<float4> nativeNow:register(t1);
Texture2D<float4> nativePrev:register(t2);
RWTexture2D<unorm float4> dst:register(u0);
float3 at(float2 uv){return img.SampleLevel(linearClamp,uv,0).rgb;}
[numthreads(8,8,1)]
void main(uint2 p:SV_DispatchThreadID){
    if(any(p>=sizePx))return;
    if(all(sizePx==grid)){dst[p]=float4(img[p].rgb,1);return;}
    float2 uv=(float2(p)+.5)/sizePx;
    float3 c=at(uv);
    if(sizePx.x<grid.x){dst[p]=float4(c,1);return;}
    if(debugView!=0){
        float3 fixedPixel=nativeNow[p].rgb;
        if(all(abs(fixedPixel-nativePrev[p].rgb)<.013)){
            dst[p]=float4(fixedPixel,1);return;
        }
    }
    // Five taps. Sharpen along the lower contrast direction and clamp ringing.
    float2 d=rcp(float2(grid));
    float3 l=at(uv-float2(d.x,0)),r=at(uv+float2(d.x,0));
    float3 u=at(uv-float2(0,d.y)),b=at(uv+float2(0,d.y));
    float gx=abs(luma(l)-luma(r))+.035,gy=abs(luma(u)-luma(b))+.035;
    float3 blur=.5*((l+r)*gy+(u+b)*gx)/(gx+gy);
    float3 lo=min(c,min(min(l,r),min(u,b))),hi=max(c,max(max(l,r),max(u,b)));
    dst[p]=float4(clamp(c+.38*(c-blur),lo,hi),1);
}
#endif
