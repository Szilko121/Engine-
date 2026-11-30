// ===========================================================================
// Ocean.hlsl  –  Fotoreális óceán/vízfelszín shader (GTA VI-stílusú)
// Önálló (Scene.hlsl-független), saját RS: b0 space1
// Gerstner-hullámok, FBM mikrorészlet, foam, SSS, PBR specular
// ===========================================================================

// ---- Hullám paraméterek ---------------------------------------------------
#include "AtmosphereV2.hlsli"
static const int   kWaveCount     = 8;
static const float kWaveGravity   = 9.81f;
static const float kFoamThreshold = 0.72f;

// ---- Constant buffer (b0, space1) -----------------------------------------
cbuffer OceanCB : register(b0, space1)
{
    float4   OceanColor;        // xyz=mélyvíz szín, w=átlátszóság mélység
    float4   OceanScatter;      // xyz=szórási szín, w=SSS intenzitás
    float4   OceanFoam;         // xyz=hab szín, w=hab borítottság
    float4   OceanWind;         // xy=szélirány, z=sebesség, w=idő
    float4   OceanLOD;          // x=közel részlet, y=messze részlet, z=max dist
    float4   WaveDir[8];        // xy=irány, z=amplitúdó, w=hullámhossz
    float4x4 OceanViewProj;     // kamera view-projection mátrix
    float4   OceanCameraPos;    // kamera világ-pozíció (xyz)
    float4   OceanLightDir;     // nap irány (xyz)
    float4   OceanLightColor;   // nap szín + intenzitás (xyz + w)
    float4   OceanSnapOffset;   // xy=snap, z=sea level
    float4   OceanShore;        // x=enabled, y=shoreline Z, z=grid spacing
    float4   OceanEnvironment;
    float4x4 LightViewProj[3];
    float4   ShadowCameraPosition;
};
#include "SunShadow.hlsli"

SamplerState OceanSamp : register(s0, space1);

// ---- Segédfüggvények -------------------------------------------------------

float hash21(float2 p)
{
    p = frac(p * float2(127.1f, 311.7f));
    p += dot(p, p + 19.19f);
    return frac(p.x * p.y);
}

// FBM zaj vízfelszín részletességhez
float WaterFBM(float2 uv, float time, int octaves)
{
    float value = 0.0f, amplitude = 0.5f, frequency = 1.0f;
    float2 shift = float2(100.0f, 100.0f);
    float2x2 rot = float2x2(cos(0.5f), sin(0.5f), -sin(0.5f), cos(0.5f));
    [loop]
    for (int i = 0; i < octaves; ++i)
    {
        float2 p = uv * frequency + time * 0.1f * frequency;
        value += amplitude * (sin(p.x + sin(p.y + time * 0.3f)) * 0.5f + 0.5f);
        uv = mul(rot, uv) + shift; // frequency is advanced exactly once per octave
        amplitude *= 0.5f;
        frequency *= 2.0f;
    }
    return value;
}

// Gerstner-hullám: pozíció és normál módosítás
struct GerstnerResult { float3 displacement; float3 normal; float jacobian; };

GerstnerResult GerstnerWave(float2 pos, float4 wave, float time)
{
    GerstnerResult r = (GerstnerResult)0;
    float L  = max(wave.w, 0.01f);
    float k  = 2.0f * 3.14159265f / L;
    float c  = sqrt(kWaveGravity / k);
    float2 d = normalize(wave.xy);
    float A  = wave.z * smoothstep(2.0f*OceanShore.z,4.0f*OceanShore.z,L); // geometry Nyquist fade
    float Q  = min(1.0f / max(k * A * kWaveCount, 0.0001f), 1.0f);

    float f  = k * (dot(d, pos) - c * time);
    float cs = cos(f), sn = sin(f);

    r.displacement.xz = Q * A * d * cs;
    r.displacement.y  = A * sn;
    r.normal.xz       = -k * A * d * cs;
    r.normal.y        = Q * k * A * sn;
    r.jacobian        = Q * k * A * sn;
    return r;
}

// ---- Vertex shader ---------------------------------------------------------

struct OceanVSIn  { float3 Position : POSITION; float2 UV : TEXCOORD0; };
struct OceanVSOut
{
    float4 ClipPos   : SV_POSITION;
    float3 WorldPos  : TEXCOORD0;
    float3 Normal    : NORMAL;
    float2 UV        : TEXCOORD1;
    float  FoamMask  : TEXCOORD2;
    float  WaterDepth: TEXCOORD3;
};

OceanVSOut OceanVS(OceanVSIn input)
{
    float time = OceanWind.w;

    // Kamera-snap alkalmazása (végtelen vizuális hatás)
    float3 pos = input.Position;
    pos.x += OceanSnapOffset.x;
    pos.z += OceanSnapOffset.y;
    pos.y += OceanSnapOffset.z;

    float3 disp = 0.0f;
    float3 norm = float3(0, 1, 0);
    float  jac  = 0.0f;

    // Gerstner hullámok összeadása
    [unroll]
    for (int i = 0; i < kWaveCount; ++i)
    {
        GerstnerResult g = GerstnerWave(pos.xz, WaveDir[i], time);
        disp += g.displacement;
        norm.xz += g.normal.xz;
        norm.y  -= g.normal.y;
        jac     += g.jacobian;
    }

    // Sub-grid ripples belong in the filtered pixel normal, not vertex displacement.

    if(OceanShore.x>0.5f){
        float shoreFade=smoothstep(OceanShore.y,OceanShore.y+12.0f,pos.z);
        disp*=shoreFade;
        norm=lerp(float3(0,1,0),norm,shoreFade);
        jac*=shoreFade;
    }
    pos  += disp;
    norm  = normalize(norm);

    // LOD: messzebb kevesebb részlet
    float dist    = length(pos - OceanCameraPos.xyz);
    float lodFade = 1.0f - smoothstep(OceanLOD.x, OceanLOD.y, dist);

    OceanVSOut o;
    o.WorldPos   = pos;
    o.Normal     = norm;
    o.UV         = input.UV + float2(0.012f, 0.005f) * time;
    o.FoamMask   = saturate(jac * lodFade * 4.0f);
    o.WaterDepth = OceanColor.w; // optical depth approximation, not absolute surface altitude
    o.ClipPos    = mul(float4(pos, 1.0f), OceanViewProj);
    return o;
}

// ---- Pixel shader ----------------------------------------------------------

float3 FresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0f - F0) * pow(saturate(1.0f - cosTheta), 5.0f);
}

float3 WaterSSS(float3 L, float3 V, float3 N, float3 scatterColor, float intensity)
{
    float wrap      = max(0.0f, dot(-N, L) + 0.5f) / 1.5f;
    float backLight = pow(saturate(dot(V, -L)), 3.0f);
    float height    = saturate(dot(N, float3(0, 1, 0)));
    return scatterColor * (wrap * 0.4f + backLight * 0.6f) * height * intensity;
}

struct OceanOutput {
    float4 Color:SV_Target0;
    float4 Geometry:SV_Target1;
    float4 Motion:SV_Target2;
    float4 Albedo:SV_Target3;
    float4 Material:SV_Target4;
};
OceanOutput OceanPS(OceanVSOut input)
{
    if(OceanShore.x>0.5f)clip(input.WorldPos.z-OceanShore.y);
    float3 N = normalize(input.Normal);
    const float3 waveNormal=N;
    float3 V = normalize(OceanCameraPos.xyz - input.WorldPos);
    float3 L = normalize(-OceanLightDir.xyz);

    // Analytic world-space capillary waves, band-limited by pixel footprint.
    float time=OceanWind.w;
    float2 p=input.WorldPos.xz;
    float footprint=max(length(ddx(p)),length(ddy(p)));
    float2 wind=OceanWind.xy;
    wind=length(wind)>.001f?normalize(wind):float2(1,0);
    float2 across=float2(-wind.y,wind.x);
    float2 slope=0;
    float variance=0;
    [unroll] for(int i=0;i<4;i++){
        float k=1.8f*pow(2.0f,i);
        float2 dir=normalize(wind+across*(i%2==0?.45f:-.65f)*(1.0f+i*.35f));
        float amp=.037f/(1.0f+i*.85f)*saturate(OceanWind.z/8.0f);
        float visibility=1.0f-smoothstep(.35f,1.3f,k*footprint);
        float phase=k*dot(p,dir)-sqrt(9.81f*k)*time;
        slope+=dir*cos(phase)*amp*visibility;
        variance+=amp*amp*(1.0f-visibility);
    }
    N=normalize(N+float3(-slope.x,0,-slope.y));
    float roughness=clamp(sqrt(.075f*.075f+variance+0.12f*(dot(ddx(N),ddx(N))+dot(ddy(N),ddy(N))))+input.FoamMask*.28f,.075f,.7f);
    float3 F0=float3(.0204f,.0204f,.0204f);
    float3 F=FresnelSchlick(saturate(dot(N,V)),F0);

    // Mélyvíz szín
    float depth      = 1.0f-exp(-max(input.WaterDepth,0.0f)*.35f);
    float3 deepColor = OceanColor.xyz;
    float3 shallowColor = deepColor * 1.6f + float3(0.0f, 0.05f, 0.08f);
    float3 baseColor    = lerp(shallowColor, deepColor, depth);

    // Specular (GGX)
    float3 halfSum=L+V;
    float3 H=halfSum*rsqrt(max(dot(halfSum,halfSum),1e-8f));
    float  NdotH = saturate(dot(N, H));
    float  NdotL = saturate(dot(N, L));
    float  alpha = sqrt(roughness*roughness*roughness*roughness+OceanEnvironment.w*OceanEnvironment.w);
    float  denom = NdotH * NdotH * (alpha * alpha - 1.0f) + 1.0f;
    float  D     = alpha * alpha / max(3.14159265f * denom * denom,1e-6f);
    float3 sunRGB=saturate(OceanLightColor.rgb);
    sunRGB=lerp(sunRGB/12.92f,pow((sunRGB+.055f)/1.055f,2.4f),step(.04045f,sunRGB));
    float3 radiance=sunRGB*max(OceanLightColor.w,0.0f);
    const float3 environmentRadiance=max(OceanLightColor.w,0.0f).xxx;
    const bool physical=OceanEnvironment.x>.5f;
    float3 Lc=radiance;
    if(physical)Lc*=SzAtmoSunT(SZ_R+OceanEnvironment.y+input.WorldPos.y*.001f,L.y);
    Lc*=SampleShadow(input.WorldPos,waveNormal,saturate(dot(waveNormal,L)));
    float NoV=max(saturate(dot(N,V)),.001f);
    float NoL=max(NdotL,.001f);
    float visibility=.5f/max(NoL*sqrt(NoV*NoV*(1-alpha*alpha)+alpha*alpha)+NoV*sqrt(NoL*NoL*(1-alpha*alpha)+alpha*alpha),.001f);
    float3 specular=min(D*visibility*FresnelSchlick(saturate(dot(V,H)),F0)*Lc*NdotL,16.0f);

    // Approximate the reflected atmosphere from the live sun direction. This
    // gives the water the warm horizon and long sun glints visible in the
    // reference shots instead of leaving it as a flat, unlit teal surface.
    float3 reflectedRay = reflect(-V, N);
    float  sunElevation = saturate(L.y * 1.8f + 0.05f);
    float  skyHeight    = pow(saturate(reflectedRay.y * 0.5f + 0.5f), 0.58f);
    float3 horizonSky   = lerp(float3(0.24f, 0.095f, 0.045f),
                               float3(0.34f, 0.49f, 0.62f), sunElevation);
    float3 zenithSky    = lerp(float3(0.025f, 0.055f, 0.12f),
                               float3(0.075f, 0.20f, 0.42f), sunElevation);
    float3 reflectedSky = lerp(horizonSky, zenithSky, skyHeight)*environmentRadiance;
    if(physical)reflectedSky=SzAtmoSpec(reflectedRay,roughness)*environmentRadiance*OceanEnvironment.z;
    // Solar reflection is already integrated by the GGX lobe above; do not add a second sharp glint.

    // Homogeneous-medium single scattering: independent Beer-Lambert
    // approximation. There is no behind-water scene buffer in this pass.
    // Treat TransparencyDepth as a characteristic optical path, not bathymetry.
    float3 extinction=float3(.48f,.19f,.095f);
    extinction*=4.0f/max(OceanColor.w,.25f);
    float3 scatterFraction=saturate(OceanScatter.rgb*OceanScatter.w);
    float3 refracted=refract(-V,N,1.0f/1.333f);
    float path=max(input.WaterDepth,.05f)/max(abs(refracted.y),.15f);
    float3 transmittance=exp(-extinction*min(path,100.0f));
    float3 ambient=physical?SzAtmoDiffuse(N)*environmentRadiance*OceanEnvironment.z:reflectedSky*.35f;
    float cosTheta=clamp(dot(refracted,L),-1.0f,1.0f);
    const float g=.35f;
    float phase=(1.0f-g*g)/(12.5663706f*pow(max(1.0f+g*g-2.0f*g*cosTheta,.1f),1.5f));
    float3 body=baseColor*ambient*transmittance+scatterFraction*(1.0f-transmittance)*(ambient+Lc*NdotL*phase);
    float foamAmount=smoothstep(.4f,kFoamThreshold,input.FoamMask);
    foamAmount*=saturate(OceanFoam.w)*lerp(.5f,1.0f,WaterFBM(input.WorldPos.xz*.25f,time,2));
    float3 foam=OceanFoam.xyz*(ambient+Lc*NdotL/3.14159265f);
    // Fresnel partitions transmission and reflected environment; the direct
    // solar GGX term is already Fresnel weighted and is never blended twice.
    float3 color=lerp(body*(1.0f-F)+reflectedSky*F+specular,foam,saturate(foamAmount));
    float3 delta=input.WorldPos-OceanCameraPos.xyz;
    float distance=length(delta);
    if(physical&&distance>.01f){
        float3 inscatter,airT;
        SzAtmoAerial(delta/distance,distance*.001f,inscatter,airT);
        color=color*airT+inscatter*environmentRadiance;
    }else if(!physical){
        float haze=1.0f-exp(-max(0.0f,distance-18.0f)*.0085f);
        color=lerp(color,horizonSky*environmentRadiance,saturate(haze)*.85f);
    }
    if(!all(isfinite(color)))color=0;

    OceanOutput o;
    o.Color=float4(clamp(color,0,64000.0f),1);
    o.Geometry=float4(N,input.ClipPos.z);
    o.Motion=0; // animated water cannot reuse rigid-object motion
    o.Albedo=float4(baseColor,0);
    o.Material=float4(roughness,1,0,input.ClipPos.z);
    return o;
}
