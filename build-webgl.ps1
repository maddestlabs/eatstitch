<#
.SYNOPSIS
    Automated WebAssembly & WebGL2 standalone build script for Eatstitch (Safari 15.2+ / iPadOS).
#>

[CmdletBinding()]
param (
    [switch]$Clean,
    [switch]$NoServe,
    [switch]$NoLaunch,
    [switch]$NoRun,
    [int]$Port = 8081
)

$ErrorActionPreference = "Stop"

$rootDir = $PSScriptRoot
if (-not $rootDir) { $rootDir = Get-Location }
Set-Location $rootDir

function Format-FileSize {
    param ([long]$Bytes)
    if ($Bytes -ge 1MB) {
        return "{0:N2} MB ({1:N1} KB)" -f ($Bytes / 1MB), ($Bytes / 1KB)
    }
    return "{0:N1} KB ({1:N0} bytes)" -f ($Bytes / 1KB), $Bytes
}

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  Eatstitch WebAssembly & WebGL2 Build Pipeline (iPadOS)    " -ForegroundColor Cyan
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

# Step 2: Configure & Build Isolated WebGL2 Target
$buildDir = Join-Path $rootDir "build-webgl"

if ($Clean -and (Test-Path $buildDir)) {
    Write-Host "`n[*] Cleaning previous WebGL2 build directory ('$buildDir')..." -ForegroundColor Yellow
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

Write-Host "`n[*] STEP 2: Configuring CMake (web-webgl) with Emscripten..." -ForegroundColor Yellow
$buildNinjaPath = Join-Path $buildDir "build.ninja"
if ($Clean -or -not (Test-Path $buildNinjaPath)) {
    Remove-Item -Path (Join-Path $buildDir ".ninja_log*") -Force -ErrorAction SilentlyContinue
    emcmake cmake -S web-webgl -B build-webgl -G Ninja -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) {
        Write-Error "CMake configuration failed."
        exit $LASTEXITCODE
    }
} else {
    Write-Host "    Existing build-webgl/build.ninja found; skipping reconfigure (use -Clean to force)." -ForegroundColor Gray
}

Write-Host "`n[*] STEP 3: Compiling eatstitch_webgl (WebGL2 + WASM)..." -ForegroundColor Yellow
$buildStopwatch = [System.Diagnostics.Stopwatch]::StartNew()
cmake --build build-webgl --target eatstitch_webgl --config Release
if ($LASTEXITCODE -ne 0) {
    Write-Error "Compilation failed."
    exit $LASTEXITCODE
}
$buildStopwatch.Stop()
$elapsed = $buildStopwatch.Elapsed
$formattedTime = "{0:D2}m {1:D2}.{2:D3}s" -f $elapsed.Minutes, $elapsed.Seconds, $elapsed.Milliseconds
$elapsedSec = [Math]::Round($elapsed.TotalSeconds, 2)

Write-Host ("`n[+] WebGL2 build successful in {0} ({1}s)!" -f $formattedTime, $elapsedSec) -ForegroundColor Green

Write-Host "`n[Eatstitch] Runtime & Needed Files ($buildDir):" -ForegroundColor Cyan
[long]$totalBytes = 0
foreach ($rf in @("index.html", "eatstitch.js", "eatstitch.wasm")) {
    $rfPath = Join-Path $buildDir $rf
    if (Test-Path $rfPath) {
        $rfItem = Get-Item $rfPath
        $totalBytes += $rfItem.Length
        Write-Host ("    {0,-24} {1}" -f $rf, (Format-FileSize $rfItem.Length)) -ForegroundColor White
    }
}
Write-Host ("    {0,-24} {1}" -f ("-" * 22), ("-" * 26)) -ForegroundColor DarkGray
Write-Host ("    {0,-24} {1:N2} MB ({2:N1} KB / {3:N0} bytes)" -f "Total Runtime Size:", ($totalBytes / 1MB), ($totalBytes / 1KB), $totalBytes) -ForegroundColor Cyan

if ($NoServe -or $NoRun) {
    Write-Host "`n[Eatstitch] -NoServe / -NoRun specified; skipping local dev server." -ForegroundColor Gray
    exit 0
}

$url = "http://localhost:$Port"
Write-Host "`n[*] Serving build-webgl on $url (Press Ctrl+C to stop)..." -ForegroundColor Cyan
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
