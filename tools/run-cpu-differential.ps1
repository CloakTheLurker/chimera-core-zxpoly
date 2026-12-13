# CPU differential on Windows: the same two steps as run-cpu-differential.sh,
# with the JDK from PATH and the comparison run inside WSL (where the core is
# built by meson).
#
# Usage: powershell -File tools/run-cpu-differential.ps1 [case count] [seed]

param(
    [int] $Count = 200,
    [string] $Seed = "5A17C0DE"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root

$work = "build/cpu-differential"
$classes = "build/java-oracle"
New-Item -ItemType Directory -Force $work, $classes | Out-Null

if (-not (Test-Path "extern/zxpoly/zxpoly-z80/src/main/java")) {
    Write-Error "extern/zxpoly is missing; fetch it with tools/fetch-zxpoly.sh"
}

if (-not (Test-Path "build/native/core/zxpoly-cpu-differential")) {
    Write-Error "build first: meson setup build/native . ; meson compile -C build/native (in WSL)"
}

$sources = @()
$sources += Get-ChildItem -Recurse -Filter *.java "extern/zxpoly/zxpoly-z80/src/main/java" | ForEach-Object { $_.FullName }
$sources += (Join-Path $root "tools/cpu-oracle/CpuOracle.java")

& javac --release 17 -nowarn -d $classes @sources
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& java -cp $classes CpuOracle --cases $work/cases.txt --expected $work/expected.txt --count $Count --seed $Seed
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

wsl -d Ubuntu -- bash -lc "cd '/mnt/c/Users/admin/Documents/AIOpenChamber/Chimera Dev/chimera-core-zxpoly' && ./build/native/core/zxpoly-cpu-differential build/cpu-differential/cases.txt build/cpu-differential/expected.txt"
exit $LASTEXITCODE
