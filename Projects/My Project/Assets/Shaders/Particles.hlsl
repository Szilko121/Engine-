// ===========================================================================
// Particles.hlsl  –  GPU partikuláris rendszer (eső, füst, szikra)
// Saját root signature: b0 space2 (ParticleCB), t0 space2 (StructuredBuffer)
// Billboard quad generálás SV_VertexID / SV_InstanceID alapján
// ===========================================================================

// ---- Constant buffer -------------------------------------------------------
cbuffer ParticleCB : register(b0, space2)
{
    float4 WindAndTime;    // xyz=wind dir*strength, w=time
    float4 GravityFade;   // x=0, y=-9.81, z=0, w=globalFade
    float4 RainParams;    // x=density, y=length, z=width, w=splashSize
    float4 SmokeParams;   // x=density, y=0.5, z=riseSpeed, w=fadeTime
    float4x4 ViewProj;
    float4 CameraPos;
    float4 LightDir;
    float4 LightColor;
};

// ---- Instance buffer (StructuredBuffer) ------------------------------------
struct ParticleInstance
{
    float3 Position;
    float  LifeTime;
    float3 Velocity;
    float  MaxLife;
    float4 Color;
    float  Size;
    float  Rotation;
    int    Type;      // 0=rain, 1=smoke, 2=spark, 3=splash
    float  _pad;
};

StructuredBuffer<ParticleInstance> Particles : register(t0, space2);

SamplerState ParticleSamp : register(s0, space2);

// ---- Shared VS output ------------------------------------------------------
struct ParticleOut
{
    float4 ClipPos   : SV_POSITION;
    float2 UV        : TEXCOORD0;
    float4 Color     : COLOR0;
    float  Life      : TEXCOORD1;
    float  MaxLife   : TEXCOORD2;
};

// ---------------------------------------------------------------------------
// Eső (Rain) — vékony streak billboard
// ---------------------------------------------------------------------------
ParticleOut RainVS(uint vertId : SV_VertexID, uint instId : SV_InstanceID)
{
    ParticleOut o = (ParticleOut)0;
    ParticleInstance p = Particles[instId];

    if (p.LifeTime <= 0.0f)
    {
        o.ClipPos = float4(0, 0, 10, 1); // clip-en kívül
        return o;
    }

    // Billboard: 2 háromszög = 6 vertex (streak esőcsepphez)
    // A csepp iránya a sebesség alapján
    float3 vel   = p.Velocity;
    float  spd   = length(vel);
    float3 dir   = spd > 0.001f ? normalize(vel) : float3(0,-1,0);

    float3 camRight;
    camRight.x = ViewProj[0][0];
    camRight.y = ViewProj[1][0];
    camRight.z = ViewProj[2][0];
    float3 perpDir = normalize(cross(dir, camRight));

    float halfW = RainParams.z * 0.5f;
    float len   = RainParams.y;

    // 6 vertex egy quaddal (esőcsepp "streak")
    float3 offsets[6] = {
        perpDir * -halfW,
        perpDir *  halfW,
        perpDir * -halfW + dir * len,
        perpDir *  halfW,
        perpDir *  halfW + dir * len,
        perpDir * -halfW + dir * len
    };
    float2 uvs[6] = {
        {0,0},{1,0},{0,1},
        {1,0},{1,1},{0,1}
    };

    float3 worldPos = p.Position + offsets[vertId];
    o.ClipPos = mul(float4(worldPos, 1.0f), ViewProj);
    o.UV      = uvs[vertId];
    o.Color   = p.Color;
    o.Life    = p.LifeTime;
    o.MaxLife = p.MaxLife;
    return o;
}

float4 RainPS(ParticleOut i) : SV_Target
{
    float2 uv  = i.UV;
    float  str = smoothstep(0.1f, 0.9f, uv.y);
    float  alpha = str * i.Color.a * saturate(i.Life / max(i.MaxLife, 0.001f));
    clip(alpha - 0.01f);
    float3 col = lerp(float3(0.6f, 0.72f, 0.9f), float3(0.9f, 0.95f, 1.0f), str);
    return float4(col, alpha);
}

// ---------------------------------------------------------------------------
// Füst (Smoke) — billboard quad
// ---------------------------------------------------------------------------
ParticleOut SmokeVS(uint vertId : SV_VertexID, uint instId : SV_InstanceID)
{
    ParticleOut o = (ParticleOut)0;
    ParticleInstance p = Particles[instId];

    if (p.Type != 1 || p.LifeTime <= 0.0f)
    {
        o.ClipPos = float4(0, 0, 10, 1);
        return o;
    }

    // Camera right/up kiolvasása a ViewProj-ból
    float3 camRight = {ViewProj[0][0], ViewProj[1][0], ViewProj[2][0]};
    float3 camUp    = {ViewProj[0][1], ViewProj[1][1], ViewProj[2][1]};

    float age   = 1.0f - saturate(p.LifeTime / max(p.MaxLife, 0.001f));
    float scale = p.Size * (1.0f + age * 2.5f);

    float3 corners[6] = {
        (camRight * -scale + camUp * -scale),
        (camRight *  scale + camUp * -scale),
        (camRight * -scale + camUp *  scale),
        (camRight *  scale + camUp * -scale),
        (camRight *  scale + camUp *  scale),
        (camRight * -scale + camUp *  scale)
    };
    float2 uvs[6] = {{0,1},{1,1},{0,0},{1,1},{1,0},{0,0}};

    o.ClipPos = mul(float4(p.Position + corners[vertId], 1.0f), ViewProj);
    o.UV      = uvs[vertId];
    o.Color   = p.Color;
    o.Life    = p.LifeTime;
    o.MaxLife = p.MaxLife;
    return o;
}

float4 SmokePS(ParticleOut i) : SV_Target
{
    float2 d    = i.UV - 0.5f;
    float  dist = length(d);
    float  ring = 1.0f - smoothstep(0.3f, 0.5f, dist);

    float  age   = 1.0f - saturate(i.Life / max(i.MaxLife, 0.001f));
    float  alpha = ring * i.Color.a * (1.0f - age * 0.8f) * SmokeParams.x;
    clip(alpha - 0.005f);

    float3 col = lerp(float3(0.3f, 0.28f, 0.26f), float3(0.7f, 0.68f, 0.65f), age);
    return float4(col, alpha);
}

// ---------------------------------------------------------------------------
// Szikra (Spark) — kis ragyogó pont
// ---------------------------------------------------------------------------
ParticleOut SparkVS(uint vertId : SV_VertexID, uint instId : SV_InstanceID)
{
    ParticleOut o = (ParticleOut)0;
    ParticleInstance p = Particles[instId];

    if (p.Type != 2 || p.LifeTime <= 0.0f)
    {
        o.ClipPos = float4(0, 0, 10, 1);
        return o;
    }

    float3 camRight = {ViewProj[0][0], ViewProj[1][0], ViewProj[2][0]};
    float3 camUp    = {ViewProj[0][1], ViewProj[1][1], ViewProj[2][1]};

    float scale = p.Size * saturate(p.LifeTime / max(p.MaxLife * 0.3f, 0.001f));

    float3 corners[6] = {
        (camRight * -scale + camUp * -scale),
        (camRight *  scale + camUp * -scale),
        (camRight * -scale + camUp *  scale),
        (camRight *  scale + camUp * -scale),
        (camRight *  scale + camUp *  scale),
        (camRight * -scale + camUp *  scale)
    };
    float2 uvs[6] = {{0,1},{1,1},{0,0},{1,1},{1,0},{0,0}};

    o.ClipPos = mul(float4(p.Position + corners[vertId], 1.0f), ViewProj);
    o.UV      = uvs[vertId];
    o.Color   = p.Color;
    o.Life    = p.LifeTime;
    o.MaxLife = p.MaxLife;
    return o;
}

float4 SparkPS(ParticleOut i) : SV_Target
{
    float2 d     = i.UV - 0.5f;
    float  dist  = length(d);
    float  glow  = exp(-dist * dist * 12.0f);

    float  lifeFrac = saturate(i.Life / max(i.MaxLife, 0.001f));
    float  alpha    = glow * lifeFrac * i.Color.a;
    clip(alpha - 0.01f);

    // Szikra: sárga mag → narancssárga → vörös fadeout
    float3 hotCol  = float3(1.2f, 1.0f, 0.4f);  // fényes sárga
    float3 coolCol = float3(0.9f, 0.2f, 0.0f);  // vörös
    float3 col     = lerp(coolCol, hotCol, lifeFrac) * i.Color.rgb;
    return float4(col, alpha);
}
