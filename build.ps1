param([switch]$Package)
$ErrorActionPreference = 'Stop'
foreach($name in 'APBU-TabLite','APBU-AirbusChaosMod','APBU-ClassicSeatsMod'){
    & (Join-Path $PSScriptRoot "$name\build.ps1")
    if($LASTEXITCODE){throw "$name failed"}
}
& (Join-Path $PSScriptRoot 'APBU-ModLauncher\build.ps1') -Package:$Package
if($LASTEXITCODE){throw 'Launcher build failed'}
