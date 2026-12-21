# Imperium client — Defold 1.14 (Bob headless build)
# Usage: powershell -ExecutionPolicy Bypass -File clients/defold/build_web.ps1
$ErrorActionPreference = "Stop"
$client = $PSScriptRoot
$repo = (Resolve-Path (Join-Path $client "..\..")).Path
$out = Join-Path $repo "out\defold-web"

$candidates = @(
    $env:DEFOLD_HOME,
    "D:\Programs\Defold",
    "C:\Program Files (x86)\Defold",
    "C:\Program Files\Defold",
    ($env:LOCALAPPDATA + "\Defold")
) | Where-Object { $_ }
$defold = $candidates | Where-Object { Test-Path ($_ + "\packages") } | Select-Object -First 1
if (-not $defold) { throw "Defold not found. Install Defold 1.14+ or set DEFOLD_HOME." }

$jdk = Get-ChildItem (Join-Path $defold "packages") -Directory -Filter "jdk-*" | Select-Object -First 1
$jar = Get-ChildItem (Join-Path $defold "packages") -Filter "defold-*.jar" | Select-Object -First 1
if (-not $jdk -or -not $jar) { throw "Defold packages are incomplete in $defold" }
$java = Join-Path $jdk.FullName "bin\java.exe"

if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force -Path $out | Out-Null

& $java -cp $jar.FullName com.dynamo.bob.Bob `
    --root $client --variant debug --archive `
    --platform wasm-web --architectures wasm-web `
    --bundle-output $out resolve build bundle
if ($LASTEXITCODE -ne 0) { throw "bob failed with exit code $LASTEXITCODE" }

$index = Get-ChildItem $out -Recurse -Filter "index.html" | Select-Object -First 1
if (-not $index) { throw "index.html not found under $out" }
Write-Host "BUNDLE OK: $($index.FullName)"
