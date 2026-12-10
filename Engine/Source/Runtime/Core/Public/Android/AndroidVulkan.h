// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Delegates/Delegate.h"

namespace UE
{
	namespace AndroidVulkan
	{
		// ANDROID_MAX_PATH includes the null terminator and bounds Vulkan filesystem paths.
		static constexpr SIZE_T PathBufferSize = ANDROID_MAX_PATH;

		CORE_API TMulticastDelegate<void(), FDefaultDelegateUserPolicy>& GetPreInitDelegate();
		CORE_API const ANSICHAR* GetLoaderLibrary();

		// whether or not the current vulkan instance will be compatible with external processes.
		CORE_API bool CanBeUsedWithExternalProcesses();

		// On success, Core owns LoaderHandle and retains it if selected.
		CORE_API bool RegisterLoaderLibraryCandidate(const ANSICHAR* Path, void* LoaderHandle);
	}
}
