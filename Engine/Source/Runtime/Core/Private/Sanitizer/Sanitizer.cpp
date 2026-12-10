// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sanitizer/Sanitizer.h"

#if USING_INSTRUMENTATION

#include "Sanitizer/SanitizerCommon.h"
#include "Sanitizer/RaceDetector.h"
#include "Sanitizer/AddressSanitizer.h"
#include "Misc/Parse.h"

#if PLATFORM_WINDOWS
#include "Sanitizer/WindowsCommon.h"
#endif

namespace UE::Sanitizer
{
	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool IsAddressSanitizerModeRequested()
	{
#if PLATFORM_WINDOWS
		// Uses the raw OS command line since this is called pre-static-init, long before FCommandLine is ready.
		return FParse::Param(WindowsCommon::GetCommandLine(), TEXT("asan"));
#else
		return false;
#endif
	}

	INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES bool Initialize()
	{
		return IsAddressSanitizerModeRequested() ? AddressSanitizer::Initialize() : RaceDetector::Initialize();
	}

	INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES bool Shutdown()
	{
		return IsAddressSanitizerModeRequested() ? AddressSanitizer::Shutdown() : RaceDetector::Shutdown();
	}
} // UE::Sanitizer

#endif // USING_INSTRUMENTATION
