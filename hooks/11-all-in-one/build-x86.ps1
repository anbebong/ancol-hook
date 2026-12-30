# Build maindll.dll (gop in + clipboard) + printtest.exe, BAN 32-BIT (x86) - can khi
# inject vao app 32-bit that (vd Word 32-bit). Xem giai thich chi tiet trong
# hooks/05-printing/build-x86.ps1. Chay: .\build-x86.ps1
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
# Nhieu .cpp bien dich chung vao 1 DLL duy nhat (khong phai nhieu DLL) - moi file 1 tinh
# nang rieng, de sua 1 cai khong dong cham file khac.
$hookSrcs = @(
    (Join-Path $here "src\maindll.cpp"),
    (Join-Path $here "src\common.cpp"),
    (Join-Path $here "src\file_guard.cpp"),
    (Join-Path $here "src\network_guard.cpp"),
    (Join-Path $here "src\print_guard.cpp"),
    (Join-Path $here "src\clipboard_guard.cpp"),
    (Join-Path $here "src\screenshot_guard.cpp")
) -join " "
$testSrc = Join-Path $here "test\printtest.cpp"
$netTestSrc = Join-Path $here "test\netfiletest.cpp"

function Invoke-ClBuild32 {
    param([string]$ClArgs)
    $cmd = "`"$vcvars32`" && cd /d `"$bin`" && cl /nologo $ClArgs"
    cmd /c $cmd
    if ($LASTEXITCODE -ne 0) { throw "Build loi (cl.exe exit code $LASTEXITCODE)" }
}

# /Zi + /link /DEBUG: sinh kem file .pdb de debug duoc ban x86 (xem giai thich trong build.ps1).
Invoke-ClBuild32 "/LD /EHsc /Zi /I `"$detoursInc`" $hookSrcs /link /DEBUG /LIBPATH:`"$detoursLib`" detours.lib gdi32.lib user32.lib ws2_32.lib"
Invoke-ClBuild32 "/EHsc /Zi /I `"$detoursInc`" `"$testSrc`" /link /DEBUG gdi32.lib"

# netfiletest.exe - cong cu test rieng cho network_guard (gop tu 07-network-monitor), can
# Detours de spawn child process trong cac mode spawnchild/spawnchain.
Invoke-ClBuild32 "/EHsc /Zi /I `"$detoursInc`" `"$netTestSrc`" /link /DEBUG /LIBPATH:`"$detoursLib`" detours.lib ws2_32.lib"

Copy-Item (Join-Path $detoursBin "withdll.exe") $bin -Force
Remove-Item (Join-Path $bin "*.obj") -ErrorAction SilentlyContinue

Write-Host "OK: $bin\maindll.dll, $bin\printtest.exe, $bin\netfiletest.exe, $bin\withdll.exe (x86)"
