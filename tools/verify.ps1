param(
    [string]$ArduinoCli = '',
    [string]$ArduinoConfig = '',
    [string]$Cxx = 'g++'
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
if (-not $ArduinoCli) {
    $cliCommand = Get-Command 'arduino-cli' -ErrorAction SilentlyContinue
    if ($cliCommand) { $ArduinoCli = $cliCommand.Source }
    else {
        $cliCandidates = @(
            "$env:ProgramFiles\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe",
            "$env:LOCALAPPDATA\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
        )
        foreach ($candidate in $cliCandidates) {
            if (Test-Path -LiteralPath $candidate) { $ArduinoCli = $candidate; break }
        }
    }
}
if (-not $ArduinoCli) { throw 'Cannot find arduino-cli. Supply -ArduinoCli with its full path.' }
if (-not $ArduinoConfig) {
    $ideConfig = Join-Path $env:USERPROFILE '.arduinoIDE\arduino-cli.yaml'
    if (Test-Path -LiteralPath $ideConfig) { $ArduinoConfig = $ideConfig }
}
$configArgs = @()
if ($ArduinoConfig) { $configArgs = @('--config-file', $ArduinoConfig) }

& (Join-Path $projectRoot 'tests\run-tests.ps1') -Cxx $Cxx

# Stage only known public source files. Never read/copy the user's secrets.h.
$sourceSketch = Join-Path $projectRoot 'RainAlertESP32'
$stageSketch = Join-Path $projectRoot 'build\staging\RainAlertESP32'
New-Item -ItemType Directory -Path $stageSketch -Force | Out-Null
foreach ($publicFile in @('RainAlertESP32.ino', 'RainAlertLogic.h')) {
    Copy-Item -LiteralPath (Join-Path $sourceSketch $publicFile) -Destination (Join-Path $stageSketch $publicFile) -Force
}
$fakeSecrets = [System.IO.File]::ReadAllText((Join-Path $sourceSketch 'secrets.example.h'))
$fakeSecrets = $fakeSecrets.Replace('TMPL_REPLACE_ME', 'TMPL_COMPILE_TEST')
$fakeSecrets = $fakeSecrets.Replace('REPLACE_WITH_DEVICE_AUTH_TOKEN', 'FAKE_TOKEN_FOR_COMPILE_ONLY_000000')
$fakeSecrets = $fakeSecrets.Replace('REPLACE_WITH_WIFI_SSID', 'FAKE_WIFI_FOR_COMPILE_ONLY')
$fakeSecrets = $fakeSecrets.Replace('REPLACE_WITH_WIFI_PASSWORD', 'FAKE_PASSWORD_FOR_COMPILE_ONLY')
[System.IO.File]::WriteAllText((Join-Path $stageSketch 'secrets.h'), $fakeSecrets, [System.Text.UTF8Encoding]::new($false))

foreach ($mode in @(@{Name='serial'; Value=0}, @{Name='blynk'; Value=1})) {
    Write-Output ('ESP32 compile: ' + $mode.Name + ' (no upload)')
    $modeBuildPath = Join-Path $projectRoot ('build\' + $mode.Name)
    & $ArduinoCli compile '--fqbn' 'esp32:esp32:esp32' @configArgs '--build-path' $modeBuildPath '--build-property' ('compiler.cpp.extra_flags=-DENABLE_BLYNK=' + $mode.Value) $stageSketch
    if ($LASTEXITCODE -ne 0) { throw ('ESP32 compile failed: ' + $mode.Name) }
}
Write-Output 'PASS: simulations and both ESP32 builds. No board was uploaded and no cloud Event was sent.'
