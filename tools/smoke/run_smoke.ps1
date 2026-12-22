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
$simulator = Join-Path $root "out\dev\simulator.exe"
if (-not (Test-Path $simulator)) { $simulator = Join-Path $root "out\dev-msvc\simulator.exe" }

function Run-Steps([string]$steps) {
    $log = & node (Join-Path $PSScriptRoot "web_smoke.js") $Bundle $outDir --size=1280x720 "--steps=$steps" 2>&1 | ForEach-Object { "$_" }
    $log | ForEach-Object { Write-Host $_ }
    return $log
}

function Check-Errors([object[]]$log, [string]$name) {
    if (($log | Select-String -Pattern 'Lua/JS errors: 0').Count -eq 0) {
        Write-Host "$name SMOKE FAILED"
        return $false
    }
    return $true
}

function Check-Parity([object[]]$log, [string]$pattern, [string]$cliArgs, [string]$label) {
    $m = [regex]::Match(($log -join "`n"), $pattern)
    $client = if ($m.Success) { $m.Groups[1].Value } else { "" }
    if ($client -eq "") {
        Write-Host "$label CLIENT CHECKSUM MISSING"
        return $false
    }
    Write-Host "$label CLIENT CHECKSUM: $client"
    if (-not (Test-Path $simulator)) {
        Write-Host "$label CLI simulator not built; parity check skipped"
        return $true
    }
    $cli = $cliArgs.Split(' ')
    $simOut = & $simulator $cli --seed 42 2>&1 | ForEach-Object { "$_" }
    $simMatch = [regex]::Match(($simOut -join "`n"), 'checksum=(\S+)')
    $cli = if ($simMatch.Success) { $simMatch.Groups[1].Value } else { "" }
    Write-Host "$label CLI CHECKSUM:    $cli"
    if ($client -ne $cli -or $cli -eq "") {
        Write-Host "$label PARITY FAILED"
        return $false
    }
    Write-Host "$label PARITY OK"
    return $true
}

# Screen coordinates below are page pixels of the 1280x720 viewport (the canvas is letterboxed:
# page = 37 + game_x * 0.942, (720 - game_y) * 0.942).

# 1) Two Fords skirmish from the menu: C opens it; plan A, plan B, confirm, attack, skip, results, accept.
$steps = "wait:7;shot:0_menu;key:C;wait:1.5;shot:1_planning;key:Digit1;wait:0.8;shot:2_plan_a;key:Digit2;wait:0.8;key:Enter;wait:1.5;shot:3_ready;key:Enter;wait:5;shot:4_fighting;key:Space;wait:3;shot:5_report;key:Enter;wait:1;shot:6_finished"
$log = Run-Steps $steps
if (-not (Check-Errors $log "BATTLE")) { $failed = $true }
if (($log | Select-String -Pattern 'SMOKE:BATTLE_DONE phase=report').Count -eq 0) { Write-Host "BATTLE DID NOT FINISH"; $failed = $true }

# 2) Short Italy campaign: I opens it, E plays the scripted season 1 (same commands as the CLI).
$steps2 = "wait:7;key:I;wait:1.5;shot:7_campaign;key:E;wait:3;shot:8_campaign_season2"
$log2 = Run-Steps $steps2
if (-not (Check-Errors $log2 "CAMPAIGN")) { $failed = $true }
if (-not (Check-Parity $log2 'SMOKE:CAMPAIGN_CHECKSUM=(\S+)' "--scenario italy --seasons 1" "ITALY CAMPAIGN")) { $failed = $true }

# 2b) Player-commanded campaign battle: end season 1 without orders, Samnium attacks Capua;
#     "Command" opens the battle screen, the "Hold the line" tactic is chosen and the battle runs.
$steps2b = "wait:7;key:I;wait:1.5;click:1058,638;wait:4;shot:9_battle_prompt;click:461,432;wait:1.5;click:977,323;wait:0.6;shot:9b_stance_hold;click:1058,638;wait:8;shot:9c_stance_fight"
$log2b = Run-Steps $steps2b
if (-not (Check-Errors $log2b "STANCE")) { $failed = $true }
if (($log2b | Select-String -Pattern 'SMOKE:STANCE hold').Count -eq 0) { Write-Host "BATTLE STANCE FAILED"; $failed = $true }

# 3) Stage 5 slice (30 provinces, 6 countries): S opens it; RU mode; E plays scripted season 1;
#    click Rome, open the build picker (all slots used: options greyed with reasons), close it, open the
#    recruit picker and order militia; Esc to the menu and Continue the autosave;
#    then S restarts a clean slice and F plays all 16 seasons.
$steps3 = "wait:7;key:S;wait:1.5;shot:10_slice;key:L;wait:0.8;shot:10_slice_ru;key:E;wait:6;shot:11_slice_season2;click:430,400;wait:0.6;click:975,342;wait:1;shot:12_slice_build_picker;key:Escape;wait:0.5;click:1141,342;wait:1;shot:12b_slice_recruit_picker;click:602,201;wait:1;shot:13_slice_recruit_order;key:Escape;wait:1;shot:13b_menu_continue;click:320,264;wait:2;shot:13c_continued;key:S;wait:1.5;key:F;wait:30;shot:14_slice_finished"
$log3 = Run-Steps $steps3
if (-not (Check-Errors $log3 "SLICE")) { $failed = $true }
if (-not (Check-Parity $log3 'SMOKE:CAMPAIGN_CHECKSUM=(\S+)' "--scenario italy_slice --seasons 1" "SLICE SEASON 1")) { $failed = $true }
if (-not (Check-Parity $log3 'SMOKE:CAMPAIGN_FINAL_CHECKSUM=(\S+)' "--scenario italy_slice --seasons 16" "SLICE FULL")) { $failed = $true }
if (($log3 | Select-String -Pattern 'SMOKE:ORDER recruit').Count -eq 0) { Write-Host "RECRUIT ORDER FAILED"; $failed = $true }
if (($log3 | Select-String -Pattern 'SMOKE:CONTINUE season=2').Count -eq 0) { Write-Host "CONTINUE FROM SAVE FAILED"; $failed = $true }

if (-not $failed) {
    Write-Host "SMOKE OK"
    exit 0
}
Write-Host "SMOKE FAILED"
exit 1
