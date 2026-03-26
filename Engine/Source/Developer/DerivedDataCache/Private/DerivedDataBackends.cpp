// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataBackendInterface.h"

#include "Algo/AllOf.h"
#include "Async/SharedLock.h"
#include "Async/SharedMutex.h"
#include "Async/UniqueLock.h"
#include "CoreTypes.h"
#include "Containers/StringView.h"
#include "DerivedDataCacheMaintainer.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCachePrivate.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataCacheStore.h"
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
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "PakFileCacheStore.h"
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
	TEXT("Default"),
	TEXT("Name or config of the graph to use for the Derived Data Cache."),
	ECVF_ReadOnly);

namespace UE::DerivedData
{

ILegacyCacheStore* CreateCacheStoreAsync(ICacheStoreOwner* Owner, ILegacyCacheStore* InnerBackend, IMemoryCacheStore* MemoryCache, bool bDeleteInnerCache);
ILegacyCacheStore* CreateCacheStoreHierarchy(ICacheStoreOwner*& OutOwner, TFunctionRef<void (IMemoryCacheStore*&)> MemoryCacheCreator);
ILegacyCacheStore* CreateCacheStoreThrottle(ILegacyCacheStore* InnerCache, uint32 LatencyMS, uint32 MaxBytesPerSecond);
ILegacyCacheStore* CreateCacheStoreVerify(ILegacyCacheStore* InnerCache, bool bPutOnError);
ILegacyCacheStore* CreateFileSystemCacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner, ICacheStoreGraph* Graph, FString& OutPath, bool& OutRedirected);
ILegacyCacheStore* CreateHttpCacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner* Owner);
void CreateMemoryCacheStore(IMemoryCacheStore*& OutCache, const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner* Owner);
IPakFileCacheStore* CreatePakFileCacheStore(const TCHAR* Name, const TCHAR* Filename, bool bWriting, bool bCompressed, ICacheStoreOwner* Owner);
ILegacyCacheStore* CreateS3CacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner& Owner);
ILegacyCacheStore* CreateZenCacheStore(const TCHAR* Name, const TCHAR* Config, ICacheStoreOwner* Owner);
ILegacyCacheStore* TryCreateCacheStoreReplay(ILegacyCacheStore* InnerCache, ICacheStoreOwner* Owner);

/**
 * This class is used to create a singleton that represents the derived data cache hierarchy and all of the wrappers necessary
 * ideally this would be data driven and the backends would be plugins...
 */
class FDerivedDataBackendGraph
	: public FDerivedDataBackend
	, public ICacheStoreOwner
	, public ICacheStoreGraph
	, public ICacheStoreMaintainer
{
public:
	using FParsedNode = ILegacyCacheStore*;
	using FParsedNodeMap = TMap<FString, FParsedNode>;

	FDerivedDataBackendGraph()
	{
		// Needs to be initialized from the main thread because it uses config and console variables
		check(IsInGameThread());
		check(GConfig && GConfig->IsReadyForUse());
	}

	static FDerivedDataBackendGraph* TryCreate(FStringView GraphNameOrConfig)
	{
		FDerivedDataBackendGraph* Graph = new FDerivedDataBackendGraph();
		if (Graph->CreateGraph(GraphNameOrConfig))
		{
			Graph->PostCreateGraph();
			return Graph;
		}
		delete Graph;
		return nullptr;
	}

protected:
	bool CreateGraph(FStringView GraphNameOrConfig)
	{
		ActiveGraphName = GraphNameOrConfig;

#if IS_PROGRAM
		// A DDC graph of "None" is used by build worker programs that use the DDC build code paths but avoid use of the DDC cache
		// code paths. Unfortunately the cache must currently be instantiated as part of initializing the build code, so we have
		// to disable the cache portion by injecting "-DDC=None" to the commandline args during process startup. This mode is not
		// compatible with use in the editor/commandlets which is not written to operate with a non-functional cache layer. This
		// can lead to confusion when people attempt to use "-DDC=None" in the editor expecting it to behave like "-DDC=Cold".
		// To avoid this confusion (and until we can use the build without the cache) it is restricted to use in programs only
		// and not the editor.
		if (GraphNameOrConfig == TEXTVIEW("None"))
		{
			UE_LOG(LogDerivedDataCache, Display, TEXT("Requested cache graph of 'None'. Every cache operation will fail."));
			return true;
		}
#endif

		FParsedNodeMap ParsedNodes;
		TGuardValue ParsedNodeMapGuard(ActiveParsedNodeMap, &ParsedNodes);
		return ParseGraph(ActiveGraphName, ParsedNodes) && Hierarchy->HasAllFlags(ECacheStoreFlags::Query | ECacheStoreFlags::Store);
	}

	void ResetGraph()
	{
		delete RootCache;
		RootCache = nullptr;
		MemoryCache = nullptr;
		WritePakCache = nullptr;
		Hierarchy = nullptr;
		ReadPakCache.Empty();
		Directories.Empty();
		ActiveGraphName.Empty();
	}

	void PostCreateGraph()
	{
		// Async must exist in the graph.
		RootCache = CreateCacheStoreAsync(Hierarchy, RootCache, MemoryCache, /*bDeleteInnerCache*/ true);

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
			RootCache = CreateCacheStoreVerify(RootCache, /*bPutOnError*/ false);
		}

		// Create a Replay node when requested on the command line.
		if (ILegacyCacheStore* ReplayNode = TryCreateCacheStoreReplay(RootCache, Hierarchy))
		{
			RootCache = ReplayNode;
		}
	}

private:
	/**
	 * Parses backend graph node from ini settings
	 *
	 * @param NodeName Name of the node to parse
	 * @param IniFilename Ini filename
	 * @param IniSection Section in the ini file containing the graph definition
	 * @param InParsedNodes Map of parsed nodes and their names to be able to find already parsed nodes
	 * @return Derived data backend interface instance created from ini settings
	 */
	bool ParseNode(FString StoreName, FStringView GraphNameOrConfig, FParsedNodeMap& InParsedNodes)
	{
		if (const FParsedNode* ParsedNode = InParsedNodes.Find(StoreName))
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

		ICacheStoreOwner* NodeOwner = this;
		FString Entry(StoreConfig);
		{
			Entry.TrimStartInline();
			Entry.RemoveFromStart(TEXT("("));
			Entry.RemoveFromEnd(TEXT(")"));

			TGuardValue NodeNameGuard(ActiveNodeName, StoreName);
			TGuardValue NodeConfigGuard(ActiveNodeConfig, Entry);

			FString	NodeType;
			if (FParse::Value(*Entry, TEXT("Type="), NodeType))
			{
				if (NodeType == TEXT("FileSystem"))
				{
					return ParseFileSystemCache(*StoreName, *Entry, InParsedNodes);
				}
				else if (NodeType == TEXT("Memory"))
				{
					return ParseMemoryCache(*StoreName, *Entry, InParsedNodes);
				}
				else if (NodeType == TEXT("ReadPak"))
				{
					return ParsePak(*StoreName, *Entry, /*bWriting*/ false, InParsedNodes);
				}
				else if (NodeType == TEXT("WritePak"))
				{
					return ParsePak(*StoreName, *Entry, /*bWriting*/ true, InParsedNodes);
				}
				else if (NodeType == TEXT("S3"))
				{
					if (ILegacyCacheStore* CacheStore = CreateS3CacheStore(*StoreName, *Entry, *this))
					{
						InParsedNodes.Add(StoreName, CacheStore);
						return true;
					}
				}
				else if (NodeType == TEXT("Cloud") || NodeType == TEXT("Http"))
				{
					if (ILegacyCacheStore* CacheStore = CreateHttpCacheStore(*StoreName, *Entry, this))
					{
						InParsedNodes.Add(StoreName, CacheStore);
						return true;
					}
				}
				else if (NodeType == TEXT("Zen"))
				{
					if (ILegacyCacheStore* CacheStore = CreateZenCacheStore(*StoreName, *Entry, this))
					{
						InParsedNodes.Add(StoreName, CacheStore);
						return true;
					}
				}
			}
		}

		return false;
	}

	/**
	 * Creates Read/write Pak file interface from ini settings
	 *
	 * @param NodeName Node name
	 * @param Entry Node definition
	 * @param bWriting true to create pak interface for writing
	 * @return Pak file data backend interface instance or nullptr if unsuccessful
	 */
	bool ParsePak(const TCHAR* NodeName, const TCHAR* Entry, const bool bWriting, FParsedNodeMap& InParsedNodes)
	{
		ILegacyCacheStore* PakNode = nullptr;
		FString PakFilename;
		FParse::Value(Entry, TEXT("Filename="), PakFilename);
		bool bCompressed = false;
		FParse::Bool(Entry, TEXT("Compressed="), bCompressed);

		if (PakFilename.IsEmpty())
		{
			UE_LOG(LogDerivedDataCache, Log, TEXT("FDerivedDataBackendGraph: %s pak cache Filename not found in *engine.ini, will not use a pak cache."), NodeName);
			return false;
		}

		if (bWriting)
		{
			if (WritePakCache)
			{
				UE_LOG(LogDerivedDataCache, Warning, TEXT("Unable to create %s pak cache because only one pak cache write node is supported."), NodeName);
				return false;
			}

			FGuid Temp = FGuid::NewGuid();
			ReadPakFilename = PakFilename;
			WritePakFilename = PakFilename + TEXT(".") + Temp.ToString();
			WritePakCache = CreatePakFileCacheStore(NodeName, *WritePakFilename, /*bWriting*/ true, bCompressed, this);
			PakNode = WritePakCache;
			InParsedNodes.Add(NodeName, WritePakCache);
			return true;
		}
		else
		{
			bool bReadPak = FPlatformFileManager::Get().GetPlatformFile().FileExists(*PakFilename);
			if (!bReadPak)
			{
				UE_LOG(LogDerivedDataCache, Log, TEXT("FDerivedDataBackendGraph: %s pak cache file %s not found, will not use a pak cache."), NodeName, *PakFilename);
				return false;
			}

			IPakFileCacheStore* ReadPak = CreatePakFileCacheStore(NodeName, *PakFilename, /*bWriting*/ false, bCompressed, this);
			ReadPakFilename = PakFilename;
			PakNode = ReadPak;
			ReadPakCache.Add(ReadPak);
			InParsedNodes.Add(NodeName, ReadPak);
			return true;
		}
	}

	/**
	 * Creates Hierarchical interface from ini settings.
	 *
	 * @param NodeName Node name.
	 * @param Entry Node definition.
	 * @param IniFilename ini filename.
	 * @param IniSection ini section containing graph definition
	 * @param InParsedNodes map of nodes and their names which have already been parsed
	 * @return Hierarchical backend interface instance or nullptr if unsuccessful
	 */
	bool ParseGraph(FStringView GraphNameOrConfig, FParsedNodeMap& InParsedNodes)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FDerivedDataBackendGraph::ParseGraph);

		RootCache = CreateCacheStoreHierarchy(Hierarchy, [this](IMemoryCacheStore*& OutCache) { GetMemoryCache(OutCache); });

		TStringBuilder<256> GraphConfig;
		if (!TryFindCacheGraphConfig(GraphNameOrConfig, GraphConfig))
		{
			return false;
		}

		bool bParsed = false;
		Config::FConfigIterator It(GraphConfig);
		for (; It; ++It)
		{
			bParsed |= ParseNode(FString(It.GetValue()), GraphNameOrConfig, InParsedNodes);
		}

		if (It.HasError())
		{
			UE_LOGFMT(LogDerivedDataCache, Warning, "Failed to parse cache graph '{Graph}'.", GraphNameOrConfig);
			return false;
		}

		if (!bParsed)
		{
			UE_LOGFMT(LogDerivedDataCache, Warning, "Failed to create at least one cache store for cache graph '{Graph}'.", GraphNameOrConfig);
			return false;
		}

		return true;
	}

	/**
	 * Creates Filesystem data cache interface from ini settings.
	 *
	 * @param NodeName Node name.
	 * @param Entry Node definition.
	 * @return Filesystem data cache backend interface instance or nullptr if unsuccessful
	 */
	bool ParseFileSystemCache(const TCHAR* NodeName, const TCHAR* Config, FParsedNodeMap& InParsedNodes)
	{
		bool bRedirected = false;
		FString Path;
		if (ILegacyCacheStore* Store = CreateFileSystemCacheStore(NodeName, Config, *this, this, Path, bRedirected))
		{
			if (!bRedirected)
			{
				bUsingSharedDDC |= NodeName == TEXTVIEW("Shared");
				Directories.AddUnique(Path);
			}
			InParsedNodes.Add(NodeName, Store);
			return true;
		}

		return false;
	}

	/**
	 * Creates Memory data cache interface from ini settings.
	 *
	 * @param NodeName Node name.
	 * @param Entry Node definition.
	 * @return Memory data cache backend interface instance or nullptr if unsuccessful
	 */
	bool ParseMemoryCache(const TCHAR* NodeName, const TCHAR* Entry, FParsedNodeMap& InParsedNodes)
	{
		FString Filename;
		FParse::Value(Entry, TEXT("Filename="), Filename);
		IMemoryCacheStore* Cache;
		CreateMemoryCacheStore(Cache, NodeName, TEXT(""), this);
		check(Cache);
		InParsedNodes.Add(NodeName, Cache);
		if (Filename.Len())
		{
			UE_LOG(LogDerivedDataCache, Display, TEXT("Memory nodes that load from a file are deprecated. Please remove the filename from the cache configuration."));
		}
		return true;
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
			CreateMemoryCacheStore(OutCache, TEXT("Memory"), TEXT("-ReadOnly -StopGetStore -NoStats"), this);
			MemoryCache = OutCache;
		}
	}

protected:
	virtual ~FDerivedDataBackendGraph()
	{
		delete RootCache;
	}

	bool HasRoot() const
	{
		return !!RootCache;
	}

	ILegacyCacheStore& GetRoot() final
	{
		check(RootCache);
		return *RootCache;
	}

	ICacheStoreOwner* GetOwner() const
	{
		return Hierarchy;
	}

private:
	virtual void WaitForQuiescence(bool bShutdown) override
	{
		if (bShutdown)
		{
			SetShuttingDown();
		}

		WaitForIdle();

		if (bShutdown)
		{
			FString MergePaks;
			if(WritePakCache && WritePakCache->IsWritable() && FParse::Value(FCommandLine::Get(), TEXT("MergePaks="), MergePaks))
			{
				TArray<FString> MergePakList;
				MergePaks.FString::ParseIntoArray(MergePakList, TEXT("+"));

				for(const FString& MergePakName : MergePakList)
				{
					TUniquePtr<IPakFileCacheStore> ReadPak(
						CreatePakFileCacheStore(TEXT("Merge"), *FPaths::Combine(*FPaths::GetPath(WritePakFilename), *MergePakName), /*bWriting*/ false, /*bCompressed*/ false, /*Owner*/ nullptr));
					WritePakCache->MergeCache(ReadPak.Get());
				}
			}
			for (int32 ReadPakIndex = 0; ReadPakIndex < ReadPakCache.Num(); ReadPakIndex++)
			{
				ReadPakCache[ReadPakIndex]->Close();
			}
			if (WritePakCache && WritePakCache->IsWritable())
			{
				WritePakCache->Close();
				if (!FPlatformFileManager::Get().GetPlatformFile().FileExists(*WritePakFilename))
				{
					UE_LOG(LogDerivedDataCache, Error, TEXT("Pak file %s was not produced?"), *WritePakFilename);
				}
				else
				{
					if (FPlatformFileManager::Get().GetPlatformFile().FileExists(*ReadPakFilename))
					{
						FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*ReadPakFilename, false);
						if (!FPlatformFileManager::Get().GetPlatformFile().DeleteFile(*ReadPakFilename))
						{
							UE_LOG(LogDerivedDataCache, Error, TEXT("Could not delete the pak file %s to overwrite it with a new one."), *ReadPakFilename);
						}
					}
					if (!IPakFileCacheStore::SortAndCopy(WritePakFilename, ReadPakFilename))
					{
						UE_LOG(LogDerivedDataCache, Error, TEXT("Couldn't sort pak file (%s)"), *WritePakFilename);
					}
					else if (!IFileManager::Get().Delete(*WritePakFilename))
					{
						UE_LOG(LogDerivedDataCache, Error, TEXT("Couldn't delete pak file (%s)"), *WritePakFilename);
					}
					else
					{
						UE_LOG(LogDerivedDataCache, Display, TEXT("Sucessfully wrote %s."), *ReadPakFilename);
					}
				}
			}
		}
	}

	/** Get whether a shared cache is in use */
	virtual bool GetUsingSharedDDC() const override
	{
		return bUsingSharedDDC;
	}

	virtual const TCHAR* GetGraphName() const override
	{
		return *ActiveGraphName;
	}

	virtual const TCHAR* GetDefaultGraphName() const override
	{
		return FApp::IsEngineInstalled() ? TEXT("Installed") : TEXT("Default");
	}

	virtual void AddToAsyncCompletionCounter(int32 Addend) override
	{
		verify(AddToAsyncTaskCounter(Addend) + Addend >= 0);
	}

	virtual bool AnyAsyncRequestsRemaining() override
	{
		return AddToAsyncTaskCounter(0) > 0;
	}

	virtual void GetDirectories(TArray<FString>& OutResults) override
	{
		OutResults = Directories;
	}

protected:
	virtual ILegacyCacheStore* MountPakFile(const TCHAR* PakFilename) override
	{
		// Assumptions: there's at least one read-only pak backend in the hierarchy
		// and its parent is a hierarchical backend.
		IPakFileCacheStore* ReadPak = nullptr;
		if (FPlatformFileManager::Get().GetPlatformFile().FileExists(PakFilename))
		{
			ReadPak = CreatePakFileCacheStore(TEXT("Mount"), PakFilename, /*bWriting*/ false, /*bCompressed*/ false, this);
			ReadPakCache.Add(ReadPak);
		}
		else
		{
			UE_LOG(LogDerivedDataCache, Warning, TEXT("Failed to add %s read-only pak DDC backend. Make sure it exists and there's at least one hierarchical backend in the cache tree."), PakFilename);
		}

		return ReadPak;
	}

	virtual bool UnmountPakFile(const TCHAR* PakFilename) override
	{
		for (int PakIndex = 0; PakIndex < ReadPakCache.Num(); ++PakIndex)
		{
			IPakFileCacheStore* ReadPak = ReadPakCache[PakIndex];
			if (ReadPak->GetFilename() == PakFilename)
			{
				check(Hierarchy);

				// Wait until all async requests are complete.
				WaitForQuiescence(false);

				ReadPakCache.RemoveAt(PakIndex);
				ReadPak->Close();
				delete ReadPak;
				return true;
			}
		}
		return false;
	}

private:
	virtual TSharedRef<FDerivedDataCacheStatsNode> GatherUsageStats() const override
	{
		TSharedRef<FDerivedDataCacheStatsNode> Stats = MakeShared<FDerivedDataCacheStatsNode>();
		if (RootCache)
		{
			RootCache->LegacyStats(Stats.Get());
		}
		return Stats;
	}

	virtual void GatherResourceStats(TArray<FDerivedDataCacheResourceStat>& DDCResourceStats) const override
	{
		if (Hierarchy)
		{
			Hierarchy->LegacyResourceStats(DDCResourceStats);
		}
	}

	virtual void GatherVerificationStats(FDerivedDataCacheVerificationStats& OutStats) const override
	{
		if (RootCache)
		{
			RootCache->GatherVerificationStats(OutStats);
		}
	}

	void Add(const FSharedString& Name, ILegacyCacheStore* CacheStore, ECacheStoreFlags Flags) final
	{
		check(Hierarchy);

		// Add a throttling layer if parameters are found
		{
			uint32 LatencyMS = 0;
			FParse::Value(*ActiveNodeConfig, TEXT("LatencyMS="), LatencyMS);

			uint32 MaxBytesPerSecond = 0;
			FParse::Value(*ActiveNodeConfig, TEXT("MaxBytesPerSecond="), MaxBytesPerSecond);

			if (LatencyMS != 0 || MaxBytesPerSecond != 0)
			{
				ILegacyCacheStore* ThrottleNode = CreateCacheStoreThrottle(CacheStore, LatencyMS, MaxBytesPerSecond);
				ThrottleNodes.Add(CacheStore, ThrottleNode);
				CacheStore = ThrottleNode;
			}
		}

		Hierarchy->Add(Name, CacheStore, Flags);
	}

	void SetFlags(ILegacyCacheStore* CacheStore, ECacheStoreFlags Flags) final
	{
		check(Hierarchy);
		if (ILegacyCacheStore* ThrottleNode = ThrottleNodes.FindRef(CacheStore))
		{
			Hierarchy->SetFlags(ThrottleNode, Flags);
		}
		else
		{
			Hierarchy->SetFlags(CacheStore, Flags);
		}
	}

	void RemoveNotSafe(ILegacyCacheStore* CacheStore) final
	{
		check(Hierarchy);
		if (ILegacyCacheStore* ThrottleNode = ThrottleNodes.FindRef(CacheStore))
		{
			Hierarchy->RemoveNotSafe(ThrottleNode);
			ThrottleNodes.Remove(CacheStore);
			delete ThrottleNode;
		}
		else
		{
			Hierarchy->RemoveNotSafe(CacheStore);
		}
	}

	bool HasAllFlags(ECacheStoreFlags Flags) const final
	{
		check(Hierarchy);
		return Hierarchy->HasAllFlags(Flags);
	}

	void AddMaintainer(ICacheStoreMaintainer* Maintainer) final
	{
		TUniqueLock Lock(CacheStoreMaintainerMutex);
		CacheStoreMaintainers.Add(Maintainer);
	}

	void RemoveMaintainer(ICacheStoreMaintainer* Maintainer) final
	{
		TUniqueLock Lock(CacheStoreMaintainerMutex);
		CacheStoreMaintainers.Remove(Maintainer);
	}

	int32 AddToAsyncTaskCounter(int32 Value) final
	{
		check(Hierarchy);
		return Hierarchy->AddToAsyncTaskCounter(Value);
	}

	ICacheStoreStats* CreateStats(ILegacyCacheStore* CacheStore, ECacheStoreFlags Flags, FStringView Type, FStringView Name, FStringView Path) final
	{
		check(Hierarchy);
		if (ILegacyCacheStore* ThrottleNode = ThrottleNodes.FindRef(CacheStore))
		{
			CacheStore = ThrottleNode;
		}
		return Hierarchy->CreateStats(CacheStore, Flags, Type, Name, Path);
	}

	void DestroyStats(ICacheStoreStats* Stats) final
	{
		check(Hierarchy);
		Hierarchy->DestroyStats(Stats);
	}

	void LegacyResourceStats(TArray<FDerivedDataCacheResourceStat>& OutStats) const final
	{
		check(Hierarchy);
		Hierarchy->LegacyResourceStats(OutStats);
	}

	void SetShuttingDown() final
	{
		check(Hierarchy);
		Hierarchy->SetShuttingDown();
	}

	bool IsShuttingDown() final
	{
		check(Hierarchy);
		return Hierarchy->IsShuttingDown();
	}

	bool IsShuttingDown() const final
	{
		check(Hierarchy);
		return Hierarchy->IsShuttingDown();
	}

	void WaitForIdle() const final
	{
		check(Hierarchy);
		Hierarchy->WaitForIdle();
	}

	ILegacyCacheStore* FindOrCreate(const TCHAR* Name) final
	{
		if (!ActiveParsedNodeMap)
		{
			UE_LOG(LogDerivedDataCache, Warning, TEXT("Requesting creation of node %s during an unsupported time for node creation."), Name);
			return nullptr;
		}

		if (const FParsedNode* ParsedNode = ActiveParsedNodeMap->Find(Name))
		{
			return *ParsedNode;
		}

		if (!ParseNode(Name, ActiveGraphName, *ActiveParsedNodeMap))
		{
			return nullptr;
		}

		if (const FParsedNode* ParsedNode = ActiveParsedNodeMap->Find(Name))
		{
			return *ParsedNode;
		}
		return nullptr;
	}

	// ICache Interface

	void Put(
		TConstArrayView<FCachePutRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_Put);
		return RootCache->Put(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCachePutComplete([](auto&&) {}));
	}

	void Get(
		TConstArrayView<FCacheGetRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_Get);
		return RootCache->Get(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCacheGetComplete([](auto&&) {}));
	}

	void PutValue(
		TConstArrayView<FCachePutValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutValueComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_PutValue);
		return RootCache->PutValue(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCachePutValueComplete([](auto&&) {}));
	}

	void GetValue(
		TConstArrayView<FCacheGetValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetValueComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_GetValue);
		return RootCache->GetValue(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCacheGetValueComplete([](auto&&) {}));
	}

	void GetChunks(
		TConstArrayView<FCacheGetChunkRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetChunkComplete&& OnComplete) final
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DDC_GetChunks);
		return RootCache->GetChunks(Requests, Owner, OnComplete ? MoveTemp(OnComplete) : FOnCacheGetChunkComplete([](auto&&) {}));
	}

	ICacheStoreMaintainer& GetMaintainer() final
	{
		return *this;
	}

	// ICacheStoreMaintainer Interface

	bool IsIdle() const final
	{
		TSharedLock Lock(CacheStoreMaintainerMutex);
		return Algo::AllOf(CacheStoreMaintainers, &ICacheStoreMaintainer::IsIdle);
	}

	void BoostPriority() final
	{
		TSharedLock Lock(CacheStoreMaintainerMutex);
		for (ICacheStoreMaintainer* Maintainer : CacheStoreMaintainers)
		{
			Maintainer->BoostPriority();
		}
	}

	FString											ActiveGraphName;
	FString											ReadPakFilename;
	FString											WritePakFilename;

	/** Root of the graph */
	ILegacyCacheStore* RootCache = nullptr;

	TMap<ILegacyCacheStore*, ILegacyCacheStore*> ThrottleNodes;

	/** Instances of backend interfaces which exist in only one copy */
	IMemoryCacheStore* MemoryCache = nullptr;
	IPakFileCacheStore* WritePakCache = nullptr;
	ICacheStoreOwner* Hierarchy = nullptr;
	/** Support for multiple read only pak files. */
	TArray<IPakFileCacheStore*> ReadPakCache;

	/** List of directories used by the DDC */
	TArray<FString> Directories;

	/** Whether a shared cache is in use */
	bool bUsingSharedDDC = false;

	FParsedNodeMap* ActiveParsedNodeMap = nullptr;
	FString ActiveNodeName;
	FString ActiveNodeConfig;

	TArray<ICacheStoreMaintainer*> CacheStoreMaintainers;
	mutable FSharedMutex CacheStoreMaintainerMutex;
};

class FDerivedDataBackendStaticGraph final : public FDerivedDataBackendGraph
{
public:
	FDerivedDataBackendStaticGraph()
		: MountPakCommand(
			TEXT("DDC.MountPak"),
			*LOCTEXT("CommandText_DDCMountPak", "Mounts read-only pak file").ToString(),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FDerivedDataBackendStaticGraph::MountPakCommandHandler))
		, UnmountPakCommand(
			TEXT("DDC.UnmountPak"),
			*LOCTEXT("CommandText_DDCUnmountPak", "Unmounts read-only pak file").ToString(),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FDerivedDataBackendStaticGraph::UnmountPakCommandHandler))
		, LoadReplayCommand(
			TEXT("DDC.LoadReplay"),
			*LOCTEXT("CommandText_DDCLoadReplay", "Loads a cache replay file created by -DDC-ReplaySave=<Path>").ToString(),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FDerivedDataBackendStaticGraph::LoadReplayCommandHandler))
	{
		check(!StaticGraph);
		StaticGraph = this;

		FString GraphName;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-DDC="), GraphName, /*bShouldStopOnSeparator*/ false))
		{
			GraphName = GDerivedDataCacheGraphName.GetValueOnGameThread();
		}

		const TCHAR* const DefaultGraphName = FApp::IsEngineInstalled() ? TEXT("Installed") : TEXT("Default");
		const TCHAR* const LegacyDefaultGraphName = FApp::IsEngineInstalled() ? TEXT("InstalledDerivedDataBackendGraph") : TEXT("DerivedDataBackendGraph");

		// Try to use the graph from DDC.Graph or -DDC=...
		if (!GraphName.IsEmpty() && GraphName != DefaultGraphName && !CreateGraph(GraphName))
		{
			ResetGraph();
			UE_LOGFMT(LogDerivedDataCache, Warning,
				"Failed to create graph '{Graph}'. Attempting to create the default graph...", GraphName);
		}

		// UE_DEPRECATED(5.8, "Remove the legacy default block after the standard deprecation period.")
		// Try to use the legacy default graph.
		if (!HasRoot() && GConfig->DoesSectionExist(LegacyDefaultGraphName, GEngineIni) && !CreateGraph(LegacyDefaultGraphName))
		{
			ResetGraph();
		}

		// Try to use the default graph.
		if (!HasRoot() && !CreateGraph(DefaultGraphName))
		{
			ICacheStoreOwner* Owner = GetOwner();
			TStringBuilder<256> GraphConfig;
			if (!TryFindCacheGraphConfig(DefaultGraphName, GraphConfig) &&
				!TryFindCacheGraphConfig(LegacyDefaultGraphName, GraphConfig))
			{
				UE_LOGFMT(LogDerivedDataCache, Fatal,
					"Failed to create default cache graph '{Graph}' because its config is missing in the '{Config}' config.",
					DefaultGraphName, GEngineIni);
			}
			else if (FParse::Param(FCommandLine::Get(), TEXT("DDC-ForceMemoryCache")))
			{
				UE_LOGFMT(LogDerivedDataCache, Error,
					"Unable to use default cache graph '{Graph}' because there are no {MissingTypes} nodes available.",
					DefaultGraphName,
					Owner->HasAllFlags(ECacheStoreFlags::Query) ? "writable" :
					Owner->HasAllFlags(ECacheStoreFlags::Store) ? "readable" : "readable or writable");
				IMemoryCacheStore* Memory = nullptr;
				CreateMemoryCacheStore(Memory, TEXT("ForceMemoryCache"), TEXT(""), Owner);
				check(Owner->HasAllFlags(ECacheStoreFlags::Query | ECacheStoreFlags::Store));
			}
			else
			{
				const bool bAllowsNoActiveStore = FParse::Param(FCommandLine::Get(), TEXT("DDC-AllowNoActiveStores"));
				const ANSICHAR* MissingTypes = 
					Owner->HasAllFlags(ECacheStoreFlags::Query) ? "writable" :
					Owner->HasAllFlags(ECacheStoreFlags::Store) ? "readable" : "readable or writable";
#if WITH_EDITOR
				if (!FApp::IsUnattended() && !IsRunningCommandlet() && !GIsRunningUnattendedScript)
				{
					const FString StoreId = TEXT("Epic Games");
					const FString SectionName = TEXT("GlobalDataCachePath");
					const FString KeyName = TEXT("UE-LocalDataCachePath");

					//only offer to reset local data cache path if it is already set
					if (FString LocalDataCachePath; FPlatformMisc::GetStoredValue(StoreId, SectionName, KeyName, LocalDataCachePath))
					{
						const FText ErrorTitle = LOCTEXT("DDC_NoActiveStore_ErrorMsgTitle", "Derived Data Cache Error");
						const FText ErrorMessage = FText::Format(LOCTEXT("DDC_NoActiveStore_ErrorMsgText",
							"Unable to use default cache graph '{0}'.\n\n"
							"The local cache path is currently overridden by the setting\nUE-LocalDataCachePath: {1}\n\n"
							"Do you want to reset this setting and restart the editor?"), 
							FText::FromString(DefaultGraphName), FText::FromString(LocalDataCachePath));
						const EAppReturnType::Type Result = FPlatformMisc::MessageBoxExt(EAppMsgType::YesNo, *ErrorMessage.ToString(), *ErrorTitle.ToString());
						if (Result == EAppReturnType::Yes)
						{
							UE_CLOGFMT(!bAllowsNoActiveStore, LogDerivedDataCache, Error,
								"Unable to use default cache graph '{Graph}' because there are no {MissingTypes} nodes available."
								"'UE-LocalDataCachePath' setting will be reset.",
								DefaultGraphName, MissingTypes);

							FPlatformMisc::DeleteStoredValue(StoreId, SectionName, KeyName);
							FPlatformProcess::CreateProc(FPlatformProcess::ExecutablePath(), FCommandLine::GetOriginal(),
								/*bLaunchDetached*/true, /*bLaunchHidden*/false, /*bLaunchReallyHidden*/false,
								/*OutProcessId*/nullptr, /*PriorityModifier*/0, /*OptionalWorkingDirectory*/nullptr, /*PipeWriteChild*/nullptr);
							FPlatformMisc::RequestExit(/*Force*/false);
							return;
						}
					}
				}
#endif
				UE_CLOGFMT(!bAllowsNoActiveStore, LogDerivedDataCache, Fatal,
					"Unable to use default cache graph '{Graph}' because there are no {MissingTypes} nodes available. "
					"Add -DDC-ForceMemoryCache to the command line to bypass this if you need access "
					"to the editor settings to fix the cache configuration.",
					DefaultGraphName, MissingTypes);
			}
		}

		PostCreateGraph();
	}

	~FDerivedDataBackendStaticGraph() final
	{
		check(StaticGraph == this);
		StaticGraph = nullptr;
		Replays.Empty();
	}

	static FORCEINLINE FDerivedDataBackendGraph& GetStatic()
	{
		check(StaticGraph);
		return *StaticGraph;
	}

private:
	void MountPakCommandHandler(const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogDerivedDataCache, Log, TEXT("Usage: DDC.MountPak PakFilename"));
			return;
		}
		MountPakFile(*Args[0]);
	}

	void UnmountPakCommandHandler(const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogDerivedDataCache, Log, TEXT("Usage: DDC.UnmountPak PakFilename"));
			return;
		}
		UnmountPakFile(*Args[0]);
	}

	void LoadReplayCommandHandler(const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogDerivedDataCache, Log, TEXT("Usage: DDC.LoadReplay ReplayPath"
				" [Methods=Get+GetValue+GetChunks]"
				" [Rate=<0-100>]"
				" [Types=Type1[@Rate1][+Type2[@Rate2]]..."
				" [Salt=PositiveInt32]"
				" [Priority=<Lowest-Blocking>]"
				" [AddPolicy=Query,SkipData]"
				" [RemovePolicy=SkipMeta]"));
			return;
		}

		TStringBuilder<512> JoinedArgs;
		JoinedArgs.Join(MakeArrayView(Args).RightChop(1), TEXT(' '));

		FCacheReplayReader Replay(&GetRoot());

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

		Replay.ReadFromFileAsync(*Args[0], GetOwner());
		Replays.Add(MoveTemp(Replay));
	}

private:
	inline static FDerivedDataBackendStaticGraph* StaticGraph;

	FAutoConsoleCommand MountPakCommand;
	FAutoConsoleCommand UnmountPakCommand;

	FAutoConsoleCommand LoadReplayCommand;
	TArray<FCacheReplayReader> Replays;
};

} // UE::DerivedData

namespace UE::DerivedData
{

FDerivedDataBackend* FDerivedDataBackend::CreateStatic()
{
	return new FDerivedDataBackendStaticGraph();
}

FDerivedDataBackend& FDerivedDataBackend::GetStatic()
{
	return FDerivedDataBackendStaticGraph::GetStatic();
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

enum class EBackendDebugKeyState
{
	None,
	HitGet,
	MissGet,
};

struct Private::FBackendDebugMissState
{
	FCriticalSection Lock;
	TMap<FCacheKey, EBackendDebugKeyState> Keys;
};

FBackendDebugOptions::FBackendDebugOptions()
{
	SimulateMissState = MakePimpl<Private::FBackendDebugMissState>();
}

/**
 * Parse debug options for the provided node name. Returns true if any options were specified
 */
bool FBackendDebugOptions::ParseFromTokens(FBackendDebugOptions& OutOptions, const TCHAR* InNodeName, const TCHAR* InInputTokens)
{
	// Check if the input stream has any DDC options for this node.
	TStringBuilder<64> Prefix(InPlace, TEXTVIEW("-DDC-"), InNodeName, '-');
	if (UE::String::FindFirst(InInputTokens, Prefix, ESearchCase::IgnoreCase) == INDEX_NONE)
	{
		return false;
	}

	// Look for -DDC-Local-MissRate=, -DDC-Shared-MissRate=, etc.
	float MissRate = 0.0f;
	FParse::Value(InInputTokens, *WriteToString<64>(Prefix, TEXTVIEW("MissRate=")), MissRate);

	// Look for -DDC-Local-MissTypes=AnimSeq+Audio, -DDC-Shared-MissTypes=AnimSeq+Audio, etc.
	// Look for -DDC-Local-MissKeys=StaticMesh/<Hash>+Texture/<Hash>, -DDC-Shared-MissKeys=StaticMesh/<Hash>+Texture/<Hash>, etc.
	OutOptions.SimulateMissFilter = FCacheKeyFilter::Parse(InInputTokens,
		*WriteToString<64>(Prefix, TEXTVIEW("MissTypes=")),
		*WriteToString<64>(Prefix, TEXTVIEW("MissKeys=")), MissRate);

	// Look for -DDC-Local-MissSalt=, -DDC-Shared-MissSalt=, etc.
	uint32 Salt = 0;
	if (FParse::Value(InInputTokens, *WriteToString<64>(Prefix, TEXTVIEW("MissSalt=")), Salt))
	{
		OutOptions.SimulateMissFilter.SetSalt(Salt);
	}

	UE_CLOGF(OutOptions.SimulateMissFilter.RequiresSalt(), LogDerivedDataCache, Display,
		"%ls: Using salt %lsMissSalt=%u to filter cache keys to simulate misses on.",
		InNodeName, *Prefix, OutOptions.SimulateMissFilter.GetSalt());

	return true;
}

bool FBackendDebugOptions::ShouldSimulatePutMiss(const FCacheKey& Key)
{
	if (!SimulateMissFilter.IsMatch(Key))
	{
		return false;
	}

	Private::FBackendDebugMissState& State = *SimulateMissState.Get();
	const uint32 KeyHash = GetTypeHash(Key);

	FScopeLock Lock(&State.Lock);
	State.Keys.AddByHash(KeyHash, Key, EBackendDebugKeyState::HitGet);
	return false;
}

bool FBackendDebugOptions::ShouldSimulateGetMiss(const FCacheKey& Key)
{
	if (!SimulateMissFilter.IsMatch(Key))
	{
		return false;
	}

	Private::FBackendDebugMissState& State = *SimulateMissState.Get();
	const uint32 KeyHash = GetTypeHash(Key);

	FScopeLock Lock(&State.Lock);
	return State.Keys.FindOrAddByHash(KeyHash, Key, EBackendDebugKeyState::MissGet) == EBackendDebugKeyState::MissGet;
}

} // UE::DerivedData

namespace UE::DerivedData::Private
{

ICache* TryCreateCache(FStringView GraphNameOrConfig)
{
	return FDerivedDataBackendGraph::TryCreate(GraphNameOrConfig);
}

} // UE::DerivedData::Private

#undef LOCTEXT_NAMESPACE
