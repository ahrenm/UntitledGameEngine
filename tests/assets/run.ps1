$ErrorActionPreference = 'Stop'
$projectRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$buildDirectory = Join-Path $projectRoot 'cmake-build-debug'
$env:PATH = 'C:\Program Files\JetBrains\CLion 2026.1\bin\mingw\bin;' + $buildDirectory + ';' + $env:PATH
& 'C:/Program Files/JetBrains/CLion 2026.1/bin/cmake/win/x64/bin/cmake.exe' --build $buildDirectory --target all uge_asset_tests -j 62
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& (Join-Path $buildDirectory 'asset-tests/uge_asset_tests.exe') (Join-Path $buildDirectory 'assets.pak')
exit $LASTEXITCODE
