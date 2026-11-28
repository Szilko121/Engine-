using System;
using System.Collections.Generic;
using System.Reflection;
using System.Runtime.InteropServices;
namespace SzEngine {
    [StructLayout(LayoutKind.Sequential)]
    public struct Vector3 { public float x,y,z; }
    public class Transform { public Vector3 localPosition, localEulerAngles; }
    public abstract class MonoBehaviour {
        public readonly Transform transform = new Transform();
        public virtual void Start() {}
        public virtual void Update(float deltaTime) {}
        public virtual void OnDestroy() {}
    }
    public static class Host {
        [StructLayout(LayoutKind.Sequential)]
        struct Frame { public Vector3 position, rotation; public float dt; }
        static readonly Dictionary<long,MonoBehaviour> objects = new Dictionary<long,MonoBehaviour>();
        public static int Invoke(string args) {
            try {
                string[] a=args.Split('|');
                long id=long.Parse(a[1]);
                IntPtr ptr=new IntPtr(long.Parse(a[2]));
                Frame f=(Frame)Marshal.PtrToStructure(ptr,typeof(Frame));
                MonoBehaviour b;
                if(a[0]=="Start") objects[id]= (MonoBehaviour)Activator.CreateInstance(typeof(Host).Assembly.GetType(a[3],true));
                if(!objects.TryGetValue(id,out b)) return 1;
                b.transform.localPosition=f.position; b.transform.localEulerAngles=f.rotation;
                if(a[0]=="Start") b.Start();
                else if(a[0]=="Update") b.Update(f.dt);
                else { objects.Remove(id); b.OnDestroy(); }
                f.position=b.transform.localPosition; f.rotation=b.transform.localEulerAngles;
                Marshal.StructureToPtr(f,ptr,false); return 0;
            } catch(Exception e) { System.Diagnostics.Trace.WriteLine(e); return 1; }
        }
    }
}
