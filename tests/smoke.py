#!/usr/bin/env python3
"""Black-box host tests with a tiny deterministic Libretro core."""
import argparse
import csv
import json
import math
import os
import shutil
from pathlib import Path
import subprocess
import tempfile


def ppm_read(path):
    with path.open("rb") as stream:
        assert stream.readline() == b"P6\n"
        width, height = map(int, stream.readline().split())
        assert stream.readline() == b"255\n"
        pixels = stream.read()
    assert len(pixels) == width * height * 3
    return width, height, pixels


def ppm_pixel(path):
    width, height, pixels = ppm_read(path)
    # Check several points inside the aspect-preserved image, including edges.
    return [tuple(pixels[(y * width + x) * 3:(y * width + x) * 3 + 3])
            for x, y in [(width // 2, height // 2), (width // 3, height // 3),
                         (width * 2 // 3, height * 2 // 3)]]


def directory_recovery_tests(build, root, env):
    home = root / "directory-home"
    home.mkdir()
    defaults = home / ".local/share/lilt"
    isolated = dict(env, HOME=str(home), XDG_DATA_HOME=str(home / ".local/share"))
    report = root / "directory-report.json"

    def launch(data=None, environment=isolated):
        command = [str(build / "lilt"), "--ui-frames", "3", "--hidden", "--report", str(report)]
        if data is not None:
            command += ["--data-dir", str(data)]
        result = subprocess.run(command, env=environment, capture_output=True, text=True, timeout=30)
        assert result.returncode == 0, result.stdout + result.stderr
        return json.loads(report.read_text()), result.stderr

    stats, log = launch()
    assert not stats["menu"]["directory_warnings"] and not stats["menu"]["notification_details"]
    assert "directory was unavailable" not in log
    assert all((defaults / folder).is_dir() for folder in ["cores", "system", "saves"])
    # Block all configured paths without touching actual user directories.
    blocker = root / "directory-blocker"
    blocker.write_text("keep")
    anchor = root / "directory-anchor"
    anchor.mkdir()
    anchor_settings = anchor / "settings.json"
    anchor_settings.write_text('{"fps":true}')
    redirect = anchor / "data-location.json"
    redirect.write_text(json.dumps({"directory": str(blocker / "data")}))
    config_path = defaults / "settings.json"
    config = json.loads(config_path.read_text())
    original_paths = dict(cores=str(blocker / "cores"), system=str(blocker / "system"),
                          saves=str(blocker / "saves"), game_directory=str(root / "missing-games"))
    config.update(original_paths)
    config["browse"] = str(root)  # Games must use HOME, not the last-browsed folder.
    config_path.write_text(json.dumps(config))
    before_redirect, before_settings = redirect.read_bytes(), anchor_settings.read_bytes()
    stats, log = launch(anchor)
    warnings = stats["menu"]["directory_warnings"]
    assert set(warnings) == {"data", "system", "saves", "games", "cores"}
    assert all(message in log for message in warnings.values())
    notices = stats["menu"]["notification_details"]
    assert all(any(n["text"] == message and n["error"] for n in notices) for message in warnings.values())
    assert all("Make sure the directory settings are correct." in warnings[key]
               for key in ["data", "system", "saves"])
    saved = json.loads(config_path.read_text())
    assert all(saved[key] == value for key, value in original_paths.items())
    assert saved["browse"] == str(home)
    assert redirect.read_bytes() == before_redirect and anchor_settings.read_bytes() == before_settings
    assert blocker.read_text() == "keep" and not (root / "missing-games").exists()

    # A missing configured Data path is recreated before trying any fallback.
    recreated = root / "recreated-directory"
    redirect.write_text(json.dumps({"directory": str(recreated)}))
    stats, _ = launch(anchor)
    assert set(stats["menu"]["directory_warnings"]) == {"data"}
    assert (recreated / "settings.json").is_file()
    stats, _ = launch(anchor)
    assert not stats["menu"]["directory_warnings"], "recreated directory warned again"

    # A default that does not exist is created; an uncreatable default uses HOME.
    redirect.write_bytes(before_redirect)
    other_home = root / "empty-fallback-home"
    other_home.mkdir()
    other_env = dict(isolated, HOME=str(other_home))
    launch(anchor, other_env)
    assert (other_home / ".local/share/lilt/settings.json").is_file()
    last_home = root / "last-resort-home"
    last_home.mkdir()
    (last_home / ".local").write_text("keep")
    stats, _ = launch(anchor, dict(isolated, HOME=str(last_home)))
    assert (last_home / "settings.json").is_file()
    assert {"data", "system", "saves", "cores"} <= set(stats["menu"]["directory_warnings"])
    assert not (last_home / "cores").exists()
    assert redirect.read_bytes() == before_redirect
    print("PASS: quiet first launch, five directory warnings, creation/fallback order and configured-path preservation")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, default=Path("build"))
    args = parser.parse_args()
    build = args.build.resolve()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy")
    with tempfile.TemporaryDirectory(prefix="lilt-smoke-") as temporary:
        root = Path(temporary)
        for ext in ["8888", "565", "1555"]:
            game = root / f"color.{ext}"
            game.write_bytes(b"fixture")
            data = root / ext
            shot, report = root / f"{ext}.ppm", root / f"{ext}.json"
            trace = root / f"{ext}.csv"
            command = [str(build / "lilt"), "--core", str(build / "test_libretro.so"),
                       "--game", str(game), "--data-dir", str(data), "--frames", "5",
                       "--hidden", "--screenshot", str(shot), "--report", str(report),
                       "--frame-trace", str(trace)]
            subprocess.run(command, env=env, check=True, timeout=30)
            assert all(r > 245 and g < 10 and b < 10 for r, g, b in ppm_pixel(shot)), (ext, "red pixels")
            stats = json.loads(report.read_text())
            assert stats["frames"] == 5 and stats["video_callbacks"] == 5
            assert stats["audio_frames"] > 0
            assert stats["cursor_visible"] is False, "ImGui made the gameplay cursor visible"
            geometry = stats["video_geometry"]
            assert geometry["base_width"] == geometry["frame_width"] == 64
            assert geometry["base_height"] == geometry["frame_height"] == 48
            rect = geometry["presented_rect_px"]
            assert rect["x"] >= -.01 and rect["y"] >= -.01
            assert rect["x"] + rect["width"] <= stats["window_width_px"] + .01
            assert rect["y"] + rect["height"] <= stats["window_height_px"] + .01
            assert abs(rect["width"] / rect["height"] - 4 / 3) < .001
            samples = list(csv.DictReader(trace.open()))
            assert len(samples) == 5
            assert all(math.isfinite(float(value)) and float(value) >= 0
                       for sample in samples for value in sample.values())
            assert abs(float(samples[-1]["target_ms"]) - 1000 / stats["core_fps"]) < .001
            assert float(samples[-1]["elapsed_s"]) > float(samples[0]["elapsed_s"])
            assert stats["swap_interval"] == 0
            assert set(stats["frame_phases"]) == {"interval", "events", "core", "ui", "render", "swap", "wait"}
            assert all(phase["max_ms"] >= phase["p99_ms"] >= 0
                       for phase in stats["frame_phases"].values())
            saves = list((data / "saves").rglob("*.srm"))
            assert len(saves) == 1 and saves[0].read_bytes()[0] == 42
            # Preserve an unrelated SRAM byte across a second load.
            ram = bytearray(saves[0].read_bytes())
            ram[20] = 173
            saves[0].write_bytes(ram)
            subprocess.run(command + ["--option", "fixture_color=green"],
                           env=env, check=True, timeout=30)
            assert all(g > 245 and r < 10 and b < 10 for r, g, b in ppm_pixel(shot)), (ext, "green pixels")
            assert saves[0].read_bytes()[20] == 173
            # A mismatched imported SRAM must not be overwritten on a failed load.
            saves[0].write_bytes(b"wrong size, preserve me")
            failed = subprocess.run(command, env=env, timeout=30, capture_output=True)
            assert failed.returncode != 0
            assert saves[0].read_bytes() == b"wrong size, preserve me"
        game = root / "color.hw"
        game.write_bytes(b"fixture")
        shot, report = root / "hardware.ppm", root / "hardware.json"
        subprocess.run([str(build / "lilt"), "--core", str(build / "test_libretro.so"),
                        "--game", str(game), "--data-dir", str(root / "hardware"), "--frames", "5",
                        "--hidden", "--screenshot", str(shot), "--report", str(report)],
                       env=env, check=True, timeout=30)
        pixels = ppm_pixel(shot)
        # Point at upper third is green; lower third is red (bottom-left origin).
        assert pixels[1][1] > 245 and pixels[1][0] < 10, pixels
        assert pixels[2][0] > 245 and pixels[2][1] < 10, pixels
        assert json.loads(report.read_text())["hardware"] is True
        width, height, data = ppm_read(shot)
        # First/last covered output pixels must not sample magenta outside the
        # core's active rectangle, even with fractional scaling/letterboxing.
        image_width = min(float(width), height * 4 / 3)
        left = (width - image_width) / 2
        x_left, x_right = int(left + .5), int(left + image_width - .5)
        for x, y, expected in [(x_left, height // 4, (0, 255, 0)),
                                (x_right, height // 4, (0, 255, 0)),
                                (width // 2, 0, (0, 255, 0)),
                                (width // 2, height - 1, (255, 0, 0))]:
            actual = tuple(data[(y * width + x) * 3:(y * width + x) * 3 + 3])
            assert all(abs(a - e) < 10 for a, e in zip(actual, expected)), (x, y, actual, expected)
        # Exercise the production FPS call site, not only its rendering helper.
        fps_data = root / "fps"
        fps_data.mkdir()
        fps_game = root / "fps.8888"
        fps_game.write_bytes(b"fixture")
        for enabled in [True, False]:
            (fps_data / "settings.json").write_text(json.dumps({"fps": enabled, "fullscreen": False}))
            fps_shot, fps_report = root / "fps.ppm", root / "fps.json"
            subprocess.run([str(build / "lilt"), "--core", str(build / "test_libretro.so"),
                            "--game", str(fps_game), "--data-dir", str(fps_data), "--frames", "5",
                            "--hidden", "--screenshot", str(fps_shot), "--report", str(fps_report)],
                           env=env, check=True, timeout=30)
            width, height, pixels = ppm_read(fps_shot)
            white = [(x, y) for y in range(height // 4) for x in range(width)
                     if all(c > 220 for c in pixels[(y * width + x) * 3:(y * width + x) * 3 + 3])]
            assert bool(white) == enabled, "FPS visibility setting not respected"
            if enabled:
                right = max(x for x, _ in white) + 3
                middle = (min(y for _, y in white) + max(y for _, y in white)) // 2
                rect = json.loads(fps_report.read_text())["video_geometry"]["presented_rect_px"]
                assert rect["x"] < right < rect["x"] + rect["width"]
                sample = pixels[(middle * width + right) * 3:(middle * width + right) * 3 + 3]
                assert sample[0] < 180 and sample[1] < 25 and sample[2] < 25, "FPS text outgrew its black backdrop"
        menu = root / "menu.ppm"
        subprocess.run([str(build / "lilt"), "--data-dir", str(root / "menu"),
                        "--ui-frames", "3", "--hidden", "--screenshot", str(menu)],
                       env=env, check=True, timeout=30)
        assert len(set(ppm_pixel(menu))) > 1, "menu did not render"
        directory_recovery_tests(build, root, env)
        # Old saved percentages must survive a change to the offered presets.
        old_speed = root / "old-sensitivity"
        old_speed.mkdir()
        old_config = old_speed / "settings.json"
        old_config.write_text(json.dumps({"fullscreen": False,
                                         "ds_gyro_sensitivity_x": 150, "ds_gyro_sensitivity_y": 125}))
        subprocess.run([str(build / "lilt"), "--data-dir", str(old_speed),
                        "--ui-frames", "2", "--hidden"], env=env, check=True, timeout=30)
        saved = json.loads(old_config.read_text())
        assert saved["ds_gyro_sensitivity_x"] == 150 and saved["ds_gyro_sensitivity_y"] == 125, \
            "startup changed saved sensitivity"
        # A configured base folder wins over the last-browsed location on launch.
        games, menu_data = root / "video games", root / "menu"
        games.mkdir()
        menu_command = [str(build / "lilt"), "--data-dir", str(menu_data),
                        "--ui-frames", "3", "--hidden"]
        subprocess.run(menu_command + ["--games-dir", str(games)], env=env, check=True, timeout=30)
        settings_path = menu_data / "settings.json"
        settings = json.loads(settings_path.read_text())
        assert settings["game_directory"] == str(games) and settings["browse"] == str(games)
        settings["browse"] = str(root)
        settings_path.write_text(json.dumps(settings))
        subprocess.run(menu_command, env=env, check=True, timeout=30)
        assert json.loads(settings_path.read_text())["browse"] == str(games)
        # Disconnected game storage falls back safely, without forgetting the base.
        settings["browse"] = str(root)
        settings_path.write_text(json.dumps(settings))
        games.rename(root / "unmounted-games")
        subprocess.run(menu_command, env=env, check=True, timeout=30)
        settings = json.loads(settings_path.read_text())
        assert settings["game_directory"] == str(games) and settings["browse"] == str(Path.home())
        subprocess.run(menu_command + ["--games-dir", str(root / "missing")],
                       env=env, check=True, timeout=30)
        settings = json.loads(settings_path.read_text())
        assert settings["game_directory"] == str(root / "missing") and settings["browse"] == str(Path.home())
        subprocess.run([str(build / "core_callback_tests"), str(build / "test_libretro.so")],
                       env=env, check=True, timeout=30)
        subprocess.run([str(build / "runtime_tests"), str(build / "test_libretro.so")],
                       env=env, check=True, timeout=30)
        subprocess.run([str(build / "menu_tests"), str(build / "test_libretro.so")],
                       env=env, check=True, timeout=45)
        subprocess.run([str(build / "multitap_tests"), str(build / "multitap_libretro.so")],
                       env=env, check=True, timeout=45)
        if shutil.which("xvfb-run"):
            pointer_env = dict(env, SDL_VIDEO_DRIVER="x11", LILT_TEST_ISOLATED_X11="1")
            pointer_env.pop("WAYLAND_DISPLAY", None)
            subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1600x1200x24",
                            str(build / "pointer_runtime_tests"), str(build / "test_libretro.so")],
                           env=pointer_env, check=True, timeout=60)
        else:
            print("SKIP: focused pointer runtime tests require xvfb-run")
        print("PASS: video/audio/SRAM, fitted FPS overlay, cursor, mouse pointer, NES/PS1/SNES multitap, PS1 analog, base directory and menu/profile workflows")


if __name__ == "__main__":
    main()
