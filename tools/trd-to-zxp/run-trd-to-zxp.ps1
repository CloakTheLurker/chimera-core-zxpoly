# run-trd-to-zxp.ps1 - turn an edition's TR-DOS disk into a .zxp snapshot.
#
#   tools/trd-to-zxp/run-trd-to-zxp.ps1 -Trd ROMs\atw2.trd [-Out ROMs\atw2.zxp] [-Jdk <path>]
#
# See tools/trd-to-zxp/TrdToZxp.java and docs/PLAN.md.
param(
    [Parameter(Mandatory = $true)][string] $Trd,
    [string] $Out = "",
    [string] $Jdk = ""
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root
if ($Out -eq "") { $Out = [System.IO.Path]::ChangeExtension($Trd, ".zxp") }
$jar = if ($env:ZXPOLY_JAR) { $env:ZXPOLY_JAR } else { "bin/zxpoly-emul-2.4.1.jar" }
if (-not (Test-Path $jar)) {
    Write-Error "run-trd-to-zxp: no reference jar at $jar (the JAR from the 2.4.1 release)"
}
if ($Jdk -ne "") { $env:JAVA_HOME = $Jdk }
$java = Join-Path $env:JAVA_HOME "bin/java.exe"
$javac = Join-Path $env:JAVA_HOME "bin/javac.exe"
$classes = "build/trd-to-zxp"
New-Item -ItemType Directory -Force $classes | Out-Null
& $javac -cp $jar -d $classes tools/trd-to-zxp/TrdToZxp.java
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $java -cp "$jar;$classes" TrdToZxp --trd $Trd --out $Out
exit $LASTEXITCODE
