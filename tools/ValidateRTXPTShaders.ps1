[CmdletBinding()]
param([string]$Dxc,[string]$OutputDirectory)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if(!$OutputDirectory){$OutputDirectory=Join-Path $root 'Reports/RTXPT/ShaderValidation'}
$OutputDirectory=[IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
if(!$Dxc){
    $cmd=Get-Command dxc.exe -ErrorAction SilentlyContinue
    if($cmd){$Dxc=$cmd.Source}
}
if(!$Dxc){
    $upstream=Join-Path $root 'ThirdParty/RTXPT/External/dxc/build/native/bin/x64/dxc.exe'
    if(Test-Path -LiteralPath $upstream){$Dxc=$upstream}
}
if(!$Dxc){
    $sdk=Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10/bin'
    if(Test-Path -LiteralPath $sdk){
        $found=@(Get-ChildItem -LiteralPath $sdk -Filter dxc.exe -Recurse -File |
            Where-Object {$_.Directory.Name -eq 'x64'} | Sort-Object FullName -Descending)
        if($found.Count){$Dxc=$found[0].FullName}
    }
}
if(!$Dxc -or !(Test-Path -LiteralPath $Dxc -PathType Leaf)){throw 'DXC not found. Supply -Dxc with the full x64 dxc.exe path.'}
$Dxc=(Resolve-Path -LiteralPath $Dxc).Path
$shaderRoot=Join-Path $root 'shaders'
$copies=@('GIBSDF.hlsli','GITraceCommon.hlsli','DDGITrace.hlsl','GIScreen.hlsl')
foreach($name in $copies){
    $expected=(Get-FileHash -LiteralPath (Join-Path $shaderRoot $name)).Hash
    foreach($folder in 'editor/Engine/SzRenderer/Shaders','Projects/My Project/Assets/Shaders'){
        $other=Join-Path (Join-Path $root $folder) $name
        if((Get-FileHash -LiteralPath $other).Hash -ne $expected){throw "Shader mirror mismatch: $other"}
    }
}
$jobs=@(
    @{File='DDGITrace.hlsl';Entry='TraceLocalGI';Profile='cs_6_5';Mode=0},
    @{File='GIScreen.hlsl';Entry='ScreenVS';Profile='vs_6_5';Mode=0},
    @{File='GIScreen.hlsl';Entry='ScreenPS';Profile='ps_6_5';Mode=0},
    @{File='GIScreen.hlsl';Entry='ScreenPS';Profile='ps_6_5';Mode=1},
    @{File='GIScreen.hlsl';Entry='CompositePS';Profile='ps_6_5';Mode=0},
    @{File='GIScreen.hlsl';Entry='CompositePS';Profile='ps_6_5';Mode=1}
)
$results=@()
foreach($job in $jobs){
    $name="$($job.Entry)-ms$($job.Mode)"
    $object=Join-Path $OutputDirectory "$name.dxil"
    $log=Join-Path $OutputDirectory "$name.log"
    if(Test-Path -LiteralPath $object){Remove-Item -LiteralPath $object}
    $args=@('-E',$job.Entry,'-T',$job.Profile,'-O3','-HV','2021','-I',$shaderRoot,
        '-D',"GI_MSAA_READ=$($job.Mode)",'-Fo',$object,(Join-Path $shaderRoot $job.File))
    # PowerShell 5 treats native stderr as ErrorRecord when redirected; capture
    # diagnostics and determine success by exit status and the new DXIL file.
    $oldPreference=$ErrorActionPreference
    try{
        $ErrorActionPreference='Continue'
        & $Dxc @args 2>&1 | ForEach-Object {$_.ToString()} | Set-Content -Encoding UTF8 $log
        $code=$LASTEXITCODE
    }finally{$ErrorActionPreference=$oldPreference}
    $passed=$code -eq 0 -and (Test-Path -LiteralPath $object)
    if($passed){$passed=(Get-Item -LiteralPath $object).Length -gt 32}
    $results+=@{name=$name;profile=$job.Profile;exitCode=$code;passed=$passed;log=$log}
    Write-Host "$name : $passed"
    if(!$passed){Get-Content -LiteralPath $log | Write-Host}
}
$report=@{compiler=$Dxc;shaderRoot=$shaderRoot;results=$results;
    checkedAt=[DateTime]::UtcNow.ToString('o');gpuExecuted=$false}
$report | ConvertTo-Json -Depth 6 | Set-Content -Encoding UTF8 (Join-Path $OutputDirectory 'report.json')
if(@($results | Where-Object {!$_.passed}).Count){throw 'One or more shader permutations failed.'}
Write-Host 'All six DXC permutations compiled. This is not GPU validation.'
