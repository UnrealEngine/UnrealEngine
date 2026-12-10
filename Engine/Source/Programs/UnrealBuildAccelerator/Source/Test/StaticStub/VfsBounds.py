# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Exercise reverse VFS bounds through static-glibc and stripped Go fchdir hooks."""
import argparse
import json
import os
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", type=Path, required=True)
    parser.add_argument("--go", type=Path, required=True)
    parser.add_argument("--uba", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    root = args.output_dir.resolve()
    root.mkdir(parents=True, exist_ok=True)
    probe = root / "probe-glibc"
    subprocess.run([str(args.cc.resolve()), "-DUBA_TEST_GLIBC_VFS_BOUNDS=1", "-static",
                    "-O2", "-Wall", "-Wextra", "-Werror", str(Path(__file__).with_suffix(".c")),
                    "-o", str(probe)], check=True)
    subprocess.run([str(args.go.resolve()), "build", "-ldflags=-s -w", "-o", str(root / "probe-go"),
                    str(Path(__file__).with_suffix(".go"))],
                   env={**os.environ, "CGO_ENABLED": "0", "GOOS": "linux", "GOARCH": "amd64"}, check=True)
    results = []
    for kind in ("glibc", "go"):
        probe = root / f"probe-{kind}"
        for mode in ("native", "local", "agent"):
            for name, length in (("fit", 505), ("terminator", 506), ("overflow", 507), ("large", 700), ("chain", 700)):
                case = f"{kind}-{mode}-{name}"
                work = root / case
                (work / "source/tail").mkdir(parents=True, exist_ok=True)
                prefix = "/uba-vfs-bounds"
                while len(prefix) + 33 <= length:
                    prefix += "/abcdefghijklmnopqrstuvwxyzabcdef"
                prefix += "x" * (length - len(prefix))
                source = str(work / "source")
                env = os.environ.copy()
                env["UBA_VFS_OVERLAYS"] = f"{len(prefix)}:{prefix}:{len(os.fsencode(source))}:{source};"
                expected = prefix + "/tail"
                if name == "chain":
                    env["UBA_VFS_OVERLAYS"] += f"10:/short-vfs:{len(prefix)}:{prefix};"
                    expected = "/short-vfs/tail"
                if mode == "native":
                    expected = source + "/tail"
                    env.pop("UBA_VFS_OVERLAYS")
                command = [str(probe), expected]
                if mode != "native":
                    command = [str(args.uba.resolve()), f"-dir={root / ('store-' + case)}", f"-workdir={work}", mode, *command]
                log = root / f"{case}.log"
                with log.open("w") as output:
                    process = subprocess.run(command, cwd=work, env=env, stdout=output, stderr=subprocess.STDOUT)
                passed = process.returncode == 0 and "PASS static fchdir bounds" in log.read_text()
                results.append(dict(kind=kind, mode=mode, case=name, command=command, exit=process.returncode, passed=passed))
                (root / "results.json").write_text(json.dumps(results, indent=2) + "\n")
                print(f"{'PASS' if passed else 'FAIL'} {case}: {log}", flush=True)
                if not passed:
                    return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
