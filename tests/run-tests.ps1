param([string]$Cxx = 'g++')
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$hostBuildPath = Join-Path $projectRoot 'build\host-tests'
New-Item -ItemType Directory -Path $hostBuildPath -Force | Out-Null
$testSource = Join-Path $PSScriptRoot 'rain_alert_tests.cpp'
$testExecutable = Join-Path $hostBuildPath 'rain_alert_tests.exe'
& $Cxx '-std=c++11' '-Wall' '-Wextra' '-Werror' '-pedantic' '-finput-charset=UTF-8' '-fexec-charset=UTF-8' $testSource '-o' $testExecutable
if ($LASTEXITCODE -ne 0) { throw 'Host test compilation failed.' }
& $testExecutable
if ($LASTEXITCODE -ne 0) { throw 'Simulation tests failed.' }
