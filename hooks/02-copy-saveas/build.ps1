# Build hookdll.dll + copytest.exe cho vi du 02-copy-saveas. Chay: .\build.ps1
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
. (Join-Path $here "..\..\scripts\common.ps1")

$vcvars = Get-VcVars64Path
$detoursInc = Join-Path (Get-DetoursRoot) "include"
$detoursLib = Join-Path (Get-DetoursRoot) "lib.X64"

$bin = Join-Path $here "bin"
New-Item -ItemType Directory -Force -Path $bin | Out-Null
$hookSrc = Join-Path $here "src\hookdll.cpp"
$testSrc = Join-Path $here "src\copytest.cpp"
$saveTestSrc = Join-Path $here "src\savetest.cpp"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/LD /EHsc /I `"$detoursInc`" `"$hookSrc`" /link /LIBPATH:`"$detoursLib`" detours.lib"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc `"$testSrc`""

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc `"$saveTestSrc`""

Write-Host "OK: $bin\hookdll.dll, $bin\copytest.exe, $bin\savetest.exe"
