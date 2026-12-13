# D01/D04/D05. Check the actual release files, including all ZIP entries.
param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $Directory).Path
$names = @('Tabora-Setup-x64.exe', 'Tabora-Portable-x64.zip')
$found = Get-ChildItem -LiteralPath $root -Force | Select-Object -ExpandProperty Name
if (Compare-Object ($names + 'SHA256SUMS.txt') $found -CaseSensitive) { throw 'Unexpected release contents' }
$hashes = @(Get-Content -LiteralPath (Join-Path $root 'SHA256SUMS.txt'))
if ($hashes.Count -ne 2) { throw 'Missing checksums' }
foreach ($name in $names) {
    $sha = (Get-FileHash -LiteralPath (Join-Path $root $name) -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($hashes -cnotcontains "$sha  $name") { throw "Checksum mismatch for $name" }
}
$setup = (Get-Item -LiteralPath (Join-Path $root $names[0])).VersionInfo
if ($setup.ProductVersion.Trim() -ne '1.0.0') { throw 'Unexpected setup version' }
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [IO.Compression.ZipFile]::OpenRead((Join-Path $root $names[1]))
$temp = Join-Path ([IO.Path]::GetTempPath()) ([Guid]::NewGuid().ToString() + '.exe')
try {
    if ($zip.Entries.Count -ne 1 -or $zip.Entries[0].FullName -cne 'Tabora.exe') { throw 'Unexpected Portable ZIP contents' }
    [IO.Compression.ZipFileExtensions]::ExtractToFile($zip.Entries[0], $temp)
    $portable = (Get-Item -LiteralPath $temp).VersionInfo
    if ($portable.ProductVersion -ne $setup.ProductVersion.Trim()) { throw 'Versions differ' }
    foreach ($path in @((Join-Path $root $names[0]), $temp)) {
        $bytes = [IO.File]::ReadAllBytes($path)
        $pe = [BitConverter]::ToInt32($bytes, 60)
        if ([BitConverter]::ToUInt16($bytes, $pe + 4) -ne 0x8664) { throw 'Expected x64' }
    }
} finally {
    $zip.Dispose()
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp }
}
Write-Output 'PASS D01/D04/D05 two x64 packages v1.0.0, single-file Portable, exact asset list and SHA-256'
