<#
.SYNOPSIS
Project-pinned REA CLI wrapper for rumble-racing-recomp (native PC port).

.DESCRIPTION
Pins GHIDRA_INSTALL_DIR, JAVA_HOME, REA_OBJDUMP_COMMAND, and project target aliases
(`slus`, `pc`, `tests`) before invoking `npx.cmd -y rea-agents@latest`.
#>

param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$Arguments
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Targets = @{
    "slus"  = Join-Path $ProjectRoot "ps2gamefiles\extracted\SLUS_201.74"
    "pc"    = Join-Path $ProjectRoot "build\rumble_racing_pc.exe"
    "tests" = Join-Path $ProjectRoot "build\rr_runtime_tests.exe"
}

$Ghidra12Dir = "D:\programas\ghidra_12.1.4_PUBLIC"
$Java21Home = "D:\programas\jdk-21"
$MingwObjdump = "C:\ProgramData\mingw64\mingw64\bin\objdump.exe"
$LlvmObjdump = "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\Llvm\x64\bin\llvm-objdump.exe"

if ((Test-Path $Ghidra12Dir) -and -not $env:GHIDRA_INSTALL_DIR) {
    $env:GHIDRA_INSTALL_DIR = $Ghidra12Dir
}
if ((Test-Path $Java21Home) -and -not $env:JAVA_HOME) {
    $env:JAVA_HOME = $Java21Home
}
if (-not $env:REA_OBJDUMP_COMMAND) {
    if (Test-Path $MingwObjdump) {
        $env:REA_OBJDUMP_COMMAND = $MingwObjdump
    }
    elseif (Test-Path $LlvmObjdump) {
        $env:REA_OBJDUMP_COMMAND = $LlvmObjdump
    }
}

if (-not $Arguments -or $Arguments.Count -eq 0) {
    $Arguments = @("--help")
}

$ResolvedArgs = foreach ($arg in $Arguments) {
    if ($Targets.ContainsKey($arg)) {
        $targetPath = $Targets[$arg]
        if (-not (Test-Path $targetPath)) {
            throw "Configured target '$arg' not found at: $targetPath"
        }
        $targetPath
    }
    else {
        $arg
    }
}

Push-Location $ProjectRoot
try {
    & npx.cmd -y rea-agents@latest @ResolvedArgs
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}
