# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import os
import shutil
import subprocess
import unrealcmd

#-------------------------------------------------------------------------------
# The tool installs and runs itself via its own launcher script; just pick the
# right one for the host and hand off to it rather than reimplementing its
# venv/pip bootstrap.
def _get_script(ue_context):
    tool_dir = ue_context.get_engine().get_dir() / "Extras/UnrealRemoteConsole"
    return tool_dir / ("ue_remote_console.bat" if os.name == "nt" else "ue_remote_console.sh")

#-------------------------------------------------------------------------------
# No ushell precedent for spawning a new terminal on Linux; try common
# emulators in turn and let the caller fall back to attached mode if none
# are found.
_linux_terminals = (
    ("x-terminal-emulator", "-e"),
    ("gnome-terminal", "--"),
    ("konsole", "-e"),
    ("xterm", "-e"),
)

def _launch_detached_mac(script, args):
    import shlex
    shell_cmd = " ".join(shlex.quote(str(x)) for x in (script, *args))
    apple_script = f'tell application "Terminal"\nactivate\ndo script "{shell_cmd}"\nend tell'
    subprocess.Popen(("osascript", "-e", apple_script))
    return True

def _launch_detached_linux(script, args):
    for term, sep in _linux_terminals:
        if shutil.which(term):
            subprocess.Popen((term, sep, str(script), *(str(x) for x in args)))
            return True
    return False

#-------------------------------------------------------------------------------
class RemoteConsole(unrealcmd.Cmd):
    """ Launches UnrealRemoteConsole to send commands to a running Unreal
    instance. """
    detached          = unrealcmd.Opt(False, "Spawn UnrealRemoteConsole in a separate terminal instead of this ushell session")
    platform          = unrealcmd.Arg("", "Platform to target, passed to UnrealRemoteConsole as --platform (e.g. 'xb1'); leave empty to auto-detect")
    command           = unrealcmd.Arg("", "Single console command to run, passed to UnrealRemoteConsole as -c (e.g. 'stat unit')")
    remoteconsoleargs = unrealcmd.Arg([str], "Arguments forwarded to UnrealRemoteConsole after '--' (e.g. --host, --port, -c)")

    def _get_script(self):
        return _get_script(self.get_unreal_context())

    def main(self):
        script = self._get_script()
        if not script.is_file():
            self.print_error(f"Unable to find '{script}'")
            return False

        args = self.args.remoteconsoleargs
        if self.args.command:
            args = ("-c", self.args.command, *args)
        if self.args.platform:
            args = ("--platform", self.args.platform, *args)

        if self.args.detached:
            os_name = self.get_os_name()
            if os_name == "nt":
                cmd = self.get_exec_context().create_runnable(script, *args)
                cmd.launch(new_term=True)
                return True
            if os_name == "mac":
                return _launch_detached_mac(script, args)
            if os_name == "linux" and _launch_detached_linux(script, args):
                return True

            self.print_warning("No supported terminal emulator found; running attached instead")

        cmd = self.get_exec_context().create_runnable(script, *args)
        return cmd.run() == 0
