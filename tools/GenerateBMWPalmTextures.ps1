$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$assetDirectory = Join-Path $repo 'assets\Materials\BMW Palm Showcase'
$projectDirectory = Join-Path $repo 'Projects\My Project\Assets\Materials\BMW Palm Showcase'
New-Item -ItemType Directory -Force -Path $assetDirectory | Out-Null

$generator = @'
using System;
using System.IO;

public static class BMWPalmTextureGenerator
{
    static uint Hash(int x, int y, int seed)
    {
        unchecked {
            uint h=(uint)x*0x9e3779b9u+(uint)y*0x85ebca6bu+(uint)seed*0xc2b2ae35u;
            h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu; h^=h>>16;
            return h;
        }
    }
    static float Unit(int x,int y,int seed) { return (Hash(x,y,seed)>>8)*(1.0f/16777215.0f); }
    static float Smooth(float t) { return t*t*(3.0f-2.0f*t); }
    static int Mod(int value,int period) { int m=value%period; return m<0?m+period:m; }
    static float Noise(int x,int y,int side,int cellsX,int cellsY,int seed)
    {
        float fx=(float)x*cellsX/side, fy=(float)y*cellsY/side;
        int ix=(int)Math.Floor(fx), iy=(int)Math.Floor(fy);
        float tx=Smooth(fx-ix),ty=Smooth(fy-iy);
        float a=Unit(Mod(ix,cellsX),Mod(iy,cellsY),seed), b=Unit(Mod(ix+1,cellsX),Mod(iy,cellsY),seed);
        float c=Unit(Mod(ix,cellsX),Mod(iy+1,cellsY),seed), d=Unit(Mod(ix+1,cellsX),Mod(iy+1,cellsY),seed);
        return (a+(b-a)*tx)+((c+(d-c)*tx)-(a+(b-a)*tx))*ty;
    }
    static byte Byte(float x) { return (byte)Math.Max(0,Math.Min(255,(int)Math.Round(x))); }
    static uint Pixel(byte r,byte g,byte b) { return 0xff000000u|((uint)r<<16)|((uint)g<<8)|b; }
    static float Height(int x,int y,int side,int type)
    {
        if(type==0) return Noise(x,y,side,180,180,17)*0.58f+Noise(x,y,side,560,560,29)*0.32f+Noise(x,y,side,1024,1024,31)*0.10f;
        if(type==1) return Noise(x,y,side,84,10,41)*0.66f+Noise(x,y,side,320,24,47)*0.34f;
        if(type==2) return Noise(x,y,side,74,74,53)*0.72f+Noise(x,y,side,270,270,59)*0.28f;
        if(type==3) return Noise(x,y,side,190,190,67)*0.70f+Noise(x,y,side,620,620,71)*0.30f;
        return Noise(x,y,side,104,30,73)*0.55f+Noise(x,y,side,370,110,79)*0.45f;
    }
    static void SaveRaw(string path,uint[] pixels)
    {
        using(var stream=new FileStream(path,FileMode.Create,FileAccess.Write,FileShare.None))
        using(var writer=new BinaryWriter(stream)) foreach(uint p in pixels) writer.Write(p);
    }
    static void GenerateMaterial(string directory,string stem,int size,int type,int normalScale)
    {
        uint[] albedo=new uint[size*size],normal=new uint[size*size],roughness=new uint[size*size],ao=new uint[size*size];
        float[] heightField=new float[size*size];
        for(int y=0;y<size;y++) for(int x=0;x<size;x++) heightField[y*size+x]=Height(x,y,size,type);
        for(int y=0;y<size;y++) for(int x=0;x<size;x++) {
            int i=y*size+x;
            float broad=Noise(x,y,size,type==1?5:4,type==1?9:4,101+type);
            float medium=Noise(x,y,size,type==1?24:18,type==1?72:18,131+type);
            float aggregate=Noise(x,y,size,84,84,151+type);
            float fine=Noise(x,y,size,520,520,181+type);
            float pore=Unit(x,y,211+type);
            float r,g,b,rough;
            if(type==0) {
                float fracture=Math.Abs(Noise(x,y,size,17,17,239)-0.5f);
                bool cracked=fracture<0.012f && Noise(x,y,size,4,4,241)>0.64f;
                float v=119.0f+(broad-0.5f)*12+(medium-0.5f)*20+(aggregate-0.5f)*17+(fine-0.5f)*8+(pore-0.5f)*6-(cracked?20:0);
                r=v+2.0f; g=v+1.0f; b=v-1.0f;
                rough=0.80f+(aggregate-0.5f)*0.15f+(fine-0.5f)*0.05f+(cracked?0.08f:0);
            } else if(type==1) {
                float vein=Noise(x,y,size,76,9,251);
                float v=95+(broad-0.5f)*16+(medium-0.5f)*30+(vein-0.5f)*20+(fine-0.5f)*10;
                r=v*1.10f; g=v*0.82f; b=v*0.57f;
                rough=0.88f+(aggregate-0.5f)*0.10f;
            } else if(type==2) {
                float v=131+(broad-0.5f)*36+(medium-0.5f)*24+(aggregate-0.5f)*14+(fine-0.5f)*6;
                float stains=Noise(x,y,size,9,9,263);
                v-=Math.Max(0,0.42f-stains)*36;
                r=v*1.04f; g=v; b=v*0.92f;
                rough=0.87f+(aggregate-0.5f)*0.10f;
            } else if(type==3) {
                float v=218+(broad-0.5f)*8+(medium-0.5f)*4+(fine-0.5f)*2;
                r=v; g=v*0.965f; b=v*0.88f;
                rough=0.22f+(aggregate-0.5f)*0.045f+(fine-0.5f)*0.018f;
            } else {
                float v=73+(broad-0.5f)*24+(medium-0.5f)*20+(aggregate-0.5f)*14+(fine-0.5f)*8;
                r=v*1.06f; g=v*1.13f; b=v*0.78f;
                rough=0.78f+(aggregate-0.5f)*0.12f;
            }
            albedo[i]=Pixel(Byte(r),Byte(g),Byte(b));
            rough=Math.Max(0.08f,Math.Min(0.98f,rough));
            byte rb=Byte(rough*255.0f); roughness[i]=Pixel(rb,rb,rb);
            float occlusion=type==0 ? 0.94f+(medium-0.5f)*0.08f : 0.96f+(broad-0.5f)*0.05f;
            byte ob=Byte(occlusion*255.0f); ao[i]=Pixel(ob,ob,ob);
            int left=y*size+Mod(x-1,size),right=y*size+Mod(x+1,size);
            int up=Mod(y-1,size)*size+x,down=Mod(y+1,size)*size+x;
            float dx=(heightField[right]-heightField[left])*0.5f*normalScale;
            float dy=(heightField[down]-heightField[up])*0.5f*normalScale;
            float nx=-dx,ny=-dy,nz=1.0f;
            float inv=1.0f/(float)Math.Sqrt(nx*nx+ny*ny+nz*nz); nx*=inv; ny*=inv; nz*=inv;
            normal[i]=Pixel(Byte((nx*0.5f+0.5f)*255),Byte((ny*0.5f+0.5f)*255),Byte((nz*0.5f+0.5f)*255));
        }
        SaveRaw(Path.Combine(directory,stem+"_albedo.bgra"),albedo);
        SaveRaw(Path.Combine(directory,stem+"_normal.bgra"),normal);
        SaveRaw(Path.Combine(directory,stem+"_roughness.bgra"),roughness);
        SaveRaw(Path.Combine(directory,stem+"_ao.bgra"),ao);
    }
    public static void Generate(string directory)
    {
        GenerateMaterial(directory,"asphalt",2048,0,35);
        GenerateMaterial(directory,"palm_bark",1024,1,22);
        GenerateMaterial(directory,"concrete",1024,2,20);
        GenerateMaterial(directory,"ivory_paint",1024,3,8);
        GenerateMaterial(directory,"palm_leaves",1024,4,18);
    }
}
'@

Add-Type -TypeDefinition $generator -Language CSharp
[BMWPalmTextureGenerator]::Generate($assetDirectory)

$materialFiles = @{
    'Asphalt.mat' = @'
MYENGINE_MATERIAL_3
"Palm Showcase Asphalt"
1 1 1
0.84 0 1
0 0 0
0 0.12 1
0.035 1.0 1
10 7.5 0 0
0
0.3333 0 2 1
0 0
"" 0 0 0.055 0.32 0.68
"asphalt_albedo.bgra" "asphalt_normal.bgra" "asphalt_roughness.bgra" "" "asphalt_ao.bgra"
0
'@
    'Palm Bark.mat' = @'
MYENGINE_MATERIAL_3
"Palm Bark"
1 1 1
0.89 0 1
0 0 0
0 0.16 0
0 1.0 1
1 1 0 0
0
0.3333 0 2 1
0 0
"" 0 0 0.8 1 0.58
"palm_bark_albedo.bgra" "palm_bark_normal.bgra" "palm_bark_roughness.bgra" "" "palm_bark_ao.bgra"
0
'@
    'Concrete.mat' = @'
MYENGINE_MATERIAL_3
"Coastal Concrete"
1 1 1
0.88 0 1
0 0 0
0 0.16 0
0 1.0 1
9 1 0 0
0
0.3333 0 2 1
0 0
"" 0 0 0.75 1 0.58
"concrete_albedo.bgra" "concrete_normal.bgra" "concrete_roughness.bgra" "" "concrete_ao.bgra"
0
'@
    'Ivory BMW Paint.mat' = @'
MYENGINE_MATERIAL_3
"Pearl Ivory Automotive Paint"
1 1 1
1 1 1
0 0 0
1.0 0.075 0
0 1.0 1
1 1 0 0
0
0.3333 0 2 0
0 0
"" 0 0 0 0.42 0.18
"ivory_paint_albedo.bgra" "ivory_paint_normal.bgra" "ivory_paint_roughness.bgra" "" "ivory_paint_ao.bgra"
0
'@
    'Palm Leaves.mat' = @'
MYENGINE_MATERIAL_3
"Palm Frond Leaves"
1 1 1
0.58 0 1
0 0 0
0 0.16 0
0 1.0 1
1 1 0 0
0
0.3333 0.18 2 1
1 0
"" 0 0 0.55 1 0.45
"palm_leaves_albedo.bgra" "palm_leaves_normal.bgra" "palm_leaves_roughness.bgra" "" "palm_leaves_ao.bgra"
0
'@
    'Lamp Glow.mat' = @'
MYENGINE_MATERIAL_3
"Warm Lamp Glow"
1 0.82 0.55
0.32 0 1
1.2 0.65 0.28
0.0 0.16 0
0 1.0 0
0 1 0 0
0
0.3333 0 0 0
0 0
"" 0 0 1 1 0.06
"" "" "" "" ""
0
'@
}

foreach ($entry in $materialFiles.GetEnumerator()) {
    $path = Join-Path $assetDirectory $entry.Key
    Set-Content -LiteralPath $path -Value $entry.Value -Encoding ascii
}

if (Test-Path (Join-Path $repo 'Projects\My Project\My Project.szproj')) {
    New-Item -ItemType Directory -Force -Path $projectDirectory | Out-Null
    foreach ($filePath in [System.IO.Directory]::EnumerateFiles($assetDirectory)) {
        $destination = Join-Path $projectDirectory ([System.IO.Path]::GetFileName($filePath))
        if (-not (Test-Path -LiteralPath $destination)) {
            try { New-Item -ItemType HardLink -Path $destination -Target $filePath | Out-Null }
            catch { Copy-Item -LiteralPath $filePath -Destination $destination }
        }
    }
}

Write-Output "Generated PBR maps and materials under $assetDirectory"
