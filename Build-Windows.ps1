[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug', 'RelWithDebInfo')]
    [string] $Configuration = 'Release',
    [switch] $SkipTests
)

$ErrorActionPreference = 'Stop'
$yardVsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $yardVsWhere)) {
    throw 'Install the Visual Studio Desktop development with C++ workload.'
}
$yardVs = & $yardVsWhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$yardVs) { throw 'Install the Visual Studio Desktop development with C++ workload first.' }
& (Join-Path $yardVs 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation

$yardTools = Join-Path $yardVs 'Common7\IDE\CommonExtensions\Microsoft\CMake'
$yardCmake = Join-Path $yardTools 'CMake\bin\cmake.exe'
$yardCtest = Join-Path $yardTools 'CMake\bin\ctest.exe'
$yardNinja = Join-Path $yardTools 'Ninja\ninja.exe'
if (!(Test-Path -LiteralPath $yardNinja)) { throw 'Install the Visual Studio C++ CMake tools for Windows component.' }
$yardBuild = Join-Path $PSScriptRoot "build\windows-$Configuration"

& $yardCmake -S $PSScriptRoot -B $yardBuild -G Ninja "-DCMAKE_MAKE_PROGRAM=$yardNinja" "-DCMAKE_BUILD_TYPE=$Configuration"
if ($LASTEXITCODE -ne 0) { throw "CMake configuration returned $LASTEXITCODE." }
& $yardCmake --build $yardBuild --parallel 4
if ($LASTEXITCODE -ne 0) { throw "The build returned $LASTEXITCODE." }
if (!$SkipTests) {
    & $yardCtest --test-dir $yardBuild --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Tests returned $LASTEXITCODE." }
}
Write-Output "Built Switchyard, Game and sy in $yardBuild"
