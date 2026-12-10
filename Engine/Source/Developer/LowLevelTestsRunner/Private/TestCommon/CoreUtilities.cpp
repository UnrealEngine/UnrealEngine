// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#include "TestCommon/CoreUtilities.h"

#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogSuppressionInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/QueuedThreadPool.h"
#include "Misc/QueuedThreadPoolWrapper.h"

#if WITH_APPLICATION_CORE
#include "HAL/PlatformApplicationMisc.h"
#endif

#if WITH_EDITOR
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/OutputDeviceStdOut.h"
#endif

#if WITH_EDITORONLY_DATA && defined(DERIVEDDATACACHE_API)
#include "DerivedDataBuild.h"
#include "DerivedDataCache.h"
#include "Misc/CoreMisc.h"
#endif // WITH_EDITORONLY_DATA && defined(DERIVEDDATACACHE_API)


void InitCommandLine()
{
}

void CleanupCommandLine()
{
}

void InitConfig()
{
	if (GConfig == nullptr)
	{
		FConfigCacheIni::InitializeConfigSystem();
		FConfigCacheIni::LoadConsoleVariablesFromINI();
	}
}

void InitOutputDevices()
{
#if WITH_APPLICATION_CORE
	GError = FPlatformApplicationMisc::GetErrorOutputDevice();
	GWarn = FPlatformApplicationMisc::GetFeedbackContext();
#else
	GError = FPlatformOutputDevices::GetError();
	GWarn = FPlatformOutputDevices::GetFeedbackContext();
#endif

#if WITH_EDITOR
	static TUniquePtr<FOutputDeviceStdOutput> GScopedStdOut = MakeUnique<FOutputDeviceStdOutput>();
	GLog->AddOutputDevice(GScopedStdOut.Get());
#endif
}

void InitIOThreadPool(bool bMultiThreaded, int32 StackSize)
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	GIOThreadPool = FQueuedThreadPool::Allocate();
	int32 NumThreadsInIOThreadPool = bMultiThreaded ? FPlatformMisc::NumberOfIOWorkerThreadsToSpawn() : 1;
	verify(GIOThreadPool->Create(NumThreadsInIOThreadPool, StackSize, TPri_AboveNormal, TEXT("IOThreadPool")));
}

void InitThreadPool(bool bMultiThreaded, int32 StackSize)
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	GThreadPool = FQueuedThreadPool::Allocate();
	int32 NumThreadsInThreadPool = bMultiThreaded ? FPlatformMisc::NumberOfWorkerThreadsToSpawn() : 1;
	verify(GThreadPool->Create(NumThreadsInThreadPool, StackSize, TPri_SlightlyBelowNormal, TEXT("ThreadPool")));
}

void InitBackgroundPriorityThreadPool(bool bMultiThreaded, int32 StackSize)
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	GBackgroundPriorityThreadPool = FQueuedThreadPool::Allocate();
	int32 NumThreadsInBgPriorityThreadPool = bMultiThreaded ? 2 : 1;
	verify(GBackgroundPriorityThreadPool->Create(NumThreadsInBgPriorityThreadPool, StackSize, TPri_Lowest, TEXT("BackgroundThreadPool")));
}

void CleanupThreadPool()
{
	if (GThreadPool != nullptr)
	{
		GThreadPool->Destroy();
	}
}

void CleanupIOThreadPool()
{
	if (GIOThreadPool != nullptr)
	{
		GIOThreadPool->Destroy();
	}
}

void CleanupBackgroundPriorityThreadPool()
{
	if (GBackgroundPriorityThreadPool != nullptr)
	{
		GBackgroundPriorityThreadPool->Destroy();
	}
}

#if WITH_EDITOR
void InitEditorThreadPools(bool bMultiThreaded)
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	GLargeThreadPool = new FQueuedLowLevelThreadPool();

	// GThreadPool will schedule on the LargeThreadPool but limit max concurrency to the given number.
	GThreadPool = new FQueuedThreadPoolWrapper(GLargeThreadPool, bMultiThreaded ? FPlatformMisc::NumberOfWorkerThreadsToSpawn() : 1);
}

void CleanupLargeThreadPool()
{
	if (GLargeThreadPool != nullptr)
	{
		GLargeThreadPool->Destroy();
	}
}
#endif

void CleanupAllThreadPools()
{
	CleanupThreadPool();
	CleanupIOThreadPool();
	CleanupBackgroundPriorityThreadPool();
#if WITH_EDITOR
	CleanupLargeThreadPool();
#endif
}

void InitAllThreadPools(bool bMultiThreaded)
{
	InitIOThreadPool(bMultiThreaded);
	InitThreadPool(bMultiThreaded);
	InitBackgroundPriorityThreadPool(bMultiThreaded);
}

void InitTaskGraph(bool bMultiThreaded, ENamedThreads::Type ThreadToAttach)
{
	FTaskGraphInterface::Startup(bMultiThreaded ? FPlatformMisc::NumberOfWorkerThreadsToSpawn() : 1);
	FTaskGraphInterface::Get().AttachToThread(ThreadToAttach);
}

void InitDerivedDataCache()
{
#if WITH_EDITORONLY_DATA && defined(DERIVEDDATACACHE_API)
	if (!FPlatformProperties::RequiresCookedData())
	{
		// Ensure that DDC is initialized from the game thread.
		UE::DerivedData::GetCache();
		UE::DerivedData::GetBuild();
	}
#endif // WITH_EDITORONLY_DATA && defined(DERIVEDDATACACHE_API)
}

void CleanupTaskGraph()
{
	FTaskGraphInterface::Shutdown();
}

void InitTaskGraphAndDependencies(bool bMultiThreaded)
{
	InitTaskGraph(bMultiThreaded);
	InitAllThreadPools(bMultiThreaded);
}

void CleanupTaskGraphAndDependencies()
{
	CleanupAllThreadPools();
	CleanupTaskGraph();
}

void CleanupPlatform()
{
	FPlatformMisc::PlatformTearDown();
}