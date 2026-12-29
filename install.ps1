# English Extended Brainfuck (engbf) Windows Installer
$ErrorActionPreference = "Stop"

$InstallDir = Join-Path $env:LOCALAPPDATA "engbf"
$ExeTarget  = Join-Path $InstallDir "engbf.exe"
$LocalExe   = Join-Path $PSScriptRoot "engbf.exe"
$SrcFile    = Join-Path $PSScriptRoot "src\engbf.c"
$VsExtSrc   = Join-Path $PSScriptRoot "vscode-engbf"
$VsExtDst   = Join-Path $env:USERPROFILE ".vscode\extensions\engbf-lang"

Write-Host "=== Installing engbf ===" -ForegroundColor Cyan

# 1. Create install directory
if (-not (Test-Path $InstallDir)) {
    New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
}

# 2. Copy engbf.exe (or build with gcc if missing)
if (Test-Path $LocalExe) {
    Copy-Item -Path $LocalExe -Destination $ExeTarget -Force
    Write-Host "[OK] Copied engbf.exe to $ExeTarget" -ForegroundColor Green
} else {
    $gcc = Get-Command gcc -ErrorAction SilentlyContinue
    if (-not $gcc) {
        Write-Error "engbf.exe not found and 'gcc' is not installed. Please install MinGW-w64/MSYS2 or download engbf.exe."
        exit 1
    }
    Write-Host "[INFO] engbf.exe not found. Building from src\engbf.c with gcc..." -ForegroundColor Yellow
    & gcc -std=c11 -O2 -Wall -Wextra $SrcFile -o $ExeTarget
    if ($LASTEXITCODE -ne 0) {
        Write-Error "Failed to build engbf.exe"
        exit 1
    }
    Write-Host "[OK] Built and installed $ExeTarget" -ForegroundColor Green
}

# 3. Add install directory to User PATH without duplicates
$UserPath = [Environment]::GetEnvironmentVariable("Path", "User")
if (-not $UserPath) {
    $UserPath = ""
}
$PathEntries = $UserPath -split ";" | Where-Object { $_ -ne "" }
$AlreadyInPath = $false
foreach ($entry in $PathEntries) {
    if ($entry.TrimEnd("\") -ieq $InstallDir.TrimEnd("\")) {
        $AlreadyInPath = $true
        break
    }
}

if (-not $AlreadyInPath) {
    $NewEntries = @($PathEntries) + $InstallDir
    [Environment]::SetEnvironmentVariable("Path", ($NewEntries -join ";"), "User")
    Write-Host "[OK] Added $InstallDir to User PATH" -ForegroundColor Green
} else {
    Write-Host "[OK] $InstallDir is already in User PATH" -ForegroundColor Green
}

# 4. Install VS Code syntax highlighting extension
if (Test-Path $VsExtSrc) {
    $ExtParent = Split-Path $VsExtDst -Parent
    if (-not (Test-Path $ExtParent)) {
        New-Item -ItemType Directory -Path $ExtParent -Force | Out-Null
    }
    if (Test-Path $VsExtDst) {
        Remove-Item -Path $VsExtDst -Recurse -Force
    }
    Copy-Item -Path $VsExtSrc -Destination $VsExtDst -Recurse -Force
    Write-Host "[OK] Installed VS Code extension to $VsExtDst" -ForegroundColor Green
} else {
    Write-Host "[WARN] vscode-engbf folder not found; skipping VS Code extension install." -ForegroundColor Yellow
}

Write-Host ""
Write-Host "설치가 완료되었습니다!" -ForegroundColor Cyan
Write-Host "새 PowerShell 또는 VS Code 터미널을 열고 engbf --version을 실행하세요." -ForegroundColor White
