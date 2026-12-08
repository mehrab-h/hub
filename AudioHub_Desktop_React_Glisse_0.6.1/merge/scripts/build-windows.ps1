$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
Set-Location $ProjectRoot

Write-Host "[1/3] Checking Node.js..." -ForegroundColor Cyan
node --version
npm --version

Write-Host "[2/3] Installing dependencies..." -ForegroundColor Cyan
npm install

Write-Host "[3/3] Building Audio Hub Desktop installer..." -ForegroundColor Cyan
npm run tauri:build

Write-Host "Build finished. Check src-tauri\target\release\bundle" -ForegroundColor Green
