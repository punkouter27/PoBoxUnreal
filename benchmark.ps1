# Opens the training Benchmark page (benchmark/page.html) for this repo: one button runs ~10 s of the real training
# loop (training/ppo.py) and records step time, machine and machine load in benchmark/history.json (commit it to
# compare laptops). -Run: no page; runs one Benchmark in this console, records it and exits 0 (recorded) or 1.
$ErrorActionPreference = 'Stop'
$py = Join-Path $PSScriptRoot 'training/.venv/Scripts/python.exe'
if (-not (Test-Path $py)) {
    Write-Host 'Creating the training environment (training/.venv from training/requirements.txt)...'
    uv venv (Join-Path $PSScriptRoot 'training/.venv') --python 3.12
    uv pip install --python $py -r (Join-Path $PSScriptRoot 'training/requirements.txt')
}
& $py (Join-Path $PSScriptRoot 'benchmark/serve.py') @args
exit $LASTEXITCODE
