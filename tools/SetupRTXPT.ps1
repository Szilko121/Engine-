[CmdletBinding()]
param(
    [ValidateSet('Setup','Build','Run','Capture')][string]$Action='Build',
    [ValidateSet('Ultra','NRD','Reference','Intro')][string]$Mode='Ultra',
    [string]$Scene,
    [ValidateRange(64,16384)][int]$Width=1920,
    [ValidateRange(64,16384)][int]$Height=1080,
    [switch]$WithoutAgility,
    [switch]$GpuValidation
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$pin='303b408ab81790a5051abd7573830b7a4112eb8e'
$url='https://github.com/NVIDIA-RTX/RTXPT.git'
$checkout=Join-Path $root 'ThirdParty/RTXPT'
$build=Join-Path $root 'build/RTXPT-reference'
$reports=Join-Path $root 'Reports/RTXPT'
function Invoke-Checked([string]$exe,[string[]]$arguments) {
    & $exe @arguments
    if($LASTEXITCODE -ne 0){throw "$exe exited $LASTEXITCODE"}
}
function Read-Git([string[]]$arguments) {
    $out=& git @arguments
    if($LASTEXITCODE -ne 0){throw "git exited $LASTEXITCODE"}
    return ($out -join "`n").Trim()
}
if($Action -in @('Setup','Build')){
    Get-Command git -ErrorAction Stop | Out-Null
    if($Action -eq 'Build'){Get-Command cmake,ctest -ErrorAction Stop | Out-Null}
    if(!(Test-Path -LiteralPath $checkout)){
        New-Item -ItemType Directory -Force (Split-Path $checkout) | Out-Null
        Invoke-Checked git @('clone',$url,$checkout)
    }
    if(!(Test-Path -LiteralPath (Join-Path $checkout '.git'))){throw "Not a Git checkout: $checkout"}
    $origin=Read-Git @('-C',$checkout,'remote','get-url','origin')
    if($origin -ne $url){throw "Unexpected RTXPT origin: $origin"}
    # Never overwrite an
    # existing checkout that contains developer edits.
    $head=Read-Git @('-C',$checkout,'rev-parse','HEAD')
    $tracked=Read-Git @('-C',$checkout,'status','--porcelain','--untracked-files=no','--ignore-submodules=untracked')
    if($tracked){throw 'RTXPT has tracked changes; preserve them before selecting the pinned version.'}
    if($head -ne $pin -or !(Test-Path -LiteralPath (Join-Path $checkout 'CMakeLists.txt'))){
        Invoke-Checked git @('-C',$checkout,'fetch','origin',$pin)
        Invoke-Checked git @('-C',$checkout,'checkout','--detach',$pin)
    }
    if((Read-Git @('-C',$checkout,'rev-parse','HEAD')) -ne $pin){throw 'RTXPT pin mismatch'}
    $license=Join-Path $checkout 'LICENSE.txt'
    if(!(Test-Path -LiteralPath $license)){throw 'Missing NVIDIA license'}
    Write-Host "Review NVIDIA license: $license"
    Invoke-Checked git @('-C',$checkout,'submodule','update','--init','--recursive')
    $submodules=Read-Git @('-C',$checkout,'submodule','status','--recursive')
    if(($submodules -split '\r?\n') -match '^[-+U]'){throw 'Submodule checkout mismatch'}
    New-Item -ItemType Directory -Force $reports | Out-Null
    $submodules | Set-Content -Encoding UTF8 (Join-Path $reports 'submodules.txt')
    $pin | Set-Content -Encoding ASCII (Join-Path $reports 'upstream-commit.txt')
    if($Action -eq 'Setup'){Write-Host 'RTXPT sources prepared; no renderer has been activated.';return}
    $opts=@('-S',$checkout,'-B',$build,'-G','Visual Studio 17 2022','-A','x64','-DDONUT_WITH_VULKAN=OFF')
    if($WithoutAgility){$opts+='-DRTXPT_D3D_AGILITY_SDK_VERSION_NAME='}
    else{$opts+='-DRTXPT_D3D_AGILITY_SDK_VERSION_NAME=1.619.6'}
    Invoke-Checked cmake $opts
    Invoke-Checked cmake @('--build',$build,'--config','Release','--target','Rtxpt','IntroSample','--parallel')
    Invoke-Checked ctest @('--test-dir',$build,'-C','Release','--output-on-failure')
    Write-Host 'Reference build completed. This is separate from SzEngine runtime.'
    return
}
$exeName=if($Mode -eq 'Intro'){'IntroSample.exe'}else{'Rtxpt.exe'}
$exe=Join-Path $checkout "bin/$exeName"
if(!(Test-Path -LiteralPath $exe)){throw "Build RTXPT first: missing $exe"}
if((Read-Git @('-C',$checkout,'rev-parse','HEAD')) -ne $pin){throw 'RTXPT pin mismatch'}
$argsList=@('--d3d12','--width',"$Width",'--height',"$Height",'--stopAnimations')
# RTXPT discovers scene JSON files only in the root of Assets.
# Copy our own generated, self-contained demo without overwriting local edits.
$assetRoot=Join-Path $checkout 'Assets'
if(!(Test-Path -LiteralPath $assetRoot)){throw 'Missing RTXPT Assets submodule; run Setup first'}
foreach($name in 'SzEngine-Cornell.gltf','SzEngine-Cornell.scene.json'){
    $source=Join-Path $PSScriptRoot "RTXPTDemo/$name"
    $dest=Join-Path $assetRoot $name
    if(!(Test-Path -LiteralPath $source)){throw "Missing reference demo file $source"}
    if(Test-Path -LiteralPath $dest){
        if((Get-FileHash -LiteralPath $source).Hash -ne (Get-FileHash -LiteralPath $dest).Hash){
            throw "Reference demo destination differs; back it up before updating: $dest"
        }
    }else{Copy-Item -LiteralPath $source -Destination $dest}
}
if(!$Scene){$Scene='SzEngine-Cornell.scene.json'}
# Require an exact filename, because upstream falls back to another scene
# when its requested name is not found.
if([IO.Path]::GetFileName($Scene) -ne $Scene -or !$Scene.EndsWith('.scene.json') -or
   !(Test-Path -LiteralPath (Join-Path $assetRoot $Scene) -PathType Leaf)){
    throw "Scene not found in RTXPT Assets: $Scene"
}
$argsList+=@('--scene',$Scene)
switch($Mode){
    'Ultra' {$argsList+=@('--overrideToRealtimeMode','--realtimeAA','3','--overrideRadianceCacheMode','1','--overrideDLSSMode','3')}
    'NRD' {$argsList+=@('--overrideToRealtimeMode','--realtimeAA','1','--standaloneDenoiser=true','--useReSTIRDI=true','--useReSTIRGI=true','--overrideRadianceCacheMode','1')}
    'Reference' {$argsList+=@('--overrideToReferenceMode','--referenceSamplesPerPixel','512')}
}
if($GpuValidation){$argsList+='--gpuValidation'}
if($Action -eq 'Capture'){
    New-Item -ItemType Directory -Force $reports | Out-Null
    $capture=Join-Path $reports "$Mode.png"
    if(Test-Path -LiteralPath $capture){Remove-Item -LiteralPath $capture}
    $argsList+=@('--nonInteractive','--captureSimple','--capturePath',$capture)
}
Push-Location $checkout
try{Invoke-Checked $exe $argsList}finally{Pop-Location}
if($Action -eq 'Capture' -and (!(Test-Path -LiteralPath $capture) -or (Get-Item -LiteralPath $capture).Length -lt 100)){throw 'Capture missing'}
