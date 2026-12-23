#!/usr/bin/env python3
"""Display-free option registration/export regression tests."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--core", type=Path, required=True)
    parser.add_argument("--options-core", type=Path, required=True)
    args = parser.parse_args()
    probe, core, options_core = [str(path.resolve()) for path in [args.probe, args.core, args.options_core]]
    with tempfile.TemporaryDirectory(prefix="lilt-inventory-test-") as directory:
        root = Path(directory)
        env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root / "data"))
        result = subprocess.run([probe, core], env=env, check=True, capture_output=True, text=True, timeout=10)
        snapshot = json.loads(result.stdout)
        assert snapshot["library_name"] == "Lilt fixture"
        assert len(snapshot["options"]) == 1
        option = snapshot["options"][0]
        assert option["key"] == "fixture_color" and option["default"] == "red"
        assert [value["value"] for value in option["values"]] == ["red", "green"]
        assert snapshot["controllers"][0]["devices"][0] == {"name": "None", "id": 0}
        for mode in ["v1", "v1-intl", "v2", "v2-intl"]:
            result = subprocess.run([probe, options_core], env=dict(env, LILT_OPTIONS_FIXTURE=mode),
                                    check=True, capture_output=True, text=True, timeout=10)
            metadata = json.loads(result.stdout)
            assert len(metadata["options"]) == 2, mode
            choice, fallback = metadata["options"]
            assert choice["default"] == "two" and choice["values"][0]["label"] == "First", mode
            assert choice["title"] == "Choice | title" and "\n" in choice["description"], mode
            assert fallback["default"] == "one" and fallback["title"] == "fixture_fallback", mode
            assert fallback["visible_at_registration"] is False, mode
            if mode.startswith("v2"):
                assert choice["category"] == "fixture" and len(metadata["categories"]) == 1, mode
            else:
                assert choice["category"] == "" and metadata["categories"] == [], mode
        for command, override in [([probe, str(root / "missing.so")], {}),
                                  ([probe, options_core], {"LILT_OPTIONS_FIXTURE": "empty"})]:
            failed = subprocess.run(command, env=dict(env, **override), capture_output=True, timeout=10)
            assert failed.returncode != 0
        project = Path(__file__).resolve().parents[1]
        markdown, machine = root / "options.md", root / "options.json"
        document = markdown.read_text()
        assert "Choice \\| title" in document and "Description<br>second line" in document
        assert "**Initially hidden.**" in document
        assert len(json.loads(machine.read_text())[0]["options"]) == 2
        assert not (root / "data").exists(), "metadata query created application settings"
    print("PASS: legacy/v1/v2/intl option export, labels, defaults, visibility, Markdown and errors")


if __name__ == "__main__":
    main()
