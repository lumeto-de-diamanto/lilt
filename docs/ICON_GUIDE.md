# Menu icon guide

Choose icons for what a menu row **means**, not for a word in its label, its
implementation, or the physical controller currently driving it. Icons complement
labels; they do not replace them.

The icon names below are exact asset identifiers. Most general-purpose artwork
is Tabler Outline. The 24 `input-*` icons, `console`, `controller-port`,
`light-gun`, `motion-control` and `rumble` were AI-generated at the project
owner's request and share the same provenance; `rumble` intentionally reuses
the vibration-line motif from Tabler's `device-mobile-vibration`. Provenance is
recorded beside the assets. Assets live in [`assets/menu-icons`](../assets/menu-icons/README.md).
The [`manifest`](../assets/menu-icons/manifest.json) records exact frontend,
core-option and category assignments; the [`embedded mappings`](../src/menu_icon_data.hpp)
are used by the menu renderer.

## Choosing an icon

1. **Check for an existing assignment.** Preserve an explicit assignment rather
   than replacing it with a broader interpretation.
2. **Identify the subject and operation.** A core, console, processor, controller
   and controller port have different icons. A directory entry and the action
   that selects that directory also have different icons.
3. **Prefer the specific subject.** An enhancement to resolution uses
   `box-margin`, not the generic enhancement icon. A processor clock-rate setting
   uses `dashboard`, not the generic processor icon.
4. **Follow the emulated input device.** A mouse driving a DS stylus still
   controls touch input; a touchpanel driving an emulated mouse still controls a
   mouse.
5. **Use the appropriate fallback.** Unclassified settings use `adjustments`;
   unrecognized files use `file-unknown`. Do not invent a meaning from a similar
   shape or a translated label.

Apply category mappings using the core filename and native category ID. The same
category title can have different meanings in different cores. A category's icon
does not determine the icons of all options inside it.

### Repeated icons

Within an ordinary menu or dropdown, do not repeat a **primary leading semantic
icon**. Check each dropdown separately from its parent menu. Selection ticks,
navigation chevrons and player-slot indicators do not count as leading icons.

Exceptions:

- File/directory browsers and core-selection lists may repeat their entry icons.
- A page containing core-provided settings may repeat icons, including on its
  frontend-owned rows. Merely loading a game or opening a per-game page does not
  make a frontend-only page exempt.
- The complete category sets of Mesen, PicoDrive, SwanStation, melonDS DS and
  LRPS2 each require distinct category icons. Options within a category may
  repeat their subject icons.

Never solve a collision by choosing an unrelated icon. Repetition exceptions
do not override semantic boundaries or the exclusive uses of `player-play`,
`player-stop` and `power`.

## General menu icons

### `adjustments`

Use for settings whose subject has no established icon, or for mixed controls
without a more specific shared concept. This is the neutral unknown-setting
fallback.

Do not use it instead of a known subject, or as the default symbol for every
settings page. Global settings use `settings`; unknown files use `file-unknown`.

### `arrows-split-2`

Use for multitaps and multiplayer adapters that split an emulated connection
into multiple controller connections, including SNES, NES and PlayStation
multitap controls.

A controller itself uses `device-gamepad-2`; an individual port or expansion
slot uses `controller-port`. Moving a controller between player slots is not a
multitap.

### `aspect-ratio`

Use for aspect correction, widescreen modes and patches, and controls that
determine the extent of a widescreen image. This includes Mode 7 layer/sprite
widening, window stretching and widescreen boundary-marker selection.

Resolution and sample dimensions use `box-margin`; cutting away image edges
uses `crop`.

### `battery-vertical`

Use for battery and power-related settings, including emulating console and
controller batteries and polling device batteries.

Do not use it to indicate the current state of a battery. Battery-powered saves
use `device-floppy`.

### `binary`

Use for firmware and BIOS files, their locations and selection, and controls
specifically modifying or bypassing BIOS behavior. Examples include Super Game
Boy BIOS selection, GameCube BIOS skipping, and BIOS fast-boot patches.

A broader console boot-mode choice, such as DS Direct versus Native boot, uses
`console`. Ordinary game files use `file`; game saves use `device-floppy`.

### `bluetooth`

Use when the setting specifically concerns Bluetooth, such as Bluetooth
passthrough.

A controller does not use this icon merely because its connection is wireless:
controller identity uses `device-gamepad-2`. Internet, IP addresses, DNS and
servers use `network`.

### `box`

Use for 3D rendering: renderer/backend selection, shaders, geometry, lighting,
depth, fog, texture filtering and 3D anti-aliasing/supersampling. PlayStation's
renderer belongs here, as do 3D precision/HDR and vertex-color interpolation
controls.

Mode 7, 2D, and non-specific rendering controls use `brush`. Dedicated
resolution/downsampling controls use `box-margin`; worker threads and
synchronization use `cpu-2`; texture/shader caches use `memory`. A 3D-rendering
category does not override those more specific subjects.

### `box-margin`

Use for explicit resolution, image-size and output-resampling controls in either
direction: internal-resolution multipliers, below-native rendering, upscaling,
downsampling and scaled image copies.

The feature keeps this icon when its choices include Native or Off. Anti-aliasing
and supersampling follow their rendering subject (`box` for 3D, `brush` for
2D/Mode 7). Lilt's Smooth pixel scaling uses `resize`; image shape uses
`aspect-ratio`; removing image edges uses `crop`.

### `brush`

Use for general console rendering that is not specific to 3D, including sprites,
backgrounds, compositing. Examples include sprite limits, Mode 7 perspective/
supersampling, gradient-line smoothing, 2D chroma smoothing and opacity-only
compositing controls.

Affine transformations, like the GBA's sprite scaling or the SNES's Mode 7,
belong here even when they create a perspective effect. Explicitly 2D
options can also use this icon inside a 3D-capable core. Use `box` for 3D
rendering, `box-margin` for explicit resolution changes, `palette` for chosen
colors or overall tone calibration, and `grain` for dithering.

### `calendar`

Use for calendar dates: birthdays, year/month/day values and relative offsets
measured in calendar days or years.

Time of day and alarms use `clock`. Frame sequencing uses `keyframes`; clock
frequencies use `dashboard`.

### `check`

Use as an inline indicator of the **currently committed choice** in a dropdown.
It remains with that choice while the user highlights another entry.

It is not a primary setting icon, an inheritance indicator, or a general
confirmation action. Selecting the current directory uses `folder-check`;
inheritance uses `link`; an unbound input uses `zero-config`.

### `clock`

Use for time of day, clock-setting modes, alarms and hour/minute offsets.
Examples include an emulated system's initial clock and firmware alarm time.

Dates use `calendar`. Processor clock speed is a frequency (`dashboard`),
and frame pacing belongs to `keyframes`.

### `console`

Use for the emulated console/system: console-settings entries, machine-model
selection, DS/DSi mode, console lid-state display and general console boot modes.

Libretro cores use `cpu`; processor execution uses `cpu-2`; controllers use
`device-gamepad-2`. BIOS-specific boot controls use `binary`. Batteries use
`battery-vertical`.

3D rendering controls use `box`; generic output/display behavior uses
`device-tv`.

### `controller-port`

Use for emulated hardware ports, connectors, expansion slots and their attached
accessories/configuration. Examples include controller/PlayStation ports, DS
Slot-2, and N64 controller Paks.

Specific add-ons should use their respective subjects: controllers use
`device-gamepad-2`; multitap adapters use `arrows-split-2`, and added memory
uses `memory`. Network port numbers use `network`.

### `cpu`

Use for Libretro software emulation cores: core entries in a chooser and
categories specifically about configuring the core as a software component.

Do not use it for the emulated console (`console`) or processor execution
(`cpu-2`). A core's individual options still use their specific subject icons.

### `cpu-2`

Use for processors and execution behavior: CPU execution engines, JIT/HLE
choices, worker-thread configuration and processor/worker synchronization.
Rendering workers, disc-read threads and CPU/GPU synchronization belong here.

LRPS2 EE Cycle Skipping belongs here because it changes processor-cycle
accounting, not frame skipping. EE Cycle Rate, overclocking, and other
explicit frequency/rate scaling use `dashboard`. Frame order, pacing and
presentation use `keyframes`; software cores use `cpu`; memory/cache behavior
uses `memory`.

### `crop`

Use for overscan and cropping controls that change which image edges are
included or removed.

Do not use it for resolution changes (`box-margin`), aspect/widescreen behavior
(`aspect-ratio`), or fullscreen window presentation (`maximize`).

### `dashboard`

Use for framerates, emulation speed, processor clock speeds and explicit
overclock/underclock rate scaling. Lilt's Show FPS setting also uses it.
Examples include CPU overclock percentages, LRPS2 EE Cycle Rate and PAL60 mode.

Frame skipping, duplication and pacing use `keyframes`; processor execution
mechanics and EE Cycle Skipping use `cpu-2`. Time of day uses `clock`.

### `database`

Use for Lilt's application-data location: the collection of frontend-owned data
rather than a particular game's save or a general directory.

Saves use `device-floppy`, generic directories use `folder`, and global
configuration navigation uses `settings`. Do not choose this icon merely
because some emulated feature stores data.

### `device-desktop`

Use for Lilt-side display/output settings and the Display page, including output
monitor selection.

Simulated CRT/LCD characteristics use `device-tv`; rendering algorithms use
`brush` or `box`. Prefer the explicit icons for Fullscreen (`maximize`),
Smooth pixel scaling (`resize`), aspect ratio (`aspect-ratio`) and cropping
(`crop`) over this broader display symbol.

### `device-floppy`

Use for save/persistent-storage features: save locations, memory cards, save
RAM cartridges, and emulated SD-card storage and synchronization.

Classify by purpose, not physical medium. A memory card used for game
persistence belongs here, while a shader or texture cache uses `memory` even
when saved to disk. Firmware uses `binary`; disc/drive behavior uses `disc`.

### `device-gamepad-2`

Use for controllers, controller modes and behavior, and generic RetroPad/input
mapping navigation. Examples include stick deadzones, controller
orientation and controller-disconnect policy. Wii remotes as controllers also
use this icon.

Individual RetroPad inputs use their custom `input-*` glyphs. Controller ports
use `controller-port`; multitaps use `arrows-split-2`; remote motion/IR behavior
uses `motion-control`. Console settings use `console`, not a controller icon.
Controller batteries use `battery-vertical`; rumble uses `rumble`.

### `device-tv`

Use for emulated display characteristics: CRT/phosphor and LCD effects,
scanlines, analog video filtering, progressive/interlaced output, deinterlacing
and display-style blur/copy filters.

This describes the simulated screen or video signal, not Lilt's output monitor
(`device-desktop`) or the scene renderer (`brush`/`box`). Literal color
selection and global tone calibration use `palette`; dithering uses `grain`.

### `disc`

Use for emulated discs, disk images and drives: disc switching, media insertion,
drive behavior and read-speed controls. This includes disc-based boot behavior,
Famicom Disk System operations and PC-98 drive controls.

A game-file entry in a browser uses `file`; a save location uses
`device-floppy`. A disc worker's thread configuration uses `cpu-2`, and an
explicit region-check setting uses `globe`.

### `file`

Use for recognized game/content files and controls specifically about their
format, loading interpretation or patch files. The Games location and game-file
browser entries use this icon.

Do not use Play or a controller icon just because the file contains a game.
Unknown files use `file-unknown`; per-game settings use `file-settings`;
firmware uses `binary`; folders use `folder`.

### `file-settings`

Use for settings scoped to a game, per-game profiles and applying or overriding
game-specific compatibility configuration.

Individual settings inside a per-game page keep their own subject icons; do not
replace all of them with this icon. Global settings navigation uses `settings`,
and the game file itself uses `file`.

### `file-text`

Use for logging, log verbosity, diagnostic text and categories chiefly devoted
to those controls.

Do not assign it to arbitrary text-valued settings, or to all developer options.
General technical/debug switches use `tool` when no more specific subject applies.

### `file-unknown`

Use for a file whose type or purpose is not recognized.

This is a file-browser fallback, not an unknown-setting icon. Recognized game
files use `file`; unclassified settings use `adjustments`; directories remain
`folder` even when their contents are unknown.

### `folder`

Use for directories, directory browsing/navigation and filesystem-access
features. The general Directories page uses this icon.

Prefer a location's explicit subject icon when available: Games uses `file`,
Cores uses `cpu`, Firmware uses `binary`, Saves uses `device-floppy`, and Lilt
Data uses `database`. Going to the parent directory uses `folder-up`; choosing
the current directory uses `folder-check`.

### `folder-check`

Use for **Select** in a directory picker: accepting the current directory as a
location.

Entering a directory uses `folder`; moving upward uses `folder-up`. A
dropdown's committed-choice indicator uses `check`, not this action icon.

### `folder-up`

Use for **Parent directory** in a file or directory browser.

It describes filesystem ancestry, not returning to the previous menu page.
Ordinary Back navigation uses the menu's navigation chevron; entering a child
directory uses `folder`.

### `globe`

Use for region and geographic-location settings, including console region
selection and region-check behavior.

Language selection uses `language`, even if a regional setting can influence a
language default. Internet connections, DNS and server addresses use `network`.

### `grain`

Use for dithering, dither patterns/quantization, de-dithering and dither-removal
filters. A True Color control that explicitly disables dithering also belongs
here, including the Dolphin and SwanStation controls.

Choosing a palette or calibrating overall color uses `palette`. Other 2D/3D
interpolation, smoothing and precision features use their rendering subject
(`brush`/`box`), not this icon merely because they affect image color.

### `hand-click`

Use for emulated touch/stylus input and its cursor/coordinate controls. DS Touch
Mode, touch-cursor visibility and pointer-coordinate display belong here even
when a mouse or joystick supplies the input.

An emulated mouse uses `mouse-2`; a light gun uses `light-gun`; remote motion/IR
uses `motion-control`.

### `keyboard`

Use for keyboard devices, keyboard input modes and keyboard-to-RetroPad mapping
navigation.

An individual RetroPad source or destination uses its custom input glyph, even
when a keyboard key drives it. Ordinary keyboard-key names in a destination
list remain text.

### `keyframes`

Use for frame sequencing and scheduling: skipping, duplication, run-ahead,
frame counts, pacing, queued/deferred frames and presentation timing.

Do not use it for arbitrary concurrency. Worker threads, processor
synchronization and processor-cycle accounting use `cpu-2`; explicit
framerates/clock rates use `dashboard`.

### `language`

Use for language selection and controls specifically enabling language choices,
including firmware language and game-language unlocks.

Geographic/console region uses `globe`. A language value is not a generic text
or diagnostic setting (`file-text`).

### `light-gun`

Use for light guns and their emulated behavior: GunCon coordinate scaling,
light-gun crosshairs and related targeting controls.

Do not replace it with the generic controller icon. Touchscreen pointing uses
`hand-click`; emulated mouse pointing uses `mouse-2`; motion-controlled remote
pointing uses `motion-control`. Choose by emulated device, not by the physical
input source or the presence of a cursor.

### `link`

Use for a **Default / inherit** choice: taking a value from the parent/global
configuration instead of storing an explicit local override.

It does not mean networking (`network`), Bluetooth (`bluetooth`) or the
currently selected choice (`check`). An explicitly disabled input is Unmapped 
(`zero-config`), not inherited.

### `maximize`

Use for **Fullscreen**, describing the host window's presentation.

Internal/output resolution uses `box-margin`; image aspect uses
`aspect-ratio`; pixel-filtering style uses `resize`. Do not treat fullscreen as
an emulated-screen effect (`device-tv`).

### `memory`

Use for RAM, VRAM, memory mapping/access, cache configuration and shader/texture
caches. Cache purpose takes precedence over storage location: persistent caches
still use this icon.

Save RAM, memory cards and other game/save persistence use `device-floppy`.
Firmware uses `binary`; Lilt's application-data location uses `database`.

### `microphone`

Use for microphone devices, input source/activation, muting and microphone-state
display, including emulated GameCube microphones, WiiSpeak and DS microphone
input.

General sound output, mixing and synthesis use `volume`. A microphone-related
hotkey still identifies a microphone action, rather than generic controller
configuration.

### `motion-control`

Use for motion/gesture controls and motion-remote pointing behavior, including
Wii remote IR, swing, sensor-bar positioning and associated calibration.
Lilt's DS Motion-control pointing switch and per-axis Gyro sensitivity use this
icon: they configure the motion-to-pointer adapter, not the core's emulated
touch/stylus device.

The remote as a controller, its device choice and its orientation use
`device-gamepad-2`. Touch/stylus input uses `hand-click`; emulated mouse input
uses `mouse-2`. DSU addresses and server configuration use `network`.

### `mouse-2`

Use for emulated mouse input and cursor behavior, mouse emulation/mapping, and
mouse-driven paddle sensitivity. An emulated mouse driven by touch still uses
this icon.

DS touch/stylus controls use `hand-click`, even when driven by a physical mouse.
Light guns use `light-gun`; motion/IR pointing uses `motion-control`.

### `network`

Use for networking, interfaces, MAC/IP configuration, DNS, server addresses and
ports. Remote-controller transport configuration such as DSU belongs here.

A network port number is not a hardware connector (`controller-port`).
Region/location uses `globe`; Bluetooth-specific transport uses `bluetooth`; the
motion input carried over a network uses `motion-control`.

### `palette`

Use when the user chooses a color or color set, or calibrates overall
color/tone. Examples include console palette sources, firmware favorite color,
and luminance, saturation and gamma calibration.

An algorithm touching RGB values is not enough. Dithering and dither-removal
controls use `grain`. Chroma/gradient smoothing and opacity-only compositing use
`brush`; perspective-correct vertex-color interpolation, 3D precision formats
and HDR output use `box`. Emulated screen characteristics use `device-tv`.

### `player-play`

Use **only for Start game and Resume**. These actions respectively enter the
game-loading flow and return to gameplay.

Do not use it for a game-file entry, a controller's Start button, or another
action merely associated with games. Those use `file`, `input-start` or the
action's own subject icon.

### `player-stop`

Use **only for Stop game**, ending the current emulation session.

Quitting Lilt uses `power`; resetting the loaded game uses `reload`. Do not
use it for an Off setting or for an individual controller input.

### `power`

Use **only for Quit**, exiting Lilt.

Stopping a game uses `player-stop`, and resetting it uses `reload`. Console
power-state options and generic enable/disable settings do not acquire this
exclusive application action icon.

### `reload`

Use for **Reset game**, restarting the loaded game through the core's reset
operation.

Reset is distinct from ending the session (`player-stop`), quitting Lilt
(`power`), resuming (`player-play`) and inheriting a setting (`link`).

### `resize`

Use for Lilt's **Smooth pixel scaling** choice: smooth versus nearest-neighbor
pixel filtering during presentation.

Explicit internal/output resolution, downsampling and output-resampling
controls use `box-margin`. Fullscreen uses `maximize`; image proportions use
`aspect-ratio`. The fact that several of these affect a resized image does not
make them the same operation.

### `rumble`

Use for controller vibration: the global Enable rumble switch, core rumble
enablement, vibration strength and vibration bias.

Ordinary controllers and disconnect behavior keep `device-gamepad-2`.
Do not use it for motion sensors or pointing, which use `motion-control`.

### `settings`

Use for global/frontend settings navigation and general frontend configuration.
It identifies configuration scope rather than a particular emulation device.

Console-specific settings navigation uses `console`; per-game profile navigation
uses `file-settings`; unknown individual settings use `adjustments`.
Individual settings on the page retain their more specific subject icons.

### `sparkles-2`

Use for broad enhancement categories and general/master enhancement switches
whose scope spans multiple concrete subjects, such as assorted enhancements or
enabling mods.

Do not use it for every enhancement. Resolution enhancements use `box-margin`,
3D-rendering features use `box`, 2D features use `brush`, and caches use
`memory`. General technical/manual-fix controls use `tool` instead.

### `tool`

Use for broad advanced/technical categories and general debugging, hotfix or
master-manual-fix switches. Examples include  LRPS2's hardware-hacks master
switch.

A concrete technical option still uses its subject: processor behavior uses
`cpu-2`, memory uses `memory`, and rendering uses `brush`/`box`. General
enhancement scope uses `sparkles-2`; log output/verbosity uses `file-text`.

### `volume`

Use for audio output, sound hardware, mixing, synthesis, interpolation, sample
rate and sound-quality controls. Audio/DSP categories use this icon when their
subject is sound.

Microphone input uses `microphone`. DSP execution engines, JIT/HLE and worker
synchronization use `cpu-2`; a DSP memory/cache control uses `memory`.

### `wand`

Use for dedicated Cheats settings: enabling or disabling cheats, cheat-code
entry, cheat import/export and cheat-system management.

Generic game hacks, patches and advanced enhancement switches use `tool` or
their concrete subject.

### `zero-config`

Use for **Unmapped**: an input explicitly has no destination.

This is not Off for an arbitrary setting, an unknown setting (`adjustments`), or
a request to inherit another mapping (`link`). Do not use it for an empty player
slot; player-slot state is separate from mapping semantics.

## Individual RetroPad input icons

Use these glyphs wherever a row or destination identifies a particular logical
RetroPad input. They describe positions and inputs, not console-brand button
names or the gameplay action currently bound to them. Generic controller and
RetroPad-page navigation uses `device-gamepad-2`.

Face glyphs use a diamond of four circles; the relevant position is filled.
D-pad glyphs use a cross with the relevant arm filled. Shoulder/trigger artwork
uses a rear-view arrangement; preserve its left/right identities rather than
mirroring it. Stick-direction glyphs show a displaced cap; stick-click glyphs
use a hollow center with press marks.

### `input-north`

Identifies the **upper face button**. Use for the North mapping row or a North
destination. It is not D-pad Up (`input-up`) or left/right stick up
(`input-l_up`/`input-r_up`).

### `input-south`

Identifies the **lower face button**. Use for the South mapping row or a South
destination, regardless of its bound gameplay action. It is not D-pad Down
(`input-down`) or a general menu-confirmation icon.

### `input-east`

Identifies the **right face button**. Use for the East mapping row or an East
destination. It is not D-pad Right (`input-right`) or an analog-stick direction.

### `input-west`

Identifies the **left face button**. Use for the West mapping row or a West
destination. It is not D-pad Left (`input-left`) or an analog-stick direction.

### `input-up`

Identifies **D-pad Up** in mapping rows and destinations. Do not substitute an
analog-stick-up glyph or the menu's navigation chevron.

### `input-down`

Identifies **D-pad Down** in mapping rows and destinations. It is not
`input-l_down`/`input-r_down` or a dropdown-opening indicator.

### `input-left`

Identifies **D-pad Left** in mapping rows and destinations. It does not mean
Back navigation, the west face button, or a stick's leftward movement.

### `input-right`

Identifies **D-pad Right** in mapping rows and destinations. It does not mean
forward navigation, the east face button, or a stick's rightward movement.

### `input-select`

Identifies the RetroPad **Select button**, represented by the left of the two
central capsules. Use in mapping rows/destinations, not for a selected-choice
indicator (`check`), choosing a directory (`folder-check`), or identifying the
Start button (`input-start`).

### `input-start`

Identifies the RetroPad **Start button**, represented by the right central
capsule. Use in mapping rows/destinations. Starting or resuming a game uses
`player-play`; the Select button uses `input-select`.

### `input-l`

Identifies the **left shoulder button (L/L1)** in mappings. Keep it distinct
from the left trigger (`input-l2`), right shoulder (`input-r`) and left-stick
click (`input-l_thumb`).

### `input-r`

Identifies the **right shoulder button (R/R1)** in mappings. Keep it distinct
from the right trigger (`input-r2`), left shoulder (`input-l`) and right-stick
click (`input-r_thumb`).

### `input-l2`

Identifies the **left trigger (L2)** in mappings, including its analog strength
when supported. It is not the left shoulder button (`input-l`) or a left-stick
direction.

### `input-r2`

Identifies the **right trigger (R2)** in mappings, including its analog strength
when supported. It is not the right shoulder button (`input-r`) or a right-stick
direction.

### `input-l_thumb`

Identifies the **left-stick click (L3)** in mappings. The hollow center and press
marks mean pressing the stick, not moving it; directional movement uses one of
the `input-l_*` direction glyphs.

### `input-r_thumb`

Identifies the **right-stick click (R3)** in mappings. It is not the left-stick
click (`input-l_thumb`) or movement in one of the right stick's four directions.

### `input-l_up`

Identifies **left-stick up** in mappings. Use for the directional input/strength,
not the left-stick click, D-pad Up (`input-up`) or right-stick up (`input-r_up`).

### `input-l_down`

Identifies **left-stick down** in mappings. It is not D-pad Down, the south face
button, left-stick click, or right-stick down (`input-r_down`).

### `input-l_left`

Identifies **left-stick left** in mappings. It is not D-pad Left, the west face
button, left-stick click, or right-stick left (`input-r_left`).

### `input-l_right`

Identifies **left-stick right** in mappings. It is not D-pad Right, the east face
button, left-stick click, or right-stick right (`input-r_right`).

### `input-r_up`

Identifies **right-stick up** in mappings. It is not D-pad Up, the north face
button, right-stick click, or left-stick up (`input-l_up`).

### `input-r_down`

Identifies **right-stick down** in mappings. It is not D-pad Down, the south face
button, right-stick click, or left-stick down (`input-l_down`).

### `input-r_left`

Identifies **right-stick left** in mappings. It is not D-pad Left, the west face
button, right-stick click, or left-stick left (`input-l_left`).

### `input-r_right`

Identifies **right-stick right** in mappings. It is not D-pad Right, the east face
button, right-stick click, or left-stick right (`input-l_right`).
