# Windows x64 build. Dependencies are verified and unpacked under build only.
[CmdletBinding()]
param(
    [switch] $Test,
    [switch] $DepsOnly,
    [switch] $Package,
    [switch] $Isolated,
    [string] $Iscc = '',
    [string] $Samples = '',
    [string] $BuildRoot = '',
    [ValidateRange(1,48)][int] $Jobs = 12
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = Split-Path -Parent $PSScriptRoot
if (!$BuildRoot) { $BuildRoot = Join-Path $root 'build' }
$BuildRoot = [IO.Path]::GetFullPath($BuildRoot)
$deps = Join-Path $BuildRoot 'deps'
# A running preview can keep the normal EXE and DLL locked during packaging.
$bin = if ($Isolated) { Join-Path $BuildRoot 'win64-publish' } else { Join-Path $BuildRoot 'win64' }
$jpegBuild = Join-Path $BuildRoot 'jpeg'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (!(Test-Path -LiteralPath $vswhere)) { throw 'Install Visual Studio with Desktop development with C++ and a Windows 10/11 SDK.' }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.CMake.Project -property installationPath
if (!$vs) { $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath }
if (!$vs) { throw 'MSVC x64 not found' }
$envScript = Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1'
& $envScript -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
$cmake = (Get-Command cmake.exe -CommandType Application | Select-Object -First 1).Source
function Invoke-C2CMake {
    if ($args[0] -eq '-S') {
        & $cmake @args -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
    } else {
        & $cmake @args
    }
    if ($LASTEXITCODE -ne 0) { throw "CMake failed ($LASTEXITCODE)" }
}
function Initialize-C2Dependency([string] $name, [string] $folder, [string] $url, [string] $digest) {
    $archive = Join-Path $deps "$name.zip"
    if (!(Test-Path -LiteralPath $archive)) {
        Write-Host "Downloading $name"
        Invoke-WebRequest -Uri $url -OutFile "$archive.part" -UseBasicParsing
        if ((Get-FileHash -LiteralPath "$archive.part" -Algorithm SHA256).Hash -ne $digest) { throw "Invalid download of $name" }
        Move-Item -LiteralPath "$archive.part" -Destination $archive
    }
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $digest) { throw "Checksum mismatch for $name" }
    $stamp = Join-Path $deps "$folder\.c2-$digest"
    if (!(Test-Path -LiteralPath $stamp)) {
        & tar.exe -xf $archive -C $deps
        if ($LASTEXITCODE -ne 0) { throw "Failed extracting $archive" }
        New-Item -ItemType File -Path $stamp -Force | Out-Null
    }
}
New-Item -ItemType Directory -Force -Path $deps | Out-Null
Initialize-C2Dependency 'libraw-202611' 'LibRaw-4d9bd21acdf328c23479d71417e74c61def00040' 'https://codeload.github.com/LibRaw/LibRaw/zip/4d9bd21acdf328c23479d71417e74c61def00040' '180C1985C359293C0FC552C45E9BD15DC549D945A5A6BE15304A92CB9894D966'
Initialize-C2Dependency 'sqlite' 'sqlite-amalgamation-3550000' 'https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip' 'C3408626159420E3096FF78825648787EB92E3E1250ECBAE1EA096CFEB1FD782'
Initialize-C2Dependency 'jpeg' 'libjpeg-turbo-3.2.2' 'https://codeload.github.com/libjpeg-turbo/libjpeg-turbo/zip/refs/tags/3.2.2' 'FC8A5F329110052A1661528541E96DC4D77FCD9B0D02DF32D679433B7A077FFA'
Initialize-C2Dependency 'nasm' 'nasm-3.01' 'https://www.nasm.us/pub/nasm/releasebuilds/3.01/win64/nasm-3.01-win64.zip' 'E0BA5157007ABC7B1A65118A96657A961DDF55F7E3F632EE035366DFCE039CA4'
Initialize-C2Dependency 'lcms' 'Little-CMS-lcms2.17' 'https://codeload.github.com/mm2/Little-CMS/zip/refs/tags/lcms2.17' '59DB0FCCB2006E4FD3E19B7F4C30086AC8D8A1EF201F3605B90D772A1C2B40B8'
$env:PATH = (Join-Path $deps 'nasm-3.01') + ';' + $env:PATH
if (!(Test-Path -LiteralPath "$jpegBuild\turbojpeg-static.lib")) {
    Invoke-C2CMake -S "$deps\libjpeg-turbo-3.2.2" -B $jpegBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DWITH_CRT_DLL=OFF -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_TOOLS=OFF -DWITH_SIMD=ON -DREQUIRE_SIMD=ON
    Invoke-C2CMake --build $jpegBuild --target turbojpeg-static --parallel $Jobs
}
$openmp = Get-Item -Path "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.OpenMP\vcomp140.dll" -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending | Select-Object -First 1
$openmpPath = if ($openmp) { $openmp.FullName } else { '' }
Invoke-C2CMake -S $root -B $bin -G Ninja -DCMAKE_BUILD_TYPE=Release "-DALPHA_BUILD_ROOT:PATH=$BuildRoot" "-DC2_SAMPLES=$Samples" "-DC2_OMP_DLL:FILEPATH=$openmpPath"
if ($DepsOnly) {
    Invoke-C2CMake --build $bin --target raw lcms sqlite --parallel $Jobs
    return
}
Invoke-C2CMake --build $bin --parallel $Jobs
if ($Test -or $Package -or $Iscc) {
    & ctest --test-dir $bin --output-on-failure -C Release
    if ($LASTEXITCODE -ne 0) { throw 'Tests failed' }
}
if ($Package -or $Iscc) { & (Join-Path $PSScriptRoot 'package.ps1') -Iscc $Iscc -Isolated:$Isolated -BuildRoot $BuildRoot }
