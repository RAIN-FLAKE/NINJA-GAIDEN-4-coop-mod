$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    Write-Host '== Build Ng4ModManager (Release) ==' -ForegroundColor Cyan
    # -m:1 is intentional: parallel MSBuild on this machine intermittently
    # fails project-reference evaluation without reporting an error.
    & dotnet build .\Ng4ModManager.slnx -c Release -m:1 -v:minimal -tl:off
    if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }

    $source = Join-Path $root 'src\Ng4ModManager.App\bin\Release\net10.0-windows'
    # v0.2.0: versioned dist so a running/previous build cannot block the new
    # manager binaries. Launchers point at this folder.
    $dist = Join-Path $root 'dist\Ng4ModManager-0.2.0'
    $fullDist = [IO.Path]::GetFullPath($dist)
    if (-not $fullDist.StartsWith([IO.Path]::GetFullPath($root) + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Unexpected dist path: $fullDist"
    }
    if (Test-Path -LiteralPath $fullDist) {
        try { Remove-Item -LiteralPath $fullDist -Recurse -Force -ErrorAction Stop }
        catch {
            # A preview/AV/Explorer reader can keep a previous dist ZIP open
            # without FILE_SHARE_DELETE. Fall through to an in-place refresh:
            # the files below are overwritten with -Force instead of requiring
            # a clean directory delete.
            Write-Warning ("Could not fully remove previous dist; refreshing in place: " + $_.Exception.Message)
        }
    }
    New-Item -ItemType Directory -Path $fullDist -Force | Out-Null
    Copy-Item -Path (Join-Path $source '*') -Destination $fullDist -Recurse -Force

    # Portable workspace layout: the EXE and its `mods` directory are siblings.
    # The marker makes this folder a self-contained manager root when it also
    # sits below a development workspace that has its own upper-level marker.
    Copy-Item -LiteralPath (Join-Path $root 'ng4mm.root') -Destination (Join-Path $fullDist 'ng4mm.root') -Force
    Copy-Item -LiteralPath (Join-Path $root 'README.md') -Destination (Join-Path $fullDist 'README.md') -Force
    New-Item -ItemType Directory -Path (Join-Path $fullDist 'docs') -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $root 'docs\mod-spec-1.md') -Destination (Join-Path $fullDist 'docs\mod-spec-1.md') -Force
    $modsOut = Join-Path $fullDist 'mods'
    New-Item -ItemType Directory -Path $modsOut -Force | Out-Null
    $modSources = @()
    # Build the non-ASCII source folder name from code points so this script
    # behaves the same in Windows PowerShell 5.1 (which reads BOM-less PS1 as ANSI).
    $originals = Join-Path $root ('Mod' + [char]0x6587 + [char]0x4EF6)
    if (Test-Path -LiteralPath $originals) { $modSources += @(Get-ChildItem -LiteralPath $originals -File -Filter '*.zip' -ErrorAction SilentlyContinue) }
    $unlockerZip = Join-Path $root 'mods\seori-mode-unlocker\dist\Seori Mode Unlocker 0.1.0 proto.zip'
    if (Test-Path -LiteralPath $unlockerZip) { $modSources += @(Get-Item -LiteralPath $unlockerZip) }
    foreach ($f in $modSources) {
        $dst = Join-Path $modsOut $f.Name
        $keepExisting = $false
        if (Test-Path -LiteralPath $dst) {
            try { Remove-Item -LiteralPath $dst -Force -ErrorAction Stop }
            catch { Write-Warning ("Keeping locked dist mod file: " + $_.Exception.Message); $keepExisting = $true }
        }
        if ($keepExisting -and (Test-Path -LiteralPath $dst)) {
            # A locked file cannot be overwritten either. It is safe to reuse
            # only when it is already byte-identical to the source package
            # (typical for the three immutable original download zips).
            $srcHash = (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash
            $dstHash = (Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash
            if ($srcHash -ne $dstHash) { throw "Locked dist mod differs from source and cannot be refreshed: $dst" }
            Write-Host "Using existing identical dist mod file: $($f.Name)"
            continue
        }
        try { New-Item -ItemType HardLink -Path $dst -Target $f.FullName -Force -ErrorAction Stop | Out-Null }
        catch { Copy-Item -LiteralPath $f.FullName -Destination $dst -Force }
    }
    Write-Host "== Portable layout: $(($modSources | Measure-Object).Count) mods beside EXE ==" -ForegroundColor Cyan
    Write-Host "== Ready: $(Join-Path $fullDist 'Ng4ModManager.exe') ==" -ForegroundColor Green
    Write-Host 'Start the app from Explorer with the workspace launcher cmd or Start-Ng4ModManager.cmd.'
}
finally {
    Pop-Location
}
