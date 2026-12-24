# stage_defold: copies shared C++ sources into clients/defold/sim_ext so the Defold
# extension builder can compile them (architecture §12, item 3).
# Usage: powershell -ExecutionPolicy Bypass -File tools/stage_defold/stage_defold.ps1
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$ext = Join-Path $repo "clients\defold\sim_ext"
$inc = Join-Path $ext "include"
$src = Join-Path $ext "src"

function Copy-Tree([string]$from, [string]$to) {
    New-Item -ItemType Directory -Force -Path $to | Out-Null
    Copy-Item (Join-Path $from "*") $to -Recurse -Force
}
function Copy-One([string]$from, [string]$to) {
    $dir = Split-Path -Parent $to
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    Copy-Item $from $to -Force
}

# Headers (include roots match the CMake include layout).
Copy-Tree (Join-Path $repo "engine\foundation\include\foundation") (Join-Path $inc "foundation")
Copy-Tree (Join-Path $repo "engine\math\include\math") (Join-Path $inc "math")
Copy-Tree (Join-Path $repo "engine\tactics\include\tactics") (Join-Path $inc "tactics")
Copy-One (Join-Path $repo "engine\graph\include\graph\graph.hpp") (Join-Path $inc "graph\graph.hpp")
Copy-One (Join-Path $repo "engine\strategy\include\strategy\ledger.hpp") (Join-Path $inc "strategy\ledger.hpp")
Copy-One (Join-Path $repo "engine\strategy\include\strategy\world.hpp") (Join-Path $inc "strategy\world.hpp")
Copy-One (Join-Path $repo "engine\content\include\content\json.hpp") (Join-Path $inc "content\json.hpp")
Copy-One (Join-Path $repo "engine\persistence\include\persistence\container.hpp") (Join-Path $inc "persistence\container.hpp")
Copy-One (Join-Path $repo "games\imperium\session\session.hpp") (Join-Path $inc "session\session.hpp")
Copy-One (Join-Path $repo "games\imperium\scenario\battle_fixture.hpp") (Join-Path $inc "scenario\battle_fixture.hpp")
Copy-One (Join-Path $repo "games\imperium\scenario\events_runtime.hpp") (Join-Path $inc "scenario\events_runtime.hpp")
Copy-One (Join-Path $repo "games\imperium\campaign\campaign.hpp") (Join-Path $inc "campaign\campaign.hpp")
Copy-One (Join-Path $repo "games\imperium\campaign\campaign_internal.hpp") (Join-Path $inc "campaign\campaign_internal.hpp")

# Translation units required by the extension (no tests, no tools, no filesystem adapters).
$sources = @(
    @("engine\foundation\src\rng.cpp", "generated_foundation_rng.cpp"),
    @("engine\math\src\geometry.cpp", "generated_math_geometry.cpp"),
    @("engine\graph\src\graph.cpp", "generated_graph.cpp"),
    @("engine\strategy\src\ledger.cpp", "generated_strategy_ledger.cpp"),
    @("engine\strategy\src\world.cpp", "generated_strategy_world.cpp"),
    @("engine\content\src\json.cpp", "generated_content_json.cpp"),
    @("engine\persistence\src\container.cpp", "generated_persistence_container.cpp"),
    @("engine\tactics\src\battle.cpp", "generated_tactics_battle.cpp"),
    @("games\imperium\scenario\battle_fixture.cpp", "generated_scenario_battle_fixture.cpp"),
    @("games\imperium\scenario\events_runtime.cpp", "generated_scenario_events_runtime.cpp"),
    @("games\imperium\campaign\campaign_load.cpp", "generated_campaign_load.cpp"),
    @("games\imperium\campaign\campaign_rules.cpp", "generated_campaign_rules.cpp"),
    @("games\imperium\campaign\campaign_phases.cpp", "generated_campaign_phases.cpp"),
    @("games\imperium\campaign\campaign_battle.cpp", "generated_campaign_battle.cpp"),
    @("games\imperium\campaign\campaign_stage5.cpp", "generated_campaign_stage5.cpp"),
    @("games\imperium\campaign\campaign_ai.cpp", "generated_campaign_ai.cpp"),
    @("games\imperium\campaign\campaign_realm.cpp", "generated_campaign_realm.cpp"),
    @("games\imperium\campaign\campaign_politics.cpp", "generated_campaign_politics.cpp"),
    @("games\imperium\campaign\campaign_laws.cpp", "generated_campaign_laws.cpp"),
    @("games\imperium\campaign\campaign_leaders.cpp", "generated_campaign_leaders.cpp"),
    @("games\imperium\campaign\campaign_naval.cpp", "generated_campaign_naval.cpp"),
    @("games\imperium\campaign\campaign_schism.cpp", "generated_campaign_schism.cpp"),
    @("games\imperium\campaign\campaign_assault.cpp", "generated_campaign_assault.cpp"),
    @("games\imperium\campaign\campaign_diplomacy.cpp", "generated_campaign_diplomacy.cpp"),
    @("games\imperium\campaign\campaign_io.cpp", "generated_campaign_io.cpp"),
    @("games\imperium\session\session.cpp", "generated_session.cpp")
)
# Remove stale generated sources, keep hand-written sim_ext.cpp.
Get-ChildItem $src -Filter "generated_*.cpp" -ErrorAction SilentlyContinue | Remove-Item -Force
foreach ($s in $sources) {
    Copy-One (Join-Path $repo $s[0]) (Join-Path $src $s[1])
}

# Stage manifest for CI drift check / diagnostics.
$manifestLines = @()
$manifestLines += "sim_ext.cpp"
foreach ($s in $sources) { $manifestLines += $s[1] }
Set-Content -Path (Join-Path $ext "generated_manifest.txt") -Value $manifestLines -Encoding ascii

# Scenario data bundled with the client as custom resources (loaded via sys.load_resource).
$data = Join-Path $repo "clients\defold\data"
New-Item -ItemType Directory -Force -Path $data | Out-Null
Copy-Item (Join-Path $repo "content\scenarios\two_fords\two_fords.json") (Join-Path $data "two_fords.json") -Force
Copy-Item (Join-Path $repo "content\scenarios\italy\italy.json") (Join-Path $data "italy.json") -Force
Copy-Item (Join-Path $repo "content\scenarios\italy_slice\italy_slice.json") (Join-Path $data "italy_slice.json") -Force
Copy-Item (Join-Path $repo "content\scenarios\greece\greece.json") (Join-Path $data "greece.json") -Force
Copy-Item (Join-Path $repo "content\scenarios\oikumene\oikumene.json") (Join-Path $data "oikumene.json") -Force
$locales = Join-Path $data "locales"
New-Item -ItemType Directory -Force -Path $locales | Out-Null
Copy-Item (Join-Path $repo "content\base\locales\en.json") (Join-Path $locales "en.json") -Force
Copy-Item (Join-Path $repo "content\base\locales\ru.json") (Join-Path $locales "ru.json") -Force

Write-Host ("staged {0} sources, headers in {1}" -f $sources.Count, $inc)
