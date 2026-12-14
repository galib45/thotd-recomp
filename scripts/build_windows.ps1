# Builds the Windows targets with MSVC (x86, the game is 32-bit), from any PowerShell.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_windows.ps1
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_windows.ps1 -Target thotd_recomp
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_windows.ps1 -Config Debug
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_windows.ps1 -Target thotd_recomp -GenOpt OFF
#
# It finds the newest Visual Studio (or Build Tools) with the C++ x86 tools, enters its developer
# environment, configures build\windows with Ninja and builds the target. Nothing is installed.
# -GenOpt ON|OFF sets PCRECOMP_GEN_OPT (the generated code optimised); left out, the folder keeps
# what it has (a new Release folder: ON). Changing it rebuilds all of the generated code.

param(
    [string]$Target = 'thotd_launcher',   # thotd_launcher, thotd_recomp, or '' for everything
    [ValidateSet('Release', 'Debug')]
    [string]$Config = 'Release',
    [ValidateSet('', 'ON', 'OFF')]
    [string]$GenOpt = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw 'vswhere.exe not found: install Visual Studio 2022 (or the Build Tools) with the C++ workload.'
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    throw 'No Visual Studio with the C++ x86 and x64 tools was found.'
}

Import-Module (Join-Path $vsPath 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
Enter-VsDevShell -VsInstallPath $vsPath -SkipAutomaticLocation -DevCmdArguments '-arch=x86 -host_arch=x86' | Out-Null
Set-Location $root

$configure = @('-S', '.', '-B', 'build\windows', '-G', 'Ninja', "-DCMAKE_BUILD_TYPE=$Config")
if ($GenOpt) { $configure += "-DPCRECOMP_GEN_OPT=$GenOpt" }
cmake @configure
if ($LASTEXITCODE -ne 0) { throw "configure failed (exit $LASTEXITCODE)" }

if ($Target) {
    cmake --build build\windows --target $Target
} else {
    cmake --build build\windows
}
if ($LASTEXITCODE -ne 0) { throw "build failed (exit $LASTEXITCODE)" }

Write-Output "built: $root\build\windows"
