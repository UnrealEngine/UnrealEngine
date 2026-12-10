// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: %python %S/Inputs/WriteLongCommandLine.py %t.rsp
// RUN: clang++ --target=x86_64-pc-windows-msvc -g -gcodeview -c -o %t.long.obj @%t.rsp %s
// RUN: llvm-pdbutil dump -types %t.long.obj | FileCheck --check-prefix=LONG %s %filecheck_options
// RUN: clang++ --target=x86_64-pc-windows-msvc -g -gcodeview -c -o %t.short.obj %s
// RUN: llvm-pdbutil dump -types %t.short.obj | FileCheck --check-prefix=SHORT %s %filecheck_options

// A recorded command line too long for a single CodeView record is split into
// LF_STRING_ID chunks that an LF_SUBSTR_LIST gathers. The LF_STRING_ID that
// LF_BUILDINFO names refers to that list and carries the trailing chunk, so the
// command line is recorded to its end rather than truncated at the record
// limit.

// LONG: 0x[[#%X,SUBSTRLIST:]] | LF_SUBSTR_LIST
// LONG: 0x[[#%X,COMMANDLINE:]] | LF_STRING_ID {{.*}} ID: 0x[[#%X,SUBSTRLIST]],
// LONG-SAME: EPIC_CLANG_COMMAND_LINE_TAIL=1
// LONG: | LF_BUILDINFO
// LONG: 0x[[#%X,COMMANDLINE]]:

// A command line that fits in one record is a single LF_STRING_ID that names no
// substring list.

// SHORT-NOT: LF_SUBSTR_LIST
// SHORT: LF_STRING_ID {{.*}} ID: <no type>, String: "-cc1"

int MyFunction()
{
    return 42;
}
