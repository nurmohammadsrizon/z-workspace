param(
    [Parameter(Mandatory = $true)]
    [string]$QtDir
)

$ErrorActionPreference = "Stop"
$projectDir = $PSScriptRoot
$buildDir = Join-Path $projectDir "build-windows"
$qtBin = Join-Path $QtDir "bin"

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
