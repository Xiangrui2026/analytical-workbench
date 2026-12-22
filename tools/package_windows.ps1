# Assemble a fresh local Windows research build. No installs, downloads or registry changes.
# Build with the matching Qt/MinGW environment before invoking this file.
[CmdletBinding()]
param(
    [string] $Build = "build",
    [string] $Destination = "out/ChemPilot",
    [string] $EmbeddedPython = "build/python-3.14.7-embed-amd64.zip",
    [string] $QtLicensePath = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest
$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
$expectedHash = "d297e5ff019966817ad8502465176139f2d3d840fa4ed84b13bed399a6ab1f15"
$runtime = (Resolve-Path -LiteralPath $EmbeddedPython).Path
if ((Get-FileHash -Algorithm SHA256 -LiteralPath $runtime).Hash -ne $expectedHash) {
    throw "Expected the official Python 3.14.7 x64 embeddable distribution."
}
$target = if ([IO.Path]::IsPathRooted($Destination)) { [IO.Path]::GetFullPath($Destination) } else { [IO.Path]::GetFullPath((Join-Path (Get-Location).Path $Destination)) }
if (Test-Path -LiteralPath $target) {
    throw "Select an unused output directory. Existing distributions and user data are never overwritten."
}
$qtBin = Split-Path -Path (Get-Command windeployqt.exe).Source
$mingw = Split-Path -Path (Split-Path -Path (Get-Command g++.exe).Source)
if (!$QtLicensePath) {
    $cmakeRoot = Split-Path -Path (Split-Path -Path (Get-Command cmake.exe).Source)
    $license = Get-ChildItem -Path (Join-Path $cmakeRoot "share/cmake-*/Licenses/LGPLv3.txt") | Select-Object -First 1
    if (!$license) { throw "Pass -QtLicensePath with the LGPL v3 text." }
    $QtLicensePath = $license.FullName
}

cmake --install $Build --config Release --prefix $target
if ($LASTEXITCODE) { throw "CMake installation failed." }
$exe = Join-Path $target "chempilot.exe"
Rename-Item -LiteralPath $exe -NewName "ChemPilot.exe"
& (Join-Path $qtBin "windeployqt.exe") --release --no-translations --no-opengl-sw --no-system-d3d-compiler --compiler-runtime --include-plugins qoffscreen,qsqlite,qschannelbackend --verbose 0 $exe
if ($LASTEXITCODE) { throw "Qt deployment failed." }
$python = Join-Path $target "python"
Expand-Archive -LiteralPath $runtime -DestinationPath $python
$notices = New-Item -ItemType Directory -Path (Join-Path $target "licenses")
foreach ($name in @("gcc","mingw-w64")) {
    Copy-Item -LiteralPath (Join-Path $mingw "licenses/$name") -Destination $notices.FullName -Recurse
}
Copy-Item -LiteralPath $QtLicensePath -Destination (Join-Path $notices.FullName "Qt-LGPL-3.0.txt")
Copy-Item -LiteralPath (Join-Path $mingw "licenses/gcc/COPYING3") -Destination (Join-Path $notices.FullName "GPL-3.0.txt")
Copy-Item -LiteralPath (Join-Path $project "LICENSE"), (Join-Path $project "README.md"), (Join-Path $project "docs/THIRD_PARTY.md") -Destination $target
$docs = New-Item -ItemType Directory -Path (Join-Path $target "docs") -Force
foreach ($guide in @("test-drive.md", "architecture.md", "THIRD_PARTY.md", "design-loop.md")) {
    Copy-Item -LiteralPath (Join-Path $project ("docs/" + $guide)) -Destination $docs.FullName
}
Copy-Item -LiteralPath (Join-Path $project "docs/test-drive.md") -Destination $target
foreach ($file in @("platforms/qwindows.dll","platforms/qoffscreen.dll","sqldrivers/qsqlite.dll",
         "tls/qschannelbackend.dll","imageformats/qjpeg.dll","Qt6Widgets.dll","Qt6Network.dll",
         "libstdc++-6.dll","libgcc_s_seh-1.dll","libwinpthread-1.dll","lab/vendor/pypdf/__init__.py",
         "lab/vendor/pypdf-LICENSE.txt","lab/relay.py","python/python.exe","python/LICENSE.txt")) {
    if (!(Test-Path -LiteralPath (Join-Path $target $file))) { throw "Incomplete build, missing $file" }
}
$here=Join-Path $target "python/python.exe"
& $here -I -B -X utf8 -c "import sys;sys.path.insert(0,sys.argv[1]);import pypdf;print(sys.version.split()[0],pypdf.__version__)" (Join-Path $target "lab/vendor")
if ($LASTEXITCODE) { throw "PDF reader smoke check failed." }
Write-Output "Ready at $target"
