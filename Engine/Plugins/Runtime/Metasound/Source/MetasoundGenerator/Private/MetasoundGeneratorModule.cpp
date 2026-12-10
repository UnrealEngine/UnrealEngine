// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundGeneratorModule.h"
#include "MetasoundGeneratorModuleImpl.h"

#include "Async/Async.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "Containers/Array.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "MetasoundOperatorCache.h"
#include "MetasoundOperatorCacheStatTracker.h"
#include "Misc/CString.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CsvProfiler.h"

DEFINE_LOG_CATEGORY(LogMetasoundGenerator);

CSV_DEFINE_CATEGORY(MetaSound_ActiveOperators, true);

// Note: disabled by default as it bloats the csvs quite a bit.
static TAutoConsoleVariable<bool> CVarRecordActiveOperatorsToCsv(
	TEXT("au.MetaSound.RecordActiveMetasoundsToCsv"),
	false,
	TEXT("Record the name of each active Metasound when csv profiling is recording.")
);

namespace Metasound::Private
{
	// Generators, pool tasks and the audio thread can hold the last reference to a pool after the module releases it.
	// ~FOperatorPool waits on the pool's pipe. That wait must not run on the pipe itself or on the render thread.
	// The last release destroys the pool on the game thread.
	struct FOperatorPoolGameThreadDeleter
	{
		void operator()(FOperatorPool* InPool) const
		{
			if (IsInGameThread())
			{
				delete InPool;
			}
			else
			{
				AsyncTask(ENamedThreads::GameThread, [InPool]() { delete InPool; });
			}
		}
	};
}

namespace Metasound
{
	void FMetasoundGeneratorModule::StartupModule()
	{
		OperatorInstanceCounterManager = MakeShared<FConcurrentInstanceCounterManager>(TEXT("MetaSound/Active_Generators"));

		DeviceCreatedHandle = FAudioDeviceManagerDelegates::OnAudioDeviceCreated.AddRaw(this, &FMetasoundGeneratorModule::AddOperatorPool);
		PreDeviceDestroyedHandle = FAudioDeviceManagerDelegates::OnPreAudioDeviceDestroyed.AddRaw(this, &FMetasoundGeneratorModule::ShutdownOperatorPool);
		DeviceDestroyedHandle = FAudioDeviceManagerDelegates::OnAudioDeviceDestroyed.AddRaw(this, &FMetasoundGeneratorModule::RemoveOperatorPool);

		// Devices created before this module loaded.
		if (const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
		{
			for (const FAudioDevice* Device : DeviceManager->GetAudioDevices())
			{
				if (Device)
				{
					AddOperatorPool(Device->DeviceID);
				}
			}
		}

#if CSV_PROFILER && !UE_BUILD_SHIPPING && METASOUND_OPERATORCACHEPROFILER_ENABLED
		CsvEndFrameDelegateHandle = FCsvProfiler::Get()->OnCSVProfileEndFrame().AddLambda([WeakCounterManager = OperatorInstanceCounterManager.ToWeakPtr()]
		{
			if (!CVarRecordActiveOperatorsToCsv->GetBool())
			{
				return;
			}

			if (TSharedPtr<FConcurrentInstanceCounterManager> CounterManager = WeakCounterManager.Pin())
			{
				CounterManager->VisitStats([](const FTopLevelAssetPath& InAssetPath, int64 Value)
				{
					Metasound::Engine::RecordOperatorStat(InAssetPath, CSV_CATEGORY_INDEX(MetaSound_ActiveOperators), (int32)Value, ECsvCustomStatOp::Set);
				});
			}
		});
#endif // #if CSV_PROFILER && !UE_BUILD_SHIPPING && METASOUND_OPERATORCACHEPROFILER_ENABLED
	}

	void FMetasoundGeneratorModule::ShutdownModule()
	{
		FAudioDeviceManagerDelegates::OnAudioDeviceCreated.Remove(DeviceCreatedHandle);
		FAudioDeviceManagerDelegates::OnPreAudioDeviceDestroyed.Remove(PreDeviceDestroyedHandle);
		FAudioDeviceManagerDelegates::OnAudioDeviceDestroyed.Remove(DeviceDestroyedHandle);
		DeviceCreatedHandle.Reset();
		PreDeviceDestroyedHandle.Reset();
		DeviceDestroyedHandle.Reset();

#if CSV_PROFILER && !UE_BUILD_SHIPPING
		FCsvProfiler::Get()->OnCSVProfileEndFrame().Remove(CsvEndFrameDelegateHandle);
		CsvEndFrameDelegateHandle.Reset();
#endif // #if CSV_PROFILER && !UE_BUILD_SHIPPING

		TMap<Audio::FDeviceId, TSharedPtr<FOperatorPool>> PoolsToRelease;
		{
			FScopeLock Lock(&OperatorPoolsCriticalSection);
			PoolsToRelease = MoveTemp(OperatorPools);
			OperatorPools.Reset();
		}

		for (const TPair<Audio::FDeviceId, TSharedPtr<FOperatorPool>>& Pair : PoolsToRelease)
		{
			Pair.Value->Shutdown();
		}
		PoolsToRelease.Reset();

		OperatorInstanceCounterManager.Reset();
	}

	TSharedPtr<FOperatorPool> FMetasoundGeneratorModule::GetOperatorPool()
	{
		const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		return DeviceManager ? GetOperatorPool(DeviceManager->GetMainAudioDeviceID()) : nullptr;
	}

	TSharedPtr<FOperatorPool> FMetasoundGeneratorModule::GetOperatorPool(Audio::FDeviceId InDeviceId)
	{
		{
			FScopeLock Lock(&OperatorPoolsCriticalSection);
			if (const TSharedPtr<FOperatorPool>* Pool = OperatorPools.Find(InDeviceId))
			{
				return *Pool;
			}
		}

		// Another listener of a device's creation can run before this module's, and ask for the pool before AddOperatorPool runs.
		const FAudioDeviceManager* DeviceManager = IsInGameThread() ? FAudioDeviceManager::Get() : nullptr;
		if (DeviceManager && DeviceManager->GetAudioDeviceRaw(InDeviceId))
		{
			AddOperatorPool(InDeviceId);
		}

		FScopeLock Lock(&OperatorPoolsCriticalSection);
		return OperatorPools.FindRef(InDeviceId);
	}

	TSharedPtr<FConcurrentInstanceCounterManager> FMetasoundGeneratorModule::GetOperatorInstanceCounterManager()
	{
		return OperatorInstanceCounterManager;
	}

	void FMetasoundGeneratorModule::AddOperatorPool(Audio::FDeviceId InDeviceId)
	{
		FScopeLock Lock(&OperatorPoolsCriticalSection);
		if (OperatorPools.Contains(InDeviceId) || ShutDownDeviceIds.Contains(InDeviceId))
		{
			return;
		}

		FOperatorPoolSettings PoolSettings;
		PoolSettings.DeviceId = InDeviceId;
		OperatorPools.Add(InDeviceId, TSharedPtr<FOperatorPool>(new FOperatorPool(PoolSettings), Private::FOperatorPoolGameThreadDeleter()));
	}

	void FMetasoundGeneratorModule::ShutdownOperatorPool(Audio::FDeviceId InDeviceId)
	{
		TSharedPtr<FOperatorPool> Pool;
		{
			FScopeLock Lock(&OperatorPoolsCriticalSection);
			ShutDownDeviceIds.Add(InDeviceId);
			Pool = OperatorPools.FindRef(InDeviceId);
		}

		if (Pool)
		{
			Pool->Shutdown();
		}
	}

	void FMetasoundGeneratorModule::RemoveOperatorPool(Audio::FDeviceId InDeviceId)
	{
		TSharedPtr<FOperatorPool> PoolToRelease;
		{
			// The device stays shut down: device IDs are not reused, and subsystems deinitialize after this runs.
			FScopeLock Lock(&OperatorPoolsCriticalSection);
			ShutDownDeviceIds.Add(InDeviceId);
			OperatorPools.RemoveAndCopyValue(InDeviceId, PoolToRelease);
		}

		if (PoolToRelease)
		{
			PoolToRelease->Shutdown();

			// This runs inside the OnAudioDeviceDestroyed broadcast. Destroying the pool here waits on its pipe under the
			// broadcast's lock. An operator destroyed on the pipe can remove itself from that delegate.
			AsyncTask(ENamedThreads::GameThread, [PoolToRelease = MoveTemp(PoolToRelease)]() mutable
			{
				PoolToRelease.Reset();
			});
		}
	}
}

IMPLEMENT_MODULE(Metasound::FMetasoundGeneratorModule, MetasoundGenerator);

