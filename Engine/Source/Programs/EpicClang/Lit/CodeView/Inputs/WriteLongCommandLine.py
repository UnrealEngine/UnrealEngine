# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"""Writes a clang response file holding enough options that the command line
clang records in an object file exceeds a single CodeView record. The last
option written is a marker, so a test can check whether the recorded command
line reaches its end."""

import sys

# The target is comfortably more than the 64 KB that one CodeView record holds,
# so the recorded command line needs at least two of them.
TARGET_BYTES = 100 * 1024

with open(sys.argv[1], "w") as response_file:
    written = 0
    index = 0
    while written < TARGET_BYTES:
        option = "-DEPIC_CLANG_COMMAND_LINE_PAD_%06d=1\n" % index
        response_file.write(option)
        written += len(option)
        index += 1
    response_file.write("-DEPIC_CLANG_COMMAND_LINE_TAIL=1\n")
