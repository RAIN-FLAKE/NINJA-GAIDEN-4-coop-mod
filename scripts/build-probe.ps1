param(
    [switch]$SkipTests
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$native = Join-Path $root 'src\Ng4Coop.Native'
$sdk = Get-ChildItem -LiteralPath $root -Directory | ForEach-Object {
    $candidate = Join-Path $_.FullName 'SteamworksSDK'
    if (Test-Path -LiteralPath (Join-Path $candidate 'public\steam\steam_api.h')) { $candidate }
} | Select-Object -First 1
if (-not $sdk) { throw 'SteamworksSDK reference directory not found' }
$build = Join-Path $root 'build'
$tmp = Join-Path $build 'tmp'
$out = Join-Path $build 'native'
$proxyOut = Join-Path $out 'proxy'
$probeOut = Join-Path $out 'steam-probe'
$pkg = Join-Path $root 'packaging\ng4coop-0.1.0-abc'
$dist = Join-Path $root 'dist\Ng4Coop-0.1.0-ABC'
$payloadDir = Join-Path $pkg 'modules\winmm-coop-proxy\payload'
New-Item -ItemType Directory -Force -Path $tmp,$out,$proxyOut,$probeOut,$payloadDir,$dist | Out-Null
$env:TMP = $tmp
$env:TEMP = $tmp
$env:DOTNET_CLI_HOME = Join-Path $build 'dotnet'
$env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'
$env:DOTNET_NOLOGO = '1'

$common = @('-std=c++20','-O2','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00','-finput-charset=UTF-8','-fexec-charset=UTF-8','-static','-s','-I',(Join-Path $native 'include'))
$sources = @((Join-Path $native 'src\log.cpp'),(Join-Path $native 'src\flow.cpp'),(Join-Path $native 'src\overlay.cpp'),(Join-Path $native 'src\c2_observer.cpp'))
$steamInclude = Join-Path $sdk 'public'
$steamLib = Join-Path $sdk 'redistributable_bin\win64\steam_api64.lib'

Write-Host '== native tests / DevHost =='
& clang++ @common -I (Join-Path $native 'include') (Join-Path $native 'src\flow.cpp') (Join-Path $root 'tests\native\flow_tests.cpp') -o (Join-Path $out 'flow_tests.exe')
if ($LASTEXITCODE -ne 0) { throw 'flow_tests compile failed' }
if (-not $SkipTests) { & (Join-Path $out 'flow_tests.exe'); if ($LASTEXITCODE -ne 0) { throw 'flow_tests failed' } }
& clang++ -std=c++20 -O2 -static -s (Join-Path $root 'tests\native\load_probe.cpp') -o (Join-Path $out 'LoadProbe.exe') -lwinmm
if ($LASTEXITCODE -ne 0) { throw 'LoadProbe compile failed' }
& clang++ -std=c++20 -O2 -static -s (Join-Path $root 'tests\native\winmm_import_closure_probe.cpp') -o (Join-Path $out 'winmm_import_closure_probe.exe') -lwinmm
if ($LASTEXITCODE -ne 0) { throw 'winmm import closure probe compile failed' }
& clang++ @common -mwindows -municode -I (Join-Path $native 'include') (Join-Path $native 'src\devhost.cpp') @sources -o (Join-Path $out 'Ng4Coop.DevHost.exe') -luser32 -lgdi32 -lshell32 -lole32
if ($LASTEXITCODE -ne 0) { throw 'DevHost compile failed' }

Write-Host '== WINMM proxy =='
& clang++ @common -shared '-Wl,--kill-at' -I (Join-Path $native 'include') -I $steamInclude (Join-Path $native 'src\winmm_proxy.cpp') (Join-Path $native 'src\steam_room.cpp') (Join-Path $native 'src\local_room.cpp') (Join-Path $native 'src\ui_hook_probe.cpp') @sources $steamLib -o (Join-Path $proxyOut 'WINMM.dll') -luser32 -lgdi32 -lshell32 -lole32 -lws2_32
if ($LASTEXITCODE -ne 0) { throw 'WINMM compile failed' }
Copy-Item -LiteralPath (Join-Path $proxyOut 'WINMM.dll') -Destination (Join-Path $payloadDir 'WINMM.dll') -Force

Write-Host '== Steam probe =='
& clang++ @common -municode -s -I (Join-Path $native 'include') -I (Join-Path $sdk 'public') (Join-Path $native 'src\log.cpp') (Join-Path $native 'src\steam_probe.cpp') -o (Join-Path $probeOut 'Ng4Coop.SteamProbe.exe') (Join-Path $sdk 'redistributable_bin\win64\steam_api64.lib') -luser32 -lole32 -lshell32
if ($LASTEXITCODE -ne 0) { throw 'SteamProbe compile failed' }
Copy-Item -LiteralPath (Join-Path $sdk 'redistributable_bin\win64\steam_api64.dll') -Destination (Join-Path $probeOut 'steam_api64.dll') -Force
Set-Content -LiteralPath (Join-Path $probeOut 'steam_appid.txt') -Value '2627260' -Encoding ASCII
& (Join-Path $probeOut 'Ng4Coop.SteamProbe.exe') selfcheck
if ($LASTEXITCODE -ne 0) { throw 'SteamProbe selfcheck failed' }

Write-Host '== manager copy build =='
$manager = Join-Path $root 'src\Ng4ModManager'
& dotnet build (Join-Path $manager 'Ng4ModManager.slnx') -c Release -m:1 -v:minimal -tl:off
if ($LASTEXITCODE -ne 0) { throw 'manager build failed' }

Write-Host '== package + portable validation folder =='
$zip = Join-Path $root 'dist\Ng4Coop-0.1.0-ABC.zip'
& python (Join-Path $PSScriptRoot 'pack_manifest_zip.py') $pkg $zip
if ($LASTEXITCODE -ne 0) { throw 'package zip failed' }
foreach ($name in @('tools','manager','proxy')) {
    $d = Join-Path $dist $name
    if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $d | Out-Null
}
Copy-Item -LiteralPath (Join-Path $out 'Ng4Coop.DevHost.exe') -Destination (Join-Path $dist 'tools\Ng4Coop.DevHost.exe') -Force
foreach ($f in @('Ng4Coop.SteamProbe.exe','steam_api64.dll','steam_appid.txt')) { Copy-Item -LiteralPath (Join-Path $probeOut $f) -Destination (Join-Path $dist 'tools') -Force }
Copy-Item -LiteralPath (Join-Path $proxyOut 'WINMM.dll') -Destination (Join-Path $dist 'proxy\WINMM.dll') -Force
$appOut = Join-Path $manager 'src\Ng4ModManager.App\bin\Release\net10.0-windows'
Copy-Item -Path (Join-Path $appOut '*') -Destination (Join-Path $dist 'manager') -Recurse -Force
Copy-Item -LiteralPath (Join-Path $manager 'ng4mm.root') -Destination (Join-Path $dist 'manager\ng4mm.root') -Force
New-Item -ItemType Directory -Force -Path (Join-Path $dist 'manager\mods') | Out-Null
Copy-Item -LiteralPath $zip -Destination (Join-Path $dist 'manager\mods\Ng4Coop-0.1.0-ABC.zip') -Force
Write-Host ('READY: ' + $zip)
