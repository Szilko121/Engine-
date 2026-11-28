param()
$root=Join-Path (Split-Path $PSScriptRoot) 'Projects/My Project/Assets'
function Component($type,$props){return @{type=$type;enabled=$true;props=$props}}
function Sphere($id,$name,$position,$material){
return @{id=$id;name=$name;active=$true;tag='Untagged';layer=0;components=@(
(Component 'Transform' @{position=$position;rotation=@(0,0,0);scale=@(.8,.8,.8)}),
(Component 'MeshFilter' @{mesh='Sphere';meshAsset=''}),
(Component 'MeshRenderer' @{materialAsset=$material;baseColor=@(1,1,1,1)}),
(Component 'NativeSurface' @{mesh='Standard';roughness=.5;metallic=0;asphalt=$false;wetness=0;textureScale=1;carPart='All'}))}
}
function WriteMaterial($file,$name,$roughness,$metallic,$color){
$text=@"
MYENGINE_MATERIAL_3
"$name"
$color
$roughness $metallic 1
0 0 0
0 0.16 0
0 1 0
1 1 0 0
0
0.3333 0 0 0
0 0
"" 0 0 1 1 0.045
"" "" "" "" ""
0
FILAMENT_PBR_1
0.5 1 1 0 0 4 1 1 1
"" "" ""
"@
[IO.File]::WriteAllText((Join-Path $root $file),$text)
}
$objects=[Collections.Generic.List[object]]::new()
$objects.Add(@{id=1;name='Sun';active=$true;components=@(
(Component 'Transform' @{position=@(0,8,0);rotation=@(35,210,0);scale=@(1,1,1)}),
(Component 'Light' @{type='Directional';color=@(1,1,1,1);intensity=50000;physicalUnits=$true;kelvin=6500;sourceAngleDegrees=.5357;range=10;spotAngle=30}))})
$id=2
for($y=0;$y -le 10;$y++){for($x=0;$x -le 10;$x++){
$relative="Materials/Filament Laboratory/M$x-R$y.mat"
WriteMaterial $relative "Metallic $($x/10) Roughness $($y/10)" ($y/10) ($x/10) '0.65 0.36 0.15'
$objects.Add((Sphere $id "Metallic $($x/10) Roughness $($y/10)" @((($x-5)*2),1,($y*2)) "Assets/$relative"));$id++
}}
$presets=@(
@('Plastic',.4,0,'0.12 0.28 0.65'),@('Iron',.35,1,'0.56 0.57 0.58'),
@('Aluminum',.2,1,'0.91 0.92 0.92'),@('Copper',.25,1,'0.95 0.64 0.54'),
@('Gold',.25,1,'1 0.86 0.57'),@('Rubber',.85,0,'0.05 0.05 0.05'),
@('Concrete',.9,0,'0.55 0.54 0.52'),@('Asphalt',.95,0,'0.12 0.12 0.12'),
@('Painted Metal',.35,0,'0.7 0.1 0.04'),@('Car Paint',.2,0,'0.92 0.87 0.74'))
for($n=0;$n -lt $presets.Count;$n++){
$p=$presets[$n];$relative="Materials/Filament Laboratory/$($p[0]).mat"
WriteMaterial $relative $p[0] $p[1] $p[2] $p[3]
if($p[0] -eq 'Car Paint'){
$path=Join-Path $root $relative
$s=[IO.File]::ReadAllText($path).Replace('0 0.16 0','1 0.12 0')
[IO.File]::WriteAllText($path,$s)
}
$objects.Add((Sphere $id $p[0] @((($n-5)*2),1,-4) "Assets/$relative"));$id++
}
@{format='szscene';version=1;name='PBR Material Laboratory';objects=$objects.ToArray()} | ConvertTo-Json -Depth 20 | Set-Content (Join-Path $root 'Scenes/PBR Material Laboratory.szscene')
$test=@($objects[0])
for($n=0;$n -lt 3;$n++){$test+=(Sphere ($n+2) "Physical surface $n" @((($n-1)*4),1,0) 'Assets/Materials/Filament Laboratory/Plastic.mat')}
$test+=@{id=8;name='Point 1000 lm';active=$true;components=@(
(Component 'Transform' @{position=@(-4,3,-2);rotation=@(35,0,0);scale=@(1,1,1)}),
(Component 'Light' @{type='Point';color=@(1,1,1,1);physicalUnits=$true;intensity=1000;kelvin=3000;range=15}))}
$test+=@{id=9;name='Spot 2000 lm';active=$true;components=@(
(Component 'Transform' @{position=@(4,4,-2);rotation=@(50,180,0);scale=@(1,1,1)}),
(Component 'Light' @{type='Spot';color=@(1,1,1,1);physicalUnits=$true;intensity=2000;kelvin=6500;range=15;innerSpotAngle=20;spotAngle=40}))}
$test+=@{id=10;name='Physical Camera';active=$true;components=@(
(Component 'Transform' @{position=@(0,3,-12);rotation=@(5,0,0);scale=@(1,1,1)}),
(Component 'Camera' @{fov=60;nearClip=.1;farClip=1000;physicalExposure=$true;iso=100;aperture=8;shutterSeconds=.008;exposureCompensation=0;whiteBalanceKelvin=6500}))}
@{format='szscene';version=1;name='Physical Lighting Test';objects=$test} | ConvertTo-Json -Depth 20 | Set-Content (Join-Path $root 'Scenes/Physical Lighting Test.szscene')
