param(
    [string]$Adf,
    [string]$AssetPack = 'analysis/assets/stunt-car-racer.scr-assets',
    [ValidateRange(0,7)][int]$Track = 0,
    [switch]$ExactTicks,
    [switch]$SkipBuild,
    [string]$TrackDraft,
    [switch]$QuickLaunch
)
$ErrorActionPreference = 'Stop'
if ($TrackDraft) {
    if ($Track -ne 0) { throw 'Little Ramp drafts require track 0.' }
    $TrackDraft = (Resolve-Path -LiteralPath $TrackDraft).Path
}
$taskRoot = Split-Path -Parent $PSScriptRoot
if (-not [System.IO.Path]::IsPathRooted($AssetPack)) { $AssetPack = Join-Path $taskRoot $AssetPack }
Push-Location -LiteralPath $taskRoot
try {
    if ($QuickLaunch) {
        if ($Adf) { throw 'Run without -QuickLaunch to import an ADF.' }
        $executable = Join-Path $taskRoot 'build/windows/Release/native_replay_viewer.exe'
        foreach ($file in @($executable, $AssetPack)) {
            if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
                throw "Missing '$file'. Run without -QuickLaunch to prepare Practice."
            }
        }
    } else {
        . (Join-Path $PSScriptRoot 'env.ps1')
        $pythonTool = Get-ScrPython
        $checkArguments = @((Join-Path $PSScriptRoot 'check_native_startup.py'), '--pack', $AssetPack)
        if ($Adf) { $checkArguments += @('--adf', $Adf) }
        if ($SkipBuild) { $checkArguments += '--skip-build' }
        & $pythonTool (Join-Path $PSScriptRoot 'check_repository_assets.py')
        if ($LASTEXITCODE -ne 0) { throw 'Original asset data was found in the Git index.' }
        & $pythonTool @checkArguments
        if ($LASTEXITCODE -ne 0) { throw 'Native startup verification failed. See analysis/native-startup/.' }
        $checked = Get-Content (Join-Path $taskRoot 'analysis/native-startup/check-results.json') -Raw | ConvertFrom-Json
        $executable = Join-Path $taskRoot $checked.viewer.path
    }
    $reportDirectory = Join-Path $taskRoot 'analysis/native-startup'
    $drivesDirectory = Join-Path $taskRoot 'analysis/live-driving'
    if ($TrackDraft) {
        $reportDirectory = Join-Path $taskRoot 'analysis/little-ramp-prototype'
        $drivesDirectory = Join-Path $reportDirectory 'drives'
    }
    $arguments = @('--asset-pack', $AssetPack, '--track', [string]$Track,
        '--trace', (Join-Path $reportDirectory 'window-native.csv'),
        '--report', (Join-Path $reportDirectory 'window-report.json'),
        '--recordings-dir', $drivesDirectory)
    if ($ExactTicks) { $arguments += '--no-interpolation' }
    if ($TrackDraft) { $arguments += @('--track-draft', $TrackDraft) }
    $quotedArguments = ($arguments | ForEach-Object { '"' + $_ + '"' }) -join ' '
    Start-Process -FilePath $executable -ArgumentList $quotedArguments -WorkingDirectory $taskRoot -WindowStyle Normal | Out-Null
}
finally { Pop-Location }
