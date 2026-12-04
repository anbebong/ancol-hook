# Build hookdll.dll cho vi du 04-clipboard. Chay: .\build.ps1 (tu thu muc nay hoac bat ky dau).
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
. (Join-Path $here "..\..\scripts\common.ps1")

$vcvars = Get-VcVars64Path
$detoursInc = Join-Path (Get-DetoursRoot) "include"
$detoursLib = Join-Path (Get-DetoursRoot) "lib.X64"

$bin = Join-Path $here "bin"
New-Item -ItemType Directory -Force -Path $bin | Out-Null
$src = Join-Path $here "src\hookdll.cpp"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/LD /EHsc /I `"$detoursInc`" `"$src`" /link /LIBPATH:`"$detoursLib`" detours.lib user32.lib"

Write-Host "OK: $bin\hookdll.dll"
