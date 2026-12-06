# Records a 12-second 1280x720 25 fps engine-rendered video of the UNITE worm3_crawl_v1 brain
# crawling on the boxing ring canvas in PoBoxUnreal (L_Ring).
#
#   powershell -ExecutionPolicy Bypass -File Scripts\record_worm_ring.ps1
[CmdletBinding()]
param(
    [int]$Frames = 300,
    [string]$Feature = "worm-in-ring"
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$UeRoot = if ($env:UE_ROOT) { $env:UE_ROOT } else { "C:\Program Files\Epic Games\UE_5.8" }
$Proj = Join-Path $Root "PoBoxUnreal.uproject"
$CaptureDir = Join-Path $Root "Saved\WormCapture"
$LogPath = Join-Path $Root "Saved\Logs\PoBoxUnreal.log"

Remove-Item $CaptureDir -Recurse -Force -ErrorAction SilentlyContinue

Write-Host "Launching PoBoxUnreal (L_Ring -BoxWormDemo -WormFrames=$Frames)..." -ForegroundColor Cyan
$proc = Start-Process -Wait -PassThru -FilePath (Join-Path $UeRoot "Engine\Binaries\Win64\UnrealEditor.exe") -ArgumentList `
    "`"$Proj`" /Game/Project/Levels/L_Ring -game -windowed -ResX=1280 -ResY=720 -ForceRes -nosound -nosplash -unattended -BoxWormDemo -WormFrames=$Frames"

if (Test-Path $LogPath) {
    Get-Content $LogPath | Select-String "\[BoxWorm" | Select-Object -Last 20 | ForEach-Object { Write-Host $_.Line }
}

$pngFiles = @(Get-ChildItem $CaptureDir -Filter "frame_*.png" -ErrorAction SilentlyContinue | Sort-Object Name)
if ($pngFiles.Count -lt 10) {
    throw "Expected captured frames in $CaptureDir, found $($pngFiles.Count) (exit $($proc.ExitCode); check Saved/Logs/PoBoxUnreal.log)"
}

$OutDir = Join-Path $Root ("SCREENSHOTS\{0}-{1}" -f (Get-Date).ToUniversalTime().ToString("yyMMdd"), $Feature)
New-Item -ItemType Directory -Force $OutDir | Out-Null
$Mp4 = Join-Path $OutDir "worm3_pobox_ring.mp4"

Write-Host "Encoding $($pngFiles.Count) frames to $Mp4..." -ForegroundColor Cyan
$prevEap = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& ffmpeg -y -loglevel error -framerate 25 -i (Join-Path $CaptureDir "frame_%04d.png") `
    -c:v libx264 -pix_fmt yuv420p -crf 18 -movflags +faststart $Mp4
$ffCode = $LASTEXITCODE
if ($ffCode -ne 0) { throw "ffmpeg MP4 encoding failed with exit $ffCode" }

# Also copy 3 PNG stills (start, mid, end) for quick visual inspection
$idxs = @(0, [int]($pngFiles.Count / 2), ($pngFiles.Count - 1))
$labels = @("01_start.png", "02_mid.png", "03_end.png")
for ($k = 0; $k -lt 3; $k++) {
    Copy-Item $pngFiles[$idxs[$k]].FullName (Join-Path $OutDir $labels[$k]) -Force
}
$ErrorActionPreference = $prevEap

Write-Host "Wrote video: $Mp4 ($([math]::Round((Get-Item $Mp4).Length / 1KB, 1)) KB)" -ForegroundColor Green
Write-Host "Wrote stills: $OutDir\01_start.png, 02_mid.png, 03_end.png" -ForegroundColor Green
