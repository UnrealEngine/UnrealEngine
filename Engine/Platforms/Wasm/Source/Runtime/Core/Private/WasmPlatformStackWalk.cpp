// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// The wasm frames appear in JavaScript's Error().stack, named only when the binary keeps its name section.

#include "WasmPlatformStackWalk.h"
#include "CoreTypes.h"
#include <emscripten/emscripten.h>

void FWasmPlatformStackWalk::StackWalkAndDump(ANSICHAR* HumanReadableString, SIZE_T HumanReadableStringSize, int32 IgnoreCount, void* Context)
{
	if (HumanReadableString == nullptr || HumanReadableStringSize == 0)
	{
		return;
	}
	HumanReadableString[0] = 0;
	const int Flags = EM_LOG_JS_STACK | EM_LOG_NO_PATHS;
	if (emscripten_get_callstack(Flags, nullptr, 0) <= 0)
	{
		return;
	}
	const int MaxLen = static_cast<int>(HumanReadableStringSize > 0x7fffffff ? 0x7fffffff : HumanReadableStringSize);
	emscripten_get_callstack(Flags, HumanReadableString, MaxLen);
	HumanReadableString[HumanReadableStringSize - 1] = 0;
}

void FWasmPlatformStackWalk::StackWalkAndDump(ANSICHAR* HumanReadableString, SIZE_T HumanReadableStringSize, const void* ProgramCounter, void* Context)
{
	StackWalkAndDump(HumanReadableString, HumanReadableStringSize, 0, Context);
}
