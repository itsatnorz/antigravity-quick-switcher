<#
.SYNOPSIS
    Official one-line installer for Antigravity Quick Switcher (Windows 11 x64).
.DESCRIPTION
    Downloads the latest verified GitHub Release (Setup Installer or Portable EXE),
    validates its SHA-256 checksum against SHA256SUMS.txt (fail-closed), and launches it safely.
    Repository slug is synced from REPO_CONFIG.json via scripts/sync_repo_config.py.
.EXAMPLE
    irm https://raw.githubusercontent.com/itsatnorz/antigravity-quick-switcher/main/install.ps1 | iex
#>

[CmdletBinding()]
param(
    # Synced from REPO_CONFIG.json
    [string]$Repo = "itsatnorz/antigravity-quick-switcher",
    [switch]$Portable
)

$ErrorActionPreference = "Stop"

function Invoke-AqsInstall {
    param(
        [string]$TargetRepo,
        [bool]$UsePortable
    )

    Write-Host ""
    Write-Host "==========================================================" -ForegroundColor Cyan
    Write-Host "   Antigravity Quick Switcher - Official Installer" -ForegroundColor Cyan
    Write-Host "   Offline C++20 Win32 | SHA-256 Verified (Fail-Closed)" -ForegroundColor DarkCyan
    Write-Host "==========================================================" -ForegroundColor Cyan
    Write-Host ""

    if ($TargetRepo -like ("YOUR_GITHUB" + "_USER/*")) {
        Write-Warning "Repository placeholder detected ($TargetRepo). Update REPO_CONFIG.json and run scripts/sync_repo_config.py before publishing."
        return
    }

    if (-not [Environment]::Is64BitOperatingSystem) {
        Write-Error "Antigravity Quick Switcher requires 64-bit Windows 10/11 (x64)."
        return
    }

    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

    $apiUrl = "https://api.github.com/repos/$TargetRepo/releases/latest"
    Write-Host "[1/4] Checking latest release from github.com/$TargetRepo ..." -ForegroundColor Gray

    try {
        $headers = @{ "User-Agent" = "AntigravityQuickSwitcher-Installer" }
        $release = Invoke-RestMethod -Uri $apiUrl -Headers $headers
    } catch {
        $statusCode = $null
        if ($_.Exception.Response -and $_.Exception.Response.StatusCode) {
            $statusCode = [int]$_.Exception.Response.StatusCode
        }
        if ($statusCode -eq 403) {
            Write-Error "GitHub API rate limit reached (HTTP 403). Please wait a few minutes or download directly from https://github.com/$TargetRepo/releases/latest"
        } else {
            Write-Error "Failed to query GitHub Releases API ($apiUrl): $($_.Exception.Message)"
        }
        return
    }

    $tag = $release.tag_name
    Write-Host "      Latest version found: $tag" -ForegroundColor Green

    if ($UsePortable) {
        $targetAsset = $release.assets | Where-Object { $_.name -eq "AntigravityQuickSwitcher.exe" } | Select-Object -First 1
    } else {
        $targetAsset = $release.assets | Where-Object { $_.name -like "AntigravityQuickSwitcher-*-Setup.exe" } | Select-Object -First 1
    }

    $sumsAsset = $release.assets | Where-Object { $_.name -eq "SHA256SUMS.txt" } | Select-Object -First 1

    if (-not $targetAsset) {
        Write-Error "Could not find the Windows release asset in release $tag."
        return
    }

    if (-not $sumsAsset) {
        Write-Error "SHA256SUMS.txt is missing from release $tag. Aborting installation (fail-closed checksum policy)."
        return
    }

    $tempDir = Join-Path $env:TEMP ("AntigravityQuickSwitcher_" + [Guid]::NewGuid().ToString("N").Substring(0, 8))
    New-Item -ItemType Directory -Path $tempDir -Force | Out-Null

    try {
        $filePath = Join-Path $tempDir $targetAsset.name
        Write-Host "[2/4] Downloading $($targetAsset.name) ..." -ForegroundColor Gray
        Invoke-WebRequest -Uri $targetAsset.browser_download_url -OutFile $filePath -UseBasicParsing

        $sumsPath = Join-Path $tempDir "SHA256SUMS.txt"
        Write-Host "[3/4] Verifying SHA-256 checksum against SHA256SUMS.txt ..." -ForegroundColor Gray
        Invoke-WebRequest -Uri $sumsAsset.browser_download_url -OutFile $sumsPath -UseBasicParsing

        $actualHash = (Get-FileHash -Path $filePath -Algorithm SHA256).Hash.ToLowerInvariant()
        $expectedLine = Get-Content -Path $sumsPath | Where-Object { $_ -match ('\s+' + [regex]::Escape($targetAsset.name) + '$') } | Select-Object -First 1

        if (-not $expectedLine) {
            Write-Error "Checksum entry for $($targetAsset.name) not found in SHA256SUMS.txt. Aborting."
            return
        }

        $expectedHash = ($expectedLine -split '\s+')[0].Trim().ToLowerInvariant()
        if ($actualHash -ne $expectedHash) {
            Write-Error "SHA-256 mismatch! Expected: $expectedHash | Actual: $actualHash. Aborting."
            return
        }
        Write-Host "      SHA-256 verified OK ($($actualHash.Substring(0, 16))...)" -ForegroundColor Green

        if ($UsePortable) {
            $destDir = Join-Path $env:LOCALAPPDATA "AntigravityQuickSwitcher"
            New-Item -ItemType Directory -Path $destDir -Force | Out-Null
            $destExe = Join-Path $destDir "AntigravityQuickSwitcher.exe"
            Copy-Item -Path $filePath -Destination $destExe -Force
            Write-Host "[4/4] Portable binary saved to: $destExe" -ForegroundColor Green
            Write-Host "      Launching Antigravity Quick Switcher..." -ForegroundColor Cyan
            Start-Process -FilePath $destExe
        } else {
            Write-Host "[4/4] Launching Setup Installer..." -ForegroundColor Cyan
            $proc = Start-Process -FilePath $filePath -Wait -PassThru
            if ($proc.ExitCode -ne 0) {
                Write-Error "Setup Installer exited with code $($proc.ExitCode)."
                return
            }
            Write-Host "Done! Antigravity Quick Switcher ($tag) is installed." -ForegroundColor Green
        }
    } finally {
        Remove-Item -Path $tempDir -Recurse -Force -ErrorAction SilentlyContinue
    }

    $agyCmd = Get-Command agy -ErrorAction SilentlyContinue
    $agyLocal = Join-Path $env:LOCALAPPDATA "agy\bin\agy.exe"
    if (-not $agyCmd -and -not (Test-Path $agyLocal)) {
        Write-Host ""
        Write-Host "[Optional Tip] Google Antigravity CLI (agy) was not detected." -ForegroundColor Yellow
        Write-Host "Account switching & Usage copy/paste work immediately, or install agy for ~15s live auto-sync:" -ForegroundColor Yellow
        Write-Host "  irm https://antigravity.google/cli/install.ps1 | iex" -ForegroundColor White
        Write-Host ""
    }
}

Invoke-AqsInstall -TargetRepo $Repo -UsePortable:$Portable
