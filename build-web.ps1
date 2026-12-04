<#
.SYNOPSIS
    Automated WebAssembly & WebGPU build script for Eatstitch.
#>

[CmdletBinding()]
param (
    [switch]$Clean,
    [switch]$NoServe,
    [switch]$NoLaunch,
    [switch]$NoRun,
    [switch]$SkipWebGL,
    [int]$Port = 8080
)

$ErrorActionPreference = "Stop"

$rootDir = $PSScriptRoot
if (-not $rootDir) { $rootDir = Get-Location }
Set-Location $rootDir

$buildTimer = [System.Diagnostics.Stopwatch]::StartNew()

function Format-FileSize {
    param ([long]$Bytes)
    if ($Bytes -ge 1MB) {
        return "{0:N2} MB ({1:N1} KB)" -f ($Bytes / 1MB), ($Bytes / 1KB)
    }
    return "{0:N1} KB ({1:N0} bytes)" -f ($Bytes / 1KB), $Bytes
}

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  Eatstitch WebAssembly & WebGPU Build Pipeline             " -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan

# Step 1: Verify / Activate Emscripten SDK
Write-Host "`n[*] STEP 1: Verifying Emscripten SDK environment..." -ForegroundColor Yellow

if (-not (Get-Command "emcc" -ErrorAction SilentlyContinue)) {
    $candidateEmsdk = @(
        (Join-Path $rootDir "emsdk"),
        "c:\git\eatsbits\emsdk",
        "$env:USERPROFILE\emsdk",
        "C:\emsdk"
    )
    foreach ($cand in $candidateEmsdk) {
        $envScript = Join-Path $cand "emsdk_env.ps1"
        if (Test-Path $envScript) {
            Write-Host "    Found EMSDK at '$cand'. Activating..." -ForegroundColor Gray
            & $envScript | Out-Null
            break
        }
    }
}

if (-not (Get-Command "emcc" -ErrorAction SilentlyContinue)) {
    Write-Error "Emscripten SDK (emcc/emcmake) not found in PATH or standard directories."
    exit 1
}

$emccVer = (emcc --version)[0]
Write-Host "    Found Emscripten: $emccVer" -ForegroundColor Green

$buildDir = Join-Path $rootDir "build-web"
if ($Clean -and (Test-Path $buildDir)) {
    Write-Host "`n[*] Cleaning previous web build directory ('$buildDir')..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force $buildDir
}
if (-not (Test-Path $buildDir)) {
    New-Item -ItemType Directory -Path $buildDir | Out-Null
}

try {
    $ninjaDir = python -c "import ninja; print(ninja.BIN_DIR)" 2>$null
    if ($ninjaDir -and (Test-Path $ninjaDir)) {
        $env:PATH = "$ninjaDir;$env:PATH"
    }
    $userBase = python -m site --user-base 2>$null
    if ($userBase) {
        $userScripts = Join-Path $userBase "Scripts"
        if (Test-Path $userScripts) {
            $env:PATH = "$userScripts;$env:PATH"
        }
    }
} catch {}

Write-Host "`n[*] STEP 2: Configuring CMake (WebGPU) with Emscripten..." -ForegroundColor Yellow
emcmake cmake -B build-web -S . -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) {
    Write-Error "CMake configuration failed."
    exit $LASTEXITCODE
}

Write-Host "`n[*] STEP 3: Compiling eatstitch_web (WebGPU + WASM)..." -ForegroundColor Yellow
cmake --build build-web --target eatstitch_web --config Release
if ($LASTEXITCODE -ne 0) {
    Write-Error "Compilation failed."
    exit $LASTEXITCODE
}

Write-Host "`n[+] WebGPU build successful!" -ForegroundColor Green

if (-not $SkipWebGL) {
    $webglScript = Join-Path $rootDir "build-webgl.ps1"
    if (Test-Path $webglScript) {
        Write-Host "`n[*] STEP 3b: Building & staging WebGL2 fallback (build-web/webgl/)..." -ForegroundColor Yellow
        & $webglScript -NoServe
        if ($LASTEXITCODE -eq 0) {
            $webglBuildDir = Join-Path $rootDir "build-webgl"
            $webglDestDir = Join-Path $buildDir "webgl"
            New-Item -ItemType Directory -Path $webglDestDir -Force | Out-Null
            foreach ($wf in @("index.html", "eatstitch.html", "eatstitch.js", "eatstitch.wasm", "eatstitch_ui.css", "eatstitch_ui.js")) {
                $srcWf = Join-Path $webglBuildDir $wf
                if (Test-Path $srcWf) {
                    Copy-Item -Path $srcWf -Destination (Join-Path $webglDestDir $wf) -Force
                }
            }
            Write-Host "    [+] Staged WebGL2 fallback at build-web/webgl/" -ForegroundColor Green
        }
    }
}

$buildTimer.Stop()
$elapsed = $buildTimer.Elapsed
$formattedTime = "{0:D2}m {1:D2}.{2:D3}s" -f $elapsed.Minutes, $elapsed.Seconds, $elapsed.Milliseconds
$totalSec = [Math]::Round($elapsed.TotalSeconds, 2)
Write-Host ("`n[Eatstitch] Web build completed in {0} ({1}s)." -f $formattedTime, $totalSec) -ForegroundColor Green

Write-Host "`n[Eatstitch] Runtime & Needed Files ($buildDir):" -ForegroundColor Cyan
[long]$webgpuBytes = 0
foreach ($rf in @("index.html", "eatstitch.js", "eatstitch.wasm")) {
    $rfPath = Join-Path $buildDir $rf
    if (Test-Path $rfPath) {
        $rfItem = Get-Item $rfPath
        $webgpuBytes += $rfItem.Length
        Write-Host ("    {0,-24} {1}" -f $rf, (Format-FileSize $rfItem.Length)) -ForegroundColor White
    }
}
Write-Host ("    {0,-24} {1}" -f ("-" * 22), ("-" * 26)) -ForegroundColor DarkGray
Write-Host ("    {0,-24} {1:N2} MB ({2:N1} KB / {3:N0} bytes)" -f "WebGPU Runtime Total:", ($webgpuBytes / 1MB), ($webgpuBytes / 1KB), $webgpuBytes) -ForegroundColor Cyan

$webglDestDir = Join-Path $buildDir "webgl"
[long]$webglBytes = 0
if (-not $SkipWebGL -and (Test-Path $webglDestDir)) {
    Write-Host "`n[Eatstitch] Staged WebGL2 Fallback Files ($webglDestDir):" -ForegroundColor Cyan
    foreach ($wf in @("index.html", "eatstitch.js", "eatstitch.wasm")) {
        $wfPath = Join-Path $webglDestDir $wf
        if (Test-Path $wfPath) {
            $wfItem = Get-Item $wfPath
            $webglBytes += $wfItem.Length
            Write-Host ("    {0,-24} {1}" -f "webgl/$wf", (Format-FileSize $wfItem.Length)) -ForegroundColor White
        }
    }
    Write-Host ("    {0,-24} {1}" -f ("-" * 22), ("-" * 26)) -ForegroundColor DarkGray
    Write-Host ("    {0,-24} {1:N2} MB ({2:N1} KB / {3:N0} bytes)" -f "WebGL2 Fallback Total:", ($webglBytes / 1MB), ($webglBytes / 1KB), $webglBytes) -ForegroundColor Cyan
    $combinedBytes = $webgpuBytes + $webglBytes
    Write-Host ("    {0,-24} {1:N2} MB ({2:N1} KB / {3:N0} bytes)" -f "Combined Deploy Total:", ($combinedBytes / 1MB), ($combinedBytes / 1KB), $combinedBytes) -ForegroundColor Cyan
}

if ($NoServe -or $NoRun) {
    Write-Host "`n[Eatstitch] -NoServe / -NoRun specified; skipping local dev server." -ForegroundColor Gray
    exit 0
}

$url = "http://localhost:$Port"
Write-Host "`n[*] Serving build-web on $url (Press Ctrl+C to stop)..." -ForegroundColor Cyan
$serverProc = Start-Process -FilePath "python" -ArgumentList @("-m", "http.server", "$Port", "--directory", "`"$buildDir`"") -NoNewWindow -PassThru
try {
    for ($i = 0; $i -lt 20; $i++) {
        if ($serverProc.HasExited) { break }
        try {
            $tcp = New-Object System.Net.Sockets.TcpClient
            $tcp.Connect("127.0.0.1", $Port)
            $tcp.Close()
            break
        } catch {
            Start-Sleep -Milliseconds 150
        }
    }
    if (-not $NoLaunch -and -not $serverProc.HasExited) {
        Write-Host "[Eatstitch] Opening browser at $url ..." -ForegroundColor Green
        Start-Process $url
    }
    if (-not $serverProc.HasExited) {
        Wait-Process -Id $serverProc.Id
    }
} finally {
    if ($serverProc -and -not $serverProc.HasExited) {
        Stop-Process -Id $serverProc.Id -Force -ErrorAction SilentlyContinue
    }
}
