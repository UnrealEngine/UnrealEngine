# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import os
import re

#-------------------------------------------------------------------------------
def get_wine():
    """ The Wine binary to use; $USHELL_WINE overrides the default """
    return os.getenv("USHELL_WINE", "wine")

def to_wine_path(path):
    """ Converts an absolute POSIX path to the Z: drive form Wine exposes it as """
    return "Z:" + str(path).replace("/", "\\")

def wineify_arg(arg):
    """ Rewrites absolute POSIX paths in a command line argument (either the whole
    argument or the value part of a -Key=value pair) to their Wine Z: form. """
    arg = str(arg)
    return re.sub(r'(^|=)("?)(/[^"=]+)', lambda m: m.group(1) + m.group(2) + to_wine_path(m.group(3)), arg)

def get_wineserver_prestart_lines(engine_dir):
    """ Shell lines that start a persistent wineserver with UBA's affinity shim
    preloaded, if the shim has been built. wineserver pins every thread (and every
    process spawned through Wine) to CPUs 0-63 on hosts with more than 64 logical
    CPUs; the shim widens that back to all CPUs. Only needed on such hosts, and only
    takes effect if wineserver is not already running without it. """
    if os.cpu_count() <= 64:
        return ()
    shim = engine_dir / "Binaries/Win64/UnrealBuildAccelerator/x64/UbaWineServerAffinity.so"
    if not shim.is_file():
        return ()
    return (
        "# Start wineserver with UBA's affinity shim so Wine threads are not pinned to CPUs 0-63",
        "if ! pgrep -x wineserver >/dev/null 2>&1; then",
        f'    LD_PRELOAD="{shim}" wineserver -p',
        "fi",
    )

def check_wine_host():
    """ Raises if Wine makes no sense on this host """
    if os.name == "nt":
        raise EnvironmentError("--wine is only applicable on non-Windows hosts")

def use_wine(exec_context):
    """ Everything launched from 'exec_context' from here on runs as a Windows
    process under Wine; absolute POSIX paths in arguments are translated to their
    Z: form and the environment is adjusted so Unreal finds its way around. """
    check_wine_host()

    env = exec_context.get_env()
    if env.get("WINEDEBUG") is None:
        env["WINEDEBUG"] = "-all"

    # Unreal's tools look for AutoSDK's HostWin64/ when hosted on Windows and
    # need the root in Windows form (c.f. Build/BatchFiles/RunWineUAT.sh)
    sdks_root = env.get("UE_SDKS_ROOT") or os.getenv("UE_SDKS_ROOT")
    if sdks_root and sdks_root.startswith("/"):
        env["UE_SDKS_ROOT"] = to_wine_path(sdks_root.rstrip("/"))

    exec_context.set_wrapper(get_wine(), arg_filter=wineify_arg)
