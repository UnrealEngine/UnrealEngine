# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import os
import shutil
from pathlib import Path

#-------------------------------------------------------------------------------
class Debugger(object):
    """ Debugs with the RAD Debugger (USHELL_DEBUGGER=rad). The binary is looked
    for at $USHELL_RADDBG, then the copy in Engine/Binaries, then on the PATH. """

    def __init__(self, ue_context):
        self._ue_context = ue_context

    def _find_bin(self):
        if override := os.getenv("USHELL_RADDBG"):
            override = Path(override)
            if not override.is_file():
                raise EnvironmentError(f"USHELL_RADDBG points to a missing file '{override}'")
            return override

        if engine := self._ue_context.get_engine():
            candidate = engine.get_dir() / "Binaries/Win64/RadDebugger/x64/raddbg.exe"
            if candidate.is_file():
                return candidate

        if on_path := shutil.which("raddbg"):
            return Path(on_path)

        raise EnvironmentError("Unable to find raddbg.exe (set USHELL_RADDBG to its path)")

    def debug(self, exec_context, cmd, *args):
        # Launching under raddbg debugs from the first instruction. Everything
        # after '--' is the target's command line. raddbg selects a command line
        # target, which disables every other target, so '--auto_run' only
        # launches this one.
        bin_path = self._find_bin()
        print("Launching under RAD Debugger:", bin_path)
        runnable = exec_context.create_runnable(str(bin_path), "--auto_run", "--", str(cmd), *args)
        runnable.launch()
        return True

    def attach(self, pid, transport=None, host_ip=None):
        if transport and transport != "Default":
            print("RAD Debugger only supports attaching to local processes")
            return False

        # raddbg has no explicit attach option. The JIT debugger arguments are
        # used instead, a non-zero --jit_addr is what enables the attach. The
        # process is left halted once attached, continue it with F5.
        bin_path = self._find_bin()
        if _is_debugged(pid):
            print(f"Process {pid} already has a debugger attached")
            return False

        print("Attaching RAD Debugger to", pid)
        import subprocess
        raddbg = subprocess.Popen((str(bin_path), f"--jit_pid:{pid}", "--jit_addr:1"))

        # raddbg gives no result for the attach, so wait for the process to
        # report a debugger, giving up if raddbg exits or it takes too long.
        # Windows can say a debugger is attached but not which one. The process
        # had none a moment ago, so the one that appears is taken to be raddbg.
        import time
        until = time.monotonic() + _ATTACH_TIMEOUT_S
        while time.monotonic() < until:
            if _is_debugged(pid):
                print("The process stops once attached, F5 in raddbg to continue")
                return True
            if raddbg.poll() is not None:
                print(f"RAD Debugger exited before attaching to {pid}")
                return False
            time.sleep(0.25)

        # raddbg is left running rather than killed. It leaves Windows' kill on
        # exit on, so killing it just as it attaches would end the target too,
        # and a late attach only means the debugger shows up after all.
        print(f"RAD Debugger did not attach to {pid} within {_ATTACH_TIMEOUT_S}s,"
              " it is still running and may attach later")
        return False



#-------------------------------------------------------------------------------
_ATTACH_TIMEOUT_S = 30

def _is_debugged(pid):
    """ True when a debugger is attached to process 'pid'. """
    import ctypes
    from ctypes import wintypes

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel32.CheckRemoteDebuggerPresent.argtypes = (wintypes.HANDLE, ctypes.POINTER(wintypes.BOOL))
    kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)

    PROCESS_QUERY_INFORMATION = 0x0400
    handle = kernel32.OpenProcess(PROCESS_QUERY_INFORMATION, False, int(pid))
    if not handle:
        return False

    try:
        present = wintypes.BOOL(False)
        if not kernel32.CheckRemoteDebuggerPresent(handle, ctypes.byref(present)):
            return False
        return bool(present.value)
    finally:
        kernel32.CloseHandle(handle)
