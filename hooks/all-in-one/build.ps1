# Build maindll.dll (gop in + clipboard + chong chup man hinh, TACH FILE theo tinh nang -
# xem src/maindll.cpp) + printtest.exe, ban 64-bit. Chay: .\build.ps1
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
. (Join-Path $here "..\..\scripts\common.ps1")

$vcvars = Get-VcVars64Path
$detoursInc = Join-Path (Get-DetoursRoot) "include"
$detoursLib = Join-Path (Get-DetoursRoot) "lib.X64"

$bin = Join-Path $here "bin"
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
$copyTestSrc = Join-Path $here "test\copytest.cpp"
$saveAsTestSrc = Join-Path $here "test\saveastest.cpp"

# /Zi + /link /DEBUG: luon sinh kem file .pdb de debug duoc bang x64dbg/windbg/cdb (xem
# tu dieu tra crash WordPad - khong co .pdb thi debugger khong doc duoc ten ham, chi thay
# dia chi so, rat kho lan ra nguyen nhan that).
# gdi32.lib cho cac ham in (StartDocW...), user32.lib cho cac ham clipboard, ws2_32.lib cho
# cac ham mang (connect/send/getaddrinfo...) cua network_guard.
Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/LD /EHsc /Zi /I `"$detoursInc`" $hookSrcs /link /DEBUG /LIBPATH:`"$detoursLib`" detours.lib gdi32.lib user32.lib ws2_32.lib"

Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc /Zi /I `"$detoursInc`" `"$testSrc`" /link /DEBUG gdi32.lib"

# netfiletest.exe - cong cu test rieng cho network_guard (gop tu 07-network-monitor), can
# Detours de spawn child process trong cac mode spawnchild/spawnchain.
Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc /Zi /I `"$detoursInc`" `"$netTestSrc`" /link /DEBUG /LIBPATH:`"$detoursLib`" detours.lib ws2_32.lib"

# copytest.exe - cong cu test rieng cho co che reload cua FILE:/DIR: (goi CopyFileW lap
# lai, kieu "ngay file hien tai" - xem chu thich dau file test\copytest.cpp).
Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc /Zi `"$copyTestSrc`" /link /DEBUG"

# saveastest.exe - cong cu test rieng cho reload cua dieu kien Save-As (sticky +
# IsCreatingNewFileOutsideForbidden - xem chu thich dau file test\saveastest.cpp).
Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc /Zi `"$saveAsTestSrc`" /link /DEBUG"

Remove-Item (Join-Path $bin "*.obj") -ErrorAction SilentlyContinue
Write-Host "OK: $bin\maindll.dll, $bin\printtest.exe, $bin\netfiletest.exe, $bin\copytest.exe, $bin\saveastest.exe"
