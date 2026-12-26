param(
    [ValidateSet('normal', 'solo', 'local-host', 'local-guest')]
    [string]$Mode = 'solo',
    [string]$Game = 'J:\SteamLibrary\steamapps\common\NINJAGAIDEN4'
)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $Game 'NINJAGAIDEN4-Steam.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "game exe not found: $exe" }

Remove-Item Env:NG4COOP_SOLO_TEST -ErrorAction SilentlyContinue
Remove-Item Env:NG4COOP_TRANSPORT -ErrorAction SilentlyContinue
Remove-Item Env:NG4COOP_LOCAL_PORT -ErrorAction SilentlyContinue
$data = Join-Path $Game 'Ng4Coop'
New-Item -ItemType Directory -Force -Path $data | Out-Null
# Steam respawns the real game process without our environment variables.
# These flag files are read directly by WINMM in the actual game process.
Remove-Item -LiteralPath (Join-Path $data 'solo-test.flag') -ErrorAction SilentlyContinue
Remove-Item -LiteralPath (Join-Path $data 'local-test.flag') -ErrorAction SilentlyContinue

if ($Mode -eq 'solo') {
    $env:NG4COOP_SOLO_TEST = '1'
    Set-Content -LiteralPath (Join-Path $data 'solo-test.flag') -Value '1' -Encoding ASCII
} elseif ($Mode -eq 'local-host') {
    $env:NG4COOP_TRANSPORT = 'local'
    $env:NG4COOP_LOCAL_PORT = '47777'
    Set-Content -LiteralPath (Join-Path $data 'local-test.flag') -Value '1' -Encoding ASCII
} else {
    if ($Mode -eq 'local-guest') {
        $env:NG4COOP_TRANSPORT = 'local'
        $env:NG4COOP_LOCAL_PORT = '47777'
        Set-Content -LiteralPath (Join-Path $data 'local-test.flag') -Value '1' -Encoding ASCII
    }
}

Write-Host "Mode=$Mode  NG4COOP_SOLO_TEST=$($env:NG4COOP_SOLO_TEST)  NG4COOP_TRANSPORT=$($env:NG4COOP_TRANSPORT)"
Start-Process -FilePath $exe -WorkingDirectory $Game
