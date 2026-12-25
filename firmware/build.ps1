param(
    [string]$IdfPath = "D:\esp\v6.0.2\esp-idf"
)

$ErrorActionPreference = 'Continue'

Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force
. (Join-Path $IdfPath 'export.ps1') *> $null
Set-Location $PSScriptRoot

$buildDir = Join-Path $PSScriptRoot 'cmake-build-esp32'
& idf.py -B $buildDir build
$code = $LASTEXITCODE
if ($code -ne 0) { exit $code }

$factory = Join-Path $buildDir 'pomodoro-factory.bin'
& idf.py -B $buildDir merge-bin -o $factory
exit $LASTEXITCODE
