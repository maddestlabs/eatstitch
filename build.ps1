<#
.SYNOPSIS
    Automated native desktop WebGPU build script for Eatstitch.
#>

[CmdletBinding()]
param (
    [switch]$Clean,
    [ValidateSet("Release", "Debug", "RelWithDebInfo")]
    [string]$Config = "Release",
    [switch]$NoLaunch,
    [switch]$NoRun
)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$buildTimer = [System.Diagnostics.Stopwatch]::StartNew()

Write-Host "==========================================================================================" -ForegroundColor Cyan
Write-Host "  Eatstitch -- Native Desktop (WebGPU) Build Script" -ForegroundColor Cyan
Write-Host "==========================================================================================" -ForegroundColor Cyan

if ($Clean -and (Test-Path "build")) {
    Write-Host "[Eatstitch] Cleaning build directory..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force "build"
}

$runningApp = Get-Process -Name "eatstitch" -ErrorAction SilentlyContinue
if ($runningApp) {
    Write-Host "[Eatstitch] Stopping running eatstitch instance to allow binary overwrite..." -ForegroundColor Yellow
    $runningApp | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 250
}

cmake -B build -S .
if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed." }

cmake --build build --config $Config --target eatstitch --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed." }

$exeDir = Join-Path $PSScriptRoot "build\$Config"
if (-not (Test-Path (Join-Path $exeDir "eatstitch.exe"))) {
    $exeDir = Join-Path $PSScriptRoot "build"
}
$exePath = Join-Path $exeDir "eatstitch.exe"

$buildTimer.Stop()
$elapsed = $buildTimer.Elapsed
$formattedTime = "{0:D2}m {1:D2}.{2:D3}s" -f $elapsed.Minutes, $elapsed.Seconds, $elapsed.Milliseconds
$totalSec = [Math]::Round($elapsed.TotalSeconds, 2)

function Format-FileSize {
    param ([long]$Bytes)
    if ($Bytes -ge 1MB) {
        return "{0:N2} MB ({1:N1} KB)" -f ($Bytes / 1MB), ($Bytes / 1KB)
    }
    return "{0:N1} KB ({1:N0} bytes)" -f ($Bytes / 1KB), $Bytes
}

Write-Host ("[Eatstitch] Built successfully in {0} ({1}s): {2}" -f $formattedTime, $totalSec, $exePath) -ForegroundColor Green

Write-Host "`n[Eatstitch] Runtime & Needed Files ($exeDir):" -ForegroundColor Cyan
$runtimeFiles = @()
if (Test-Path $exePath) {
    $runtimeFiles += Get-Item $exePath
}
$dllFiles = Get-ChildItem -Path $exeDir -Filter "*.dll" -File -ErrorAction SilentlyContinue | Sort-Object Name
if ($dllFiles) {
    $runtimeFiles += $dllFiles
}
[long]$totalBytes = 0
foreach ($f in $runtimeFiles) {
    $totalBytes += $f.Length
    Write-Host ("    {0,-24} {1}" -f $f.Name, (Format-FileSize $f.Length)) -ForegroundColor White
}
if ($runtimeFiles.Count -gt 0) {
    Write-Host ("    {0,-24} {1}" -f ("-" * 22), ("-" * 26)) -ForegroundColor DarkGray
    Write-Host ("    {0,-24} {1:N2} MB ({2:N1} KB / {3:N0} bytes)" -f "Total Runtime Size:", ($totalBytes / 1MB), ($totalBytes / 1KB), $totalBytes) -ForegroundColor Cyan
}

if ($NoRun -or $NoLaunch) {
    Write-Host "`n[Eatstitch] -NoRun / -NoLaunch specified; skipping execution." -ForegroundColor Gray
    exit 0
}

Write-Host ("`n[Eatstitch] Launching compiled application: {0}" -f $exePath) -ForegroundColor Green
Start-Process -FilePath $exePath -WorkingDirectory $exeDir
