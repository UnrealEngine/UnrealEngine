// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCacheModule.h"

#include "Async/Mutex.h"
#include "Async/RecursiveMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "DerivedDataBuild.h"
#include "DerivedDataBuildPrivate.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheInterface.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataPrivate.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataThreadPool.h"
#include "DerivedDataThreadPoolTask.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Text.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/Parse.h"
#include "Misc/QueuedThreadPool.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "String/Find.h"
#include "Templates/UniquePtr.h"

#include <atomic>

#define LOCTEXT_NAMESPACE "DerivedDataCacheModule"

namespace UE::DerivedData::Private
{

static std::atomic<FQueuedThreadPool*> GCacheThreadPool;
static FMutex GCacheThreadPoolMutex;

// Implemented in LegacyDerivedDataCache.cpp
TNotNull<FDerivedDataCacheInterface*> CreateLegacyCache(TNotNull<ICacheEx*> Cache, FSharedString GraphName);

// Implemented in DerivedDataCacheFactory.cpp
TNotNull<ICacheEx*> CreateStaticCache(FSharedString& OutGraphName);
ICacheEx* TryCreateCache(FStringView GraphNameOrConfig);

// Implemented in DerivedDataCacheFactory.cpp
void LoadReplaysFromCommandLine(TArray<FCacheReplayReader>& OutReplays);

static ICacheEx* GDerivedDataCache;
static IBuild* GDerivedDataBuild;

class FDerivedDataCacheModule final : public IDerivedDataCacheModule
{
public:
	TNotNull<FDerivedDataCacheInterface* const*> CreateOrGetCache() final
	{
		TDynamicUniqueLock Lock(CreateMutex);
		if (!LegacyCache)
		{
			CreateCacheOnce();
			LegacyCache = CreateLegacyCache(GDerivedDataCache, CacheGraphName);
		}
		return &LegacyCache;
	}

	TNotNull<FDerivedDataCacheInterface* const*> GetCache() final
	{
		return &LegacyCache;
	}

	void CreateCacheOnce()
	{
		TDynamicUniqueLock Lock(CreateMutex);
		if (!GDerivedDataCache)
		{
			check(IsInGameThread());

			GDerivedDataCache = CreateStaticCache(CacheGraphName);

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

		// Load the network cache stores (if available) to ensure their factories are registered before
		// a cache graph is constructed. This keeps those stores available until after the cache has
		// terminated on shutdown as well.
		ModuleManager.LoadModule("NetworkCacheStores");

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

		delete LegacyCache;
		LegacyCache = nullptr;

		delete GDerivedDataBuild;
		GDerivedDataBuild = nullptr;
		delete GDerivedDataCache;
		GDerivedDataCache = nullptr;

		CacheGraphName.Reset();
	}

private:
	void LoadReplayCommandHandler(const TArray<FString>& Args);

	FRecursiveMutex CreateMutex;
	FSharedString CacheGraphName;
	FDerivedDataCacheInterface* LegacyCache = nullptr;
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
	check(IsInGameThread());
	if (!FPlatformProperties::RequiresCookedData())
	{
		if (IDerivedDataCacheModule* Module = FModuleManager::LoadModulePtr<IDerivedDataCacheModule>("DerivedDataCache"))
		{
			return static_cast<FDerivedDataCacheModule*>(Module);
		}
	}
	return nullptr;
}

void CreateCacheThreadPoolOnce()
{
	if (GCacheThreadPool.load(std::memory_order_acquire))
	{
		return;
	}

	TUniqueLock Lock(GCacheThreadPoolMutex);
	if (GCacheThreadPool.load(std::memory_order_relaxed) || !FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	FQueuedThreadPool* ThreadPool = FQueuedThreadPool::Allocate();
	const int32 ThreadCount = FPlatformMisc::NumberOfIOWorkerThreadsToSpawn();
#if WITH_EDITOR
	// Use normal priority in the editor to avoid preempting GT/RT/RHI and other more important threads
	// with CPU processing (i.e. compression) that happens on these IO Threads in the editor.
	verify(ThreadPool->Create(ThreadCount, 96 * 1024, TPri_Normal, TEXT("DDC IO ThreadPool")));
#else
	verify(ThreadPool->Create(ThreadCount, 96 * 1024, TPri_AboveNormal, TEXT("DDC IO ThreadPool")));
#endif
	GCacheThreadPool.store(ThreadPool, std::memory_order_release);
}

void LaunchTaskInCacheThreadPool(IRequestOwner& Owner, TUniqueFunction<void ()>&& TaskBody)
{
	LaunchTaskInThreadPool(0, TEXT("LaunchTaskInCacheThreadPool"), Owner,
		GCacheThreadPool.load(std::memory_order_acquire), MoveTemp(TaskBody));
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
	if (Private::FDerivedDataCacheModule* Module = Private::GetModule())
	{
		Module->CreateCacheOnce();
	}
	ICache* Cache = Private::GDerivedDataCache;
	UE_CLOGFMT(!Cache, LogDerivedDataCache, Fatal, "Failed to create derived data cache.");
	return *Cache;
}

ICache* TryGetCache()
{
	return Private::GDerivedDataCache;
}

ICacheEx* CreateCache(FStringView GraphNameOrConfig)
{
	if (Private::GetModule())
	{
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
	if (Private::FDerivedDataCacheModule* Module = Private::GetModule())
	{
		Module->CreateBuildOnce();
	}
	IBuild* Build = Private::GDerivedDataBuild;
	UE_CLOGFMT(!Build, LogDerivedDataCache, Fatal, "Failed to create derived data build system.");
	return *Build;
}

} // UE::DerivedData

IMPLEMENT_MODULE(UE::DerivedData::Private::FDerivedDataCacheModule, DerivedDataCache);

#undef LOCTEXT_NAMESPACE
