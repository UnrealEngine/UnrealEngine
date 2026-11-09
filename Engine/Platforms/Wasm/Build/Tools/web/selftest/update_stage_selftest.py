"""Self-test of update_stage_binaries.py: a fake project and stage in a temporary folder, no engine, no browser.

  python -I update_stage_selftest.py

Checks: an unchanged build is a no-op; a rebuilt module is copied, its stale .br removed and its wasm-cache.json entry
(size, sha1, no br) rewritten, with every other entry and the file's layout left alone; a second run is a no-op; a built
file of the stage's configuration that the stage does not list is exit 1 and changes nothing, even with another file
rebuilt; other configurations' files (<Game>-Wasm-Shipping.js) are ignored, and a Shipping stage updates only those; a
stage binary the build lacks is exit 1 and changes nothing; a folder with no wasm-cache.json is exit 2 and says to package
it first.
"""

from __future__ import annotations

import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

TOOL = Path(__file__).resolve().parent.parent / "update_stage_binaries.py"


def sha1(data: bytes) -> str:
    return hashlib.sha1(data).hexdigest()


def run(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, "-I", str(TOOL), *args], capture_output=True, text=True)


def write_cache(path: Path, entries: list) -> None:
    path.write_text("[\n" + ",\n".join("  " + json.dumps(e) for e in entries) + "\n]\n", encoding="utf-8", newline="\n")


def main() -> int:
    failures = []

    def check(name: str, condition: bool, detail: str = "") -> None:
        print(("PASS " if condition else "FAIL ") + name + ("" if condition else f": {detail}"))
        if not condition:
            failures.append(name)

    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        built = root / "Game" / "Binaries" / "Wasm"
        built.mkdir(parents=True)
        (root / "Game" / "Game.uproject").write_text("{}", encoding="utf-8")
        old_wasm, old_js = b"\0asm old module", b"// old glue"
        (built / "GameGame.wasm").write_bytes(old_wasm)
        (built / "GameGame.js").write_bytes(old_js)
        (built / "GameGame.target").write_text("{}", encoding="utf-8")

        stage = root / "Stage" / "Wasm"
        staged = stage / "Game" / "Binaries" / "Wasm"
        staged.mkdir(parents=True)
        (staged / "GameGame.wasm").write_bytes(old_wasm)
        (staged / "GameGame.wasm.br").write_bytes(b"compressed")
        (staged / "GameGame.js").write_bytes(old_js)
        other = {"url": "Game/Content/Paks/pakchunk0-Wasm.pak", "size": 3, "sha1": "a" * 40, "br": 0}
        entries = [other,
                   {"url": "Game/Binaries/Wasm/GameGame.js", "size": len(old_js), "sha1": sha1(old_js), "br": 5},
                   {"url": "Game/Binaries/Wasm/GameGame.wasm", "size": len(old_wasm), "sha1": sha1(old_wasm), "br": 10}]
        cache = stage / "wasm-cache.json"
        write_cache(cache, entries)
        project = str(root / "Game" / "Game.uproject")

        result = run("--project", project, "--stage", str(stage))
        check("an unchanged build is a no-op", result.returncode == 0 and "already has this build" in result.stdout, result.stdout + result.stderr)
        check("the no-op leaves the stale-candidate .br alone", (staged / "GameGame.wasm.br").exists())

        new_wasm = b"\0asm rebuilt module, longer"
        (built / "GameGame.wasm").write_bytes(new_wasm)
        result = run("--project", project, "--stage", str(stage))
        check("a rebuilt module is copied", result.returncode == 0 and (staged / "GameGame.wasm").read_bytes() == new_wasm, result.stdout + result.stderr)
        check("its stale .br is removed", not (staged / "GameGame.wasm.br").exists())
        after = json.loads(cache.read_text(encoding="utf-8"))
        wasm_entry = next(e for e in after if e["url"].endswith(".wasm"))
        check("its entry has the new size and sha1, and no br",
              wasm_entry == {"url": "Game/Binaries/Wasm/GameGame.wasm", "size": len(new_wasm), "sha1": sha1(new_wasm)}, str(wasm_entry))
        check("other entries are untouched", after[0] == other and after[1] == entries[1], str(after[:2]))
        check("the layout stays one entry per line", cache.read_text(encoding="utf-8").count("\n") == len(after) + 2)

        result = run("--project", project, "--stage", str(stage))
        check("a second run is a no-op", result.returncode == 0 and "already has this build" in result.stdout, result.stdout)

        listed_before = cache.read_text(encoding="utf-8")
        (built / "GameGame.wasm").write_bytes(b"\0asm a third build")
        (built / "GameGame.worker.js").write_bytes(b"// new file the stage never had")
        result = run("--project", project, "--stage", str(stage))
        check("a built file the stage does not list is exit 1", result.returncode == 1, f"exit {result.returncode}")
        check("that refusal changes nothing: no file copied, the list unchanged",
              (staged / "GameGame.wasm").read_bytes() == new_wasm and cache.read_text(encoding="utf-8") == listed_before)
        (built / "GameGame.worker.js").unlink()

        (built / "GameGame-Wasm-Shipping.wasm").write_bytes(b"\0asm shipping module")
        (built / "GameGame-Wasm-Shipping.js").write_bytes(b"// shipping glue")
        (built / "GameGame-Wasm-Test.js").write_bytes(b"// test glue")
        (built / "GameGame-Wasm-Test.worker.js").write_bytes(b"// test worker")
        result = run("--project", project, "--stage", str(stage))
        after = json.loads(cache.read_text(encoding="utf-8"))
        check("other configurations' built files are ignored", result.returncode == 0
              and (staged / "GameGame.wasm").read_bytes() == b"\0asm a third build", result.stdout + result.stderr)
        check("and are neither copied nor listed", not list(staged.glob("*-Wasm-*")) and len(after) == len(entries), str(after))

        shipping_stage = root / "Stage" / "Shipping"
        shipping_staged = shipping_stage / "Game" / "Binaries" / "Wasm"
        shipping_staged.mkdir(parents=True)
        (shipping_staged / "GameGame-Wasm-Shipping.wasm").write_bytes(b"old")
        (shipping_staged / "GameGame-Wasm-Shipping.js").write_bytes(b"// shipping glue")
        write_cache(shipping_stage / "wasm-cache.json",
                    [{"url": "Game/Binaries/Wasm/GameGame-Wasm-Shipping.js", "size": 16, "sha1": sha1(b"// shipping glue"), "br": 0},
                     {"url": "Game/Binaries/Wasm/GameGame-Wasm-Shipping.wasm", "size": 3, "sha1": sha1(b"old"), "br": 0}])
        result = run("--project", project, "--stage", str(shipping_stage))
        check("a Shipping stage updates only its own files", result.returncode == 0 and "1 file(s) updated" in result.stdout
              and (shipping_staged / "GameGame-Wasm-Shipping.wasm").read_bytes() == b"\0asm shipping module"
              and not (shipping_staged / "GameGame.wasm").exists(), result.stdout + result.stderr)

        listed_before = cache.read_text(encoding="utf-8")
        (built / "GameGame.wasm").write_bytes(b"\0asm a fourth build")
        (built / "GameGame.js").unlink()
        result = run("--project", project, "--stage", str(stage))
        check("a stage binary the build lacks is exit 1", result.returncode == 1, f"exit {result.returncode}")
        check("that refusal changes nothing either",
              (staged / "GameGame.wasm").read_bytes() == b"\0asm a third build" and cache.read_text(encoding="utf-8") == listed_before)

        result = run("--project", project, "--stage", str(root))
        check("a folder with no wasm-cache.json is exit 2 and says to package it first",
              result.returncode == 2 and "package it first" in result.stderr, f"exit {result.returncode}: {result.stderr}")

    print("ALL PASS" if not failures else f"{len(failures)} FAILED")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
