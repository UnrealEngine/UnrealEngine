// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataBackendInterface.h"

#include "CoreTypes.h"
#include "Containers/StringView.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheMaintainer.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCachePrivate.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataCacheStoreVerify.h"
#include "DerivedDataCacheUsageStats.h"
#include "DerivedDataConfig.h"
#include "DerivedDataRequestOwner.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/ThreadSafeCounter.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Logging/StructuredLog.h"
#include "Math/BasicMathExpressionEvaluator.h"
#include "Math/UnitConversion.h"
#include "MemoryCacheStore.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineBuildSettings.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CookStats.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/CompactBinaryPackage.h"
#include "String/Find.h"
#include <atomic>

DEFINE_LOG_CATEGORY(LogDerivedDataCache);
LLM_DEFINE_TAG(UntaggedDDCResult);
LLM_DEFINE_TAG(DDCBackend);

#define LOCTEXT_NAMESPACE "DerivedDataBackendGraph"

static TAutoConsoleVariable<FString> GDerivedDataCacheGraphName(
	TEXT("DDC.Graph"),
	TEXT(""),
	TEXT("Name or config of the graph to use for the Derived Data Cache."),
	ECVF_ReadOnly);

namespace UE::DerivedData
{

ICacheEx* CreateCacheStoreAsync(ICacheStoreOwner& Owner, ICacheEx* InnerCache, IMemoryCacheStore* MemoryCache, bool bDeleteInnerCache);
ICacheEx* CreateCacheStoreHierarchy(ICacheStoreOwner*& OutOwner, TFunctionRef<void (IMemoryCacheStore*&)> MemoryCacheCreator);
ICacheEx* TryCreateCacheStoreReplay(ICacheEx* InnerCache, ICacheStoreOwner& Owner);
IVerifyCacheStore* CreateCacheStoreVerify(ICacheEx* InnerCache, bool bPutOnError);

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
 * GetOwner() and GetVerify() expose the owner and verify cache from the new cache.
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
		VerifyCache = nullptr;
		MemoryCache = nullptr;
		ActiveGraphNameOrConfig = GraphNameOrConfig;

		return ParseGraph() && Owner->HasAllFlags(ECacheStoreFlags::Query | ECacheStoreFlags::Store);
	}

	ICacheEx* DetachCache()
	{
		// Async must exist in the graph.
		Cache = CreateCacheStoreAsync(*Owner, Cache, MemoryCache, /*bDeleteInnerCache*/ true);

		// Create a Verify node when using -DDC-Verify[=Type1[@Rate2][+Type2[@Rate2]...]] or -DDC-VerifyKeys=Key1[+Key2...].
		if (FString VerifyArg;
			FParse::Param(FCommandLine::Get(), TEXT("DDC-Verify")) ||
			FParse::Value(FCommandLine::Get(), TEXT("-DDC-Verify="), VerifyArg) ||
			FParse::Value(FCommandLine::Get(), TEXT("-DDC-VerifyKeys="), VerifyArg))
		{
			if (!UE::GetMultiprocessId())
			{
				IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("VerifyDDC/")), /*bRequireExists*/ false, /*bTree*/ true);
			}
			VerifyCache = CreateCacheStoreVerify(Cache, /*bPutOnError*/ false);
			Cache = VerifyCache;
		}

		// Create a Replay node when requested on the command line.
		if (ICacheEx* ReplayNode = TryCreateCacheStoreReplay(Cache, *Owner))
		{
			Cache = ReplayNode;
		}

		ON_SCOPE_EXIT { Cache = nullptr; };
		return Cache;
	}

	ICacheStoreOwner* GetOwner() const { return Owner; }
	IVerifyCacheStore* GetVerify() const { return VerifyCache; }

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
					if (ICacheStore* CacheStore = RedirectOrCreateFileSystemCacheStore(*StoreName, *Entry, *NodeOwner, ParsedNodes))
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

		Cache = CreateCacheStoreHierarchy(Owner, [this](IMemoryCacheStore*& OutCache) { GetMemoryCache(OutCache); });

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

	ICacheStore* RedirectOrCreateFileSystemCacheStore(const TCHAR* NodeName, const TCHAR* Config, ICacheStoreOwner& NodeOwner, FParsedNodeMap& ParsedNodes)
	{
		FString RedirectionFileName;
		FString RedirectionKeyName;
		FParse::Value(Config, TEXT("RedirectionFileName="), RedirectionFileName);
		FParse::Value(Config, TEXT("RedirectionKeyName="), RedirectionKeyName);

		if (!RedirectionFileName.IsEmpty())
		{
			FString CachePath;
			FParse::Value(Config, TEXT("Path="), CachePath);

			FString Key;
			if (FParse::Value(Config, TEXT("EnvPathOverride="), Key))
			{
				if (FString Value = FPlatformMisc::GetEnvironmentVariable(*Key); !Value.IsEmpty())
				{
					CachePath = MoveTemp(Value);
				}
				if (FString Value; FPlatformMisc::GetStoredValue(TEXT("Epic Games"), TEXT("GlobalDataCachePath"), *Key, Value) && !Value.IsEmpty())
				{
					CachePath = MoveTemp(Value);
				}
			}

			if (FParse::Value(Config, TEXT("CommandLineOverride="), Key))
			{
				FParse::Value(FCommandLine::Get(), *(Key + TEXT("=")), CachePath);
			}

			if (!CachePath.IsEmpty() && CachePath != TEXTVIEW("None"))
			{
				FString RedirectionFilePath = FPaths::Combine(CachePath, RedirectionFileName);
				FConfigFile RedirectionFile;
				if (FConfigCacheIni::LoadLocalIniFile(RedirectionFile, *RedirectionFilePath, false))
				{
					FString KeyName = RedirectionKeyName.IsEmpty() ? TEXT("Default") : RedirectionKeyName;
					FString RedirectionData;
					if (RedirectionFile.GetString(TEXT("Redirect"), *KeyName, RedirectionData))
					{
						RedirectionData.TrimStartInline();
						RedirectionData.RemoveFromStart(TEXT("("));
						RedirectionData.RemoveFromEnd(TEXT(")"));

						FString EnvName;
						FString EnvValue;
						if (FParse::Value(*RedirectionData, TEXT("SetEnvName="), EnvName) && FParse::Value(*RedirectionData, TEXT("SetEnvValue="), EnvValue))
						{
							FPlatformMisc::SetEnvironmentVar(*EnvName, *EnvValue);
						}

						FString TargetName;
						if (FParse::Value(*RedirectionData, TEXT("Target="), TargetName))
						{
							UE_LOGFMT(LogDerivedDataCache, Log, "{Node}: Found redirection to '{Target}'", NodeName, TargetName);

							if (const FParsedNode* ExistingNode = ParsedNodes.Find(TargetName))
							{
								UE_LOGFMT(LogDerivedDataCache, Log, "{Node}: Successfully redirected to '{Target}'", NodeName, TargetName);
								return *ExistingNode;
							}

							if (ParseNode(TargetName, ActiveGraphNameOrConfig, ParsedNodes))
							{
								if (const FParsedNode* ParsedNode = ParsedNodes.Find(TargetName))
								{
									UE_LOGFMT(LogDerivedDataCache, Log, "{Node}: Successfully redirected to '{Target}'", NodeName, TargetName);
									return *ParsedNode;
								}
							}

							UE_LOGFMT(LogDerivedDataCache, Warning, "{Node}: Failed to redirect to '{Target}'", NodeName, TargetName);
						}
					}
				}
			}
		}

		return CreateFileSystemCacheStore(NodeName, Config, NodeOwner);
	}

	void GetMemoryCache(IMemoryCacheStore*& OutCache)
	{
		if (MemoryCache)
		{
			OutCache = MemoryCache;
		}
		else
		{
			// This is unconditionally added to the hierarchy and will be deleted by the hierarchy.
			check(Owner);
			CreateMemoryCacheStore(OutCache, TEXT("Memory"), TEXT("-ReadOnly -StopGetStore -NoStats"), *Owner);
			MemoryCache = OutCache;
		}
	}

private:
	ICacheEx* Cache = nullptr;
	ICacheStoreOwner* Owner = nullptr;
	IVerifyCacheStore* VerifyCache = nullptr;
	IMemoryCacheStore* MemoryCache = nullptr;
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

ICacheEx* CreateStaticCache(ICacheStoreOwner*& OutOwner, IVerifyCacheStore*& OutVerify, FSharedString& OutGraphName)
{
	FCacheFactory Factory;
	if (ICacheEx* Cache = TryCreateStaticGraph(Factory, OutGraphName))
	{
		OutOwner = Factory.GetOwner();
		OutVerify = Factory.GetVerify();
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
