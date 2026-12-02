// SzEngine directional irradiance probes with six directional distance moments.
// Original implementation; no Unreal or RTXGI SDK shader dependency.
#include "GITraceCommon.hlsli"
#include "DDGICommon.hlsli"
StructuredBuffer<float4> PreviousProbes : register(t21);
RWStructuredBuffer<float4> OutputProbes : register(u0);
cbuffer GILighting : register(b4) { float4 GISun; float4 GISunColor; float4 GISky; }
groupshared float3 sharedL0[32],sharedLx[32],sharedLy[32],sharedLz[32];
groupshared float4 sharedDepth[6][32];
groupshared float sharedBack[32];

[numthreads(32,1,1)]
void TraceLocalGI(uint3 group:SV_GroupID,uint lane:SV_GroupIndex)
{
    SzGIVolume volume=SzGIMetadata[0];
    uint probe=group.x;
    uint3 p=uint3(probe%volume.counts.x,(probe/volume.counts.x)%volume.counts.y,
        probe/(volume.counts.x*volume.counts.y));
    // Never trace from a relocated point and later interpolate as if it
    // were the original grid point. A probe inside geometry is classified
    // from backface statistics instead.
    float spacing=volume.originSpacing.w;
    float3 origin=volume.originSpacing.xyz+float3(p)*spacing;
    float3 sunDir=GISun.xyz;
    float3 sunRadiance=GITraceLinear(GISunColor.rgb)*max(GISunColor.w,0.0f)*
        SzAtmoSunT(SZ_R+max(.002f,origin.y*.001f),sunDir.y);
    uint rays=max(32u,(uint)GISky.y);
    uint i=lane*(rays/32u)+(uint)GISky.w;
    float y=1.0f-2.0f*(i+.5f)/rays;
    float a=i*2.39996323f;
    float radial=sqrt(max(0.0f,1.0f-y*y));
    float3 dir=float3(radial*cos(a),y,radial*sin(a));
    float hitDistance;
    // The visible renderer supplies analytic sky diffuse. Cache only the
    // bounced surface term here, preventing a second unoccluded sky term.
    float3 value=GITraceSurfaceRadiance(origin,dir,sunDir,sunRadiance,0.0f,
        .02f,150.0f,true,rays>=256u?4:(rays>=128u?3:2),
        GIHash(probe*32u+lane)^GIHash((uint)GISun.w),hitDistance);
    value=all(isfinite(value))?clamp(value,0.0f,30.0f)/32.0f:0;
    sharedL0[lane]=value;sharedLx[lane]=value*dir.x;
    sharedLy[lane]=value*dir.y;sharedLz[lane]=value*dir.z;
    sharedBack[lane]=hitDistance<0.0f?1.0f/32.0f:0.0f;
    float dist=clamp(abs(hitDistance)/spacing,0.0f,4.0f);
    [unroll]for(uint f=0;f<6;f++){
        float w=pow(max(0.0f,dir[f/2]*(f%2==0?1.0f:-1.0f)),4.0f);
        sharedDepth[f][lane]=float4(w*dist,w*dist*dist,w,0);
    }
    GroupMemoryBarrierWithGroupSync();
    for(uint width=16;width>0;width/=2){
        if(lane<width){
            sharedL0[lane]+=sharedL0[lane+width];
            sharedLx[lane]+=sharedLx[lane+width];
            sharedLy[lane]+=sharedLy[lane+width];
            sharedLz[lane]+=sharedLz[lane+width];
            sharedBack[lane]+=sharedBack[lane+width];
            [unroll]for(uint f=0;f<6;f++)sharedDepth[f][lane]+=sharedDepth[f][lane+width];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if(lane==0){
        int3 old=int3(p)+volume.previousOffset.xyz;
        bool overlap=all(old>=0)&&all(old<int3(volume.counts.xyz));
        float history=overlap?saturate(GISky.z):0;
        uint oldIndex=overlap?((uint(old.z)*volume.counts.y+uint(old.y))*volume.counts.x+uint(old.x))*SZ_GI_STRIDE:0;
        uint at=probe*SZ_GI_STRIDE;
        // First-order directional radiance moments. L0 + 2 L1 dot n is
        // the clamped first-order cosine convolution divided by pi.
        float4 coeff[4]={float4(sharedL0[0],sharedBack[0]),float4(sharedLx[0],0),
            float4(sharedLy[0],0),float4(sharedLz[0],0)};
        [unroll]for(uint k=0;k<4;k++){
            OutputProbes[at+k]=history>0?lerp(coeff[k],PreviousProbes[oldIndex+k],history):coeff[k];
        }
        [unroll]for(uint f=0;f<6;f++){
            float4 m=sharedDepth[f][0];
            float4 curr=float4(m.xy/max(m.z,1e-6f),m.z>1e-6f?1.0f:0.0f,0.0f);
            if(history>0){
                float4 prev=PreviousProbes[oldIndex+4+f];
                if(curr.z<=0)curr=prev;
                else if(prev.z>0)curr=lerp(curr,prev,history);
            }
            OutputProbes[at+4+f]=curr;
        }
    }
}
