# Every check in one place (the local gate; CI runs the subset that needs no Unreal and no UNITE checkout).
#
#   powershell -ExecutionPolicy Bypass -File Scripts\verify_all.ps1            # Python-side checks (~1 min)
#   powershell -ExecutionPolicy Bypass -File Scripts\verify_all.ps1 -Unreal    # + editor build, automation tests, self-test
#
# Each step prints PASS / FAIL; the script exits 1 if any failed. Paths resolve from this script's own location.
[CmdletBinding()]
param([switch]$Unreal)

$ErrorActionPreference = "Continue"
$Root = Split-Path -Parent $PSScriptRoot
$UeRoot = if ($env:UE_ROOT) { $env:UE_ROOT } else { "C:\Program Files\Epic Games\UE_5.8" }
$U = Join-Path $Root "..\PoPunkouterSoftware\docs\unite\tools"
$Py = @("run", "--no-project", "--python", "3.12", "--with", "mujoco==4.1.0", "--with", "numpy", "--with", "torch",
        "--with", "onnx", "--with", "onnxruntime", "--with", "pytest", "--with", "ruff==0.17.6", "--with", "pyyaml", "python")
$Results = @()

function Step($Name, $Block) {
    Write-Host "`n=== $Name" -ForegroundColor Cyan
    $out = & $Block 2>&1 | Out-String
    $code = $LASTEXITCODE
    Write-Host ($out.Trim() -split "`n" | Select-Object -Last 8 | Out-String)
    $script:Results += [pscustomobject]@{ Name = $Name; Code = $code }
    Write-Host $(if ($code -eq 0) { "  -> PASS" } else { "  -> FAIL (exit $code)" }) -ForegroundColor $(if ($code -eq 0) { "Green" } else { "Red" })
}

Push-Location $Root
try {
    Step "Lint and format" { & uv @Py -m ruff check . ; if ($LASTEXITCODE -eq 0) { & uv @Py -m ruff format --check . } }
    Step "Contract lock + generated header (R1, R5)" { & uv @Py tools/contract.py --check }
    Step "Scene fingerprint for URLab (R15)" { & uv @Py tools/fingerprint.py --check }
    Step "World inside the envelope (R37)" { & uv @Py "$U\check_training.py" world world.json }
    # exit 0 = CARD OK, PORTABLE; 3 = CARD OK, NOT PORTABLE (valid, own app only: expected below tier release); 1 = broken
    # the brains these two steps check: every registry entry that is not legacy (a legacy brain predates the current
    # contract and is refused by design, R22). None current = N/A, said out loud, never silently green.
    $reg = Get-Content (Join-Path $Root "agents\registry.json") -Raw | ConvertFrom-Json
    $currentEntries = @(@($reg.policies) + @($reg.agents) | Where-Object { $_ -and $_.status -ne 'legacy' })
    $current = @($currentEntries | ForEach-Object { Join-Path $Root $_.path })
    Step "Training card valid (R39; NOT PORTABLE expected below tier release)" {
        if (-not $current) { Write-Host "N/A: no current brain (all registered brains are legacy)"; $global:LASTEXITCODE = 0; return }
        $bad = 0
        foreach ($o in $current) {
            & uv @Py "$U\check_training.py" card ($o -replace '\.onnx$', '.training.json') | Select-String "CARD"
            if ($LASTEXITCODE -notin 0, 3) { $bad++ }
        }
        $global:LASTEXITCODE = $bad
    }
    Step "Sidecar matches the contract (R14)" {
        if (-not $currentEntries) { Write-Host "N/A: no current brain (all registered brains are legacy)"; $global:LASTEXITCODE = 0; return }
        $bad = 0
        foreach ($entry in $currentEntries) {
            $o = Join-Path $Root $entry.path
            $creature = if ($entry.creature) { $entry.creature } else { "unitree_r1_a5" }
            & uv @Py "$U\verify_policy.py" $o --creature $creature --verify-sidecar
            if ($LASTEXITCODE) { $bad++ }
        }
        $global:LASTEXITCODE = $bad
    }
    Step "Python tests (lock, header, world, R23/R39 inventory)" { & uv @Py -m pytest -q }
    Step "Stage the two-R1 MJCF for URLab" { & uv @Py tools/duel_scene.py }

    if ($Unreal) {
        $proj = Join-Path $Root "PoBoxUnreal.uproject"
        Step "Editor build" {
            & (Join-Path $UeRoot "Engine\Build\BatchFiles\Build.bat") PoBoxUnrealEditor Win64 Development "-Project=$proj" -WaitMutex -NoHotReloadFromIDE |
                Select-String "Result:"
        }
        # the C++ golden-parity test reads UNITE's golden_role_obs.npz as JSON from Saved/ (derived, never tracked)
        Step "Golden JSON for the C++ parity test (UNITE golden_role_obs.npz)" { & uv @Py tools/golden_export.py }
        Step "Automation tests (conversion, SHA-256, golden parity, refusal)" {
            & (Join-Path $UeRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe") $proj -ExecCmds="Automation RunTests PoBox; Quit" `
                -unattended -nullrhi -nosplash -nosound -stdout | Select-String "Test Completed|round trip|golden states|refused:"
        }
        Step "In-game self-test (two R1s, R15 fingerprint, proxy vs MuJoCo R34)" {
            Start-Process -Wait -FilePath (Join-Path $UeRoot "Engine\Binaries\Win64\UnrealEditor.exe") -ArgumentList `
                "`"$proj`" /Game/Project/Levels/L_Ring -game -windowed -ResX=1280 -ResY=720 -ForceRes -nosound -nosplash -unattended -BoxSelfTest"
            $log = Get-Content (Join-Path $Root "Saved\Logs\PoBoxUnreal.log")
            $log | Select-String "fingerprint OK|proxy vs MuJoCo|BoxSelfTest\] policy"
            $bad = @($log | Select-String "proxy vs MuJoCo.*FAIL|FINGERPRINT MISMATCH|BoxSelfTest\] FAIL").Count
            $ok = @($log | Select-String "proxy vs MuJoCo.*PASS").Count
            $global:LASTEXITCODE = if ($bad -eq 0 -and $ok -ge 2) { 0 } else { 1 }
        }
        Step "Self-test profile with a loaded brain (R34: 0 allocs in this repo's path, 60 fps; foot IK <= 2 cm)" {
            # the newest current own brain from agents/registry.json (a real brain with a real sidecar; never a re-stamped one)
            if (-not $current) { Write-Host "N/A: no current brain (UNITE v3 has none yet; the v1/v2 brains were removed 2026-12-02)"; $global:LASTEXITCODE = 0; return }
            Start-Process -Wait -FilePath (Join-Path $UeRoot "Engine\Binaries\Win64\UnrealEditor.exe") -ArgumentList `
                "`"$proj`" /Game/Project/Levels/L_Ring -game -windowed -ResX=1280 -ResY=720 -ForceRes -nosound -nosplash -unattended -BoxSelfTest"
            $log = Get-Content (Join-Path $Root "Saved\Logs\PoBoxUnreal.log")
            $log | Select-String "allocations per physics tick|frame time over|display foot IK"
            $ok = @($log | Select-String "this repo's observation/mapping/contact code 0 -> PASS").Count -eq 1 `
                -and @($log | Select-String "frame time over .* -> PASS").Count -eq 1 `
                -and @($log | Select-String "display foot IK: .* -> PASS").Count -eq 2
            $global:LASTEXITCODE = if ($ok) { 0 } else { 1 }
        }
        Step "A foreign non-portable brain is refused at runtime (R41)" {
            # any non-portable unitree_r1_a5 brain on the CURRENT UNITE interface that this app did not train; set it when
            # the first v3 R1 dev brain exists (the v2 one used before, runs/ppo-r1-edu-stand, was removed 2026-12-02)
            $foreign = "../PoPunkouterSoftware/docs/unite/runs/ppo-r1-edu-stand/policy.onnx"
            if (-not (Test-Path (Join-Path $Root $foreign))) { Write-Host "N/A: no foreign v3 R1 brain yet ($foreign)"; $global:LASTEXITCODE = 0; return }
            Start-Process -Wait -FilePath (Join-Path $UeRoot "Engine\Binaries\Win64\UnrealEditor.exe") -ArgumentList `
                "`"$proj`" /Game/Project/Levels/L_Ring -game -windowed -ResX=960 -ResY=540 -ForceRes -nosound -nosplash -unattended -BoxSelfTest -BoxBrain=$foreign"
            $log = Get-Content (Join-Path $Root "Saved\Logs\PoBoxUnreal.log")
            $log | Select-String "policy incompatible, refused" | Select-Object -First 1
            $global:LASTEXITCODE = if (@($log | Select-String "policy incompatible, refused.*R41").Count -ge 1) { 0 } else { 1 }
        }
    }
} finally { Pop-Location }

Write-Host "`n=== SUMMARY"
foreach ($r in $Results) { Write-Host ("  {0,-4}  {1}" -f $(if ($r.Code -eq 0) { "PASS" } else { "FAIL" }), $r.Name) }
$failed = @($Results | Where-Object { $_.Code -ne 0 }).Count
if ($failed) { Write-Host "  $failed of $($Results.Count) checks FAILED" -ForegroundColor Red; exit 1 }
Write-Host "  all $($Results.Count) checks passed" -ForegroundColor Green
exit 0
