# Build hookdll.dll + deletetest.exe cho vi du 06-delete-rename. Chay: .\build.ps1
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
. (Join-Path $here "..\..\scripts\common.ps1")

$vcvars = Get-VcVars64Path
$detoursInc = Join-Path (Get-DetoursRoot) "include"
$detoursLib = Join-Path (Get-DetoursRoot) "lib.X64"

$bin = Join-Path $here "bin"
New-Item -ItemType Directory -Force -Path $bin | Out-Null
$hookSrc = Join-Path $here "src\hookdll.cpp"
$testSrc = Join-Path $here "src\deletetest.cpp"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/LD /EHsc /I `"$detoursInc`" `"$hookSrc`" /link /LIBPATH:`"$detoursLib`" detours.lib"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc `"$testSrc`""

Write-Host "OK: $bin\hookdll.dll, $bin\deletetest.exe"
