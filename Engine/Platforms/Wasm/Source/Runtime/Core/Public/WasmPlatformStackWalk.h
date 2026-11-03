// Copyright Epic Games, Inc. All Rights Reserved.
// w161: call stacks from emscripten_get_callstack (the JavaScript stack trace of the wasm frames); no symbolication in the
// binary (the .symbols map is read offline).

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformStackWalk.h"

struct FWasmPlatformStackWalk : public FGenericPlatformStackWalk
{
	static CORE_API void StackWalkAndDump(ANSICHAR* HumanReadableString, SIZE_T HumanReadableStringSize, int32 IgnoreCount, void* Context = nullptr);
	static CORE_API void StackWalkAndDump(ANSICHAR* HumanReadableString, SIZE_T HumanReadableStringSize, void* ProgramCounter, void* Context = nullptr);
};

typedef FWasmPlatformStackWalk FPlatformStackWalk;
