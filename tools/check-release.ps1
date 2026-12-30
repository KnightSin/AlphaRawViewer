# Validate a packaged build without reading or changing the user's catalog.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $Sample,
    [string] $Archive = (Join-Path $PSScriptRoot '..\release\AlphaRawViewer-3.1.4-win-x64.zip')
)
$ErrorActionPreference = 'Stop'
$Archive = (Resolve-Path -LiteralPath $Archive).ProviderPath
$Sample = (Resolve-Path -LiteralPath $Sample).ProviderPath
if ([IO.Path]::GetExtension($Sample) -notin '.arw','.sr2','.srf','.nef','.nrw','.cr2','.cr3','.raf','.rw2','.rwl','.dng','.3fr','.fff','.iiq','.orf','.pef','.srw') { throw 'Expected a supported RAW fixture' }
$expected = ((Get-Content -LiteralPath "$Archive.sha256" -First 1) -split '\s+')[0]
if ((Get-FileHash -LiteralPath $Archive).Hash -ne $expected) { throw 'Package checksum failed' }
$before = (Get-FileHash -LiteralPath $Sample).Hash
$mtime = (Get-Item -LiteralPath $Sample).LastWriteTimeUtc.Ticks
$parent = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\')
$token = 'c2-release-' + [Guid]::NewGuid().ToString('N')
$folder = Join-Path $parent $token
$created = New-Item -ItemType Directory -Path $folder
try {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($Archive, $folder)
    $directory = Join-Path $folder ([IO.Path]::GetFileNameWithoutExtension($Archive))
    $exe = Join-Path $directory 'AlphaRawViewer.exe'
    $info = (Get-Item -LiteralPath $exe).VersionInfo
    if ($info.ProductName -ne 'Alpha RAW Viewer') { throw 'Missing Windows version information' }
    foreach ($line in (Get-Content -LiteralPath "$directory\SHA256SUMS.txt")) {
        $digest,$path = $line -split '  ',2
        if ((Get-FileHash -LiteralPath (Join-Path $directory $path)).Hash -ne $digest) { throw "Unpacked file failed verification $path" }
    }
    foreach ($mode in @('default','software')) {
        $arguments = if ($mode -eq 'software') { '--software --check' } else { '--check' }
        $arguments += ' "' + $Sample + '"'
        $run = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $directory -PassThru -WindowStyle Hidden -Wait
        if ($run.ExitCode -ne 0) { throw "EXE package check failed in $mode mode, status $($run.ExitCode)" }
        $checks = if ([version]$info.ProductVersion -ge [version]'1.1.0') {
            'EXE, RAW, full/local histograms, constrained selection, Esc, undo, redo and window'
        } else { 'EXE, RAW, histogram and window' }
        Write-Output "PASS $mode   $($info.ProductVersion)   $checks"
    }
    if ($before -ne (Get-FileHash -LiteralPath $Sample).Hash -or $mtime -ne (Get-Item -LiteralPath $Sample).LastWriteTimeUtc.Ticks) {
        throw 'The test sample was changed'
    }
    Write-Output 'PASS original bytes and LastWriteTimeUtc'
} finally {
    $resolved = (Resolve-Path -LiteralPath $created.FullName).ProviderPath
    if ((Split-Path -Parent $resolved) -eq $parent -and (Split-Path -Leaf $resolved) -eq $token -and
        $token -match '^c2-release-[0-9a-f]{32}$' -and !((Get-Item -LiteralPath $resolved).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    } else { throw 'Unexpected test extraction directory' }
}
