$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

if (!(Test-Path "data\packs\daily.cimedb")) {
    Write-Host "[1/3] Compiling modular profession lexicon packs data\packs\*.cimedb..." -ForegroundColor Cyan
    python tools\build_lexicon.py
    if ($LASTEXITCODE -ne 0) { exit 1 }
}

$objDir = "build\obj"
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

$coreSources = @(
    "src\core\pinyin_parser.cpp",
    "src\core\double_pinyin.cpp",
    "src\core\v_mode_eval.cpp",
    "src\core\lexicon.cpp",
    "src\core\habit_engine.cpp",
    "src\core\ime_engine.cpp",
    "src\net\lexicon_updater.cpp",
    "src\security\crypto_vault.cpp",
    "src\security\dpapi_storage.cpp",
    "src\platform_win\win32_platform.cpp"
)

$uiSources = @(
    "src\platform_win\keyboard_hook.cpp",
    "src\ui\candidate_window.cpp",
    "src\ui\status_bar.cpp",
    "src\ui\secure_keyboard.cpp",
    "src\ui\decrypt_popup.cpp",
    "src\ui\workbench_window.cpp",
    "src\main.cpp"
)

$commonFlags = @(
    "-std=c++20", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
    "-DUNICODE", "-D_UNICODE", "-DNOMINMAX",
    "-finput-charset=UTF-8", "-fexec-charset=UTF-8",
    "-Isrc"
)

$libs = @(
    "-lgdiplus", "-ldwmapi", "-lbcrypt", "-lcrypt32", "-lcomctl32",
    "-lcomdlg32", "-luser32", "-lgdi32", "-lshell32", "-lpsapi", "-lwinhttp"
)

# Check newest header timestamp for safe incremental rebuilds
$newestHdr = (Get-ChildItem -Path "src" -Recurse -Filter "*.hpp" | Sort-Object LastWriteTime -Descending | Select-Object -First 1).LastWriteTime

function Compile-Unit($src) {
    $safe = ($src -replace '[\\/\.]', '_') + ".o"
    $obj = Join-Path $objDir $safe
    $srcTime = (Get-Item $src).LastWriteTime
    $need = !(Test-Path $obj)
    if (!$need) {
        $objTime = (Get-Item $obj).LastWriteTime
        if ($srcTime -gt $objTime -or $newestHdr -gt $objTime) { $need = $true }
    }
    if ($need) {
        Write-Host "  CC $src" -ForegroundColor DarkGray
        & g++ @commonFlags -c $src -o $obj
        if ($LASTEXITCODE -ne 0) { exit 1 }
    }
    return $obj
}

Write-Host "[2/3] Building native C++20 CipherIME.exe..." -ForegroundColor Cyan
$coreObjs = @(); foreach ($s in $coreSources) { $coreObjs += (Compile-Unit $s) }
$uiObjs = @();   foreach ($s in $uiSources)   { $uiObjs += (Compile-Unit $s) }

& g++ -O2 @coreObjs @uiObjs -o "CipherIME.exe" -mwindows -municode @libs
if ($LASTEXITCODE -ne 0) { exit 1 }

if (Test-Path "tests\test_suite.cpp") {
    Write-Host "[3/4] Building native C++20 test_suite.exe..." -ForegroundColor Cyan
    $testObj = Compile-Unit "tests\test_suite.cpp"
    & g++ -O2 @coreObjs $testObj -o "tests\test_suite.exe" @libs
    if ($LASTEXITCODE -ne 0) { exit 1 }
}

if (Test-Path "tests\benchmark_suite.cpp") {
    Write-Host "[4/5] Building native C++20 benchmark_suite.exe..." -ForegroundColor Cyan
    $benchObj = Compile-Unit "tests\benchmark_suite.cpp"
    & g++ -O2 @coreObjs $benchObj -o "tests\benchmark_suite.exe" @libs
    if ($LASTEXITCODE -ne 0) { exit 1 }
}

if (Test-Path "tests\updater_test_suite.cpp") {
    Write-Host "[5/5] Building native C++20 updater_test_suite.exe..." -ForegroundColor Cyan
    $updObj = Compile-Unit "tests\updater_test_suite.cpp"
    & g++ -O2 @coreObjs $updObj -o "tests\updater_test_suite.exe" @libs
    if ($LASTEXITCODE -ne 0) { exit 1 }
}

Write-Host "Build succeeded! Output: $root\CipherIME.exe" -ForegroundColor Green
