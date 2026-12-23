# Lilt visual language

Specification, 2026-12-22, incorporating the project head's rules and subsequent
clarifications. These rules supersede conflicting choices in earlier icon
proposals. Remaining unassigned concepts are explicitly identified; suggestions
are not approvals.

The project head approved review 07 for live integration. Lilt now embeds that
review's menu/category/option and custom RetroPad vectors; earlier mockups remain
unchanged. Unknown native IDs retain the neutral fallback rather than a guessed
association. The human-owned `things to do` and `specifications` files are not
edited by this document.

## 1. Icon vocabulary

Use **Tabler** for the general icon vocabulary. Use stable asset names in code
and documentation, not approximate synonyms or matching against translated labels.
The reviewed asset snapshot is Tabler commit
`6fb72a4b8e5a3d88b3451520459c97d5e1649379`.

The live artwork and provenance are bundled in
[`assets/menu-icons`](../assets/menu-icons/README.md); no runtime CDN or icon-font
dependency is required.

An explicit action/setting assignment takes precedence over a broad semantic
category. For example, Fullscreen uses `maximize`, not the generic display icon.
Exclusive-use restrictions and the per-menu uniqueness rule still apply.

## 2. Per-menu uniqueness

Within a non-exempt menu/list, the same **primary leading semantic row icon**
must not appear more than once.

- When uniqueness applies, check each dropdown list separately from its parent
  menu. Apply the exemptions below before checking for repeats.
- Inline/status indicators, player-color badges and navigation/dropdown
  chevrons do not count toward this rule.
- File/directory browsers **and the core-selection list** are exempt. Repeated
  `file`, `folder`, `file-unknown` and `cpu` icons are therefore allowed there.
- Core-provided settings are exempt. If a console-settings page contains
  core-provided settings, **the entire page is exempt**, including its Lilt-owned
  controls. The exception is not limited to individual native rows.
- **Category-set exception to that exemption:** Mesen, PicoDrive, SwanStation,
  melonDS DS and LRPS2 must each use a different icon for every category in their
  category set. Check the complete declared/registered set, not just currently
  visible categories. Repeated icons on their individual option pages are still
  allowed. This does not require a category icon to differ from a frontend-owned
  row alongside it.
- Dolphin's complete category set must also be distinct, with one narrowly
  defined exception: **System Configuration - Gamecube** and **System
  Configuration - Wii** may share `box` with each other. No other Dolphin
  category may repeat an icon, including by sharing that `box`. Check all 13
  registered categories, including the currently empty Graphics Hardware
  category, not just the categories currently visible in the menu.
- A frontend-only settings page does not become exempt merely because a game
  is loaded or it is under Per-game settings.

An exemption permits repetition; it does not override the semantic assignments
or exclusive-use restrictions.

Do not satisfy uniqueness by selecting arbitrary, semantically unrelated icons.
Do not silently discard an exclusive-use restriction. Resolve any remaining
collision through a meaningful, approved distinction.

## 3. Explicit menu assignments

| Menu action or setting | Icon |
|---|---|
| Start game | `player-play` |
| Resume | `player-play` |
| Reset game | `reload` |
| Stop game | `stop` — Tabler asset: `player-stop` |
| Quit | `power` |
| Smooth pixel scaling | `resize` |
| Fullscreen | `maximize` |
| Show FPS | `dashboard` |
| Unmapped | `zero-config` |
| `<Parent directory>` | `folder-up` |
| `<Select>` in a directory picker | `folder-check` |
| Default / inheritance | `link` |

Tabler's reviewed snapshot has no asset literally named `stop`. It has
`player-stop`, the square stop glyph already used in the proposal. This document
records “stop” as the semantic name and `player-stop` as the technical asset name,
not as permission to use it elsewhere.

### Exclusive icons

- Only **Start game** and **Resume** may use `player-play`.
- Only **Stop game** may use the stop glyph (`player-stop`).
- Only **Quit** may use `power`.

“Only” restricts use even when another row is broadly related to games,
playback, shutdown or power. Start game and Resume belong to different main-menu
states; this does not authorize duplicate Play icons in a single menu.

## 4. Semantic families

These are the project head's assignments, not inferred descriptions of the old
prototype.

| Concept | Icon |
|---|---|
| Controllers, including Wii-motes | `device-gamepad-2` |
| Ports and expansion slots, including controller/PlayStation ports, DS Slot-2 and the N64 Expansion Pak port | `usb` |
| Generic RetroPad navigation/pages | `device-gamepad-2` |
| Individual RetroPad inputs | Approved custom input glyphs, see section 5 |
| Motion controls | `hand-move` |
| Touch/stylus controls and their cursor controls, identified by emulated device | `hand-click` |
| Keyboards | `keyboard` |
| Emulated mouse input/cursor controls, including mouse emulation driven by touch | `mouse-2` |
| Light guns, including GunCon/light-gun coordinates and crosshair controls | `bow` |
| ROMs and game files | `file`, or a suitable file-family variant when needed |
| Game-specific settings | `file-settings` |
| Unknown files | `file-unknown` |
| Cores | `cpu` |
| Consoles, as distinct from cores; console-settings entries | `box` |
| CPUs/processors, execution behavior, worker threads and processor synchronization | `cpu-2` |
| RAM, memory and cache, including persistent/on-disk caches | `memory` |
| 2D console rendering, sprites and SNES Mode 7 | `brush` |
| 3D rendering, including PlayStation's not-quite-3D renderer, but not Mode 7 | `gizmo` |
| Resolution changes above or below native, downsampling and output resampling | `box-margin` |
| Lilt-side display, video and screens | `device-desktop` |
| Screen emulation: scanlines, phosphor coating, LCDs, etc. | `device-tv` |
| Multitaps | `arrows-split-2` |
| Firmware files, including BIOS files | `binary` |
| Saves | `device-floppy` |
| Audio | `volume` |
| Microphones | `microphone` |
| Literal color/palette selection and global tonal/color calibration | `palette` |
| Dithering, de-dithering and controls explicitly disabling dithering | `grain` |
| Aspect ratios and widescreen, including widescreen patches/modes | `aspect-ratio` |
| Cropping | `crop` |
| Discs | `disc` |
| Directories | `folder` |
| Framerates and clock speeds | `dashboard` |
| Frame sequencing and scheduling | `keyframes` |
| Time of day / clocks / alarms, excluding frequencies and frame scheduling | `clock` |
| Small non-frame durations: key-repeat delay/interval, short timeouts | `stopwatch` |
| Date | `calendar` |
| Language | `language` |
| Region and location | `globe` |
| Internet, DNS and servers | `network` |
| Bluetooth | `bluetooth` |
| Logging and diagnostic text | `file-text` |
| Global settings | `settings` |
| Lilt application data | `database` |
| Enhancement categories and general/vague enhancement switches only | `sparkles-2` |
| Advanced/technical categories and general/vague technical switches only | `tool` |
| Unknown settings | `adjustments` |

Important distinctions:

- A core is not a CPU: use `cpu` for the former, `cpu-2` for processors.
- A console is not its core or its controller: `box` identifies the console,
  `cpu` the core, `device-gamepad-2` the controller, and `usb` its port.
- `usb` is a semantic port/expansion-slot symbol, not a claim that the emulated
  connector physically uses USB. This includes DS Slot-2, the N64 Expansion Pak
  port and the corresponding enable/disable setting.
- 2D console rendering and Mode 7 use `brush`; 3D rendering uses `gizmo`,
  including PlayStation's renderer. Do not infer that Mode 7 is 3D because it
  can create a perspective effect. Explicitly 2D sprite/rectangle/compositing
  options can retain `brush` inside an otherwise 3D-capable core.
- Emulated screen characteristics/effects use `device-tv`; Lilt's own
  display/output uses `device-desktop`.
- `box-margin` identifies resolution/scaling controls in either direction:
  greater-than-native, less-than-native, downsampling and output resampling.
  Examples include `swanstation_GPU_ResolutionScale`, `bsnes_mode7_scale`,
  `swanstation_GPU_DownsampleMode` and ParaLLEl-RDP downsampling. A control can
  offer native/off choices too; its glyph describes the feature, not the
  currently selected multiplier. Lilt's explicitly assigned Smooth pixel
  scaling still uses `resize`; aspect controls and cropping retain their
  explicitly assigned symbols.
- Anti-aliasing and supersampling are classified by rendering subject, not by
  whether their implementation changes sample counts: 3D uses `gizmo`, Mode 7/2D
  uses `brush`. Thus `bsnes_mode7_supersample` uses `brush`, while the separate
  `bsnes_mode7_scale` uses `box-margin`. This is an explicit disambiguation:
  dedicated resolution/scaling/downsampling controls still use `box-margin`.
- Specific subjects still take precedence: RAM/cache controls use `memory`,
  literal color choices/calibration use `palette`, and widescreen/aspect changes
  use `aspect-ratio`, even within a 3D-rendering category. Save-memory cards remain
  `device-floppy`, firmware remains `binary`, and the N64 Expansion Pak port
  remains `usb`.
- Widescreen includes the related Mode 7 layer/sprite widening, window stretch
  and boundary-marker controls, not just a numeric ratio field. The literal
  background-color control still uses `palette`; marker opacity is a
  2D-compositing control (`brush`), not a palette choice.
- `sparkles-2` and `tool` must not substitute for a concrete option's subject.
  Use the specific 2D/3D, resolution, memory or other subject symbol—even when
  the option is an enhancement or hack.
  Broad enhancement/technical categories may retain `sparkles-2`/`tool`.
  A general enable-mods, assorted-enhancements or master-manual-fixes switch may
  retain a broad icon, with its scope recorded explicitly in the catalogue.
- Time and date are not frequencies: use `clock` and `calendar`, respectively.
  Processor clock speeds and framerates remain `dashboard`.
- Frame skipping, duplication, run-ahead, pacing and presentation timing use
  `keyframes`; they are not wall-clock time. Worker-thread setup and processor
  execution synchronization use `cpu-2`, not `keyframes`, even for a rendering
  worker or CPU-accessed framebuffer. The earlier proposed `timeline` is
  superseded, not approved.
- `stopwatch` refines ordinary time for small non-frame durations such as
  `np2kai_keyrepeat_delay`, repeat intervals and cursor timeouts. Calendar dates
  and clock/alarm time-of-day stay `calendar`/`clock`. Frame counts, run-ahead,
  frame scheduling and processor frequencies must not be relabelled as
  non-frame stopwatch durations.
- `bow` is the approved substitute for light guns. Do not replace light-gun
  settings with a generic controller icon merely because a light gun is an
  input device.
- `globe` supersedes the earlier proposed `world`; `sparkles-2` supersedes the
  earlier proposed `sparkles`. These are exact Tabler asset names.
- A display/output setting is not screen emulation: distinguish
  `device-desktop` from `device-tv`.
- Unknown files and unknown settings have different fallbacks.
- Game files do not use Play or a controller glyph merely because they are games.
- `arrows-split-2` describes the multitap; it does not rename or rearrange
  controller slots.

### Palette boundary — approved narrow definition

Use `palette` when the user is **choosing colors/a color set** or **calibrating
overall color/tone**. Do not use it simply because an algorithm manipulates RGB
values or includes “palette,” “color” or “gamma” in its label.

Included:

- `melonds_firmware_favorite_color`, `stella_palette`, `mesen_palette` and
  `bsnes_video_gamma`, as explicitly required.
- bsnes luminance and saturation, NP2kai Real Palettes, PicoDrive's SMS/TMS
  palette source, and the literal widescreen background color/fill choice.

Excluded:

- Dithering, dither quantization and dither-removal filters → `grain`.
  SwanStation/Dolphin True Color declarations explicitly disable dithering, so
  those toggles also use `grain`, not `palette`.
- `swanstation_GPU_ChromaSmoothing24Bit` → `brush`: 2D color-transition
  interpolation, commonly for FMVs.
- `bsnes_mode7_bgGrad` → `brush`: a radius for averaging neighboring gradient
  lines, not a chosen color.
- Perspective-correct vertex-color interpolation → `gizmo`.
- Opacity-only controls, HDR/precision format switches and palette/CLUT
  conversion/drawing implementation details are not palette choices. Use their
  2D/3D-rendering subject. Thus marker alpha uses `brush`; texture alpha-channel
  format and HDR output use `gizmo`.

This boundary was selected by the project head as **Keep palette narrow**.
The catalogue records each retained and excluded assignment with a reason.

### Motion and touch

[`hand-move`](https://tabler.io/icons/icon/hand-move) is the selected symbol for
motion/gesture controls generally. `hand-click` identifies touch controls.
Wii-motes as controllers still use `device-gamepad-2`.

Pointing controls follow the **emulated device**, not whichever physical source
currently drives it. DS Touch Mode, cursor visibility and pointer-coordinate
controls use `hand-click` even when driven by a mouse or joystick. NP2kai mouse
emulation uses `mouse-2` even when driven by a touchpanel. A cursor timeout still
uses `stopwatch`: its specific subject is duration, not device identity.

`rotate-3d` and `arrows-move` were considered but were **not** selected as a
separate gyro/translation vocabulary. Do not introduce that split without a new
decision. Do not substitute a phone or branded controller symbol merely to
suggest movement. The reviewed snapshot has no icon named `gyroscope`.

### Dolphin category disambiguation — approved

Use these stable category-ID assignments rather than inferring meanings from
translated category titles:

| Dolphin category ID | Meaning / label | Icon |
|---|---|---|
| `core` | Core: general emulator configuration | `cpu` |
| `audio` | Audio / DSP | `volume` |
| `interface` | Interface: predominantly logging, plus OSD/debug controls | `file-text` |
| `sysconf_gc` | System Configuration - Gamecube | `box` |
| `sysconf` | System Configuration - Wii | `box` |
| `graphics_hardware` | Graphics Hardware / processor configuration | `cpu-2` |
| `graphics_settings` | Graphics Settings / 3D rendering | `gizmo` |
| `graphics_enhancements` | Graphics Enhancements | `sparkles-2` |
| `graphics_hacks` | Graphics Hacks | `tool` |
| `graphics_gamespecific` | Graphics Game Specific | `file-settings` |
| `wiimote` | Wiimote IR / Gyro / Swing | `hand-move` |
| `retroarch_core` | RetroArch Core: frontend-integration controls | `adjustments` |
| `wiimote_dsu` | Wiimote DSU networking | `network` |

Graphics Hardware currently has no registered options; assigning its icon does
not imply it is currently displayed. The two System Configuration entries are
the **only** approved shared-icon pair. This category-specific decision does not
make every core category titled “Interface” or “Core” inherit Dolphin's meaning.

### Other gray areas resolved by the project head — review 07

- **Threading versus rendering:** execution-worker configuration and CPU/GPU
  synchronization use `cpu-2`, including rendering threads, disc-read threads
  and render-worker synchronization. `keyframes` is for frame order, pacing and
  presentation, not arbitrary concurrency.
- **BIOS versus boot policy:** firmware context wins for BIOS-specific skip,
  patch and fast-boot controls. Dolphin Skip GameCube BIOS, SwanStation Fast
  Boot and LRPS2 Fast Boot retain `binary`. A broader console boot-mode choice,
  such as melonDS Direct versus Native, retains `box`; do not unify them by the
  word “boot” alone.
- **Cache versus save persistence:** cache purpose wins over storage location.
  GLideN64 Cache GPU Shaders and Cache Textures use `memory` despite persisting
  to disk. `device-floppy` is for game/save persistence, not every file written
  by a core.
- **Cycle stealing versus clock rate:** LRPS2 EE Cycle Skipping remains `cpu-2`;
  its percentage-based EE Cycle Rate remains `dashboard`. Source inspection
  showed that cycle skipping advances virtual CPU-cycle accounting according
  to vector-unit work, separately from cycle-rate scaling. It is not frame
  skipping. This decision was confirmed after that implementation explanation,
  not inferred solely from the “Underclock” option labels.

## 5. Custom RetroPad input glyphs

The preceding review approved the following original family:

- Face buttons: four circles in a diamond, with the relevant circle filled.
- D-pad: a cross with the relevant arm filled and a divider closing it off from
  the open center.
- Select / Start: tall 6 × 16 capsules, separated by an 8-unit gap; Select left,
  Start right.
- Shoulders / triggers: vertically flipped rear-view arrangement, without
  swapping left and right.
- Stick directions: design **C**, a displaced filled cap inside a gate, with
  vector L/R marks.
- Stick clicks: C's gate with **B's hollow center ring** and the press marks;
  no filled center dot or direction arrow.

**Confirmed scope:** `device-gamepad-2` applies to generic controller/RetroPad
navigation. It does not replace the 24 individual glyphs. Use the custom glyphs
where a row or destination identifies an individual RetroPad input.

## 6. Battery labels

Replace the preceding custom battery/bolt proposal with the requested Tabler
vertical battery family:

| Reported battery state | Icon | Color |
|---|---|---|
| 0% through 19% | `battery-vertical-1` | Red |
| 20% through 39% | `battery-vertical-2` | Yellow |
| 40% through 69% | `battery-vertical-3` | Blue |
| 70% through 100% | `battery-vertical-4` | Blue |
| Charging, with or without a valid percentage | `battery-vertical-charging` | White |

Low battery for this icon rule is **strictly below 20%**.
`battery-vertical-1` is reserved for that band and must never appear at 20% or
above. The selected level transitions are **20%, 40% and 70%**, not 80%.

### Color and reporting behavior retained

The existing approved color boundaries are:

- Red below **20%**.
- Yellow from **20% through 39%**.
- Blue from **40% through 100%**.
- Charging remains white.

These colors apply to the battery glyph. Percentage text retains its normal
readable styling.

Retain a valid reported percentage beside the icon. Charging with no valid
percentage still shows the charging icon. Unknown/error states, no-battery
controllers and empty slots retain the simple em dash rather than an invented
percentage. A fully charged controller with a valid 100% report uses the
highest-band icon, not the charging icon.

Use **Tabler Outline** versions of all five assets, retaining their native
colored strokes. Do not use the Filled variants or add the preceding custom
black rim. “No outlines needed” means no additional black outline; it does not
remove the strokes that define the native Outline artwork.

The existing low-battery **notification** includes 20% (`<=20`), while the
existing red **status color** is strictly below 20%. A visual-language revision
does not silently alter the warning threshold, hysteresis, deduplication or
controller assignment behavior.

### Boundary examples

- 19%: red `battery-vertical-1`.
- 20%: yellow `battery-vertical-2`; the existing warning may still trigger.
- 39%: yellow `battery-vertical-2`; 40%: blue `battery-vertical-3`.
- 69%: blue `battery-vertical-3`; 70%: blue `battery-vertical-4`.
- 100%, fully charged: blue `battery-vertical-4`.
- Charging at any reported percentage: white `battery-vertical-charging`.

## 7. Existing visual cues and layout

The existing Lato font, menu palette, explicit Back rows, navigation/dropdown
chevrons, player-color badges and non-modal errors are not withdrawn by this
specification.

Earlier mockups propose 20-logical-pixel row icons in a fixed 24-pixel column,
muted at rest and teal when focused. Those dimensions are implementation/design
proposals, not newly supplied requirements in this specification. Keep labels
readable and avoid stretching icon geometry in narrow or high-DPI layouts.

Player badges identify slots, not settings semantics. Battery glyphs identify
status. Both are excluded from the leading-row-icon uniqueness count, so multiple
controllers may legitimately show the same battery level icon.

## 8. Approval status and catalogue review

The project head has now assigned Global settings → `settings`,
`[Console] settings` → `box`, and Lilt application data → `database`. These are
no longer open proposals. The additional associations in section 4 are approved
vocabulary too. Concepts still absent from this specification must remain
explicit proposals or use the appropriate unknown-setting fallback; an existing
mockup does not approve an unrelated new meaning.

In particular, do not reuse `device-gamepad-2` for both Controllers and
`[Console] settings` on the main menu just because the latter belongs to an
  emulated console; that would conflict with per-menu uniqueness.

When reporting icon frequency, count **distinct catalogue assignments**, not
repeated appearances of the same setting in multiple screenshots. Report
single-use icons with their exact assignment and distinguish custom input glyphs
from general Tabler symbols. A separate native-options-only count is useful
because browser actions, frontend controls, categories and battery statuses are
not core options. A one-use icon is informational, not a reason to remove it or
reuse it for unrelated meanings.

### Review-05 approvals and rejection

- RAM/memory/cache now uses the approved `memory`, not the earlier proposed
  `device-sd-card`.
- `file-text` for logging and `bluetooth` for Bluetooth are now approved.
- Frame sequencing/scheduling uses the approved `keyframes`, not `timeline`.
- `box-margin`, `gizmo` and the explicit widescreen scope of `aspect-ratio` are
  approved as described above.
- **`badge-vr` is rejected.** Do not use or bundle it in the current review.
  No replacement VR-specific association has been approved. VR Mode therefore
  retains the neutral `adjustments` fallback; it must not silently acquire a
  different headset, 3D or motion icon merely because those are related concepts.

Review 06 broadens `box-margin` to both resolution directions and downsampling,
adds `grain`, and adopts the approved narrow Palette definition above. These
refinements supersede the broader color assignments in earlier reviews.

Review 07 adds Dolphin's category constraint and the project-head-approved
disambiguations above. In particular, supersampling now follows its rendering
subject rather than the earlier blanket resolution interpretation.