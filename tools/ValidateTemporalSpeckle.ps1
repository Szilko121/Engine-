param([switch]$SkipBuild,[ValidateSet(1,2,4,8)][int]$Samples=8,[ValidateRange(4,120)][int]$SequenceFrames=8,[switch]$RedSun,[switch]$PhysicalSky,[switch]$SunsetReference,[switch]$Live,[ValidateRange(144,10000)][int]$TotalFrames=144)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
Set-Location $root
if(Get-Process -Name 'SzEngine Next' -ErrorAction SilentlyContinue){throw 'Save and close SzEngine Next first.'}
if(!$SkipBuild){
    & cmake --build build/vs2022 --config Release --target SzEditorApp SzTests
    if($LASTEXITCODE -ne 0){throw 'Build failed'}
    & ctest --test-dir build/vs2022 -C Release --output-on-failure
    if($LASTEXITCODE -ne 0){throw 'Tests failed'}
}
$exe=Join-Path $root 'build/vs2022/bin/Release/SzEngine Next.exe'
$project=Join-Path $root 'Projects/My Project'
$sceneName=if($SunsetReference){'BMW 2002 - Sunset Reference.szscene'}elseif($RedSun){'BMW Daylight.szscene'}else{'BMW 2002 - Palm Showcase.szscene'}
$scene=Join-Path $project ('Assets/Scenes/'+$sceneName)
if(($RedSun -or $Live) -and $TotalFrames -eq 144){$TotalFrames=1200}
if(($RedSun -or $Live) -and $SequenceFrames -eq 8){$SequenceFrames=120}
$report=Join-Path $root ('Reports/Temporal-Speckle/'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $report|Out-Null
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
public static class SzTemporalMetrics {
    public class Result {
        public string Mode {get;set;}
        public double MeanRGBChange {get;set;}
        public double ChangedPixelPercent12 {get;set;}
        public double ChangedPixelPercent32 {get;set;}
        public int MaxChannelChange {get;set;}
        public double WorstFrameChangedPercent32 {get;set;}
    }
    static byte[] Read(string path, out int w, out int h) {
        using(var src=new Bitmap(path)) {
            w=src.Width;h=src.Height;
            using(var bmp=new Bitmap(w,h,PixelFormat.Format32bppArgb)) {
                using(var g=Graphics.FromImage(bmp))g.DrawImageUnscaled(src,0,0);
                var d=bmp.LockBits(new Rectangle(0,0,w,h),ImageLockMode.ReadOnly,PixelFormat.Format32bppArgb);
                try {
                    byte[] pixels=new byte[w*h*4];
                    for(int y=0;y<h;y++)Marshal.Copy(IntPtr.Add(d.Scan0,y*d.Stride),pixels,y*w*4,w*4);
                    return pixels;
                } finally {bmp.UnlockBits(d);}
            }
        }
    }
    public static Result Measure(string mode,string[] paths,string heatmap) {
        int w,h,nw,nh;var prev=Read(paths[0],out w,out h);
        var peak=new byte[w*h];long rgb=0,large=0,severe=0,total=0;int max=0;double worst=0;
        for(int frame=1;frame<paths.Length;frame++){
            var cur=Read(paths[frame],out nw,out nh);
            if(w!=nw||h!=nh)throw new InvalidOperationException("Capture dimensions changed");
            long severeThisFrame=0;
            for(int i=0,p=0;i<cur.Length;i+=4,p++){
                int a=Math.Abs(cur[i]-prev[i]),b=Math.Abs(cur[i+1]-prev[i+1]),c=Math.Abs(cur[i+2]-prev[i+2]);
                int d=Math.Max(a,Math.Max(b,c));rgb+=a+b+c;
                if(d>=12)large++;if(d>=32){severe++;severeThisFrame++;}
                if(d>peak[p])peak[p]=(byte)d;if(d>max)max=d;
            }
            worst=Math.Max(worst,100.0*severeThisFrame/((long)w*h));
            total+=(long)w*h;prev=cur;
        }
        using(var map=new Bitmap(w,h,PixelFormat.Format32bppArgb)){
            var d=map.LockBits(new Rectangle(0,0,w,h),ImageLockMode.WriteOnly,PixelFormat.Format32bppArgb);
            try {
                byte[] row=new byte[w*4];
                for(int y=0;y<h;y++){
                    for(int x=0;x<w;x++){
                        int p=peak[y*w+x],i=x*4;
                        row[i]=0;row[i+1]=(byte)Math.Min(255,p*2);row[i+2]=(byte)Math.Min(255,p*6);row[i+3]=255;
                    }
                    Marshal.Copy(row,0,IntPtr.Add(d.Scan0,y*d.Stride),row.Length);
                }
            }finally{map.UnlockBits(d);}
            map.Save(heatmap,ImageFormat.Png);
        }
        return new Result{Mode=mode,MeanRGBChange=rgb/(3.0*total),ChangedPixelPercent12=100.0*large/total,ChangedPixelPercent32=100.0*severe/total,MaxChannelChange=max,WorstFrameChangedPercent32=worst};
    }
}
'@
function Capture([string]$name,[string]$mode,[bool]$freeze){
    $bmp=Join-Path $report "$name.bmp"
    $log=Join-Path $report "$name.log";$err=Join-Path $report "$name.stderr.log"
    $frames=$TotalFrames
    $atmosphere=if($RedSun -and !$PhysicalSky){'legacy'}else{'physical'}
    $validation=if($Live){'--no-debug-layer --async-capture'}else{'--gpu-validation --async-capture'}
    $args='--project "'+$project+'" --scene "'+$scene+'" '+$validation+' --no-vsync --msaa '+$Samples+' --atmosphere '+$atmosphere+' --tonemap agx --render-size 1920 1080 --frames '+$frames+' --capture-viewport --capture-sequence '+$SequenceFrames+' --capture "'+$bmp+'" '+$mode
    if($freeze){$args+=' --freeze-render-time'}
    if($RedSun){$args+=' --red-sun-test'}
    $p=Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $args -RedirectStandardOutput $log -RedirectStandardError $err -Wait -PassThru
    $p.WaitForExit()
    $output=(Get-Content -LiteralPath $log -Raw)+"`n"+(Get-Content -LiteralPath $err -Raw)
    if($p.ExitCode -ne 0 -or !(Test-Path -LiteralPath $bmp) -or $output -match '(?im)\[ERROR\]|GPU device removed|\[DX12 validation\]\s+[1-9][0-9]*\s+errors?'){throw "$name failed; see $log and $err"}
    if((!$Live -and $output -notmatch '\[DX12 validation\]\s+0\s+errors?') -or $output -notmatch "\[MSAA\] Requested ${Samples}x, active ${Samples}x"){throw "$name required sample count or validation summary missing"}
    if($RedSun -and $output -notmatch 'Red sunlight diagnostic: RGB 1,0,0'){throw "$name red sunlight setup not confirmed"}
    if($mode -match '(^| )--taa( |$)' -and $output -notmatch '\[TAA\] Active:'){throw "$name TAA path not confirmed"}
    $files=@()
    for($i=$frames-$SequenceFrames+1;$i -lt $frames;$i++){
        $file=Join-Path $report "$name-frame-$i.bmp"
        if(!(Test-Path -LiteralPath $file)){throw "Missing $file"}
        $files+=$file
    }
    $files+=$bmp
    Write-Host "$name passed"
    return [SzTemporalMetrics]::Measure($name,[string[]]$files,(Join-Path $report "$name-heatmap.png"))
}
$results=@(
    (Capture 'static-no-gi-no-taa' '--ddgi-off --no-taa' $true)
    (Capture 'static-no-gi-taa' '--ddgi-off --taa' $true)
    (Capture 'static-gi-no-taa' '--ddgi-on --no-taa' $true)
    (Capture 'static-gi-taa' '--ddgi-on --taa' $true)
    (Capture 'animated-gi-taa' '--ddgi-on --taa' $false)
)
$results|Export-Csv -NoTypeInformation -Encoding UTF8 (Join-Path $report 'Speckle-Metrics.csv')
$results|Format-Table -AutoSize
Write-Host "Reports: $report"
Write-Host 'Lower static change is better. Animated capture includes expected motion. Heatmaps visualize maximum RGB-channel change (enhanced brightness); no arbitrary pass threshold.'
