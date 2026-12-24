# Approved Lilt menu icons

See the [menu icon guide](../../docs/ICON_GUIDE.md) for icon meanings, usage and
semantic boundaries.

`manifest.json` contains the exact frontend, core/category and 617 core-option
assignments, asset hashes, the pinned Tabler revision and category-uniqueness
policy. Assignments follow the icon guide.

`upstream-sources.json` records provenance for every asset:

- Upstream Tabler icons retain pinned URLs and hashes, including `box` (reused
  for 3D rendering) and `wand` (used for Cheats settings).
- `rumble`, `console`, `controller-port`, `light-gun`, `motion-control` and
  all 24 `input-*.svg` files were AI-generated at the project owner's request
  and share the same provenance under GPL-3.0-or-later. `rumble` intentionally
  mirrors the vibration lines of Tabler's `device-mobile-vibration`, whose
  pinned source is recorded as `derived_from`.

Bundled upstream Tabler SVGs are sanitized equivalents. The 24 `input-*.svg`
files retain the approved custom RetroPad geometry, including rear-view
transforms and stroke widths. Tabler artwork is MIT-licensed; see
`LICENSE-Tabler.txt`.
