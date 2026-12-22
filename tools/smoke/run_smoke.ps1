# Headless smoke test of the Defold web bundle with the native sim_ext session.
# Requires: node + Edge/Chrome (see web_smoke.js), bundle built by clients/defold/build_web.ps1.
# Usage: powershell -ExecutionPolicy Bypass -File tools/smoke/run_smoke.ps1   (one browser at a time; -Parallel N for more)
param(
    [string]$Bundle = "",
    [string]$Out = "out\smoke",
    [int]$Parallel = 1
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

# Runs the scenarios in up to $Parallel headless browsers at a time; returns name -> log lines.
function Run-All([System.Collections.Specialized.OrderedDictionary]$scenarios) {
    $jobs = [ordered]@{}
    foreach ($name in $scenarios.Keys) {
        while (@($jobs.Values | Where-Object { $_.State -eq 'Running' }).Count -ge $Parallel) { Start-Sleep -Milliseconds 300 }
        $jobs[$name] = Start-Job -ArgumentList (Join-Path $PSScriptRoot "web_smoke.js"), $Bundle, $outDir, $scenarios[$name] -ScriptBlock {
            param($js, $bundle, $out, $steps)
            $log = @(& node $js $bundle $out --size=1280x720 "--steps=$steps" 2>&1 | ForEach-Object { "$_" })
            # the browser itself did not start (busy port): the game never ran, so try once more
            if ($log -match 'CDP connect failed') {
                "browser did not start, retrying"
                $log = @(& node $js $bundle $out --size=1280x720 "--steps=$steps" 2>&1 | ForEach-Object { "$_" })
            }
            $log
        }
    }
    $logs = @{}
    foreach ($name in $jobs.Keys) {
        $logs[$name] = @(Receive-Job $jobs[$name] -Wait -AutoRemoveJob)
        Write-Host "--- $name"
        $logs[$name] | ForEach-Object { Write-Host $_ }
    }
    return $logs
}

# Page position of a province's name, or of its first army token when it holds `$tokens armies.
function Spot([string]$scenario, [string]$key, [int]$tokens = 0) {
    if (-not $script:layouts[$scenario]) {
        $script:layouts[$scenario] = Get-Content (Join-Path $root "clients\defold\data\maps\$scenario.json") -Raw | ConvertFrom-Json
    }
    $layout = $script:layouts[$scenario]
    $c = ($layout.provinces | Where-Object { $_.key -eq $key }).center
    $x = $c[0]; $y = 56 + $c[1]
    if ($tokens -gt 0) { $x += (1 - ($tokens + 1) / 2) * 42 * $layout.ui_scale; $y += 34 * $layout.ui_scale }
    return "{0},{1}" -f [int](37 + $x * 0.942), [int]($y * 0.942)
}
$layouts = @{}

function Expect([object[]]$log, [string]$pattern, [int]$count, [string]$label) {
    $n = ($log | Select-String -Pattern $pattern).Count
    if ($n -ne $count) {
        Write-Host "$label FAILED: '$pattern' seen $n times, expected $count"
        $script:failed = $true
    }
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

$menuFirst = "320,264"   # first menu button: Continue when there is a save, otherwise the big campaign
$endSeason = "1106,638"   # big button in the bottom right corner
$city = "129,372"; $recruit = "273,372"   # buttons of Rome's card
$runs = [ordered]@{}

# Two Fords skirmish from the menu: plan A, plan B, confirm, attack, skip, results, accept.
$runs.battle = "until:SMOKE:READY,60;wait:1.5;shot:0_menu;key:C;wait:1.2;shot:1_planning;key:Digit1;wait:0.6;shot:2_plan_a;key:Digit2;wait:0.6;key:Enter;wait:1.2;shot:3_ready;key:Enter;wait:5;shot:4_fighting;key:Space;wait:3;shot:5_report;key:Enter;wait:1;shot:6_finished"

# Short Italy campaign: E plays the scripted season 1 (same commands as the CLI).
$runs.italy = "until:SMOKE:READY,60;wait:1.5;key:I;wait:1.2;shot:7_campaign;key:E;wait:3;shot:8_campaign_season2"

# Player-commanded campaign battle: end season 1 without orders, Samnium attacks Capua. Esc must not
# dismiss the question; the battle is left for the menu and continued twice: before and during the fight.
$runs.stance = "until:SMOKE:READY,60;wait:1.5;key:I;wait:1.2;click:$endSeason;wait:3;shot:9_battle_prompt;key:Escape;wait:0.5;key:Enter;wait:1.2;" +
    "key:Escape;wait:1;click:$menuFirst;wait:1.5;key:Enter;wait:1.2;click:977,331;wait:0.5;shot:9b_stance_hold;click:1074,638;wait:6;" +
    "key:Escape;wait:1;click:$menuFirst;wait:2;shot:9c_stance_fight;key:Space;wait:3;shot:9d_stance_report;key:Enter;wait:2;shot:9e_after_battle"

# 30-province Italy: RU mode, scripted season 1, build and recruit pickers, militia order.
$runs.slice = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;shot:10_slice;key:L;wait:0.6;shot:10_slice_ru;key:E;wait:5;shot:11_slice_season2;click:$(Spot italy_slice roma);wait:0.6;click:$city;wait:0.8;shot:12_slice_build_picker;key:Escape;wait:0.5;click:$recruit;wait:0.8;shot:12b_slice_recruit_picker;click:602,201;wait:0.8;shot:13_slice_recruit_order;key:Escape;wait:0.4;key:Escape;wait:1;shot:13b_menu_continue;click:$menuFirst;wait:1.5;shot:13c_continued;click:980,26;wait:0.8;shot:13d_diplomacy;key:Escape;wait:0.4;click:$endSeason;wait:3;click:819,432;wait:4;shot:13e_season_report"

# 30-province Italy: all 60 seasons.
$runs.full = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:F;until:SMOKE:CAMPAIGN_FINISHED,150;wait:1;shot:14_slice_finished"

# New campaign from the menu: the goal window, reachable provinces, tooltip; then an order after each of
# two Continues (every restored session must execute its orders, not answer with old receipts).
$runs.orders = "until:SMOKE:READY,60;wait:1.5;click:$menuFirst;wait:1;shot:15a_pick_country;click:250,322;wait:1.5;shot:15_goal;key:Enter;wait:0.8;click:$(Spot italy_slice capua 1);wait:0.6;move:$(Spot italy_slice beneventum);wait:0.6;shot:16_reach;" +
    "key:Escape;wait:0.4;key:Escape;wait:1;click:$menuFirst;wait:1.5;click:$(Spot italy_slice capua 1);wait:0.5;rclick:$(Spot italy_slice beneventum);wait:0.8;shot:16b_march_question;key:Enter;wait:0.6;shot:17_order;" +
    "key:Escape;wait:0.4;key:Escape;wait:1;click:$menuFirst;wait:1.5;click:$(Spot italy_slice capua 1);wait:0.5;rclick:$(Spot italy_slice tibur);wait:0.8;shot:18_order_after_continue"

# A march of two seasons with a waypoint: Tab picks an army, Shift adds the second province; the rest of the
# route survives Menu and Continue and is ordered by itself when the next season begins.
$runs.routes = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:Tab;wait:0.4;key:Tab;wait:0.4;rclick:$(Spot italy_slice tibur);wait:0.6;keydown:ShiftLeft;rclick:$(Spot italy_slice veii);wait:0.4;keyup:ShiftLeft;shot:19_long_march;" +
    "key:Escape;wait:0.4;key:Escape;wait:1;click:$menuFirst;wait:1.5;key:E;wait:4;shot:19b_second_leg"

# The realm: choose a reform, raise the tax, hold a rite, found roads in Rome, look at the map of faiths;
# everything must survive Menu and Continue, then the season is played.
$runs.realm = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:851,26;wait:0.8;click:403,463;wait:0.6;shot:20_realm_economy;click:591,72;wait:0.5;click:304,296;wait:0.6;shot:21_realm_reforms;" +
    "click:704,72;wait:0.5;click:240,512;wait:0.6;shot:22_realm_religion;key:Escape;wait:0.4;click:$(Spot italy_slice roma);wait:0.5;click:$city;wait:0.8;click:685,271;wait:0.6;shot:23_city;click:1043,537;wait:0.8;shot:24_city_building;" +
    "key:Escape;wait:0.4;click:184,650;wait:0.6;shot:25_map_faith;key:Escape;wait:0.4;key:Escape;wait:1;click:$menuFirst;wait:1.5;click:851,26;wait:0.8;shot:26_realm_continued;key:Escape;wait:0.3;key:E;wait:4;shot:27_after_season"

# Politics: a privilege, games, a new treasurer; then a few seasons to meet events and reports.
$runs.politics = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:851,26;wait:0.8;click:930,72;wait:0.6;shot:30_houses;click:1043,156;wait:0.6;click:209,394;wait:0.6;shot:31_privileges;click:391,207;wait:0.6;shot:32_houses_after;" +
    "click:1043,72;wait:0.6;click:455,185;wait:0.5;shot:33_people;click:883,258;wait:0.6;shot:34_people_after;key:Escape;wait:0.4;key:E;wait:4;shot:35_season2;key:E;wait:4;shot:36_season3;key:E;wait:4;shot:37_season4;key:E;wait:4;shot:38_season5"

# The market and the laws: borrow from a house, propose a law, win two houses over by a gift and by pressure; the bill
# survives Menu and Continue and is voted on at the end of the second season.
$runs.laws = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:851,26;wait:0.8;click:478,72;wait:0.6;click:975,258;wait:0.6;shot:50_market;click:817,72;wait:0.6;click:1052,253;wait:0.6;click:243,528;wait:0.6;click:442,560;wait:0.6;shot:51_bill;" +
    "click:260,381;wait:0.6;shot:52_constitution;key:Escape;wait:0.4;key:Escape;wait:1;click:$menuFirst;wait:1.5;click:851,26;wait:0.8;click:930,72;wait:0.6;shot:53_creditor;key:Escape;wait:0.3;key:E;wait:4;shot:54_season2;key:E;wait:4;shot:55_season3;click:640,312;wait:1;shot:55b_after_event;click:851,26;wait:0.8;click:817,72;wait:0.6;shot:56_law_in_force"

# Diplomacy: choose Tarentum in the list, send an embassy, marry into their houses; one click on "Declare war" only asks;
# then make peace with Samnium.
$runs.diplomacy = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:980,26;wait:0.8;shot:40_diplomacy;click:255,337;wait:0.6;shot:41_tarentum;click:963,145;wait:0.6;click:963,192;wait:0.6;click:963,286;wait:0.6;click:963,569;wait:0.6;shot:42_embassy_and_marriage;click:255,213;wait:0.6;click:963,192;wait:0.6;shot:43_peace;key:Escape;wait:0.4;click:109,650;wait:0.6;shot:43b_map_of_relations;key:E;wait:4;shot:44_season2"

$logs = Run-All $runs
foreach ($name in $runs.Keys) {
    if (-not (Check-Errors $logs[$name] $name.ToUpper())) { $failed = $true }
    Expect $logs[$name] 'SMOKE:SAVE ok=false' 0 "SAVE ($name)"
}
Expect $logs.battle 'SMOKE:BATTLE_DONE phase=report' 1 "BATTLE"
if (-not (Check-Parity $logs.italy 'SMOKE:CAMPAIGN_CHECKSUM=(\S+)' "--scenario italy --seasons 1" "ITALY CAMPAIGN")) { $failed = $true }
Expect $logs.stance 'SMOKE:CONTINUE season=1 phase=deployment' 1 "CONTINUE BEFORE BATTLE"
Expect $logs.stance 'SMOKE:STANCE hold' 1 "BATTLE STANCE"
Expect $logs.stance 'SMOKE:CONTINUE season=1 phase=fighting' 1 "CONTINUE IN BATTLE"
Expect $logs.stance 'SMOKE:BATTLE_DONE phase=report' 1 "CAMPAIGN BATTLE"
if (-not (Check-Parity $logs.slice 'SMOKE:CAMPAIGN_CHECKSUM=(\S+)' "--scenario italy_slice --seasons 1" "SLICE SEASON 1")) { $failed = $true }
Expect $logs.slice 'SMOKE:ORDER recruit' 1 "RECRUIT ORDER"
Expect $logs.slice 'SMOKE:CONTINUE season=2' 1 "CONTINUE FROM SAVE"
if (-not (Check-Parity $logs.full 'SMOKE:CAMPAIGN_FINAL_CHECKSUM=(\S+)' "--scenario italy_slice --seasons 60" "SLICE FULL")) { $failed = $true }
foreach ($order in 'set_tax', 'set_reform', 'hold_rite', 'build') { Expect $logs.realm "SMOKE:ORDER $order ok" 1 "REALM ORDER $order" }
Expect $logs.realm 'SMOKE:CONTINUE season=1 phase=planning' 1 "REALM CONTINUE"
foreach ($order in 'hold_games', 'grant_privilege', 'appoint') { Expect $logs.politics "SMOKE:ORDER $order ok" 1 "POLITICS ORDER $order" }
foreach ($order in 'take_loan', 'propose_law') { Expect $logs.laws "SMOKE:ORDER $order ok" 1 "LAWS ORDER $order" }
Expect $logs.laws 'SMOKE:ORDER persuade ok' 2 "LAWS PERSUADE"
Expect $logs.diplomacy 'SMOKE:ORDER declare_war' 0 "WAR NEEDS A SECOND CLICK"
foreach ($order in 'embassy', 'send_gift', 'marriage', 'propose_peace') { Expect $logs.diplomacy "SMOKE:ORDER $order ok" 1 "DIPLOMACY ORDER $order" }
Expect $logs.stance 'SMOKE:FIELD plains' 3 "BATTLEFIELD OF THE PROVINCE"
Expect $logs.orders 'SMOKE:CONTINUE season=1 phase=planning' 2 "CONTINUE TWICE"
Expect $logs.orders 'SMOKE:ORDER set_order ok' 2 "ORDERS AFTER CONTINUE"
Expect $logs.routes 'SMOKE:ORDER set_order ok' 2 "WAYPOINT"
Expect $logs.routes 'SMOKE:ROUTE_LEG army=2 steps=1 of 1' 1 "SECOND LEG OF A LONG MARCH"

if (-not $failed) {
    Write-Host "SMOKE OK"
    exit 0
}
Write-Host "SMOKE FAILED"
exit 1
