# Headless smoke test of the Defold web bundle with the native sim_ext session.
# Requires: node + Edge/Chrome (see web_smoke.js), bundle built by clients/defold/build_web.ps1.
# Usage: powershell -ExecutionPolicy Bypass -File tools/smoke/run_smoke.ps1   (one browser at a time; -Parallel N for more;
# -Only "slots,greece" runs just these scenarios)
param(
    [string]$Bundle = "",
    [string]$Out = "out\smoke",
    [int]$Parallel = 1,
    [string]$Only = ""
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
        $jobs[$name] = Start-Job -ArgumentList (Join-Path $PSScriptRoot "web_smoke.js"), $Bundle, $outDir, $scenarios[$name], $(if ($flags[$name]) { $flags[$name] -join " " } else { "--size=1280x720" }) -ScriptBlock {
            param($js, $bundle, $out, $steps, $screen)
            $screen = $screen.Split(" ")
            $log = @(& node $js $bundle $out $screen --lang=en "--steps=$steps" 2>&1 | ForEach-Object { "$_" })
            # the browser itself did not start (busy port): the game never ran, so try once more
            if ($log -match 'CDP connect failed') {
                "browser did not start, retrying"
                $log = @(& node $js $bundle $out $screen --lang=en "--steps=$steps" 2>&1 | ForEach-Object { "$_" })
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
    return "{0},{1}" -f [int]$x, [int]$y
}
$layouts = @{}

# The same province on the small map of the "New game" screen.
function Spot2([string]$scenario, [string]$key) {
    $x, $y = (Spot $scenario $key).Split(",")
    $k = 640 / $script:layouts[$scenario].width
    return "{0},{1}" -f [int](14 + [int]$x * $k), [int](138 + ([int]$y - 56) * $k)
}

function Expect([object[]]$log, [string]$pattern, [int]$count, [string]$label) {
    if ($null -eq $log) { return }   # left out by -Only
    $n = ($log | Select-String -Pattern $pattern).Count
    if ($n -ne $count) {
        Write-Host "$label FAILED: '$pattern' seen $n times, expected $count"
        $script:failed = $true
    }
}

# For what may happen again in the same fight: the camp can be lost and taken twice.
function Expect-Some([object[]]$log, [string]$pattern, [string]$label) {
    if ($null -eq $log) { return }
    if (($log | Select-String -Pattern $pattern).Count -eq 0) {
        Write-Host "$label FAILED: '$pattern' never seen"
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
    if ($null -eq $log) { return $true }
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

# Screen coordinates below are page pixels of the 1280x720 viewport, which the canvas fills:
# page = game_x, 720 - game_y.

$menuFirst = "306,244"   # "Continue" of the main menu
$menuNew = "306,314"     # "New game"
$start = "972,618"       # "Start a new game"
$toMenu = "key:Escape;wait:0.6;click:640,517;wait:1"   # the pause menu, its last button
$endSeason = "1135,677"   # big button in the bottom right corner
$city = "98,421"; $recruit = "251,421"   # buttons of Rome's card
$runs = [ordered]@{}
$flags = @{}   # another screen than the usual 1280x720 with a mouse

# Player-commanded campaign battle: end season 1 without orders, Samnium attacks Capua. Esc must not
# dismiss the question; the battle is left for the menu and continued twice: before and during the fight.
$runs.stance = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;click:$endSeason;wait:3;shot:9_battle_prompt;key:Escape;wait:0.5;key:Enter;wait:1.2;" +
    "$toMenu;click:$menuFirst;wait:1.5;key:Enter;wait:1.2;key:Digit2;wait:0.5;shot:9b_stance_hold;click:1101,677;wait:6;" +
    "$toMenu;click:$menuFirst;wait:2;shot:9c_stance_fight;key:Enter;wait:3;shot:9d_stance_report;key:Enter;wait:2;shot:9e_after_battle"
$flags.stance = @("--size=1280x720", "--seed=55")

# Drawing up the army: Samnium attacks Capua in the slice. One regiment is dragged to the wing and sent round it
# in wide ranks, one waits in deep ranks until its neighbour wavers; then a frame takes all three, they fall in
# along a line drawn with the right button and turn; the fight and its statistics.
$runs.deploy = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:$endSeason;wait:3;key:Enter;wait:2.5;drag:608,502,259,552;wait:0.6;click:970,201;wait:0.4;" +
    "click:998,302;wait:0.4;click:192,381;wait:0.3;click:211,249;wait:0.3;click:286,173;wait:0.6;shot:70_deploy_route;click:724,502;wait:0.4;click:1198,201;wait:0.4;click:1084,341;wait:0.4;" +
    "click:998,440;wait:0.4;click:725,607;wait:0.6;shot:71_deploy_reserve;key:Escape;drag:150,440,800,600;wait:0.6;rdrag:380,560,800,520,71b_deploy_line;wait:0.6;key:Q;wait:0.4;shot:71c_deploy_turned;click:1090,677;wait:1;click:1114,620;wait:14;shot:72_deploy_fight;key:Enter;wait:4;shot:73_aftermath;key:Enter;wait:2;shot:74_after"

# Orders during the battle: pause, a frame round all, a double click at a chosen enemy, a front line, a group on
# the digit 1, one regiment turned, at a run and in other ranks, a gesture from it to the enemy, the general's
# command; the camera; a save in the middle and the end of the fight.
$runs.command = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;click:$endSeason;wait:3;key:Enter;wait:2.5;click:1090,677;wait:1.5;key:Space;wait:1;drag:340,470,800,625;wait:0.4;rdclick:437,180;wait:0.4;shot:75_order_attack;" +
    "rdrag:330,420,700,400,75b_order_line;wait:0.4;keydown:ShiftLeft;key:Digit1;keyup:ShiftLeft;key:Escape;key:Digit1;wait:0.3;shot:75c_group;key:Escape;click:604,490;wait:0.4;key:Q;wait:0.3;key:R;wait:0.3;rclick:600,440;wait:0.3;click:970,468;wait:0.3;" +
    "drag:604,490,437,180,75d_gesture;wait:0.4;wheel:560,540,-300;wheel:560,540,-300;wait:1;shot:76_near;mdrag:300,300,420,360;wait:0.3;key:Escape;wait:0.3;click:1084,403;wait:0.4;shot:76_general_leads;key:Space;click:1124,620;wait:8;" +
    "$toMenu;click:$menuFirst;wait:2;click:1124,620;wait:10;shot:77_melee;key:Enter;wait:4;shot:78_command_report;key:Enter;wait:2"

# The same with fingers, upright: a frame, a line, the attack, a tap on a card, a pinch.
$runs.touch_battle = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.5;key:Enter;wait:3;key:Enter;wait:2.5;swipe:120,185,385,285;wait:0.5;swipe:120,250,330,240;wait:0.5;shot:79_tall_line;key:Enter;wait:2;swipe:40,180,385,300;wait:0.4;tap:210,82;wait:0.6;shot:79b_tall_attack;pinch:200,150,80,160;wait:0.6;shot:79c_tall_near;key:Enter;wait:5;shot:79d_tall_report"

# The storm of a city. With seed 17 Aesernia is besieged on the first turn and stormed on the second: one regiment is
# sent to another part of the wall, the game is left and continued in the middle, the square is taken.
$nextTurn = "click:$endSeason;wait:3.5;key:Escape;wait:0.5"
$runs.storm = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:Tab;wait:0.4;rclick:824,322;wait:0.5;key:Enter;wait:0.4;$nextTurn;key:Tab;wait:0.4;shot:79e_siege_card;click:174,346;wait:0.4;click:$endSeason;until:SMOKE:BATTLE_PROMPT,10;wait:0.5;shot:79f_storm_prompt;" +
    "key:Enter;wait:1.5;click:341,534;wait:0.4;shot:79g_storm_deploy;click:1090,677;wait:1;key:Space;wait:0.3;click:341,522;wait:0.4;rclick:200,262;wait:0.4;shot:79h_to_the_wall;key:Escape;key:Space;click:1124,620;wait:6;$toMenu;click:$menuFirst;wait:2;" +
    "click:1124,620;until:SMOKE:SIEGE wall_open,40;wait:3;shot:79i_gate_broken;key:Enter;wait:4;shot:79j_storm_report;key:Enter;wait:5;key:Escape;until:SMOKE:SPOILS,8;wait:0.6;shot:79q_spoils;click:489,508;until:SMOKE:SACK,5;wait:0.8;shot:79r_plundered"
# With seed 333 Veii is stormed on the fifth turn, after a battle in the field and an event: a regiment leaves the wall for the gate and goes back.
$runs.city = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;play:SMOKE:BATTLE_PROMPT season=5 city=veii,90;wait:0.8;key:Enter;wait:1.5;click:337,443;wait:0.4;shot:79k_city_deploy;drag:337,443,445,510;wait:0.5;shot:79l_behind_the_gate;" +
    "drag:445,510,250,443;wait:0.5;shot:79m_on_the_wall;click:1090,677;wait:1;key:Space;wait:0.3;click:250,443;wait:0.4;rclick:445,520;wait:0.4;shot:79n_city_order;key:Space;click:1124,620;wait:14;shot:79o_city_fight;key:Enter;wait:4;shot:79p_city_report;key:Enter;wait:2"
# With seed 78 Samnium beats the legion at Capua and besieges the city: the garrison goes out by night and burns the ram.
$runs.sally = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;click:$endSeason;until:SMOKE:BATTLE_PROMPT,10;wait:0.5;click:636,526;wait:5;key:Escape;wait:0.6;click:$(Spot italy_slice capua);wait:0.6;shot:79s_besieged_card;click:173,451;wait:0.6;" +
    "click:$endSeason;wait:1;click:634,552;wait:1;click:$endSeason;until:SMOKE:BATTLE_PROMPT season=2,10;wait:0.6;shot:79t_sally_prompt;key:Enter;wait:1.6;shot:79u_sally_deploy;click:1090,677;wait:1;click:1124,620;until:SMOKE:SIEGE fire,40;wait:0.5;shot:79v_engines_burn;key:Enter;wait:4;shot:79w_sally_report;key:Enter;wait:2"
# The same night with archers in the garrison (a mod): they shoot burning arrows from the wall, then plain ones.
$bows = "JSON.stringify({format:'imperium_mod/1',id:'smoke',version:'1',name:{ru:'Mod',en:'Smoke test'},scenarios:{italy_slice:{assault:{missiles:'base:archers'}}}})"
$runs.fire = "until:SMOKE:READY,60;wait:1;click:306,524;wait:0.8;click:640,396;wait:0.4;js:window.IMPERIUM_MOD=$bows;wait:1.5;key:Escape;wait:0.6;key:S;wait:1.2;click:$endSeason;until:SMOKE:BATTLE_PROMPT,10;wait:0.5;click:636,526;wait:5;key:Escape;wait:0.6;" +
    "click:$(Spot italy_slice capua);wait:0.6;click:173,451;wait:0.6;click:$endSeason;wait:1;click:634,552;wait:1;click:$endSeason;until:SMOKE:BATTLE_PROMPT season=2,10;wait:0.6;key:Enter;wait:1.6;click:1090,677;wait:1;drag:300,380,860,620;wait:0.4;key:T;wait:0.5;shot:79x_fire_order;" +
    "wait:3;shot:79y_fire_arrows;$toMenu;click:$menuFirst;wait:2;drag:300,380,860,620;wait:0.4;key:T;wait:1;key:Escape;key:Enter;wait:4;shot:79z_fire_report"
$flags.fire = @("--size=1280x720", "--seed=78")
$flags.sally = @("--size=1280x720", "--seed=78")
$flags.storm = @("--size=1280x720", "--seed=17")
$flags.city = @("--size=1280x720", "--seed=333")

# With the usual seed 42 Samnium stays at home on the first turn; with 55 and 111 it comes to Capua, and after
# that 111 has neither events nor new battles of the player for three turns.
$flags.deploy = $flags.command = @("--size=1280x720", "--seed=55")
$flags.touch_battle = @("--size=390x844", "--touch=1", "--dpr=1", "--seed=55")
$flags.living = @("--size=1280x720", "--seed=111")

# 30-province Italy: RU mode, scripted season 1, build and recruit pickers, militia order.
$runs.slice = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;shot:10_slice;key:L;wait:0.6;shot:10_slice_ru;key:E;wait:5;shot:11_slice_season2;click:$(Spot italy_slice roma);wait:0.6;click:$city;wait:0.8;shot:12_slice_build_picker;key:Escape;wait:0.5;click:$recruit;wait:0.8;shot:12b_slice_recruit_picker;click:930,532;wait:0.8;shot:13_slice_recruit_order;key:Escape;wait:0.4;key:Escape;wait:0.4;$toMenu;shot:13b_menu_continue;click:$menuFirst;wait:1.5;shot:13c_continued;click:1001,28;wait:0.8;shot:13d_diplomacy;key:Escape;wait:0.4;click:$endSeason;wait:3;click:830,459;wait:4;shot:13e_season_report"

# A regiment is sent home; the order lives through Menu and Continue and is carried out at the end of the turn.
$runs.disband = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:Tab;wait:0.6;click:97,529;wait:0.8;click:457,371;wait:0.5;shot:13c_disband;click:490,509;wait:0.8;$toMenu;click:$menuFirst;wait:1.5;key:Tab;wait:0.6;click:97,506;wait:0.8;shot:13d_going_home;" +
    "key:Escape;wait:0.4;click:$endSeason;wait:4"

# 30-province Italy: all 60 seasons.
$runs.full = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:F;until:SMOKE:CAMPAIGN_FINISHED,150;wait:1;shot:14_slice_finished"

# New campaign from the menu: the goal window, reachable provinces, tooltip; then an order after each of
# two Continues (every restored session must execute its orders, not answer with old receipts).
$runs.orders = "until:SMOKE:READY,60;wait:1.5;click:$menuNew;wait:0.8;key:ArrowRight;wait:0.5;key:ArrowRight;wait:0.8;shot:15a_new_game;click:$start;wait:1.5;shot:15_goal;key:Enter;wait:0.8;click:$(Spot italy_slice capua 1);wait:0.6;move:$(Spot italy_slice beneventum);wait:0.6;shot:16_reach;" +
    "key:Escape;wait:0.4;$toMenu;click:$menuFirst;wait:1.5;click:$(Spot italy_slice capua 1);wait:0.5;rclick:$(Spot italy_slice beneventum);wait:0.8;shot:16b_march_question;key:Enter;wait:0.6;shot:17_order;" +
    "key:Escape;wait:0.4;$toMenu;click:$menuFirst;wait:1.5;click:$(Spot italy_slice capua 1);wait:0.5;rclick:$(Spot italy_slice tibur);wait:0.8;shot:18_order_after_continue"

# A march of two seasons with a waypoint: Tab picks an army, Shift adds the second province; the rest of the
# route survives Menu and Continue and is ordered by itself when the next season begins.
$runs.routes = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:Tab;wait:0.4;key:Tab;wait:0.4;rclick:$(Spot italy_slice tibur);wait:0.6;keydown:ShiftLeft;rclick:$(Spot italy_slice veii);wait:0.4;keyup:ShiftLeft;shot:19_long_march;" +
    "key:Escape;wait:0.4;$toMenu;click:$menuFirst;wait:1.5;key:E;wait:4;shot:19b_second_leg"

# The realm: choose a reform, raise the tax, hold a rite, found roads in Rome, look at the map of faiths;
# everything must survive Menu and Continue, then the season is played.
$runs.realm = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:864,28;wait:0.8;click:389,512;wait:0.6;shot:20_realm_economy;click:558,76;wait:0.5;click:196,300;wait:0.6;shot:21_realm_reforms;" +
    "click:662,76;wait:0.5;click:215,544;wait:0.6;shot:22_realm_religion;key:Escape;wait:0.4;click:$(Spot italy_slice roma);wait:0.5;click:$city;wait:0.8;click:688,288;wait:0.6;shot:23_city;click:1068,570;wait:0.8;shot:24_city_building;" +
    "key:Escape;wait:0.4;click:156,690;wait:0.6;shot:25_map_faith;key:Escape;wait:0.4;$toMenu;click:$menuFirst;wait:1.5;click:864,28;wait:0.8;shot:26_realm_continued;key:Escape;wait:0.3;key:E;wait:4;shot:27_after_season"

# Politics: a privilege, games, a new treasurer; then a few seasons to meet events and reports.
$runs.politics = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:864,28;wait:0.8;click:974,76;wait:0.6;shot:30_houses;click:1068,148;wait:0.6;click:183,588;wait:0.6;shot:31_privileges;click:376,220;wait:0.6;shot:32_houses_after;click:1100,180;wait:0.6;shot:32b_goals;click:1040,180;wait:0.4;" +
    "click:1078,76;wait:0.6;click:444,196;wait:0.5;shot:33_people;click:898,341;wait:0.6;shot:34_people_after;key:Escape;wait:0.4;key:E;wait:4;shot:35_season2;key:E;wait:4;shot:36_season3;key:E;wait:4;shot:37_season4;key:E;wait:4;shot:38_season5"

# Leaders and troops: the ruler takes the first legion himself, the army shows its new commander; a city with a port
# shows its troops and mercenaries.
$runs.leaders = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:864,28;wait:0.8;click:1078,76;wait:0.6;click:1066,434;wait:0.6;shot:40_ruler_leads;key:Escape;wait:0.4;" +
    "key:Tab;wait:0.6;shot:41_commander;key:Escape;wait:0.4;key:E;wait:4;click:$(Spot italy_slice ostia);wait:0.6;click:$recruit;wait:0.8;shot:42_troops_of_a_port;click:224,166;wait:0.5;shot:43_light_infantry;click:156,166;wait:0.5;click:930,532;wait:0.8;shot:44_recruited"

# The market and the laws: borrow from a house, propose a law, win two houses over by a gift and by pressure; the bill
# survives Menu and Continue and is voted on at the end of the second season.
$runs.laws = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:864,28;wait:0.8;click:454,76;wait:0.6;click:996,274;wait:0.6;shot:50_market;click:870,76;wait:0.6;click:1077,269;wait:0.6;click:219,561;wait:0.6;click:430,594;wait:0.6;shot:51_bill;" +
    "click:237,404;wait:0.6;shot:52_constitution;key:Escape;wait:0.4;$toMenu;click:$menuFirst;wait:1.5;click:864,28;wait:0.8;click:974,76;wait:0.6;shot:53_creditor;key:Escape;wait:0.3;key:E;wait:4;shot:54_season2;key:E;wait:4;shot:55_season3;click:640,424;wait:1;shot:55b_after_event;click:864,28;wait:0.8;click:870,76;wait:0.6;shot:56_law_in_force"

# Diplomacy: choose Tarentum in the list, send an embassy, marry into their houses; one click on "Declare war" only asks;
# then make peace with Samnium.
$runs.diplomacy = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:1001,28;wait:0.8;shot:40_diplomacy;click:231,358;wait:0.6;shot:41_tarentum;click:983,154;wait:0.6;click:983,204;wait:0.6;click:983,304;wait:0.6;click:983,604;wait:0.6;shot:42_embassy_and_marriage;click:231,226;wait:0.6;click:983,204;wait:0.6;shot:43_peace;key:Escape;wait:0.4;click:76,690;wait:0.6;shot:43b_map_of_relations;key:E;wait:4;shot:44_season2"

# The turn played out on the map: marches, battles, captured cities, camps before the besieged ones; then what the
# treasury and the loyalty of a city are made of.
$runs.living = "until:SMOKE:READY,60;wait:1.5;key:S;wait:1.2;key:L;wait:0.4;click:$endSeason;until:SMOKE:BATTLE_PROMPT,20;wait:1;shot:58_prompt;click:640,530;wait:5;key:Enter;wait:1.2;" +
    "move:300,28;wait:0.6;shot:59_treasury;click:$(Spot italy_slice roma);wait:0.8;move:150,264;wait:0.6;shot:59b_loyalty;" +
    "key:E;wait:3;key:E;wait:7;shot:57_winter_sieges;click:$endSeason;wait:1.4;shot:57b_marches;wait:6;shot:58b_captured"

# The tutorial from the menu to its last step: the driver presses what the adviser points at.
$runs.tutorial = "until:SMOKE:READY,60;wait:1;click:$menuNew;wait:0.8;key:Enter;follow:4;shot:60_tutorial_march;follow:4;shot:61_tutorial_city;follow:3;wait:1;shot:62_tutorial_battle;follow:all;wait:0.5;shot:63_tutorial_done"

# A phone held sideways: the first steps of the tutorial by touch.
$flags.phone = @("--size=844x390", "--touch=1", "--dpr=2")
$runs.phone = "until:SMOKE:READY,60;wait:1;tap:270,167;wait:0.8;tap:640,360;follow:6;wait:0.5;shot:64_phone_order;follow:3;wait:0.5;shot:65_phone_city"

# Fingers without the tutorial: long press, a route with a second point, the adviser's note at the first look into a
# window, then zoom and drag. The press is long because the game draws few frames per second here.
$flags.fingers = $flags.phone
$runs.fingers = "until:SMOKE:READY,60;wait:1;tap:270,167;wait:0.8;swipe:300,150,120,150;wait:0.6;swipe:300,150,120,150;wait:0.8;shot:66a_phone_new_game;tap:640,360;wait:1.5;shot:66_phone_goal;tap:509,351;wait:0.8;hold1:420,190,3,66b_phone_peek;tap:516,284;wait:0.8;tap:540,190;wait:0.8;tap:499,363;wait:0.8;tap:606,215;wait:0.8;shot:67_phone_route;tap:391,363;wait:0.8;" +
    "pinch:440,260,120,220;wait:0.4;swipe:560,260,440,200;wait:0.4;shot:68_phone_zoom;tap:590,20;wait:1;shot:69_phone_note"

# "New game": the arrows, Hellas, a power chosen on the map, a difficulty; saved into a slot, from the menu loaded
# from it again (both ask once more), then the slot is deleted.
$runs.slots = "until:SMOKE:READY,60;wait:1;click:$menuNew;wait:0.6;click:951,72;wait:0.6;click:951,72;wait:0.6;click:951,72;wait:0.6;click:$(Spot2 greece larissa);wait:0.4;click:1041,550;wait:0.6;shot:80_hellas;click:$start;wait:1.5;key:Enter;wait:0.6;" +
    "click:1101,28;wait:0.6;click:640,267;wait:0.8;shot:81_saved;click:614,267;wait:0.4;shot:82_overwrite;key:Escape;wait:0.4;$toMenu;shot:83_menu;click:306,454;wait:0.8;shot:84_load;click:614,267;wait:1.5;shot:85_loaded;" +
    "key:Escape;wait:0.6;click:640,385;wait:0.8;click:754,267;wait:0.4;click:749,267;wait:0.6;shot:86_deleted;key:Escape;wait:0.4;key:Escape;wait:0.6;shot:87_settings_back"

# Hellas: the first turn by the script of the CLI, a window with the Greek names, then all 60 turns.
# The whole known world: a map larger than the screen, pages of the diplomacy list, a season and the full run.
$runs.oikumene = "until:SMOKE:READY,60;wait:1;key:O;wait:2;key:L;wait:0.4;shot:91_world;click:1000,28;wait:0.8;click:325,597;wait:0.6;shot:92_world_diplomacy;click:303,183;wait:0.6;shot:92_world_largest;key:Escape;wait:0.4;key:E;wait:6;shot:93_world_turn2;key:F;until:SMOKE:CAMPAIGN_FINISHED,600;wait:1;shot:94_world_finished"
# The map of a new game: a small state cannot be chosen (the Helvetii), a power can (Carthage).
$runs.pick = "until:SMOKE:READY,60;wait:1.5;click:$menuNew;wait:0.8;key:ArrowRight;wait:1;click:157,215;until:SMOKE:PICK refused,10;wait:0.5;shot:96_pick_small;click:185,395;until:SMOKE:PICK carthage,10;wait:0.6;shot:96b_pick_power;click:157,215;wait:0.5;click:$start;until:SMOKE:WARS,30;wait:1.5;shot:96c_started"
# Celtiberia, the edge of the world: the card of an army must not hide the army, the map can be pulled from under it.
$iberia = "until:SMOKE:READY,60;wait:1.5;click:$menuNew;wait:0.8;key:ArrowRight;wait:1;click:$(Spot2 oikumene numantia);until:SMOKE:PICK celtiberia,10;wait:0.6;shot:45_iberia_pick;click:$start;until:SMOKE:WARS,30;wait:1.5;key:Enter;wait:0.8;key:L;wait:0.6;"
$runs.iberia = $iberia + "shot:45b_map;key:Tab;wait:1;shot:45c_army;drag:700,400,1000,470;wait:0.6;shot:45d_pulled;key:Tab;wait:1;shot:45e_next_army;key:Escape;wait:0.4;key:E;wait:7;shot:45f_report;key:Escape;wait:0.6;shot:45g_after"
$flags.iberia_phone = @("--size=844x390", "--touch=1", "--dpr=2")
$runs.iberia_phone = "until:SMOKE:READY,60;wait:1;tap:270,167;wait:0.8;swipe:300,150,120,150;wait:0.8;tap:65,153;until:SMOKE:PICK celtiberia,10;wait:0.6;tap:647,362;until:SMOKE:WARS,30;wait:1.5;key:Enter;wait:0.8;key:L;wait:0.6;key:Tab;wait:1;shot:46_phone_army;key:Escape;wait:0.4;key:E;wait:7;shot:46b_phone_report;key:Escape;wait:0.6;shot:46c_phone_after"
# After the end: the result stays, the turns go on, and a save of the longer game can be loaded.
$flags.play_on = @("--size=1280x720", "--seed=9")   # an idle Rome lives to the last turn here
$runs.play_on = "until:SMOKE:READY,60;wait:1;key:S;wait:1;key:F;until:SMOKE:CAMPAIGN_FINISHED,150;wait:1.5;shot:95_over;click:830,595;wait:1.5;shot:95b_played_on;click:640,556;wait:0.8;click:1108,82;wait:0.8;shot:95c_goal;key:Escape;wait:0.4;key:E;until:SMOKE:CAMPAIGN_SEASON=61,30;wait:5;shot:95d_turn_after"
$runs.greece = "until:SMOKE:READY,60;wait:1;key:G;wait:1.2;key:L;wait:0.4;key:E;wait:4;click:$(Spot greece athenai);wait:0.6;click:98,444;wait:0.8;shot:88_athens;key:Escape;wait:0.4;click:864,28;wait:0.8;click:974,76;wait:0.6;shot:89_houses;key:Escape;wait:0.3;key:F;until:SMOKE:CAMPAIGN_FINISHED,150;wait:1;shot:90_hellas_finished"

# The sea: the fleet of Athens in the realm window, a squadron laid down and a task given.
$runs.fleet = "until:SMOKE:READY,60;wait:1;key:G;wait:1.5;key:L;wait:0.4;click:864,28;wait:0.8;click:766,76;wait:0.6;shot:95_fleet;click:193,320;wait:0.6;click:562,300;wait:0.6;shot:95b_fleet_orders;key:Escape;wait:0.4;click:$endSeason;wait:6;shot:95c_fleet_turn2"

# A mod: a damaged file and rules the core refuses are turned down, a good one gives Athens 500 gold and another name.
# (no double quotes: Windows PowerShell drops them on the way to node)
$mod = "JSON.stringify({format:'imperium_mod/1',id:'smoke',version:'1',name:{ru:'Mod',en:'Smoke test'},scenarios:{greece:{countries:[{key:'athens',gold:500,capital:'CAPITAL'}]}},locales:{en:{'country.athens':'New Athens'}}})"
$runs.mods = "until:SMOKE:READY,60;wait:1;click:306,524;wait:0.8;click:640,396;wait:0.4;js:window.IMPERIUM_MOD='oops';wait:1;click:640,396;wait:0.4;js:window.IMPERIUM_MOD=$($mod.Replace('CAPITAL', 'nowhere'));wait:1.5;shot:96_mod_refused;" +
    "click:640,396;wait:0.4;js:window.IMPERIUM_MOD=$($mod.Replace('CAPITAL', 'athenai'));wait:1.5;shot:96b_mod_added;key:Escape;wait:0.4;key:G;wait:2;shot:97_modded;$toMenu;click:306,524;wait:0.8;click:814,328;wait:0.6;shot:97b_mod_off;key:Escape;wait:0.4;click:$menuFirst;wait:2;shot:97c_still_modded"

# Generations: the king of Macedon finds a teacher for his heir; then a mod puts a boy on the throne and a regent rules.
$hellasKing = "click:$menuNew;wait:0.6;click:951,72;wait:0.5;click:951,72;wait:0.5;click:951,72;wait:0.5;click:$(Spot2 greece pella);wait:0.4;click:$start;wait:1.6;key:Enter;wait:0.5;click:864,28;wait:0.8"
$flags.heirs = @("--size=1280x720", "--seed=7")
$runs.heirs = "until:SMOKE:READY,60;wait:1;$hellasKing;click:211,457;wait:0.6;click:976,76;wait:0.6;shot:99_houses_heir;click:778,175;wait:0.8;shot:99b_heir;click:1000,458;wait:0.8;shot:99c_taught"
$boy = "JSON.stringify({format:'imperium_mod/1',id:'smoke',version:'1',name:{ru:'Mod',en:'Smoke test'},scenarios:{greece:{politics:{generations:{adult:21}},countries:[{key:'macedon',ruler:{name:0,house:'argeads',years:16,skills:[3,3,3,3]}}]}}})"
$flags.regent = @("--size=1280x720", "--seed=3")
$runs.regent = "until:SMOKE:READY,60;wait:1;click:306,524;wait:0.8;click:640,396;wait:0.4;js:window.IMPERIUM_MOD=$boy;wait:1.5;key:Escape;wait:0.4;$hellasKing;click:1188,114;wait:0.8;shot:99d_regent"

# A phone held upright: the pages of the wide windows, the diplomacy from the list to the actions, a battle.
$flags.tall = @("--size=390x844", "--touch=1", "--dpr=2")
$runs.tall = "until:SMOKE:READY,60;wait:1;shot:98_tall_menu;key:G;wait:3;tap:57,49;wait:1;shot:98b_tall_realm;swipe:330,500,60,500;wait:0.8;shot:98c_tall_page2;tap:330,820;wait:0.6;tap:170,49;wait:1;tap:120,300;wait:0.8;shot:98d_tall_power;swipe:330,500,60,500;wait:0.8;shot:98e_tall_actions;tap:330,820;wait:0.6;shot:98f_tall_map"

if ($Only -ne "") { foreach ($name in @($runs.Keys)) { if ($Only.Split(",") -notcontains $name) { $runs.Remove($name) } } }
$logs = Run-All $runs
foreach ($name in $runs.Keys) {
    if (-not (Check-Errors $logs[$name] $name.ToUpper())) { $failed = $true }
    Expect $logs[$name] 'SMOKE:SAVE ok=false' 0 "SAVE ($name)"
}
Expect $logs.stance 'SMOKE:CONTINUE season=1 phase=deployment' 1 "CONTINUE BEFORE BATTLE"
Expect $logs.stance 'SMOKE:STANCE hold' 1 "BATTLE STANCE"
Expect $logs.stance 'SMOKE:CONTINUE season=1 phase=fighting' 1 "CONTINUE IN BATTLE"
Expect $logs.stance 'SMOKE:BATTLE_DONE phase=report' 1 "CAMPAIGN BATTLE"
Expect $logs.deploy 'SMOKE:DEPLOY ok orders' 11 "ORDERS OF SINGLE REGIMENTS"
Expect $logs.deploy 'SMOKE:DEPLOY refused' 0 "NO ORDER REFUSED"
Expect $logs.deploy 'SMOKE:AFTERMATH regiments=9' 1 "STATISTICS OF THE BATTLE"
Expect $logs.deploy 'SMOKE:FALL_IN 3' 2 "FRONT LINE AND TURN AT DEPLOYMENT"
Expect $logs.command 'SMOKE:FRAME 3' 1 "THREE REGIMENTS IN A FRAME"
Expect $logs.command 'SMOKE:ORDER attack x3' 1 "ORDER TO ATTACK"
Expect $logs.command 'SMOKE:ORDER charge x3' 1 "CHARGE BY A DOUBLE CLICK"
Expect $logs.command 'SMOKE:ORDER line x3' 1 "FRONT LINE"
Expect $logs.command 'SMOKE:ORDER turn x1' 1 "ORDER TO TURN"
Expect $logs.command 'SMOKE:ORDER run x1' 2 "ORDER TO MARCH AT A RUN"
Expect $logs.command 'SMOKE:ORDER ranks1 x1' 1 "ORDER TO CHANGE THE RANKS"
Expect $logs.command 'SMOKE:ORDER attack x1' 1 "ORDER BY A GESTURE"
Expect $logs.command 'SMOKE:ZOOM' 2 "CAMERA"
Expect $logs.command 'SMOKE:ORDER lead' 1 "GENERAL LEADS"
Expect $logs.storm 'SMOKE:ORDER storm_city ok' 1 "ORDER TO STORM"
Expect $logs.storm 'SMOKE:PLAN regiments=3 side=0 enemy=city' 1 "PLAN OF THE STORM"
Expect $logs.storm 'SMOKE:ORDER storm x1' 1 "ORDER TO CLIMB"
Expect $logs.storm 'SMOKE:CONTINUE season=2 phase=fighting' 1 "CONTINUE IN A STORM"
Expect $logs.storm 'SMOKE:SIEGE wall_open' 1 "GATE BROKEN"
Expect $logs.storm 'SMOKE:AFTERMATH' 1 "END OF THE STORM"
Expect $logs.storm 'SMOKE:SPOILS aesernia' 1 "THE TAKEN CITY"
Expect $logs.storm 'SMOKE:SACK aesernia' 1 "PLUNDER"
Expect $logs.sally 'SMOKE:ORDER sally_city ok' 1 "ORDER TO SALLY"
Expect $logs.sally 'SMOKE:PLAN regiments=3 side=1 enemy=camp' 1 "PLAN OF THE SALLY"
Expect-Some $logs.sally 'SMOKE:SIEGE fire' "ENGINES ON FIRE"
Expect $logs.sally 'SMOKE:AFTERMATH' 1 "END OF THE SALLY"
Expect $logs.fire 'SMOKE:ORDER fire x1' 1 "BURNING ARROWS"
Expect $logs.fire 'SMOKE:ORDER plain x1' 1 "PLAIN ARROWS AFTER A CONTINUE"
Expect $logs.fire 'SMOKE:AFTERMATH' 1 "END OF THE NIGHT"
Expect $logs.city 'SMOKE:PLAN regiments=3 side=1 enemy=storm' 1 "PLAN OF THE CITY"
Expect $logs.city 'SMOKE:AFTERMATH' 1 "END OF THE DEFENCE"
foreach ($name in 'storm', 'city', 'sally') { Expect $logs[$name] 'refused' 0 "NO ORDER REFUSED AT THE WALL ($name)" }
Expect $logs.touch_battle 'SMOKE:FRAME 3' 2 "FRAME WITH A FINGER"
Expect $logs.touch_battle 'SMOKE:FALL_IN 3' 1 "FRONT LINE WITH A FINGER"
Expect $logs.touch_battle 'SMOKE:ORDER (attack|move) x3' 1 "ORDER BY A TAP"
Expect $logs.touch_battle 'SMOKE:AFTERMATH' 1 "END OF THE BATTLE BY TOUCH"
Expect $logs.command 'refused' 0 "NO ORDER REFUSED IN BATTLE"
Expect $logs.command 'SMOKE:AFTERMATH regiments=9' 1 "END OF THE COMMANDED BATTLE"
if (-not (Check-Parity $logs.slice 'SMOKE:CAMPAIGN_CHECKSUM=(\S+)' "--scenario italy_slice --seasons 1" "SLICE SEASON 1")) { $failed = $true }
Expect $logs.slice 'SMOKE:ORDER recruit' 1 "RECRUIT ORDER"
Expect $logs.slice 'SMOKE:CONTINUE season=2' 1 "CONTINUE FROM SAVE"
Expect $logs.leaders 'SMOKE:ORDER appoint ok' 1 "RULER LEADS"
Expect $logs.disband 'SMOKE:ORDER disband ok' 1 "A REGIMENT SENT HOME"
Expect $logs.disband 'SMOKE:DISBAND 3' 2 "THE ORDER AFTER A CONTINUE"
Expect $logs.leaders 'SMOKE:ORDER recruit' 1 "RECRUIT IN A PORT"
if (-not (Check-Parity $logs.full 'SMOKE:CAMPAIGN_FINAL_CHECKSUM=(\S+)' "--scenario italy_slice --seasons 60" "SLICE FULL")) { $failed = $true }
foreach ($order in 'set_tax', 'set_reform', 'hold_rite', 'build') { Expect $logs.realm "SMOKE:ORDER $order ok" 1 "REALM ORDER $order" }
Expect $logs.realm 'SMOKE:CONTINUE season=1 phase=planning' 1 "REALM CONTINUE"
foreach ($order in 'hold_games', 'grant_privilege', 'appoint') { Expect $logs.politics "SMOKE:ORDER $order ok" 1 "POLITICS ORDER $order" }
foreach ($order in 'take_loan', 'propose_law') { Expect $logs.laws "SMOKE:ORDER $order ok" 1 "LAWS ORDER $order" }
Expect $logs.laws 'SMOKE:ORDER persuade ok' 2 "LAWS PERSUADE"
Expect $logs.diplomacy 'SMOKE:ORDER declare_war' 0 "WAR NEEDS A SECOND CLICK"
foreach ($order in 'embassy', 'send_gift', 'marriage', 'propose_peace') { Expect $logs.diplomacy "SMOKE:ORDER $order ok" 1 "DIPLOMACY ORDER $order" }
Expect $logs.stance 'SMOKE:FIELD coast' 3 "BATTLEFIELD OF THE PROVINCE"
Expect $logs.orders 'SMOKE:CONTINUE season=1 phase=planning' 2 "CONTINUE TWICE"
Expect $logs.orders 'SMOKE:ORDER set_order ok' 2 "ORDERS AFTER CONTINUE"
Expect $logs.routes 'SMOKE:ORDER set_order ok' 2 "WAYPOINT"
Expect $logs.routes 'SMOKE:ROUTE_LEG army=2 steps=1 of 1' 1 "SECOND LEG OF A LONG MARCH"

Expect $logs.living 'SMOKE:REPLAY captured=\d+ battles=\d+' 3 "TURN SHOWN ON THE MAP"
Expect $logs.living 'SMOKE:TIP rows=[1-9]' 2 "NUMBERS EXPLAINED"
Expect $logs.tutorial 'SMOKE:TUTORIAL done' 1 "TUTORIAL TO THE END"
Expect $logs.tutorial 'the adviser is silent' 0 "TUTORIAL NEVER STUCK"
Expect $logs.phone 'SMOKE:ORDER (set_order|build) ok' 2 "ORDERS BY TOUCH"
Expect $logs.fingers 'SMOKE:ORDER set_order ok' 1 "ROUTE BY TOUCH"
Expect $logs.fingers 'SMOKE:NOTE economy' 1 "NOTE OF THE ADVISER"

Expect $logs.slots 'SMOKE:SAVE ok=true slot=slot1' 1 "SAVED INTO A SLOT, OVERWRITING ASKS FIRST"
Expect $logs.slots 'SMOKE:CONTINUE season=1 phase=planning slot=slot1' 1 "LOADED FROM A SLOT"
Expect $logs.fleet 'SMOKE:ORDER (build_ships|fleet_task) ok' 2 "ORDERS TO THE FLEET"
Expect $logs.heirs 'SMOKE:ORDER teach_heir ok' 1 "TEACHER FOR THE HEIR"
Expect $logs.regent 'SMOKE:MODS active=1' 1 "A BOY ON THE THRONE"
Expect $logs.mods 'SMOKE:MOD mod_json' 1 "DAMAGED MOD REFUSED"
Expect $logs.mods 'SMOKE:MOD mod_broken' 1 "IMPOSSIBLE RULES REFUSED"
Expect $logs.mods 'SMOKE:MOD added smoke' 1 "MOD ADDED"
Expect $logs.mods 'SMOKE:MODS active=1' 2 "A SAVED GAME KEEPS ITS MODS"
if (-not (Check-Parity $logs.oikumene 'SMOKE:CAMPAIGN_CHECKSUM=(\S+)' "--scenario oikumene --seasons 1" "OIKUMENE SEASON 1")) { $failed = $true }
if (-not (Check-Parity $logs.oikumene 'SMOKE:CAMPAIGN_FINAL_CHECKSUM=(\S+)' "--scenario oikumene --seasons 120" "OIKUMENE FULL")) { $failed = $true }
if (-not (Check-Parity $logs.greece 'SMOKE:CAMPAIGN_CHECKSUM=(\S+)' "--scenario greece --seasons 1" "HELLAS SEASON 1")) { $failed = $true }
if (-not (Check-Parity $logs.greece 'SMOKE:CAMPAIGN_FINAL_CHECKSUM=(\S+)' "--scenario greece --seasons 60" "HELLAS FULL")) { $failed = $true }

if (-not $failed) {
    Write-Host "SMOKE OK"
    exit 0
}
Write-Host "SMOKE FAILED"
exit 1
