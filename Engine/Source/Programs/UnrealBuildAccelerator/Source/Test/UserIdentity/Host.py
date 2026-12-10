# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Test Linux helper identity against a distinct build-host account database.

The C compiler and preload library are test fixtures, not UBA dependencies.
"""
import argparse
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile
import time


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def run(args, root, work):
    source = Path(__file__).with_suffix(".c")
    common = [str(args.cc.resolve()), "-O2", "-Wall", "-Wextra", "-Werror", str(source)]
    provider = work / "provider.so"
    probe = work / "probe"
    subprocess.run([*common, "-DUBA_TEST_USER_PROVIDER=1", "-shared", "-fPIC", "-ldl", "-o", str(provider)], check=True)
    subprocess.run([*common, "-DUBA_TEST_USER_PROBE=1", "-o", str(probe)], check=True)
    home = work / "home"
    home.mkdir()
    env = {**os.environ, "HOME": str(home)}
    env.pop("LD_PRELOAD", None)
    host_env = {**env, "LD_PRELOAD": str(provider)}
    uba = args.uba.resolve()
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    command = [str(uba), f"-dir={work / 'store'}", f"-port=127.0.0.1:{port}", "remote", str(probe)]
    log_path = root / "remote.log"
    with log_path.open("w") as log, (root / "agent.log").open("w") as agent_log:
        host = subprocess.Popen(command, env=host_env, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 30
            while f"Listening on 127.0.0.1:{port}" not in log_path.read_text():
                if host.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError(f"Host did not start listening; see {log_path}")
                time.sleep(0.05)
            # A separate, unpreloaded agent catches accidental client-side NSS lookups.
            agent_command = [str(uba.with_name("UbaAgent")), f"-host=127.0.0.1:{port}",
                             f"-dir={work / 'agent'}", "-nopoll", "-nocloud", "-maxcpu=1", "-maxcon=1"]
            agent = subprocess.Popen(agent_command, env=env, stdout=agent_log, stderr=subprocess.STDOUT)
            try:
                host.wait(timeout=120)
                agent.wait(timeout=30)
            finally:
                stop(agent)
        finally:
            stop(host)
    marker = "PASS build-host identity, lookup isolation and bounds"
    passed = host.returncode == 0 and agent.returncode == 0 and marker in log_path.read_text().splitlines()
    results = [dict(command=command, exit=host.returncode, agent_exit=agent.returncode, passed=passed, log=str(log_path))]
    print(f"{'PASS' if passed else 'FAIL'}: separate-agent identity", flush=True)
    test = uba.with_name("UbaTest")
    for name in ("UserIdentity.Remote", "UserIdentity.VfsRemote"):
        command = [str(test), name]
        log_path = root / f"{name}.log"
        with log_path.open("w") as log:
            process = subprocess.run(command, env=host_env, stdout=log, stderr=subprocess.STDOUT, timeout=120)
        text = log_path.read_text()
        marker = rf"^(?:Running {re.escape(name)}\.\.\.|  {re.escape(name)}) success!$"
        passed = process.returncode == 0 and re.search(marker, text, re.MULTILINE) is not None
        results.append(dict(command=command, exit=process.returncode, passed=passed, log=str(log_path)))
        print(f"{'PASS' if passed else 'FAIL'}: {name}", flush=True)
    (root / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    return 0 if all(result["passed"] for result in results) else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", type=Path, required=True)
    parser.add_argument("--uba", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path)
    parser.add_argument("--temp-dir", type=Path, default=Path("/tmp"),
                        help="Executable temporary parent directory, without spaces or colons")
    args = parser.parse_args()
    temp = args.temp_dir.resolve()
    if any(c.isspace() or c == ":" for c in str(temp)):
        parser.error("--temp-dir must not contain whitespace or colons (LD_PRELOAD limitation)")
    root = (args.output_dir or Path(tempfile.mkdtemp(prefix="uba-user-identity-results-"))).resolve()
    root.mkdir(parents=True, exist_ok=True)
    (root / "results.json").unlink(missing_ok=True)
    # LD_PRELOAD cannot escape spaces/colons. Keep its path and UbaTest's HOME isolated.
    with tempfile.TemporaryDirectory(prefix="uba-user-identity-", dir=temp) as work:
        return run(args, root, Path(work))


if __name__ == "__main__":
    raise SystemExit(main())
