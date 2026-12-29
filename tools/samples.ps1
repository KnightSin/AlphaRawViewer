# Optional public CC0 camera tests from raw.pixls.us. No private photo library required.
param([switch]$AllSony, [string]$Destination = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build'))
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$dir = $Destination
New-Item -Path $dir -ItemType Directory -Force | Out-Null
$records = Import-Csv -LiteralPath (Join-Path $PSScriptRoot 'sony-samples.csv')
foreach ($row in $records) {
    if (!$AllSony -and $row.model -ne 'ILCE-7CM2') { continue }
    $id,$name,$digest = $row.id,$row.name,$row.sha256
    $dest = Join-Path $dir "$id.$($row.extension)"
    if (!(Test-Path -LiteralPath $dest)) {
        for ($attempt = 1; $attempt -le 3; ++$attempt) {
            try {
                Invoke-WebRequest -Uri "https://raw.pixls.us/getfile.php/$id/nice/$name" -OutFile "$dest.part" -UseBasicParsing -TimeoutSec 180
                break
            } catch { if ($attempt -eq 3) { throw } }
        }
        if ((Get-FileHash -LiteralPath "$dest.part").Hash -ne $digest) { throw "Incorrect sample $id" }
        Move-Item -LiteralPath "$dest.part" -Destination $dest
    }
    if ((Get-FileHash -LiteralPath $dest).Hash -ne $digest) { throw "Incorrect sample $id" }
    Write-Host "$id.$($row.extension) $($row.model) verified"
}
