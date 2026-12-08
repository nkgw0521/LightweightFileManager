# Helper for release-windows.bat. Do not run directly.
param(
    [Parameter(Mandatory = $true)][ValidateSet('version', 'package')][string]$Step,
    [string]$Version = '',
    [switch]$Bump,
    [switch]$SkipSmokeTest
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$utf8 = New-Object System.Text.UTF8Encoding($false)

function Update-File([string]$path, [string]$pattern, [string]$replacement) {
    $text = [System.IO.File]::ReadAllText($path, $utf8)
    if (-not [regex]::IsMatch($text, $pattern)) { throw "Version text was not found in $path" }
    [System.IO.File]::WriteAllText($path, [regex]::Replace($text, $pattern, $replacement), $utf8)
}

if ($Step -eq 'version') {
    $cmakePath = Join-Path $root 'CMakeLists.txt'
    if ($Bump) {
        $cmakeText = [System.IO.File]::ReadAllText($cmakePath, $utf8)
        $match = [regex]::Match($cmakeText, 'project\(LightweightFileManager VERSION (\d+)\.(\d+)\.(\d+)')
        if (-not $match.Success) { throw "Current version was not found in $cmakePath" }
        $Version = '{0}.{1}.{2}' -f $match.Groups[1].Value, $match.Groups[2].Value, ([int]$match.Groups[3].Value + 1)
    }
    if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "Version must look like 1.2.3 (got '$Version')" }
    Update-File $cmakePath '(project\(LightweightFileManager VERSION )\d+\.\d+\.\d+' ('${1}' + $Version)
    Update-File (Join-Path $root 'src\main.cpp') '(Lightweight File Manager\\nVersion )\d+\.\d+\.\d+' ('${1}' + $Version)
    Write-Host "Version set to $Version (CMakeLists.txt, src\main.cpp)"
    exit 0
}

# ---- Step: package -------------------------------------------------------
$buildExe   = Join-Path $root 'build-windows-x64\app\lightweight-file-manager.exe'
$releaseDir = Join-Path $root 'release'
$releaseZip = Join-Path $releaseDir 'LightweightFileManager-windows-x64.zip'
$releaseExe = Join-Path $releaseDir 'lightweight-file-manager.exe'
foreach ($path in @($buildExe, $releaseZip)) {
    if (-not (Test-Path $path)) { throw "Not found: $path" }
}

$work = Join-Path ([System.IO.Path]::GetTempPath()) ('lfm-release-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    # 1. Build the new ZIP in a temp folder (release\ is untouched until all checks pass).
    $newZip = Join-Path $work 'new.zip'
    Copy-Item $releaseZip $newZip
    $archive = [System.IO.Compression.ZipFile]::Open($newZip, 'Update')
    try {
        $entry = $archive.GetEntry('lightweight-file-manager.exe')
        if ($null -eq $entry) { throw 'lightweight-file-manager.exe was not found at the top level of the ZIP.' }
        $entry.Delete()
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $buildExe, 'lightweight-file-manager.exe', 'Optimal')
    } finally {
        $archive.Dispose()
    }

    # 2. Extract it and verify the exe inside is the one just built.
    $extract = Join-Path $work 'x'
    [System.IO.Compression.ZipFile]::ExtractToDirectory($newZip, $extract)
    $builtHash = (Get-FileHash $buildExe -Algorithm SHA256).Hash
    $zippedHash = (Get-FileHash (Join-Path $extract 'lightweight-file-manager.exe') -Algorithm SHA256).Hash
    if ($builtHash -ne $zippedHash) { throw 'The exe inside the new ZIP does not match the built exe.' }

    # 3. Smoke test: the exe must stay running for 5 seconds next to the bundled Qt DLLs.
    if (-not $SkipSmokeTest) {
        Write-Host 'Smoke test: starting the packaged exe for 5 seconds...'
        $proc = Start-Process -FilePath (Join-Path $extract 'lightweight-file-manager.exe') -WorkingDirectory $extract -PassThru
        Start-Sleep -Seconds 5
        if ($proc.HasExited) {
            throw ('The packaged exe exited within 5 seconds (exit code {0}). Release files were NOT updated. Check Event Viewer > Windows Logs > Application.' -f $proc.ExitCode)
        }
        [void]$proc.CloseMainWindow()
        if (-not $proc.WaitForExit(5000)) { $proc.Kill() }
        Write-Host 'Smoke test passed.'
    }

    # 4. Everything passed: update release\.
    Copy-Item $newZip $releaseZip -Force
    Copy-Item $buildExe $releaseExe -Force
    Write-Host ''
    Write-Host 'Release updated:'
    Write-Host ('  {0}  ({1:N0} bytes)' -f $releaseZip, (Get-Item $releaseZip).Length)
    Write-Host ('  {0}  ({1:N0} bytes)' -f $releaseExe, (Get-Item $releaseExe).Length)
    Write-Host ('  exe SHA-256: {0}' -f $builtHash)
} finally {
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
}
