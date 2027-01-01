# Rendering and audio

[app/presentation/](../../app/presentation/) and
[src/render/](../../src/render/) own drawing;
[app/race/race_scene.cpp](../../app/race/race_scene.cpp) captures the race frames.
Player controls and display choices are documented in [playing](../playing.md).

## Snapshots

Live racing and replay share `RaceScene`. Retained frames own camera, cockpit,
events, moving-track data and geometry history. `renderView` and interpolation
use private copies: repeated, reverse or alternate-camera queries must leave
simulation, RNG, saved frames and future history unchanged.

Smoothing blends completed poses, adding one gameplay tick of live presentation
latency. Restart and terminal transitions cut rather than blend. Particle births,
recycled slots, image phases, damage and HUD events remain discrete; wheel
rotation follows its separate 50 Hz timeline.

The shared scene builder emits far commands before near commands in both Practice
and racing. Road, horizon, mountains and the lazily inserted opponent share line
allocation and painter order. Preserve that history and the opponent marker;
generic depth sorting is not a substitute for the recovered command stream.

The optional [ghost renderer](personal-best-ghosts.md) carries reciprocal forward
depth with projected road/side endpoints through clipping and viewport closure.
The player captures track depth only at pixels covered by the clipped ghost raster.
The rendering proofs can request full track-depth coverage on every frame.
The same ordered scanline fills determine colour and depth. Later painter fills
replace both where depth is captured. Unmerged source strips supply
angular ray/triangle depth within each fill, with endpoint interpolation retained
at straight fill boundaries and viewport closure. This presentation
metadata is not written to recovered RAM. Ghost-disabled rendering keeps its baseline
colour path and allocation limits; a separate mesh rasterizer is not the ghost's
live track-visibility mask.
Viewport closure may use a clamped endpoint of a rejected line; its depth
interpolation stays within that source edge rather than extrapolating through
zero. Missing endpoint attributes remain unknown and fail the proof's complete
coverage check instead of borrowing an arbitrary depth from another edge.

## Views

Original and Extended use a 320×200 canvas. The 16:9, 21:9 and 32:9 canvases
are 432×200, 576×200 and 864×200. The host displays the original 320 columns
at 4:3 (320×240 at 1×) and clips only added scenery. Exact 21:9 uses the
centre 560 columns of the 576-column canvas.

For Auto (Native), the host resolves the current client dimensions before each
render and selects the smallest canvas covering the required width at that
scale. It uses Extended at 4:3 and below, and limits the view to 32:9 at the
wide end. The host centres and clips the result to the actual client ratio
within those bounds. Fit can use the entire client while Integer retains its
whole-height steps. Menus, previews and saved finish images stay 4:3. During
a resize, a retained fade can only expose the columns it captured.

The launcher and F10 share a native tabbed editor. Display and Gameplay draw
stills from an isolated, unrecorded RaceScene loaded from the player's pack.
The sample ghost uses a later pose on that track. No player session, career
or lap target participates. Controls translates two slots per device for each
action to the existing five-bit driving mask before latching. Save the
Auto choice, never its temporary render width. Standalone settings keep
version 11 (12 for Auto and 21:9) with the default translucent cage.
Choosing a solid cage writes version 13 with `translucent-roll-cage=0`.
Custom driving bindings write version 14. Each preset stores ten virtual-key
codes and ten gamepad codes in action order, with zero for empty slots.
Every action must retain at least one binding per device. Invalid codes,
reserved shortcuts and duplicate assignments fail validation. Older files
receive the original mappings for both presets.

Expanded views must update projection admission, clipping, queue storage,
mountains, opponents and raster bounds together. Their larger buffers and line
budgets are private and bounded. Original retains its recovered limits on
stock tracks. The Practice runner opts into larger drawing buffers for
edited elevation profiles, which can retain every road sample. This keeps
the same viewport and camera, honours shorter track-specific cuts and
limits far projection to one circuit of the mesh.

In wide Split Screen and LAN cockpits, linked opponents use the road queue
and viewport clip beyond the disk's 3,200-unit track-distance cutoff.
When a projected axle would shrink below six pixels in both dimensions,
the renderer builds the small silhouette around that axle's centre with
the camera's roll. The projected ground footprint and road painter order
still govern placement and occlusion. Both 4:3 views and non-linked races
retain the original car projection. The split-screen tests compare the same
32:9 snapshot from the two-view and single-seat renderers.

Derive exterior transparency from indexed artwork topology, before palette fades;
a global black colour key would erase opaque car details. Compose the wide cage
and its damage once before drawing the opaque car and effects. With translucency
on, blend the cage over the world and retain both palette identities in fade
captures. With it off, draw directly over the world using single palette indices.
Both 4:3 views ignore this preference.

## Audio and host state

[src/audio/](../../src/audio/) preserves ordered sample requests, 50 Hz engine
updates and sample-completion events. Audio consumes copied inputs and separate
state; the Windows output worker never writes gameplay state. Pause stops audio
advancement as well as gameplay.

Overlays and focus/controller loss preserve the fractional gameplay clock and
suppress held input until release. Settings Cancel restores window placement
and preferences. Preserve preference migration when adding settings; filtering,
aspect and smoothing remain independent choices.

Race key events latch input immediately, while the 60 Hz presentation timer
schedules their redraw. Keyboard auto-repeat must not insert duplicate race
paints between those ticks. Menu and overlay changes can still repaint immediately.

Use [verification by change](../development.md#choose-verification-by-change),
including simulation-isolation checks and visual inspection. Native raster
coverage and audio output do not establish cycle-exact Amiga hardware behaviour.
