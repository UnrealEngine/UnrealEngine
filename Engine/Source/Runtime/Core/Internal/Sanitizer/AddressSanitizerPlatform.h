// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

#if USING_INSTRUMENTATION

#include "CoreTypes.h"
#include "Instrumentation/Defines.h"
#include "Sanitizer/WindowsCommon.h"

namespace UE::Sanitizer::AddressSanitizer {
	namespace Platform {
		using namespace UE::Sanitizer::WindowsCommon;

		// Pre-static-init boot, called by the sanitizer front-end before static initializers run.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES int  BootInitialize();
		// Reserves the shadow memory and installs the exception handler that commits shadow pages on demand.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES bool InitializePlatform();
		// Performs any platform specific cleanup.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES bool CleanupPlatform();
	}
}

#endif // USING_INSTRUMENTATION
