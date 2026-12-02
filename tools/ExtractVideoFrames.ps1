param([string]$InputPath,[string]$OutputDir,[int]$FrameCount=0)
Add-Type -AssemblyName PresentationCore,WindowsBase
$ErrorActionPreference='Stop'
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
$player=New-Object System.Windows.Media.MediaPlayer
$player.ScrubbingEnabled=$true
$player.Open([Uri]::new((Resolve-Path -LiteralPath $InputPath).Path))
$player.Play()
Start-Sleep -Seconds 2
$player.Pause()
if(-not $player.NaturalDuration.HasTimeSpan){throw 'Video duration unavailable'}
$duration=$player.NaturalDuration.TimeSpan.TotalSeconds
$width=$player.NaturalVideoWidth;$height=$player.NaturalVideoHeight
Write-Output "duration=$duration size=${width}x$height"
$fractions=if($FrameCount -gt 0){0..($FrameCount-1) | ForEach-Object { ($_+0.5)/$FrameCount }}else{@(0.05,0.25,0.50,0.75,0.95)}
foreach($fraction in $fractions){
    $player.Position=[TimeSpan]::FromSeconds($duration*$fraction)
    Start-Sleep -Milliseconds $(if($FrameCount -gt 0){120}else{500})
    $drawing=New-Object System.Windows.Media.VideoDrawing
    $drawing.Player=$player;$drawing.Rect=[Windows.Rect]::new(0,0,$width,$height)
    $visual=New-Object System.Windows.Media.DrawingVisual
    $dc=$visual.RenderOpen();$dc.DrawDrawing($drawing);$dc.Close()
    $bitmap=New-Object System.Windows.Media.Imaging.RenderTargetBitmap($width,$height,96,96,[System.Windows.Media.PixelFormats]::Pbgra32)
    $bitmap.Render($visual)
    $encoder=New-Object System.Windows.Media.Imaging.PngBitmapEncoder
    $encoder.Frames.Add([System.Windows.Media.Imaging.BitmapFrame]::Create($bitmap))
    $frameNumber=if($FrameCount -gt 0){[int]($fraction*1000)}else{[int]($fraction*100)}
    $path=Join-Path $OutputDir ('frame-'+$frameNumber+'.png')
    $stream=[System.IO.File]::Create($path);$encoder.Save($stream);$stream.Close()
    Write-Output $path
}
$player.Close()
