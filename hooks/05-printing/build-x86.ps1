# Build hookdll.dll + printtest.exe BAN 32-BIT (x86) cho vi du 05-printing, dung khi
# can inject vao mot app 32-bit that (vd Word 32-bit - ban Office mac dinh tren hau het
# may, ke ca Windows 64-bit). Khong the inject DLL 64-bit vao process 32-bit (va nguoc
# lai) - kien truc phai khop voi process dich. Chay: .\build-x86.ps1
#
# Detours ban x64 (Detours\lib.X64, Detours\bin.X64) da co san prebuilt trong submodule,
# nhung KHONG co ban x86 - phai tu build bang nmake (mot lan) truoc khi dung duoc o day.
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
. (Join-Path $here "..\..\scripts\common.ps1")

$vcvars32 = Get-VcVars32Path
$detoursRoot = Get-DetoursRoot
$detoursInc = Join-Path $detoursRoot "include"
$detoursLib = Join-Path $detoursRoot "lib.X86"
$detoursBin = Join-Path $detoursRoot "bin.X86"

if (-not (Test-Path (Join-Path $detoursLib "detours.lib"))) {
    Write-Host "Chua co Detours ban x86 - tu build bang nmake (mot lan, co the mat vai giay)..."
    $cmd = "`"$vcvars32`" && cd /d `"$detoursRoot\src`" && nmake /NOLOGO"
    cmd /c $cmd
    if ($LASTEXITCODE -ne 0) { throw "Build Detours x86 (src) loi" }
    $cmd = "`"$vcvars32`" && cd /d `"$detoursRoot\samples\syelog`" && nmake /NOLOGO"
    cmd /c $cmd
    if ($LASTEXITCODE -ne 0) { throw "Build Detours x86 (samples\syelog) loi" }
    $cmd = "`"$vcvars32`" && cd /d `"$detoursRoot\samples\withdll`" && nmake /NOLOGO"
    cmd /c $cmd
    if ($LASTEXITCODE -ne 0) { throw "Build Detours x86 (samples\withdll) loi" }
}

$bin = Join-Path $here "bin.X86"
New-Item -ItemType Directory -Force -Path $bin | Out-Null
$hookSrc = Join-Path $here "src\hookdll.cpp"
$testSrc = Join-Path $here "src\printtest.cpp"

function Invoke-ClBuild32 {
    param([string]$ClArgs)
    $cmd = "`"$vcvars32`" && cd /d `"$bin`" && cl /nologo $ClArgs"
    cmd /c $cmd
    if ($LASTEXITCODE -ne 0) { throw "Build loi (cl.exe exit code $LASTEXITCODE)" }
}

Invoke-ClBuild32 "/LD /EHsc /I `"$detoursInc`" `"$hookSrc`" /link /LIBPATH:`"$detoursLib`" detours.lib gdi32.lib"
Invoke-ClBuild32 "/EHsc /I `"$detoursInc`" `"$testSrc`" /link gdi32.lib"

Copy-Item (Join-Path $detoursBin "withdll.exe") $bin -Force

Write-Host "OK: $bin\hookdll.dll, $bin\printtest.exe, $bin\withdll.exe (x86)"
