// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// HEADER_UNIT_SKIP - Not included directly

#include "trimd/Macros.h"

#ifdef WIN32
TRIMD_IGNORE_MACRO_REDEFINITION_PUSH
TRIMD_IGNORE_STDLIB_WARNINGS_PUSH

    #ifdef TRIMD_CUSTOM_WINDOWS_H
        #include TRIMD_CUSTOM_WINDOWS_H
    #else
        #define WIN32_LEAN_AND_MEAN
        #define NOGDICAPMASKS
        #define NOVIRTUALKEYCODES
        #define NOWINMESSAGES
        #define NOWINSTYLES
        #define NOSYSMETRICS
        #define NOMENUS
        #define NOICONS
        #define NOKEYSTATES
        #define NOSYSCOMMANDS
        #define NORASTEROPS
        #define NOSHOWWINDOW
        #define NOATOM
        #define NOCLIPBOARD
        #define NOCOLOR
        #define NOCTLMGR
        #define NODRAWTEXT
        #define NOGDI
        #define NOKERNEL
        #define NOUSER
        #define NOMB
        #define NOMEMMGR
        #define NOMETAFILE
        #define NOMINMAX
        #define NOMSG
        #define NOOPENFILE
        #define NOSCROLL
        #define NOSERVICE
        #define NOSOUND
        #define NOTEXTMETRIC
        #define NOWH
        #define NOWINOFFSETS
        #define NOCOMM
        #define NOKANJI
        #define NOHELP
        #define NOPROFILER
        #define NODEFERWINDOWPOS
        #define NOMCX
        #include <windows.h>
    #endif  // TRIMD_CUSTOM_WINDOWS_H

TRIMD_IGNORE_STDLIB_WARNINGS_POP
TRIMD_IGNORE_MACRO_REDEFINITION_POP
#endif  // WIN32
