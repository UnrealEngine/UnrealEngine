# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Writes a compile_commands.json into the given directory with a single entry,
# so that a test can run clangd on a source file under a command line of its
# choosing.
#
# Usage: WriteCompileCommands.py <output directory> <source file> <command...>

import json
import os
import sys

OutputDir, Source, *Command = sys.argv[1:]
os.makedirs(OutputDir, exist_ok=True)
with open(os.path.join(OutputDir, "compile_commands.json"), "w") as File:
    json.dump([{"directory": OutputDir, "file": Source, "arguments": Command + [Source]}], File)
