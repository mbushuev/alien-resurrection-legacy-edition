# Windows x64, native MinGW. Point SdlPrefix at the unpacked x86_64-w64-mingw32 folder.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$SdlPrefix,
    [string]$BuildDir = 'build-win-native',
    [string]$OutputDir,
    [int]$Jobs = 8,
    [string]$PrivateSources,
    [string]$LegacyAssets,
    [string]$WeaponArt,
    [string]$FFmpeg = 'ffmpeg.exe'
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$sdk = (Resolve-Path -LiteralPath $SdlPrefix).Path
$version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim()
if (!$OutputDir) { $OutputDir = Join-Path $BuildDir 'release' }
$suffix = if ($PrivateSources) { '-private' } else { '' }
$package = Join-Path $OutputDir "AlienResurrectionReborn-$version-windows-x64$suffix"
if (Test-Path -LiteralPath $package) {
    throw "Choose a fresh OutputDir to preserve the existing package $package"
}
foreach ($file in @('bin\SDL3.dll', 'share\licenses\SDL3\LICENSE.txt')) {
    if (!(Test-Path -LiteralPath (Join-Path $sdk $file) -PathType Leaf)) {
        throw "Missing $file under $sdk"
    }
}
$game = @('-DGAME_CODE=interpreted')
if ($PrivateSources) {
    $source = (Resolve-Path -LiteralPath $PrivateSources).Path
    $game = @('-DGAME_CODE=recompiled', "-DGAME_GEN_DIR=$source")
    Write-Warning 'Personal build from local disc code. Keep this package off release channels.'
}
cmake -S $root -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release @game `
    -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ "-DCMAKE_PREFIX_PATH=$sdk"
if ($LASTEXITCODE) { throw 'CMake configuration failed' }
cmake --build $BuildDir --target AlienResurrectionReborn -j $Jobs
if ($LASTEXITCODE) { throw 'Compilation failed' }

$null = New-Item -ItemType Directory -Path (Join-Path $package 'licenses')
$exe = Join-Path $package 'AlienResurrectionReborn.exe'
Copy-Item -LiteralPath (Join-Path $BuildDir 'AlienResurrectionReborn.exe') -Destination $exe
strip.exe $exe
if ($LASTEXITCODE) { throw 'Could not strip the executable' }
Copy-Item -LiteralPath (Join-Path $sdk 'bin/SDL3.dll') -Destination $package
if (Select-String -Quiet -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt') -Pattern '^REBORN_RQ_BUILT:INTERNAL=ON$') {
    $rt = New-Item -ItemType Directory -Path (Join-Path $package 'rt')
    foreach ($file in 'rq.dll','rq.json') {
        Copy-Item -LiteralPath (Join-Path $BuildDir "rt/$file") -Destination $rt.FullName
    }
}
Copy-Item -LiteralPath (Join-Path $root 'assets/textures') -Destination $package -Recurse
Copy-Item -LiteralPath (Join-Path $root 'assets/localization') -Destination $package -Recurse
if ($WeaponArt -and !$LegacyAssets) { throw 'WeaponArt requires the HUD from LegacyAssets' }
if ($LegacyAssets) {
    $extra = @()
    if ($WeaponArt) {
        $atlas = Join-Path $OutputDir ("weapons-{0}.png" -f [Guid]::NewGuid().ToString('N'))
        & (Join-Path $PSScriptRoot 'pack_weapon_atlas.ps1') -Source $WeaponArt -FFmpeg $FFmpeg -Output $atlas
        $extra = @('--weapon-atlas', $atlas)
    }
    try {
        & python -B (Join-Path $root 'tools/install_legacy_assets.py') $LegacyAssets $package @extra
        if ($LASTEXITCODE) { throw 'Legacy asset installation failed' }
    } finally {
        if ($WeaponArt -and (Test-Path -LiteralPath $atlas -PathType Leaf)) {
            Remove-Item -LiteralPath $atlas
        }
    }
}
$readme = Join-Path $root 'packaging/windows/README.txt'
if ($PrivateSources) {
    $text = (Get-Content -LiteralPath $readme -Raw).Replace('No game code or assets are', 'Private build. Recompiled game routines are')
    Set-Content -LiteralPath (Join-Path $package 'README.txt') -Value ("Personal use only. Do not distribute.`r`n`r`n" + $text) -Encoding UTF8
} else {
    Copy-Item -LiteralPath $readme -Destination $package
}
Copy-Item -LiteralPath (Join-Path $root 'CREDITS.md') -Destination $package
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $package 'LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'third_party/imgui/LICENSE.txt') -Destination (Join-Path $package 'licenses/imgui.txt')
Copy-Item -LiteralPath (Join-Path $sdk 'share/licenses/SDL3/LICENSE.txt') -Destination (Join-Path $package 'licenses/SDL3.txt')
Write-Output (Resolve-Path -LiteralPath $exe).Path
