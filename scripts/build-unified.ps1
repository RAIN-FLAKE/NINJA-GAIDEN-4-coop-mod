param(
    [switch]$SkipTests
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$native = Join-Path $root 'src\Ng4Coop.Native'
$unified = Join-Path $root 'src\Ng4Coop.Unified'
$diag = Join-Path $root 'src\Ng4DiagA'
$sdk = Get-ChildItem -LiteralPath $root -Directory | ForEach-Object {
    $candidate = Join-Path $_.FullName 'SteamworksSDK'
    if (Test-Path -LiteralPath (Join-Path $candidate 'public\steam\steam_api.h')) { $candidate }
} | Select-Object -First 1
if (-not $sdk) { throw 'SteamworksSDK reference directory not found' }

$build = Join-Path $root 'build\unified'
$tmp = Join-Path $root 'build\tmp'
$payloadDir = Join-Path $root 'packaging\ng4-coop-unified\modules\winmm-coop-unified\payload'
$zip = Join-Path $root 'dist\Ng4CoopUnified-0.9.9.zip'
$toolsOut = Join-Path $root 'dist\Ng4CoopUnified-0.9.9-tools'
# ASCII-only Chinese folder names for Windows PowerShell 5.1 safety.
$reverseDir = -join @([char]0x9006, [char]0x5411)
$originalDir = -join @([char]0x539F, [char]0x59CB, [char]0x6587, [char]0x4EF6)
$org = Join-Path $root ($reverseDir + '\' + $originalDir + '\NINJAGAIDEN4-steam.org')

New-Item -ItemType Directory -Force -Path $build, $tmp, $payloadDir, $toolsOut, (Split-Path -Parent $zip) | Out-Null
$env:TMP = $tmp
$env:TEMP = $tmp

$common = @(
    '-std=c++20', '-O2', '-fno-omit-frame-pointer', '-Wall', '-Wextra',
    '-DUNICODE', '-D_UNICODE', '-D_WIN32_WINNT=0x0A00',
    '-finput-charset=UTF-8', '-fexec-charset=UTF-8',
    '-static', '-s'
)
$includes = @(
    '-I', (Join-Path $unified 'include'),
    '-I', (Join-Path $unified 'src'),
    '-I', (Join-Path $native 'include'),
    '-I', $diag,
    '-I', (Join-Path $sdk 'public')
)
$steamLib = Join-Path $sdk 'redistributable_bin\win64\steam_api64.lib'

if (-not $SkipTests) {
    Write-Host '== 1/3 FlowDirector unit tests =='
    & clang++ @common -I (Join-Path $native 'include') `
        (Join-Path $native 'src\flow.cpp') `
        (Join-Path $root 'tests\native\flow_tests.cpp') `
        -o (Join-Path $build 'flow_tests.exe')
    if ($LASTEXITCODE -ne 0) { throw 'flow_tests compile failed' }
    & (Join-Path $build 'flow_tests.exe')
    if ($LASTEXITCODE -ne 0) { throw 'flow_tests failed' }

    Write-Host '== 2/4 Unified config/packet/mirror/LocalUDP/AOB tests =='
    & clang++ @common -municode @includes `
        (Join-Path $root 'tests\native\unified_tests.cpp') `
        (Join-Path $unified 'src\unified_config.cpp') `
        (Join-Path $unified 'src\local_udp_transport.cpp') `
        (Join-Path $native 'src\log.cpp') `
        (Join-Path $diag 'aob_scan.cpp') `
        -o (Join-Path $build 'unified_tests.exe') -lws2_32
    if ($LASTEXITCODE -ne 0) { throw 'unified_tests compile failed' }
    & (Join-Path $build 'unified_tests.exe') $org
    if ($LASTEXITCODE -ne 0) { throw 'unified_tests failed' }
}

Write-Host '== 3/4 Compile unified WINMM.dll =='
& clang++ @common -shared '-Wl,--kill-at' @includes `
    (Join-Path $unified 'src\winmm_unified.cpp') `
    (Join-Path $unified 'src\unified_config.cpp') `
    (Join-Path $unified 'src\hud_toast.cpp') `
    (Join-Path $unified 'src\local_udp_transport.cpp') `
    (Join-Path $unified 'src\p2p_transport.cpp') `
    (Join-Path $unified 'src\p2_runtime.cpp') `
    (Join-Path $unified 'src\voice_bank_switcher.cpp') `
    (Join-Path $diag 'aob_scan.cpp') `
    (Join-Path $native 'src\log.cpp') `
    (Join-Path $native 'src\flow.cpp') `
    (Join-Path $native 'src\overlay.cpp') `
    (Join-Path $native 'src\c2_observer.cpp') `
    (Join-Path $native 'src\local_room.cpp') `
    (Join-Path $native 'src\steam_room.cpp') `
    $steamLib `
    -o (Join-Path $build 'WINMM.dll') `
    -luser32 -lgdi32 -lshell32 -lole32 -lws2_32
if ($LASTEXITCODE -ne 0) { throw 'Unified WINMM.dll compile failed' }

Write-Host '== 4/4 Compile standalone Ng4Coop.LocalPeerSim.exe =='
& clang++ @common @includes `
    (Join-Path $unified 'src\local_peer_sim.cpp') `
    -o (Join-Path $toolsOut 'Ng4Coop.LocalPeerSim.exe') -lws2_32
if ($LASTEXITCODE -ne 0) { throw 'LocalPeerSim compile failed' }

Copy-Item -LiteralPath (Join-Path $build 'WINMM.dll') -Destination (Join-Path $payloadDir 'WINMM.dll') -Force

Write-Host '== Package ng4mm-mod/1 ZIP =='
& python (Join-Path $PSScriptRoot 'pack_manifest_zip.py') (Join-Path $root 'packaging\ng4-coop-unified') $zip
if ($LASTEXITCODE -ne 0) { throw 'package zip failed' }
$manifest = Get-Content -LiteralPath (Join-Path $root 'packaging\ng4-coop-unified\mod.json') -Raw -Encoding utf8 | ConvertFrom-Json
if ($manifest.id -notmatch '^[a-z0-9][a-z0-9\-]{1,63}$') {
    throw "Invalid mod.json id for Mod Manager: $($manifest.id)"
}
Write-Host ("MANIFEST_CHECK_OK id=$($manifest.id) version=$($manifest.version)")

$dllHash = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $build 'WINMM.dll')).Hash
$zipHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash
[pscustomobject]@{
    DLL = (Join-Path $build 'WINMM.dll')
    DLLBytes = (Get-Item -LiteralPath (Join-Path $build 'WINMM.dll')).Length
    DLLSha256 = $dllHash
    Zip = $zip
    ZipBytes = (Get-Item -LiteralPath $zip).Length
    ZipSha256 = $zipHash
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $build 'build-info.json') -Encoding utf8
Write-Host ('BUILT: ' + $zip)
Write-Host ('DLL_SHA256=' + $dllHash)
Write-Host ('ZIP_SHA256=' + $zipHash)
