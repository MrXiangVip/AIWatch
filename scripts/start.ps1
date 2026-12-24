[CmdletBinding()]
param(
    [int]$Port = 8080,
    [int]$Frames = 5,
    [double]$Interval = 0.25,
    [switch]$KeepBackend,
    [switch]$NativeQemu
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
if ($NativeQemu) {
    & (Join-Path $PSScriptRoot 'run-qemu.ps1')
    exit $LASTEXITCODE
}
$artifactDir = Join-Path $repo "artifacts"
New-Item -ItemType Directory -Force -Path $artifactDir | Out-Null
$backendLog = Join-Path $artifactDir "backend.log"
$backendErrorLog = Join-Path $artifactDir "backend.error.log"
$qemuLog = Join-Path $artifactDir "qemu.log"
$pidFile = Join-Path $artifactDir "backend.pid"

$python = Join-Path $repo 'esp-idf-env\python-env-v6.1.1\Scripts\python.exe'
if (-not (Test-Path -LiteralPath $python)) {
    $pythonCommand = Get-Command python -ErrorAction SilentlyContinue
    if ($null -eq $pythonCommand) {
        $pythonCommand = Get-Command py -ErrorAction Stop
    }
    $python = $pythonCommand.Source
}
$backendProcess = $null
$exitCode = 1

try {
    $backendProcess = Start-Process -FilePath $python `
        -ArgumentList @((Join-Path $repo "backend/server.py"), "--host", "127.0.0.1", "--port", "$Port") `
        -WorkingDirectory $repo -RedirectStandardOutput $backendLog `
        -RedirectStandardError $backendErrorLog -PassThru -WindowStyle Hidden
    Set-Content -Path $pidFile -Value $backendProcess.Id -Encoding ascii

    $ready = $false
    for ($attempt = 0; $attempt -lt 50; $attempt++) {
        try {
            $health = Invoke-RestMethod -Uri "http://127.0.0.1:$Port/api/v1/health" -TimeoutSec 1
            if ($health.ok -eq $true) {
                $ready = $true
                break
            }
        } catch {
            Start-Sleep -Milliseconds 100
        }
    }
    if (-not $ready) {
        throw "AIWatch backend did not become ready on port $Port. See $backendLog"
    }

    $runner = Join-Path $repo "qemu/qemu_runner.py"
    $backendUrl = "http://127.0.0.1:$Port"
    & $python $runner --backend-url $backendUrl --frames $Frames --interval $Interval 2>&1 | Tee-Object -FilePath $qemuLog
    $exitCode = $LASTEXITCODE
} catch {
    Write-Error $_
    $exitCode = 1
} finally {
    if ($backendProcess -and -not $KeepBackend) {
        if (-not $backendProcess.HasExited) {
            Stop-Process -Id $backendProcess.Id -Force -ErrorAction SilentlyContinue
            $backendProcess.WaitForExit()
        }
        Remove-Item -LiteralPath $pidFile -Force -ErrorAction SilentlyContinue
    } elseif ($backendProcess) {
        Write-Host "[AIWatch] backend kept running (PID $($backendProcess.Id)); use scripts/stop.ps1 to stop it"
    }
}
exit $exitCode
