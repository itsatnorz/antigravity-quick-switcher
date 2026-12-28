# Antigravity Quick Switcher - Automated Windows 11 GUI / DPI / CLI / VSIX Verification Suite
# Runs automatically in GitHub Actions (windows-latest) and locally on Windows 11.
# Usage:
#   powershell -ExecutionPolicy Bypass -File scripts/verify_windows_ui.ps1 -BuildDir build -RequireAllArtifacts
#   powershell -ExecutionPolicy Bypass -File .\verify_windows_ui.ps1 -BuildDir . -InteractiveChecklist

param(
    [string]$BuildDir = "build",
    [string]$ExpectedVersion = "",
    [switch]$RequireAllArtifacts,
    [switch]$TestSilentInstaller,
    [switch]$InteractiveChecklist
)

if ([string]::IsNullOrWhiteSpace($ExpectedVersion)) {
    $setupCandidate = Get-ChildItem -Path $BuildDir -Filter "AntigravityQuickSwitcher-*-Setup.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($setupCandidate -and $setupCandidate.Name -match '^AntigravityQuickSwitcher-([0-9]+\.[0-9]+\.[0-9]+)-Setup\.exe$') {
        $ExpectedVersion = $matches[1]
    } else {
        if (Test-Path "VERSION") { $ExpectedVersion = (Get-Content "VERSION" -Raw).Trim() } else { $ExpectedVersion = "1.0.0" }
    }
}

$ErrorActionPreference = "Stop"
$passed = 0
$failed = 0

function Assert-Check {
    param([string]$Name, [bool]$Condition, [string]$Detail = "")
    if ($Condition) {
        Write-Host "[PASS] $Name" -ForegroundColor Green
        if ($Detail) { Write-Host "       $Detail" -ForegroundColor DarkGray }
        $script:passed++
    } else {
        Write-Host "[FAIL] $Name" -ForegroundColor Red
        if ($Detail) { Write-Host "       $Detail" -ForegroundColor Yellow }
        $script:failed++
    }
}

Write-Host "=================================================================" -ForegroundColor Cyan
Write-Host " Antigravity Quick Switcher v$ExpectedVersion - Windows Verification" -ForegroundColor Cyan
Write-Host "=================================================================" -ForegroundColor Cyan

$exePath = Join-Path $BuildDir "AntigravityQuickSwitcher.exe"
$setupPath = Join-Path $BuildDir "AntigravityQuickSwitcher-$ExpectedVersion-Setup.exe"
$vsixPath = Join-Path $BuildDir "AntigravityQuickSwitcher-Companion-$ExpectedVersion.vsix"
$sumsPath = Join-Path $BuildDir "SHA256SUMS.txt"

Assert-Check "Portable EXE exists" (Test-Path $exePath) $exePath

if (-not (Test-Path $exePath)) {
    Write-Host "Cannot continue without $exePath" -ForegroundColor Red
    exit 1
}

if ($RequireAllArtifacts -or (Test-Path $setupPath)) {
    Assert-Check "Setup EXE exists" (Test-Path $setupPath) $setupPath
} else {
    Write-Host "[SKIP] Setup EXE not present in portable folder ($setupPath)" -ForegroundColor DarkGray
}

if ($RequireAllArtifacts -or (Test-Path $vsixPath)) {
    Assert-Check "Companion VSIX exists" (Test-Path $vsixPath) $vsixPath
} else {
    Write-Host "[SKIP] Companion VSIX not present in portable folder ($vsixPath)" -ForegroundColor DarkGray
}

# 1. Verify SHA-256 checksums for artifacts present in $BuildDir
if (Test-Path $sumsPath) {
    $lines = Get-Content $sumsPath | Where-Object { $_.Trim() -ne "" }
    $allHashesOk = $true
    $checkedCount = 0
    foreach ($line in $lines) {
        if ($line -match '^([a-fA-F0-9]{64})\s+(.+)$') {
            $expectedHash = $matches[1].ToLower()
            $fileName = $matches[2].Trim()
            $target = Join-Path $BuildDir $fileName
            if (Test-Path $target) {
                $checkedCount++
                $actualHash = (Get-FileHash -Path $target -Algorithm SHA256).Hash.ToLower()
                if ($actualHash -ne $expectedHash) {
                    $allHashesOk = $false
                    Write-Host "  Hash mismatch for ${fileName}: expected $expectedHash, got $actualHash" -ForegroundColor Red
                }
            } elseif ($RequireAllArtifacts) {
                $allHashesOk = $false
                Write-Host "  Missing file listed in SHA256SUMS.txt: $fileName" -ForegroundColor Red
            }
        }
    }
    Assert-Check "SHA256SUMS.txt matches present release artifacts" ($allHashesOk -and $checkedCount -gt 0) "$checkedCount artifact(s) verified"
} elseif ($RequireAllArtifacts) {
    Assert-Check "SHA256SUMS.txt exists" $false "Missing required SHA256SUMS.txt in $BuildDir"
} else {
    Write-Host "[INFO] SHA256SUMS.txt not found in $BuildDir (skipping hash check)" -ForegroundColor Yellow
}

# 2. Verify embedded Per-Monitor V2 DPI manifest inside PE binary
$rawBytes = [System.IO.File]::ReadAllBytes((Resolve-Path $exePath))
$asciiText = [System.Text.Encoding]::ASCII.GetString($rawBytes)
Assert-Check "PE binary embeds PerMonitorV2 DPI awareness manifest" ($asciiText.Contains("PerMonitorV2")) "Checked embedded RT_MANIFEST"

# 3. Verify VSIX archive structure (when present or required)
if ($RequireAllArtifacts -or (Test-Path $vsixPath)) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $vsixEntries = @()
    if (Test-Path $vsixPath) {
        $zip = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $vsixPath))
        try {
            $vsixEntries = $zip.Entries | ForEach-Object { $_.FullName }
        } finally {
            $zip.Dispose()
        }
    }
    $vsixOk = ($vsixEntries -contains "extension.vsixmanifest") -and
              ($vsixEntries -contains "extension/package.json") -and
              ($vsixEntries -contains "extension/extension.js")
    Assert-Check "VSIX archive contains valid manifest, package.json, extension.js" $vsixOk ($vsixEntries -join ", ")
}

# 4. Run CLI read-only tests inside an isolated temporary APPDATA sandbox
$win32TypeDef = @'
using System;
using System.Runtime.InteropServices;
public static class AqsWin32Check {
    [DllImport("user32.dll")]
    public static extern int GetWindowLong(IntPtr hWnd, int nIndex);
    [DllImport("user32.dll")]
    public static extern uint GetDpiForWindow(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool IsWindowVisible(IntPtr hWnd);
    public const int GWL_STYLE = -16;
    public const int WS_THICKFRAME = 0x00040000;
    public const int WS_MAXIMIZEBOX = 0x00010000;
}
'@

function Invoke-AqsCli {
    param(
        [string]$FilePath,
        [string[]]$Arguments
    )
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = (Resolve-Path $FilePath).Path
    $psi.Arguments = ($Arguments -join " ")
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    $psi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
    if ($env:AQS_STORAGE_DIR) {
        $psi.Environment["AQS_STORAGE_DIR"] = $env:AQS_STORAGE_DIR
    }
    $p = New-Object System.Diagnostics.Process
    $p.StartInfo = $psi
    $null = $p.Start()
    $stdoutTask = $p.StandardOutput.ReadToEndAsync()
    $stderrTask = $p.StandardError.ReadToEndAsync()
    $exited = $p.WaitForExit(15000)
    if (-not $exited) {
        try { $p.Kill() } catch {}
    }
    $stdout = $stdoutTask.GetAwaiter().GetResult()
    $stderr = $stderrTask.GetAwaiter().GetResult()
    $code = if ($exited) { $p.ExitCode } else { -1 }
    $p.Dispose()
    return [pscustomobject]@{
        ExitCode = $code
        StdOut   = $stdout.Trim()
        StdErr   = $stderr.Trim()
        TimedOut = (-not $exited)
    }
}

$tempAppData = Join-Path ([System.IO.Path]::GetTempPath()) ("aqs_smoke_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $tempAppData -Force | Out-Null
$origStorageDir = $env:AQS_STORAGE_DIR
$env:AQS_STORAGE_DIR = $tempAppData

try {
    $verRes = Invoke-AqsCli -FilePath $exePath -Arguments @("--version")
    Assert-Check "CLI --version reports $ExpectedVersion" (($verRes.ExitCode -eq 0) -and ($verRes.StdOut -like "*$ExpectedVersion*")) "Exit=$($verRes.ExitCode) Out='$($verRes.StdOut)' Err='$($verRes.StdErr)'"

    $helpRes = Invoke-AqsCli -FilePath $exePath -Arguments @("--help")
    Assert-Check "CLI --help lists --usage and --status" (($helpRes.ExitCode -eq 0) -and ($helpRes.StdOut -like "*--usage*") -and ($helpRes.StdOut -like "*--status*")) "Exit=$($helpRes.ExitCode)"

    $earlyFiles = @(Get-ChildItem -Path $tempAppData -Force -ErrorAction SilentlyContinue)
    Assert-Check "CLI --version/--help create zero files in AQS_STORAGE_DIR" ($earlyFiles.Count -eq 0) "Found $($earlyFiles.Count) item(s)"

    $statusRes = Invoke-AqsCli -FilePath $exePath -Arguments @("--status")
    Assert-Check "CLI --status executes cleanly and reports IDE & Saved Accounts" (($statusRes.ExitCode -eq 0) -and ($statusRes.StdOut -like "*IDE:*") -and ($statusRes.StdOut -like "*Saved Accounts:*")) $statusRes.StdOut

    $jsonRes = Invoke-AqsCli -FilePath $exePath -Arguments @("--usage", "--json")
    $jsonValid = $false
    if ($jsonRes.ExitCode -eq 0 -and -not [string]::IsNullOrWhiteSpace($jsonRes.StdOut)) {
        try {
            $parsed = $jsonRes.StdOut | ConvertFrom-Json
            $jsonValid = ($null -ne $parsed.accounts)
        } catch {
            $jsonValid = $false
        }
    }
    Assert-Check "CLI --usage --json returns valid JSON with accounts array" $jsonValid "Exit=$($jsonRes.ExitCode)"

    # 5. Live Win32 GUI Smoke Test (Launch -> Verify Window Style & Resizability -> IPC -> Graceful Close)
    if (-not ([System.Management.Automation.PSTypeName]'AqsWin32Check').Type) {
        Add-Type -TypeDefinition $win32TypeDef
    }

    $proc = Start-Process -FilePath (Resolve-Path $exePath).Path -PassThru
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 60; $i++) {
        Start-Sleep -Milliseconds 200
        $proc.Refresh()
        if ($proc.HasExited) { break }
        if ($proc.MainWindowHandle -ne [IntPtr]::Zero) {
            $hwnd = $proc.MainWindowHandle
            break
        }
    }

    Assert-Check "Win32 GUI launches cleanly and creates main window" ((-not $proc.HasExited) -and ($hwnd -ne [IntPtr]::Zero)) "PID=$($proc.Id), Title='$($proc.MainWindowTitle)'"

    if ($hwnd -ne [IntPtr]::Zero) {
        $style = [AqsWin32Check]::GetWindowLong($hwnd, [AqsWin32Check]::GWL_STYLE)
        $isResizable = (($style -band [AqsWin32Check]::WS_THICKFRAME) -ne 0) -and (($style -band [AqsWin32Check]::WS_MAXIMIZEBOX) -ne 0)
        Assert-Check "Main window has WS_THICKFRAME | WS_MAXIMIZEBOX (resizable)" $isResizable ("Style=0x{0:X8}" -f $style)

        $winDpi = [AqsWin32Check]::GetDpiForWindow($hwnd)
        Assert-Check "Main window reports valid Windows DPI" ($winDpi -ge 96) "Window DPI=$winDpi"

        # Single-instance IPC check: launching with --focus-account should forward WM_COPYDATA and exit cleanly
        $ipcProc = Start-Process -FilePath (Resolve-Path $exePath).Path -ArgumentList "--focus-account acc_smoke_test" -PassThru
        $ipcExited = $ipcProc.WaitForExit(5000)
        Assert-Check "Single-instance --focus-account IPC exits cleanly without duplicate window" ($ipcExited -and $ipcProc.ExitCode -eq 0) "ExitCode=$($ipcProc.ExitCode)"

        # Graceful close
        $null = $proc.CloseMainWindow()
        $closed = $proc.WaitForExit(5000)
        if (-not $closed) {
            $proc.Kill()
            $null = $proc.WaitForExit(3000)
        }
        Assert-Check "Main window closes gracefully on WM_CLOSE" $closed
    }
} finally {
    if ($null -eq $origStorageDir) { Remove-Item Env:AQS_STORAGE_DIR -ErrorAction SilentlyContinue } else { $env:AQS_STORAGE_DIR = $origStorageDir }
    Remove-Item -Path $tempAppData -Recurse -Force -ErrorAction SilentlyContinue
}

if ($InteractiveChecklist) {
    Write-Host ""
    Write-Host "--- Manual Visual DPI & RTL Checklist (100% / 125% / 150%) ---" -ForegroundColor Cyan
    Write-Host "1. Open AntigravityQuickSwitcher.exe -> Toggle Dark Blue & Light Orange themes."
    Write-Host "2. Resize main window to minimum and maximized sizes; confirm zero clipped text."
    Write-Host "3. Open Usage HUD -> Click custom Plan Pills (Auto/Free/Pro/Shared Pro/Ultra)."
    Write-Host "4. Open Settings -> Cycle Auto-Sync interval (Off / 1m / 3m / 5m) and Save."
    Write-Host "5. Switch between FA (RTL) and EN (LTR); check Checkpoints & Pre-Switch dialogs."
}

# 6. Silent NSIS Install -> Verify -> Uninstall Test (when -TestSilentInstaller is enabled)
if ($TestSilentInstaller -and (Test-Path $setupPath)) {
    $nsisDir = Join-Path ([System.IO.Path]::GetTempPath()) ("aqs_nsis_test_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
    try {
        $setupFull = (Resolve-Path $setupPath).Path
        # Pass /D= unquoted as the final argument (NSIS requirement even when path contains spaces)
        $instProc = Start-Process -FilePath $setupFull -ArgumentList "/S /D=$nsisDir" -PassThru
        $instDone = $instProc.WaitForExit(60000)
        if (-not $instDone) {
            try { $instProc.Kill() } catch {}
            $null = $instProc.WaitForExit(5000)
        }
        Assert-Check "NSIS silent install exits with code 0" ($instDone -and $instProc.ExitCode -eq 0) "TimedOut=$(-not $instDone), ExitCode=$(if ($instDone) { $instProc.ExitCode } else { 'N/A' }), Dir=$nsisDir"
        $instExe = Join-Path $nsisDir "AntigravityQuickSwitcher.exe"
        $uninstExe = Join-Path $nsisDir "Uninstall.exe"
        Assert-Check "NSIS silent install creates main EXE and Uninstall.exe" ((Test-Path $instExe) -and (Test-Path $uninstExe)) $instExe
        if (Test-Path $uninstExe) {
            # Pass _?= unquoted as the final argument so Uninstall.exe runs synchronously in place
            $unProc = Start-Process -FilePath $uninstExe -ArgumentList "/S _?=$nsisDir" -PassThru
            $unDone = $unProc.WaitForExit(60000)
            if (-not $unDone) {
                try { $unProc.Kill() } catch {}
                $null = $unProc.WaitForExit(5000)
            }
            Assert-Check "NSIS silent uninstall exits with code 0" ($unDone -and $unProc.ExitCode -eq 0) "TimedOut=$(-not $unDone), ExitCode=$(if ($unDone) { $unProc.ExitCode } else { 'N/A' })"
            Start-Sleep -Milliseconds 500
            Assert-Check "NSIS silent uninstall removes main EXE" (-not (Test-Path $instExe)) $instExe
        }
    } finally {
        Remove-Item -Path $nsisDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Write-Host ""
Write-Host "=================================================================" -ForegroundColor Cyan
Write-Host " Verification Summary: $passed PASSED, $failed FAILED" -ForegroundColor $(if ($failed -eq 0) { "Green" } else { "Red" })
Write-Host "=================================================================" -ForegroundColor Cyan

if ($failed -gt 0) { exit 1 }
exit 0
