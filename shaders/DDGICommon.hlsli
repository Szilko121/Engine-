#ifndef SZ_LOCAL_GI_COMMON
#define SZ_LOCAL_GI_COMMON
#define SZ_GI_STRIDE 10
StructuredBuffer<float4> SzGIProbes : register(t20);
struct SzGIVolume {float4 originSpacing;uint4 counts;int4 previousOffset;};
StructuredBuffer<SzGIVolume> SzGIMetadata : register(t23);

// Approximate directional visibility from normalized hit-distance moments.
// A one-sided variance bound is conservative when visibility is uncertain.
float SzGIVisibility(uint at,float3 delta,float spacing)
{
    float distance=length(delta)/spacing;
    if(distance<.08f)return 1;
    float3 dir=normalize(delta);
    float2 m=0;float total=0;
    [unroll]for(uint axis=0;axis<3;axis++){
        uint face=axis*2+(dir[axis]<0?1u:0u);
        float4 value=SzGIProbes[at+4+face];
        float w=pow(abs(dir[axis]),4.0f)*value.z;
        m+=w*value.xy;total+=w;
    }
    if(total<1e-6f)return .25f;
    m/=total;
    float beyond=max(0.0f,distance-m.x-.10f);
    if(beyond<=0)return 1;
    float variance=max(m.y-m.x*m.x,.0025f);
    float bound=variance/(variance+beyond*beyond);
    return bound*bound*bound;
}
float3 SzGISample(float3 position,float3 normal)
{
    SzGIVolume volume=SzGIMetadata[0];
    float spacing=max(volume.originSpacing.w,.01f);
    float3 cell=(position-volume.originSpacing.xyz)/spacing;
    float3 edge=min(cell,float3(volume.counts.xyz-1)-cell);
    float fade=saturate(min(edge.x,min(edge.y,edge.z))+.5f);
    if(fade<=0)return 0;
    float3 base=floor(cell);
    float3 fraction=saturate(cell-base);
    float3 result=0;
    float total=0,unoccludedTotal=0;
    [unroll]for(uint z=0;z<2;z++)[unroll]for(uint y=0;y<2;y++)[unroll]for(uint x=0;x<2;x++){
        int3 p=int3(base)+int3(x,y,z);
        if(any(p<0)||any(p>=int3(volume.counts.xyz)))continue;
        float3 w=lerp(1-fraction,fraction,float3(x,y,z));
        float tri=w.x*w.y*w.z;
        uint at=((p.z*volume.counts.y+p.y)*volume.counts.x+p.x)*SZ_GI_STRIDE;
        float4 l0=SzGIProbes[at];
        float3 probePos=volume.originSpacing.xyz+float3(p)*spacing;
        float3 delta=position-probePos;
        float len=length(delta);
        float facing=len>1e-5f?saturate(.5f-.5f*dot(normal,delta/len)):1;
        float geometric=tri*(.05f+.95f*facing*facing);
        unoccludedTotal+=geometric;
        float valid=volume.counts.w!=0?1-smoothstep(.15f,.45f,l0.a):1;
        float weight=geometric*valid*SzGIVisibility(at,delta,spacing);
        float3 l1=SzGIProbes[at+1].rgb*normal.x+SzGIProbes[at+2].rgb*normal.y+SzGIProbes[at+3].rgb*normal.z;
        float3 radiance=max(0,l0.rgb+2*l1);
        if(all(isfinite(radiance))){result+=weight*radiance;total+=weight;}
    }
    if(total<=1e-6f)return 0;
    // Do not renormalize away complete occlusion when all eight probes are
    // behind walls or invalid. Coverage attenuates the uncertain result.
    return result/total*saturate(total/max(unoccludedTotal,1e-6f))*fade;
}
float3 SzDDGIBlendDiffuse(float3 position,float3 normal,float3 view,float3 fallback,float3 diffuseBRDF,float intensity,float confidence)
{
    return fallback+diffuseBRDF*SzGISample(position+normal*.08f,normal)*max(intensity,0)*saturate(confidence);
}
float3 SzDDGIDebug(float3 position,float3 normal,float3 view,float3 diffuseBRDF,int mode,float intensity)
{
    float3 bounce=SzGISample(position+normal*.08f,normal);
    if(mode==1)return diffuseBRDF*bounce*intensity;
    if(mode==2)return bounce;
    if(mode==3)return saturate(length(bounce)*.1f).xxx;
    return any(bounce>0)?float3(.08f,1,.22f):float3(1,.08f,.04f);
}
#endif
