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

$failed = $false

# 1) Two Fords battle: Planning -> Plan A -> Plan B -> commit -> start -> fighting -> skip -> report -> accept -> finished.
$steps = "wait:7;shot:1_planning;key:Digit1;wait:0.8;shot:2_plan_a;key:Digit2;wait:0.8;key:Enter;wait:1.5;shot:3_ready;key:Enter;wait:5;shot:4_fighting;key:Space;wait:2.5;shot:5_report;key:Enter;wait:1;shot:6_finished"
$log = & node (Join-Path $PSScriptRoot "web_smoke.js") $Bundle $outDir --size=1280x720 "--steps=$steps" 2>&1 | ForEach-Object { "$_" }
$log | ForEach-Object { Write-Host $_ }
if (($log | Select-String -Pattern 'Lua/JS errors: 0').Count -eq 0) {
    Write-Host "BATTLE SMOKE FAILED"
    $failed = $true
}

# 2) Small campaign: C switches to the Italy campaign; E runs the scripted season 1
#    (set_order -> commit_orders -> resolve -> auto_battle -> accept_report -> season 2).
$steps2 = "wait:6;key:C;wait:1.5;shot:7_campaign;key:E;wait:3;shot:8_campaign_season2;key:C;wait:1;shot:9_battle_again"
$log2 = & node (Join-Path $PSScriptRoot "web_smoke.js") $Bundle $outDir --size=1280x720 "--steps=$steps2" 2>&1 | ForEach-Object { "$_" }
$log2 | ForEach-Object { Write-Host $_ }
if (($log2 | Select-String -Pattern 'Lua/JS errors: 0').Count -eq 0) {
    Write-Host "CAMPAIGN SMOKE FAILED"
    $failed = $true
}

# 3) Same season through the CLI simulator must give the identical checksum.
$clientMatch = [regex]::Match(($log2 -join "`n"), 'SMOKE:CAMPAIGN_CHECKSUM=(\S+)')
$clientChecksum = if ($clientMatch.Success) { $clientMatch.Groups[1].Value } else { "" }
$simulator = Join-Path $root "out\dev\simulator.exe"
if (-not (Test-Path $simulator)) { $simulator = Join-Path $root "out\dev-msvc\simulator.exe" }
if ($clientChecksum -ne "") {
    Write-Host "CLIENT CAMPAIGN CHECKSUM: $clientChecksum"
    if (Test-Path $simulator) {
        $simOut = & $simulator --scenario italy --seed 42 --seasons 1 2>&1 | ForEach-Object { "$_" }
        $simMatch = [regex]::Match(($simOut -join "`n"), 'checksum=(\S+)')
        $cliChecksum = if ($simMatch.Success) { $simMatch.Groups[1].Value } else { "" }
        Write-Host "CLI CAMPAIGN CHECKSUM:    $cliChecksum"
        if ($clientChecksum -ne $cliChecksum -or $cliChecksum -eq "") {
            Write-Host "CAMPAIGN PARITY FAILED"
            $failed = $true
        } else {
            Write-Host "CAMPAIGN PARITY OK"
        }
    } else {
        Write-Host "simulator.exe not built; parity check skipped"
    }
} else {
    Write-Host "CLIENT CAMPAIGN CHECKSUM MISSING"
    $failed = $true
}

if (-not $failed) {
    Write-Host "SMOKE OK"
    exit 0
}
Write-Host "SMOKE FAILED"
exit 1
