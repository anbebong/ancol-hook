# Build hookdll.dll (gop in + clipboard) + printtest.exe, ban 64-bit. Chay: .\build.ps1
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
. (Join-Path $here "..\..\scripts\common.ps1")

$vcvars = Get-VcVars64Path
$detoursInc = Join-Path (Get-DetoursRoot) "include"
$detoursLib = Join-Path (Get-DetoursRoot) "lib.X64"

$bin = Join-Path $here "bin"
New-Item -ItemType Directory -Force -Path $bin | Out-Null
$hookSrc = Join-Path $here "src\hookdll.cpp"
$testSrc = Join-Path $here "src\printtest.cpp"

# gdi32.lib cho cac ham in (StartDocW...), user32.lib cho cac ham clipboard.
Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/LD /EHsc /I `"$detoursInc`" `"$hookSrc`" /link /LIBPATH:`"$detoursLib`" detours.lib gdi32.lib user32.lib"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc /I `"$detoursInc`" `"$testSrc`" /link gdi32.lib"

Write-Host "OK: $bin\hookdll.dll, $bin\printtest.exe"
