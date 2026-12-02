# Builds the release: dist/<version>/EZSteamVRDesktop-<version>-Setup.exe and SHA256SUMS.txt.
# The version comes from src/version.h; tag the release v<version> and attach both files.
[CmdletBinding()]
param([switch]$SkipBuild, [string]$InnoCompiler = "$env:LOCALAPPDATA\Programs\Inno Setup 7\ISCC.exe")
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$header = Get-Content -LiteralPath (Join-Path $root 'src/version.h') -Raw
if ($header -notmatch '#define EZ_VERSION_STRING "(\d+\.\d+\.\d+)"') { throw 'No version in src/version.h' }
$version = $Matches[1]

if (!$SkipBuild) {
    # A clean build: incremental builds can miss a changed version.h.
    & (Join-Path $PSScriptRoot 'build.ps1') -Clean
    if ($LASTEXITCODE) { throw 'Build failed' }
}
$bin = Join-Path $root 'bin'
$built = (Get-Item -LiteralPath (Join-Path $bin 'EZSteamVRDesktop.exe')).VersionInfo.ProductVersion
if ($built -ne $version) { throw "bin\EZSteamVRDesktop.exe is version ${built}, src/version.h says ${version}: rebuild" }

$output = Join-Path $root "dist/$version"
if (Test-Path -LiteralPath $output) { Remove-Item -LiteralPath $output -Recurse -Force }
$stage = Join-Path $output 'EZSteamVRDesktop'
New-Item -ItemType Directory -Path $stage -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $bin 'EZSteamVRDesktop.exe'), (Join-Path $bin 'EZSteamVRDesktop.vrmanifest'),
    (Join-Path $bin 'openvr_api.dll'), (Join-Path $bin 'openvr_LICENSE.txt'), (Join-Path $root 'LICENSE'),
    (Join-Path $root 'README.md') -Destination $stage

if (!(Test-Path -LiteralPath $InnoCompiler)) { throw "Inno Setup compiler not found: $InnoCompiler" }
& $InnoCompiler /Q "/DStage=$stage" "/DPackageVersion=$version" (Join-Path $root 'installer/EZSteamVRDesktop.iss')
if ($LASTEXITCODE) { throw 'Installer compilation failed' }

$setup = Join-Path $output "EZSteamVRDesktop-$version-Setup.exe"
$hash = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
Set-Content -LiteralPath (Join-Path $output 'SHA256SUMS.txt') -Value "$hash  EZSteamVRDesktop-$version-Setup.exe" -Encoding ascii -NoNewline
Write-Output "Installer: $setup"
Write-Output "SHA-256:   $hash"
