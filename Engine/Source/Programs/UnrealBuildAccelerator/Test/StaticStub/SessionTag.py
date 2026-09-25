# Copyright Epic Games, Inc. All Rights Reserved.
"""Verify session identity through static Go spawn/exec and changed environments.

Go and Python are host-side test tools, with no added worker prerequisites.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--go", type=Path, required=True)
    parser.add_argument("--uba", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path)
    args = parser.parse_args()
    root = (args.output_dir or Path(tempfile.mkdtemp(prefix="uba-session-tag-"))).resolve()
    root.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, GO111MODULE="off", CGO_ENABLED="0", GOOS="linux", GOARCH="amd64")
    subprocess.run([str(args.go.resolve()), "build", "-ldflags=-s -w", "-o", str(root / "probe"),
                    str(Path(__file__).with_suffix(".go"))], env=env, check=True)
    results = []
    for mode in ("native", "local", "agent"):
        work = root / mode
        work.mkdir()
        command = [str(root / "probe")]
        if mode == "native":
            command.append("native")
        else:
            command = [str(args.uba.resolve()), f"-dir={root / ('store-' + mode)}",
                       f"-workdir={work}", mode, *command]
        log_path = root / (mode + ".log")
        environment = dict(os.environ)
        environment.pop("UBA_SESSION_PROCESS", None)
        if mode == "native":
            environment["UBA_SESSION_PROCESS"] = "12345:fixture"
        with log_path.open("w") as log:
            proc = subprocess.run(command, cwd=work, env=environment,
                                  stdout=log, stderr=subprocess.STDOUT, timeout=90)
        passed = proc.returncode == 0 and "PASS static session tag: 6 cases" in log_path.read_text()
        results.append({"mode": mode, "command": command, "exit": proc.returncode, "passed": passed})
        print(f"{'PASS' if passed else 'FAIL'} {mode}: {log_path}", flush=True)
    (root / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    return 0 if all(result["passed"] for result in results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
