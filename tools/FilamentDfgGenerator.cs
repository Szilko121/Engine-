using System;
using System.IO;
using System.Globalization;
public static class FilamentDfgGenerator {
 public static void Write(string path) {
  const int size=32, samples=1024;
  using(var w=new StreamWriter(path)) {
   w.WriteLine("// Filament v1.81.0 CubemapIBL.cpp DFV_Multiscatter adapted to a 32x32 HLSL LUT.");
   w.WriteLine("static const float2 FilamentDfg[1024] = {");
   for(int y=0;y<size;y++) for(int x=0;x<size;x++) {
    double nv=(x+.5)/size, p=(y+.5)/size, a=p*p, vx=Math.Sqrt(1-nv*nv), sx=0, sy=0;
    for(uint i=0;i<samples;i++) {
     uint bits=i;
     bits=(bits<<16)|(bits>>16);
     bits=((bits&0x55555555u)<<1)|((bits&0xAAAAAAAAu)>>1);
     bits=((bits&0x33333333u)<<2)|((bits&0xCCCCCCCCu)>>2);
     bits=((bits&0x0F0F0F0Fu)<<4)|((bits&0xF0F0F0F0u)>>4);
     bits=((bits&0x00FF00FFu)<<8)|((bits&0xFF00FF00u)>>8);
     double u=bits*2.3283064365386963e-10, phi=2*Math.PI*i/samples;
     double hz=Math.Sqrt((1-u)/(1+(a*a-1)*u)), hx=Math.Sqrt(1-hz*hz)*Math.Cos(phi);
     double vh=Math.Max(0,vx*hx+nv*hz), nl=Math.Max(0,2*vh*hz-nv);
     if(nl<=0)continue;
     double v=.5/(nl*Math.Sqrt(nv*nv*(1-a*a)+a*a)+nv*Math.Sqrt(nl*nl*(1-a*a)+a*a));
     double weight=v*nl*vh/hz, fc=Math.Pow(1-vh,5);
     sx+=weight*fc; sy+=weight;
    }
    w.WriteLine("float2("+ (sx*4/samples).ToString("G9",CultureInfo.InvariantCulture)+","+(sy*4/samples).ToString("G9",CultureInfo.InvariantCulture)+"),");
   }
   w.WriteLine("};");
   w.WriteLine(@"float2 FilamentDFG(float perceptual, float noV) {
 float2 p=saturate(float2(noV,perceptual))*32-.5;
 int2 i=int2(floor(p)); float2 t=frac(p);
 int2 a=clamp(i,0,31), b=clamp(i+1,0,31);
 return lerp(lerp(FilamentDfg[a.y*32+a.x],FilamentDfg[a.y*32+b.x],t.x),
             lerp(FilamentDfg[b.y*32+a.x],FilamentDfg[b.y*32+b.x],t.x),t.y);
}");
  }
 }
}
