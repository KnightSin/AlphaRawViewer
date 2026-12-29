# Optional public fixtures. No private photo library required.
param([switch]$AllSony, [string]$Destination = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build'),
    [switch]$AllBrands, [switch]$Extended)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
function Get-CameraSample([string]$Url, [string]$DestinationPath, [string]$Digest) {
    if (!(Test-Path -LiteralPath $DestinationPath)) {
        for ($attempt = 1; $attempt -le 3; ++$attempt) {
            try {
                Invoke-WebRequest -Uri $Url -OutFile "$DestinationPath.part" -UseBasicParsing -TimeoutSec 180
                if ((Get-FileHash -LiteralPath "$DestinationPath.part").Hash -ne $Digest) {
                    throw "Incorrect sample $DestinationPath"
                }
                Move-Item -LiteralPath "$DestinationPath.part" -Destination $DestinationPath
                break
            } catch { if ($attempt -eq 3) { throw }; Start-Sleep -Seconds (3 * $attempt) }
        }
    }
    if ((Get-FileHash -LiteralPath $DestinationPath).Hash -ne $Digest) { throw "Incorrect sample $DestinationPath" }
    Write-Host "$([IO.Path]::GetFileName($DestinationPath)) verified"
}
New-Item -Path $Destination -ItemType Directory -Force | Out-Null
foreach ($row in (Import-Csv -LiteralPath (Join-Path $PSScriptRoot 'sony-samples.csv'))) {
    if (!$AllSony -and !$AllBrands -and !$Extended -and $row.model -ne 'ILCE-7CM2') { continue }
    $dest = Join-Path $Destination "$($row.id).$($row.extension)"
    Get-CameraSample "https://raw.pixls.us/getfile.php/$($row.id)/nice/$($row.name)" $dest $row.sha256
}
if ($AllBrands -or $Extended) {
    $dir = Join-Path $Destination 'brands'
    New-Item -Path $dir -ItemType Directory -Force | Out-Null
    foreach ($row in (Import-Csv -LiteralPath (Join-Path $PSScriptRoot 'brand-samples.csv'))) {
        if ($row.name -notmatch '^[A-Za-z0-9_-]+\.(NEF|NRW|CR2|CR3)$') { throw 'Unexpected sample filename' }
        Get-CameraSample $row.url (Join-Path $dir $row.name) $row.sha256
    }
}
if ($Extended) {
    # Some publishers allow personal viewing only. Verify local fixtures
    # supplied by the tester, without mirroring or downloading these files.
    foreach ($row in (Import-Csv -LiteralPath (Join-Path $PSScriptRoot 'insta360-samples.csv'))) {
        if ($row.name -notmatch '^IMG_[0-9_]+\.dng$') { throw 'Unexpected DNG filename' }
        $local = Join-Path (Join-Path $Destination 'insta360') $row.name
        if (Test-Path -LiteralPath $local -PathType Leaf) {
            if ((Get-FileHash -LiteralPath $local).Hash -ne $row.sha256) { throw "Incorrect sample $local" }
            Write-Host "$($row.name) verified"
        }
    }
    $dir = Join-Path $Destination 'extended'
    New-Item -Path $dir -ItemType Directory -Force | Out-Null
    foreach ($row in (Import-Csv -LiteralPath (Join-Path $PSScriptRoot 'extended-samples.csv'))) {
        if ($row.name -notmatch '^[A-Za-z0-9_-]+\.(RAF|RW2|RWL|DNG|3FR|FFF|IIQ|ORF|PEF|SRW)$') { throw 'Unexpected sample filename' }
        Get-CameraSample $row.url (Join-Path $dir $row.name) $row.sha256
    }
}
