# Antigravity Quick Switcher - IDE Status Bar Companion Installer (v1.0.0)
$ErrorActionPreference = 'Stop'
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$vsixObj = Get-ChildItem -Path $scriptDir -Filter 'AntigravityQuickSwitcher-Companion-*.vsix' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $vsixObj) {
    Write-Host "ERROR: No AntigravityQuickSwitcher-Companion-*.vsix found in $scriptDir" -ForegroundColor Red
    exit 1
}
$vsix = $vsixObj.FullName
$candidates = @(
    (Join-Path $env:LOCALAPPDATA 'Programs\Antigravity IDE\bin\antigravity-ide.cmd'),
    (Join-Path $env:LOCALAPPDATA 'Programs\Antigravity IDE\bin\antigravity.cmd')
)
foreach ($cmd in $candidates) {
    if (Test-Path $cmd) {
        Write-Host "Installing $($vsixObj.Name) via $cmd ..." -ForegroundColor Cyan
        & $cmd --install-extension $vsix --force
        if ($LASTEXITCODE -ne 0) {
            Write-Host "ERROR: Extension install exited with code $LASTEXITCODE." -ForegroundColor Red
            exit $LASTEXITCODE
        }
        Write-Host "Done! Restart Antigravity IDE if needed." -ForegroundColor Green
        exit 0
    }
}
Write-Host "Antigravity IDE CLI not found. Install manually via Ctrl+Shift+P -> Extensions: Install from VSIX -> $($vsixObj.Name)" -ForegroundColor Yellow
