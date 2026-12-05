# Runs the real game (build-32/rr_game.exe) and prints the log with addresses resolved to function names.
# Usage (from anywhere):
#   .\tools\run_game.ps1                 # build + run, watchdog 15 s, quiet stubs
#   .\tools\run_game.ps1 -Seconds 30 -Verbose -NoBuild
param(
    [int]$Seconds = 15,
    [switch]$Verbose,   # show every "[rr] stub called" first-hit line
    [switch]$NoBuild
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo

if (-not $NoBuild) {
    cmake --build build-32 --target rr_game
    if ($LASTEXITCODE -ne 0) { Write-Error "build failed" }
}

$env:RR_DISC_DIR = Join-Path $repo "ps2gamefiles\extracted"
$env:RR_GAME_SECONDS = "$Seconds"
if ($Verbose) { Remove-Item Env:RR_STUB_QUIET -ErrorAction SilentlyContinue } else { $env:RR_STUB_QUIET = "1" }
if (-not (Test-Path (Join-Path $env:RR_DISC_DIR "SLUS_201.74"))) { Write-Error "extracted disc not found at $env:RR_DISC_DIR" }

$logDir = Join-Path $repo "local"
New-Item -ItemType Directory -Force $logDir | Out-Null
$log = Join-Path $logDir "rr_game.log"

# rr_game writes everything to stderr; run through cmd so the redirect produces plain text.
$exe = Join-Path $repo "build-32\rr_game.exe"
cmd /c "`"$exe`" 2> `"$log`""
$rc = $LASTEXITCODE
$meaning = @{ 0 = "game_main returned"; 2 = "setup error"; 3 = "FAULT"; 4 = "watchdog (hang or still running)" }[$rc]
Write-Host "exit code $rc = $meaning" -ForegroundColor Cyan

# Resolve addresses with llvm-nm from the llvm-mingw toolchain (../toolchains or $env:RR_LLVM_MINGW).
$tc = if ($env:RR_LLVM_MINGW) { $env:RR_LLVM_MINGW } else {
    (Get-ChildItem (Join-Path $repo "..\toolchains") -Directory -Filter "llvm-mingw-*" -ErrorAction SilentlyContinue | Select-Object -First 1).FullName
}
if ($tc) { $env:PATH = (Join-Path $tc "bin") + ";" + $env:PATH }
# Hide libc++ frames (the stub counter's std::map) so the game's own call chain stands out.
python tools\resolve_addrs.py $exe $log | Where-Object { $_ -notmatch '<Z+N[K]?St3__1' }
Write-Host "log: $log" -ForegroundColor Cyan
exit 0
