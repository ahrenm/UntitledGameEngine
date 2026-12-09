param([switch]$Overlay)
$ErrorActionPreference = 'Stop'
$projectRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$buildDirectory = Join-Path $projectRoot 'cmake-build-debug'
$env:PATH = 'C:\Program Files\JetBrains\CLion 2026.1\bin\mingw\bin;' + $buildDirectory + ';' + $env:PATH
& 'C:/Program Files/JetBrains/CLion 2026.1/bin/cmake/win/x64/bin/cmake.exe' --build $buildDirectory --target all uge_profiling_checks -j 62
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& (Join-Path $buildDirectory 'profiling-tests/uge_layer_entry_tests.exe')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& (Join-Path $buildDirectory 'profiling-tests/uge_profiling_tests.exe')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if ($Overlay) {
    & (Join-Path $buildDirectory 'profiling-tests/uge_profiling_overlay_smoke.exe') (Join-Path $buildDirectory 'assets.pak')
}
exit $LASTEXITCODE
