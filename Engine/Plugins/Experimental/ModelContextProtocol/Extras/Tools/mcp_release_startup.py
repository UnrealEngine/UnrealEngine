# Copyright Epic Games, Inc. All Rights Reserved.
"""Editor start-up helper for mcp_release_check.py (UE 5.9, MCP-26 checks of MCP-10/11/14).

Passed to the editor as a Python start-up script. Reads two environment variables:
  UE59_MCP_STOP_FILE   when this file appears, the editor quits cleanly (nothing has to kill a process tree)
  UE59_MCP_GENCONFIG   "1": once this editor's MCP server is listening, run "ModelContextProtocol.GenerateClientConfig All"
"""
import json
import os

import unreal

_STOP = os.environ.get("UE59_MCP_STOP_FILE", "")
_GENCONFIG = os.environ.get("UE59_MCP_GENCONFIG") == "1"
_generated = False


def _record_exists():
    base = os.environ.get("LOCALAPPDATA", "")
    path = os.path.join(base, "UnrealEngine", "Instances", "%d.json" % os.getpid())
    try:
        with open(path, encoding="utf-8-sig") as f:
            return bool(json.load(f).get("mcpUrl"))
    except (OSError, ValueError):
        return False


def _tick(_delta):
    global _generated
    if _GENCONFIG and not _generated and _record_exists():
        _generated = True
        unreal.SystemLibrary.execute_console_command(None, "ModelContextProtocol.GenerateClientConfig All")
    if _STOP and os.path.exists(_STOP):
        unreal.unregister_slate_post_tick_callback(_handle)
        try:
            os.remove(_STOP)
        except OSError:
            pass
        unreal.SystemLibrary.quit_editor()


_handle = unreal.register_slate_post_tick_callback(_tick)
