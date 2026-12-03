[CmdletBinding()]
param([string]$Destination = (Join-Path $PSScriptRoot '..\Projects\My Project\Assets\Reflection Reference'))
$ErrorActionPreference = 'Stop'
$folder = [IO.Path]::GetFullPath($Destination)
[IO.Directory]::CreateDirectory($folder) | Out-Null
foreach ($mesh in 'BevelPanel','PlankFloor') {
    $model = Join-Path $folder "$mesh.szmesh"
    if (Test-Path -LiteralPath $model -PathType Leaf) { continue }
    $archive = Join-Path $folder "$mesh.szmesh.gz"
    if (!(Test-Path -LiteralPath $archive -PathType Leaf)) { throw "Required model archive not present: $archive" }
    $temporary = "$model.tmp"
    try {
        $inputFile = [IO.File]::OpenRead($archive)
        try {
            $stream = [IO.Compression.GZipStream]::new($inputFile, [IO.Compression.CompressionMode]::Decompress)
            try {
                $outputFile = [IO.File]::Create($temporary)
                try { $stream.CopyTo($outputFile) } finally { $outputFile.Dispose() }
            } finally { $stream.Dispose() }
        } finally { $inputFile.Dispose() }
        [IO.File]::Move($temporary, $model)
    } finally {
        if ([IO.File]::Exists($temporary)) {
            Remove-Item -LiteralPath $temporary -ErrorAction SilentlyContinue
        }
    }
}
$names = foreach ($p in 'OakFloor_V2','Walnut_V2','Cladding_V2','Graphite_V2') { foreach($s in 'BaseColor','Normal_DX','Roughness') { "$($p)_$s.png" } }
if (@($names | Where-Object { !(Test-Path -LiteralPath (Join-Path $folder $_) -PathType Leaf) }).Count -eq 0) { return }
Add-Type -ReferencedAssemblies System.Drawing,System.Core -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
public static class SzReflectionMaterials {
  const int N=4096,Mask=N-1;
  static float Field(int x,int y,int sx,int sy,int seed) {
    int a=x/sx,b=y/sy; float u=(float)(x%sx)/sx,v=(float)(y%sy)/sy;
    u=u*u*(3-2*u);v=v*v*(3-2*v);
    int ax=(a+1)%(N/sx), by=(b+1)%(N/sy);
    float p=Hash(a,b,seed)*(1-u)+Hash(ax,b,seed)*u;
    float q=Hash(a,by,seed)*(1-u)+Hash(ax,by,seed)*u;
    return (p*(1-v)+q*v)-128;
  }
  static int Hash(int x,int y,int k) {
    unchecked { uint v=(uint)(x*374761393+y*668265263+k*1274126177);
      v=(v^(v>>13))*1274126177u;return (int)((v^(v>>16))&255); }
  }
  static byte B(float value){return (byte)Math.Max(0,Math.Min(255,(int)Math.Round(value)));}
  static float TorusLine(float x,float period,float width) {
    float q=x-(float)Math.Floor(x/period+.5f)*period;
    float t=Math.Max(0,1-Math.Abs(q)/width);return t*t;
  }
  public static void Bake(string dir,string prefix,int kind) {
    bool floor=kind==0, graphite=kind==3;
    int seed=new int[]{331,679,491,172}[kind];
    int r=new int[]{139,104,121,55}[kind],g=new int[]{91,59,96,63}[kind],b=new int[]{52,34,72,72}[kind];
    var height=new float[N*N]; var color=new byte[3*N*N]; var rough=new byte[3*N*N]; var normal=new byte[3*N*N];
    Parallel.For(0,N,y=>{
      for(int x=0;x<N;x++){
        int i=y*N+x,j=i*3;
        float m,rv;
        if(graphite) {
          float slow=Field(x,y,128,128,seed)*.021f;
          float finer=Field(x,y,16,16,seed+1)*.008f;
          float traces=(TorusLine(x+2*y+80,2048,5)+TorusLine(2*x-y+270,4096,4));
          m=slow+finer-3.7f*traces; rv=163+slow; height[i]=.02f*slow-.018f*traces;
        } else {
          // Grain stretches lengthwise. Only the color carries the strongest
          // growth rings; the lacquer and relief remain much smoother.
          int u=floor?x:y,v=floor?y:x;
          float drift=Field(u,v,256,512,seed);
          int warp=(u+(int)(drift*1.52f))&Mask;
          float early=Field(warp,v,128,1024,seed+1);
          float detail=Field(warp,v,16,1024,seed+2);
          float fiber=Field(warp,v,4,512,seed+3);
          float phase=(u+drift*1.45f+early*.82f)*(float)(2*Math.PI*48/N);
          float line=(float)Math.Pow(Math.Max(0,Math.Cos(phase)),6);
          float ribbon=Field(u,v,512,512,seed+4);
          m=.14f*early+.175f*detail+.07f*fiber+.135f*ribbon-14*line;
          if(!floor) {
            float seam=TorusLine(u+15,384,4);
            m-=12*seam;
          }
          rv=(floor?61:117)+.030f*detail+.035f*ribbon+1.6f*line;
          height[i]=.0028f*fiber+.0040f*detail-.035f*line;
        }
        color[j]=B(b+.71f*m);color[j+1]=B(g+.88f*m);color[j+2]=B(r+m);
        rough[j]=rough[j+1]=rough[j+2]=B(rv);
      }
    });
    Parallel.For(0,N,y=>{
      for(int x=0;x<N;x++){
        int j=(y*N+x)*3;
        float dx=-.10f*(height[y*N+((x+1)&Mask)]-height[y*N+((x-1)&Mask)]);
        float dy=-.10f*(height[((y+1)&Mask)*N+x]-height[((y-1)&Mask)*N+x]);
        float n=(float)(1/Math.Sqrt(1+dx*dx+dy*dy));
        normal[j]=B(127.5f*(1+n));normal[j+1]=B(127.5f*(1+dy*n));normal[j+2]=B(127.5f*(1+dx*n));
      }
    });
    Save(dir,prefix+"_BaseColor.png",color);Save(dir,prefix+"_Normal_DX.png",normal);Save(dir,prefix+"_Roughness.png",rough);
  }
  static void Save(string dir,string filename,byte[] pixels){
    string file=Path.Combine(dir,filename),tmp=file+".tmp";
    if(File.Exists(file))return;
    try {
      using(var bitmap=new Bitmap(N,N,PixelFormat.Format24bppRgb)){
        var data=bitmap.LockBits(new Rectangle(0,0,N,N),ImageLockMode.WriteOnly,PixelFormat.Format24bppRgb);
        try { for(int y=0;y<N;y++) Marshal.Copy(pixels,y*N*3,IntPtr.Add(data.Scan0,y*data.Stride),N*3); }
        finally { bitmap.UnlockBits(data); }
        bitmap.Save(tmp,ImageFormat.Png);
      }
      File.Move(tmp,file);
    } finally {
      if(File.Exists(tmp)) {
        try { File.Delete(tmp); } catch(IOException) {} catch(UnauthorizedAccessException) {}
      }
    }
  }
}
'@
[SzReflectionMaterials]::Bake($folder, 'OakFloor_V2', 0)
[SzReflectionMaterials]::Bake($folder, 'Walnut_V2', 1)
[SzReflectionMaterials]::Bake($folder, 'Cladding_V2', 2)
[SzReflectionMaterials]::Bake($folder, 'Graphite_V2', 3)
