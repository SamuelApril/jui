<#
.SYNOPSIS
    Builds the prebuilt JUI SDK for Windows x64 and zips it.

.DESCRIPTION
    Configures and builds jui.lib four times (Release and Debug, against the
    static and the DLL MSVC runtime), installs them into one SDK tree and
    writes dist/jui-<version>-windows-x64.zip. Needs Visual Studio 2022
    (or pass -Generator for another one).

    Layout:
        include/jui.h
        lib/jui.lib  lib/juid.lib          /MT  and /MTd
        lib/md/jui.lib  lib/md/juid.lib    /MD  and /MDd
        lib/cmake/JUI/                     find_package(JUI)
        doc/jui.md  LICENSE  licenses/

.EXAMPLE
    pwsh scripts/package.ps1
    pwsh scripts/package.ps1 -Test     # also run the test suite first
#>
param(
    [string]$BuildRoot = "build/package",
    [string]$OutDir = "dist",
    # Build with the oldest supported toolset: a library from VS 2022 links
    # into VS 2022 and newer projects, but not the other way round.
    [string]$Generator = "Visual Studio 17 2022",
    [switch]$Test
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $version = (Select-String -Path CMakeLists.txt -Pattern 'project\(JuicerNativeUI VERSION ([0-9.]+)').Matches[0].Groups[1].Value
    $name = "jui-$version-windows-x64"
    $sdk = Join-Path $OutDir $name
    if (Test-Path $sdk) { Remove-Item -Recurse -Force $sdk }

    $flavors = @(
        @{ Dir = "mt"; Runtime = 'MultiThreaded$<$<CONFIG:Debug>:Debug>';    LibDir = "lib";    Dll = "ON" },
        @{ Dir = "md"; Runtime = 'MultiThreaded$<$<CONFIG:Debug>:Debug>DLL'; LibDir = "lib/md"; Dll = "OFF" }
    )
    foreach ($f in $flavors) {
        $build = Join-Path $BuildRoot $f.Dir
        $testing = if ($Test -and $f.Dir -eq "mt") { "ON" } else { "OFF" }
        cmake -S . -B $build -G $Generator -A x64 `
            "-DCMAKE_MSVC_RUNTIME_LIBRARY=$($f.Runtime)" `
            "-DJUI_SDK_LIBDIR=$($f.LibDir)" "-DJUI_SDK_DLL=$($f.Dll)" `
            "-DBUILD_TESTING=$testing" "-DJUI_BUILD_EXAMPLES=$testing"
        if ($LASTEXITCODE) { throw "configure failed ($($f.Dir))" }
        foreach ($config in "Release", "Debug") {
            $target = if ($testing -eq "ON" -and $config -eq "Release") { "ALL_BUILD" }
                      elseif ($f.Dll -eq "ON" -and $config -eq "Release") { "JuicerNativeUIShared" }
                      else { "JuicerNativeUI" }
            cmake --build $build --config $config --target $target -- /m "/v:minimal"
            if ($LASTEXITCODE) { throw "build failed ($($f.Dir) $config)" }
            if ($testing -eq "ON" -and $config -eq "Release") {
                ctest --test-dir $build -C Release --output-on-failure
                if ($LASTEXITCODE) { throw "tests failed" }
            }
            cmake --install $build --config $config --component SDK --prefix $sdk
            if ($LASTEXITCODE) { throw "install failed ($($f.Dir) $config)" }
        }
    }

    $zip = Join-Path $OutDir "$name.zip"
    if (Test-Path $zip) { Remove-Item -Force $zip }
    Compress-Archive -Path $sdk -DestinationPath $zip
    Write-Host "SDK: $sdk"
    Write-Host "Zip: $zip"
}
finally { Pop-Location }
