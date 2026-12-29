# English Extended Brainfuck (engbf) Windows Uninstaller
$ErrorActionPreference = "Stop"

$InstallDir = Join-Path $env:LOCALAPPDATA "engbf"
$VsExtDst   = Join-Path $env:USERPROFILE ".vscode\extensions\engbf-lang"

Write-Host "=== Uninstalling engbf ===" -ForegroundColor Cyan

# 1. Remove install directory
if (Test-Path $InstallDir) {
    Remove-Item -Path $InstallDir -Recurse -Force
    Write-Host "[OK] Removed $InstallDir" -ForegroundColor Green
} else {
    Write-Host "[INFO] $InstallDir does not exist." -ForegroundColor Yellow
}

# 2. Remove from User PATH
$UserPath = [Environment]::GetEnvironmentVariable("Path", "User")
if ($UserPath) {
    $Entries = $UserPath -split ";" | Where-Object { $_ -ne "" -and ($_.TrimEnd("\") -ine $InstallDir.TrimEnd("\")) }
    [Environment]::SetEnvironmentVariable("Path", ($Entries -join ";"), "User")
    Write-Host "[OK] Removed $InstallDir from User PATH" -ForegroundColor Green
}

# 3. Remove VS Code extension folder
if (Test-Path $VsExtDst) {
    Remove-Item -Path $VsExtDst -Recurse -Force
    Write-Host "[OK] Removed VS Code extension at $VsExtDst" -ForegroundColor Green
} else {
    Write-Host "[INFO] VS Code extension folder does not exist." -ForegroundColor Yellow
}

Write-Host ""
Write-Host "engbf 제거가 완료되었습니다." -ForegroundColor Cyan
