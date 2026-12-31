# Build the immutable release in RUNNER_TEMP. Never patch its source or CMakeLists.
$ErrorActionPreference = 'Stop'
$win = (Resolve-Path 'windows320').Path
$release = '82318dd7ef9ce568b46dbe3c40ee16b6cdeb4e8d'
function Assert-OriginalRelease {
    if ((git -C $win rev-parse HEAD) -ne $release -or (git -C $win status --porcelain --untracked-files=all)) {
        throw 'The Windows checkout must match v3.2.0'
    }
}
Assert-OriginalRelease
foreach ($file in 'ui.hpp','workspace.hpp','icons.cpp','view.cpp','sidebar.cpp','collection.cpp','region_ui.cpp') {
    if ((git rev-parse "HEAD:src/$file") -ne (git -C $win rev-parse "HEAD:src/$file")) {
        throw "Unexpected change in src/$file"
    }
}
$build = Join-Path $env:RUNNER_TEMP 'stock'
$bin = Join-Path $build 'win64'
& "$win/tools/build.ps1" -DepsOnly -BuildRoot $build -Jobs 4
if ($LASTEXITCODE) { throw 'Dependency build failed' }
& cmake -S $win -B $bin "-DCMAKE_PROJECT_AlphaRawViewer_INCLUDE:FILEPATH=$PSScriptRoot/reference.cmake"
if ($LASTEXITCODE) { throw 'Reference configure failed' }
& cmake --build $bin --target ui_reference --parallel 4
if ($LASTEXITCODE) { throw 'Reference compile failed' }
& "$bin/ui_reference.exe" "$env:RUNNER_TEMP/samples" "$env:RUNNER_TEMP/windows-ui"
if ($LASTEXITCODE) { throw 'Reference capture failed' }
Assert-OriginalRelease
Write-Output "Verified unmodified Windows release $release"
