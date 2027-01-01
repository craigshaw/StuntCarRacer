# Stage the Release development tool separately from the installed player.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build/windows'
$folder = Join-Path $build 'lan-trial'
$archive = Join-Path $build 'lan-trial.zip'
New-Item -ItemType Directory -Force -Path $folder | Out-Null
Copy-Item -LiteralPath (Join-Path $build 'Release/native_lan.exe') -Destination $folder
foreach ($name in 'LICENSE','THIRD_PARTY_NOTICES.md') {
    Copy-Item -LiteralPath (Join-Path $root $name) -Destination $folder
}

$launcher = @'
@echo off
setlocal EnableExtensions EnableDelayedExpansion
pushd "%~dp0" || exit /b 1
set "pack=stunt-car-racer.scr-assets"
if not exist "!pack!" set "pack=data\assets\stunt-car-racer.scr-assets"
if not exist "!pack!" set "pack=..\data\assets\stunt-car-racer.scr-assets"
if not exist "!pack!" (
    echo Place your own imported stunt-car-racer.scr-assets beside native_lan.exe.
    pause
    exit /b 1
)
echo Computer Link   @driver@   TCP 28600
set "addr="
set /p "addr=Enter the host PC's IPv4 address on your LAN: "
if not defined addr exit /b 1
echo Waiting for the other player. The game window opens when both PCs connect.
echo Session details will appear in @role@.log after the game closes.
native_lan.exe @role@ "!addr!" 28600 "!pack!" original --setup @driver@ > @role@.log 2>&1
set "status=!errorlevel!"
type @role@.log
pause
popd
exit /b !status!
'@
foreach ($role in 'host','join') {
    $driver = if ($role -eq 'host') { 'Alpha' } else { 'Bravo' }
    $launcher.Replace('@role@',$role).Replace('@driver@',$driver).Replace("`r`n","`n").Replace("`n","`r`n") |
        Set-Content -LiteralPath (Join-Path $folder "$role.cmd") -Encoding ascii
}
@'
Computer Link for Windows - development trial

Use a trusted local network. Each PC needs its own imported game data.
Unzip into a folder inside your portable game directory, or copy your
stunt-car-racer.scr-assets from data\assets beside native_lan.exe.
Keep the folder writable for host.log or join.log. Each run replaces its log.

Run host.cmd on one PC and then join.cmd on the other. Enter the host's
LAN IPv4 address on both PCs. Use a private network for the firewall prompt.
No port forwarding is needed.

Host presses Enter for Single Race, arrows to choose, then Enter for review.
C changes your preset. Each player presses Enter to confirm.
WASD or arrows to drive, Space to boost, P to pause, R to retire.
F toggles smoothing. M toggles mute. Esc leaves.
After a long network pause each driver must press P to resume.
On results, both press Enter for a rematch. Host Backspace changes track.

Try a full race and a rematch. Compare the result lines in the two logs.
Note steering feel, stalls, smoothing choice and whether the link is wired.
Disconnect once during another race and check that no winner is declared.
'@ | Set-Content -LiteralPath (Join-Path $folder 'Readme.txt') -Encoding ascii

# Always enumerate allowed files. Never include local imports or session logs.
$files = foreach ($name in 'native_lan.exe','LICENSE','THIRD_PARTY_NOTICES.md','host.cmd','join.cmd','Readme.txt') {
    Join-Path $folder $name
}
Compress-Archive -LiteralPath $files -DestinationPath $archive -Force
Get-FileHash -LiteralPath $archive
