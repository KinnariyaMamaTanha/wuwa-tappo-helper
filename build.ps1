param([string]$Zig = "zig")
$ErrorActionPreference = "Stop"
Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Path "build" -Force | Out-Null
    # Pin the x64 baseline so the builder's AVX-512 features cannot leak into releases.
    $flags = @("-target", "x86_64-windows-gnu", "-mcpu=baseline",
               "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Os", "-s")
    $libs = @("-lole32", "-loleaut32", "-luser32", "-luuid", "-lgdi32")
    & $Zig cc @flags tests.c -o build/tests.exe @libs
    if ($LASTEXITCODE) { throw "Cannot compile tests" }
    & .\build\tests.exe
    if ($LASTEXITCODE) { throw "Logic tests failed" }
    & $Zig cc @flags check.c -o build/check.exe @libs
    if ($LASTEXITCODE) { throw "Cannot compile diagnostic" }
    & $Zig cc @flags main.c -o build/TappoHelper.exe @libs -lshell32 "-Wl,--subsystem,windows"
    if ($LASTEXITCODE) { throw "Cannot build tray app" }
    Get-Item -LiteralPath "build/TappoHelper.exe" | Select-Object FullName, Length
} finally {
    Pop-Location
}
