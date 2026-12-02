"""CPU/reference contract checks; not HLSL compilation or GPU execution."""
from pathlib import Path
import base64
import json
import math
import unittest

ROOT = Path(__file__).resolve().parents[1]

def read(path):
    return (ROOT / path).read_text(encoding="utf-8-sig")

def composite(original, old_probe, response, incoming):
    return tuple(min(64000.0, max(0.0, o - p + max(0.0, i) * r))
                 for o, p, r, i in zip(original, old_probe, response, incoming))

class SignedDiffuseMath(unittest.TestCase):
    def test_signed_negative(self):
        self.assertEqual(composite((2., 2., 2.), (1., 1., 1.), (.5, .5, .5),
                                   (0., 0., 0.)), (1., 1., 1.))

    def test_no_double_count(self):
        self.assertEqual(composite((2., 3., 4.), (.5, 1., 1.5), (.5, .5, .5),
                                   (1., 2., 3.)), (2., 3., 4.))

    def test_zero_response(self):
        self.assertEqual(composite((1., 2., 3.), (0., 0., 0.), (0., 0., 0.),
                                   (50., 50., 50.)), (1., 2., 3.))

    def test_positive_and_negative_channels(self):
        self.assertEqual(composite((2., 2., 2.), (.5, .5, .5), (.5, .5, .5),
                                   (2., 0., 1.)), (2.5, 1.5, 2.))

    def test_protect_direct_sky_emission_and_specular(self):
        nonprobe = (1.2, 0.5, 4.0)
        response = (0.25, 0.1, 0.01)
        probe = tuple(x * r for x, r in zip((3., 2., 1.), response))
        original = tuple(n + p for n, p in zip(nonprobe, probe))
        replacement = (1., 4., 0.)
        expected = tuple(n + r * i for n, r, i in zip(nonprobe, response, replacement))
        for a, b in zip(composite(original, probe, response, replacement), expected):
            self.assertAlmostEqual(a, b)

class IntegrationContract(unittest.TestCase):
    def test_shader_mirrors(self):
        for name in ("Scene.hlsl", "GIScreen.hlsl"):
            self.assertEqual(read("shaders/" + name),
                             read("editor/Engine/SzRenderer/Shaders/" + name))
        self.assertEqual(read("shaders/GIScreen.hlsl"),
                         read("Projects/My Project/Assets/Shaders/GIScreen.hlsl"))

    def test_mrt_contract(self):
        ctx = read("src/Renderer/DX12/DX12Context.cpp")
        pso = read("src/Renderer/DX12/DX12Pipeline.cpp")
        shader = read("shaders/Scene.hlsl")
        for token in ("FrameCount+7", "FrameCount + 7", "motion?(giTargets?7:5):2",
                      "ResourceBarrier(7, begin)", "ResourceBarrier(7, end)",
                      "m_SceneGIProbeRtv", "m_SceneGIResponseRtv"):
            self.assertIn(token, ctx)
        for token in ("NumRenderTargets = 7",
                      "RTVFormats[5] = DXGI_FORMAT_R32G32B32A32_FLOAT",
                      "RTVFormats[6] = DX12Context::SceneColorFormat"):
            self.assertIn(token, pso)
        self.assertIn("GIProbeContribution : SV_Target5", shader)
        self.assertIn("GIDiffuseResponse : SV_Target6", shader)

    def test_descriptor_contract(self):
        host = read("src/Renderer/DX12/DX12DDGI.cpp")
        shader = read("shaders/GIScreen.hlsl")
        self.assertIn("ScreenSrvCount=12", host)
        self.assertIn("BaseShaderRegister=msaa?27u:25u", host)
        for reg in (25, 26, 27, 28):
            self.assertIn(f"register(t{reg})", shader)
        self.assertIn("original.rgb-oldProbe+replacement", shader)
        self.assertIn("abs(g.w-p.a)>1e-6f", shader)

    def test_ray_material_abi(self):
        host = read("src/Renderer/DX12/DX12DDGI.cpp")
        trace = read("src/Renderer/DX12/DX12TraceScene.cpp")
        shader = read("shaders/GITraceCommon.hlsli")
        self.assertIn("sizeof(GIMaterial)==128", host)
        self.assertIn("float4 surface;", shader)
        self.assertIn("float4 extra;", shader)
        self.assertEqual(shader, read("editor/Engine/SzRenderer/Shaders/GITraceCommon.hlsli"))
        self.assertEqual(shader, read("Projects/My Project/Assets/Shaders/GITraceCommon.hlsli"))
        self.assertIn("item.ValidGeometry()", trace)
        self.assertEqual(host.count("item.ValidGeometry()"), 2)
        self.assertIn("item.legacyVisible ? 3u : 1u", trace)
        self.assertIn("TraceRayInline(GITraceScene, 0, 1, ray)", shader)
        self.assertIn("TraceRayInline(SceneAcceleration,0,2,ray)", read("shaders/Scene.hlsl"))
        self.assertIn("materialsChanged", host)

    def test_light_alias_contract(self):
        host = read("src/Core/Application.cpp")
        shader = read("shaders/GITraceCommon.hlsli")
        self.assertIn("aliasOffset=32ull+sizeof(SceneLightRecord)*lights.size()", host)
        self.assertIn("tileOffset=aliasOffset+sizeof(Lighting::LightAliasEntry)*alias.size()", host)
        self.assertIn("aliasBase=32u+64u*count", shader)
        self.assertIn("Load4(aliasBase+16u*column)", shader)
        self.assertIn("Load(aliasBase+16u*i+8u)", shader)
        self.assertIn("budget=min(count,8u)", shader)
        self.assertIn("sizeof(LightAliasEntry)==16", read("src/Renderer/Lighting/LightAlias.hpp"))

    def test_layered_bsdf_and_texture_contract(self):
        host = read("src/Renderer/DX12/DX12DDGI.cpp")
        trace = read("shaders/GITraceCommon.hlsli")
        self.assertIn("uint4 detailMap;", trace)
        self.assertIn("float4 mapControls;", trace)
        self.assertIn("GI_ROUGHNESS_MAP=16u", trace)
        self.assertIn("GIHitTextureFrame", trace)
        self.assertIn("GISampleFilteredMap", trace)
        self.assertIn("GISampleBSDF(h.material", trace)
        self.assertIn("throughput/=survival", trace)
        self.assertIn("clamp(bounces,1,4)", trace)
        self.assertIn("sun.w=float(v.updates&0x00ffffffu)", host)
        self.assertIn("NormalizeRays(settings.rays)>=128?2.0f:1.0f", host)
        for name in ("GIBSDF.hlsli", "GITraceCommon.hlsli", "DDGITrace.hlsl", "GIScreen.hlsl"):
            shader = read("shaders/" + name)
            self.assertEqual(shader, read("editor/Engine/SzRenderer/Shaders/" + name))
            self.assertEqual(shader, read("Projects/My Project/Assets/Shaders/" + name))

    def test_reference_scene(self):
        g = json.loads(read("tools/RTXPTDemo/SzEngine-Cornell.gltf"))
        s = json.loads(read("tools/RTXPTDemo/SzEngine-Cornell.scene.json"))
        raw = base64.b64decode(g["buffers"][0]["uri"].split(",", 1)[1], validate=True)
        self.assertEqual(len(raw), g["buffers"][0]["byteLength"])
        self.assertEqual(len(g["nodes"]), 7)
        self.assertEqual(len(g["materials"]), 7)
        self.assertEqual(s["models"], ["SzEngine-Cornell.gltf"])
        self.assertEqual(sum(n.get("type") == "PointLight" for n in s["graph"]), 1)
        self.assertEqual(sum(n.get("type") == "PerspectiveCameraEx" for n in s["graph"]), 1)
        for v in g["bufferViews"]:
            self.assertEqual(v["byteOffset"] % 4, 0)
            self.assertLessEqual(v["byteOffset"] + v["byteLength"], len(raw))
        for a in g["accessors"]:
            width = {5123: 2, 5126: 4}[a["componentType"]]
            channels = {"SCALAR": 1, "VEC3": 3}[a["type"]]
            self.assertLessEqual(a["count"] * width * channels,
                                 g["bufferViews"][a["bufferView"]]["byteLength"])

if __name__ == "__main__":
    unittest.main()
