$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$openspec = (Get-Command openspec -ErrorAction SilentlyContinue).Source
if (-not $openspec) {
    $openspec = "C:\nvm4w\nodejs\openspec.cmd"
}
if (-not (Test-Path $openspec)) {
    throw "openspec no encontrado"
}

# pytest usa C:/Users/USUARIO/AppData/Local/cafesort-pytest como basetemp.

# 1. Backend tests, dos veces
Push-Location "$root\cafesort\Backend"
& .venv\Scripts\python.exe -m pytest -q
if ($LASTEXITCODE -ne 0) { throw "pytest (1) falló con $LASTEXITCODE" }
& .venv\Scripts\python.exe -m pytest -q
if ($LASTEXITCODE -ne 0) { throw "pytest (2) falló con $LASTEXITCODE" }

# 2. seed.py --reset sin --db/--force debe negarse
cmd /c ".venv\Scripts\python.exe seed.py --reset >nul 2>&1"
if ($LASTEXITCODE -eq 0) { throw "seed.py --reset no se negó sin --db/--force" }
Pop-Location

# 3. Frontend: tipos y build
Push-Location "$root\cafesort\Frontend"
& pnpm check
if ($LASTEXITCODE -ne 0) { throw "pnpm check falló con $LASTEXITCODE" }
& pnpm build
if ($LASTEXITCODE -ne 0) { throw "pnpm build falló con $LASTEXITCODE" }
Pop-Location

# 4. Auditoría real de recursos externos (solo src/href/fetch/import)
$bad = Get-ChildItem -Path "$root\cafesort\Frontend\dist" -Recurse -File |
    Select-String -Pattern '(src|href)="https?://|fetch\(["'']https?://|import\(["'']https?://' -AllMatches
if ($bad) { throw "recursos externos en dist: $($bad.Path -join ', ')" }

# 5. Licencia de Tailwind presente
$lic = Select-String -Path "$root\cafesort\Frontend\dist\_astro\*.css" -Pattern "MIT License" -Quiet
if (-not $lic) { throw "falta el aviso de licencia de Tailwind" }

# 6. AGENTS coherente
$sa = Select-String -Path "$root\AGENTS.md" -Pattern "SQLAlchemy 2.1.9" -AllMatches
if (-not $sa) { throw "AGENTS no menciona el stack opcional" }

# 7. OpenSpec
Push-Location $root
& $openspec validate "cafesort-telemetry" --strict
if ($LASTEXITCODE -ne 0) { throw "openspec telemetry falló con $LASTEXITCODE" }
& $openspec validate "cafesort-operator-console" --strict
if ($LASTEXITCODE -ne 0) { throw "openspec console falló con $LASTEXITCODE" }
& $openspec validate "cafesort-live-view" --strict
if ($LASTEXITCODE -ne 0) { throw "openspec live-view falló con $LASTEXITCODE" }
& $openspec validate "cafesort-4k-roi-capture" --strict
if ($LASTEXITCODE -ne 0) { throw "openspec 4k-roi falló con $LASTEXITCODE" }
Pop-Location

# 8. Smoke de UI aislado (8010 + data/smoke.db)
Push-Location "$root\cafesort\Frontend"
& node tests\smoke.mjs
if ($LASTEXITCODE -ne 0) { throw "smoke de UI falló con $LASTEXITCODE" }
Pop-Location

Write-Host "VERIFY OK" -ForegroundColor Green
