# Packs a plugin folder (manifest.json + the libraries it names + images\*, the pictures of its symbols) into <id>.skyplugin next to the folder.
# Only the libraries that exist go in (a Windows-only build packs a Windows-only package); the packed manifest lists them.
# -Bundled <folder> -BundledName <libskyplugin_x.so>: also writes <folder>\<id>.json, the manifest of the plugin packed
# into the Android app (its libraries are <folder>\<abi>\<BundledName>; Skytouch.csproj SkytouchBundledPluginsDir).
# Usage: pack.ps1 -Folder <plugin folder> [-Bundled <folder> -BundledName <name>]
param([Parameter(Mandatory = $true)][string]$Folder, [string]$Bundled, [string]$BundledName)
$ErrorActionPreference = 'Stop'
$Folder = (Resolve-Path $Folder).Path
$manifestPath = Join-Path $Folder 'manifest.json'
if (-not (Test-Path $manifestPath)) { throw "No manifest.json in $Folder" }
$m = Get-Content $manifestPath -Raw | ConvertFrom-Json
if ($m.id -notmatch '^[A-Za-z0-9._-]{3,80}$') { throw "manifest id must be 3-80 letters, digits, '.', '_' or '-'" }
if (-not $m.binaries) { throw 'manifest has no "binaries"' }

$present = [ordered]@{}
foreach ($p in $m.binaries.PSObject.Properties) {
    $bin = Join-Path $Folder $p.Value
    if (-not (Test-Path $bin)) { Write-Host "$($p.Name): not built, left out"; continue }
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $stream = [System.IO.File]::OpenRead($bin)
    try { $hash = ([System.BitConverter]::ToString($sha.ComputeHash($stream))).Replace('-', '').ToLower() } finally { $stream.Dispose() }
    Write-Host "$($p.Name): $($p.Value)  sha256 $hash"
    $present[$p.Name] = $p.Value
}
if ($present.Count -eq 0) { throw 'none of the libraries the manifest names is there' }
$packed = $m.PSObject.Copy()
$packed.binaries = [pscustomobject]$present

$out = Join-Path (Split-Path $Folder -Parent) ($m.id + '.skyplugin')
if (Test-Path $out) { Remove-Item $out }
# entries with '/' (Windows PowerShell's ZipFile.CreateFromDirectory writes backslashes, which other zip readers do not take)
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::Open($out, 'Create')
try {
    $e = $zip.CreateEntry('manifest.json')
    $w = New-Object System.IO.StreamWriter($e.Open(), (New-Object System.Text.UTF8Encoding($false)))
    try { $w.Write(($packed | ConvertTo-Json -Depth 5)) } finally { $w.Dispose() }
    foreach ($rel in $present.Values) {
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $Folder $rel), $rel.Replace([char]92, [char]47))
    }
    # the pictures of its symbols (plugin API 4: layer / draw command "image"): images\*.png | svg | jpg, at most 256 KB each
    $images = Join-Path $Folder 'images'
    if (Test-Path $images) {
        foreach ($f in Get-ChildItem $images -File | Where-Object { $_.Extension -match '^\.(png|svg|jpg|jpeg)$' }) {
            if ($f.Length -gt 262144) { Write-Host "images/$($f.Name): over 256 KB, left out"; continue }
            [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $f.FullName, 'images/' + $f.Name)
            Write-Host "images/$($f.Name)"
        }
    }
}
finally { $zip.Dispose() }
Write-Host "Packed $out"

if ($Bundled) {
    $b = $m.PSObject.Copy()
    $bb = [ordered]@{}
    if ($BundledName -and (Test-Path (Join-Path $Bundled "arm64-v8a\$BundledName"))) { $bb['android-arm64'] = $BundledName }
    if ($BundledName -and (Test-Path (Join-Path $Bundled "x86_64\$BundledName"))) { $bb['android-x64'] = $BundledName }
    # the WebAssembly module packed in as <id>.wasm (every platform runs it in the page)
    if ($present.Contains('wasm')) {
        if (-not (Test-Path $Bundled)) { New-Item -ItemType Directory $Bundled | Out-Null }
        Copy-Item (Join-Path $Folder $present['wasm']) (Join-Path $Bundled ($m.id + '.wasm')) -Force
        $bb['wasm'] = $m.id + '.wasm'
    }
    $b.binaries = [pscustomobject]$bb
    # the pictures of its symbols, beside it as <id>@<name> (Skytouch.csproj packs them in, the app reads them by that name)
    $images = Join-Path $Folder 'images'
    if (Test-Path $images) {
        if (-not (Test-Path $Bundled)) { New-Item -ItemType Directory $Bundled | Out-Null }
        foreach ($f in Get-ChildItem $images -File | Where-Object { $_.Extension -match '^\.(png|svg|jpg|jpeg)$' -and $_.Length -le 262144 }) {
            Copy-Item $f.FullName (Join-Path $Bundled ($m.id + '@' + $f.Name)) -Force
        }
    }
    $bm = Join-Path $Bundled ($m.id + '.json')
    [System.IO.File]::WriteAllText($bm, ($b | ConvertTo-Json -Depth 5), (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "Bundled manifest $bm"
}
