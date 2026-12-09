// Copyright Epic Games, Inc. All Rights Reserved.
// Call stacks come from emscripten_get_callstack; the binary does no symbolication (the .symbols map is read offline).

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformStackWalk.h"

struct FWasmPlatformStackWalk : public FGenericPlatformStackWalk
{
	static CORE_API void StackWalkAndDump(ANSICHAR* HumanReadableString, SIZE_T HumanReadableStringSize, int32 IgnoreCount, void* Context = nullptr);
	static CORE_API void StackWalkAndDump(ANSICHAR* HumanReadableString, SIZE_T HumanReadableStringSize, const void* ProgramCounter, void* Context = nullptr);
};

typedef FWasmPlatformStackWalk FPlatformStackWalk;
