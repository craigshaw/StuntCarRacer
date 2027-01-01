# Playing Stunt Car Racer

## Start

Open `dist/Stunt Car Racer.exe` after [building and staging](development.md#build-test-and-stage).
Choose your supported original ADF in the launcher, select settings and press
Play. The application validates the disk and retains its assets; the ADF stays
unchanged and is not needed on subsequent launches. Details shows the accepted
disk hash and imported pack path. No Kickstart ROM, emulator or Python is needed.

Missing/damaged assets disable Play until repaired. Failed import preserves an
existing valid pack. The launcher stays windowed; Play applies the chosen game
display mode in the same window. Mouse, Tab, arrows and controller operate it;
the Windows file picker uses its normal keyboard/mouse controls.

Launcher edits save on Play; closing discards edits while keeping successful
imports. Restore original defaults resets settings, including Original timing and
menu navigation, without changing assets or saves. Missing/new preferences use
Responsive navigation. Failed settings writes or startup remain in the launcher
with an error and retry route.

## RecompLauncher

Select your Quartex (QTX) or Woodpecker `.adf` in **Easy Setup**. The game
imports it once. **Play** goes straight to the original opening. If the
game needs repairs, choose the disk again. Change your preferences in
**Game Settings** or press **F10** in the game. Use a keyboard to enter names.

After Easy Setup, opening `Stunt Car Racer.exe` directly shows the native
launcher with the same imported disk, settings and progress in `recompdata/`.
If both folders exist, a valid import in `recompdata/` takes priority over
`data/`. A missing or damaged import leaves direct launches using `data/`.
Choose your ADF again in Easy Setup to repair the shared installation.
The game never moves or merges progress.

With cloud saves enabled, RecompLauncher syncs careers, personal bests,
multiplayer championships and both Hall of Fame categories, including ghosts.
Disk imports, display settings and last-used game selections stay on each PC.
After a restore, use Browse to select a career or multiplayer game.

**Switching from standalone?** Finish Easy Setup first. Close the game and
RecompLauncher, then back up both folders. To start with your existing progress,
copy the complete `careers/`, `multiplayer/` and `hall-of-fame/` folders from
`data/` into an empty save area in `recompdata/`. Leave the new assets and
settings in place. If you already have progress there or in the cloud,
keep both backups and choose which progress to use. Avoid merging Hall folders
or overwriting individual files.

## Controls

| Action | Keyboard | Xbox / XInput |
| --- | --- | --- |
| Navigate / confirm | Arrows, Enter or Space | Stick/D-pad, A |
| Back in Responsive menus | Escape | B |
| Accelerate / brake | Up/Down or W/S | Original: stick/D-pad up/down; Modern: RT/LT |
| Steer / boost | Left/Right or A/D, Space | Stick/D-pad, A or RB |
| Game menu | Esc in races/mode chooser; P outside text entry | Start |
| Settings | F10 or Game menu → Settings | Game menu → Settings |
| Fullscreen / smoothing / mute | F11 / I / M | Settings for fullscreen/smoothing |
| FPS counter | F | — |
| Leave race / quit | Game menu | Game menu; Back/View also has the original race-quit shortcut |

Text entry owns letters, including WASD, P, M, I and F. Names accept twelve
characters, retain case, use Shift for capitals and Backspace for deletion, and
retry empty input. Digits, spaces, `.`, `/` and `:` are accepted; leading spaces
are ignored. Menu numbers 1–4 select a row, then require confirmation.

Responsive navigation acts immediately, repeats a held direction after 300 ms
and every 100 ms thereafter, and adds Back with remembered selections. Confirm
and Back need fresh presses; held navigation must be released after a transition.
Original navigation retains recovered release waits, fades and cancellation.
This choice is independent of the driving preset.

## Single Race

Open a career under **Single Player League** and choose **Single Race** for a
three-lap race against the computer. Your career driver races automatically.

1. Choose Normal League or Super League, then a division and circuit.
2. On the matchup screen, use Left/Right to cycle through all eleven opponents.
   Press Enter, Space or A to confirm.
3. Use Left/Right to rotate the circuit preview. Confirm to start the race.

After the result and any record notice, **Race Again** returns to the preview
with the same opponent and a fresh car. **Change Opponent** keeps the circuit.
**Change Circuit** keeps the league and opponent. Back from the division list
lets you change league. **Cancel** on the league screen and **Main Menu**
after a race return to your career menu.

Faster eligible laps update your career bests and Practice ghosts for the
selected circuit and league. Completed laps and three-lap races also count
towards the Hall of Fame. Closing the game ends the race. Your season's
damage, standings and next fixture stay unchanged.

## Careers and records

Single Player League opens career selection:

- **New Career** creates an independent driver, even when another has the same
  name. Confirm the name and portrait roster to create the first autosave.
  A failed first save offers Retry/Cancel before racing.
- **Continue** opens the last-used career's main menu, rather than jumping
  directly into a race or report.
- **Browse Careers** appears when careers exist, ordered by last played with
  division, league and date. Up/Down scrolls; Left/Right moves three entries.
  Confirm a career to open it directly.

The career main menu has **Hall of Fame**, **Practise**, **Single Race** and
**Start Season**. The fourth row becomes **Resume Season** while a season is pending. Back from
a matchup, finish or report returns to the main menu with that exact stage
suspended. Back from the main menu returns to career selection, then the mode
chooser. These career routes work with either navigation policy. Preview Back
returns to its prepared matchup; A/Enter advances reports.

Autosave is always active, independently of driving/navigation presets. Closing
or crashing during unfinished racing resumes the same fixture at its pre-race
matchup, with pre-race damage and state. Completion captures the finish and
result before acknowledgement, so restoring it cannot score twice. Practice
cannot replace or advance a suspended season, including when interrupted.
There is no single-player manual save/load/Replay route or legacy HALL import.

Open **Hall of Fame** from an active career's main menu to browse **All players**.
**Driving as** identifies the open career. Completed human laps in a
career (Practice, Single Race and season races) and Turn Based multiplayer
save into separate Original and Enhanced installation-wide archives, together with completed competitive
three-lap races. Each track/league/timing/type board retains up to 20 attempts,
including ties and multiple attempts by one
name. Incomplete laps and opponents do not enter. Deleting/restoring a career or
clearing its PB cannot remove shared records or their retained ghosts.

The browser extends the original Hall artwork, colours and pixel font. Track,
league, timing and lap/race selectors sit above ten entries per page; tracks
follow Division 4 through Division 1 in the same order as Practice. Up/down
selects a filter, record or the bottom page control; left/right changes the
selected filter or page. Enter/Space/A advances a selector or page. Escape/B
returns to the career. Keyboard 1, 2 and 3 select track, league and lap/race;
4 selects Original / Enhanced timing.
These controls work with either navigation policy.

**Ready** means a lap's retained ghost has been validated; **None** means no usable
recording is available. Three-lap race entries have no ghost. Records reload on
opening or changing a filter; reopen the Hall to retry an unavailable archive.
Filters and selected records are remembered during the session.
The opening timing category follows Settings. Original records remain Original;
they are not converted into Enhanced times.

Select a lap with a **Ready** ghost and press Enter/Space/A to race it. The usual
track preview identifies the rival, time and league; Back cancels. The challenge
uses that track, timing category and complete Normal/Super configuration, even if your career is
in the other league. It follows Practice rules and cannot advance your season.
Leaving returns to the same Hall board and record. Closing resumes your normal
career, with any suspended season intact.

The selected rival stays fixed for the whole challenge, including after a faster
lap, clearing your career PB or displacement of its Hall record. New laps can
still improve your career PB and enter the Hall. Pause shows the target and the
separate career PB; **Clear career PB** leaves Hall records and rivals intact.
Ordinary Practice continues to chase your career PB automatically.

## Practice and seasons

Practise selects a division and one of its two tracks. Left/Right rotates the
overview; release then Enter/Space/A starts driving. Responsive Back returns from
preview to tracks, then divisions, then main. Original track Cancel returns
directly to main. Normal Practice exit returns to the same division's tracks;
choosing again creates a fresh race without discarding the career or season.

Your fastest completed human lap is saved automatically for each career, circuit
and Normal/Super league. Practice, Single Race and season races share that best;
Original and Modern controls do too. A brief new-personal-best notice confirms
an improvement. Completed improvements survive a later loss or quit. Local
multiplayer does not record career ghosts.

In Practice, a translucent ghost follows the saved lap from the start line.
Complete a first lap to create a target; a new best becomes the target on the
following lap. F10 Settings → Practice ghost turns it on/off, defaulting to on.
Recording continues while hidden, and revealing it midway through a lap keeps
the correct elapsed position. The ghost fades near your car and after its finish.
On Draw Bridge it temporarily fades around an incompatible crossing and shows
“Bridge conditions differ”; the live bridge continues to follow real cars.

The Practice Game menu shows your current target and separate career PB.
Clear career PB asks for confirmation and removes that career's best time and
recording for the current circuit and league.
The lap in progress cannot replace that PB; PB recording becomes eligible again
at the next start-line crossing. Hall recording continues through the clear.
Clearing does not affect a selected Hall rival, Hall records or other careers.

Original driving controls latch acceleration until braking. Modern accelerates
only while gas is held and coasts on release. Boost alone does not restart gas.
The table above shows the defaults. You can [remap driving inputs](#settings)
without changing how the accelerator works. Triggers switch on above 30 and
the stick has a 7,849-unit deadzone. Opposing steering
cancels and brake takes priority over gas across keyboard/controller input.

Start Season proceeds through matchup, overview, racing, results, records and
standings. Single-player seasons have six fixtures, including computer-only
races, then promotion/relegation and the roster. Holding F1 while confirming a
matchup forfeits the remaining fixtures using the original scoring rules.
Winning normal Division 1 begins Super League Division 4. Super League victory
uses its original message without the separate division-winner award image.

## Multiplayer

Choose **Multiplayer** on the opening screen, then choose how to play.
**Turn Based** opens your saved championships. **Split Screen** lets two
people drive on one PC. **Computer Link - LAN** connects two PCs. Both
simultaneous modes offer Single Race. Championship is still greyed out.
Use Esc or controller B to go back.

In both Single Race modes, choose a saved driver with Left or Right in the
name editor, or type a name of up to 12 characters. Enter or A accepts it.
An empty name uses Player 1 or Player 2. Only the display name is copied.
The career, controls and personal bests stay separate.

Results show total points for each seat followed by **+** the points earned
in that race. A win is worth two points and the fastest lap earns one.
The totals also appear on track selection. Rematches keep them across track
and league changes.
Leaving Single Race clears them. Split Screen and LAN use original Computer
Link scoring and do not submit Hall of Fame records or ghosts. Human laps
in Turn Based remain eligible.

### Split Screen

Choose **Multiplayer → Split Screen → Single Race** for a two-player exhibition on this PC.
Use Up and Down to select a row, then Left and Right to change the track,
league or either driver's control preset. Press Enter or controller A to
open **Driver setup**. Select **Driver 1** or **Driver 2** and press Enter
or A to choose a local profile or type a name. Left and Right on a driver
row switch their control preset.

Select **Choose seats** to assign the keyboard or controllers. P1 is at
the top or left. Use Up or Down to select a seat, or join in order starting
with P1. Esc or B returns to Driver setup.

| Devices | Joining and driving |
| --- | --- |
| Two XInput controllers | Press A on each controller. Each uses the bindings for that driver's preset. |
| Keyboard and one controller | Press Enter for the keyboard and A on the controller in the desired order. Both use their preset bindings. |
| Shared keyboard | Press and release Enter twice. P1 uses WASD and Space for boost. P2 uses the arrow keys and Ctrl for boost. These keys are fixed while sharing. |

Release the controls to start. Some keyboards cannot register every combination
of simultaneous keys. Use a controller if inputs go missing. **Auto (Native)**
fits each view separately. A 16:9 window stacks the two views and a 32:9 window
puts them side by side. The other view settings apply to both players.

Escape, P or Start opens the shared Game menu. Losing focus pauses both drivers.
Resume restarts the clock immediately. Release and press any held driving
control again to use it. The other controls work straight away.
If an assigned controller disconnects, press A on a controller or Enter on the
keyboard to fill the vacant seat, then release the controls. **Leave Race**
abandons the exhibition and returns to setup. Controller Back/View retires just
that driver when the original rules allow it.

Choose **Rematch** to return to the track selector with the last settings
and driver names. Both drivers join again. **Multiplayer** ends the series.

### Computer Link - LAN

On both PCs, start the same version of the game with each PC's own imported
assets. Choose **Multiplayer → Computer Link - LAN**. Use a trusted local
network. Computer Link has no authentication or encryption.

1. Check the local IP shown on each PC. With **Host Game** or **Join Game**
   selected, use Left and Right to switch networks. **This PC** is only for
   two installations on the same computer. Optionally select **Driver** to
   choose a local profile or type a name. Auto uses Player 1 for the host
   and Player 2 for the guest.
2. P1 chooses **Host Game → Start Hosting**. The game waits up to two minutes.
   Switch **Advertise** off first to allow direct joins only.
3. P2 chooses **Join Game**. After a two-second search, choose the host by
   its IP. Left and Right cycle through multiple games. If the game is missing,
   choose **Enter IP Address**, type the host's IPv4 address and press Enter.
   Hosting uses TCP port 28600. Optional discovery uses UDP port 28601.
4. The host chooses **Single Race**, selects track and league with the arrow
   keys or D-pad, then presses Enter or A to review. On **Review single race**,
   Left and Right on the keyboard or D-pad change your own control preset.
   C or controller X also works during setup and review. Each PC uses its own bindings.
   The host can go back with Backspace or Y. Edits clear both Ready votes.
5. Both press Enter or A to get ready. Press again to withdraw while waiting.
   Esc or B leaves the connection during setup.

Each driver sees their own cockpit and hears their own engine. Esc, P or
Start opens the Game menu and pauses both cars. Losing focus or disconnecting
a controller also pauses the race. If a network stall pauses both games,
both drivers must resume. **Leave Race** or a broken link ends an unfinished
race without scoring it. To retire and concede under the race rules, press
controller Back/View or R if R is free in your driving bindings.

On the results screen press Enter or A to vote for a rematch or withdraw
your vote. Both votes return you to track selection on the same connection.
The host can also reopen setup with Backspace or Y. Review the settings
and ready up again to start. Esc or B leaves.

### Turn-based championships

Choose **Multiplayer → Turn Based** for Continue, New Game and Browse Saved
Games as applicable. Existing saves and recovery copies work in place.
New Game asks for a
title, any division and Normal/Super League, independently of careers. When
adding a driver, type their name or use Left and Right to select a saved
career name. Add Player retains names. Continue requires two, and the eighth name
automatically completes setup. Every driver races the first track, then the
second. Race/track summaries retain wins, lap/race bonuses and individual damage.
Scores accumulate across four championships before reset; there is no promotion
or relegation. F1 at a matchup forfeits the remaining turns on that track.
Setup stays a draft until the
roster is confirmed and its first save succeeds. A failed first save offers Retry
or Cancel without entering a championship.

Continue opens the game's home. Resume Championship returns to the exact pending
matchup, finish or report without acknowledging it; Start Championship begins the
next one after completion. Back returns home without advancing a report. Practise
uses a temporary session and leaves the championship intact. An unfinished race
resumes at that human's prepared matchup, retaining earlier completed turns.

## Game menu and leaving a race

Escape opens the Game menu in a race or mode chooser. In nested original menus
it retains Back/Cancel. P and controller Start open the Game menu from menus or
racing; P still types normally in name editors. Controller B has no parent at
the mode chooser. Focus loss or controller disconnection pauses driving and
requires explicit resume. Hover over a Game menu option or confirmation
and left-click to select it. Drag off the row before releasing to cancel.

Resume returns to the underlying screen. Settings opens the shared display and
control options. **Restart Practice** takes you straight back to the start of
the same track, including during a crash or lift. It discards the unfinished
lap and keeps completed records. A Hall challenge keeps its selected rival.
Restart is also available in local multiplayer Practice.

Leave Race appears only while unfinished and exits immediately,
including during crash/lift/recovery; original damage and scoring still apply.
Back/View retains a separate original quit shortcut that can wait for recovery.
At a finish message, release fire and press again to continue.

Quit to Desktop starts with Cancel selected. Escape/B, P or Start cancels back
to the Game menu. Quitting an unfinished career race resumes later at its saved
matchup; multiplayer does the same for the current human driver. Quitting, closing
the window and Alt+F4 all flush saved-game/Hall/ghost writes. If saving fails, Retry/
Leave unsaved/Cancel remains available; cancelling returns to the Game menu
without resuming racing. There is no return-to-launcher action.

## Multiplayer saved games

Each named game lives in `multiplayer/<title>-<short-id>/game.scr-multiplayer`,
with its roster, configuration, damage, accumulated scores and recovery copies.
Copy or rename complete folders while the game is closed. Browse Saved Games
discovers them automatically; titles need not be unique. Confirm an entry to
open it directly. Each folder is an independent game, including copies with the
same internal ID. There are no copy-resolution or file-management menus.

The original slot, save-disc, format, access-file and manual Replay routes are
retired from the player. Legacy multiplayer saves are not imported.

## Settings

The launcher and **F10** share **Display**, **Controls** and **Gameplay**.
Click a tab or switch with Ctrl+Tab or LB/RB. In the launcher, Tab moves
between controls. In F10, Tab switches tabs. Use the arrows or D-pad to
navigate, Left/Right to change a value and Enter/A to select.

**Display** previews the aspect ratio and roll cage. **Gameplay** shows a
sample lap time and a Practice ghost you can hide. These examples use your
imported game data and leave your own races and records alone.

On **Controls**, choose Original or Modern, then select a slot for Accelerate,
Brake, Steer left, Steer right or Boost. Press a key or gamepad input, or pick
a gamepad input on screen even without a controller connected. Press Escape or
Start to stop listening. Select **Test inputs** to light up the assigned
slots without navigating menus. Escape or Start finishes the test.

- Each preset remembers two slots per device for each action. Use **+ Add**
  for a second input. Delete or **Clear** removes a binding if another remains.
- When an input is in use, confirm **Swap** or **Move** to reassign it.
  **Reset** above a column restores that device for the selected preset.
- Menu navigation, text entry and shortcuts keep their usual controls.
  Start opens the Game menu and Back/View retains its race-quit shortcut.

**Play** saves launcher choices. **Apply** saves in-game changes.
Cancel, Escape, B, F10 or Start restores previous choices and window placement
outside binding capture. Settings opened from the Game menu return there.
Gameplay and audio pause while editing. Release held controls before resuming.

| Setting | Choices and effect |
| --- | --- |
| Display mode | Windowed or borderless fullscreen on the window's monitor; F11 toggles and restores the prior placement |
| Image sizing | Integer, Fit or Stretch |
| Integer scale | Auto (default) or 1×–32×; largest fitting whole scale caps oversized choices |
| Filtering | Nearest neighbour or Bilinear for Fit/Stretch; Integer always uses nearest neighbour |
| 60 FPS smoothing | Off holds original update poses; On smooths completed snapshots without changing game speed |
| Driving preset | Original or Modern, each with separate keyboard and gamepad bindings |
| Menu navigation | Responsive (default) or Original |
| Aspect ratio | 4:3 Original (default), 4:3 Extended, 16:9, 21:9, 32:9 or Auto (Native) |
| Translucent roll cage | On (default) lets you see through the upper frame and side braces in widescreen, including Auto above 4:3. Off makes them solid. Both 4:3 views always use a solid cage. |
| Practice ghost | Show or hide the current target; capture continues while hidden |
| Timing | Enhanced (default), displaying `m:ss.mmm`, or Original |

Enhanced timing uses straight-line crossing estimates between 120 ms updates and
measures elapsed driving time, adding 260 ms each time the game recovers your car
after a fall. Original retains the original clock and race rules. Both eligible
record categories save regardless of the displayed choice. The choice selects your Practice PB target
and clear action; clearing one leaves the other category intact. A Hall challenge
keeps its rival's timing category until you return.

`~` marks an approximate Enhanced result, which cannot set a PB or enter the Hall.
`--:--.---` means no Enhanced time is available. Older saved finish screens retain
their Original result and show unavailable Enhanced fields; new saved finishes
retain both displays. The post-race record notice follows the selected timing
category. Enhanced notices show reliable new Enhanced track records, using the
same millisecond values as the Hall. Winners, points and the other competition
reports retain the original rules and times.

**To fill the screen without stretching**, select **Auto (Native)** for Aspect
ratio and **Fit** for Image sizing. The race view follows the window as you
resize it and uses the monitor's shape in fullscreen. It adjusts the visible
scenery from 4:3 to 32:9. Beyond that range, Fit adds borders.

**21:9** gives an exact 21:9 view. On a 3440×1440 display, Fit shows a
3360×1440 race with 40 pixels of border on each side. Auto (Native) with Fit
uses all 3440 pixels. It also fills a 1280×800 handheld display at 16:10.

**Integer** uses 240-pixel display-height steps. Its Auto scale selects the
largest whole step that fits, so borders can remain even with Auto (Native).
Fixed scales resize the windowed game area and centre fullscreen output.
At 3× the fixed views measure 960×720, 1280×720, 1680×720 and 2560×720.
**Stretch** fills the surface by changing proportions. The game remembers the
filter and integer scale separately.

Extended reveals scenery in the black upper corners. Wide modes add world and
extended side braces/blue interior around the same-size original car and arch.
At equal display height the car retains its scale. Menus, previews and saved
finish screens remain 4:3. Aspect changes preview immediately and Cancel restores
the old choice. See [view details](components/presentation.md#views).

Gameplay stays at 120 ms, wheel/engine state at 50 Hz, and host presentation
targets 60 FPS. Smoothing blends camera/suspension, wheel placement, particles
and lifting chains; rotation, image phases and gameplay events keep their own
timing. Original shows `m:ss.hh` at game-update cadence. Enhanced follows the
presented car, including interpolated crossings and recovery penalties. Both
retain completed-lap holds and freeze with pause/finish. DROP START/PRESS FIRE,
dust and sparks retain their original
conditions. F toggles the initially hidden host FPS counter, averaged over one
second; it is independent of simulation and types normally during name entry.

## Data and recovery

Standalone player data lives in `data/` beside `Stunt Car Racer.exe`.
[RecompLauncher](#recomplauncher) uses the same layout in `recompdata/`. Everyone using that
game folder sees the same settings, careers and records. Move the whole folder
to carry them with you; a copy is independent. Use a writable folder if Windows
denies access. The game does not fall back to AppData.

| Location | Content |
| --- | --- |
| `assets/` | Imported pack and provenance |
| `settings.ini` | Shared preferences and separate last-used career/game choices |
| `careers/<driver>-<short-id>/` | Career checkpoint, private bests/ghosts and recoveries |
| `multiplayer/<title>-<short-id>/game.scr-multiplayer` | Named multiplayer game and adjacent recovery generations |
| `hall-of-fame/original/`, `hall-of-fame/enhanced/` | Independent shared records, recordings and recoveries |

When updating, close the game and keep `data/` and `recompdata/` intact.
Development launches can select another complete root with
`--data-dir`. Self-contained career folders contain
`career.scr-career`, its recovery copies and `personal-bests/original/` and
`personal-bests/enhanced/` with their recordings and recoveries. Copy or rename
the whole career folder with the game closed; it appears in Browse Careers
without editing settings. The full stored identity is independent of its name.
Copying a career does not add its past results to the shared Hall.

Compatible career and multiplayer folders load by convention. Copies with the
same internal ID remain independent: choosing one loads and autosaves that folder
without changing the other. Use the operating system to copy, rename, replace or
delete folders with the game closed. There is no save import or layout conversion.
Renaming the last-used folder may require choosing it again through Browse.
No old Windows profile data is discovered automatically.

A second launch using the same data directory brings the existing window forward
where accessible, otherwise reports that the folder is in use. A process-held
file lock prevents competing writers across Windows logon sessions and releases
on exit; a leftover `player.lock` filename does not block the next launch.
Saving/Saved appears in menus/pause; Not saved persists after failure. Retry or
Continue without saving retains current RAM progress, and later checkpoints retry.
Switching saved games or closing waits for writes and offers Retry/Leave unsaved/Cancel
if needed. Leaving unsaved can lose progress since the last successful write.

Careers, multiplayer games and shared records keep two previous valid generations.
Last-used folders are preferences in settings,
so losing preferences does not hide saved careers.
A damaged/missing current file recovers the newest valid copy with a notice.
With no usable copy, that saved game stays unavailable; choose or create another.
An unreadable or unsupported shared archive is preserved and reports a save
failure; there is no Hall reset or individual delete action.
Ghost recordings also keep two recovery copies. An unavailable saved ghost can
be explicitly cleared from the Practice Game menu; a write failure keeps the
best in memory and the last good file. Automatic loading and saving preserve
unsupported formats; a confirmed PB clear removes all copies of that selected PB.
Preferences also replace files atomically; missing settings use defaults and
supported older versions migrate. Damaged/unsupported settings require explicit
Restore original defaults in the launcher, preserving the old document before
replacement. Failed Apply offers retry.

See [development](development.md) for checkout-local paths, command-line overrides,
recording and checks. The direct-race and captured replay viewers have different
controls, documented in [development tools](../tools/README.md#viewers).
