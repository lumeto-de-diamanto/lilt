#!/usr/bin/env python3
"""Check guide coverage, embedded mappings, asset integrity and semantic boundaries."""
import hashlib
import json
import math
from pathlib import Path
import re
import xml.etree.ElementTree as ET


def main():
    root = Path(__file__).resolve().parents[1]
    assets = root / "assets/menu-icons"
    manifest = json.loads((assets / "manifest.json").read_text())
    header = (root / "src/menu_icon_data.hpp").read_text()
    guide = (root / "docs/ICON_GUIDE.md").read_text()

    def array(kind, name):
        found = re.search(rf"inline constexpr {kind} {name}\[\] = \{{\n(.*?)\n\}};", header, re.S)
        assert found, name
        return found.group(1)

    def runtime_name(name):
        return "input:" + name[6:] if name.startswith("input-") else name

    headings = re.findall(r"^### `([^`]+)`$", guide, re.M)
    assert len(headings) == len(set(headings)), "Duplicate icon guide entries"
    documented = {runtime_name(name) for name in headings}
    statuses = {f"battery-vertical-{level}" for level in range(1, 5)} | {"battery-vertical-charging"}
    glyph_rows = re.findall(r'\{"([^"]+)",(\d+),(\d+)\}', array("Glyph", "glyphs"))
    glyphs = {name: (int(first), int(count)) for name, first, count in glyph_rows}
    assert len(glyphs) == len(glyph_rows), "Duplicate embedded glyph"
    assert set(glyphs) == documented | statuses, "Artwork differs from the guide vocabulary"
    assert "stopwatch" not in glyphs

    asset_rows = manifest["assets"]
    assert len(asset_rows) == len({item["file"] for item in asset_rows})
    assert {item["file"] for item in asset_rows} == {p.name for p in assets.glob("*.svg")}
    assert {runtime_name(item["icon"]) for item in asset_rows} == set(glyphs)
    for item in asset_rows:
        path = assets / item["file"]
        assert hashlib.sha256(path.read_bytes()).hexdigest() == item["sha256"], item["file"]
        ET.parse(path)

    sources = json.loads((assets / "upstream-sources.json").read_text())
    assert len(sources) == len({item["name"] for item in sources}), "Duplicate provenance"
    assert {item["name"] for item in sources if item["name"] != "LICENSE"} == {
        item["icon"] for item in asset_rows
    }
    sources_by_name = {item["name"]: item for item in sources}
    assert sources_by_name["wand"]["sha256"] == (
        "e03ed04a7160a1db83ba1007868be4a9124b9ae9a8e283d0281c7ce6fd1a0348"
    )
    ai_generated = {
        "rumble", "console", "controller-port", "light-gun", "motion-control",
        *[item["icon"] for item in asset_rows if item["icon"].startswith("input:")],
    }
    assert len(ai_generated) == 29
    for item in sources:
        if item["name"] in ai_generated:
            assert item["origin"] == "ai-generated"
            assert item["license"] == "GPL-3.0-or-later"
            assert "url" not in item and "upstream_match" not in item
            if item["name"] == "rumble":
                assert [part["name"] for part in item["derived_from"]] == [
                    "device-mobile-vibration"
                ]
                for part in item["derived_from"]:
                    assert part["url"] == (
                        "https://raw.githubusercontent.com/tabler/tabler-icons/"
                        + manifest["tabler_commit"] + "/icons/outline/" + part["name"] + ".svg"
                    )
                    assert re.fullmatch(r"[0-9a-f]{64}", part["sha256"])
            else:
                assert "derived_from" not in item
            continue
        suffix = "LICENSE" if item["name"] == "LICENSE" else "icons/outline/" + item["name"] + ".svg"
        assert item["url"] == (
            "https://raw.githubusercontent.com/tabler/tabler-icons/"
            + manifest["tabler_commit"] + "/" + suffix
        )

    def embedded(name):
        rows = re.findall(r'\{"([^"]*)","([^"]+)","([^"]+)"\}', array("Mapping", name))
        result = {(core, key): icon for core, key, icon in rows}
        assert len(rows) == len(result), f"Duplicate {name} ID"
        return result

    for name in ("frontend", "options", "categories"):
        expected = {("", key): value for key, value in manifest[name].items()} if name == "frontend" else {
            (core, key): value for core, items in manifest[name].items() for key, value in items.items()
        }
        actual = embedded(name)
        assert actual == expected, f"Manifest/embedded {name} drift"
        assert set(actual.values()) <= documented, f"Undocumented or status icon in {name}"
        for exclusive in ("player-play", "player-stop", "power"):
            uses = {key for (core, key), icon in actual.items() if icon == exclusive}
            allowed = {"player-play": {"start", "resume"}, "player-stop": {"stop"}, "power": {"quit"}}
            assert uses == (allowed[exclusive] if name == "frontend" else set()), exclusive

    assert len(embedded("options")) == 617, "Missing native-option assignments"
    assert len(manifest["options"]["mgba_libretro"]) == 17, "Missing mGBA option assignments"
    assert set(manifest["categories"]["mgba_libretro"]) == {"system", "video", "audio", "input", "performance"}
    unique_cores = {"mesen_libretro", "picodrive_libretro", "swanstation_libretro",
                    "melondsds_libretro", "pcsx2_libretro"}
    assert set(manifest["category_unique_cores"]) == unique_cores
    assert "category_shared_groups" not in manifest, "Obsolete category policy"
    for core in unique_cores:
        icons = list(manifest["categories"][core].values())
        assert len(icons) == len(set(icons)), core

    # These cases protect meanings that cannot be established from asset names alone.
    cases = {
        ("melondsds_libretro", "melonds_cursor_timeout"): "hand-click",
        ("melondsds_libretro", "melonds_battery_update_interval"): "battery-vertical",
        ("melondsds_libretro", "melonds_ds_battery_ok_threshold"): "battery-vertical",
        ("mupen64plus_next_libretro", "mupen64plus-pak1"): "controller-port",
        ("melondsds_libretro", "melonds_slot2_device"): "controller-port",
        ("stella2023_libretro", "stella_lightgun_crosshair"): "light-gun",
        ("swanstation_libretro", "swanstation_Controller_ShowCrosshair"): "light-gun",
        ("dolphin_libretro", "dolphin_ir_mode"): "motion-control",
        ("dolphin_libretro", "dolphin_sensor_bar_position"): "motion-control",
        ("dolphin_libretro", "dolphin_cheats_enabled"): "wand",
        ("dolphin_libretro", "dolphin_cheats_import"): "wand",
        ("pcsx2_libretro", "pcsx2_enable_cheats"): "wand",
        ("bsnes_hd_beta_libretro", "bsnes_mode7_supersample"): "brush",
        ("bsnes_hd_beta_libretro", "bsnes_mode7_scale"): "box-margin",
        ("bsnes_hd_beta_libretro", "bsnes_video_gamma"): "palette",
        ("swanstation_libretro", "swanstation_GPU_TrueColor"): "grain",
        ("swanstation_libretro", "swanstation_GPU_ChromaSmoothing24Bit"): "brush",
        ("swanstation_libretro", "swanstation_GPU_PGXPColorCorrection"): "box",
        ("pcsx2_libretro", "pcsx2_ee_cycle_skip"): "cpu-2",
        ("pcsx2_libretro", "pcsx2_ee_cycle_rate"): "dashboard",
        ("pcsx2_libretro", "pcsx2_shared_memory_cards"): "device-floppy",
        ("pcsx2_libretro", "pcsx2_renderer"): "box",
        ("melondsds_libretro", "melonds_boot_mode"): "console",
        ("mgba_libretro", "mgba_gb_model"): "console",
        ("mgba_libretro", "mgba_skip_bios"): "binary",
        ("mgba_libretro", "mgba_color_correction"): "palette",
        ("mgba_libretro", "mgba_sgb_borders"): "device-tv",
        ("mgba_libretro", "mgba_interframe_blending"): "device-tv",
        ("mgba_libretro", "mgba_audio_low_pass_filter"): "volume",
        ("mgba_libretro", "mgba_force_gbp"): "rumble",
        ("mgba_libretro", "mgba_idle_optimization"): "cpu-2",
        ("mgba_libretro", "mgba_frameskip_threshold"): "keyframes",
        ("mgba_libretro", "mgba_solar_sensor_level"): "adjustments",
    }
    mappings = embedded("options")
    for key, icon in cases.items():
        assert mappings[key] == icon, key
    assert manifest["frontend"]["rumble"] == "rumble"
    assert manifest["frontend"]["ds_motion_pointer"] == "motion-control"
    for key in ("ds_gyro_sensitivity_x", "ds_gyro_sensitivity_y"):
        assert manifest["frontend"][key] == "motion-control"
    for (core, key), icon in mappings.items():
        if "rumble" in key.lower() or "vibrationbias" in key.lower():
            assert icon == "rumble", (core, key)

    # A featureless rounded rectangle and two vibration paths, with no
    # controller buttons or other internal features.
    points = [tuple(map(float, row)) for row in re.findall(r"\{([-\d.]+)f,([-\d.]+)f\}", array("Point", "points"))]
    contours = [tuple(map(float, row)) for row in re.findall(r"\{(\d+),(\d+),([-\d.]+)f\}", array("Contour", "contours"))]
    rumble = ET.parse(assets / "rumble.svg").getroot()
    rects = rumble.findall("{http://www.w3.org/2000/svg}rect")
    assert len(rects) == 1 and rects[0].attrib == {"x": "6", "y": "7", "width": "12", "height": "10", "rx": "2"}
    paths = rumble.findall("{http://www.w3.org/2000/svg}path")
    assert [path.get("d") for path in paths] == [
        "M3 6l-2 3l2 3l-2 3l2 3", "M21 6l2 3l-2 3l2 3l-2 3"
    ]
    assert len(rumble) == 3 and rumble.get("fill") == "none" and rumble.get("stroke-width") == "2"
    first_contour, count = glyphs["rumble"]
    assert count == 3
    outline = [(8, 7), (16, 7)]
    for cx, cy, angle, straight in [
        (16, 9, -90, (18, 15)), (16, 15, 0, (8, 17)),
        (8, 15, 90, (6, 9)), (8, 9, 180, None),
    ]:
        outline.extend((cx + 2 * math.cos(math.radians(angle + step)),
                        cy + 2 * math.sin(math.radians(angle + step))) for step in range(15, 91, 15))
        if straight is not None:
            outline.append(straight)
    first, size, stroke = contours[first_contour]
    assert size == len(outline) and stroke == 2
    for expected, actual in zip(outline, points[int(first):int(first + size)]):
        assert all(abs(x - y) < .000002 for x, y in zip(expected, actual))
    for offset, expected in enumerate([
        [(3, 6), (1, 9), (3, 12), (1, 15), (3, 18)],
        [(21, 6), (23, 9), (21, 12), (23, 15), (21, 18)],
    ]):
        first, size, stroke = contours[first_contour + 1 + offset]
        assert size == 5 and stroke == 2 and points[int(first):int(first + size)] == expected

    # The new settings icon is an unfilled outline, not a state/level indicator.
    svg = ET.parse(assets / "battery-vertical.svg").getroot()
    level = ET.parse(assets / "battery-vertical-1.svg").getroot()
    tag = "{http://www.w3.org/2000/svg}path"
    assert len(svg.findall(tag)) == 1
    assert svg.find(tag).get("d") == level.find(tag).get("d")
    assert svg.get("fill") == "none" and svg.get("stroke-width") == "2"
    first, count = glyphs["battery-vertical"]
    assert (first, count + 1) == glyphs["battery-vertical-1"]
    print("PASS: guide vocabulary, 617 option mappings, assets, provenance and category policy")


if __name__ == "__main__":
    main()
