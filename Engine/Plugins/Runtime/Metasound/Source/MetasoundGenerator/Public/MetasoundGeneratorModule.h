// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioDefines.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMetasoundGenerator, Log, All);

namespace Metasound
{
	// forward
	class FOperatorPool;
	class FConcurrentInstanceCounterManager;

	class IMetasoundGeneratorModule : public IModuleInterface
	{
	public:
		UE_DEPRECATED(6.0, "Each audio device has its own operator pool. Use GetOperatorPool(Audio::FDeviceId) instead. This returns the main audio device's pool.")
		virtual TSharedPtr<FOperatorPool> GetOperatorPool() = 0;

		/** Returns the operator pool of the given audio device, or null if the device does not exist. Safe to call from any thread. */
		virtual TSharedPtr<FOperatorPool> GetOperatorPool(Audio::FDeviceId InDeviceId) = 0;

		virtual TSharedPtr<FConcurrentInstanceCounterManager> GetOperatorInstanceCounterManager() = 0;
	};
} // namespace Metasound
