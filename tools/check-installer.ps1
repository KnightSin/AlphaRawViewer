# Smoke-test this project's signed-off build, using a disposable folder and public fixture.
# Running this test temporarily registers the per-user app and its Start menu link.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $Sample,
    [string] $Setup = (Join-Path $PSScriptRoot '..\release\AlphaRawViewer-3.1.2-win-x64-Setup.exe')
)
$ErrorActionPreference = 'Stop'
if (![Environment]::Is64BitProcess) { throw 'Run this test in 64-bit PowerShell' }
$Setup = (Resolve-Path -LiteralPath $Setup).ProviderPath
$Sample = (Resolve-Path -LiteralPath $Sample).ProviderPath
if ([IO.Path]::GetExtension($Sample) -notin '.arw','.sr2','.srf','.nef','.nrw','.cr2','.cr3','.raf','.rw2','.rwl','.dng','.3fr','.fff','.iiq','.orf','.pef','.srw') { throw 'Specify a supported RAW fixture' }
$info = (Get-Item -LiteralPath $Setup).VersionInfo
$version = $info.ProductVersion.Trim()
$name = "AlphaRawViewer-$version-win-x64"
if ($info.ProductName.Trim() -ne 'Alpha RAW Viewer' -or $version -notmatch '^\d+\.\d+\.\d+$' -or
    (Split-Path -Leaf $Setup) -ne "$name-Setup.exe") { throw 'Unexpected setup metadata' }
$stage = Join-Path (Split-Path -Parent $Setup) $name
$hash = (Get-FileHash -LiteralPath $Setup).Hash.ToLowerInvariant()
if ((Get-Content -LiteralPath "$Setup.sha256" -First 1) -ne "$hash  $name-Setup.exe") { throw 'Setup checksum mismatch' }
$manifest = Join-Path $stage 'SHA256SUMS.txt'
$manifestHash = (Get-FileHash -LiteralPath $manifest).Hash
$product = '{C87821E8-BF12-4F89-B51E-BB671F15ABC5}_is1'
$keyName = "Software\Microsoft\Windows\CurrentVersion\Uninstall\$product"
$key = "HKCU:\$keyName"
$programs = [Environment]::GetFolderPath('Programs')
$desktop = [Environment]::GetFolderPath('DesktopDirectory')
if (!$programs -or !$desktop) { throw 'Missing per-user shell folders' }
$link = Join-Path $programs 'Alpha RAW Viewer.lnk'
$desktopLink = Join-Path $desktop 'Alpha RAW Viewer.lnk'
$default = Join-Path $env:LOCALAPPDATA 'Programs\AlphaRawViewer'
foreach ($existing in @($key,"HKLM:\$keyName",$link,$desktopLink,$default)) {
    if (Test-Path -LiteralPath $existing) { throw "Existing installation or shortcut found. Leaving it untouched: $existing" }
}
if (Get-Process -Name AlphaRawViewer -ErrorAction SilentlyContinue) { throw 'AlphaRawViewer is running. Test skipped.' }
function Invoke-C2SmokeProcess([string] $Program,[string] $Options) {
    $p = Start-Process -FilePath $Program -ArgumentList $Options -WorkingDirectory (Split-Path -Parent $Program) -WindowStyle Hidden -PassThru -Wait
    if ($p.ExitCode -ne 0) { throw "$([IO.Path]::GetFileName($Program)) returned $($p.ExitCode)" }
}
$parent = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\')
$token = 'c2-install-' + [Guid]::NewGuid().ToString('N')
$folder = Join-Path $parent $token
$dest = Join-Path $folder '试用 安装目录'
$exe = Join-Path $dest 'AlphaRawViewer.exe'
$uninstaller = Join-Path $dest 'unins000.exe'
$sampleCopy = Join-Path $folder ('RAW 样片' + [IO.Path]::GetExtension($Sample))
$sentinel = Join-Path $dest '用户保留文件.txt'
$flags = '/SP- /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /NOCLOSEAPPLICATIONS /NORESTARTAPPLICATIONS'
$created = New-Item -ItemType Directory -Path $folder
Write-Output "Setup $version SHA256 $hash"
try {
    Copy-Item -LiteralPath $Sample -Destination $sampleCopy
    $original = (Get-FileHash -LiteralPath $sampleCopy).Hash
    $stamp = (Get-Item -LiteralPath $sampleCopy).LastWriteTimeUtc.Ticks
    try {
        foreach ($step in @('install','reinstall')) {
            $argsLine = $flags + ' /DIR="' + $dest + '" /LOG="' + $folder + '\' + $step + '.log"'
            Invoke-C2SmokeProcess $Setup $argsLine
            $entry = Get-ItemProperty -LiteralPath $key
            if ($entry.InstallLocation.TrimEnd('\') -ne $dest -or $entry.DisplayVersion -ne $version -or
                $entry.DisplayName -ne 'Alpha RAW Viewer' -or $entry.UninstallString.Trim('"') -ne $uninstaller) {
                throw 'Incorrect per-user uninstall registration'
            }
            if (!(Test-Path -LiteralPath $link) -or (Test-Path -LiteralPath $desktopLink)) { throw 'Unexpected shortcut state' }
            $target = (New-Object -ComObject WScript.Shell).CreateShortcut($link)
            if ($target.TargetPath -ne $exe -or $target.WorkingDirectory -ne $dest) { throw 'Invalid shortcut' }
            if ((Get-FileHash -LiteralPath "$dest\SHA256SUMS.txt").Hash -ne $manifestHash) { throw 'Incorrect manifest' }
            $count = 1
            foreach ($line in (Get-Content -LiteralPath $manifest)) {
                $digest,$rel = $line -split '  ',2
                if ((Get-FileHash -LiteralPath (Join-Path $dest $rel)).Hash -ne $digest) { throw "File mismatch $rel" }
                $count++
            }
            if ($step -eq 'install') {
                Set-Content -LiteralPath $sentinel -Value $token -Encoding ascii
            } elseif ((Get-Content -LiteralPath $sentinel -First 1) -ne $token) { throw 'Reinstall overwrote a user file' }
            Write-Output "PASS $step in Unicode path with spaces, $count payload files, per-user uninstall, Start menu, desktop off"
        }
        foreach ($mode in @('default','software')) {
            $prefix = if ($mode -eq 'software') { '--software ' } else { '' }
            Invoke-C2SmokeProcess $exe ($prefix + '--check "' + $sampleCopy + '"')
            Write-Output "PASS installed app $mode, RAW, full/local histogram, selection, Esc, history and native window"
        }
    } finally {
        # Only remove the installation we created and verified belongs to this unique directory.
        if (Test-Path -LiteralPath $key) {
            $location = (Get-ItemProperty -LiteralPath $key).InstallLocation
            if (!$location -or $location.TrimEnd('\') -ne $dest -or
                (Resolve-Path -LiteralPath $uninstaller).ProviderPath -ne $uninstaller -or
                ((Get-Item -LiteralPath $dest).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                throw 'Unexpected install path. Refusing to uninstall.'
            }
            Invoke-C2SmokeProcess $uninstaller ($flags + ' /LOG="' + $folder + '\remove.log"')
        }
    }
    foreach ($path in @($key,$link,$desktopLink,$default,$exe,$uninstaller)) {
        if (Test-Path -LiteralPath $path) { throw "Unexpected leftover $path" }
    }
    $left = @(Get-ChildItem -LiteralPath $dest -File -Recurse -Force)
    if ($left.Count -ne 1 -or $left[0].FullName -ne $sentinel -or
        (Get-Content -LiteralPath $sentinel -First 1) -ne $token) { throw 'Uninstall did not preserve just the unrelated file' }
    if ((Get-FileHash -LiteralPath $sampleCopy).Hash -ne $original -or
        (Get-Item -LiteralPath $sampleCopy).LastWriteTimeUtc.Ticks -ne $stamp) { throw 'Sample was changed' }
    Write-Output 'PASS uninstall, no app files or shortcut/registration left, user file and sample bytes/mtime preserved'
} finally {
    $resolved = (Resolve-Path -LiteralPath $created.FullName).ProviderPath
    if ((Split-Path -Parent $resolved) -eq $parent -and (Split-Path -Leaf $resolved) -eq $token -and
        $token -match '^c2-install-[0-9a-f]{32}$' -and !(Test-Path -LiteralPath $key) -and
        !((Get-Item -LiteralPath $resolved).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    } else { throw "Test directory retained for inspection $folder" }
}
