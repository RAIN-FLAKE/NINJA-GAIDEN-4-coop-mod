param(
    [switch]$SkipSelfTest
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$native = Join-Path $root 'src\Ng4Coop.Native'
$diag = Join-Path $root 'src\Ng4DiagA'
$spawn = Join-Path $root 'src\Ng4P2ProbeX11'
$build = Join-Path $root 'build\p2-probe-x11'
$payloadDir = Join-Path $root 'packaging\ng4-p2-probe-x11\modules\winmm-p2-probe-x11\payload'
$zip = Join-Path $root 'dist\Ng4P2ProbeX11-0.22.0.zip'
# Keep this build script ASCII-only: Windows PowerShell 5.1 parses BOM-less
# scripts as ANSI on this host, which would corrupt Chinese path literals.
$researchDir = -join @([char]0x7814, [char]0x7A76)
$staticDir = -join @([char]0x9759, [char]0x6001, [char]0x9006, [char]0x5411)
$reverseDir = -join @([char]0x9006, [char]0x5411)
$originalDir = -join @([char]0x539F, [char]0x59CB, [char]0x6587, [char]0x4EF6)
$org = Join-Path $root ($reverseDir + '\' + $originalDir + '\NINJAGAIDEN4-steam.org')

New-Item -ItemType Directory -Force -Path $build, $payloadDir, (Split-Path -Parent $zip) | Out-Null
$env:TMP = Join-Path $root 'build\tmp'
$env:TEMP = $env:TMP
New-Item -ItemType Directory -Force -Path $env:TMP | Out-Null

Write-Host '== regenerate AOB C++ table from verified JSON =='
& python (Join-Path $root ($researchDir + '\' + $staticDir + '\tools\generate_diag_a1_aob_header.py'))
if ($LASTEXITCODE -ne 0) { throw 'AOB header generation failed' }

$includes = @('-I', $spawn, '-I', $diag, '-I', (Join-Path $native 'include'))
if (-not $SkipSelfTest) {
    Write-Host '== AOB scanner self-test on offline .org =='
    & clang++ -std=c++20 -O2 -Wall -Wextra -municode @includes (Join-Path $root 'tests\native\diag_a1_selftest.cpp') (Join-Path $diag 'aob_scan.cpp') -o (Join-Path $build 'diag_a1_selftest.exe')
    if ($LASTEXITCODE -ne 0) { throw 'diag_a1_selftest compile failed' }
    & (Join-Path $build 'diag_a1_selftest.exe') $org
    if ($LASTEXITCODE -ne 0) { throw 'diag_a1_selftest FAILED' }
}

Write-Host '== WINMM X1: P2 probe + memory snapshot + player-template clone + N1 NPC path =='
$common = @(
    '-std=c++20', '-O2', '-fno-omit-frame-pointer', '-DUNICODE', '-D_UNICODE',
    '-D_WIN32_WINNT=0x0A00', '-finput-charset=UTF-8', '-fexec-charset=UTF-8',
    '-static', '-s'
)
& clang++ @common -shared '-Wl,--kill-at' @includes `
    (Join-Path $spawn 'winmm_x11.cpp') `
    (Join-Path $spawn 'x11_core.cpp') `
    (Join-Path $diag 'aob_scan.cpp') `
    (Join-Path $native 'src\log.cpp') `
    -o (Join-Path $build 'WINMM.dll') -luser32
if ($LASTEXITCODE -ne 0) { throw 'X1 DLL compile failed' }

Copy-Item -LiteralPath (Join-Path $build 'WINMM.dll') -Destination (Join-Path $payloadDir 'WINMM.dll') -Force
Write-Host '== package ng4mm-mod/1 ZIP =='
& python (Join-Path $PSScriptRoot 'pack_manifest_zip.py') (Join-Path $root 'packaging\ng4-p2-probe-x11') $zip
if ($LASTEXITCODE -ne 0) { throw 'package zip failed' }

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
