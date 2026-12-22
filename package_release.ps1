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
# path in the archive = built file
$layout = [ordered]@{
    "ViceASI-Setup.exe" = "build/Release/ViceASI-Setup.exe"
    "dlls/dinput8.dll"  = "build/bin/dinput8.dll"
    "dlls/winmm.dll"    = "build/bin/winmm.dll"
    "dlls/version.dll"  = "build/bin/version.dll"
    "LICENSE"                 = "LICENSE"
    "THIRD_PARTY_NOTICES.md"  = "THIRD_PARTY_NOTICES.md"
    "README.md"               = "README.md"
}

$dist = Join-Path $root "dist"
$stage = Join-Path $dist "stage"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force (Join-Path $stage "dlls") | Out-Null
$sums = foreach ($name in $layout.Keys) {
    $source = Join-Path $root $layout[$name]
    if (-not (Test-Path $source)) { throw "Missing required file: $source (run the Release build first)" }
    Copy-Item $source (Join-Path $stage $name)
    "{0}  {1}" -f (Get-FileHash $source -Algorithm SHA256).Hash.ToLower(), $name
}
$sums | Set-Content -Encoding ascii (Join-Path $stage "SHA256SUMS.txt")

$zip = Join-Path $dist "ViceASI-$Version-win64.zip"
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip -Force
Remove-Item -Recurse -Force $stage

# Published next to the zip: the checksum of the download itself.
$sumsPath = Join-Path $dist "SHA256SUMS.txt"
"{0}  {1}" -f (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower(), (Split-Path $zip -Leaf) |
    Set-Content -Encoding ascii $sumsPath
Write-Host "Created $zip"
Get-Content $sumsPath | ForEach-Object { Write-Host $_ }
