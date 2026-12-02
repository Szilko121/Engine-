#ifndef SZ_LOCAL_GI_COMMON
#define SZ_LOCAL_GI_COMMON
StructuredBuffer<float4> SzGIProbes : register(t20);
struct SzGIVolume { float4 originSpacing; uint4 counts; };
StructuredBuffer<SzGIVolume> SzGIMetadata : register(t23);
float3 SzGISample(float3 position, float3 normal)
{
    SzGIVolume volume=SzGIMetadata[0];
    float3 cell=(position-volume.originSpacing.xyz)/volume.originSpacing.w;
    float3 base=floor(cell);
    float3 fraction=saturate(cell-base);
    if(any(base < -1.0f) || any(base > float3(volume.counts.xyz))) return 0;
    float3 result=0;
    float total=0;
    [unroll] for(uint z=0;z<2;z++) [unroll] for(uint y=0;y<2;y++) [unroll] for(uint x=0;x<2;x++) {
        int3 p=int3(base)+int3(x,y,z);
        if(any(p<0) || any(p>=int3(volume.counts.xyz))) continue;
        float3 w=lerp(1.0f-fraction,fraction,float3(x,y,z));
        float weight=w.x*w.y*w.z;
        uint index=(p.z*volume.counts.y+p.y)*volume.counts.x+p.x;
        float3 l0=SzGIProbes[index*4].rgb;
        float3 lx=SzGIProbes[index*4+1].rgb;
        float3 ly=SzGIProbes[index*4+2].rgb;
        float3 lz=SzGIProbes[index*4+3].rgb;
        result+=weight*max(0,l0+2.0f*(lx*normal.x+ly*normal.y+lz*normal.z));
        total+=weight;
    }
    return total>0?result/total:0;
}
float3 SzDDGIBlendDiffuse(float3 position,float3 normal,float3 view,float3 fallback,float3 diffuseBRDF,float intensity,float confidence)
{
    return fallback+diffuseBRDF*SzGISample(position+normal*0.08f,normal)*max(intensity,0)*saturate(confidence);
}
float3 SzDDGIDebug(float3 position,float3 normal,float3 view,float3 diffuseBRDF,int mode,float intensity)
{
    float3 bounce=SzGISample(position+normal*0.08f,normal);
    if(mode==1)return diffuseBRDF*bounce*intensity;
    if(mode==2)return bounce;
    if(mode==3)return saturate(length(bounce)*0.1f).xxx;
    return any(bounce>0)?float3(0.08f,1.0f,0.22f):float3(1.0f,0.08f,0.04f);
}
#endif
