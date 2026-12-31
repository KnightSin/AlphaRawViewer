# Add a harness target to a disposable checkout. No changes to Windows sources or releases.
$ErrorActionPreference = 'Stop'
$win = (Resolve-Path 'windows320').Path
if ((git -C $win rev-parse HEAD) -ne '82318dd7ef9ce568b46dbe3c40ee16b6cdeb4e8d') {throw 'Wrong reference'}
if ((git -C $win status --porcelain)) {throw 'Reference checkout must be clean'}
$source = (Join-Path $PSScriptRoot 'windows.cpp').Replace('\','/')
@"

add_executable(viewer_perf "$source" "`${app_manifest}")
c2_target(viewer_perf)
target_link_libraries(viewer_perf PRIVATE c2host)
"@ | Add-Content -LiteralPath "$win/CMakeLists.txt" -Encoding utf8
& "$win/tools/build.ps1" -DepsOnly -Jobs 4
if ($LASTEXITCODE) {throw 'Dependencies failed'}
& cmake --build "$win/build/win64" --target viewer_perf --parallel 4
if ($LASTEXITCODE) {throw 'Build failed'}
