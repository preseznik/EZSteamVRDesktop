#Requires -Version 7
# Fetches the OpenVR SDK (once) and builds bin/EZSteamVRDesktop.exe.
param([ValidateSet('Release', 'Debug')] [string] $Config = 'Release', [switch] $Clean)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$openvrTag = 'v2.15.6'
$openvr = Join-Path $root '.deps/openvr'
if (!(Test-Path (Join-Path $openvr 'headers/openvr.h'))) {
    git clone --depth 1 --branch $openvrTag --filter=blob:none --sparse https://github.com/ValveSoftware/openvr $openvr
    if ($LASTEXITCODE) { throw 'Fetching the OpenVR SDK failed' }
    git -C $openvr sparse-checkout set --no-cone /headers/ /lib/win64/ /bin/win64/ /LICENSE
    if ($LASTEXITCODE) { throw 'Fetching the OpenVR SDK failed' }
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json | ConvertFrom-Json
if (!$vs) { throw 'Visual Studio C++ x64 build tools are required.' }
$cmake = Join-Path $vs.installationPath 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
if (!(Test-Path -LiteralPath $cmake)) { $cmake = (Get-Command cmake -ErrorAction Stop).Source }
$major = $vs.installationVersion.Split('.')[0]
$generator = (& $cmake --help) -match "^\*?\s*Visual Studio $major \d{4}" | ForEach-Object { ($_ -replace '^\*?\s*', '' -split '\s+=|\s{2,}')[0].Trim() } | Select-Object -First 1
if (!$generator) { throw "This CMake has no generator for Visual Studio $major" }

& $cmake -S $root -B (Join-Path $root 'build') -G $generator -A x64
if ($LASTEXITCODE) { throw 'CMake configure failed' }
& $cmake --build (Join-Path $root 'build') --config $Config $(if ($Clean) { '--clean-first' })
if ($LASTEXITCODE) { throw 'Build failed' }
