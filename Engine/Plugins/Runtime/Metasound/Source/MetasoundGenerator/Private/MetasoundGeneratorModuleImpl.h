// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundGeneratorModule.h"

#include "Containers/Set.h"
#include "HAL/CriticalSection.h"
#include "MetasoundOperatorCache.h"
#include "MetasoundInstanceCounter.h"

namespace Metasound
{
	class FMetasoundGeneratorModule : public IMetasoundGeneratorModule
	{
	public:

		virtual void StartupModule() override;
		virtual void ShutdownModule() override;

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		virtual TSharedPtr<FOperatorPool> GetOperatorPool() override;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		virtual TSharedPtr<FOperatorPool> GetOperatorPool(Audio::FDeviceId InDeviceId) override;
		virtual TSharedPtr<FConcurrentInstanceCounterManager> GetOperatorInstanceCounterManager() override;

	private:
		void AddOperatorPool(Audio::FDeviceId InDeviceId);
		void ShutdownOperatorPool(Audio::FDeviceId InDeviceId);
		void RemoveOperatorPool(Audio::FDeviceId InDeviceId);

		TSharedPtr<FConcurrentInstanceCounterManager> OperatorInstanceCounterManager;

		/** One pool per audio device. Release pools outside the lock, because the last release can wait on the pool's tasks. */
		mutable FCriticalSection OperatorPoolsCriticalSection;
		TMap<Audio::FDeviceId, TSharedPtr<FOperatorPool>> OperatorPools;

		/** Devices being destroyed or already destroyed. AddOperatorPool skips these devices. */
		TSet<Audio::FDeviceId> ShutDownDeviceIds;

		FDelegateHandle CsvEndFrameDelegateHandle;
		FDelegateHandle DeviceCreatedHandle;
		FDelegateHandle PreDeviceDestroyedHandle;
		FDelegateHandle DeviceDestroyedHandle;
	};
}
