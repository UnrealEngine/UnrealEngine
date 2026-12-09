// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

//------------------------------------------------------------------
// Warnings

#if defined(__clang__)
#define ULANG_SILENCE_SECURITY_WARNING_START \
    _Pragma("clang diagnostic push") \
    _Pragma("clang diagnostic ignored \"-Wformat-security\"")
#define ULANG_SILENCE_SECURITY_WARNING_END \
    _Pragma("clang diagnostic pop")
#endif

//------------------------------------------------------------------
// Debug break

#define ULANG_BREAK() __builtin_trap()

namespace uLang
{

//------------------------------------------------------------------
// Check if debugger is present

inline bool IsDebuggerPresent()
{
    return false;
}

//------------------------------------------------------------------
// Send string to debugger output window

inline void LogDebugMessage(const char* Message)
{
}

}
