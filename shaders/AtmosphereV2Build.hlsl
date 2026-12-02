// Independent implementation of the LUT method in Hillaire EGSR 2020.
#define SZ_ATMO_COMPUTE 1
#include "AtmosphereV2.hlsli"
#include "SunsetReference.hlsli"

void Put(uint i,float3 v){SzAtmoData.Store4(i*16u,asuint(float4(max(v,0.0f),1)));}
float3 IntegrateExt(float3 e,float d)
{
    float3 x=e*d;
    return float3(x.x<0.001f ? d*(1-0.5f*x.x) : (1-exp(-x.x))/max(e.x,1e-9f),
                  x.y<0.001f ? d*(1-0.5f*x.y) : (1-exp(-x.y))/max(e.y,1e-9f),
                  x.z<0.001f ? d*(1-0.5f*x.z) : (1-exp(-x.z))/max(e.z,1e-9f));
}
float3 LocalUp(float r,float3 dir,float t){return normalize(float3(0,r,0)+dir*t);}
float HeightAt(float r,float mu,float t)
{
    // stable altitude difference at ground level
    float delta=2*r*mu*t+t*t;
    return max(0.0f,(r-SZ_R)+delta/(sqrt(max(r*r+delta,1.0f))+r));
}
struct Integral{float3 L,T,F;};
Integral March(float r,float3 dir,float3 sun,float limit,uint steps,bool multi,bool ground)
{
    Integral o; o.L=0;o.T=1;o.F=0;
    float endTop=SzAtmoTop(r,dir.y),endGround=SzAtmoGround(r,dir.y);
    float end=min(limit,min(endTop,endGround));
    float nu=clamp(dot(dir,sun),-1.0f,1.0f);
    float pr=3.0f*(1+nu*nu)/(16*SZ_PI);
    float g=0.8f;
    float pm=3.0f*(1-g*g)*(1+nu*nu)/(8*SZ_PI*(2+g*g)*pow(max(1+g*g-2*g*nu,1e-5f),1.5f));
    [loop] for(uint i=0;i<steps;i++){
        float a=float(i)/steps,b=float(i+1u)/steps;
        float t0=end*a*a,t1=end*b*b,ds=t1-t0,t=(t0+t1)*0.5f;
        float h=HeightAt(r,dir.y,t),rr=SZ_R+h;
        float3 ray,mie,e;SzAtmoMedium(h,ray,mie,e);
        float muS=dot(LocalUp(r,dir,t),sun);
        float3 source=SzAtmoSunT(rr,muS)*(multi ? ray*pr+mie*pm : (ray+mie)/(4*SZ_PI));
        if(multi)source+=SzAtmoBilinear(SZ_M,SZ_MW,SZ_MH,SzAtmoMultiUV(rr,muS),false)*(ray+mie);
        float3 k=IntegrateExt(e,ds);
        o.L+=o.T*source*k;o.F+=o.T*(ray+mie)*k;o.T*=exp(-e*ds);
    }
    if(ground && endGround<=endTop && endGround<=limit){
        float muS=dot(LocalUp(r,dir,endGround),sun);
        o.L+=o.T*MediumScale.w*SzAtmoSunT(SZ_R+0.001f,muS)*max(muS,0.0f)/SZ_PI;
    }
    return o;
}
float3 SphereSample(uint i,uint n)
{
    float y=1.0f-2.0f*(i+0.5f)/n,phi=i*2.39996323f;
    float h=sqrt(saturate(1-y*y));return float3(h*cos(phi),y,h*sin(phi));
}
float3 Around(float3 n,float3 v)
{
    float3 t=normalize(cross(abs(n.y)<0.99f?float3(0,1,0):float3(1,0,0),n));
    return t*v.x+cross(n,t)*v.z+n*v.y;
}
[numthreads(8,8,1)]
void CS_Trans(uint3 p:SV_DispatchThreadID)
{
    if(p.x>=SZ_TW||p.y>=SZ_TH)return;
    float2 uv=(float2(p.xy)+0.5f)/float2(SZ_TW,SZ_TH);
    float r=SZ_R+(SZ_TOP-SZ_R)*uv.y*uv.y,mu=lerp(SzAtmoHorizon(r),1.0f,uv.x*uv.x);
    float d=SzAtmoTop(r,mu);float3 tau=0;
    [loop]for(uint i=0;i<64;i++){
        float a=i/64.0f,b=(i+1)/64.0f,t0=d*a*a,t1=d*b*b;
        float3 ray,mie,e;SzAtmoMedium(HeightAt(r,mu,(t0+t1)*0.5f),ray,mie,e);
        tau+=e*(t1-t0);
    }
    Put(SZ_T+p.y*SZ_TW+p.x,exp(-tau));
}
[numthreads(8,8,1)]
void CS_Multi(uint3 p:SV_DispatchThreadID)
{
    if(p.x>=SZ_MW||p.y>=SZ_MH)return;
    float2 uv=(float2(p.xy)+0.5f)/float2(SZ_MW,SZ_MH);
    float r=SZ_R+(SZ_TOP-SZ_R)*uv.y*uv.y,q=2*uv.x-1,mu=sign(q)*q*q;
    float3 sun=float3(sqrt(saturate(1-mu*mu)),mu,0);
    float3 L=0,F=0;
    [loop]for(uint i=0;i<32;i++){
        Integral s=March(r,SphereSample(i,32),sun,1e9f,16,false,true);
        L+=s.L;F+=s.F;
    }
    Put(SZ_M+p.y*SZ_MW+p.x,(L/32.0f)/max(1.0f-F/32.0f,0.05f));
}
// Cached, static volumetric cloud layer. Integrate optical depth in km; the
// resulting sky radiance is then convolved into the SAME diffuse/specular LUTs.
float CloudHash3(int3 p)
{
    uint h=asuint(p.x)*1597334677u^asuint(p.y)*3812015801u^asuint(p.z)*2798796415u;
    h^=h>>16;h*=2246822519u;h^=h>>13;return float(h&0x00ffffffu)/16777215.0f;
}
float CloudNoise3(float3 p)
{
    int3 i=int3(floor(p));float3 t=frac(p);t=t*t*(3-2*t);
    float4 a=float4(CloudHash3(i),CloudHash3(i+int3(1,0,0)),CloudHash3(i+int3(0,1,0)),CloudHash3(i+int3(1,1,0)));
    float4 b=float4(CloudHash3(i+int3(0,0,1)),CloudHash3(i+int3(1,0,1)),CloudHash3(i+int3(0,1,1)),CloudHash3(i+int3(1,1,1)));
    float4 v=lerp(a,b,t.z);return lerp(lerp(v.x,v.y,t.x),lerp(v.z,v.w,t.x),t.y);
}
float CloudDensityKm(float3 p,float coverage)
{
    float h=(p.y-0.85f)/1.8f;
    if(h<=0||h>=1)return 0;
    float profile=smoothstep(0,.16f,h)*(1-smoothstep(.58f,1,h));
    // Broad weather cells form distinct cumulus banks; higher frequency
    // erosion breaks up the edges rather than tinting a 2D cloud texture.
    float3 q=p*float3(.85f,1.2f,.85f)+float3(17,3,31);
    float weather=CloudNoise3(float3(q.x*.32f,2.0f,q.z*.32f));
    float shape=.72f*CloudNoise3(q)+.28f*CloudNoise3(q*2.7f);
    float erosion=(1.0f-CloudNoise3(q*7.1f))*.075f;
    float cutoff=lerp(.83f,.30f,coverage)+(.5f-weather)*.22f;
    return smoothstep(cutoff,cutoff+.14f,shape-erosion)*profile;
}
float4 CompositeCloud(float r,float3 ray,float3 sun,float3 clearSky)
{
    float altitude=r-SZ_R,coverage=saturate(CloudControls.x);
    if(coverage<=.001f||ray.y<=.025f||altitude>=2.65f)return float4(clearSky,1);
    float nearT=max(0,(.85f-altitude)/ray.y),farT=min(35.0f,(2.65f-altitude)/ray.y);
    if(farT<=nearT)return float4(clearSky,1);
    const uint cloudSteps=28u;
    float stepKm=(farT-nearT)/float(cloudSteps);
    float T=1;float3 L=0;
    const float cosTheta=dot(ray,sun),g=.65f;
    // Forward scattering creates the luminous silver lining; a broad
    // backward lobe approximates multiple scattering inside cloud droplets.
    float phase=.85f*(1-g*g)/(4*SZ_PI*pow(max(1+g*g-2*g*cosTheta,.01f),1.5f))
        +.15f*(1-.2f*.2f)/(4*SZ_PI*pow(max(1+.2f*.2f+.4f*cosTheta,.01f),1.5f));
    float3 solar=SzAtmoSunT(SZ_R+1.6f,sun.y);
    float3 ambient=clearSky*.40f+solar*.025f*max(sun.y,0);
    [loop]for(uint i=0;i<cloudSteps&&T>.015f;++i){
        float3 p=ray*(nearT+(float(i)+.5f)*stepKm)+float3(0,altitude,0);
        float density=CloudDensityKm(p,coverage);
        if(density<.001f)continue;
        // Beer-Lambert optical depth along the light ray, with longer
        // samples for low sun. Cached in the sky LUT, not per surface pixel.
        float optical=0;
        [unroll]for(uint j=0;j<5u;j++){
            float a=float(j)/5.0f,b=float(j+1u)/5.0f;
            float t0=3.0f*a*a,t1=3.0f*b*b;
            optical+=CloudDensityKm(p+sun*((t0+t1)*.5f),coverage)*(t1-t0);
        }
        float visibility=exp(-3.2f*optical);
        float alpha=1-exp(-3.2f*density*stepKm);
        float multiple=.085f*exp(-.65f*optical);
        float3 source=ambient+solar*(phase*visibility+multiple);
        L+=T*alpha*source;T*=1-alpha;
    }
    float fade=smoothstep(.025f,.12f,ray.y)*(1-smoothstep(22,35,nearT));
    // Preserve foreground atmospheric in-scattering instead of placing clouds
    // on top of the atmosphere. This approximation is only evaluated on LUT rebuild.
    if(T<.999f){
        Integral front=March(r,ray,sun,nearT,8,true,false);
        L=front.T*L+front.L*(1-T);
    }
    return float4(lerp(clearSky,L+T*clearSky,fade),lerp(1,T,fade));
}
[numthreads(8,8,1)]
void CS_Sky(uint3 p:SV_DispatchThreadID)
{
    if(p.x>=SZ_SW||p.y>=SZ_SH)return;
    float3 d=SzAtmoDir((float2(p.xy)+0.5f)/float2(SZ_SW,SZ_SH));
    float r=SZ_R+clamp(SunAndAltitude.w,0.002f,99.9f);
    // CloudControls.x >= 2 selects the sunset reference: diffuse, specular and
    // GI LUTs are then convolved from the same sky that is drawn on screen.
    if(CloudControls.x>1.5f){
        float transmission=1.0f;
        float3 reference=d.y>=0.0f
            ? SzRefSky(d,SunAndAltitude.xyz,0.35f,CloudControls.y,transmission)
            : SzRefEnvironment(d,SunAndAltitude.xyz,0.35f,CloudControls.y);
        SzAtmoData.Store4((SZ_S+p.y*SZ_SW+p.x)*16u,asuint(float4(max(reference/kSzRefSunIntensity,0.0f),transmission)));
        return;
    }
    Integral s=March(r,d,SunAndAltitude.xyz,1e9f,32,true,true);
    float4 cloudy=CompositeCloud(r,d,SunAndAltitude.xyz,s.L);
    SzAtmoData.Store4((SZ_S+p.y*SZ_SW+p.x)*16u,asuint(float4(max(cloudy.rgb,0),cloudy.a)));
}
[numthreads(8,8,1)]
void CS_Diffuse(uint3 p:SV_DispatchThreadID)
{
    if(p.x>=SZ_IW||p.y>=SZ_IH)return;
    float3 n=SzAtmoDir((float2(p.xy)+0.5f)/float2(SZ_IW,SZ_IH)),sum=0;
    [loop]for(uint i=0;i<64;i++){
        float u=(i+0.5f)/64.0f,phi=i*2.39996323f;
        float3 d=Around(n,float3(sqrt(u)*cos(phi),sqrt(1-u),sqrt(u)*sin(phi)));
        sum+=SzAtmoSky(d);
    }
    Put(SZ_I+p.y*SZ_IW+p.x,sum/64.0f);
}
[numthreads(8,8,1)]
void CS_Spec(uint3 p:SV_DispatchThreadID)
{
    if(p.x>=SZ_PW||p.y>=SZ_PH||p.z>=SZ_PL)return;
    float3 n=SzAtmoDir((float2(p.xy)+0.5f)/float2(SZ_PW,SZ_PH)),sum=0;
    float rough=(p.z+1.0f)/SZ_PL,alpha=rough*rough,weight=0;
    [loop]for(uint i=0;i<32;i++){
        float u=(i+0.5f)/32.0f,phi=i*2.39996323f;
        float c=sqrt((1-u)/max(1+(alpha*alpha-1)*u,1e-6f)),s=sqrt(saturate(1-c*c));
        float3 h=Around(n,float3(s*cos(phi),c,s*sin(phi)));
        float3 d=reflect(-n,h);float w=saturate(dot(n,d));
        sum+=SzAtmoSky(d)*w;weight+=w;
    }
    Put(SZ_P+(p.z*SZ_PH+p.y)*SZ_PW+p.x,sum/max(weight,1e-6f));
}
[numthreads(8,8,1)]
void CS_Aerial(uint3 p:SV_DispatchThreadID)
{
    if(p.x>=SZ_AW||p.y>=SZ_AH||p.z>=SZ_AD)return;
    float3 d=SzAtmoDir((float2(p.xy)+0.5f)/float2(SZ_AW,SZ_AH));
    float r=SZ_R+clamp(SunAndAltitude.w,0.002f,99.9f);
    float q=float(p.z)/(SZ_AD-1u);
    Integral s=March(r,d,SunAndAltitude.xyz,100*q*q*q,24,true,false);
    uint stride=SZ_AW*SZ_AH,i=p.y*SZ_AW+p.x;
    Put(SZ_A+2*p.z*stride+i,s.L);Put(SZ_A+(2*p.z+1)*stride+i,s.T);
}
