using System;
using System.IO;
using System.Threading.Tasks;
public static class FilamentEnvironmentGenerator {
 static float[] source;
 static double[] Sample(double x,double y,double z) {
  double u=Math.Atan2(x,z)/(2*Math.PI)+.5, v=Math.Acos(Math.Max(-1,Math.Min(1,y)))/Math.PI;
  double px=u*2048-.5, py=v*1024-.5;
  int ix=(int)Math.Floor(px), iy=(int)Math.Floor(py);
  double tx=px-Math.Floor(px),ty=py-Math.Floor(py);
  var result=new double[3];
  for(int j=0;j<2;j++)for(int i=0;i<2;i++){
   int index=(Math.Max(0,Math.Min(1023,iy+j))*2048+((ix+i)&2047))*3;
   double w=(i==0?1-tx:tx)*(j==0?1-ty:ty);
   for(int c=0;c<3;c++)result[c]+=source[index+c]*w;
  }
  return result;
 }
 public static void Generate(string input,string output) {
  byte[] raw=File.ReadAllBytes(input);
  source=new float[2048*1024*3];
  for(int i=0;i<2048*1024;i++){
   double e=raw[4*i+3]==0?0:Math.Pow(2,raw[4*i+3]-136);
   for(int c=0;c<3;c++)source[i*3+c]=(float)(raw[4*i+c]*e);
  }
  using(var writer=new BinaryWriter(File.Create(output))){
   for(int level=0;level<8;level++){
    int width=Math.Max(1,256>>level),height=width;
    var pixels=new float[width*height*6*3];
    double perceptual=level/7.0,alpha=perceptual*perceptual;
    Parallel.For(0,height*6,row=>{
     int face=row/height,y=row%height;
     for(int x=0;x<width;x++){
      double phi=((x+.5)/width-.5)*2*Math.PI,theta=(y+.5)/height*Math.PI;
            double uface=2*(x+.5)/width-1,vface=2*(y+.5)/height-1;
      double nx=0,ny=0,nz=0;
      switch(face){
       case 0:nx=1;ny=-vface;nz=-uface;break;
       case 1:nx=-1;ny=-vface;nz=uface;break;
       case 2:nx=uface;ny=1;nz=vface;break;
       case 3:nx=uface;ny=-1;nz=-vface;break;
       case 4:nx=uface;ny=-vface;nz=1;break;
       default:nx=-uface;ny=-vface;nz=-1;break;
      }
      double normalLength=Math.Sqrt(nx*nx+ny*ny+nz*nz);
      nx/=normalLength;ny/=normalLength;nz/=normalLength;
      double ax=Math.Abs(ny)<.99?0:1,ay=Math.Abs(ny)<.99?1:0;
      double tx=ay*nz,ty=-ax*nz,tz=ax*ny-ay*nx,tl=Math.Sqrt(tx*tx+ty*ty+tz*tz);
      tx/=tl;ty/=tl;tz/=tl;
      double bx=ny*tz-nz*ty,by=nz*tx-nx*tz,bz=nx*ty-ny*tx;
      double r=0,g=0,b=0,total=0;
      int count=level==0?1:256;
      for(uint i=0;i<count;i++){
       uint bits=i;bits=(bits<<16)|(bits>>16);bits=((bits&0x55555555u)<<1)|((bits&0xAAAAAAAAu)>>1);
       bits=((bits&0x33333333u)<<2)|((bits&0xCCCCCCCCu)>>2);bits=((bits&0x0F0F0F0Fu)<<4)|((bits&0xF0F0F0F0u)>>4);
       bits=((bits&0x00FF00FFu)<<8)|((bits&0xFF00FF00u)>>8);
       double u=bits*2.3283064365386963e-10,p=2*Math.PI*i/count;
       double hz=Math.Sqrt((1-u)/(1+(alpha*alpha-1)*u)),rr=Math.Sqrt(Math.Max(0,1-hz*hz));
       double hx=rr*Math.Cos(p),hy=rr*Math.Sin(p);
       double wx=tx*hx+bx*hy+nx*hz,wy=ty*hx+by*hy+ny*hz,wz=tz*hx+bz*hy+nz*hz;
       double lx=2*hz*wx-nx,ly=2*hz*wy-ny,lz=2*hz*wz-nz;
       double nl=Math.Max(0,nx*lx+ny*ly+nz*lz);
       if(nl<=0)continue;
       var color=Sample(lx,ly,lz);
       r+=color[0]*nl;g+=color[1]*nl;b+=color[2]*nl;total+=nl;
      }
      int at=(row*width+x)*3;
      pixels[at]=(float)(r/Math.Max(total,1e-8));pixels[at+1]=(float)(g/Math.Max(total,1e-8));pixels[at+2]=(float)(b/Math.Max(total,1e-8));
     }
    });
    foreach(float value in pixels)writer.Write(value);
   }
  }
 }
}
