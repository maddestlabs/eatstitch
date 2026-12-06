<#
.SYNOPSIS
    Deploys the compiled Eatstitch standalone WebGL2 build (build-webgl/) to the
    Raspberry Pi Zero bridge so iPad Safari can load Eatstitch and upload .pes
    files on the exact same origin (http://eatstitch-pi.local).

.EXAMPLE
    .\pi-bridge\deploy-web.ps1 -PiHost eatstitch-pi.local -PiUser pi
#>
param(
    [string]$PiHost = "eatstitch-pi.local",
    [string]$PiUser = "pi",
    [string]$BuildDir = (Join-Path (Split-Path $PSScriptRoot -Parent) "build-webgl")
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $BuildDir)) {
    Write-Error "WebGL2 build directory not found at '$BuildDir'. Run .\build-webgl.ps1 first."
}

$target = "${PiUser}@${PiHost}"
Write-Host "Deploying '$BuildDir' -> ${target}:/var/lib/eatstitch-bridge/web ..."

ssh $target "mkdir -p ~/eatstitch-web-staging"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

scp -r (Join-Path $BuildDir "*") "${target}:~/eatstitch-web-staging/"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

ssh $target "sudo rm -rf /var/lib/eatstitch-bridge/web/* && sudo cp -r ~/eatstitch-web-staging/* /var/lib/eatstitch-bridge/web/ && rm -rf ~/eatstitch-web-staging"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Done! Open http://${PiHost} on your iPad."
