param(
    [Parameter(Mandatory = $true)]
    [string]$QtDir
)

$ErrorActionPreference = "Stop"
$projectDir = $PSScriptRoot
$buildDir = Join-Path $projectDir "build-windows"
$qtBin = Join-Path $QtDir "bin"

# Help windeployqt locate the Visual C++ runtime so the installer can run on
# Windows machines that do not have Visual Studio installed.
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path -LiteralPath $vswhere) {
    $vsPath = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($LASTEXITCODE -eq 0 -and $vsPath) {
        $env:VCINSTALLDIR = Join-Path $vsPath "VC"
    }
}

$nsisDir = Join-Path ${env:ProgramFiles(x86)} "NSIS"
if (Test-Path (Join-Path $nsisDir "makensis.exe")) {
    $env:PATH = "$nsisDir;$env:PATH"
}

if (-not (Test-Path (Join-Path $qtBin "windeployqt.exe"))) {
    throw "windeployqt.exe was not found under '$qtBin'. Pass the Qt MSVC kit directory, such as C:\Qt\6.x.x\msvc2022_64."
}
if (-not (Get-Command makensis.exe -ErrorAction SilentlyContinue)) {
    throw "NSIS (makensis.exe) is required. Install NSIS and add its installation directory to PATH."
}

$env:PATH = "$qtBin;$env:PATH"

cmake -S $projectDir -B $buildDir -G "Visual Studio 17 2022" -A x64 `
    "-DCMAKE_PREFIX_PATH=$QtDir" `
    "-DCMAKE_BUILD_TYPE=Release"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build $buildDir --config Release
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cpack --config (Join-Path $buildDir "CPackConfig.cmake") -C Release -G NSIS
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Windows installer created in '$projectDir\dist'."
