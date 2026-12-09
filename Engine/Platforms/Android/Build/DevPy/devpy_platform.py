# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"""Dev.py device support for Android: runs the program's APK on a device over adb, as Gauntlet's TargetDeviceAndroid does.

The APK is started by the low level tests' TestActivity, which reads UECommandLine.txt and logs the exit code.
"""

from __future__ import annotations

import atexit
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import uuid
from typing import Dict, List, Optional, Sequence

from lib.devkit import PRINT_EXIT_CODE_ARG, DevkitPlatform, kit_argument
from lib.devkit_staging import is_staged, mirror, relative_to_ue, staged_files
from lib.output import OutputLine
from lib.platform import ENGINE_DIR
from lib.task import TaskResult, TaskStatus
from lib import process_manager

_PLATFORM = "Android"
# The low level tests' activity, for when aapt can't name the launchable one.
_DEFAULT_ACTIVITY = "com.epicgames.unreal.tests.TestActivity"
# The marker RunWithDeviceReservation looks for to report the device to Horde as a problem device.
_UNREACHABLE = "FailedToConnect"
# What the low level tests' TestActivity logs when the program returns.
_ACTIVITY_EXIT_CODE = re.compile(r"Tests finished with exit code (-?\d+)")


def _host_dir() -> str:
    return {"win32": "HostWin64", "darwin": "HostMac"}.get(sys.platform, "HostLinux")


def _sdk_roots() -> List[pathlib.Path]:
    """Android SDK roots: ANDROID_HOME / ANDROID_SDK_ROOT (set by AutoSDK and by local installs), then AutoSDK's own."""
    roots = [pathlib.Path(os.environ[name]) for name in ("ANDROID_HOME", "ANDROID_SDK_ROOT") if os.environ.get(name)]
    sdks_root = os.environ.get("UE_SDKS_ROOT")
    if sdks_root:
        roots += sorted((pathlib.Path(sdks_root) / _host_dir() / "Android").glob("*"), reverse=True)
    return roots


def find_adb() -> Optional[pathlib.Path]:
    exe = "adb.exe" if os.name == "nt" else "adb"
    for root in _sdk_roots():
        for candidate in (root / "platform-tools" / exe, root / "SDK" / "platform-tools" / exe):
            if candidate.exists():
                return candidate
    on_path = shutil.which("adb")
    return pathlib.Path(on_path) if on_path else None


def find_aapt() -> Optional[pathlib.Path]:
    exe = "aapt.exe" if os.name == "nt" else "aapt"
    for root in _sdk_roots():
        for build_tools in (root / "build-tools", root / "SDK" / "build-tools"):
            for version in sorted(build_tools.glob("*"), reverse=True):
                if (version / exe).exists():
                    return version / exe
    on_path = shutil.which("aapt")
    return pathlib.Path(on_path) if on_path else None


def find_afs() -> Optional[pathlib.Path]:
    """UnrealAndroidFileTool, the client of the Android File Server in the app (the low level tests' UPL adds its service)."""
    host = {"win32": ("win-x64", "UnrealAndroidFileTool.exe"), "darwin": ("osx-x64", "UnrealAndroidFileTool")}.get(
        sys.platform, ("linux-x64", "UnrealAndroidFileTool"))
    tool = ENGINE_DIR / "Binaries" / "DotNET" / "Android" / "UnrealAndroidFileTool" / host[0] / host[1]
    return tool if tool.exists() else None


def _timed_out(command: List[str], e: subprocess.TimeoutExpired, timeout: int) -> subprocess.CompletedProcess:
    stdout, stderr = (s.decode(errors="replace") if isinstance(s, bytes) else (s or "") for s in (e.stdout, e.stderr))
    message = f"timed out after {timeout} s: {' '.join(command)}"
    return subprocess.CompletedProcess(command, 1, stdout, "\n".join(filter(None, (stderr.rstrip(), message))))


def _afs(afs: pathlib.Path, adb: pathlib.Path, serial: str, package: str, *args: str | os.PathLike[str], timeout: int = 900) -> subprocess.CompletedProcess:
    """Run an AFS command, as Gauntlet's RunAFSDeviceCommand does. TestApplication accepts any token."""
    env = dict(_ADB_ENV)
    # AFS drives the device through adb: give it the same adb.
    env["PATH"] = str(adb.parent) + os.pathsep + env.get("PATH", "")
    env.setdefault("ANDROID_HOME", str(adb.parent.parent))
    command = [str(afs), "-s", serial, "-p", package, "-k", "", *map(str, args)]
    try:
        return subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=timeout, env=env)
    except subprocess.TimeoutExpired as e:
        return _timed_out(command, e, timeout)


def _afs_answer(result: subprocess.CompletedProcess) -> Optional[bool]:
    """The true/false a query command (fileexists, direxists) answered, from JSON or plain log lines; the last one counts."""
    answer: Optional[bool] = None
    for line in (result.stdout + result.stderr).splitlines():
        line = line.strip()
        message = line
        if line.startswith("{"):
            try:
                message = str(json.loads(line).get("message", ""))
            except ValueError:
                continue
        if message.strip().lower() in ("true", "false"):
            answer = message.strip().lower() == "true"
    return answer


def _serial(device: str) -> str:
    """adb's serial for a device address: pool devices listen for adb over TCP on 5555."""
    return device if ":" in device else f"{device}:5555"


# adb reads the keys installed by _install_keys; ADB_VENDOR_KEYS only names where they come from.
_ADB_ENV = {k: v for k, v in os.environ.items() if k != "ADB_VENDOR_KEYS"}


def _adb(adb: pathlib.Path, *args: str | os.PathLike[str], serial: Optional[str] = None, timeout: int = 300) -> subprocess.CompletedProcess:
    command = [str(adb), *(["-s", serial] if serial else []), *map(str, args)]
    try:
        return subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=timeout, env=_ADB_ENV)
    except subprocess.TimeoutExpired as e:
        return _timed_out(command, e, timeout)


_keys_lock = threading.Lock()
# Serializes changing the key files with restoring them (an abort hook runs on another thread).
_key_files_lock = threading.RLock()
_keys_result: Optional[str] = None  # None until installed; "" when installed or not needed; else the error
# Gauntlet's names (AdbCredentialCache), so either tool restores the agent's own keys after the other.
_KEY_BACKUP_EXT = ".gauntlet.bak"
_KEY_SENTRY = "gauntlet.inuse"


def _restore_keys() -> None:
    local = pathlib.Path.home() / ".android"
    sentry = local / _KEY_SENTRY
    if not sentry.exists():
        return
    pairs = [(local / name, local / (name + _KEY_BACKUP_EXT)) for name in ("adbkey", "adbkey.pub")]
    for key, backup in pairs:
        if backup.exists():
            shutil.copyfile(backup, key)
        elif key.exists():
            key.unlink()
    # Only once every key is back: marker first, so a retry after a failed backup delete changes nothing.
    sentry.unlink()
    for _, backup in pairs:
        backup.unlink(missing_ok=True)


def _install_keys(adb: pathlib.Path) -> str:
    """Install the keys from ADB_VENDOR_KEYS into ~/.android, as Gauntlet's AdbCredentialCache does, restoring the agent's
    own at exit. Returns an error message, or ""."""
    global _keys_result
    with _keys_lock:
        if _keys_result is not None:
            return _keys_result
        source = os.environ.get("ADB_VENDOR_KEYS", "")
        if not source:
            _keys_result = ""
            return _keys_result
        source_dir = pathlib.Path(source)
        key, pub = source_dir / "adbkey", source_dir / "adbkey.pub"
        if not (key.is_file() and pub.is_file()):
            _keys_result = f"adbkey and adbkey.pub not found in {source_dir} (from ADB_VENDOR_KEYS)."
            return _keys_result
        local = pathlib.Path.home() / ".android"
        local.mkdir(parents=True, exist_ok=True)
        restored = threading.Event()

        def restore() -> None:
            with _key_files_lock:
                if not restored.is_set():
                    _adb(adb, "kill-server", timeout=60)
                    _restore_keys()
                    restored.set()
        atexit.register(restore)
        process_manager.register_abort_hook(restore)
        with _key_files_lock:
            if restored.is_set():
                _keys_result = "Cancelled before the adb keys were installed."
                return _keys_result
            try:
                # Back up before the sentry, so _restore_keys never deletes a key it has no backup of.
                sentry = local / _KEY_SENTRY
                if not sentry.exists():
                    for name in ("adbkey", "adbkey.pub"):
                        (local / (name + _KEY_BACKUP_EXT)).unlink(missing_ok=True)  # stale from a failed cleanup
                        if (local / name).exists():
                            shutil.copyfile(local / name, local / (name + _KEY_BACKUP_EXT))
                    sentry.write_text("placeholder")
                shutil.copyfile(key, local / "adbkey")
                shutil.copyfile(pub, local / "adbkey.pub")
            except BaseException as e:
                try:
                    restore()
                except Exception:
                    pass
                if not isinstance(e, Exception):
                    raise
                _keys_result = f"Could not install the adb keys from {source_dir}: {e}"
                return _keys_result
        _adb(adb, "kill-server", timeout=60)
        # As AdbCredentialCache.KillAdbServer: restarting the server can surface spurious device errors for a while.
        time.sleep(15)
        _adb(adb, "start-server", timeout=60)
        _keys_result = ""
        return _keys_result


_connect_lock = threading.Lock()
_connect_errors: Dict[str, str] = {}


def _connect(adb: pathlib.Path, serial: str) -> Optional[str]:
    """Connect adb to the device; returns an error message, or None. A failure is remembered so later batches fail at once."""
    with _connect_lock:
        if serial in _connect_errors:
            return _connect_errors[serial]
        error = _connect_once(adb, serial)
        if error:
            _connect_errors[serial] = error
        return error


def _connect_once(adb: pathlib.Path, serial: str) -> Optional[str]:
    key_error = _install_keys(adb)
    if key_error:
        return key_error
    last = ""
    for _ in range(3):
        connected = _adb(adb, "connect", serial, timeout=60)
        # As TargetDeviceAndroid: let the adb service register the device, "otherwise get an unauthorized".
        time.sleep(5)
        state = _adb(adb, "get-state", serial=serial, timeout=60)
        if state.returncode == 0 and state.stdout.strip() == "device":
            return None
        last = (connected.stdout + connected.stderr + state.stdout + state.stderr).strip()
        # "unauthorized" means the keys weren't accepted: retrying won't help.
        if "unauthorized" in last:
            break
        time.sleep(5)
    keys = os.environ.get("ADB_VENDOR_KEYS")
    if "unauthorized" in last:
        # Our key, not the device: no FailedToConnect marker, so the device isn't reported to Horde as a problem.
        hint = f"the keys from {keys}" if keys else "this agent's own adb key (no -AdbKeys given, so ADB_VENDOR_KEYS is unset)"
        return f"{serial} did not accept {hint} (adb: device unauthorized): {last}"
    return f"{_UNREACHABLE}: could not connect adb to {serial}: {last}"


def _find_apk(executable: pathlib.Path) -> Optional[pathlib.Path]:
    """The APK UBT produced for executable (Engine/Binaries/Android/<Target>)."""
    stem = executable.stem if executable.suffix else executable.name
    apks = [executable.with_name(f"{stem}-arm64.apk"), executable.with_name(f"{stem}.apk"),
            executable.parent / stem / f"{stem}-arm64.apk", *sorted(executable.parent.glob(f"{stem}*.apk")),
            *sorted(executable.parent.glob(f"{stem}/*.apk"))]
    return next((a for a in apks if a.is_file() and _apk_is_for(stem, a.name)), None)


def _apk_is_for(stem: str, apk_name: str) -> bool:
    """Whether apk_name is this target and configuration's: a Development stem prefixes other targets' and configurations' APKs."""
    if not apk_name.startswith(stem):
        return True  # in the target's own folder
    rest = apk_name[len(stem):-len(".apk")]
    return rest == "" or (rest.startswith("-") and not rest.startswith(f"-{_PLATFORM}-"))


# The programs' application names (IMPLEMENT_APPLICATION), which the engine uses as the project name; targets add suffixes.
_PROGRAMS = ("VerseTestScriptCmd", "VerseCLR")


def _program_name(executable: pathlib.Path) -> str:
    stem = executable.stem if executable.suffix else executable.name
    return next((name for name in _PROGRAMS if stem.startswith(name)), stem)


def _afs_files_dir(executable: pathlib.Path) -> str:
    """Where the engine looks for its files (GetFileBasePath: UnrealGame/<project>); ^ext/ is the app's external files dir."""
    return f"^ext/UnrealGame/{_program_name(executable)}"


def _files_root(package: str, executable: pathlib.Path) -> str:
    """Where the staged files are on the device (_afs_files_dir as an absolute path)."""
    return f"/storage/emulated/0/Android/data/{package}/files/UnrealGame/{_program_name(executable)}"


def _apk_info(aapt: Optional[pathlib.Path], apk: pathlib.Path) -> tuple[str, str]:
    """(package name, launchable activity) of an APK, from aapt as AndroidPlatform.GetLaunchableActivityName does."""
    stem = apk.stem.split("-")[0]
    package, activity = f"com.epicgames.{stem}", _DEFAULT_ACTIVITY
    if aapt is not None:
        badging = subprocess.run([str(aapt), "dump", "badging", str(apk)], capture_output=True, text=True, errors="replace").stdout
        if (match := re.search(r"package: name='([^']+)'", badging)):
            package = match.group(1)
        if (match := re.search(r"launchable-activity: name='([^']+)'", badging)):
            activity = match.group(1)
    return package, activity


# Plain class, not a dataclass: Dev.py loads this file without registering it as a module, which dataclasses need.
class _Deployment:
    def __init__(self, root: str, lines: List[OutputLine], package: str, activity: str):
        self.root = root          # device directory the staged files are under
        self.lines = lines        # what deploying printed, shown with the first run
        self.package = package    # APK package
        self.activity = activity  # APK launchable activity


# Per device and build: the deployment, or an error, from the first task that ran there.
_deployments: Dict[tuple[str, pathlib.Path], "_Deployment | str"] = {}
_deploy_lock = threading.Lock()
_reported: set[tuple[str, pathlib.Path]] = set()


def _deploy(adb: pathlib.Path, serial: str, executable: pathlib.Path, apk: pathlib.Path) -> "_Deployment | str":
    """Install the APK and push the staged files once per device; later tasks reuse the result."""
    key = (serial, executable)
    with _deploy_lock:
        if key in _deployments:
            return _deployments[key]
        lines: List[OutputLine] = []

        def step(label: str, result: subprocess.CompletedProcess) -> bool:
            lines.append(OutputLine.from_stream('out', f"[{label}] {(result.stdout + result.stderr).strip()}"))
            return result.returncode == 0

        stage_dir = ENGINE_DIR / "Saved" / _PLATFORM / _program_name(executable)
        files_dir = _afs_files_dir(executable)
        try:
            count = mirror(staged_files(_PLATFORM, executable), stage_dir)
        except (OSError, ValueError) as e:
            _deployments[key] = f"Could not stage the files for {_PLATFORM}: {e}"
            return _deployments[key]
        lines.append(OutputLine.from_stream('out', f"[stage] {count} files in {stage_dir}"))

        try:
            package, activity = _apk_info(find_aapt(), apk)
        except (OSError, ValueError) as e:
            _deployments[key] = f"Could not read the package of {apk.name}: {e}"
            return _deployments[key]
        afs = find_afs()
        if afs is None:
            _deployments[key] = f"UnrealAndroidFileTool not found under {ENGINE_DIR / 'Binaries' / 'DotNET' / 'Android'}."
            return _deployments[key]
        step("uninstall", _adb(adb, "uninstall", package, serial=serial))
        if not step("install", _adb(adb, "install", "-r", "-g", apk, serial=serial, timeout=900)):
            _deployments[key] = f"Could not install {apk.name} on {serial}.\n" + "\n".join(line.message for line in lines)
            return _deployments[key]
        # Push through AFS so the app owns the files (adb-pushed files belong to the shell user: EACCES for the app).
        step("afs rmdir", _afs(afs, adb, serial, package, "rmdir", files_dir))
        step("afs mkdir", _afs(afs, adb, serial, package, "mkdir", files_dir))
        if not step("afs push", _afs(afs, adb, serial, package, "push", stage_dir, files_dir, timeout=1800)):
            _deployments[key] = f"Could not push the staged files to {serial} through AFS.\n" + "\n".join(line.message for line in lines)
            return _deployments[key]
        # Check the push landed where the engine looks.
        probe = "Engine/Config/BaseEngine.ini"
        found = _afs(afs, adb, serial, package, "fileexists", f"{files_dir}/{probe}")
        lines.append(OutputLine.from_stream('out', f"[afs fileexists {files_dir}/{probe}] {(found.stdout + found.stderr).strip()}"))
        if _afs_answer(found) is not True:
            _deployments[key] = f"AFS push reported success but {probe} is not on {serial}.\n" + "\n".join(line.message for line in lines)
            return _deployments[key]
        deployment = _Deployment(_files_root(package, executable), lines, package, activity)
        _deployments[key] = deployment
        return deployment


def _device_path(root: str, path: pathlib.Path) -> str:
    if not is_staged(path):
        raise ValueError(f"{path} is not staged for the device; only Verse sources and test-directory JSON files are.")
    return f"{root}/{relative_to_ue(path)}"


def _failed(message: str) -> TaskResult:
    return TaskResult(TaskStatus.FAILED, return_code=1, output_lines=[OutputLine.from_stream('err', message)])


def _run_apk(adb: pathlib.Path, serial: str, deployment: _Deployment, program_args: List[str], timeout_seconds: int) -> TaskResult:
    package = deployment.package
    # TestActivity logs its command line, so this token finds the process this launch ran in.
    token = f"-DevPyRun={uuid.uuid4().hex}"
    command_line = " ".join([f"-VerseBaseDir={deployment.root}/Engine/Binaries/{_PLATFORM}/", PRINT_EXIT_CODE_ARG, token, *program_args])
    afs = find_afs()
    assert afs is not None  # checked by _deploy
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
        f.write(command_line)
        command_file = f.name
    try:
        # Where TestActivity reads its command line.
        project = package.rsplit(".", 1)[-1]
        _afs(afs, adb, serial, package, "mkdir", f"^ext/UnrealGame/{project}")
        pushed = _afs(afs, adb, serial, package, "push", command_file, f"^ext/UnrealGame/{project}/UECommandLine.txt")
    finally:
        os.unlink(command_file)
    if pushed.returncode != 0:
        return TaskResult(TaskStatus.FAILED, return_code=1, output_lines=[OutputLine.from_stream(
            'err', f"Could not write UECommandLine.txt through AFS: {(pushed.stdout + pushed.stderr).strip()}")])

    cleared = _adb(adb, "logcat", "-c", serial=serial)
    if cleared.returncode != 0:
        return _failed(f"Could not clear logcat on {serial}: {(cleared.stdout + cleared.stderr).strip()}")
    started = _adb(adb, "shell", "am", "start", "-W", "-S", "-n", f"{package}/{deployment.activity}", serial=serial)
    start_output = (started.stdout + started.stderr).strip()
    lines = [OutputLine.from_stream('out', f"[am start] {start_output}")]
    result = TaskResult(TaskStatus.FAILED, return_code=1, output_lines=lines)
    if started.returncode != 0 or "Error" in start_output:
        lines.append(OutputLine.from_stream('err', f"Could not start {package} on {serial}."))
        return result
    deadline = time.monotonic() + timeout_seconds
    pid = ""
    timed_out = False
    while True:
        final = time.monotonic() >= deadline
        polled = _adb(adb, "shell", "pidof", package, serial=serial, timeout=60)
        # Only an empty answer means it exited; an adb error (offline, timeout) says nothing.
        if not polled.stdout.strip() and not polled.stderr.strip():
            break
        pid = pid or next((p for p in polled.stdout.split() if p.isdigit()), "")
        if final:
            timed_out = True
            break
        time.sleep(max(0.0, min(5.0, deadline - time.monotonic())))
    if timed_out:
        _adb(adb, "shell", "am", "force-stop", package, serial=serial)
    log = _adb(adb, "logcat", "-d", "-s", "UE", "debug", "Debug", "DEBUG", "-v", "raw", serial=serial, timeout=300)
    lines += [OutputLine.from_stream('out', line) for line in log.stdout.splitlines()]
    if timed_out:
        lines.append(OutputLine.from_stream('err', f"{package} did not exit within {timeout_seconds} s; stopped it."))
        return result
    # The run may end before the first poll: ActivityManager's start lines name the other candidates.
    system_log = _adb(adb, "logcat", "-d", "-b", "system", "-v", "raw", serial=serial, timeout=300).stdout
    candidates = dict.fromkeys([pid, *re.findall(rf"Start proc (\d+):{re.escape(package)}/", system_log)])
    own = ""
    for candidate in filter(None, candidates):
        candidate_log = _adb(adb, "logcat", "-d", "--pid", candidate, "-v", "raw", serial=serial, timeout=300).stdout
        if token in candidate_log:
            own = candidate_log
            break
    if not own:
        lines.append(OutputLine.from_stream('err', f"No process of {package} logged this run's command line, so no exit code can be trusted."))
        return result
    # The program's own -PrintExitCode line goes to stdout, which logcat doesn't get.
    codes = [int(m.group(1)) for line in own.splitlines() if (m := _ACTIVITY_EXIT_CODE.search(line))]
    if not codes:
        result.output_lines.append(OutputLine.from_stream('err', "The program did not report an exit code (it crashed, or never started on the device)."))
        return result
    result.return_code = codes[-1]
    result.status = TaskStatus.SUCCEEDED if codes[-1] == 0 else TaskStatus.FAILED
    return result


def _run_on_android(device: str, args: Sequence[str | os.PathLike[str]], *, timeout_seconds: int) -> TaskResult:
    """Run args[0] (an Android build of VerseTestScriptCmd or VerseCLR) on the device at device, with path args as the device sees them."""
    executable, *program_args = args
    executable = pathlib.Path(executable)
    serial = _serial(device)
    adb = find_adb()
    if process_manager.is_dry_run():
        # Shows the command line the app would get, with the device paths (package as UBT names it by default).
        root = _files_root(f"com.epicgames.{executable.stem if executable.suffix else executable.name}", executable)
        try:
            kit_args = [kit_argument(a, lambda p: _device_path(root, p)) for a in program_args]
        except ValueError as e:
            return _failed(str(e))
        return process_manager.run_subprocess([adb or "adb", "-s", serial, "shell", "am", "start", "<TestActivity>", "#",
                                               f"-VerseBaseDir={root}/Engine/Binaries/{_PLATFORM}/", PRINT_EXIT_CODE_ARG, *kit_args],
                                              timeout_seconds=timeout_seconds)
    if adb is None:
        return _failed("adb not found; set ANDROID_HOME to an Android SDK with platform-tools.")

    apk = _find_apk(executable)
    if apk is None:
        return _failed(f"No APK for {executable.name} next to {executable}: UBT builds Android programs as an APK.")
    error = _connect(adb, serial)
    if error:
        return _failed(error)
    deployment = _deploy(adb, serial, executable, apk)
    if isinstance(deployment, str):
        return _failed(deployment)
    try:
        kit_args = [kit_argument(a, lambda p: _device_path(deployment.root, p)) for a in program_args]
    except ValueError as e:
        return _failed(str(e))

    result = _run_apk(adb, serial, deployment, kit_args, timeout_seconds)
    with _deploy_lock:
        if (serial, executable) not in _reported:
            _reported.add((serial, executable))
            result.output_lines[:0] = deployment.lines
    return result


def register() -> List[DevkitPlatform]:
    return [DevkitPlatform(_PLATFORM, "android", "", "needs the Android SDK (adb, aapt)",
                           lambda device, args, timeout_seconds: _run_on_android(device, args, timeout_seconds=timeout_seconds),
                           installs_package=True)]
