# Launches the real Rumble Racing native port (build-32/rr_game.exe).
#
# Usage (from anywhere):
#   .\tools\run_game.ps1                          # build if needed + open playable window (audio + intro movies on)
#   .\tools\run_game.ps1 -NoBuild -SkipMovies     # launch immediately, skip intro .FLM/.LSC movies
#   .\tools\run_game.ps1 -Profile                 # enable per-frame [prof] timings in local\rr_game.log
#   .\tools\run_game.ps1 -Headless -Seconds 15    # headless debug run (15s watchdog + resolved stack log)
param(
    [switch]$Headless,
    [int]$Seconds = 0,          # 0 = auto (no watchdog in windowed play mode, 15s in -Headless mode; <0 disables even in -Headless)
    [switch]$SkipMovies,
    [switch]$NoAudio,
    [switch]$Profile,
    [string]$McDir = "",        # defaults to local\memcard_play
    [switch]$Verbose,           # show every "[rr] stub called" first-hit line
    [switch]$NoBuild
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo

if (-not $NoBuild) {
    cmake --build build-32 --target rr_game
    if ($LASTEXITCODE -ne 0) { Write-Error "build failed" }
}

$exe = Join-Path $repo "build-32\rr_game.exe"
if (-not (Test-Path $exe)) { Write-Error "executable not found at $exe (run without -NoBuild)" }

$discDir = Join-Path $repo "ps2gamefiles\extracted"
if (-not (Test-Path (Join-Path $discDir "SLUS_201.74"))) {
    Write-Error "extracted disc not found at $discDir"
}

$mcPath = if ($McDir) { $McDir } else { Join-Path $repo "local\memcard_play" }
New-Item -ItemType Directory -Force $mcPath | Out-Null

$logDir = Join-Path $repo "local"
New-Item -ItemType Directory -Force $logDir | Out-Null
$log = Join-Path $logDir "rr_game.log"

$managedVars = @(
    "RR_DISC_DIR", "RR_MC_DIR", "RR_GAME_SECONDS", "RR_WINDOW", "RR_NO_VIDEO",
    "RR_NO_AUDIO", "RR_SKIP_MOVIES", "RR_PLAY_MOVIES", "RR_STUB_QUIET",
    "RR_PROFILE", "RR_INPUT_SCRIPT", "RR_MAX_FRAMES",
    # test/debug/parity knobs that would break an interactive session if left over in the shell
    "RR_SCENARIO", "RR_PARITY_OUT", "RR_PACING", "RR_PACE", "RR_AUDIO_DUMP",
    "RR_SCREENSHOT", "RR_SCREENSHOT_FRAME", "RR_TEST_FINISH_FRAME", "RR_MAX_MOVIE_FRAMES",
    "RR_MAX_SPLASH_FRAMES", "RR_MOVIE_SCREENSHOT", "RR_MOVIE_SCREENSHOT_FRAME", "RR_FORCE_SAVE"
)
$playOnlyClear = @(
    "RR_NO_VIDEO", "RR_INPUT_SCRIPT", "RR_MAX_FRAMES", "RR_PLAY_MOVIES",
    "RR_SCENARIO", "RR_PARITY_OUT", "RR_PACING", "RR_PACE", "RR_AUDIO_DUMP",
    "RR_SCREENSHOT", "RR_SCREENSHOT_FRAME", "RR_TEST_FINISH_FRAME", "RR_MAX_MOVIE_FRAMES",
    "RR_MAX_SPLASH_FRAMES", "RR_MOVIE_SCREENSHOT", "RR_MOVIE_SCREENSHOT_FRAME", "RR_FORCE_SAVE"
)
$savedEnv = @{}
foreach ($v in $managedVars) {
    $item = Get-Item -Path "Env:$v" -ErrorAction SilentlyContinue
    $savedEnv[$v] = if ($null -ne $item) { $item.Value } else { $null }
}

function Set-OrClearEnv([string]$Name, [string]$Value) {
    if ($null -eq $Value -or $Value -eq "") {
        Remove-Item -Path "Env:$Name" -ErrorAction SilentlyContinue
    } else {
        Set-Item -Path "Env:$Name" -Value $Value
    }
}

$rc = 0
try {
    $watchdogSecs = if ($Seconds -gt 0) { $Seconds } elseif ($Headless -and $Seconds -eq 0) { 15 } else { 0 }

    Set-OrClearEnv "RR_DISC_DIR"     $discDir
    Set-OrClearEnv "RR_MC_DIR"       $mcPath
    Set-OrClearEnv "RR_GAME_SECONDS" "$watchdogSecs"
    Set-OrClearEnv "RR_STUB_QUIET"   $(if ($Verbose) { $null } else { "1" })
    Set-OrClearEnv "RR_SKIP_MOVIES"  $(if ($SkipMovies) { "1" } else { $null })
    Set-OrClearEnv "RR_NO_AUDIO"     $(if ($NoAudio) { "1" } else { $null })
    Set-OrClearEnv "RR_PROFILE"      $(if ($Profile) { "1" } else { $null })

    if ($Headless) {
        Set-OrClearEnv "RR_WINDOW" $null
    } else {
        Set-OrClearEnv "RR_WINDOW" "1"
        foreach ($v in $playOnlyClear) { Set-OrClearEnv $v $null }
    }

    $wdDesc = if ($watchdogSecs -gt 0) { "${watchdogSecs}s" } else { "no watchdog" }
    $modeDesc = if ($Headless) { "headless ($wdDesc)" } else { "windowed ($wdDesc, mc=$mcPath)" }
    Write-Host "Launching rr_game.exe [$modeDesc]..." -ForegroundColor Cyan
    if (-not $Headless) {
        Write-Host "  controls: arrows/WASD = steer/accel/brake | Z/Space/Enter = X (confirm/accel)" -ForegroundColor DarkGray
        Write-Host "            X/Esc/Backspace = Triangle (back) | C/LShift = Square | V/LCtrl = Circle" -ForegroundColor DarkGray
        Write-Host "            Q/E = L1/R1 | Enter/P = Start | Tab = Select | close the window to quit" -ForegroundColor DarkGray
        Write-Host "  log: $log" -ForegroundColor DarkGray
    }

    # rr_game writes everything to stderr; run through cmd so the redirect produces plain text.
    cmd /c "`"$exe`" 2> `"$log`""
    $rc = $LASTEXITCODE
} finally {
    foreach ($v in $managedVars) {
        Set-OrClearEnv $v $savedEnv[$v]
    }
}

$meaning = @{ 0 = "game_main returned"; 2 = "setup error"; 3 = "FAULT"; 4 = "watchdog (hang or still running)" }[$rc]
if (-not $meaning) { $meaning = "exit $rc" }
Write-Host "exit code $rc = $meaning" -ForegroundColor Cyan

if ($Headless -or $rc -eq 3 -or $rc -eq 4) {
    # Resolve addresses with llvm-nm from the llvm-mingw toolchain (../toolchains or $env:RR_LLVM_MINGW).
    $tc = if ($env:RR_LLVM_MINGW) { $env:RR_LLVM_MINGW } else {
        (Get-ChildItem (Join-Path $repo "..\toolchains") -Directory -Filter "llvm-mingw-*" -ErrorAction SilentlyContinue | Select-Object -First 1).FullName
    }
    $oldPath = $env:PATH
    try {
        if ($tc) { $env:PATH = (Join-Path $tc "bin") + ";" + $env:PATH }
        # Hide libc++ frames (the stub counter's std::map) so the game's own call chain stands out.
        python tools\resolve_addrs.py $exe $log | Where-Object { $_ -notmatch '<Z+N[K]?St3__1' }
    } finally {
        $env:PATH = $oldPath
    }
}

Write-Host "log: $log" -ForegroundColor Cyan
exit 0
