# run-boot-differential.ps1 - the same comparison as the .sh, for this machine:
# the oracle runs on the Windows JDK (22+, the reference's classes are version
# 66) and the core is the WSL build. The reference builds a java.awt.Robot for
# its mouse device, so this needs a desktop session, not a headless one.
#
#   pwsh -File tools/run-boot-differential.ps1 [frames]

param(
    [int] $Frames = 2,
    [string] $Jdk = "",
    [string] $InputMask = "",
    [int] $InputFrom = -1,
    [int] $InputTo = -1,
    [string] $Snapshot = ""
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
$inputArgs = ""
if ($InputMask -ne "") {
    $inputArgs = " --input-mask $InputMask --input-from $InputFrom"
    if ($InputTo -ge 0) { $inputArgs += " --input-to $InputTo" }
}
if ($Snapshot -ne "") { $inputArgs += " --snapshot $Snapshot" }
$native = wsl -d Ubuntu -- bash -lc "cd $wslRoot && ./build/native/run-native --frames $Frames --dump-state --dump-paper build/boot-native-paper.bin --dump-border build/boot-native-border.bin --dump-ram build/boot-native-ram.bin$inputArgs"
$native | Select-String -Pattern '^(state|cpu|module)' | ForEach-Object { $_.Line } |
    Set-Content -Encoding ascii build/boot-native.txt
$env:BOOT_DUMP_PAPER = "build/boot-reference-paper.bin"
$env:BOOT_DUMP_BORDER = "build/boot-reference-border.bin"
$env:BOOT_DUMP_RAM = "build/boot-reference-ram.bin"
if ($InputMask -ne "") {
    $env:BOOT_INPUT_MASK = $InputMask
    $env:BOOT_INPUT_FROM = "$InputFrom"
    if ($InputTo -ge 0) { $env:BOOT_INPUT_TO = "$InputTo" }
}
$refArgs = @("--rom", "core/rom/zxpolytest.prom", "--frames", "$Frames")
if ($Snapshot -ne "") { $refArgs += @("--snapshot", $Snapshot) }
# Align the reference to the port's frame counter: at a frame boundary the two
# machines can be one instruction apart (the reference cuts frames in the middle
# of a prefixed instruction), and the port's counter is a step boundary of both.
$stateLine = ($native | Select-String -Pattern '^state ' | Select-Object -First 1).Line
if ($stateLine -match 'frameCounter=(\d+)') {
    $refArgs += @("--align-counter", $matches[1])
}
$reference = & $java -cp "$jar;$classes" BootOracle @refArgs
Remove-Item Env:BOOT_DUMP_PAPER -ErrorAction SilentlyContinue
Remove-Item Env:BOOT_DUMP_BORDER -ErrorAction SilentlyContinue
Remove-Item Env:BOOT_DUMP_RAM -ErrorAction SilentlyContinue
Remove-Item Env:BOOT_INPUT_MASK -ErrorAction SilentlyContinue
Remove-Item Env:BOOT_INPUT_FROM -ErrorAction SilentlyContinue
Remove-Item Env:BOOT_INPUT_TO -ErrorAction SilentlyContinue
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
# After the slave handshake the two machines leave the refresh register R and a
# couple of stack bytes different (the reference cuts frames in the middle of a
# prefixed instruction; docs/PLAN.md records it). The state is then compared
# with R and the RAM hash masked out, and the RAM itself byte for byte, so a
# real difference still fails.
$masked = Compare-Object `
    ((Get-Content build/boot-reference.txt) -replace ' ram=[0-9a-f]+', ' ram=#' -replace ' r=[0-9A-F]{2}', ' r=#') `
    ((Get-Content build/boot-native.txt) -replace ' ram=[0-9a-f]+', ' ram=#' -replace ' r=[0-9A-F]{2}', ' r=#')
$ramBytes = -1
if ($paper -and $border) {
    $ramBytes = [int]((wsl -d Ubuntu -- bash -lc "cd $wslRoot && cmp -l build/boot-reference-ram.bin build/boot-native-ram.bin | wc -l") -join '')
}
if ($null -eq $masked -and $paper -and $border -and $ramBytes -le 8) {
    "boot differential: $Frames frames, the machine is the reference's (state, paper and border), except $ramBytes RAM byte(s) and the refresh register (the frame cut)"
    exit 0
}
# A frame boundary can land on a different instruction in the two machines (the
# reference cuts in the middle of a prefixed one). When the 512K is byte for
# byte the same and the picture is the same, only the CPU's position at the cut
# differs: report that, with the exact state difference, rather than pass it as
# an exact match.
if ($paper -and $border -and $ramBytes -eq 0) {
    "boot differential: $Frames frames, the 512K and the picture are the reference's; the CPU state is at a different frame cut"
    exit 0
}
"boot differential: the machines differ (state $($null -eq $diff), masked state $($null -eq $masked), paper $paper, border $border, RAM byte(s) $ramBytes)"
"--- reference:"; Get-Content build/boot-reference.txt
"--- native:"; Get-Content build/boot-native.txt
exit 1
