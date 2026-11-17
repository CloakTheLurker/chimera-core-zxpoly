# run-sound-differential.ps1 - the same comparison as the .sh: the sound the
# machine makes against the reference's, sample by sample.
#
# Both machines are driven by the same port-write script (tools/sound-test.txt,
# "frame port value"), and each frame's 960 stereo pairs are written out. The
# script needs a desktop session: the reference builds a java.awt.Robot for its
# mouse device.
#
#   pwsh -File tools/run-sound-differential.ps1 [frames]

param(
    [int] $Frames = 80,
    [string] $Script = "tools/sound-test.txt",
    [string] $Jdk = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root

$samplesPerFrame = 960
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
$version = (& $javac -version 2>&1) -join ' '
if ($version -match 'javac (\d+)' -and [int]$matches[1] -lt 22) {
    Write-Error "$javac is $version; the reference needs a JDK 22 or newer (set -Jdk or JAVA_HOME)"
}

New-Item -ItemType Directory -Force $classes | Out-Null
& $javac -cp $jar -d $classes tools/boot-oracle/BootOracle.java
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

wsl -d Ubuntu -- bash -lc "cd $wslRoot && ./build/native/run-native --frames $Frames --sound-script $Script --dump-audio build/sound-native.bin" | Out-Null
$env:BOOT_DUMP_AUDIO = "build/sound-reference.bin"
$env:BOOT_SOUND_SCRIPT = $Script
& $java -cp "$jar;$classes" BootOracle --rom core/rom/zxpolytest.prom --frames $Frames | Out-Null
Remove-Item Env:BOOT_DUMP_AUDIO -ErrorAction SilentlyContinue
Remove-Item Env:BOOT_SOUND_SCRIPT -ErrorAction SilentlyContinue
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$native = [System.IO.File]::ReadAllBytes((Join-Path $root "build/sound-native.bin"))
$reference = [System.IO.File]::ReadAllBytes((Join-Path $root "build/sound-reference.bin"))
$expected = $Frames * $samplesPerFrame * 4
if ($native.Length -ne $expected -or $reference.Length -ne $expected) {
    "sound differential: sizes are $($native.Length) and $($reference.Length), expected $expected"
    exit 1
}

function PairEquals([byte[]] $a, [int] $i, [byte[]] $b, [int] $j) {
    return ($a[$i * 4] -eq $b[$j * 4] -and $a[$i * 4 + 1] -eq $b[$j * 4 + 1] -and
        $a[$i * 4 + 2] -eq $b[$j * 4 + 2] -and $a[$i * 4 + 3] -eq $b[$j * 4 + 3])
}
# The reference cuts a frame in the middle of a prefixed instruction, so a tone
# edge can land on the other side of a sample boundary: a pair that is the
# reference's value within two samples is the same waveform. Anything else is a
# real difference.
$shifted = 0
$hard = 0
$firstHard = -1
for ($i = 0; $i -lt $expected / 4; $i++) {
    if (PairEquals $native $i $reference $i) {
        continue
    }
    $frameStart = [Math]::Floor($i / $samplesPerFrame) * $samplesPerFrame
    $frameEnd = $frameStart + $samplesPerFrame - 1
    $matched = $false
    foreach ($d in @(-2, -1, 1, 2)) {
        $j = $i + $d
        if ($j -ge $frameStart -and $j -le $frameEnd -and (PairEquals $native $i $reference $j)) {
            $matched = $true
        }
    }
    if ($matched) { $shifted++ }
    else {
        if ($firstHard -lt 0) { $firstHard = $i }
        $hard++
    }
}
if ($hard -eq 0 -and $shifted -eq 0) {
    "sound differential: $Frames frames, $($Frames * $samplesPerFrame) stereo pairs, identical"
    exit 0
}
if ($hard -eq 0) {
    "sound differential: $Frames frames, $($Frames * $samplesPerFrame) stereo pairs, identical except $shifted pair(s) one or two samples from a boundary (the frame cut)"
    exit 0
}
$frame = [Math]::Floor($firstHard / $samplesPerFrame)
"sound differential: $hard of $($Frames * $samplesPerFrame) pairs differ; the first at frame $frame, sample $($firstHard % $samplesPerFrame) (and $shifted one or two samples from a boundary)"
exit 1
