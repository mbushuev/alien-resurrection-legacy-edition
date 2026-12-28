# Pack the eight supplied black-backed schematics in the game's item order.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Source,
    [Parameter(Mandatory)][string]$FFmpeg,
    [Parameter(Mandatory)][string]$Output
)
$ErrorActionPreference = 'Stop'
if (Test-Path -LiteralPath $Output) { throw "Atlas already exists at $Output" }
$items = @('handgun','shotgun','pulse_rifle','flamethrower',
           'electric_shock','grenade_launcher','laser_rifle','rocket_launcher')
$images = Get-ChildItem -LiteralPath $Source -File -Filter '*.jpg'
$inputs = @()
$filters = @()
for ($i=0; $i -lt $items.Count; $i++) {
    $id = $items[$i]
    $matchesForItem = @($images | Where-Object { $_.BaseName -like "*$id*" })
    if ($matchesForItem.Count -ne 1) { throw "Expected one JPEG for $id" }
    $inputs += @('-i', $matchesForItem[0].FullName)
    # The supplied 16:9 sheets have generous black margins. Keep the
    # original aspect and fit 512x256 cells, reserving alpha for HUD tint.
    $filters += "[${i}:v]scale=512:288:flags=lanczos,crop=512:256,format=rgba[w$i]"
}
$filters += '[w0][w1][w2][w3][w4][w5][w6][w7]xstack=inputs=8:grid=4x2,format=rgba,' +
            'colorchannelmixer=ag=1:aa=0,lutrgb=r=255:g=255:b=255:a=clip((val-4)*1.75\,0\,255)[atlas]'
& $FFmpeg -v error -n @inputs -filter_complex ($filters -join ';') -map '[atlas]' -frames:v 1 -update 1 $Output
if ($LASTEXITCODE -or !(Test-Path -LiteralPath $Output -PathType Leaf)) { throw 'Weapon packing failed' }
