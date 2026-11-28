# Stage research: four short offline runs of the built game, each writing the game's fight setup (TTT2_SETUP_DUMP)
# as the fight starts, so the stage and music fields can be found by comparing them. Nothing is changed in the game.
param([string]$Game = "$env:USERPROFILE\Downloads\TTT2-New-Game-Test-3\TTT2 New Game Test 3", [int]$Seconds = 80)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $Game 'ttt2.exe'
if (-not (Test-Path $exe)) { Write-Host "No ttt2.exe in $Game - build the game in the client's SETUP first." -ForegroundColor Red; exit 1 }
$out = Join-Path $PSScriptRoot '..\logs\stage2'
New-Item -ItemType Directory -Force -Path $out | Out-Null
Get-ChildItem $out | Remove-Item -Recurse -Force
$runs = @(
  @{ Name = 'menus_cell1'; Env = @{ TTT2_BOOT = 'versus'; TTT2_DIRECT_LOOPBACK = '2'; TTT2_FASTVS = '0'; TTT2_VS_RIGHTS = '1' } },
  @{ Name = 'menus_cell2'; Env = @{ TTT2_BOOT = 'versus'; TTT2_DIRECT_LOOPBACK = '2'; TTT2_FASTVS = '0'; TTT2_VS_RIGHTS = '2' } },
  @{ Name = 'menus_cell5'; Env = @{ TTT2_BOOT = 'versus'; TTT2_DIRECT_LOOPBACK = '2'; TTT2_FASTVS = '0'; TTT2_VS_RIGHTS = '5' } },
  @{ Name = 'fast';        Env = @{ TTT2_BOOT = 'versus'; TTT2_DIRECT_LOOPBACK = '2' } }
)
foreach ($r in $runs) {
  $dir = Join-Path $out $r.Name
  New-Item -ItemType Directory -Force -Path $dir | Out-Null
  Get-ChildItem -Path (Join-Path $Game '*') -Include 'setup_*.txt','globals_*.bin','settings_*.bin' -ErrorAction SilentlyContinue | Remove-Item -Force
  $quit = Join-Path $Game 'stage_quit'
  Remove-Item $quit -ErrorAction SilentlyContinue
  $psi = New-Object System.Diagnostics.ProcessStartInfo $exe
  $psi.WorkingDirectory = $Game
  $psi.UseShellExecute = $false
  $psi.Arguments = "--log.file=true `"--app.log_root=$dir`""
  $e = $psi.EnvironmentVariables
  $e['TTT2_SETUP_DUMP'] = '1'; $e['TTT2_GLOBALS_DUMP'] = '1'; $e['TTT2_FIGHTERS'] = '14,42'; $e['TTT2_QUIT_FILE'] = $quit; $e['TTT2_UNLOCK_ALL'] = '1'
  $e['REX_UI_FULLSCREEN'] = 'false'; $e['REX_UI_WINDOW_WIDTH'] = '960'; $e['REX_UI_WINDOW_HEIGHT'] = '540'
  $e['REX_GPU_RESOLUTION_SCALE_X'] = '1'; $e['REX_GPU_RESOLUTION_SCALE_Y'] = '1'
  foreach ($k in $r.Env.Keys) { $e[$k] = $r.Env[$k] }
  Write-Host "Running $($r.Name) for $Seconds s (leave it alone)"
  $p = [System.Diagnostics.Process]::Start($psi)
  if (-not $p.WaitForExit($Seconds * 1000)) {
    New-Item -ItemType File -Force -Path $quit | Out-Null
    if (-not $p.WaitForExit(10000)) { $p.Kill() }
  }
  Remove-Item $quit -ErrorAction SilentlyContinue
  Get-ChildItem -Path (Join-Path $Game '*') -Include 'setup_*.txt','globals_*.bin','settings_*.bin' -ErrorAction SilentlyContinue | Move-Item -Destination $dir -Force
}
Write-Host 'Done. Tell Claude.' -ForegroundColor Green
