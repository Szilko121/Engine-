// SzEngine Next - "BMW 2002 Sunset Reference" look.
// Art-directed, full-resolution sky + wet asphalt matched to the reference frame
// (1672x941, 30 deg vertical FOV, sun at pixel 342/288, horizon at row 531).
// Everything is evaluated per pixel/direction, so the visible sky, car paint
// reflections, wet ground and the atmosphere/IBL LUTs all see the same clouds.
// No engine dependencies: included by Scene.hlsl and AtmosphereV2Build.hlsl.
#ifndef SZ_SUNSET_REFERENCE_HLSLI
#define SZ_SUNSET_REFERENCE_HLSLI

static const float kSzRefExposure = 0.637280f;      // exp2(-0.65), the reference viewport EV
static const float kSzRefSunIntensity = 9.0f;       // scene directional light; LUTs store radiance / this
static const float kSzRefFocal = 1756.0f;           // reference focal length in pixels
static const float kSzRefHorizonRow = 531.0f;
static const float kSzRefCloudSpeed = 2.0f;         // reference pixels per second, world-anchored drift

float3 SzRefLin(float3 c)
{
    c = max(c, 0.0f);
    return lerp(c / 12.92f, pow((c + 0.055f) / 1.055f, 2.4f), step(0.04045f, c));
}

// ---------------------------------------------------------------- display curve
// Invertible filmic curve. Colours authored below are display (sRGB 0..255)
// values; they are pushed through the inverse so the final frame reproduces them.
float3 SzRefTonemapLinear(float3 exposed)
{
    float3 x = max(exposed, 0.0f);
    return saturate(x * (2.51f * x + 0.03f) / (x * (2.43f * x + 0.59f) + 0.14f));
}
float3 SzRefFromDisplay(float3 srgb255)
{
    float3 y = min(SzRefLin(srgb255 / 255.0f), 0.985f);
    float3 a = 2.51f - 2.43f * y;
    float3 b = 0.03f - 0.59f * y;
    float3 x = (-b + sqrt(max(b * b + 4.0f * a * 0.14f * y, 0.0f))) / (2.0f * a);
    return max(x, 0.0f) / kSzRefExposure;
}

// ---------------------------------------------------------------- noise
float SzRefHash(int3 p)
{
    uint h = asuint(p.x) * 1597334677u ^ asuint(p.y) * 3812015801u ^ asuint(p.z) * 2798796415u;
    h ^= h >> 16; h *= 2246822519u; h ^= h >> 13;
    return float(h & 0x00ffffffu) / 16777215.0f;
}
float SzRefNoise(float3 p)
{
    int3 i = int3(floor(p));
    float3 t = frac(p);
    t = t * t * (3.0f - 2.0f * t);
    float a = lerp(SzRefHash(i), SzRefHash(i + int3(1,0,0)), t.x);
    float b = lerp(SzRefHash(i + int3(0,1,0)), SzRefHash(i + int3(1,1,0)), t.x);
    float c = lerp(SzRefHash(i + int3(0,0,1)), SzRefHash(i + int3(1,0,1)), t.x);
    float d = lerp(SzRefHash(i + int3(0,1,1)), SzRefHash(i + int3(1,1,1)), t.x);
    return lerp(lerp(a, b, t.y), lerp(c, d, t.y), t.z);
}
// Centred (-0.5..0.5) billowy fBm. detail 1 = full resolution, 0 = smooth.
float SzRefBillow(float3 p, float detail)
{
    float sum = 0.0f, amplitude = 0.52f;
    [unroll] for (int i = 0; i < 5; ++i) {
        float keep = saturate(detail * 5.0f - float(i) + 1.0f);
        float n = SzRefNoise(p);
        float billow = i < 3 ? abs(n * 2.0f - 1.0f) * 1.15f - 0.38f : n - 0.5f;
        sum += amplitude * keep * billow;
        p = p * 2.13f + float3(11.7f, 3.1f, 7.9f);
        amplitude *= i < 2 ? 0.56f : 0.62f;
    }
    return sum;
}

// ---------------------------------------------------------------- cloud layout
// xy = centre, zw = radii, in reference-frame pixels.
#define SZ_REF_BLOBS 106
#define SZ_REF_GROUPS 10
static const float4 SzRefBlob[SZ_REF_BLOBS] = {
    float4(250,488,360,13), float4(430,462,230,10), float4(1300,472,290,15), float4(1600,490,170,12), float4(900,457,230,19), float4(90,455,230,22), float4(600,432,200,19), float4(330,431,260,13), float4(120,413,230,27), float4(310,408,190,15), float4(160,478,240,12), float4(520,505,200,8), float4(1500,445,230,16), float4(1120,490,200,9), float4(60,500,180,9), float4(300,452,200,16),
    float4(1000,420,260,48), float4(800,390,190,46), float4(1150,368,170,42), float4(1350,402,215,42), float4(1610,424,160,38), float4(1240,446,230,20), float4(660,380,100,30), float4(940,372,110,30), float4(150,428,220,30), float4(420,412,120,22), float4(40,440,160,28), float4(1500,398,200,34), float4(1660,468,120,24), float4(1180,415,150,34),
    float4(1500,358,200,52), float4(1580,322,130,52), float4(1390,372,130,36), float4(1662,262,46,28), float4(1665,345,90,45), float4(1290,340,80,22), float4(1640,300,120,40), float4(1450,325,120,36), float4(1230,330,110,32),
    float4(752,28,56,28), float4(826,141,28,38), float4(792,243,54,20), float4(505,8,60,25), float4(612,10,24,18), float4(1000,277,68,18), float4(805,242,52,20),
    float4(62,50,160,56), float4(150,112,150,45), float4(255,138,88,32), float4(292,90,56,28), float4(212,52,38,26), float4(20,120,70,28), float4(150,170,135,13), float4(314,181,52,14), float4(72,233,32,8), float4(22,165,48,12), float4(40,22,120,36), float4(205,128,90,30),
    float4(1520,5,140,50), float4(1415,52,185,68), float4(1290,88,150,70), float4(1215,125,175,78), float4(1085,152,160,76), float4(1005,198,120,55), float4(955,215,95,40), float4(868,146,72,36), float4(905,168,70,34), float4(1330,45,120,50),
    float4(1405,215,170,85), float4(1300,175,150,70), float4(1500,150,110,50), float4(1560,95,190,52), float4(1630,205,140,48), float4(1470,125,120,42), float4(765,40,36,18), float4(1355,235,100,50),
    float4(1405,258,120,45), float4(1300,274,155,44), float4(1150,266,130,44), float4(1212,232,90,50), float4(1085,285,70,24),
    float4(642,340,95,42), float4(766,320,74,28), float4(684,300,102,40), float4(702,278,42,24), float4(610,300,60,30),
    float4(300,358,170,40), float4(180,345,200,58), float4(40,330,140,62), float4(545,350,105,50), float4(458,344,150,64), float4(430,303,50,32), float4(485,308,52,25), float4(546,318,46,23), float4(212,314,60,22), float4(140,298,52,26), float4(76,282,50,26), float4(10,290,60,36), float4(396,332,76,36), float4(262,332,80,24), float4(390,372,210,32), float4(90,375,170,30), float4(228,318,52,24), float4(500,330,80,40), float4(590,356,70,34), float4(180,290,34,16)
};
static const uint SzRefStart[SZ_REF_GROUPS+1] = {0,16,30,39,46,58,68,76,81,86,106};
// 0 horizon streak, 1 grey layer, 2 lit cumulus, 3 shaded body, 4 thin white, 5 backlit bank
static const uint SzRefKind[SZ_REF_GROUPS] = {0,1,1,4,4,2,3,2,2,5};
static const float2 SzRefShape[SZ_REF_GROUPS] = {float2(0.8,0.82),float2(0.46,0.96),float2(0.4,0.96),float2(0.62,0.9),float2(0.55,0.97),float2(0.3,0.98),float2(0.5,0.93),float2(0.28,0.98),float2(0.3,0.97),float2(0.24,0.995)}; // softness, opacity
// top colour, base colour, sun-facing colour
static const float3 SzRefTop[6]  = { float3(150,139,134), float3(133,132,135), float3(166,163,163), float3(116,122,132), float3(194,186,180), float3(132,125,123) };
static const float3 SzRefBase[6] = { float3(117,113,116), float3(101,104,112), float3(120,122,129), float3(96,104,116), float3(170,166,167), float3(108,108,113) };
static const float3 SzRefLit[6]  = { float3(214,186,163), float3(196,180,166), float3(232,218,202), float3(165,160,158), float3(228,216,204), float3(198,176,158) };

// Direction -> reference pixel coordinates. Continuous for any direction;
// the authored layout only exists in the front hemisphere.
float2 SzRefPixel(float3 ray)
{
    // Keep the cloud map fixed in world space. Rotating the directional light
    // must move the solar disc through it, not drag the clouds with the sun.
    float azimuth = atan2(ray.z, ray.x);
    azimuth = atan2(sin(azimuth), cos(azimuth));
    float a = abs(azimuth);
    const float knee = 0.785398f;
    float tangent = a < knee ? tan(a) : 1.0f + (a - knee) * 2.0f;
    float horizontal = max(length(ray.xz), 0.05f);
    float rise = ray.y / horizontal / cos(min(a, knee));
    return float2(836.0f + kSzRefFocal * sign(azimuth) * tangent, kSzRefHorizonRow - kSzRefFocal * rise);
}

float3 SzRefClearSky(float3 ray, float2 pixel, float3 sun, float2 sunPixel)
{
    float h = saturate((kSzRefHorizonRow - pixel.y) / kSzRefHorizonRow); // 0 horizon .. 1 frame top
    // The projected reference coordinates wrap at the back of the sky sphere.
    // A directional gradient is continuous there and cannot form a vertical seam.
    float right = smoothstep(-0.65f, 0.65f, ray.z);
    float3 left0 = float3(170,151,139), left1 = float3(150,150,155), left2 = float3(146,155,167), left3 = float3(132,142,157);
    float3 right0 = float3(114,122,130), right1 = float3(117,134,151), right2 = float3(87,108,129), right3 = float3(62,81,102);
    float3 l = h < 0.16f ? lerp(left0, left1, h / 0.16f) : h < 0.55f ? lerp(left1, left2, (h - 0.16f) / 0.39f)
        : lerp(left2, left3, saturate((h - 0.55f) / 0.45f));
    float3 r = h < 0.20f ? lerp(right0, right1, h / 0.20f) : h < 0.58f ? lerp(right1, right2, (h - 0.20f) / 0.38f)
        : lerp(right2, right3, saturate((h - 0.58f) / 0.42f));
    float3 sky = lerp(l, r, right);
    // above the reference frame: deepen towards the zenith
    sky = lerp(sky, float3(76,98,128), smoothstep(0.30f, 0.95f, ray.y));
    // broad forward-scattering haze around the low sun
    float d = length(ray - sun) * kSzRefFocal;
    float front = saturate(dot(ray, sun) * 4.0f - 3.0f);
    sky = lerp(sky, float3(206,193,182), front * exp(-pow(d / 215.0f, 2.0f)) * 0.82f);
    return sky;
}

// Sky radiance in linear scene units. blur: 0 = visible sky, 1 = very rough.
float3 SzRefSky(float3 direction, float3 sun, float blur, float timeSeconds, out float sunTransmission)
{
    float3 ray = normalize(float3(direction.x, max(direction.y, 0.0015f), direction.z));
    float2 pixel = SzRefPixel(ray);
    float2 sunPixel = SzRefPixel(sun);
    float detail = saturate(1.0f - blur * 1.6f);
    float3 sky = SzRefClearSky(ray, pixel, sun, sunPixel);
    // Angular distance keeps the solar disc circular even near the zenith.
    float sunDistance = length(ray - sun) * kSzRefFocal;
    float frontSun = saturate(dot(ray, sun) * 6.0f - 5.0f);

    // Solar disc behind the clouds.
    float daylight = smoothstep(-0.08f, 0.02f, sun.y);
    // The scene Sun has a 0.536 degree angular diameter. In reference pixels
    // its radius is about 8.2, independent of elevation and screen position.
    float disc = daylight * frontSun * (1.0f - smoothstep(7.5f, 9.5f + blur * 35.0f, sunDistance));
    sky = lerp(sky, float3(255,253,246), disc);

    // Domain warp breaks the elliptical placement primitives into cloud shapes.
    float drift = max(timeSeconds, 0.0f) * kSzRefCloudSpeed;
    float3 movingRay = ray + float3(-drift / kSzRefFocal, 0.0f, 0.0f);
    float3 noisePoint = movingRay * float3(24.0f, 39.0f, 24.0f);
    float2 warp = float2(SzRefNoise(movingRay * float3(17,25,17) + 4.1f), SzRefNoise(movingRay * float3(17,25,17) + 19.7f)) - 0.5f;
    warp += (float2(SzRefNoise(movingRay * float3(49,70,49) + 31.0f), SzRefNoise(movingRay * float3(49,70,49) + 47.0f)) - 0.5f) * 0.45f;
    float2 warped = pixel - float2(drift, drift * 0.07f) + warp * float2(46.0f, 27.0f) * detail;
    float billow = SzRefBillow(noisePoint, detail);
    // Offset sample towards the sun: the difference lights sun-facing edges.
    float3 towardSun = normalize(movingRay + (sun - ray * dot(ray, sun)) * (0.010f / max(length(sun - ray), 0.08f)));
    float billowSun = SzRefBillow(towardSun * float3(24.0f, 39.0f, 24.0f), detail);
    float2 sunStep = normalize(sunPixel + float2(0.0f, -8.0f) - pixel + float2(0.001f, -0.001f)) * 17.0f;
    float crisp = SzRefBillow(movingRay * float3(88.0f, 128.0f, 88.0f) + 51.0f, detail);
    float texture0 = SzRefNoise(movingRay * float3(70,120,70) + 5.0f) - 0.5f;
    float texture1 = SzRefNoise(movingRay * float3(180,290,180) + 8.0f) - 0.5f;

    float frontWeight = 1.0f - smoothstep(1750.0f, 2150.0f, abs(pixel.x - 836.0f) + max(-pixel.y - 60.0f, 0.0f) * 3.0f);
    float cloudTransmission = 1.0f;
    if (frontWeight > 0.0f) {
        [loop] for (int g = 0; g < SZ_REF_GROUPS; ++g) {
            uint kind = SzRefKind[g];
            // smooth union of the group's primitives, so overlapping lobes
            // shade as one cloud body without internal outlines
            float sumW = 0.0f, sumWSun = 0.0f, sumV = 0.0f, sumX = 0.0f;
            [loop] for (uint i = SzRefStart[g]; i < SzRefStart[g + 1]; ++i) {
                float4 b = SzRefBlob[i];
                float2 q = (warped - b.xy) / b.zw;
                if (dot(q, q) > 6.0f) continue;
                float vertical = saturate(q.y * 0.62f + 0.5f);
                float localX = q.x;
                // flat cumulus base, rounded top
                q.y *= q.y > 0.0f ? 1.22f : 0.94f;
                float w = exp(7.0f * (1.0f - length(q)));
                float2 qs = (warped + sunStep - b.xy) / b.zw;
                qs.y *= qs.y > 0.0f ? 1.22f : 0.94f;
                sumW += w; sumV += w * vertical; sumX += w * localX;
                sumWSun += exp(7.0f * (1.0f - length(qs)));
            }
            if (sumW <= 0.0f) continue;
            float shape = log(sumW) / 7.0f;
            float shapeSun = log(max(sumWSun, 1e-9f)) / 7.0f;
            float vertical = sumV / sumW;
            float roughEdge = kind == 4u ? 1.25f : kind == 0u ? 0.90f : 0.82f;
            float density = shape + billow * roughEdge + crisp * 0.24f;
            float softness = SzRefShape[g].x + blur;
            float alpha = smoothstep(-0.03f, softness, density) * SzRefShape[g].y;
            if (kind == 4u) alpha *= saturate(0.84f + texture0 * 1.0f);
            if (alpha <= 0.001f) continue;
            float densitySun = shapeSun + billowSun * roughEdge;
            float lit = saturate((density - densitySun) * 1.45f);
            lit *= 1.0f - smoothstep(0.30f, 0.85f, density);
            float3 c = lerp(SzRefTop[kind], SzRefBase[kind], smoothstep(0.15f, 0.85f, vertical));
            c = lerp(c, SzRefLit[kind], lit);
            c *= 1.0f + (texture0 * 0.15f + texture1 * 0.07f) * detail + billow * 0.09f;
            float inner = SzRefBillow(noisePoint * 0.72f + float(g) * 3.7f + 19.0f, detail);
            c *= 1.0f + inner * 0.16f;
            if (kind == 2u) {
                // lit lobes on the sun side of the large cumulus
                float lobe = saturate(inner * 1.7f + 0.52f - sumX / sumW * 0.38f - (vertical - 0.45f) * 0.35f);
                c = lerp(c, float3(216,204,191), lobe * smoothstep(0.0f, 0.35f, density) * 0.82f);
            }
            // silver lining: thin edges close to the sun glow warm white
            float d = sunDistance;
            float rim = (1.0f - smoothstep(0.04f, kind == 5u ? 0.62f : 0.60f, density)) * exp(-pow(d / (kind == 5u ? 185.0f : 150.0f), 2.0f));
            c = lerp(c, float3(255,234,200), saturate(rim * 1.45f));
            // warm light leaking through the lower decks left of the car
            float leak = (kind == 0u || kind == 1u) ? lit * (1.0f - smoothstep(380.0f, 760.0f, pixel.x - sunPixel.x + 342.0f)) : 0.0f;
            c = lerp(c, float3(236,206,174), saturate(leak * 0.9f));
            float coverage = alpha * frontWeight;
            sky = lerp(sky, c, coverage);
            cloudTransmission *= 1.0f - coverage;
        }
    }
    // Seamless generic cumulus field for directions outside the reference frame
    // (seen in reflections and when the camera is rotated).
    float outside = 1.0f - frontWeight;
    if (outside > 0.001f) {
        float3 p = movingRay * float3(5.2f, 13.0f, 5.2f);
        float field = SzRefNoise(p) * 0.62f + SzRefNoise(p * 2.31f + 7.0f) * 0.38f + billow * 0.42f;
        float alpha = smoothstep(0.50f, 0.72f + blur * 0.2f, field) * smoothstep(0.012f, 0.07f, ray.y)
            * (1.0f - smoothstep(0.55f, 0.95f, ray.y));
        float3 c = lerp(float3(119,122,131), float3(205,193,180), saturate((billow - billowSun) * 1.8f + 0.35f));
        float coverage = alpha * outside;
        sky = lerp(sky, c, coverage);
        cloudTransmission *= 1.0f - coverage;
    }
    sunTransmission = saturate(cloudTransmission);
    // grey-warm haze sitting on the horizon
    float haze = exp(-max(kSzRefHorizonRow - pixel.y, 0.0f) / 22.0f);
    float3 hazeColor = lerp(float3(170,150,138), float3(118,127,136), smoothstep(-0.65f, 0.65f, ray.z));
    sky = lerp(sky, hazeColor, haze * 0.72f);

    // veiling glare in front of the cloud edges
    float glow = daylight * frontSun * cloudTransmission * (exp(-pow(sunDistance / 34.0f, 2.0f)) * 0.78f + exp(-sunDistance / 92.0f) * 0.30f);
    sky = lerp(sky, float3(255,241,218), saturate(glow));
    // faint rays below the disc
    float3 sunTangent = normalize(cross(abs(sun.y) < 0.98f ? float3(0,1,0) : float3(1,0,0), sun));
    float2 away = float2(dot(ray,sunTangent),dot(ray,cross(sun,sunTangent))) * kSzRefFocal;
    float angle = atan2(away.y, away.x);
    float rays = pow(saturate(SzRefNoise(float3(angle * 13.0f, 2.0f, 5.0f))), 3.0f)
        * exp(-sunDistance / 120.0f) * smoothstep(10.0f, 70.0f, away.y) * frontSun * detail * cloudTransmission;
    sky = lerp(sky, float3(238,218,195), rays * 0.35f);

    // Let solar elevation drive all four times of day. The authored reference
    // colours describe low sun; high noon is cooler and night retains dim sky.
    float noon = smoothstep(0.12f, 0.55f, sun.y);
    sky = lerp(sky, sky * float3(0.85f, 1.03f, 1.22f) + float3(13.0f, 16.0f, 18.0f), noon);
    float twilight = smoothstep(-0.15f, 0.015f, sun.y) * (1.0f - smoothstep(0.07f, 0.32f, sun.y));
    float horizonWarmth = (1.0f - smoothstep(0.05f, 0.68f, ray.y))
        * smoothstep(-0.55f, 0.75f, dot(ray, sun));
    sky = lerp(sky, sky * float3(1.16f, 0.84f, 0.66f) + float3(18.0f, 5.0f, 0.0f),
        twilight * horizonWarmth * 0.78f);
    float night = 1.0f - smoothstep(-0.16f, 0.02f, sun.y);
    sky = lerp(sky, float3(12.0f, 19.0f, 36.0f) + sky * 0.055f, night);
    float3 radiance = SzRefFromDisplay(sky);
    // The sun-facing sky behind the viewer is front-lit and brighter. It is the
    // fill light of the camera-side paint panels and never enters the frame.
    // A horizontal azimuth is undefined when looking straight up. The old
    // normalized ray.xz made an enormous triangular brightness seam at zenith.
    float antiSun = smoothstep(-0.2f, 0.8f, -dot(ray, sun));
    float horizonFill = 1.0f - smoothstep(0.25f, 0.78f, ray.y);
    radiance *= 1.0f + 0.55f * antiSun * horizonFill * (1.0f - frontWeight);
    // HDR core so bloom and glossy reflections pick the sun up.
    float cover = saturate((dot(sky, 0.33333f) - 205.0f) / 45.0f);
    radiance += float3(1.0f, 0.90f, 0.74f) * (14.0f * cover * frontSun * daylight * cloudTransmission * exp(-pow(sunDistance / (19.0f + blur * 60.0f), 2.0f)));
    return radiance;
}
float3 SzRefSky(float3 direction, float3 sun, float blur, float timeSeconds)
{
    float transmission;
    return SzRefSky(direction, sun, blur, timeSeconds, transmission);
}

// ---------------------------------------------------------------- wet asphalt
float SzRefValue2(float2 p, float footprint)
{
    // band-limit: fade to the mean once a cell is smaller than a pixel
    float fade = smoothstep(0.55f, 1.6f, footprint);
    return lerp(SzRefNoise(float3(p.x, 0.37f, p.y)), 0.5f, fade);
}

// world: ground position in metres. view: surface -> camera. footprint: metres per pixel.
// sunVisibility: shadow map result. skyVisibility: 1 open sky, lower under the car.
float3 SzRefGround(float3 world, float3 view, float3 sun, float footprint, float distanceToCamera,
                   float sunVisibility, float skyVisibility, float timeSeconds, float3 asphaltAlbedo,
                   float3 asphaltNormal, out float wetOut, out float3 normalOut)
{
    float2 g = world.xz;
    // The pixel footprint is strongly anisotropic at grazing angles; the
    // geometric mean keeps grain visible without sparkle noise.
    float fp = footprint;
    float grainA = SzRefValue2(g * 46.0f, fp * 46.0f);
    float grainB = SzRefValue2(g * 19.0f + 7.3f, fp * 19.0f);
    float pebble = SzRefValue2(g * 7.0f + 2.1f, fp * 7.0f);
    float patchy = SzRefValue2(g * float2(1.5f, 0.9f) + 11.0f, fp * 1.5f);
    float broad = SzRefValue2(g * float2(0.55f, 0.22f) + 3.0f, fp * 0.4f);
    float streak = SzRefValue2(g * float2(2.4f, 0.48f) + 17.0f, fp * 1.2f);

    float2 sunFlat = normalize(sun.xz);
    float2 fromCamera = normalize(-view.xz + 0.00001f);
    float sunSide = smoothstep(0.94f, 0.999f, dot(fromCamera, sunFlat));
    float wet = smoothstep(0.43f, 0.72f, broad * 0.42f + streak * 0.22f + patchy * 0.36f);
    float film = wet * smoothstep(0.48f, 0.72f, 1.0f - grainB * 0.55f - pebble * 0.45f + wet * 0.10f);

    // micro slopes from the aggregate; water fills them in
    float2 slope = float2(SzRefValue2(g * 31.0f + 41.0f, fp * 31.0f), SzRefValue2(g * 31.0f + 77.0f, fp * 31.0f)) - 0.5f;
    slope += (float2(SzRefValue2(g * 9.0f + 23.0f, fp * 9.0f), SzRefValue2(g * 9.0f + 61.0f, fp * 9.0f)) - 0.5f) * 0.55f;
    float3 n = normalize(float3(slope.x * 0.22f * (1.0f - film * 0.75f), 1.0f, slope.y * 0.22f * (1.0f - film * 0.75f))
        + float3(asphaltNormal.x, 0.0f, asphaltNormal.y) * 0.10f);

    // diffuse body
    float3 lit = lerp(float3(55,54,53), float3(37,36,35), wet);
    lit = lerp(lit, lit * float3(1.12f, 1.05f, 0.98f), sunSide);
    float speckle = (grainA - 0.5f) * 0.95f + (grainB - 0.5f) * 0.70f + (pebble - 0.5f) * 0.30f + (patchy - 0.5f) * 0.22f;
    float stone = dot(asphaltAlbedo, float3(0.2126f, 0.7152f, 0.0722f));
    lit *= clamp(0.55f + stone * 1.25f, 0.60f, 1.45f) * (1.0f + speckle * 0.48f);
    lit = max(lit, 8.0f);
    float3 shaded = lit * float3(0.86f, 0.87f, 0.89f);
    float3 color = SzRefFromDisplay(lerp(shaded, lit, sunVisibility)) * lerp(0.55f, 1.0f, skyVisibility);

    // fractured cracks: borders of a jittered cellular pattern, mostly masked out
    float2 jag = float2(SzRefValue2(g * 11.0f, fp * 11.0f), SzRefValue2(g * 11.0f + 9.0f, fp * 11.0f)) - 0.5f;
    jag += (float2(SzRefValue2(g * 31.0f + 5.0f, fp * 31.0f), SzRefValue2(g * 31.0f + 2.0f, fp * 31.0f)) - 0.5f) * 0.4f;
    float2 cp = g * 1.05f + jag * 0.20f;
    int2 cell = int2(floor(cp));
    float first = 8.0f, second = 8.0f;
    [unroll] for (int cz = -1; cz <= 1; ++cz) {
        [unroll] for (int cx = -1; cx <= 1; ++cx) {
            int2 c2 = cell + int2(cx, cz);
            float2 site = float2(c2) + float2(SzRefHash(int3(c2, 3)), SzRefHash(int3(c2, 9)));
            float dist = length(cp - site);
            if (dist < first) { second = first; first = dist; }
            else if (dist < second) second = dist;
        }
    }
    float width = 0.016f + fp * 0.55f;
    float crack = (1.0f - smoothstep(width * 0.3f, width, second - first))
        * smoothstep(0.42f, 0.58f, SzRefValue2(g * 0.62f + 31.0f, fp * 0.62f))
        * (1.0f - smoothstep(0.014f, 0.06f, fp));
    color *= 1.0f - 0.68f * crack;
    // pale stone chips and dark pores
    float chip = SzRefValue2(g * 88.0f + 13.0f, fp * 88.0f);
    color *= 1.0f + smoothstep(0.68f, 0.90f, chip) * 0.85f - smoothstep(0.70f, 0.92f, 1.0f - chip) * 0.45f;

    // sky reflection: rough dry stone, near-mirror water film
    float roughness = lerp(0.72f, 0.30f, film);
    float3 r = reflect(-view, n);
    r.y = abs(r.y) + roughness * roughness * 0.35f;
    float nv = saturate(dot(n, view));
    float fresnel = 0.022f + 0.978f * pow(1.0f - nv, 5.0f);
    float strength = lerp(0.018f, 0.085f, film);
    float3 mirrored = SzRefSky(normalize(r), sun, saturate(roughness * 1.5f), timeSeconds);
    color += mirrored * fresnel * strength * lerp(0.45f, 1.0f, skyVisibility) * (1.0f - crack * 0.7f);

    // broad warm sheen of the damp surface towards the sun (multi-scale roughness)
    float sheenAngle = pow(saturate(dot(fromCamera, normalize(sunFlat + float2(-sunFlat.y, sunFlat.x) * -0.07f))), 90.0f);
    float sheenTexture = saturate(0.35f + (grainB - 0.5f) * 1.3f + (streak - 0.42f) * 1.9f + (patchy - 0.5f) * 0.8f);
    float solarVisibility = smoothstep(-0.02f, 0.04f, sun.y);
    color += SzRefFromDisplay(float3(150,133,117)) * sheenAngle * sheenTexture * 0.18f * solarVisibility * sunVisibility * skyVisibility
        * smoothstep(2.0f, 7.0f, distanceToCamera) * (1.0f - crack);

    // sun glitter path (GGX lobe, azimuthally tight and elongated towards the viewer)
    float3 h = normalize(view + sun);
    float alpha = lerp(0.34f, 0.21f, film) + saturate(fp * 0.5f) * 0.04f;
    float nh = saturate(dot(n, h));
    float a2 = alpha * alpha;
    float denom = nh * nh * (a2 - 1.0f) + 1.0f;
    float D = a2 / max(3.14159265f * denom * denom, 1e-6f);
    float sparkle = smoothstep(0.54f, 0.88f, grainA * 0.45f + grainB * 0.35f + chip * 0.20f);
    sparkle = lerp(sparkle * 2.6f + 0.18f, 0.62f, smoothstep(0.012f, 0.06f, fp));
    float glint = D * (0.025f + 0.975f * pow(1.0f - saturate(dot(h, view)), 5.0f))
        / max(4.0f * nv + 0.12f, 0.12f);
    color += float3(1.0f, 0.86f, 0.69f) * min(glint * sparkle * lerp(0.55f, 1.25f, wet), 6.0f)
        * 0.22f * solarVisibility * sunVisibility * skyVisibility;

    // distant surface merges into a cool band at the horizon
    float farBlend = smoothstep(28.0f, 150.0f, distanceToCamera);
    float3 farColor = SzRefFromDisplay(float3(50,51,53));
    float keepGlint = sunSide * (1.0f - smoothstep(60.0f, 130.0f, distanceToCamera));
    color = lerp(color, farColor, farBlend * (1.0f - keepGlint * 0.75f));
    color *= lerp(0.10f, 1.0f, smoothstep(-0.16f, 0.02f, sun.y));

    wetOut = film * (1.0f - farBlend);
    normalOut = n;
    return color;
}

// Environment seen by glossy paint, glass and chrome: sky above, asphalt below.
float3 SzRefEnvironment(float3 ray, float3 sun, float blur, float timeSeconds)
{
    float3 sky = SzRefSky(ray, sun, blur, timeSeconds);
    if (ray.y >= 0.0f) return sky;
    float sunSide = pow(saturate(dot(normalize(ray.xz + 0.00001f), normalize(sun.xz))), 18.0f);
    float down = saturate(-ray.y);
    float3 ground = lerp(float3(82,80,81), float3(52,48,45), smoothstep(0.02f, 0.35f, down));
    ground = lerp(ground, float3(196,174,152), sunSide * (1.0f - smoothstep(0.03f, 0.45f, down)));
    float breakup = SzRefNoise(float3(ray.x * 9.0f / (down + 0.08f), 1.0f, ray.z * 9.0f / (down + 0.08f))) - 0.5f;
    ground *= 1.0f + breakup * 0.28f * (1.0f - blur);
    ground *= lerp(0.12f, 1.0f, smoothstep(-0.16f, 0.02f, sun.y));
    float edge = smoothstep(0.0f, 0.012f + blur * 0.18f, down);
    return lerp(sky, SzRefFromDisplay(ground), edge);
}
#endif
