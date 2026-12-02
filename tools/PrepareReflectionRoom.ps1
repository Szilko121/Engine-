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
    $inputFile = [IO.File]::OpenRead($archive)
    $stream = [IO.Compression.GZipStream]::new($inputFile, [IO.Compression.CompressionMode]::Decompress)
    try {
        $outputFile = [IO.File]::Create("$model.tmp")
        try { $stream.CopyTo($outputFile) } finally { $outputFile.Dispose() }
    } finally { $stream.Dispose(); $inputFile.Dispose() }
    [IO.File]::Move("$model.tmp", $model)
}
$names = foreach ($p in 'OakFloor','Walnut') { foreach($s in 'BaseColor','Normal_DX','Roughness') { "$($p)_$s.png" } }
if (@($names | Where-Object { !(Test-Path -LiteralPath (Join-Path $folder $_) -PathType Leaf) }).Count -eq 0) { return }
Add-Type -ReferencedAssemblies System.Drawing,System.Core -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
public static class SzReflectionWood {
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
  public static void Bake(string dir,string prefix,bool floor) {
    int seed=floor?331:679, r=floor?138:123,g=floor?91:76,b=floor?55:48;
    var height=new float[N*N]; var color=new byte[3*N*N]; var rough=new byte[3*N*N]; var normal=new byte[3*N*N];
    Parallel.For(0,N,y=>{
      for(int x=0;x<N;x++){
        int i=y*N+x,j=i*3;
        float drift=Field(x,y,128,512,seed);
        int warp=(x+(int)(drift*.51f))&Mask;
        float fine=Field(warp,y,4,256,seed+1);
        float mid=Field(warp,y,16,512,seed+2);
        float bands=(float)Math.Sin((x+drift*.66f)*(2*Math.PI*128/N));
        float patch=Field(x,y,128,128,seed+3);
        float m=.16f*mid+.075f*fine+4.4f*bands+.15f*patch;
        if(!floor) {
           int row=y/256, seam=y%256;
           m+=.18f*(Hash(21,row,seed)-128);
           if(seam<3 || seam>252)m-=27;
        }
        height[i]=.015f*fine+.013f*mid+.085f*bands;
        color[j]=B(b+.71f*m);color[j+1]=B(g+.88f*m);color[j+2]=B(r+m);
        rough[j]=rough[j+1]=rough[j+2]=B((floor?56:125)+.09f*mid+.06f*fine);
      }
    });
    Parallel.For(0,N,y=>{
      for(int x=0;x<N;x++){
        int j=(y*N+x)*3;
        float dx=-.15f*(height[y*N+((x+1)&Mask)]-height[y*N+((x-1)&Mask)]);
        float dy=-.15f*(height[((y+1)&Mask)*N+x]-height[((y-1)&Mask)*N+x]);
        float n=(float)(1/Math.Sqrt(1+dx*dx+dy*dy));
        normal[j]=B(127.5f*(1+n));normal[j+1]=B(127.5f*(1+dy*n));normal[j+2]=B(127.5f*(1+dx*n));
      }
    });
    Save(dir,prefix+"_BaseColor.png",color);Save(dir,prefix+"_Normal_DX.png",normal);Save(dir,prefix+"_Roughness.png",rough);
  }
  static void Save(string dir,string filename,byte[] pixels){
    string file=Path.Combine(dir,filename),tmp=file+".tmp";
    if(File.Exists(file))return;
    using(var bitmap=new Bitmap(N,N,PixelFormat.Format24bppRgb)){
      var data=bitmap.LockBits(new Rectangle(0,0,N,N),ImageLockMode.WriteOnly,PixelFormat.Format24bppRgb);
      try { for(int y=0;y<N;y++) Marshal.Copy(pixels,y*N*3,IntPtr.Add(data.Scan0,y*data.Stride),N*3); }
      finally { bitmap.UnlockBits(data); }
      bitmap.Save(tmp,ImageFormat.Png);
    }
    File.Move(tmp,file);
  }
}
'@
[SzReflectionWood]::Bake($folder, 'OakFloor', $true)
[SzReflectionWood]::Bake($folder, 'Walnut', $false)
