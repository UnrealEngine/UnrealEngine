# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"""Dev.py device support for IOS (loaded by Dev.py's lib/devkit.py). Runs on a Mac, with Xcode 15 or later.

Drives the device with xcrun devicectl the way Gauntlet's TargetDeviceIOS does: install the re-signed app bundle,
copy the files the program reads into the app's Documents directory (device copy to --domain-type appDataContainer),
and launch it with device process launch --console, which streams its output and waits for it to exit.

Paths: the program gets absolute paths under the app's Documents container (Documents/<path relative to the UE root>).
"""

from __future__ import annotations

import atexit
import json
import os
import pathlib
import plistlib
import re
import shutil
import subprocess
import tempfile
import threading
import time
from typing import Dict, List, Optional, Sequence

from lib.devkit import PRINT_EXIT_CODE_ARG, DevkitPlatform, apply_printed_exit_code, kit_argument
from lib.devkit_staging import is_staged, mirror, relative_to_ue, staged_files
from lib.output import OutputLine, output
from lib.platform import ENGINE_DIR
from lib.task import TaskResult, TaskStatus
from lib import process_manager

_PLATFORM = "IOS"
# iOS has no base dir to resolve relative paths against, and the Verse compiler needs absolute package paths (as on
# some other platforms), so paths on the device are under the app's Documents container, which devicectl's copy reports.
_DOCUMENTS = re.compile(r"Path: (\S+/Documents)/")
# devicectl errors when its connection to the phone drops; seen before the program logs anything.
_DEVICE_FLAP = re.compile(r"com\.apple\.dt\.CoreDeviceError error (?:4000|3|1010|10002)\b")
_REPORT_TIME = re.compile(r"\d{4}-\d{2}-\d{2}-\d{6}")


def _devicectl(*args: str | os.PathLike[str], timeout: int = 600) -> subprocess.CompletedProcess:
    command = ["xcrun", "devicectl", *map(str, args)]
    try:
        return subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=timeout)
    except subprocess.TimeoutExpired as e:
        stdout = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else e.stdout or ""
        return subprocess.CompletedProcess(command, 1, stdout, f"timed out after {timeout} s: {' '.join(command)}")
    except FileNotFoundError:
        return subprocess.CompletedProcess(command, 1, "", "xcrun not found: IOS devices need a Mac with Xcode 15 or later")


def _find_app(executable: pathlib.Path) -> Optional[pathlib.Path]:
    """The app bundle for executable (Engine/Binaries/IOS/<Target>); UBT signs programs with a placeholder, so the re-signed
    copy in Payload comes first."""
    candidates = [executable.parent / "Payload" / f"{executable.name}.app", executable.parent / f"{executable.name}.app"]
    return next((c for c in candidates if c.exists()), None)


def _bundle_id(app: pathlib.Path) -> Optional[str]:
    try:
        with open(app / "Info.plist", "rb") as f:
            return plistlib.load(f).get("CFBundleIdentifier")
    except (OSError, plistlib.InvalidFileException):
        return None


_connect_lock = threading.Lock()
_unreachable: set[str] = set()


def _connect(device: str) -> Optional[str]:
    """Check that devicectl can see the device; returns an error message, or None. A failure is remembered, so the run's
    other batches fail at once."""
    with _connect_lock:
        if device in _unreachable:
            return f"devicectl could not see {device} earlier in this run (see the first failed batch)."
        error = _connect_once(device)
        if error:
            _unreachable.add(device)
        return error


def _list_devices(device: str, timeout: int = 120) -> tuple[List[dict], Optional[dict], str]:
    """devicectl's device list, the entry for device in it (or None), and devicectl's output."""
    with tempfile.TemporaryDirectory() as temp:
        out = pathlib.Path(temp) / "devices.json"
        listed = _devicectl("list", "devices", "--json-output", out, timeout=timeout)
        try:
            devices = json.loads(out.read_text()).get("result", {}).get("devices", [])
        except (OSError, ValueError):
            devices = []
    for entry in devices:
        hardware = entry.get("hardwareProperties", {})
        names = {entry.get("identifier"), hardware.get("udid"), hardware.get("serialNumber"), entry.get("deviceProperties", {}).get("name")}
        if device in names:
            return devices, entry, ""
    return devices, None, (listed.stdout + listed.stderr).strip()[-2000:]


def _wait_until_available(device: str, seconds: int = 60) -> Optional[str]:
    """Not cached: wait until the device is paired and its tunnel connected again, as Gauntlet checks a device; returns an
    error, or None."""
    deadline = time.monotonic() + seconds
    while True:
        # The link tends to drop in bursts, so give it time before the first check.
        time.sleep(max(0, min(10, deadline - time.monotonic())))
        with tempfile.TemporaryDirectory() as temp:
            out = pathlib.Path(temp) / "details.json"
            # device info details opens the tunnel, so its state is current.
            details = _devicectl("device", "info", "details", "--device", device, "--json-output", out,
                                 timeout=max(1, int(deadline - time.monotonic())))
            try:
                connection = json.loads(out.read_text())["result"]["connectionProperties"]
            except (OSError, ValueError, KeyError, TypeError):
                connection = {}
        pairing, tunnel = connection.get("pairingState"), connection.get("tunnelState")
        if details.returncode == 0 and pairing == "paired" and tunnel == "connected":
            return None
        if time.monotonic() >= deadline:
            return (f"{device} was not connected again within {seconds} s (pairing {pairing}, tunnel {tunnel}): "
                    f"{(details.stdout + details.stderr).strip()[-500:]}")


def _connect_once(device: str) -> Optional[str]:
    devices, entry, detail = _list_devices(device)
    if entry is not None:
        return None
    # Neither case carries RunWithDeviceReservation's unreachable-device marker: a phone this Mac doesn't see can be healthy
    # on its own Mac, so it isn't reported to Horde.
    if not devices:
        return f"devicectl lists no devices on this Mac, so {device} can't be reached from it (pool iPhones are attached to Mac_DevkitAutomation agents): {detail}"
    return f"devicectl does not list {device} on this Mac: {detail}"


# A plain class, not a dataclass: Dev.py loads this file without registering it as a module, which dataclasses need.
class _Deployment:
    def __init__(self, bundle_id: str, documents: str, lines: List[OutputLine]):
        self.bundle_id = bundle_id
        self.documents = documents
        self.lines = lines  # what deploying printed, shown with the first run


# Per device and build: the deployment, or an error, from the first task that ran there.
_deployments: Dict[tuple[str, pathlib.Path], "_Deployment | str"] = {}
_deploy_lock = threading.Lock()
_reported: set[tuple[str, pathlib.Path]] = set()
# (device, bundle id) installed by this run. Removed at exit: pool phones are shared.
_installed: set[tuple[str, str]] = set()
_installed_lock = threading.Lock()


def _uninstall_installed() -> None:
    while True:
        with _installed_lock:
            if not _installed:
                return
            device, bundle_id = _installed.pop()
        result = _devicectl("device", "uninstall", "app", "--device", device, bundle_id, timeout=120)
        if result.returncode != 0:
            output.print_warning(f"WARNING: could not uninstall {bundle_id} from {device}: {(result.stdout + result.stderr).strip()}")
        else:
            output.print_information(f"Uninstalled {bundle_id} from {device}.")


# Dev.py's Ctrl-C path ends with os._exit, which skips atexit.
atexit.register(_uninstall_installed)
process_manager.register_abort_hook(_uninstall_installed)


def _deploy(device: str, executable: pathlib.Path, app: pathlib.Path) -> "_Deployment | str":
    """Install the app and copy the staged files once per device; later tasks reuse the result."""
    key = (device, executable)
    with _deploy_lock:
        if key in _deployments:
            previous = _deployments[key]
            return previous if isinstance(previous, _Deployment) else f"Deploying to {device} failed earlier in this run (see the first failed batch)."
        lines: List[OutputLine] = []

        def step(label: str, result: subprocess.CompletedProcess) -> bool:
            lines.append(OutputLine.from_stream('out', f"[{label}] {(result.stdout + result.stderr).strip()}"))
            return result.returncode == 0

        def fail(message: str) -> str:
            _deployments[key] = message + "\n" + "\n".join(line.message for line in lines)
            return _deployments[key]

        bundle_id = _bundle_id(app)
        if not bundle_id:
            return fail(f"Could not read CFBundleIdentifier from {app}.")
        # One stage per program: VerseCLR also stages ICU data, which VerseTestScriptCmd does not use.
        stage_dir = ENGINE_DIR / "Saved" / _PLATFORM / (executable.stem if executable.suffix else executable.name)
        try:
            count = mirror(staged_files(_PLATFORM, executable), stage_dir)
        except (OSError, ValueError) as e:
            return fail(f"Could not stage the files for {_PLATFORM}: {e}")
        lines.append(OutputLine.from_stream('out', f"[stage] {count} files in {stage_dir}"))

        step("uninstall", _devicectl("device", "uninstall", "app", "--device", device, bundle_id))
        with _installed_lock:
            _installed.add((device, bundle_id))
        if not step("install", _devicectl("device", "install", "app", "--device", device, app, timeout=1800)):
            return fail(f"Could not install {app.name} on {device}.")
        # One copy per top-level directory: devicectl replaces the destination directory with the source one.
        documents = ""
        for top in sorted(p for p in stage_dir.iterdir() if p.is_dir()):
            copied = _devicectl("device", "copy", "to", "--device", device, "--source", top,
                                "--destination", f"Documents/{top.name}", "--user", "mobile",
                                "--domain-type", "appDataContainer", "--domain-identifier", bundle_id, timeout=1800)
            if not step(f"copy {top.name}", copied):
                return fail(f"Could not copy the staged files to {device}.")
            found = _DOCUMENTS.search(copied.stdout + copied.stderr)
            documents = documents or (found.group(1) if found else "")
        if not documents:
            return fail(f"devicectl did not report the app's Documents path on {device}.")
        _deployments[key] = _Deployment(bundle_id, documents, lines)
        return _deployments[key]


def _device_path(documents: str, path: pathlib.Path) -> str:
    if not is_staged(path):
        raise ValueError(f"{path} is not staged for the device; only Verse sources and test-directory JSON files are.")
    return f"{documents}/{relative_to_ue(path)}"


def _launch_args(documents: str, program_args: Sequence[str | os.PathLike[str]]) -> List[str]:
    kit_args = [kit_argument(a, lambda p: _device_path(documents, p)) for a in program_args]
    return [f"-VerseBaseDir={documents}/Engine/Binaries/{_PLATFORM}/", PRINT_EXIT_CODE_ARG, *kit_args]


def _failed(message: str) -> TaskResult:
    return TaskResult(TaskStatus.FAILED, return_code=1, output_lines=[OutputLine.from_stream('err', message)])


def _launch(device: str, bundle_id: str, launch_args: List[str], timeout_seconds: int) -> TaskResult:
    # As Gauntlet: --console streams the program's output and holds until it exits.
    result = process_manager.run_subprocess(
        ["xcrun", "devicectl", "device", "process", "launch", "--terminate-existing", "--console",
         "--environment-variables", json.dumps({"OS_ACTIVITY_DT_MODE": "enable"}),
         # "--": the rest are the app's arguments, not devicectl options.
         "--device", device, bundle_id, "--", *launch_args],
        timeout_seconds=timeout_seconds + 60)
    # devicectl --console streams the program's output on stderr, which Dev.py would log as errors.
    result.output_lines = [OutputLine.from_stream('out', line.message) if line.from_stderr else line for line in result.output_lines]
    return result


def _device_flap(result: TaskResult) -> bool:
    """devicectl lost the phone before the engine logged anything, so no test ran."""
    messages = [line.message for line in result.output_lines]
    return (not result.timed_out and any(_DEVICE_FLAP.search(m) for m in messages)
            and not any("[UE]" in m or " exited with code " in m for m in messages))


def _termination(report_text: str, pid: int) -> List[str]:
    """The termination lines of an .ips crash or jetsam report (a JSON header line, then a JSON body), if it covers pid."""
    try:
        report = json.loads(report_text.partition("\n")[2])
    except ValueError:
        return []
    if not isinstance(report, dict):
        return []
    if report.get("pid") == pid:
        termination = report.get("termination") or {}
        code = termination.get("code")
        return [f"exception: {json.dumps(report.get('exception'))}",
                f"termination: {json.dumps(termination)}" + (f" (code {code:#x})" if isinstance(code, int) else "")]
    for process in report.get("processes") or []:
        if isinstance(process, dict) and process.get("pid") == pid:
            fields = {key: process.get(key) for key in ("name", "reason", "rpages", "lifetimeMax")}
            return [f"jetsam: {json.dumps(fields)}", f"largest process: {report.get('largestProcess')}"]
    return []


def _crash_report(device: str, process: str, result: TaskResult) -> List[str]:
    """Best effort, bounded: why the phone ended this launch, from its crash or jetsam report for the launch's pid."""
    found = re.search(rf"{re.escape(process)}\[(\d+):", "\n".join(line.message for line in result.output_lines))
    if not found:
        return ["no pid for this launch in its output"]
    pid = int(found.group(1))
    deadline = time.monotonic() + 90
    time.sleep(10)  # the phone writes the report a few seconds after the process ends
    with tempfile.TemporaryDirectory() as temp:
        listing = pathlib.Path(temp) / "reports.json"
        listed = _devicectl("device", "info", "files", "--device", device, "--domain-type", "systemCrashLogs", "--json-output", listing, timeout=60)
        try:
            names = [entry["relativePath"] for entry in json.loads(listing.read_text())["result"]["files"]]
        except (OSError, ValueError, KeyError, TypeError):
            return [f"could not list the crash reports: {(listed.stdout + listed.stderr).strip()[-500:]}"]
        ours = [n for n in names if pathlib.PurePosixPath(n).name.startswith((f"{process}-", "JetsamEvent-"))]
        for index, name in enumerate(sorted(ours, key=lambda n: _REPORT_TIME.findall(n), reverse=True)[:4]):
            left = int(deadline - time.monotonic())
            if left <= 0:
                break
            local = pathlib.Path(temp) / f"{index}.ips"
            copied = _devicectl("device", "copy", "from", "--device", device, "--domain-type", "systemCrashLogs",
                                "--source", name, "--destination", local, timeout=left)
            lines = _termination(local.read_text(errors="replace"), pid) if copied.returncode == 0 and local.exists() else []
            if lines:
                return [name, *lines]
    return [f"no crash or jetsam report for pid {pid} among the newest on {device}"]


def _run_on_ios(device: str, args: Sequence[str | os.PathLike[str]], *, timeout_seconds: int) -> TaskResult:
    """Run args[0] (an IOS build of VerseTestScriptCmd or VerseCLR) on the device at device (UDID, or a name devicectl knows)."""
    if shutil.which("xcrun") is None and not process_manager.is_dry_run():
        return _failed("xcrun not found: IOS devices need a Mac with Xcode 15 or later.")
    executable, *program_args = args
    executable = pathlib.Path(executable)
    if process_manager.is_dry_run():
        try:
            launch_args = _launch_args("<Documents>", program_args)
        except ValueError as e:
            return _failed(str(e))
        return process_manager.run_subprocess(["xcrun", "devicectl", "device", "process", "launch", "--console", "--device", device,
                                               "<bundle id>", "--", *launch_args], timeout_seconds=timeout_seconds)

    app = _find_app(executable)
    if app is None:
        return _failed(f"No IOS app bundle for {executable.name} next to {executable}: expected Payload/{executable.name}.app (re-signed).")
    error = _connect(device)
    if error:
        return _failed(error)
    deployment = _deploy(device, executable, app)
    if isinstance(deployment, str):
        return _failed(deployment)
    try:
        launch_args = _launch_args(deployment.documents, program_args)
    except ValueError as e:
        return _failed(str(e))

    # Dev.py runs one task per device at a time (devkit serialization key).
    result = _launch(device, deployment.bundle_id, launch_args, timeout_seconds)
    first_lines: List[OutputLine] = []
    link_error: Optional[str] = None
    # One retry, and only when nothing ran: a retry after test output could hide a real failure.
    if _device_flap(result):
        error = _wait_until_available(device)
        if error:
            link_error = f"devicectl lost {device} before the program started: {error}"
        else:
            # The retried attempt's errors are kept for reference but must not fail the Horde step.
            first_lines = [OutputLine.from_stream('out', "attempt 1 (retried): " + line.message.replace("ERROR:", "error"))
                           for line in result.output_lines]
            result = _launch(device, deployment.bundle_id, launch_args, timeout_seconds)
            if _device_flap(result):
                link_error = f"devicectl lost {device} twice before the program started; the batch did not run."
    if not link_error and not result.timed_out and not any(" exited with code " in line.message for line in result.output_lines):
        report = _crash_report(device, app.stem, result)
        result.output_lines += [OutputLine.from_stream('out', f"[crash report] {line}") for line in report]
    result.output_lines[:0] = first_lines
    with _deploy_lock:
        if (device, executable) not in _reported:
            _reported.add((device, executable))
            result.output_lines[:0] = deployment.lines
    if link_error:
        result.output_lines.append(OutputLine.from_stream('err', link_error))
        result.status, result.return_code = TaskStatus.FAILED, 1
        return result
    if result.timed_out:
        return result
    # devicectl reports its own status; the program prints its exit code.
    return apply_printed_exit_code(result)


def register() -> List[DevkitPlatform]:
    return [DevkitPlatform(_PLATFORM, "ios", "", "needs a Mac with Xcode 15 or later (xcrun devicectl)",
                           lambda device, args, timeout_seconds: _run_on_ios(device, args, timeout_seconds=timeout_seconds),
                           build_host="Mac", installs_package=True)]
