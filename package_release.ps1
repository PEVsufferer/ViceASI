# Bundles the Release build into dist/ViceASI-v<version>-win64.zip
param(
    [string]$Version
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
if (-not $Version) {
    $cmake = Get-Content (Join-Path $root "CMakeLists.txt") -Raw
    if ($cmake -notmatch 'project\(ViceASI VERSION ([0-9.]+)') { throw "No version in CMakeLists.txt" }
    $Version = "v" + $Matches[1]
}
$files = @("build/bin/dinput8.dll", "build/bin/winmm.dll", "build/bin/version.dll", "LICENSE", "README.md") |
    ForEach-Object { Join-Path $root $_ }
foreach ($f in $files) {
    if (-not (Test-Path $f)) { throw "Missing required file: $f (run the Release build first)" }
}

$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Force $dist | Out-Null
$zip = Join-Path $dist "ViceASI-$Version-win64.zip"
Compress-Archive -Path $files -DestinationPath $zip -Force

$sumsPath = Join-Path $dist "SHA256SUMS.txt"
"{0}  {1}" -f (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower(), (Split-Path $zip -Leaf) |
    Set-Content -Encoding ascii $sumsPath
Write-Host "Created $zip"
Get-Content $sumsPath | ForEach-Object { Write-Host $_ }
