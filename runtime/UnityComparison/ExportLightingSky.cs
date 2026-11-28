using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEditor.Formats.Fbx.Exporter;
using UnityEngine;
using UnityEngine.SceneManagement;

// Runs once when the export request exists. Reads the open scene without saving it.
[InitializeOnLoad]
public static class ExportLightingSky
{
    static readonly string Output = @"C:\Users\cseke\Downloads\MyEngine\assets\LightingSky";
    [Serializable] class Item {
        public string name, mesh;
        public bool active;
        public Vector3 position, scale, forward, up;
        public string[] materials;
    }
    [Serializable] class Surface {
        public string id, name, texture;
        public Color color, emission;
        public float metallic, roughness;
        public Vector2 tiling, offset;
        public bool cutout;
        public float cutoff;
    }
    [Serializable] class Lamp {
        public string name, type;
        public Vector3 position, forward;
        public Color color;
        public float intensity, range, angle;
        public string unit;
    }
    [Serializable] class Snapshot {
        public Vector3 position, forward;
        public float fov, aspect;
        public List<Item> objects = new List<Item>();
        public List<Surface> materials = new List<Surface>();
        public List<Lamp> lights = new List<Lamp>();
    }
    [Serializable] class ReferenceView {
        public Vector3 position, forward;
        public float fov, aspect;
    }
    static ExportLightingSky() {
        EditorApplication.delayCall += Export;
        SceneView.duringSceneGui += RecordView;
    }
    static void RecordView(SceneView view) {
        var framing=Path.Combine(Output,"frame.request");
        if(File.Exists(framing) && Event.current.type==EventType.Repaint &&
            SceneManager.GetActiveScene().path=="Assets/LightingSkyDemo/Lighting Sky Demo.unity") {
            File.Delete(framing);
            var pivot=new Vector3(-3.868f,0.72f,-2.9f);
            var rotation=Quaternion.LookRotation(new Vector3(-0.54f,-0.13f,-0.83f));
            EditorApplication.delayCall+=()=> {
                view.orthographic=false;
                view.LookAtDirect(pivot,rotation,2.65f);
                view.Repaint();
            };
            return;
        }
        var request=Path.Combine(Output,"view.request");
        if(!File.Exists(request) || Event.current.type!=EventType.Repaint ||
            SceneManager.GetActiveScene().path!="Assets/LightingSkyDemo/Lighting Sky Demo.unity") return;
        var c=view.camera;
        var projection=c.projectionMatrix;
        var pose=new ReferenceView {position=c.transform.position,forward=c.transform.forward,
            fov=2*Mathf.Atan(1f/projection.m11)*Mathf.Rad2Deg,aspect=projection.m11/projection.m00};
        File.WriteAllText(Path.Combine(Output,"view.json"),JsonUtility.ToJson(pose,true));
        File.Delete(request);
    }
    [MenuItem("Tools/MyEngine/Export Lighting Sky")]
    static void Export() {
        var request = Path.Combine(Output, "export.request");
        if (!File.Exists(request)) return;
        var scene = SceneManager.GetActiveScene();
        if (scene.path != "Assets/LightingSkyDemo/Lighting Sky Demo.unity") return;
        try {
            var camera = SceneView.lastActiveSceneView.camera;
            var data = new Snapshot { position=camera.transform.position, forward=camera.transform.forward,
                fov=camera.fieldOfView, aspect=camera.aspect };
            var meshes = new Dictionary<Mesh,string>();
            var surfaces = new Dictionary<Material,string>();
            var options = new ExportModelOptions { ExportFormat=ExportFormat.Binary, ModelAnimIncludeOption=Include.Model,
                ObjectPosition=ObjectPosition.WorldAbsolute };
            foreach (var root in scene.GetRootGameObjects()) {
                foreach (var renderer in root.GetComponentsInChildren<MeshRenderer>()) {
                    if (!renderer.enabled) continue;
                    var mesh = renderer.GetComponent<MeshFilter>()?.sharedMesh;
                    if (mesh == null) continue;
                    if (!meshes.TryGetValue(mesh, out var key)) {
                        key = "Mesh_" + meshes.Count.ToString("D4");
                        meshes.Add(mesh,key);
                        var temp = new GameObject(key);
                        try {
                            temp.AddComponent<MeshFilter>().sharedMesh = mesh;
                            temp.AddComponent<MeshRenderer>().sharedMaterials = renderer.sharedMaterials;
                            if (ModelExporter.ExportObject(Path.Combine(Output,key+".fbx"),temp,options)==null)
                                throw new IOException("FBX export failed: "+key);
                        } finally { UnityEngine.Object.DestroyImmediate(temp); }
                    }
                    var t=renderer.transform;
                    var ids=new List<string>();
                    foreach(var mat in renderer.sharedMaterials) {
                        if(!mat) { ids.Add(""); continue; }
                        if(!surfaces.TryGetValue(mat,out var id)) {
                            id="Surface_"+surfaces.Count.ToString("D4"); surfaces.Add(mat,id);
                            string prop=mat.HasProperty("_BaseColorMap")?"_BaseColorMap":"_MainTex";
                            var tex=mat.HasProperty(prop)?mat.GetTexture(prop):null;
                            var path=tex?AssetDatabase.GetAssetPath(tex):"";
                            data.materials.Add(new Surface {id=id,name=mat.name,
                                texture=File.Exists(path)?Path.GetFullPath(path):"",
                                tiling=tex?mat.GetTextureScale(prop):Vector2.one,
                                offset=tex?mat.GetTextureOffset(prop):Vector2.zero,
                                cutout=(mat.HasProperty("_AlphaCutoffEnable") && mat.GetFloat("_AlphaCutoffEnable")>0)
                                    || mat.IsKeywordEnabled("_ALPHATEST_ON"),
                                cutoff=mat.HasProperty("_AlphaCutoff")?mat.GetFloat("_AlphaCutoff"):0.5f,
                                color=mat.HasProperty("_BaseColor")?mat.GetColor("_BaseColor"):mat.HasProperty("_Color")?mat.color:Color.white,
                                emission=mat.HasProperty("_EmissiveColor")?mat.GetColor("_EmissiveColor"):Color.black,
                                roughness=1-(mat.HasProperty("_Smoothness")?mat.GetFloat("_Smoothness"):0.5f),
                                metallic=mat.HasProperty("_Metallic")?mat.GetFloat("_Metallic"):0});
                        }
                        ids.Add(id);
                    }
                    data.objects.Add(new Item{name=t.name,mesh=key,active=t.gameObject.activeInHierarchy,position=t.position,scale=t.lossyScale,
                        forward=t.forward,up=t.up,materials=ids.ToArray()});
                }
                foreach(var light in root.GetComponentsInChildren<Light>()) {
                    if(!light.enabled || !light.gameObject.activeInHierarchy)continue;
                    data.lights.Add(new Lamp{name=light.name,type=light.type.ToString(),position=light.transform.position,
                        forward=light.transform.forward,color=light.color,intensity=light.intensity,unit=light.lightUnit.ToString(),
                        range=light.range,angle=light.spotAngle});
                }
            }
            var cube=AssetDatabase.LoadAssetAtPath<Cubemap>("Assets/LightingSkyDemo/reddot_sky_garage_nobg.png");
            var skyMat=new Material(Shader.Find("Hidden/MyEngineExportCubemap"));
            var rt=RenderTexture.GetTemporary(4096,2048,0,RenderTextureFormat.ARGBHalf,RenderTextureReadWrite.Linear);
            var old=RenderTexture.active;
            var panorama=new Texture2D(4096,2048,TextureFormat.RGBAHalf,false,true);
            try {
                skyMat.SetTexture("_Sky",cube);
                Graphics.Blit(null,rt,skyMat);
                RenderTexture.active=rt;
                panorama.ReadPixels(new Rect(0,0,4096,2048),0,0);
                panorama.Apply();
                File.WriteAllBytes(Path.Combine(Output,"Panorama.exr"),panorama.EncodeToEXR(Texture2D.EXRFlags.CompressZIP));
            } finally {
                RenderTexture.active=old;
                RenderTexture.ReleaseTemporary(rt);
                UnityEngine.Object.DestroyImmediate(panorama);
                UnityEngine.Object.DestroyImmediate(skyMat);
            }
            File.WriteAllText(Path.Combine(Output,"scene.json"),JsonUtility.ToJson(data,true));
            File.Delete(request);
        } catch(Exception e) { File.WriteAllText(Path.Combine(Output,"export-error.log"),e.ToString()); Debug.LogException(e); }
    }
}
