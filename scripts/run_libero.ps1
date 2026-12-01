param(
    [string]$Libero = "",
    [ValidateSet("standalone", "icicle-bringup")]
    [string]$Target = "standalone",
    [string]$Reference = "",
    [switch]$Preflight,
    [switch]$PrepareOnly
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$arguments = @((Join-Path $repoRoot "tools\fpga_build.py"), "--target", $Target)
if ($Libero) { $arguments += @("--libero", $Libero) }
if ($Reference) { $arguments += @("--reference", $Reference) }
if ($Preflight) { $arguments += "--preflight" }
if ($PrepareOnly) { $arguments += "--prepare-only" }
& python @arguments
if ($LASTEXITCODE -ne 0) { throw "FPGA build/preflight failed with exit code $LASTEXITCODE" }
