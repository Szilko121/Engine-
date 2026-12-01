// SzEngine Next — Earth atmosphere, based on Hillaire EGSR 2020.
// Reference: ThirdParty/Hillaire2020 (MIT, Epic Games, Inc.).
// Independent DX12 buffer-LUT implementation, km throughout.
#ifndef SZ_ATMOSPHERE_V2
#define SZ_ATMOSPHERE_V2
static const float SZ_PI=3.14159265359f;
static const float SZ_R=6360.0f, SZ_TOP=6460.0f;
static const float3 SZ_RAY=float3(0.005802f,0.013558f,0.0331f);
static const float3 SZ_MIE=0.003996f.xxx, SZ_MIE_EXT=0.00444f.xxx;
static const float3 SZ_OZONE=float3(0.000650f,0.001881f,0.000085f);
static const float3 SZ_GROUND=0.18f.xxx;
static const uint SZ_TW=256, SZ_TH=64, SZ_MW=32, SZ_MH=32;
static const uint SZ_SW=512, SZ_SH=288, SZ_IW=32, SZ_IH=16;
static const uint SZ_PW=64, SZ_PH=32, SZ_PL=4;
static const uint SZ_AW=32, SZ_AH=16, SZ_AD=24;
static const uint SZ_T=0, SZ_M=SZ_T+SZ_TW*SZ_TH;
static const uint SZ_S=SZ_M+SZ_MW*SZ_MH, SZ_I=SZ_S+SZ_SW*SZ_SH;
static const uint SZ_P=SZ_I+SZ_IW*SZ_IH, SZ_A=SZ_P+SZ_PW*SZ_PH*SZ_PL;
#ifdef SZ_ATMO_COMPUTE
RWByteAddressBuffer SzAtmoData:register(u0);
cbuffer AtmosphereBuild:register(b0){float4 SunAndAltitude;float4 MediumScale;float4 CloudControls;}
#else
ByteAddressBuffer SzAtmoData:register(t10);
#endif
float3 SzAtmoRead(uint idx){return asfloat(SzAtmoData.Load3(idx*16u));}
float3 SzAtmoBilinear(uint base,uint w,uint h,float2 uv,bool wrapX)
{
    float2 p=uv*float2(w,h)-0.5f;
    int2 i=int2(floor(p)); float2 t=frac(p);
    int x0=wrapX ? (i.x+int(w))%int(w) : clamp(i.x,0,int(w)-1);
    int x1=wrapX ? (x0+1)%int(w) : clamp(i.x+1,0,int(w)-1);
    int y0=clamp(i.y,0,int(h)-1), y1=clamp(i.y+1,0,int(h)-1);
    return lerp(lerp(SzAtmoRead(base+y0*w+x0),SzAtmoRead(base+y0*w+x1),t.x),
                lerp(SzAtmoRead(base+y1*w+x0),SzAtmoRead(base+y1*w+x1),t.x),t.y);
}
float SzAtmoHorizon(float r){return -sqrt(saturate((r-SZ_R)*(r+SZ_R)/(r*r)));}
float SzAtmoTop(float r,float mu)
{
    float b=r*mu,c=(r-SZ_TOP)*(r+SZ_TOP);
    float q=sqrt(max(0.0f,b*b-c));
    return max(0.0f,b>0 ? -c/max(q+b,1e-5f) : q-b);
}
float SzAtmoGround(float r,float mu)
{
    float b=r*mu,c=(r-SZ_R)*(r+SZ_R),d=b*b-c;
    if(mu>=0 || d<0) return 1e9f;
    return max(0.0f,c/max(-b+sqrt(d),1e-5f));
}
void SzAtmoMedium(float height,out float3 ray,out float3 mie,out float3 ext)
{
    height=max(height,0.0f);
    float3 scale=1.0f.xxx;
#ifdef SZ_ATMO_COMPUTE
    scale=MediumScale.xyz;
#endif
    ray=SZ_RAY*scale.x*exp(-height/8.0f);
    float md=scale.y*exp(-height/1.2f);
    mie=SZ_MIE*md;
    ext=ray+SZ_MIE_EXT*md+SZ_OZONE*scale.z*max(0.0f,1.0f-abs(height-25.0f)/15.0f);
}
float2 SzAtmoTransUV(float r,float mu)
{
    float horizon=SzAtmoHorizon(r);
    return float2(sqrt(saturate((mu-horizon)/max(1.0f-horizon,1e-5f))),
                  sqrt(saturate((r-SZ_R)/(SZ_TOP-SZ_R))));
}
float3 SzAtmoSunT(float r,float mu)
{
    r=clamp(r,SZ_R+0.001f,SZ_TOP-0.001f);
    float horizon=SzAtmoHorizon(r);
    // finite solar disc smooths the geometric sunset boundary
    float visible=smoothstep(horizon-0.00465f,horizon+0.00465f,mu);
    return saturate(SzAtmoBilinear(SZ_T,SZ_TW,SZ_TH,SzAtmoTransUV(r,max(mu,horizon)),false))*visible;
}
float2 SzAtmoMultiUV(float r,float mu)
{
    return float2(0.5f+0.5f*sign(mu)*sqrt(abs(mu)),sqrt(saturate((r-SZ_R)/(SZ_TOP-SZ_R))));
}
float2 SzAtmoDirUV(float3 dir)
{
    dir=normalize(dir);
    return float2(frac(atan2(dir.z,dir.x)/(2.0f*SZ_PI)+0.5f),
      0.5f+0.5f*sign(dir.y)*sqrt(abs(dir.y)));
}
float3 SzAtmoDir(float2 uv)
{
    float phi=(uv.x-0.5f)*2.0f*SZ_PI;
    float q=2.0f*uv.y-1.0f, y=sign(q)*q*q;
    float h=sqrt(saturate(1.0f-y*y));
    return float3(h*cos(phi),y,h*sin(phi));
}
float SzAtmoCloudTransmission(float3 dir){
    float2 uv=SzAtmoDirUV(dir);
    float2 p=uv*float2(SZ_SW,SZ_SH)-0.5f;
    int2 base=int2(floor(p));float2 t=frac(p);
    uint x0=uint((base.x+int(SZ_SW))%int(SZ_SW)),x1=(x0+1u)%SZ_SW;
    uint y0=uint(clamp(base.y,0,int(SZ_SH)-1)),y1=uint(clamp(base.y+1,0,int(SZ_SH)-1));
    float a=asfloat(SzAtmoData.Load((SZ_S+y0*SZ_SW+x0)*16u+12u));
    float b=asfloat(SzAtmoData.Load((SZ_S+y0*SZ_SW+x1)*16u+12u));
    float c=asfloat(SzAtmoData.Load((SZ_S+y1*SZ_SW+x0)*16u+12u));
    float d=asfloat(SzAtmoData.Load((SZ_S+y1*SZ_SW+x1)*16u+12u));
    return saturate(lerp(lerp(a,b,t.x),lerp(c,d,t.x),t.y));
}
float3 SzAtmoSky(float3 dir){return max(0.0f,SzAtmoBilinear(SZ_S,SZ_SW,SZ_SH,SzAtmoDirUV(dir),true));}
float3 SzAtmoDiffuse(float3 n){return max(0.0f,SzAtmoBilinear(SZ_I,SZ_IW,SZ_IH,SzAtmoDirUV(n),true));}
float3 SzAtmoSpecLevel(float3 dir,uint level)
{
    if(level==0) return SzAtmoSky(dir);
    return max(0.0f,SzAtmoBilinear(SZ_P+(level-1u)*SZ_PW*SZ_PH,SZ_PW,SZ_PH,SzAtmoDirUV(dir),true));
}
float3 SzAtmoSpec(float3 dir,float roughness)
{
    float p=saturate(roughness)*float(SZ_PL);
    uint i=(uint)p;
    return lerp(SzAtmoSpecLevel(dir,i),SzAtmoSpecLevel(dir,min(i+1u,SZ_PL)),frac(p));
}
void SzAtmoAerial(float3 dir,float km,out float3 L,out float3 T)
{
    // Cubic distance spacing resolves nearby objects without losing the 100 km range.
    float z=pow(saturate(km/100.0f),1.0f/3.0f)*float(SZ_AD-1u);
    uint i=(uint)z,j=min(i+1u,SZ_AD-1u);
    // Interpolate in physical distance, not the nonlinear slice index, to avoid exaggerating
    // the haze in the first (near-camera) interval.
    float lo=100.0f*pow(float(i)/float(SZ_AD-1u),3.0f);
    float hi=100.0f*pow(float(j)/float(SZ_AD-1u),3.0f);
    float w=saturate((km-lo)/max(hi-lo,1e-5f));
    float2 uv=SzAtmoDirUV(dir);
    uint stride=SZ_AW*SZ_AH;
    L=lerp(SzAtmoBilinear(SZ_A+2u*i*stride,SZ_AW,SZ_AH,uv,true),
           SzAtmoBilinear(SZ_A+2u*j*stride,SZ_AW,SZ_AH,uv,true),w);
    T=saturate(lerp(SzAtmoBilinear(SZ_A+(2u*i+1u)*stride,SZ_AW,SZ_AH,uv,true),
           SzAtmoBilinear(SZ_A+(2u*j+1u)*stride,SZ_AW,SZ_AH,uv,true),w));
}
#endif
