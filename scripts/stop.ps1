[CmdletBinding()]
param()

$pidFile = Join-Path $PSScriptRoot "..\artifacts\backend.pid"
if (-not (Test-Path -LiteralPath $pidFile)) {
    Write-Host "AIWatch backend PID file not found; nothing to stop."
    exit 0
}
$backendPid = [int](Get-Content -LiteralPath $pidFile -Raw).Trim()
try {
    Stop-Process -Id $backendPid -Force -ErrorAction Stop
    Write-Host "Stopped AIWatch backend PID $backendPid"
} catch {
    Write-Host "AIWatch backend PID $backendPid is not running."
}
Remove-Item -LiteralPath $pidFile -Force -ErrorAction SilentlyContinue
