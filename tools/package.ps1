[CmdletBinding()]
param([string] $Iscc = '', [switch] $Isolated, [string] $BuildRoot = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (!$BuildRoot) { $BuildRoot = Join-Path $root 'build' }
$BuildRoot = [IO.Path]::GetFullPath($BuildRoot)
$bin = if ($Isolated) { Join-Path $BuildRoot 'win64-publish' } else { Join-Path $BuildRoot 'win64' }
$deps = Join-Path $BuildRoot 'deps'
$out = Join-Path $root 'release'
$exe = Get-Item -LiteralPath "$bin\AlphaRawViewer.exe"
$version = $exe.VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'Invalid version resource' }
$name = "AlphaRawViewer-$version-win-x64"
$stage = Join-Path $out $name
$openmp = @(Select-String -LiteralPath "$bin\CMakeCache.txt" -Pattern '^C2_OMP_DLL:FILEPATH=.+$').Count -gt 0
$files = [ordered]@{
    'AlphaRawViewer.exe' = $exe.FullName
    'libraw.dll' = "$bin\libraw.dll"
    'README.md' = "$root\docs\guide.md"
    'compatibility.md' = "$root\docs\compatibility.md"
    'LICENSE' = "$root\LICENSE"
    'THIRD-PARTY.md' = "$root\docs\third-party.md"
    'licenses\libraw\COPYRIGHT' = "$deps\LibRaw-4d9bd21acdf328c23479d71417e74c61def00040\COPYRIGHT"
    'licenses\libraw\LICENSE.CDDL' = "$deps\LibRaw-4d9bd21acdf328c23479d71417e74c61def00040\LICENSE.CDDL"
    'licenses\libraw\LICENSE.LGPL' = "$deps\LibRaw-4d9bd21acdf328c23479d71417e74c61def00040\LICENSE.LGPL"
    'licenses\libjpeg-turbo\LICENSE.md' = "$deps\libjpeg-turbo-3.2.2\LICENSE.md"
    'licenses\libjpeg-turbo\README.ijg' = "$deps\libjpeg-turbo-3.2.2\README.ijg"
    'licenses\lcms2\LICENSE' = "$deps\Little-CMS-lcms2.17\LICENSE"
}
if ($openmp) { $files['vcomp140.dll'] = "$bin\vcomp140.dll" }
foreach ($source in $files.Values) {
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) { throw "Release input not found $source" }
}
$files['licenses\libraw\LibRaw-202611-source.zip'] = $null
if (Test-Path -LiteralPath $stage) {
    if ((Get-Item -LiteralPath $stage -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw 'Unexpected reparse point at release staging path'
    }
    $existing = Get-ChildItem -LiteralPath $stage -Recurse -Force
    foreach ($item in $existing) {
        $relative = $item.FullName.Substring($stage.Length+1)
        if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            (!$item.PSIsContainer -and !$files.Contains($relative) -and $relative -ne 'SHA256SUMS.txt')) {
            throw "Unexpected existing file in release staging folder $relative"
        }
    }
}
foreach ($dest in $files.Keys) {
    $file = Join-Path $stage $dest
    $parent = Split-Path -Parent $file
    New-Item -ItemType Directory -Path $parent -Force | Out-Null
    if ($files[$dest]) { Copy-Item -LiteralPath $files[$dest] -Destination $file -Force }
    else {
        $source = Join-Path $deps 'LibRaw-4d9bd21acdf328c23479d71417e74c61def00040'
        & tar.exe -a -cf $file -C $source src internal libraw COPYRIGHT LICENSE.CDDL LICENSE.LGPL README.md Makefile.msvc Makefile.am
        if ($LASTEXITCODE -ne 0) { throw 'Failed to pack the LibRaw sources' }
    }
}
$hashes = foreach ($relative in $files.Keys) {
    $digest = Get-FileHash -LiteralPath (Join-Path $stage $relative) -Algorithm SHA256
    $digest.Hash.ToLowerInvariant() + '  ' + $relative.Replace('\','/')
}
$hashes | Set-Content -LiteralPath "$stage\SHA256SUMS.txt" -Encoding ascii
$zip = Join-Path $out "$name.zip"
& tar.exe -a -cf $zip -C $out $name
if ($LASTEXITCODE -ne 0) { throw 'Failed to assemble portable ZIP' }
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::OpenRead($zip)
try {
    $entries = @($archive.Entries | Where-Object { $_.Name })
    if ($entries.Count -ne ($files.Count + 1)) { throw 'Unexpected release entries' }
    foreach ($entry in $entries) {
        $target = Join-Path $out $entry.FullName
        if (!$entry.FullName.StartsWith("$name/") -or $entry.FullName.Contains('..')) { throw 'Invalid release path' }
        $stream = $entry.Open()
        try { $digest = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash }
        finally { $stream.Dispose() }
        if ($digest -ne (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash) { throw "Release mismatch $target" }
    }
} finally { $archive.Dispose() }
$sha = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
"$sha  $name.zip" | Set-Content -LiteralPath "$zip.sha256" -Encoding ascii
Write-Output "Verified $zip"
Write-Output "SHA256 $sha"

if ($Iscc) {
    $compiler = (Get-Command $Iscc -CommandType Application -ErrorAction Stop).Source
    $outputName = "$name-Setup.exe"
    $setup = Join-Path $out $outputName
    & $compiler '/Q' "/DReleaseVersion=$version" (Join-Path $PSScriptRoot 'installer.iss')
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup compilation failed ($LASTEXITCODE)" }
    $installer = Get-Item -LiteralPath $setup
    if ($installer.VersionInfo.ProductVersion.Trim() -ne $version -or $installer.VersionInfo.ProductName.Trim() -ne 'Alpha RAW Viewer') {
        throw 'The installer does not match the release version'
    }
    $digest = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
    "$digest  $outputName" | Set-Content -LiteralPath "$setup.sha256" -Encoding ascii
    Write-Output "Built $setup"
    Write-Output "SHA256 $digest"
}
