# Dot-source this script to activate the project-local ESP-IDF installation.
$aiwatchRoot = Split-Path -Parent $PSScriptRoot
$aiwatchSdkRoot = Join-Path $aiwatchRoot 'esp-idf-env'
$env:IDF_PATH = Join-Path $aiwatchSdkRoot 'v6.1.1\esp-idf'
$env:IDF_TOOLS_PATH = Join-Path $aiwatchSdkRoot 'tools'
$env:IDF_PYTHON_ENV_PATH = Join-Path $aiwatchSdkRoot 'python-env-v6.1.1'
$env:PYTHONUTF8 = '1'
if (-not $env:IDF_COMPONENT_CACHE_PATH) {
    $env:IDF_COMPONENT_CACHE_PATH = Join-Path $aiwatchSdkRoot 'component-cache'
}
if (-not $env:CCACHE_DIR) {
    $env:CCACHE_DIR = Join-Path $aiwatchSdkRoot 'ccache'
}
$aiwatchPython = Join-Path $env:IDF_PYTHON_ENV_PATH 'Scripts\python.exe'

if (-not (Test-Path -LiteralPath $aiwatchPython) -or
    -not (Test-Path -LiteralPath (Join-Path $env:IDF_PATH 'export.ps1'))) {
    throw 'The project-local ESP-IDF installation is missing.'
}

# Deduplicate before assigning PATH so an inherited, nearly full value does not
# overflow when the Python directory is prepended. Keep the first occurrence
# and the order of all distinct entries; only this process is affected.
$aiwatchPathEntries = @((Join-Path $env:IDF_PYTHON_ENV_PATH 'Scripts')) + @($env:Path -split ';')
$env:Path = ($aiwatchPathEntries | Where-Object { $_ } | Select-Object -Unique) -join ';'
. (Join-Path $env:IDF_PATH 'export.ps1')

if ($LASTEXITCODE -ne 0) {
    throw 'ESP-IDF activation failed. See the diagnostic output above.'
}

# The SDK export prepends its own tools on every activation.
$env:Path = (($env:Path -split ';' | Where-Object { $_ } | Select-Object -Unique) -join ';')

# Invoke the selected venv explicitly, independent of Windows .py associations.
# --no-hints uses normal subprocess output, avoiding async named pipes.
function global:idf.py {
    & (Join-Path $env:IDF_PYTHON_ENV_PATH 'Scripts\python.exe') `
        (Join-Path $env:IDF_PATH 'tools\idf.py') --no-hints @args
}
