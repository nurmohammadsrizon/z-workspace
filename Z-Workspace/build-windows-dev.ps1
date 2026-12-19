param(
    [Parameter(Mandatory = $true)]
    [string]$QtDir
)

$ErrorActionPreference = "Stop"
$projectDir = $PSScriptRoot
$buildDir = Join-Path $projectDir "build-windows-dev"
$packageDir = Join-Path $buildDir "package"
$qtBin = Join-Path $QtDir "bin"
$deployTool = Join-Path $qtBin "windeployqt.exe"

# Let windeployqt locate the redistributable MSVC runtime for the target app.
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path -LiteralPath $vswhere) {
    $vsPath = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($LASTEXITCODE -eq 0 -and $vsPath) {
        $env:VCINSTALLDIR = Join-Path $vsPath "VC"
    }
}

if (-not (Test-Path -LiteralPath $deployTool)) {
    throw "windeployqt.exe was not found under '$qtBin'. Pass the Qt MSVC kit directory."
}

$env:PATH = "$qtBin;$env:PATH"
cmake -S $projectDir -B $buildDir -G "Visual Studio 17 2022" -A x64 `
    "-DCMAKE_PREFIX_PATH=$QtDir" `
    "-DCMAKE_BUILD_TYPE=RelWithDebInfo" `
    "-DZWORKSPACE_DEVELOPMENT_BUILD=ON"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build $buildDir --config RelWithDebInfo --target zworkspace
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$exe = Join-Path $buildDir "RelWithDebInfo\zworkspace.exe"
if (-not (Test-Path -LiteralPath $exe)) { throw "Development executable was not created at '$exe'." }
New-Item -ItemType Directory -Path $packageDir -Force | Out-Null
Copy-Item -LiteralPath $exe -Destination $packageDir -Force
$pdb = Join-Path $buildDir "RelWithDebInfo\zworkspace.pdb"
if (Test-Path -LiteralPath $pdb) { Copy-Item -LiteralPath $pdb -Destination $packageDir -Force }

& $deployTool --compiler-runtime --dir $packageDir $exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

foreach ($runtime in @("MSVCP140.dll", "VCRUNTIME140.dll", "VCRUNTIME140_1.dll")) {
    if (-not (Test-Path -LiteralPath (Join-Path $packageDir $runtime))) {
        throw "The packaged app is missing the redistributable runtime '$runtime'. Check the Visual Studio C++ redistributables and windeployqt configuration."
    }
}

$distDir = Join-Path $projectDir "dist-dev"
New-Item -ItemType Directory -Path $distDir -Force | Out-Null
$archive = Join-Path $distDir "z-workspace-dev-win64.zip"
Compress-Archive -Path (Join-Path $packageDir "*") -DestinationPath $archive -Force

$nsisDir = Join-Path ${env:ProgramFiles(x86)} "NSIS"
if (Test-Path -LiteralPath (Join-Path $nsisDir "makensis.exe")) {
    $env:PATH = "$nsisDir;$env:PATH"
}
$makensis = Get-Command makensis.exe -ErrorAction SilentlyContinue
if (-not $makensis) {
    throw "NSIS (makensis.exe) is required to create the Windows development installer. Install NSIS and add it to PATH."
}
$installerScript = Join-Path $projectDir "installer-dev.nsi"
if (-not (Test-Path -LiteralPath $installerScript)) {
    throw "Development installer definition was not found at '$installerScript'."
}
Push-Location $projectDir
try {
    & $makensis.Source $installerScript
    $nsisExitCode = $LASTEXITCODE
} finally {
    Pop-Location
}
if ($nsisExitCode -ne 0) { exit $nsisExitCode }

Write-Host "Development portable build created at '$archive'."
Write-Host "Development Windows installer created at '$distDir\z-workspace-dev-setup-win64.exe'."
