<#
.SYNOPSIS
  Acceptance check for one brain in PoBoxUnreal: does this app load it unchanged, and how does it do in the ring?

.DESCRIPTION
  Used by PoPunkouterSoftware/scripts/global/unite_pipeline.py after a brain becomes portable, and by hand:
    powershell -File Scripts/accept_brain.ps1 -Brain <path to .onnx> [-NoBuild]
  1. Builds the editor target when any Source file is newer than the module DLL (skip with -NoBuild).
  2. Runs the in-game self-test with that brain: L_Ring -game -BoxSelfTest -BoxBrain=<onnx>. The brain goes
     through BoxPolicy::Verify exactly as in play (sidecar + lock hashes, R14; a foreign brain must be portable, R41).
     The self-test stands both R1s, commands 0.5 m/s forward from 5 s to 8 s, then shoves them.
  3. Prints the log lines it used, then ONE JSON line (the verdict the pipeline reads):
     {"app":"PoBoxUnreal","accepted":true|false,"refused":null|"<reason>","fighters":[{"prefix","loaded",
      "policy_steps","falls"}],"selftest_done":true|false,"log":"<path>"}
  accepted = the policy loaded and ran (policy steps > 0) for every fighter. Falls are reported, not judged:
  the self-test's walk command and shove are harder than a stand brain was trained for.
  Exit code: 0 accepted, 1 refused or not run, 2 build/launch failure.
#>
param(
    [Parameter(Mandatory = $true)][string]$Brain,
    [switch]$NoBuild,
    [int]$TimeoutS = 300
)
$ErrorActionPreference = 'Stop'
$Root = Split-Path $PSScriptRoot -Parent
$UeRoot = if ($env:UE_ROOT) { $env:UE_ROOT } else { 'C:\Program Files\Epic Games\UE_5.8' }
$Proj = Join-Path $Root 'PoBoxUnreal.uproject'
$Log = Join-Path $Root 'Saved\Logs\PoBoxUnreal.log'
$BrainPath = (Resolve-Path $Brain).Path

function Write-Verdict($obj, [int]$code) {
    Write-Output ($obj | ConvertTo-Json -Compress -Depth 5)
    exit $code
}

if (-not $NoBuild) {
    $dll = Join-Path $Root 'Binaries\Win64\UnrealEditor-PoBoxUnreal.dll'
    $built = if (Test-Path $dll) { (Get-Item $dll).LastWriteTimeUtc } else { [datetime]::MinValue }
    $newer = Get-ChildItem (Join-Path $Root 'Source') -Recurse -File | Where-Object { $_.LastWriteTimeUtc -gt $built } | Select-Object -First 1
    if ($newer) {
        Write-Host "building PoBoxUnrealEditor ($($newer.Name) is newer than the module)"
        & (Join-Path $UeRoot 'Engine\Build\BatchFiles\Build.bat') PoBoxUnrealEditor Win64 Development "-Project=$Proj" -WaitMutex -NoHotReloadFromIDE | Select-String 'Result:'
        if ($LASTEXITCODE -ne 0) {
            Write-Verdict @{ app = 'PoBoxUnreal'; accepted = $false; refused = $null; error = "editor build failed ($LASTEXITCODE)"; brain = $BrainPath } 2
        }
    }
}

if (Test-Path $Log) { Remove-Item $Log -Force }
$exe = Join-Path $UeRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
$argList = "`"$Proj`" /Game/Project/Levels/L_Ring -game -windowed -ResX=960 -ResY=540 -ForceRes -nosound -nosplash -unattended -BoxSelfTest -BoxBrain=`"$BrainPath`""
$p = Start-Process -FilePath $exe -ArgumentList $argList -PassThru
if (-not $p.WaitForExit($TimeoutS * 1000)) {
    Stop-Process -Id $p.Id -Force
    Write-Verdict @{ app = 'PoBoxUnreal'; accepted = $false; refused = $null; error = "self-test did not finish in $TimeoutS s"; brain = $BrainPath; log = $Log } 2
}
if (-not (Test-Path $Log)) {
    Write-Verdict @{ app = 'PoBoxUnreal'; accepted = $false; refused = $null; error = 'no game log written'; brain = $BrainPath } 2
}

$lines = Get-Content $Log
$lines | Select-String 'policy incompatible, refused|\[BoxSelfTest\] (FAIL|.* policy |done)' | ForEach-Object { Write-Host $_.Line }
$refusedLine = $lines | Select-String 'policy incompatible, refused' | Select-Object -First 1
$refused = $null
if ($refusedLine) {
    $m = [regex]::Match($refusedLine.Line, 'refused .+?\.onnx: (.+?) \| sidecar')
    $refused = if ($m.Success) { $m.Groups[1].Value } else { $refusedLine.Line }
}
$fighters = @()
foreach ($l in ($lines | Select-String '\[BoxSelfTest\] (\S+) policy (loaded|NOT loaded), (\d+) policy steps, (\d+) falls')) {
    $g = $l.Matches[0].Groups
    $fighters += [ordered]@{ prefix = $g[1].Value; loaded = ($g[2].Value -eq 'loaded'); policy_steps = [int64]$g[3].Value; falls = [int]$g[4].Value }
}
$done = [bool]($lines | Select-String '\[BoxSelfTest\] done')
$accepted = ($null -eq $refused) -and ($fighters.Count -gt 0) -and (@($fighters | Where-Object { -not $_.loaded -or $_.policy_steps -le 0 }).Count -eq 0)
$verdict = [ordered]@{ app = 'PoBoxUnreal'; accepted = $accepted; refused = $refused; fighters = $fighters; selftest_done = $done; brain = $BrainPath; log = $Log }
Write-Verdict $verdict ($(if ($accepted) { 0 } else { 1 }))
