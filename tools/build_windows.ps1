# Windows x64, native MinGW. Point SdlPrefix at the unpacked x86_64-w64-mingw32 folder.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$SdlPrefix,
    [string]$BuildDir = 'build-win-native',
    [string]$OutputDir,
    [int]$Jobs = 8
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$sdk = (Resolve-Path -LiteralPath $SdlPrefix).Path
$version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim()
if (!$OutputDir) { $OutputDir = Join-Path $BuildDir 'release' }
$package = Join-Path $OutputDir "AlienResurrectionLE-$version-windows-x64"
if (Test-Path -LiteralPath $package) {
    throw "Choose a fresh OutputDir to preserve the existing package $package"
}
foreach ($file in @('bin\SDL3.dll', 'share\licenses\SDL3\LICENSE.txt')) {
    if (!(Test-Path -LiteralPath (Join-Path $sdk $file) -PathType Leaf)) {
        throw "Missing $file under $sdk"
    }
}
cmake -S $root -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME_CODE=interpreted `
    -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ "-DCMAKE_PREFIX_PATH=$sdk"
if ($LASTEXITCODE) { throw 'CMake configuration failed' }
cmake --build $BuildDir --target AlienResurrectionLE -j $Jobs
if ($LASTEXITCODE) { throw 'Compilation failed' }

$null = New-Item -ItemType Directory -Path (Join-Path $package 'licenses')
$exe = Join-Path $package 'AlienResurrectionLE.exe'
Copy-Item -LiteralPath (Join-Path $BuildDir 'AlienResurrectionLE.exe') -Destination $exe
strip.exe $exe
if ($LASTEXITCODE) { throw 'Could not strip the executable' }
Copy-Item -LiteralPath (Join-Path $sdk 'bin/SDL3.dll') -Destination $package
Copy-Item -LiteralPath (Join-Path $root 'assets/textures') -Destination $package -Recurse
Copy-Item -LiteralPath (Join-Path $root 'packaging/windows/README.txt') -Destination $package
Copy-Item -LiteralPath (Join-Path $root 'CREDITS.md') -Destination $package
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $package 'LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'third_party/imgui/LICENSE.txt') -Destination (Join-Path $package 'licenses/imgui.txt')
Copy-Item -LiteralPath (Join-Path $sdk 'share/licenses/SDL3/LICENSE.txt') -Destination (Join-Path $package 'licenses/SDL3.txt')
Write-Output (Resolve-Path -LiteralPath $exe).Path
