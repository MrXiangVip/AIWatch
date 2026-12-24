[CmdletBinding()]
param(
    [string]$BuildDir = 'build',
    [switch]$Graphics,
    [double]$Seconds = 0,
    [string]$LogPath = ''
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'activate-esp-idf.ps1')
$aiwatchRoot = Split-Path -Parent $PSScriptRoot
$qemuArgs = @('--build-dir', $BuildDir, '--seconds', $Seconds.ToString([Globalization.CultureInfo]::InvariantCulture))
if ($Graphics) { $qemuArgs += '--graphics' }
if ($LogPath) { $qemuArgs += @('--log', $LogPath) }
Push-Location $aiwatchRoot
try {
    & (Join-Path $env:IDF_PYTHON_ENV_PATH 'Scripts\python.exe') (Join-Path $aiwatchRoot 'qemu\run_firmware.py') @qemuArgs
    $qemuExitCode = $LASTEXITCODE
} finally {
    Pop-Location
}
exit $qemuExitCode
