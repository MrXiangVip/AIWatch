param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$IdfArgs
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'activate-esp-idf.ps1')
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    & (Join-Path $env:IDF_PYTHON_ENV_PATH 'Scripts\python.exe') `
        (Join-Path $env:IDF_PATH 'tools\idf.py') --no-hints @IdfArgs
    $aiwatchExitCode = $LASTEXITCODE
} finally {
    Pop-Location
}
exit $aiwatchExitCode
