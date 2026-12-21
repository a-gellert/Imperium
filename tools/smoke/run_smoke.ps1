# Headless smoke test of the Defold web bundle with the native sim_ext session.
# Requires: node + Edge/Chrome (see web_smoke.js), bundle built by clients/defold/build_web.ps1.
# Usage: powershell -ExecutionPolicy Bypass -File tools/smoke/run_smoke.ps1
param(
    [string]$Bundle = "",
    [string]$Out = "out\smoke"
)
$ErrorActionPreference = "Continue"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
if ($Bundle -eq "") { $Bundle = Join-Path $root "out\defold-web\Imperium" }
$outDir = Join-Path $root $Out
if (-not (Test-Path $Bundle)) {
    Write-Error "Bundle not found: $Bundle. Run clients\defold\build_web.ps1 first."
    exit 2
}
# Scenario: Planning -> Plan A -> Plan B -> commit -> start -> fighting -> skip -> report -> accept -> finished.
$steps = "wait:7;shot:1_planning;key:Digit1;wait:0.8;shot:2_plan_a;key:Digit2;wait:0.8;key:Enter;wait:1.5;shot:3_ready;key:Enter;wait:5;shot:4_fighting;key:Space;wait:2.5;shot:5_report;key:Enter;wait:1;shot:6_finished"
$log = & node (Join-Path $PSScriptRoot "web_smoke.js") $Bundle $outDir --size=1280x720 "--steps=$steps" 2>&1 | ForEach-Object { "$_" }
$log | ForEach-Object { Write-Host $_ }
if (($log | Select-String -Pattern 'Lua/JS errors: 0').Count -gt 0) {
    Write-Host "SMOKE OK"
    exit 0
}
Write-Host "SMOKE FAILED"
exit 1
