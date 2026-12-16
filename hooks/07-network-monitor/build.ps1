# Build hookdll.dll + nettest.exe cho vi du 07-network-monitor. Chay: .\build.ps1
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
. (Join-Path $here "..\..\scripts\common.ps1")

$vcvars = Get-VcVars64Path
$detoursInc = Join-Path (Get-DetoursRoot) "include"
$detoursLib = Join-Path (Get-DetoursRoot) "lib.X64"

$bin = Join-Path $here "bin"
New-Item -ItemType Directory -Force -Path $bin | Out-Null
$hookSrc = Join-Path $here "src\hookdll.cpp"
$testSrc = Join-Path $here "src\nettest.cpp"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/LD /EHsc /I `"$detoursInc`" `"$hookSrc`" /link /LIBPATH:`"$detoursLib`" detours.lib ws2_32.lib"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc `"$testSrc`" /link ws2_32.lib"

$launcherSrc = Join-Path $here "src\ifeo_launcher.cpp"
Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc /I `"$detoursInc`" `"$launcherSrc`" /link /SUBSYSTEM:WINDOWS /ENTRY:wmainCRTStartup /LIBPATH:`"$detoursLib`" detours.lib advapi32.lib"

Write-Host "OK: $bin\hookdll.dll, $bin\nettest.exe, $bin\ifeo_launcher.exe"
