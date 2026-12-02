# Vendors the URLab plugin (Unreal Robotics Lab, MuJoCo for UE) into Plugins/UnrealRoboticsLab. It is NOT tracked in this
# repo: it is its own git repo, several GB with build output. This recreates it from the pinned upstream commit plus this
# repo's patch, so the plugin is the same third-party code at the same version on every machine. Safe to re-run: it skips
# the clone and patch when the folder exists, and the build when the install is already the pinned MuJoCo.
#
#   powershell -ExecutionPolicy Bypass -File Scripts\setup_urlab.ps1
#
# Pin: upstream efbc5e2 + Plugins/urlab_pobox.patch (13 commits: UE 5.8 API fixes, Android build, MuJoCo moved to
# 4.1.0 (86d5b44) to match the UNITE v3 contract (R17), and the MuJoCo 4.1 migration: per-geom/per-flex solmix removed).
# To change the plugin: commit inside Plugins/UnrealRoboticsLab, then
#   git -C Plugins/UnrealRoboticsLab format-patch efbc5e2 --stdout > Plugins/urlab_pobox.patch
$ErrorActionPreference = 'Stop'
$UrlabBase   = 'efbc5e2'
$MuJoCoPin   = '4001000'   # mjVERSION_HEADER of MuJoCo 4.1.0 (contracts.lock.json "mujoco": "4.1.0")
$root   = Split-Path -Parent $PSScriptRoot
$plugin = Join-Path $root 'Plugins/UnrealRoboticsLab'
$patch  = Join-Path $root 'Plugins/urlab_pobox.patch'

if (-not (Test-Path $plugin)) {
    git clone https://github.com/URLab-Sim/UnrealRoboticsLab $plugin
    if ($LASTEXITCODE) { throw 'git clone failed' }
    git -C $plugin checkout -q $UrlabBase
    git -C $plugin -c user.name=setup_urlab -c user.email=setup_urlab@localhost am $patch
    if ($LASTEXITCODE) { throw 'git am of Plugins/urlab_pobox.patch failed' }
    git -C $plugin submodule update --init --recursive   # the patch moves MuJoCo's gitlink to 4.1.0
    if ($LASTEXITCODE) { throw 'submodule update failed' }
}

# the MuJoCo source the plugin builds must be the contract's (R17)
$ver = Select-String -Path (Join-Path $plugin 'third_party/MuJoCo/src/include/mujoco/mujoco.h') -Pattern '#define mjVERSION_HEADER (\d+)' |
    ForEach-Object { $_.Matches[0].Groups[1].Value }
if ($ver -ne $MuJoCoPin) { throw "URLab's MuJoCo source is mjVERSION_HEADER $ver, the contract pins 4.1.0 ($MuJoCoPin)" }

# CoACD's build.ps1 hard-codes the "Visual Studio 17 2022" generator; on a machine with only VS 2026 use that.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$coacd   = Join-Path $plugin 'third_party/CoACD/build.ps1'
if ((Test-Path $vswhere) -and -not (& $vswhere -version '[17.0,18.0)' -property installationPath) -and
    (& $vswhere -version '[18.0,19.0)' -property installationPath)) {
    (Get-Content -Raw $coacd).Replace('"Visual Studio 17 2022"', '"Visual Studio 18 2026"') | Set-Content -NoNewline $coacd
}

# (re)build the third-party libraries when the installed MuJoCo is not the pinned one
$installed = Join-Path $plugin 'third_party/install/MuJoCo/include/mujoco/mujoco.h'
$have = if (Test-Path $installed) {
    Select-String -Path $installed -Pattern '#define mjVERSION_HEADER (\d+)' | ForEach-Object { $_.Matches[0].Groups[1].Value }
} else { '' }
if ($have -ne $MuJoCoPin) {
    Push-Location (Join-Path $plugin 'third_party')   # build_all.ps1 uses relative paths
    try { powershell -ExecutionPolicy Bypass -File .\build_all.ps1 } finally { Pop-Location }
}

# URLab's MJCF importer preprocesses meshes with the engine's Python and asks for packages on first import; under
# -unattended that dialog cancels the import. Install them and store the path so it never shows.
$uePython = Join-Path $(if ($env:UE_ROOT) { $env:UE_ROOT } else { 'C:\Program Files\Epic Games\UE_5.8' }) 'Engine\Binaries\ThirdParty\Python3\Win64\python.exe'
if (Test-Path $uePython) {
    & $uePython -m pip install --disable-pip-version-check -q trimesh numpy scipy networkx Pillow
    [IO.File]::WriteAllText((Join-Path $plugin 'Config/LocalUnrealRoboticsLab.ini'), "[PythonSettings]`nPythonPath=$uePython`n")
} else {
    Write-Warning "UE 5.8 Python not found at ${uePython} (set UE_ROOT): MJCF imports in commandlets will cancel"
}
Write-Host "URLab ready: upstream $UrlabBase + urlab_pobox.patch, MuJoCo 4.1.0"
