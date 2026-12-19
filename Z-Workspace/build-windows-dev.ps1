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

if (-not (Test-Path -LiteralPath $deployTool)) {
    throw "windeployqt.exe was not found under '$qtBin'. Pass the Qt MSVC kit directory."
}

$env:PATH = "$qtBin;$env:PATH"
cmake -S $projectDir -B $buildDir -G "Visual Studio 17 2022" -A x64 `
    "-DCMAKE_PREFIX_PATH=$QtDir" `
    "-DCMAKE_BUILD_TYPE=Debug" `
    "-DZWORKSPACE_DEVELOPMENT_BUILD=ON"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build $buildDir --config Debug --target zworkspace
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$exe = Join-Path $buildDir "Debug\zworkspace.exe"
if (-not (Test-Path -LiteralPath $exe)) { throw "Debug executable was not created at '$exe'." }
New-Item -ItemType Directory -Path $packageDir -Force | Out-Null
Copy-Item -LiteralPath $exe -Destination $packageDir -Force
$pdb = Join-Path $buildDir "Debug\zworkspace.pdb"
if (Test-Path -LiteralPath $pdb) { Copy-Item -LiteralPath $pdb -Destination $packageDir -Force }

& $deployTool --debug --compiler-runtime --dir $packageDir $exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$distDir = Join-Path $projectDir "dist-dev"
New-Item -ItemType Directory -Path $distDir -Force | Out-Null
$archive = Join-Path $distDir "z-workspace-dev-win64.zip"
Compress-Archive -Path (Join-Path $packageDir "*") -DestinationPath $archive -Force
Write-Host "Development build created at '$archive'."
