# Run in PowerShell with CMake, clang++ and mingw32-make on PATH.
param(
    [Parameter(Mandatory)][string]$ISCC,
    [string]$BuildRoot = (Join-Path $PSScriptRoot '..\build\release')
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$compiler = (Resolve-Path -LiteralPath $ISCC).Path
foreach ($mode in @('installed', 'portable')) {
    $out = Join-Path $BuildRoot $mode
    $portable = if ($mode -eq 'portable') { 'ON' } else { 'OFF' }
    cmake -S $root -B $out -G 'MinGW Makefiles' -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXE_LINKER_FLAGS_RELEASE=-s "-DTABORA_PORTABLE=$portable" -DBUILD_TESTING=ON
    if ($LASTEXITCODE) { throw "CMake configure failed for $mode" }
    cmake --build $out --parallel 3
    if ($LASTEXITCODE) { throw "Build failed for $mode" }
}

$installed = (Get-Item -LiteralPath (Join-Path $BuildRoot 'installed\Tabora.exe'))
$portable = (Get-Item -LiteralPath (Join-Path $BuildRoot 'portable\Tabora.exe'))
$version = $installed.VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+$' -or $version -ne $portable.VersionInfo.ProductVersion) { throw 'Inconsistent versions' }
$dist = Join-Path $root "dist\v$version"
if (Test-Path -LiteralPath $dist) { throw "A release directory already exists at $dist" }
$stage = [IO.Directory]::CreateDirectory((Join-Path $BuildRoot ([guid]::NewGuid().ToString()))).FullName
& $compiler '/Qp' "/DAppExe=$($installed.FullName)" "/O$stage" (Join-Path $PSScriptRoot 'Tabora.iss')
if ($LASTEXITCODE) { throw "Inno Setup failed ($LASTEXITCODE)" }

$names = @('Tabora-Setup-x64.exe', 'Tabora-Portable-x64.zip')
Compress-Archive -LiteralPath $portable.FullName -DestinationPath (Join-Path $stage $names[1]) -CompressionLevel Optimal
$hashes = foreach ($name in $names) {
    $hash = (Get-FileHash -LiteralPath (Join-Path $stage $name) -Algorithm SHA256).Hash
    "$($hash.ToLowerInvariant())  $name"
}
Set-Content -LiteralPath (Join-Path $stage 'SHA256SUMS.txt') -Value $hashes -Encoding ascii
& (Join-Path $root 'tests\release.ps1') -Directory $stage
[void][IO.Directory]::CreateDirectory($dist)
foreach ($name in ($names + 'SHA256SUMS.txt')) {
    [IO.File]::Copy((Join-Path $stage $name), (Join-Path $dist $name))
}
& (Join-Path $root 'tests\release.ps1') -Directory $dist
Get-ChildItem -LiteralPath $dist | Select-Object Name, Length
