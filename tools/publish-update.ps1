#Requires -Version 7.2
# Prepare the website locally. Signing never sends a private key to the server.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $Site,
    [Parameter(Mandatory)][string] $Notes,
    [string] $Release = (Join-Path $PSScriptRoot '..\release')
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if ((Get-Content -Raw -LiteralPath "$root\CMakeLists.txt") -notmatch 'project\(AlphaRawViewer VERSION (\d+\.\d+\.\d+) ') {
    throw 'Missing project version'
}
$version = $Matches[1]
$base = "AlphaRawViewer-$version-win-x64"
$card = Join-Path $Site 'scripts\alpharawviewer\card.json'
$builder = Join-Path $Site 'scripts\build_alpharawviewer.mjs'
$latest = Join-Path $Site 'alpharawviewer\latest.json'
$destination = Join-Path $Site 'downloads\alpharawviewer'
$encoding = [Text.UTF8Encoding]::new($false)
$notesText = $Notes.Trim().Replace("`r`n","`n")
if (!$notesText -or $notesText.Length -gt 1000) { throw 'Expected 1 to 1000 characters of release notes' }
$info = [ordered]@{ product='AlphaRawViewer-win-x64';version=$version;date=(Get-Date -Format yyyy-MM-dd);notes=$notesText }
$paths = @()
foreach ($kind in @('portable','installer')) {
    $name = if ($kind -eq 'portable') { "$base.zip" } else { "$base-Setup.exe" }
    $path = Join-Path $Release $name
    $sha = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
    if ((Get-Content -LiteralPath "$path.sha256" -First 1) -cne "$sha  $name") { throw "Bad checksum $name" }
    $size = (Get-Item -LiteralPath $path).Length
    if ($size -le 0 -or $size -gt 64MB) { throw "Unexpected size $name" }
    if ($kind -eq 'installer') {
        if ((Get-Item -LiteralPath $path).VersionInfo.ProductVersion.Trim() -ne $version) { throw 'Wrong Setup version' }
    } else {
        $zip = [IO.Compression.ZipFile]::OpenRead($path)
        try {
            $exe = $zip.GetEntry("$base/AlphaRawViewer.exe").Open()
            try { $exeHash = (Get-FileHash -InputStream $exe).Hash } finally { $exe.Dispose() }
            $program = Get-Item -LiteralPath "$Release\$base\AlphaRawViewer.exe"
            if ($program.VersionInfo.ProductVersion -ne $version -or $exeHash -ne (Get-FileHash -LiteralPath $program.FullName).Hash) {
                throw 'Wrong portable version'
            }
        } finally { $zip.Dispose() }
    }
    $info[$kind] = [ordered]@{size=$size;sha256=$sha}
    $paths += $path,"$path.sha256"
}
$body = ConvertTo-Json -InputObject $info -Depth 4 -Compress
$key = [Security.Cryptography.CngKey]::Open('AlphaRawViewer.Updates.1')
try {
    $pub = [Convert]::ToHexString($key.Export([Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)).ToLowerInvariant()
    if (!(Get-Content -Raw -LiteralPath "$root\src\update_key.hpp").Contains('"' + $pub + '"')) { throw 'Signing key mismatch' }
    $ecdsa = [Security.Cryptography.ECDsaCng]::new($key)
    try {
        $signature = $ecdsa.SignData($encoding.GetBytes($body),[Security.Cryptography.HashAlgorithmName]::SHA256)
        if (!$ecdsa.VerifyData($encoding.GetBytes($body),$signature,[Security.Cryptography.HashAlgorithmName]::SHA256)) { throw 'Signature failed' }
    } finally { $ecdsa.Dispose() }
} finally { $key.Dispose() }
$document = '{"signature":"' + [Convert]::ToHexString($signature).ToLowerInvariant() + '","release":' + $body + '}'
$original = [IO.File]::ReadAllText($card)
$updated = $original -replace '"version": "\d+\.\d+\.\d+"', ('"version": "' + $version + '"')
if (($updated | ConvertFrom-Json).version -ne $version) { throw 'Wrong website version' }
foreach ($path in $paths) { Copy-Item -LiteralPath $path -Destination $destination -Force }
[IO.File]::WriteAllText($card,$updated,$encoding)
[IO.File]::WriteAllText($latest,$document,$encoding)
& node $builder
if ($LASTEXITCODE -ne 0) { throw 'Website generation failed' }
& node $builder --check
if ($LASTEXITCODE -ne 0) { throw 'Website verification failed' }
Write-Output "Verified $latest for $version. Deploy the checked site atomically."
