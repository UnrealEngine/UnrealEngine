// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

#if USING_INSTRUMENTATION

#include "Instrumentation/Defines.h"

// Front-end for the sanitizer backends sharing the instrumented build. Exactly one backend is selected
// per process at startup: -asan selects the address sanitizer, otherwise the race detector initializes.
namespace UE::Sanitizer
{
	// Returns whether the -asan launch switch selects the address sanitizer backend.
	// Safe to call before static initializers have run.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES CORE_API bool IsAddressSanitizerModeRequested();
	// Initializes the sanitizer backend selected on the command line.
	INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES CORE_API bool Initialize();
	// Shuts down the sanitizer backend selected on the command line.
	INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES CORE_API bool Shutdown();
} // UE::Sanitizer

#endif // USING_INSTRUMENTATION
