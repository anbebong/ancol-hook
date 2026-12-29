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

# /Zi + /link /DEBUG: luon sinh kem file .pdb de debug duoc bang x64dbg/windbg/cdb (xem
# tu dieu tra crash WordPad - khong co .pdb thi debugger khong doc duoc ten ham, chi thay
# dia chi so, rat kho lan ra nguyen nhan that).
# gdi32.lib cho cac ham in (StartDocW...), user32.lib cho cac ham clipboard.
Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/LD /EHsc /Zi /I `"$detoursInc`" `"$hookSrc`" /link /DEBUG /LIBPATH:`"$detoursLib`" detours.lib gdi32.lib user32.lib"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc /Zi /I `"$detoursInc`" `"$testSrc`" /link /DEBUG gdi32.lib"

Write-Host "OK: $bin\hookdll.dll, $bin\printtest.exe"
