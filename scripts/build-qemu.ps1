[CmdletBinding()]
param(
    [switch]$SetTargetOnly
)

# Build a QEMU-friendly firmware in an isolated build directory.
# Console is UART0 (see sdkconfig.qemu.defaults); the real-hardware build/
# and root sdkconfig are left untouched.
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'activate-esp-idf.ps1')

$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root 'build-qemu'
$sdkConfig = (Join-Path $buildDir 'sdkconfig') -replace '\\', '/'
$defaults = @(
    (Join-Path $root 'sdkconfig.defaults')
    (Join-Path $root 'sdkconfig.qemu.defaults')
) | ForEach-Object { $_ -replace '\\', '/' }
$defaultsList = $defaults -join ';'

New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
Push-Location $root
try {
    idf.py -B $buildDir "-DSDKCONFIG=$sdkConfig" "-DSDKCONFIG_DEFAULTS=$defaultsList" set-target esp32s3
    if ($LASTEXITCODE -ne 0) { throw 'idf.py set-target failed' }

    if (-not $SetTargetOnly) {
        idf.py -B $buildDir "-DSDKCONFIG=$sdkConfig" build
        if ($LASTEXITCODE -ne 0) { throw 'idf.py build failed' }
    }
} finally {
    Pop-Location
}
