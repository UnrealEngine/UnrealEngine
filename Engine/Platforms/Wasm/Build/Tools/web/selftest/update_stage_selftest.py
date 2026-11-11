"""Self-test of update_stage_binaries.py: a fake project and stage in a temporary folder, no engine, no browser.

  python -I update_stage_selftest.py

Checks: an unchanged build is a no-op; a rebuilt module is copied, its stale .br removed and its wasm-cache.json entry
(size, sha1, no br) rewritten, with every other entry and the file's layout left alone; a second run is a no-op; a built
file of the stage's configuration that the stage does not list is exit 1 and changes nothing, even with another file
rebuilt; other configurations' files (<Game>-Wasm-Shipping.js) are ignored, and a Shipping stage updates only those; a
stage binary the build lacks is exit 1 and changes nothing; a folder with no wasm-cache.json is exit 2 and says to
package it first, and gets no lock file beside it, nor does one that does not exist or a drive root; while another
process holds the stage's lock (stage_lock.py) a run waits for it (stage_lock.WAIT_S), then is exit 3, names the lock
file and changes nothing, also when that process has removed the stage's lists (a restage), and beside a holder that
takes an exclusive lock on the same byte with the operating system's own calls, without stage_lock.py, while a holder
that lets it go within the wait does not refuse it; a failed lock is sorted as UAT sorts it (only a lock another process
holds refuses), and where the lock call fails for another reason (EACCES among them) the tools go on without the lock
and say so; a folder given by its 8.3 short name names its long name's lock file; a lock file is never written (one that
holds another program's data, or a file an open reaches through a link, is left as it was); on Windows a program that
reads the lock file and lets no one write it opens it while a tool holds the lock; UAT's StageLockByte, lock file, lock
errors and wait are stage_lock's.
"""

from __future__ import annotations

import errno
import hashlib
import io
import json
import os
import re
import stat
import subprocess
import sys
import tempfile
from contextlib import redirect_stderr
from pathlib import Path

TOOL = Path(__file__).resolve().parent.parent / "update_stage_binaries.py"
sys.path.insert(0, str(TOOL.parent))
import stage_lock  # noqa: E402


def sha1(data: bytes) -> str:
    return hashlib.sha1(data).hexdigest()


def run(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, "-I", "-B", str(TOOL), *args], capture_output=True, text=True, timeout=300)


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

        # a holder that lets the lock go within stage_lock.WAIT_S (as Windows may show a lock a moment after its process ends)
        brief = ("import sys, time\nsys.path.insert(0, sys.argv[1])\nimport stage_lock\n"
                 "with stage_lock.hold(sys.argv[2]):\n    print('held', flush=True)\n    time.sleep(1)\n")
        holder = subprocess.Popen([sys.executable, "-I", "-B", "-c", brief, str(TOOL.parent), str(stage)], stdout=subprocess.PIPE, text=True)
        try:
            said = holder.stdout.readline().strip()
            result = run("--project", project, "--stage", str(stage))
        finally:
            holder.wait()
        check("beside a holder that lets the lock go within the wait, a run waits for it and goes on",
              said == "held" and result.returncode == 0 and "already has this build" in result.stdout,
              f"holder said {said!r}, exit {result.returncode}: {result.stderr}")

        # a holder that takes an exclusive lock on the byte UAT locks (WasmPlatform.Automation.cs HoldFolderLock), with the
        # operating system's own calls and without stage_lock.py (on Windows msvcrt.locking, which calls LockFile)
        uat_like = ("import os, sys, time\n"
                    "fd = os.open(sys.argv[1] + '.lock', os.O_RDWR | os.O_CREAT | getattr(os, 'O_BINARY', 0))\n"
                    "if os.name == 'nt':\n    import msvcrt\n    os.lseek(fd, 1 << 30, 0)\n    msvcrt.locking(fd, msvcrt.LK_NBLCK, 1)\n"
                    "else:\n    import fcntl\n    fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)\n"
                    "print('held', flush=True)\nsys.stdin.read()\n")
        holder = subprocess.Popen([sys.executable, "-I", "-B", "-c", uat_like, str(stage)], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True)
        try:
            said = holder.stdout.readline().strip()
            result = run("--project", project, "--stage", str(stage))
        finally:
            holder.kill()
            holder.wait()
        check("beside a holder of an exclusive OS lock on UAT's byte (no stage_lock.py), a run is exit 3", said == "held" and result.returncode == 3,
              f"holder said {said!r}, exit {result.returncode}: {result.stderr}")

        # a folder where the lock file goes (UAT makes one for an -archive folder at that path): refused, as UAT refuses it
        os.replace(root / "Stage" / "Wasm.lock", root / "Stage" / "Wasm.lock.saved")
        (root / "Stage" / "Wasm.lock").mkdir()
        result = run("--project", project, "--stage", str(stage))
        check("a folder at the lock file's path is refused (exit 3), naming it, and changes nothing",
              result.returncode == 3 and "is a folder" in result.stderr and "remove it" in result.stderr,
              f"exit {result.returncode}: {result.stderr}")
        (root / "Stage" / "Wasm.lock").rmdir()
        os.replace(root / "Stage" / "Wasm.lock.saved", root / "Stage" / "Wasm.lock")

        listed_before = cache.read_text(encoding="utf-8")
        (built / "GameGame.wasm").write_bytes(b"\0asm built while another writer holds the stage")
        with stage_lock.hold(stage):   # this process; the tool runs as another
            result = run("--project", project, "--stage", str(stage))
        check("while another process holds the stage's lock, a run is exit 3, names the lock file and changes nothing",
              result.returncode == 3 and ".lock is held" in result.stderr
              and (staged / "GameGame.wasm").read_bytes() == new_wasm and cache.read_text(encoding="utf-8") == listed_before,
              f"exit {result.returncode}: {result.stderr}")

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

        unpackaged = root / "Stage" / "Unpackaged"
        unpackaged.mkdir()
        result = run("--project", project, "--stage", str(unpackaged))
        check("a folder with no wasm-cache.json is exit 2, says to package it first and gets no lock file",
              result.returncode == 2 and "package it first" in result.stderr and not (root / "Stage" / "Unpackaged.lock").exists(),
              f"exit {result.returncode}: {result.stderr}")
        with stage_lock.hold(unpackaged):   # another command restaging it: no lists, its lock file there
            result = run("--project", project, "--stage", str(unpackaged))
        check("a folder without lists whose lock another process holds is exit 3 and names its lock file (a restage)",
              result.returncode == 3 and ".lock is held" in result.stderr, f"exit {result.returncode}: {result.stderr}")
        gone = root / "Stage" / "Gone"   # a stage UAT's clean stage has removed while it restages it (its lock held)
        with stage_lock.hold(gone):
            result = run("--project", project, "--stage", str(gone))
        check("a stage whose folder is gone while another process holds its lock is exit 3 and names its lock file",
              result.returncode == 3 and ".lock is held" in result.stderr, f"exit {result.returncode}: {result.stderr}")
        locked_stage = root / "Stage" / "ReadOnlyLock"   # a lock file no one can write still locks (opened to read)
        locked_stage.mkdir()
        write_cache(locked_stage / "wasm-cache.json", [])
        read_only = root / "Stage" / "ReadOnlyLock.lock"
        read_only.write_bytes(b"")
        os.chmod(read_only, stat.S_IREAD)
        try:
            with stage_lock.hold(locked_stage):
                result = run("--project", project, "--stage", str(locked_stage))
        finally:
            os.chmod(read_only, stat.S_IREAD | stat.S_IWRITE)
        check("a lock file no one can write still locks: a run beside its holder is exit 3", result.returncode == 3,
              f"exit {result.returncode}: {result.stderr}")
        result = run("--project", project, "--stage", str(root / "Stage" / "Missing"))
        check("a folder that does not exist is exit 2, with no lock file made beside it",
              result.returncode == 2 and not (root / "Stage" / "Missing.lock").exists(), f"exit {result.returncode}: {result.stderr}")
        anchor = Path(Path(os.path.realpath(temp)).anchor)   # a drive root (of the real path: TEMP may be on a subst drive)
        result = run("--project", project, "--stage", str(anchor))
        check("a drive root that is no stage is exit 2 and gets no lock file",
              result.returncode == 2 and not os.path.exists(str(anchor) + ".lock"), f"exit {result.returncode}: {result.stderr}")

        # a failed lock is sorted as UAT sorts it (IsLockConflict): only a lock another process holds refuses; any other
        # failure is a file system that cannot lock, and the tools go on without the lock (EACCES too, which a security
        # policy gives for a lock it denies, and the Linux SMB client for a held one)
        if os.name == "nt":
            import ctypes
            held = [ctypes.WinError(stage_lock.ERROR_LOCK_VIOLATION)]
            others = [ctypes.WinError(code) for code in (1, 21, 50, 167)]   # invalid function, not ready, not supported, lock failed
        else:
            held = [BlockingIOError(errno.EWOULDBLOCK, "held")]
            others = [OSError(errno.ENOLCK, "no locks"), OSError(errno.EINVAL, "invalid"), PermissionError(errno.EACCES, "denied")]
        check("a lock another process holds is sorted as held, every other lock failure as no lock to be had",
              all(stage_lock._is_held(error) for error in held) and not any(stage_lock._is_held(other) for other in others),
              str([*held, *others]))

        def cannot_lock(fd: int) -> None:
            raise others[-1]

        real_lock, went_on, said = stage_lock._lock, False, io.StringIO()
        stage_lock._lock = cannot_lock
        try:
            with redirect_stderr(said), stage_lock.hold(root / "Stage" / "NoLocks"):
                went_on = True
        finally:
            stage_lock._lock = real_lock
        check("where the lock call fails for another reason, the tools go on without the lock and say so",
              went_on and "going on without the lock" in said.getvalue(), said.getvalue())
        # Windows: a folder given by its 8.3 short name names the lock file UAT names for it (.NET's Path.GetFullPath expands
        # short names), so a tool and UAT given that spelling share one lock
        if os.name == "nt":
            import ctypes
            from ctypes import wintypes
            long_dir = root / "Stage" / "LongFolderNameOfAStage"
            long_dir.mkdir()
            get_short = ctypes.WinDLL("kernel32", use_last_error=True).GetShortPathNameW
            get_short.argtypes, get_short.restype = [wintypes.LPCWSTR, wintypes.LPWSTR, wintypes.DWORD], wintypes.DWORD
            buffer = ctypes.create_unicode_buffer(32768)
            short = buffer.value if get_short(str(long_dir), buffer, len(buffer)) else str(long_dir)
            if os.path.basename(short) != long_dir.name:
                check("a folder given by its 8.3 short name names the lock file of its long name, as UAT names it",
                      stage_lock.lock_path(short) == stage_lock.lock_path(long_dir)
                      and stage_lock.lock_path(short).name == long_dir.name + ".lock" and "~" not in str(stage_lock.lock_path(short)),
                      f"{short}: {stage_lock.lock_path(short)} vs {stage_lock.lock_path(long_dir)}")
                taken, expected = stage_lock.stage_path(short), stage_lock.stage_path(long_dir)
                long_dir.rmdir()   # gone, as a restage's clean leaves the stage for a moment
                check("the long name a tool takes once at its start (stage_path) still names that lock file once the folder is gone, "
                      "as the short name then no longer does",
                      taken == expected and stage_lock.lock_path(taken) == stage_lock.lock_path(expected)
                      and stage_lock.lock_path(short) != stage_lock.lock_path(taken),
                      f"{taken} vs {expected}; the short name now names {stage_lock.lock_path(short)}")
            else:
                print(f"SKIP 8.3 short names: this volume makes none ({short})")
        # on Windows the holder's handle is opened to read, so a program that reads the lock file and lets no one write it
        # (a copy of the folder, .NET File.ReadAllBytes) opens it while the lock is held, as UAT's holder allows too
        if os.name == "nt":
            import ctypes
            from ctypes import wintypes
            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD,
                                             wintypes.DWORD, wintypes.HANDLE]
            kernel32.CreateFileW.restype = ctypes.c_void_p
            kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
            readable, error = False, 0
            with stage_lock.hold(root / "Stage" / "Readable"):
                # GENERIC_READ, FILE_SHARE_READ only, OPEN_EXISTING
                handle = kernel32.CreateFileW(str(root / "Stage" / "Readable.lock"), 0x80000000, 0x1, None, 3, 0, None)
                error = ctypes.get_last_error()
                readable = handle not in (None, ctypes.c_void_p(-1).value)
                if readable:
                    kernel32.CloseHandle(handle)
            check("a program that reads the lock file and lets no one write it opens it while a tool holds the lock",
                  readable, f"error {error}")

        # the lock file is never read or written, only locked: one that holds another program's data is left as it was
        foreign = root / "Stage" / "Foreign"
        foreign.mkdir()
        write_cache(foreign / "wasm-cache.json", [])
        (root / "Stage" / "Foreign.lock").write_bytes(b"another program's data\n")
        with stage_lock.hold(foreign):
            pass
        result = run("--project", project, "--stage", str(foreign))
        check("a lock file is left as it was (here another program's data), by a holder and by a run",
              result.returncode != 3 and (root / "Stage" / "Foreign.lock").read_bytes() == b"another program's data\n"
              and not list((root / "Stage").glob("Foreign.lock.*")), f"exit {result.returncode}: {result.stderr}")
        # an open that reaches another file (a link put at the lock path, which the open follows) leaves that file as it was
        victim = root / "victim.txt"
        victim.write_bytes(b"not a lock file\n")
        raced = root / "Stage" / "Raced"
        (root / "Stage" / "Raced.lock").write_bytes(b"")
        real_open = os.open

        def open_elsewhere(path, *args, **kwargs):
            return real_open(str(victim) if str(path).endswith("Raced.lock") else path, *args, **kwargs)

        os.open = open_elsewhere
        try:
            with stage_lock.hold(raced):
                pass
        finally:
            os.open = real_open
        check("an open that reaches another file than the lock file leaves that file as it was",
              victim.read_bytes() == b"not a lock file\n", repr(victim.read_bytes()))

    # UAT takes the same lock (WasmPlatform.Automation.cs HoldFolderLock): on Windows both lock one byte of the file
    uat = TOOL.parents[3] / "Source" / "Programs" / "AutomationTool" / "WasmPlatform.Automation.cs"
    if uat.is_file():
        source = uat.read_text(encoding="utf-8")
        found = re.search(r"const long StageLockByte = 1L << (\d+);", source)
        check("UAT's StageLockByte is stage_lock.OFFSET", found is not None and 1 << int(found.group(1)) == stage_lock.OFFSET, str(uat))
        lock_suffix = re.search(r'LockFileOf\(DirectoryReference Folder\) => new FileReference\(\$"\{[^"]*\}(\.[A-Za-z]+)"\);', source)
        check("UAT names the same lock file (LockFileOf, stage_lock.lock_path)", lock_suffix is not None
              and stage_lock.lock_path(Path("Stage")).name == "Stage" + lock_suffix.group(1), str(uat))
        codes = re.search(r"const int ErrorLockViolation = (\d+), EWouldBlockLinux = (\d+), EWouldBlockMac = (\d+);", source)
        own = {"linux": 2, "darwin": 3}.get(sys.platform)
        check("UAT sorts a held lock by the same errors (IsLockConflict, stage_lock._is_held)", codes is not None
              and int(codes.group(1)) == stage_lock.ERROR_LOCK_VIOLATION
              and (own is None or int(codes.group(own)) == errno.EWOULDBLOCK), str(uat))
        waits = re.search(r"const int StageLockWaitMs = (\d+), StageLockWaitStepMs = (\d+);", source)
        check("UAT waits for a held lock as long and as often as the tools (StageLockWaitMs, stage_lock.WAIT_S)", waits is not None
              and int(waits.group(1)) == round(stage_lock.WAIT_S * 1000) and int(waits.group(2)) == round(stage_lock.WAIT_STEP_S * 1000),
              str(uat))
    else:
        print(f"SKIP UAT's StageLockByte and lock file against stage_lock's: no UAT source at {uat}")

    print("ALL PASS" if not failures else f"{len(failures)} FAILED")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
