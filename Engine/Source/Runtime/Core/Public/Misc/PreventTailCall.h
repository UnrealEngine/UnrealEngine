// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE
{

/**
 * Prevents the compiler from turning the preceding call into a tail call, which keeps the calling function on the callstack.
 *
 * Use this when the callee depends on the frame of its caller existing, such as a stack walk that skips a fixed number of frames.
 * Call it after the call to keep, and before returning:
 *
 *   int32 Result = WalkStack();
 *   UE::PreventTailCall();
 *   return Result;
 */
FORCEINLINE void PreventTailCall()
{
	// A store to a volatile local must happen after the preceding call and in the frame of the function that this is inlined into.
	volatile uint8 KeepFrame;
	KeepFrame = 0;
}

} // UE
