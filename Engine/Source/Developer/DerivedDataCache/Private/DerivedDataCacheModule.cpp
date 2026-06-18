// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCacheModule.h"

#include "Async/RecursiveMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "DerivedDataBuild.h"
#include "DerivedDataBuildPrivate.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheInterface.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCachePrivate.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataPrivate.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataThreadPoolTask.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Text.h"
#include "Logging/LogMacros.h"
#include "Misc/Parse.h"
#include "Misc/QueuedThreadPool.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "String/Find.h"
#include "Templates/UniquePtr.h"

#define LOCTEXT_NAMESPACE "DerivedDataCacheModule"

namespace UE::DerivedData::Private
{

FQueuedThreadPool* GCacheThreadPool;

// Implemented in DerivedDataCache.cpp
void CreateCache(ICacheEx*& OutCache, FDerivedDataCacheInterface*& OutLegacyCache);

// Implemented in DerivedDataCacheFactory.cpp
ICache* TryCreateCache(FStringView GraphNameOrConfig);

// Implemented in DerivedDataCacheFactory.cpp
void LoadReplaysFromCommandLine(TArray<FCacheReplayReader>& OutReplays);

static FDerivedDataCacheInterface* GDerivedDataLegacyCache;
static ICacheEx* GDerivedDataCache;
static IBuild* GDerivedDataBuild;

class FDerivedDataCacheModule final : public IDerivedDataCacheModule
{
public:
	FDerivedDataCacheInterface* const* CreateOrGetCache() final
	{
		CreateCacheOnce();
		check(GDerivedDataLegacyCache);
		return &GDerivedDataLegacyCache;
	}

	FDerivedDataCacheInterface* const* GetCache() final
	{
		return &GDerivedDataLegacyCache;
	}

	void CreateThreadPoolOnce()
	{
		TUniqueLock Lock(CreateMutex);
		if (!GCacheThreadPool && FPlatformProcess::SupportsMultithreading())
		{
			GCacheThreadPool = FQueuedThreadPool::Allocate();
			const int32 ThreadCount = FPlatformMisc::NumberOfIOWorkerThreadsToSpawn();
		#if WITH_EDITOR
			// Use normal priority in the editor to avoid preempting GT/RT/RHI and other more important threads
			// with CPU processing (i.e. compression) that happens on these IO Threads in the editor.
			verify(GCacheThreadPool->Create(ThreadCount, 96 * 1024, TPri_Normal, TEXT("DDC IO ThreadPool")));
		#else
			verify(GCacheThreadPool->Create(ThreadCount, 96 * 1024, TPri_AboveNormal, TEXT("DDC IO ThreadPool")));
		#endif
		}
	}

	void CreateCacheOnce()
	{
		TDynamicUniqueLock Lock(CreateMutex);
		if (!GDerivedDataCache)
		{
			CreateCache(GDerivedDataCache, GDerivedDataLegacyCache);
			check(GDerivedDataCache);
			check(GDerivedDataLegacyCache);

			// Load replays when the cache is first created.
			Lock.Unlock();
			LoadReplaysFromCommandLine(Replays);
		}
	}

	void CreateBuildOnce()
	{
		TUniqueLock Lock(CreateMutex);
		if (!GDerivedDataBuild)
		{
			GDerivedDataBuild = CreateBuild(GDerivedDataCache);
			check(GDerivedDataBuild);
		}
	}

	void StartupModule() final
	{
		FModuleManager& ModuleManager = FModuleManager::Get();

		// Required to guarantee that SSL shuts down after DDC. Without this, waiting for active
		// cache requests on shutdown can crash when accessing SSL.
		ModuleManager.LoadModuleChecked("SSL");

		// Required to guarantee that DesktopPlatform shuts down after DDC. Without this,
		// waiting for active cache requests on shutdown can fail to reauthenticate.
		// DesktopPlatform is an *optional* dependency and this load may fail.
		ModuleManager.LoadModule("DesktopPlatform");

		// Register the command for module lifetime because it lazily creates the cache when invoked.
		LoadReplayCommand = MakeUnique<FAutoConsoleCommand>(TEXT("DDC.LoadReplay"),
			*LOCTEXT("CommandText_DDCLoadReplay", "Loads a cache replay file created by -DDC-ReplaySave=<Path>").ToString(),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FDerivedDataCacheModule::LoadReplayCommandHandler));
	}

	void ShutdownModule() final
	{
		// Stop accepting new replay loads, then finish any in-flight replays before the cache they target is destroyed.
		LoadReplayCommand.Reset();
		Replays.Empty();

		delete GDerivedDataBuild;
		GDerivedDataBuild = nullptr;
		delete GDerivedDataLegacyCache;
		GDerivedDataCache = nullptr;
		GDerivedDataLegacyCache = nullptr;
	}

private:
	void LoadReplayCommandHandler(const TArray<FString>& Args);

	FRecursiveMutex CreateMutex;
	TUniquePtr<FAutoConsoleCommand> LoadReplayCommand;
	TArray<FCacheReplayReader> Replays;
};

void FDerivedDataCacheModule::LoadReplayCommandHandler(const TArray<FString>& Args)
{
	if (Args.Num() < 1)
	{
		UE_LOGF(LogDerivedDataCache, Log, "Usage: DDC.LoadReplay ReplayPath"
			" [Methods=Get+GetValue+GetChunks]"
			" [Rate=<0-100>]"
			" [Types=Type1[@Rate1][+Type2[@Rate2]]..."
			" [Salt=PositiveInt32]"
			" [Priority=<Lowest-Blocking>]"
			" [AddPolicy=Query,SkipData]"
			" [RemovePolicy=SkipMeta]");
		return;
	}

	// Ensure the cache exists because the command may be invoked before anything else touches it.
	CreateThreadPoolOnce();
	CreateCacheOnce();

	ICacheEx* Cache = GDerivedDataCache;
	check(Cache);

	TStringBuilder<512> JoinedArgs;
	JoinedArgs.Join(MakeArrayView(Args).RightChop(1), TEXT(' '));

	FCacheReplayReader Replay(Cache);

	// Parse Key Filter
	const bool bDefaultMatch = String::FindFirst(*JoinedArgs, TEXT("Types="), ESearchCase::IgnoreCase) == INDEX_NONE;
	float DefaultRate = bDefaultMatch ? 100.0f : 0.0f;
	FParse::Value(*JoinedArgs, TEXT("Rate="), DefaultRate);

	FCacheKeyFilter KeyFilter = FCacheKeyFilter::Parse(*JoinedArgs, TEXT("Types="), nullptr, DefaultRate);

	uint32 Salt;
	if (FParse::Value(*JoinedArgs, TEXT("Salt="), Salt))
	{
		if (Salt == 0)
		{
			UE_LOGF(LogDerivedDataCache, Warning,
				"Replay: Ignoring salt of 0. The salt must be a positive integer.");
		}
		else
		{
			KeyFilter.SetSalt(Salt);
		}
	}

	UE_CLOGF(KeyFilter.RequiresSalt(), LogDerivedDataCache, Display,
		"Replay: Using salt %u to filter cache keys to replay.", KeyFilter.GetSalt());

	Replay.SetKeyFilter(MoveTemp(KeyFilter));

	// Parse Method Filter
	FString MethodNames;
	if (FParse::Value(*JoinedArgs, TEXT("Methods="), MethodNames))
	{
		Replay.SetMethodFilter(FCacheMethodFilter::Parse(MethodNames));
	}

	// Parse Policy Transform
	ECachePolicy FlagsToAdd = ECachePolicy::None;
	FString FlagNamesToAdd;
	if (FParse::Value(*JoinedArgs, TEXT("AddPolicy="), FlagNamesToAdd))
	{
		TryLexFromString(FlagsToAdd, FlagNamesToAdd);
	}
	ECachePolicy FlagsToRemove = ECachePolicy::None;
	FString FlagNamesToRemove;
	if (FParse::Value(*JoinedArgs, TEXT("RemovePolicy="), FlagNamesToRemove))
	{
		TryLexFromString(FlagsToRemove, FlagNamesToRemove);
	}
	Replay.SetPolicyTransform(FlagsToAdd, FlagsToRemove);

	// Parse Priority Override
	EPriority Priority{};
	FString PriorityName;
	if (FParse::Value(*JoinedArgs, TEXT("Priority="), PriorityName) &&
		TryLexFromString(Priority, PriorityName))
	{
		Replay.SetPriorityOverride(Priority);
	}

	Replay.ReadFromFileAsync(*Args[0], Cache->GetCacheStoreOwner());
	Replays.Add(MoveTemp(Replay));
}

static FDerivedDataCacheModule* GetModule()
{
	if (!FPlatformProperties::RequiresCookedData())
	{
		if (IDerivedDataCacheModule* Module = FModuleManager::LoadModulePtr<IDerivedDataCacheModule>("DerivedDataCache"))
		{
			return static_cast<FDerivedDataCacheModule*>(Module);
		}
	}
	return nullptr;
}

void LaunchTaskInCacheThreadPool(IRequestOwner& Owner, TUniqueFunction<void ()>&& TaskBody)
{
	LaunchTaskInThreadPool(0, TEXT("LaunchTaskInCacheThreadPool"), Owner, GCacheThreadPool, MoveTemp(TaskBody));
}

} // UE::DerivedData::Private

namespace UE::DerivedData
{

LLM_DEFINE_TAG(DerivedData);
LLM_DEFINE_TAG(DerivedDataBuild, "Build", "DerivedData");
LLM_DEFINE_TAG(DerivedDataCache, "Cache", "DerivedData");

ICache& GetCache()
{
	if (ICache* Cache = Private::GDerivedDataCache)
	{
		return *Cache;
	}
	check(IsInGameThread());
	if (Private::FDerivedDataCacheModule* Module = Private::GetModule())
	{
		Module->CreateThreadPoolOnce();
		Module->CreateCacheOnce();
	}
	ICache* Cache = Private::GDerivedDataCache;
	checkf(Cache, TEXT("Failed to create derived data cache."));
	return *Cache;
}

ICache* TryGetCache()
{
	return Private::GDerivedDataCache;
}

ICache* CreateCache(FStringView GraphNameOrConfig)
{
	check(IsInGameThread());
	if (Private::FDerivedDataCacheModule* Module = Private::GetModule())
	{
		Module->CreateThreadPoolOnce();
		return Private::TryCreateCache(GraphNameOrConfig);
	}
	return nullptr;
}

IBuild& GetBuild()
{
	if (IBuild* Build = Private::GDerivedDataBuild)
	{
		return *Build;
	}
	check(IsInGameThread());
	if (Private::FDerivedDataCacheModule* Module = Private::GetModule())
	{
		Module->CreateBuildOnce();
	}
	IBuild* Build = Private::GDerivedDataBuild;
	checkf(Build, TEXT("Failed to create derived data build system."));
	return *Build;
}

} // UE::DerivedData

IMPLEMENT_MODULE(UE::DerivedData::Private::FDerivedDataCacheModule, DerivedDataCache);

#undef LOCTEXT_NAMESPACE
