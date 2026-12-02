[CmdletBinding()]
param([string]$Destination = (Join-Path $PSScriptRoot '..\Projects\My Project\Assets\GI Window Room'))
$ErrorActionPreference = 'Stop'
$folder = [IO.Path]::GetFullPath($Destination)
[IO.Directory]::CreateDirectory($folder) | Out-Null
$names = foreach ($p in 'Wall','Floor') { foreach($s in 'BaseColor','Normal_DX','Roughness') { "$($p)_$s.png" } }
if (@($names | Where-Object { !(Test-Path -LiteralPath (Join-Path $folder $_) -PathType Leaf) }).Count -eq 0) { return }

Add-Type -ReferencedAssemblies System.Drawing,System.Core -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
public static class SzRoomMaps {
  static int BakeHash(int x,int y,int seed) {
    unchecked { uint v=(uint)(x*374761393 + y*668265263 + seed*1274126177);
      v=(v^(v>>13))*1274126177u; return (int)((v^(v>>16))&255); }
  }
  static float Field(int x,int y,int step,int seed) {
    int a=x/step,b=y/step, m=4096/step-1;
    float u=(float)(x%step)/step,v=(float)(y%step)/step;
    u=u*u*(3-2*u);v=v*v*(3-2*v);
    float p=BakeHash(a,b,seed)*(1-u)+BakeHash((a+1)&m,b,seed)*u;
    float q=BakeHash(a,(b+1)&m,seed)*(1-u)+BakeHash((a+1)&m,(b+1)&m,seed)*u;
    return (p*(1-v)+q*v)-128;
  }
  static byte B(float value) { return (byte)Math.Max(0,Math.Min(255,(int)Math.Round(value))); }
  public static void Bake(string dir,string prefix,bool floor) {
    const int n=4096; int seed=floor?1443:7314;
    int r=floor?145:197,g=floor?99:190,b=floor?77:175;
    var height=new float[n*n]; var color=new byte[3*n*n]; var rough=new byte[3*n*n]; var normal=new byte[3*n*n];
    Parallel.For(0,n,y=>{
      for(int x=0;x<n;x++){
        int i=y*n+x,j=i*3;
        float large=Field(x,y,256,seed),mid=Field(x,y,32,seed+1);
        float micro=Field(x,y,4,seed+2);
        float pore=Math.Max(0,-65-micro);
        height[i]=.035f*micro+.014f*mid-.0007f*pore*pore;
        float m=(.053f*large+.040f*mid+.039f*micro)*(floor?1.55f:1);
        color[j]=B(b+m);color[j+1]=B(g+m);color[j+2]=B(r+m);
        rough[j]=rough[j+1]=rough[j+2]=B((floor?191:216)+.055f*mid+.061f*micro);
      }
    });
    Parallel.For(0,n,y=>{
      for(int x=0;x<n;x++){
        int j=(y*n+x)*3;
        float dx=-.11f*(height[y*n+((x+1)&(n-1))]-height[y*n+((x-1)&(n-1))]);
        float dy=-.11f*(height[((y+1)&(n-1))*n+x]-height[((y-1)&(n-1))*n+x]);
        float norm=(float)(1/Math.Sqrt(1+dx*dx+dy*dy));
        normal[j]=B(127.5f*(1+norm));normal[j+1]=B(127.5f*(1+dy*norm));normal[j+2]=B(127.5f*(1+dx*norm));
      }
    });
    Save(dir,prefix+"_BaseColor.png",n,color);
    Save(dir,prefix+"_Normal_DX.png",n,normal);
    Save(dir,prefix+"_Roughness.png",n,rough);
  }
  static void Save(string dir,string name,int n,byte[] pixels){
    string file=Path.Combine(dir,name),tmp=file+".tmp";
    if(File.Exists(file))return;
    using(var bitmap=new Bitmap(n,n,PixelFormat.Format24bppRgb)){
      var data=bitmap.LockBits(new Rectangle(0,0,n,n),ImageLockMode.WriteOnly,PixelFormat.Format24bppRgb);
      try { for(int y=0;y<n;y++) Marshal.Copy(pixels,y*n*3,IntPtr.Add(data.Scan0,y*data.Stride),n*3); }
      finally { bitmap.UnlockBits(data); }
      bitmap.Save(tmp,ImageFormat.Png);
    }
    File.Move(tmp,file);
  }
}
'@
[SzRoomMaps]::Bake($folder, 'Wall', $false)
[SzRoomMaps]::Bake($folder, 'Floor', $true)
