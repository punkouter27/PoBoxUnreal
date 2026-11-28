# Engine-render screenshots of the game into SCREENSHOTS/<yyMMdd>-<feature>/ (fleet rule: engine render or window-only,
# never a desktop grab). It runs the in-game self-test, which takes its shots with the engine's own HighResShot:
#   home_ladder.png                 the home overlay: fleet corners, the Elo ladder and the cup
#   opening_bell_two_r1.png         both R1s (red / blue corner tints) at the bell, the bout scoreboard
#   mannequin_display_retarget.png  the proxy hidden, the Mannequins posed by the IK Retargeter (+ foot IK <= 2 cm)
#   referee_count.png               a knockdown: the referee's count on the broadcast camera
#   diag.png                        /diag mid-session (perf, allocations, foot IK, camera, sounds)
#
#   powershell -ExecutionPolicy Bypass -File Scripts\screenshots.ps1 -Feature first-attempt
[CmdletBinding()]
param([Parameter(Mandatory)] [string]$Feature)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$UeRoot = if ($env:UE_ROOT) { $env:UE_ROOT } else { "C:\Program Files\Epic Games\UE_5.8" }
$Shots = Join-Path $Root "Saved\Screenshots\WindowsEditor"
Remove-Item $Shots -Recurse -Force -ErrorAction SilentlyContinue
Start-Process -Wait -FilePath (Join-Path $UeRoot "Engine\Binaries\Win64\UnrealEditor.exe") -ArgumentList `
    "`"$(Join-Path $Root 'PoBoxUnreal.uproject')`" /Game/Project/Levels/L_Ring -game -windowed -ResX=1280 -ResY=720 -ForceRes -nosound -nosplash -unattended -BoxSelfTest"
$Out = Join-Path $Root ("SCREENSHOTS\{0}-{1}" -f (Get-Date).ToUniversalTime().ToString("yyMMdd"), $Feature)
New-Item -ItemType Directory -Force $Out | Out-Null
$names = @("home_ladder.png", "opening_bell_two_r1.png", "mannequin_display_retarget.png", "referee_count.png", "diag.png")
$files = @(Get-ChildItem $Shots -Filter "HighresScreenshot*.png" | Sort-Object Name)
if ($files.Count -lt $names.Count) { throw "expected $($names.Count) engine screenshots, got $($files.Count) (see Saved/Logs/PoBoxUnreal.log)" }
for ($i = 0; $i -lt $names.Count; $i++) { Copy-Item $files[$i].FullName (Join-Path $Out $names[$i]) -Force }
Write-Host "wrote $($names.Count) engine-render screenshots to $Out"
