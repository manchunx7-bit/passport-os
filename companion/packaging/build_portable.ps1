param(
    [string]$OutputDir = "output\studio-portable",
    [string]$PythonExe = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
Push-Location $RepoRoot
try {
    if (-not $PythonExe) {
        $VenvPy = Join-Path $RepoRoot "companion\.venv\Scripts\python.exe"
        if (Test-Path $VenvPy) {
            $PythonExe = $VenvPy
        } else {
            $PythonExe = "python"
        }
    }

    & $PythonExe -c "import PyInstaller" 2>$null
    if ($LASTEXITCODE -ne 0) {
        & $PythonExe -m pip install "pyinstaller>=6.0"
        if ($LASTEXITCODE -ne 0) { throw "Failed to install PyInstaller" }
    }

    $WorkDir = Join-Path $RepoRoot "build\pyinstaller-studio"
    $DistDir = if ([System.IO.Path]::IsPathRooted($OutputDir)) { $OutputDir } else { Join-Path $RepoRoot $OutputDir }
    if (Test-Path $WorkDir) { Remove-Item -Recurse -Force $WorkDir }
    $BundleDir = Join-Path $DistDir "AI-Passport-Studio"
    if (Test-Path $BundleDir) { Remove-Item -Recurse -Force $BundleDir }
    New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

    $Version = & $PythonExe -B -c "import sys; sys.path.insert(0, 'companion'); from studio_version import STUDIO_VERSION; print(STUDIO_VERSION)"
    if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "Invalid Studio version" }
    & $PythonExe -m PyInstaller --noconfirm --onefile --windowed --name StudioUpdater --noupx --specpath $WorkDir --workpath $WorkDir --distpath $WorkDir (Resolve-Path "companion\studio_updater.py").Path
    if ($LASTEXITCODE -ne 0) { throw "StudioUpdater build failed" }

    & $PythonExe -m PyInstaller --noconfirm --clean `
        --workpath $WorkDir `
        --distpath $DistDir `
        "companion\packaging\passport_studio.spec"
    if ($LASTEXITCODE -ne 0) { throw "PyInstaller build failed" }

    $ExePath = Join-Path $BundleDir "AI-Passport-Studio.exe"
    Copy-Item -LiteralPath (Join-Path $WorkDir "StudioUpdater.exe") -Destination (Join-Path $BundleDir "_internal")
    if (-not (Test-Path $ExePath)) { throw "Missing built executable: $ExePath" }

    # Smoke-test frozen Studio startup and frozen esptool dispatch.
    $HeadlessOut = (& $ExePath --headless-check | Out-String)
    if ($LASTEXITCODE -ne 0 -or $HeadlessOut -notmatch "HEADLESS_STUDIO_CHECK: PASS") {
        throw "Frozen headless check failed (exit=$LASTEXITCODE): $HeadlessOut"
    }
    $EsptoolOut = (& $ExePath --esptool version | Out-String)
    if ($LASTEXITCODE -ne 0) {
        throw "Frozen --esptool version failed (exit=$LASTEXITCODE): $EsptoolOut"
    }

    $ZipPath = Join-Path $DistDir "AI-Passport-Studio-win64-portable.zip"
    if (Test-Path $ZipPath) { Remove-Item -Force $ZipPath }
    Compress-Archive -Path $BundleDir -DestinationPath $ZipPath -CompressionLevel Optimal

    $Sha = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
    @{ version = $Version; size = (Get-Item $ZipPath).Length; sha256 = $Sha } | ConvertTo-Json | Set-Content -Path (Join-Path $DistDir "studio-win64.json") -Encoding ascii
    Set-Content -Path "$ZipPath.sha256" -Value "$Sha  AI-Passport-Studio-win64-portable.zip" -Encoding ascii
    Write-Output "Portable bundle: $ZipPath ($Sha)"
}
finally {
    Pop-Location
}
