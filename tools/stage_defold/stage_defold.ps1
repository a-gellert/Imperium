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
New-Item -ItemType Directory -Force -Path (Join-Path $inc "content") | Out-Null
Copy-One (Join-Path $repo "engine\content\include\content\json.hpp") (Join-Path $inc "content\json.hpp")
Copy-Tree (Join-Path $repo "engine\tactics\include\tactics") (Join-Path $inc "tactics")
New-Item -ItemType Directory -Force -Path (Join-Path $inc "persistence") | Out-Null
Copy-One (Join-Path $repo "engine\persistence\include\persistence\container.hpp") (Join-Path $inc "persistence\container.hpp")
Copy-One (Join-Path $repo "games\imperium\session\session.hpp") (Join-Path $inc "session\session.hpp")
Copy-One (Join-Path $repo "games\imperium\scenario\battle_fixture.hpp") (Join-Path $inc "scenario\battle_fixture.hpp")

# Translation units required by the extension slice (no tests, no tools).
$sources = @(
    @("engine\math\src\geometry.cpp", "generated_math_geometry.cpp"),
    @("engine\content\src\json.cpp", "generated_content_json.cpp"),
    @("engine\persistence\src\container.cpp", "generated_persistence_container.cpp"),
    @("engine\tactics\src\battle.cpp", "generated_tactics_battle.cpp"),
    @("games\imperium\scenario\battle_fixture.cpp", "generated_scenario_battle_fixture.cpp"),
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

# Scenario data bundled with the client as a custom resource (loaded via sys.load_resource).
$data = Join-Path $repo "clients\defold\data"
New-Item -ItemType Directory -Force -Path $data | Out-Null
Copy-Item (Join-Path $repo "content\scenarios\two_fords\two_fords.json") (Join-Path $data "two_fords.json") -Force

Write-Host ("staged {0} sources, headers in {1}" -f $sources.Count, $inc)
