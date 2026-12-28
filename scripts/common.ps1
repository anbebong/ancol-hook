# Ham dung chung cho cac build.ps1 cua tung vi du trong hooks/.

function Get-VcVars64Path {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vsPath) {
            $candidate = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $candidate) { return $candidate }
        }
    }
    # Fallback: do mot vai duong dan pho bien neu vswhere khong co/khong tim duoc.
    $fallbacks = @(
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat",
        "${env:ProgramFiles}\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
    )
    foreach ($f in $fallbacks) { if (Test-Path $f) { return $f } }
    throw "Khong tim thay vcvars64.bat. Cai Visual Studio (C++ build tools) roi thu lai."
}

function Get-VcVars32Path {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vsPath) {
            $candidate = Join-Path $vsPath "VC\Auxiliary\Build\vcvars32.bat"
            if (Test-Path $candidate) { return $candidate }
        }
    }
    $fallbacks = @(
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat",
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars32.bat",
        "${env:ProgramFiles}\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
    )
    foreach ($f in $fallbacks) { if (Test-Path $f) { return $f } }
    throw "Khong tim thay vcvars32.bat. Cai Visual Studio (C++ build tools) roi thu lai."
}

function Get-DetoursRoot {
    # scripts/common.ps1 nam tai tools/scripts, Detours nam tai tools/Detours.
    return (Resolve-Path (Join-Path $PSScriptRoot "..\Detours")).Path
}

# Goi mot lenh "cl ..." ben trong moi truong vcvars64 da duoc khoi tao.
# $buildDir: thu muc se chay cl tu do (thuong la bin/ cua vi du).
# $clArgs: chuoi tham so truyen cho cl.exe (da ghep san).
function Invoke-ClBuild {
    param(
        [Parameter(Mandatory)] [string]$VcVars,
        [Parameter(Mandatory)] [string]$BuildDir,
        [Parameter(Mandatory)] [string]$ClArgs
    )
    $cmd = "`"$VcVars`" && cd /d `"$BuildDir`" && cl /nologo $ClArgs"
    cmd /c $cmd
    if ($LASTEXITCODE -ne 0) { throw "Build loi (cl.exe exit code $LASTEXITCODE)" }
}
