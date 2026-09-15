$ErrorActionPreference = 'Stop'

$sourcePath = Split-Path -Parent $PSScriptRoot
$libraryName = 'AuraCore'

if (-not (Test-Path (Join-Path $sourcePath 'library.properties'))) {
    throw "AuraCore source was not found. Run this script from the AuraCore repository."
}

Write-Host ''
Write-Host 'AuraCore Arduino installer' -ForegroundColor Cyan
Write-Host ''
Write-Host 'Open Arduino IDE -> File -> Preferences and copy the Sketchbook location.'
Write-Host 'Example: C:\Users\YourName\Documents\Arduino'
Write-Host ''
$sketchbookPath = Read-Host 'Paste the Sketchbook location'
$sketchbookPath = $sketchbookPath.Trim().Trim('"')

if ([string]::IsNullOrWhiteSpace($sketchbookPath)) {
    throw 'No Sketchbook location was entered. Installation cancelled.'
}

if (-not (Test-Path $sketchbookPath)) {
    throw "The directory was not found: $sketchbookPath"
}

$librariesPath = Join-Path $sketchbookPath 'libraries'
$linkPath = Join-Path $librariesPath $libraryName

New-Item -ItemType Directory -Path $librariesPath -Force | Out-Null

if (Test-Path $linkPath) {
    $existing = Get-Item $linkPath
    if ($existing.LinkType -eq 'Junction' -and ($existing.Target -contains $sourcePath)) {
        Write-Host ''
        Write-Host 'AuraCore is already installed.' -ForegroundColor Green
        exit 0
    }

    throw "The target already exists: $linkPath`nConfirm that it is not another AuraCore folder."
}

New-Item -ItemType Junction -Path $linkPath -Target $sourcePath | Out-Null

Write-Host ''
Write-Host 'AuraCore installation completed.' -ForegroundColor Green
Write-Host "Arduino library path: $linkPath"
Write-Host "Source path: $sourcePath"
Write-Host ''
Write-Host 'Restart Arduino IDE, then select: File -> Examples -> AuraCore -> helloworld'
