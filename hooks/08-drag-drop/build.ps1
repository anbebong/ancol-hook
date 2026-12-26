# Build hookdll.dll cho vi du 08-drag-drop. Chay: .\build.ps1 (tu thu muc nay hoac bat ky dau).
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
    "/LD /EHsc /I `"$detoursInc`" `"$src`" /link /LIBPATH:`"$detoursLib`" detours.lib ole32.lib shell32.lib"

Write-Host "OK: $bin\hookdll.dll"

# App test doc lap (khong hook gi ca) - dong vai "nguon keo-tha" giong explorer.exe, de
# test hook DoDragDrop an toan ma khong dung toi explorer.exe that. Xem comment dau file
# src\dragsource_test.cpp de biet cach dung.
$srcTest = Join-Path $here "src\dragsource_test.cpp"
Invoke-ClBuild -VcVars $vcvars -BuildDir $bin -ClArgs `
    "/EHsc `"$srcTest`" /Fe:dragsource_test.exe /link ole32.lib user32.lib gdi32.lib"

Write-Host "OK: $bin\dragsource_test.exe"
