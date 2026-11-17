# run-boot-differential.ps1 - the same comparison as the .sh, for this machine:
# the oracle runs on the Windows JDK (22+, the reference's classes are version
# 66) and the core is the WSL build. The reference builds a java.awt.Robot for
# its mouse device, so this needs a desktop session, not a headless one.
#
#   pwsh -File tools/run-boot-differential.ps1 [frames]

param(
    [int] $Frames = 2,
    [string] $Jdk = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root

$jar = if ($env:ZXPOLY_JAR) { $env:ZXPOLY_JAR } else { "bin/zxpoly-emul-2.4.1.jar" }
$classes = "build/boot-oracle"
$wslRoot = "/home/cloak/zxpoly"

if (-not (Test-Path $jar)) { Write-Error "no reference jar at $jar" }
if ($Jdk -eq "") {
    if ($env:JAVA_HOME) { $Jdk = $env:JAVA_HOME }
    else { $Jdk = Split-Path -Parent (Split-Path -Parent (Get-Command javac).Source) }
}
$java = Join-Path $Jdk "bin/java.exe"
$javac = Join-Path $Jdk "bin/javac.exe"
if (-not (Test-Path $javac)) { Write-Error "no javac in $Jdk (set -Jdk to a JDK 22 or newer)" }

New-Item -ItemType Directory -Force $classes | Out-Null
& $javac -cp $jar -d $classes tools/boot-oracle/BootOracle.java
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

wsl -d Ubuntu -- bash -lc "cd $wslRoot && ./build/native/run-native --frames $Frames --dump-state" > build/boot-native.txt
& $java -cp "$jar;$classes" BootOracle --rom core/rom/zxpolytest.prom --frames $Frames > build/boot-reference.txt
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$diff = Compare-Object (Get-Content build/boot-reference.txt) (Get-Content build/boot-native.txt)
if ($null -eq $diff) {
    "boot differential: $Frames frames, the machine is the reference's"
    exit 0
}
"boot differential: the machines differ"
"--- reference:"; Get-Content build/boot-reference.txt
"--- native:"; Get-Content build/boot-native.txt
exit 1
