// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheMaintainer.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCachePrivate.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataConfig.h"
#include "DerivedDataPrivate.h"
#include "DerivedDataRequestOwner.h"
#include "HAL/IConsoleManager.h"
#include "Logging/StructuredLog.h"
#include "MemoryCacheStore.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "String/Find.h"

DEFINE_LOG_CATEGORY(LogDerivedDataCache);

#define LOCTEXT_NAMESPACE "DerivedDataBackendGraph"

static TAutoConsoleVariable<FString> GDerivedDataCacheGraphName(
	TEXT("DDC.Graph"),
	TEXT(""),
	TEXT("Name or config of the graph to use for the Derived Data Cache."),
	ECVF_ReadOnly);

namespace UE::DerivedData
{

ICacheEx* CreateCacheStoreHierarchy(ICacheStoreOwner*& OutOwner);
ICacheEx* TryCreateCacheStoreReplay(ICacheEx* InnerCache, ICacheStoreOwner& Owner);

ICacheStoreOwner* CreateCacheStoreThrottle(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);
ICacheStoreOwner* CreateCacheStoreDebug(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);

ICacheStore* CreateFileSystemCacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);
ICacheStore* CreateHttpCacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);
ICacheStore* CreateMemoryCacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);
ICacheStore* CreatePakFileCacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);
ICacheStore* CreateS3CacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);
ICacheStore* CreateZenCacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);

void CreateMemoryCacheStore(IMemoryCacheStore*& OutCache, const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);

} // UE::DerivedData

namespace UE::DerivedData::Private
{

/**
 * A factory for constructing a cache graph from a graph name or inline config.
 *
 * After a successful TryCreateGraph, the caller takes ownership of the created
 * cache by calling DetachCache().
 *
 * GetOwner() exposes the cache store owner from the new cache.
 *
 * After a failed TryCreateGraph, GetOwner() returns any partially-constructed owner
 * from the failed attempt for diagnostic use.
 */
class FCacheFactory
{
public:
	FCacheFactory()
	{
		// Needs to be initialized from the main thread because it uses config and console variables.
		check(IsInGameThread());
		check(GConfig && GConfig->IsReadyForUse());
	}

	~FCacheFactory()
	{
		delete Cache;
	}

	bool TryCreateGraph(FStringView GraphNameOrConfig)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FCacheFactory::TryCreateGraph);

		// Reset from any previous attempt to create a graph.
		delete Cache;
		Cache = nullptr;
		Owner = nullptr;
		ActiveGraphNameOrConfig = GraphNameOrConfig;

		return ParseGraph() && Owner->HasAllFlags(ECacheStoreFlags::Query | ECacheStoreFlags::Store);
	}

	ICacheEx* DetachCache()
	{
		// Create a Replay node when requested on the command line.
		if (ICacheEx* ReplayNode = TryCreateCacheStoreReplay(Cache, *Owner))
		{
			Cache = ReplayNode;
		}

		ON_SCOPE_EXIT { Cache = nullptr; };
		return Cache;
	}

	ICacheStoreOwner* GetOwner() const { return Owner; }

private:
	using FParsedNode = ICacheStore*;
	using FParsedNodeMap = TMap<FString, FParsedNode>;

	/**
	 * Parses cache store node from a config.
	 *
	 * @param StoreName   Name of the cache store node being parsed.
	 * @param GraphNameOrConfig   Name of the containing graph or its inline config.
	 * @param ParsedNodes   Map of store name to parsed nodes to find nodes that have been parsed previously.
	 * @return True if the node was parsed successfully, otherwise false.
	 */
	bool ParseNode(FString StoreName, FStringView GraphNameOrConfig, FParsedNodeMap& ParsedNodes)
	{
		if (const FParsedNode* ParsedNode = ParsedNodes.Find(StoreName))
		{
			UE_LOGFMT(LogDerivedDataCache, Display, "Node '{Store}' was referenced more than once in cache graph '{Graph}'. Nodes may not be shared.", StoreName, GraphNameOrConfig);
			return false;
		}

		TStringBuilder<256> StoreConfig;
		if (!TryFindCacheStoreConfig(StoreName, GraphNameOrConfig, StoreConfig))
		{
			UE_LOGFMT(LogDerivedDataCache, Log, "Failed to find config for cache store '{Store}' in cache graph '{Graph}'.", StoreName, GraphNameOrConfig);
			return false;
		}

		FString Entry(StoreConfig);
		{
			Entry.TrimStartInline();
			Entry.RemoveFromStart(TEXT("("));
			Entry.RemoveFromEnd(TEXT(")"));

			ICacheStoreOwner* NodeOwner = Owner;

			// Create a throttle owner if throttle options are specified for this cache store.
			ICacheStoreOwner* ThrottleOwner = CreateCacheStoreThrottle(*StoreName, *Entry, *NodeOwner);
			if (ThrottleOwner)
			{
				NodeOwner = ThrottleOwner;
			}

			// Create a debug owner if debug options are specified for this cache store.
			ICacheStoreOwner* DebugOwner = CreateCacheStoreDebug(*StoreName, *Entry, *NodeOwner);
			if (DebugOwner)
			{
				NodeOwner = DebugOwner;
			}

			ON_SCOPE_EXIT
			{
				if (!ParsedNodes.Contains(StoreName))
				{
					delete DebugOwner;
					delete ThrottleOwner;
				}
			};

			FString	NodeType;
			if (FParse::Value(*Entry, TEXT("Type="), NodeType))
			{
				if (NodeType == TEXT("FileSystem"))
				{
					if (ICacheStore* CacheStore = CreateFileSystemCacheStore(*StoreName, *Entry, *NodeOwner))
					{
						ParsedNodes.Add(StoreName, CacheStore);
						return true;
					}
				}
				else if (NodeType == TEXT("Memory"))
				{
					if (ICacheStore* CacheStore = CreateMemoryCacheStore(*StoreName, *Entry, *NodeOwner))
					{
						ParsedNodes.Add(StoreName, CacheStore);
						return true;
					}
				}
				else if (NodeType == TEXT("ReadPak") || NodeType == TEXT("WritePak"))
				{
					if (ICacheStore* PakStore = CreatePakFileCacheStore(*StoreName, *Entry, *NodeOwner))
					{
						ParsedNodes.Add(StoreName, PakStore);
						return true;
					}
				}
				else if (NodeType == TEXT("S3"))
				{
					if (ICacheStore* CacheStore = CreateS3CacheStore(*StoreName, *Entry, *NodeOwner))
					{
						ParsedNodes.Add(StoreName, CacheStore);
						return true;
					}
				}
				else if (NodeType == TEXT("Cloud") || NodeType == TEXT("Http"))
				{
					if (ICacheStore* CacheStore = CreateHttpCacheStore(*StoreName, *Entry, *NodeOwner))
					{
						ParsedNodes.Add(StoreName, CacheStore);
						return true;
					}
				}
				else if (NodeType == TEXT("Zen"))
				{
					if (ICacheStore* CacheStore = CreateZenCacheStore(*StoreName, *Entry, *NodeOwner))
					{
						ParsedNodes.Add(StoreName, CacheStore);
						return true;
					}
				}
			}
		}

		return false;
	}

	bool ParseGraph()
	{
		UE_LOGFMT(LogDerivedDataCache, Verbose, "Parsing cache graph '{Graph}'...", ActiveGraphNameOrConfig);

		Cache = CreateCacheStoreHierarchy(Owner);

		TStringBuilder<256> GraphConfig;
		if (!TryFindCacheGraphConfig(ActiveGraphNameOrConfig, GraphConfig))
		{
			return false;
		}

		bool bParsed = false;
		FParsedNodeMap ParsedNodes;
		Config::FConfigIterator It(GraphConfig);
		for (; It; ++It)
		{
			bParsed |= ParseNode(FString(It.GetValue()), ActiveGraphNameOrConfig, ParsedNodes);
		}

		if (It.HasError())
		{
			UE_LOGFMT(LogDerivedDataCache, Warning, "Failed to parse cache graph '{Graph}'.", ActiveGraphNameOrConfig);
			return false;
		}

		if (!bParsed)
		{
			UE_LOGFMT(LogDerivedDataCache, Warning, "Failed to create at least one cache store for cache graph '{Graph}'.", ActiveGraphNameOrConfig);
			return false;
		}

		return true;
	}

private:
	ICacheEx* Cache = nullptr;
	ICacheStoreOwner* Owner = nullptr;
	FString ActiveGraphNameOrConfig;
};

const TCHAR* GetDefaultCacheGraphName()
{
	return FApp::IsEngineInstalled() ? TEXT("Installed") : TEXT("Default");
}

/**
 * Try to create the global cache graph that will exist for the lifetime of the process.
 *
 * The graph(s) to try to construct can be configured by -DDC= on the command line or by the DDC.Graph CVar.
 * If none of the candidate graphs can be constructed, considers -DDC-ForceMemoryCache or -DDC-AllowNoActiveStores
 * to allow proceeding despite the failure, otherwise terminates with a fatal error.
 */
static ICacheEx* TryCreateStaticGraph(FCacheFactory& Factory, FSharedString& OutGraphName)
{
	TArray<FString> CandidateGraphs;

	// Gather graphs from the command line as candidates.
	{
		FString GraphNameOrConfig;
		for (const TCHAR* Remaining = FCommandLine::Get(); FParse::Value(Remaining, TEXT("-DDC="), GraphNameOrConfig, /*bShouldStopOnSeparator*/ false, &Remaining);)
		{
			CandidateGraphs.Add(MoveTemp(GraphNameOrConfig));
		}
	}

	// Add the graph from the CVar as a candidate.
	if (FString GraphNameOrConfig = GDerivedDataCacheGraphName.GetValueOnGameThread(); !GraphNameOrConfig.IsEmpty())
	{
		CandidateGraphs.Add(MoveTemp(GraphNameOrConfig));
	}

	// Add the default graph as a candidate unless it has been suppressed.
	if (!FParse::Param(FCommandLine::Get(), TEXT("DDC-NoDefaultGraph")))
	{
		// UE_DEPRECATED(5.8, "Remove the legacy default block after the standard deprecation period.")
		const TCHAR* const LegacyDefaultGraphName = FApp::IsEngineInstalled() ? TEXT("InstalledDerivedDataBackendGraph") : TEXT("DerivedDataBackendGraph");
		if (GConfig->DoesSectionExist(LegacyDefaultGraphName, GEngineIni))
		{
			CandidateGraphs.Add(LegacyDefaultGraphName);
		}

		CandidateGraphs.Add(GetDefaultCacheGraphName());
	}

	// Fail immediately if there are no candidates.
	UE_CLOGFMT(CandidateGraphs.IsEmpty(), LogDerivedDataCache, Fatal,
		"No candidate graphs to consider. Remove -DDC-NoDefaultGraph or specify a graph using -DDC= or the DDC.Graph CVar.");

	// Try to construct candidate graphs in the order they were added until one is valid.
	bool bCreatedGraph = false;
	FStringView GraphNameOrConfig;
	for (const FString& CandidateGraph : CandidateGraphs)
	{
		const FStringView FailedGraphNameOrConfig = GraphNameOrConfig;
		GraphNameOrConfig = CandidateGraph;

		if (!FailedGraphNameOrConfig.IsEmpty())
		{
			ICacheStoreOwner* Owner = Factory.GetOwner();
			const ANSICHAR* MissingTypes =
				Owner->HasAllFlags(ECacheStoreFlags::Query) ? "writable" :
				Owner->HasAllFlags(ECacheStoreFlags::Store) ? "readable" : "readable or writable";
			UE_LOGFMT(LogDerivedDataCache, Warning,
				"Failed to create graph '{Graph}' because it has no {MissingTypes} nodes available. "
				"Attempting to create graph '{NextGraph}'...",
				FailedGraphNameOrConfig, MissingTypes, GraphNameOrConfig);
		}

		if (Factory.TryCreateGraph(CandidateGraph))
		{
			OutGraphName = GraphNameOrConfig;
			return Factory.DetachCache();
		}
	}

	// All candidate graphs failed. Try to diagnose, then apply a fallback if configured, otherwise terminate.
	{
		TStringBuilder<256> GraphConfig;
		if (!TryFindCacheGraphConfig(GraphNameOrConfig, GraphConfig))
		{
			UE_LOGFMT(LogDerivedDataCache, Fatal,
				"Failed to create cache graph '{Graph}' because its config is missing in the '{Config}' config.",
				GraphNameOrConfig, GEngineIni);
		}
	}

	ICacheStoreOwner* Owner = Factory.GetOwner();
	const ANSICHAR* MissingTypes =
		Owner->HasAllFlags(ECacheStoreFlags::Query) ? "writable" :
		Owner->HasAllFlags(ECacheStoreFlags::Store) ? "readable" : "readable or writable";

	if (FParse::Param(FCommandLine::Get(), TEXT("DDC-ForceMemoryCache")))
	{
		UE_LOGFMT(LogDerivedDataCache, Error,
			"Unable to use cache graph '{Graph}' because it has no {MissingTypes} nodes available. "
			"Creating a memory cache as a fallback to avoid crashing immediately.",
			GraphNameOrConfig, MissingTypes);
		IMemoryCacheStore* Memory = nullptr;
		CreateMemoryCacheStore(Memory, TEXT("ForceMemoryCache"), TEXT(""), *Owner);
		check(Owner->HasAllFlags(ECacheStoreFlags::Query | ECacheStoreFlags::Store));
		return Factory.DetachCache();
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("DDC-AllowNoActiveStores")))
	{
		return Factory.DetachCache();
	}

#if WITH_EDITOR
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !GIsRunningUnattendedScript)
	{
		const FString StoreId = TEXT("Epic Games");
		const FString SectionName = TEXT("GlobalDataCachePath");
		const FString KeyName = TEXT("UE-LocalDataCachePath");

		// Offer to reset the local data cache path if it has been set.
		if (FString LocalDataCachePath; FPlatformMisc::GetStoredValue(StoreId, SectionName, KeyName, LocalDataCachePath))
		{
			const FText ErrorTitle = LOCTEXT("DDC_NoActiveStore_ErrorMsgTitle", "Derived Data Cache Error");
			const FText ErrorMessage = FText::Format(LOCTEXT("DDC_NoActiveStore_ErrorMsgText",
				"Unable to use cache graph '{Graph}'.\n\n"
				"The local cache path is currently overridden by the setting\nUE-LocalDataCachePath: {LocalDataCachePath}\n\n"
				"Do you want to reset this setting and restart the editor?"),
						FText::FromStringView(GraphNameOrConfig), FText::FromString(LocalDataCachePath));
			const EAppReturnType::Type Result = FPlatformMisc::MessageBoxExt(EAppMsgType::YesNo, *ErrorMessage.ToString(), *ErrorTitle.ToString());
			if (Result == EAppReturnType::Yes)
			{
				UE_LOGFMT(LogDerivedDataCache, Error,
					"Unable to use default cache graph '{Graph}' because it has no {MissingTypes} nodes available."
					"'UE-LocalDataCachePath' setting will be reset.",
							GraphNameOrConfig, MissingTypes);

				FPlatformMisc::DeleteStoredValue(StoreId, SectionName, KeyName);
				FPlatformProcess::CreateProc(FPlatformProcess::ExecutablePath(), FCommandLine::GetOriginal(),
					/*bLaunchDetached*/true, /*bLaunchHidden*/false, /*bLaunchReallyHidden*/false,
					/*OutProcessId*/nullptr, /*PriorityModifier*/0, /*OptionalWorkingDirectory*/nullptr, /*PipeWriteChild*/nullptr);
				FPlatformMisc::RequestExit(/*Force*/false);
				return nullptr;
			}
		}
	}
#endif

	UE_LOGFMT(LogDerivedDataCache, Fatal,
		"Unable to use cache graph '{Graph}' because it has no {MissingTypes} nodes available. "
		"Add -DDC-ForceMemoryCache to the command line to bypass this if you need access "
		"to the editor settings to fix the cache configuration.",
		GraphNameOrConfig, MissingTypes);
	return nullptr;
}

/** A temporary wrapper for a cache that ensures any completion callbacks are callable. */
class FRequireOnCompleteProxy : public ICacheEx
{
public:
	explicit FRequireOnCompleteProxy(TNotNull<ICacheEx*> InInnerCache)
		: InnerCache(NotNullGet(InInnerCache))
	{
	}

	void Put(
		TConstArrayView<FCachePutRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_Put);
		return InnerCache->Put(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCachePutComplete([](auto&&) {}));
	}

	void Get(
		TConstArrayView<FCacheGetRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_Get);
		return InnerCache->Get(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCacheGetComplete([](auto&&) {}));
	}

	void PutValue(
		TConstArrayView<FCachePutValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutValueComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_PutValue);
		return InnerCache->PutValue(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCachePutValueComplete([](auto&&) {}));
	}

	void GetValue(
		TConstArrayView<FCacheGetValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetValueComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_GetValue);
		return InnerCache->GetValue(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCacheGetValueComplete([](auto&&) {}));
	}

	void GetChunks(
		TConstArrayView<FCacheGetChunkRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetChunkComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_GetChunks);
		return InnerCache->GetChunks(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCacheGetChunkComplete([](auto&&) {}));
	}

	ICacheStoreMaintainer& GetMaintainer() final
	{
		return InnerCache->GetMaintainer();
	}

	void SetShuttingDown() final
	{
		InnerCache->SetShuttingDown();
	}

	void WaitForIdle() final
	{
		InnerCache->WaitForIdle();
	}

	ICacheStoreOwner& GetCacheStoreOwner() final
	{
		return InnerCache->GetCacheStoreOwner();
	}

	void Verify(const FCacheKeyFilter& Filter, ECacheVerifyPolicy Policy, FStringView DumpDirectory) final
	{
		InnerCache->Verify(Filter, Policy, DumpDirectory);
	}

	void GatherVerifyStats(FDerivedDataCacheVerificationStats& OutStats) const final
	{
		InnerCache->GatherVerifyStats(OutStats);
	}

protected:
	TUniquePtr<ICacheEx> InnerCache;
};

/** A temporary wrapper that adds the replay command(s) for the lifetime of the cache. */
class FReplayCommandProxy : public FRequireOnCompleteProxy
{
public:
	using FRequireOnCompleteProxy::FRequireOnCompleteProxy;

private:
	void LoadReplayCommandHandler(const TArray<FString>& Args)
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

		TStringBuilder<512> JoinedArgs;
		JoinedArgs.Join(MakeArrayView(Args).RightChop(1), TEXT(' '));

		FCacheReplayReader Replay(InnerCache.Get());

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

		Replay.ReadFromFileAsync(*Args[0], InnerCache->GetCacheStoreOwner());
		Replays.Add(MoveTemp(Replay));
	}

private:
	FAutoConsoleCommand LoadReplayCommand{TEXT("DDC.LoadReplay"),
		*LOCTEXT("CommandText_DDCLoadReplay", "Loads a cache replay file created by -DDC-ReplaySave=<Path>").ToString(),
		FConsoleCommandWithArgsDelegate::CreateRaw(this, &FReplayCommandProxy::LoadReplayCommandHandler)};
	TArray<FCacheReplayReader> Replays;
};

/**
 * Configure determinism verification on the supplied cache by parsing the command line.
 *
 * Recognized flags:
 *   -DDC-Verify[=Type1[@Rate1][+Type2[@Rate2]...]]  Enable verify. Default 100% match if no types given.
 *   -DDC-VerifyKeys=Key1[+Key2...]                  Enable verify and match exact keys.
 *   -DDC-VerifyRate=<float>                         Default match rate for verify.
 *   -DDC-VerifySalt=<uint32>                        Salt for the key filter.
 *   -DDC-VerifyFix                                  Set ECacheVerifyPolicy::OverwriteIfDiffers.
 *
 * Calls ICacheEx::Verify on Cache when verify is requested; does nothing otherwise.
 */
static void ConfigureVerifyFromCommandLine(ICacheEx& Cache)
{
	const TCHAR* const CommandLine = FCommandLine::Get();

	FString VerifyArg;
	const bool bEnabled =
		FParse::Param(CommandLine, TEXT("DDC-Verify")) ||
		FParse::Value(CommandLine, TEXT("-DDC-Verify="), VerifyArg) ||
		FParse::Value(CommandLine, TEXT("-DDC-VerifyKeys="), VerifyArg);
	if (!bEnabled)
	{
		return;
	}

	const bool bDefaultMatch = FParse::Param(CommandLine, TEXT("DDC-Verify")) ||
		(String::FindFirst(CommandLine, TEXT("-DDC-Verify="), ESearchCase::IgnoreCase) == INDEX_NONE &&
		 String::FindFirst(CommandLine, TEXT("-DDC-VerifyKeys="), ESearchCase::IgnoreCase) == INDEX_NONE);
	float DefaultRate = bDefaultMatch ? 100.0f : 0.0f;
	FParse::Value(CommandLine, TEXT("-DDC-VerifyRate="), DefaultRate);

	FCacheKeyFilter Filter = FCacheKeyFilter::Parse(CommandLine, TEXT("-DDC-Verify="), TEXT("-DDC-VerifyKeys="), DefaultRate);

	if (uint32 Salt; FParse::Value(CommandLine, TEXT("-DDC-VerifySalt="), Salt))
	{
		if (Salt == 0)
		{
			UE_LOGF(LogDerivedDataCache, Warning,
				"Verify: Ignoring salt of 0. The salt must be a positive integer.");
		}
		else
		{
			Filter.SetSalt(Salt);
		}
	}

	UE_CLOGF(Filter.RequiresSalt(), LogDerivedDataCache, Display,
		"Verify: Using salt -DDC-VerifySalt=%u to filter cache keys to verify.", Filter.GetSalt());

	ECacheVerifyPolicy Policy = DefaultCacheVerifyPolicy;
	if (FParse::Param(CommandLine, TEXT("DDC-VerifyFix")))
	{
		Policy |= ECacheVerifyPolicy::OverwriteIfDiffers;
	}

	const FString DumpDirectory = FPaths::ProjectSavedDir() / TEXT("VerifyDDC");
	Cache.Verify(Filter, Policy, DumpDirectory);
}

ICacheEx* CreateStaticCache(FSharedString& OutGraphName)
{
	FCacheFactory Factory;
	if (ICacheEx* Cache = TryCreateStaticGraph(Factory, OutGraphName))
	{
		ConfigureVerifyFromCommandLine(*Cache);
		return new Private::FReplayCommandProxy(Cache);
	}
	return nullptr;
}

ICache* TryCreateCache(FStringView GraphNameOrConfig)
{
	FCacheFactory Factory;
	if (Factory.TryCreateGraph(GraphNameOrConfig))
	{
		return new FRequireOnCompleteProxy(Factory.DetachCache());
	}
	return nullptr;
}

} // UE::DerivedData::Private

#undef LOCTEXT_NAMESPACE
