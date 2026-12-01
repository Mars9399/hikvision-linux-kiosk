#Requires -Version 5.1
<#
.SYNOPSIS
  Clone hikvision-linux-kiosk under D:\Work and prepare local diagnosis.

.DESCRIPTION
  Run this ON Mars-Laptop (Windows), not in the cloud agent.
  Example:
    irm https://raw.githubusercontent.com/Mars9399/hikvision-linux-kiosk/cursor/diagnose-reboot-175-d8e5/scripts/bootstrap-mars-laptop.ps1 | iex
  or after a partial clone:
    powershell -ExecutionPolicy Bypass -File .\scripts\bootstrap-mars-laptop.ps1
#>

$ErrorActionPreference = 'Stop'
$WorkRoot = 'D:\Work'
$RepoName = 'hikvision-linux-kiosk'
$RepoUrl = 'https://github.com/Mars9399/hikvision-linux-kiosk.git'
$Branch = 'cursor/diagnose-reboot-175-d8e5'
$Target = Join-Path $WorkRoot $RepoName

Write-Host "==> Host: $env:COMPUTERNAME  OS: $env:OS"
if (-not (Test-Path -LiteralPath $WorkRoot)) {
  New-Item -ItemType Directory -Path $WorkRoot | Out-Null
  Write-Host "Created $WorkRoot"
}

if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
  throw 'git not found in PATH. Install Git for Windows first.'
}

if (Test-Path -LiteralPath (Join-Path $Target '.git')) {
  Write-Host "Repo already exists at $Target — fetching $Branch"
  Push-Location $Target
  git fetch origin $Branch
  git checkout $Branch
  git pull --ff-only origin $Branch
  Pop-Location
} else {
  if (Test-Path -LiteralPath $Target) {
    $Target = Join-Path $WorkRoot ("{0}-diag-{1}" -f $RepoName, (Get-Date -Format 'yyyyMMdd-HHmmss'))
    Write-Host "Directory exists; using new path $Target"
  }
  Write-Host "Cloning into $Target"
  git clone --branch $Branch --single-branch $RepoUrl $Target
}

Write-Host ""
Write-Host "==> LAN probe"
foreach ($ip in @('172.16.1.175', '172.16.1.178')) {
  $ok = Test-Connection -ComputerName $ip -Count 2 -Quiet -ErrorAction SilentlyContinue
  Write-Host ("  {0}: {1}" -f $ip, ($(if ($ok) { 'reachable' } else { 'UNREACHABLE' })))
}

Write-Host ""
Write-Host "==> Next steps"
Write-Host "1) Keep a worker running from this checkout:"
Write-Host "   cd $Target"
Write-Host "   cursor-agent worker start --name Mars-Laptop --worker-dir `"$Target`""
Write-Host "2) Open https://cursor.com/agents and start a NEW agent with My Machines -> Mars-Laptop"
Write-Host "3) Or diagnose now from PowerShell (needs OpenSSH client + cctv key/password):"
Write-Host "   cd $Target"
Write-Host "   Get-Content .\scripts\diagnose-reboot.sh -Raw | ssh cctv@172.16.1.175 'sudo bash -s -- problem-175'"
Write-Host ""
Write-Host "Clone path: $Target"
