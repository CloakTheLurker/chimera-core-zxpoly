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

# The reference's classes are class-file version 66, so an older javac cannot
# even read the jar: it reports "cannot find symbol" for every imported class.
$version = (& $javac -version 2>&1) -join ' '
if ($version -match 'javac (\d+)' -and [int]$matches[1] -lt 22) {
    Write-Error "$javac is $version; the reference needs a JDK 22 or newer (set -Jdk or JAVA_HOME)"
}

New-Item -ItemType Directory -Force $classes | Out-Null
& $javac -cp $jar -d $classes tools/boot-oracle/BootOracle.java
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# Only the state lines: run-native also prints its frame/audio/video hashes,
# which the reference's dump does not have. The two pictures are dumped as well
# (the 512x384 paper and the 224x320 border raster) and compared byte for byte.
$native = wsl -d Ubuntu -- bash -lc "cd $wslRoot && ./build/native/run-native --frames $Frames --dump-state --dump-paper build/boot-native-paper.bin --dump-border build/boot-native-border.bin"
$native | Select-String -Pattern '^(state|cpu|module)' | ForEach-Object { $_.Line } |
    Set-Content -Encoding ascii build/boot-native.txt
$env:BOOT_DUMP_PAPER = "build/boot-reference-paper.bin"
$env:BOOT_DUMP_BORDER = "build/boot-reference-border.bin"
$reference = & $java -cp "$jar;$classes" BootOracle --rom core/rom/zxpolytest.prom --frames $Frames
Remove-Item Env:BOOT_DUMP_PAPER -ErrorAction SilentlyContinue
Remove-Item Env:BOOT_DUMP_BORDER -ErrorAction SilentlyContinue
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$reference | Select-String -Pattern '^(state|cpu|module)' | ForEach-Object { $_.Line } |
    Set-Content -Encoding ascii build/boot-reference.txt

$diff = Compare-Object (Get-Content build/boot-reference.txt) (Get-Content build/boot-native.txt)
$paper = (Get-FileHash build/boot-reference-paper.bin).Hash -eq (Get-FileHash build/boot-native-paper.bin).Hash
$border = (Get-FileHash build/boot-reference-border.bin).Hash -eq (Get-FileHash build/boot-native-border.bin).Hash
if ($null -eq $diff -and $paper -and $border) {
    "boot differential: $Frames frames, the machine is the reference's (state, paper and border)"
    exit 0
}
"boot differential: the machines differ (state $($null -eq $diff), paper $paper, border $border)"
"--- reference:"; Get-Content build/boot-reference.txt
"--- native:"; Get-Content build/boot-native.txt
exit 1
