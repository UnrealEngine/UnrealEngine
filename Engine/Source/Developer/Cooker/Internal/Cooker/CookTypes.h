// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/PackageReader.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Cooker/CookCoreTypes.h"
#include "Cooker/CookProfilingPrivate.h"
#include "Cooker/MPCollector.h"
#include "CookOnTheSide/CookOnTheFlyServer.h" // ECookTickFlags
#include "DerivedDataRequestOwner.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMath.h"
#include "HAL/Platform.h"
#include "Logging/LogMacros.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/PackageWriter.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/CookEnums.h"
#include "UObject/NameTypes.h"
#include "UObject/SavePackage.h"

#define UE_API COOKER_API

class FCbFieldView;
class FCbWriter;
class ITargetPlatform;
struct FWeakObjectPtr;
namespace UE::DerivedData { class FBuildDefinition; }
namespace UE::Cook { class ICookArtifactView; }
namespace UE::Cook { enum class EReachability : uint8; }
namespace UE::Cook { struct FBeginCookConfigSettings; }
namespace UE::Cook { struct FConstructPackageData; }
namespace UE::Cook { struct FCookByTheBookOptions; }
namespace UE::Cook { struct FCookOnTheFlyOptions; }
namespace UE::Cook { struct FInitializeConfigSettings; }
namespace UE::Cook { struct FInstigator; }
struct FGuid;

FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FBeginCookConfigSettings& Value);
bool LoadFromCompactBinary(FCbFieldView Field, UE::Cook::FBeginCookConfigSettings& OutValue);
FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FConstructPackageData& PackageData);
bool LoadFromCompactBinary(FCbFieldView Field, UE::Cook::FConstructPackageData& PackageData);
FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FCookByTheBookOptions& Value);
bool LoadFromCompactBinary(FCbFieldView Field, UE::Cook::FCookByTheBookOptions& OutValue);
FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FCookOnTheFlyOptions& Value);
bool LoadFromCompactBinary(FCbFieldView Field, UE::Cook::FCookOnTheFlyOptions& OutValue);
FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FInitializeConfigSettings& Value);
bool LoadFromCompactBinary(FCbFieldView Field, UE::Cook::FInitializeConfigSettings& OutValue);

#define COOK_CHECKSLOW_PACKAGEDATA 0
#define DEBUG_COOKONTHEFLY 0

LLM_DECLARE_TAG(Cooker_CachedPlatformData);
DECLARE_LOG_CATEGORY_EXTERN(LogCookGenerationHelper, Log, All);

namespace UE::Cook
{
	class FDeterminismManager;
	struct FPlatformData;

	/** Temporary-lifetime data about the current tick of the cooker. */
	struct FTickStackData
	{
		/** Time at which the current iteration of the DecideCookAction loop started. */
		double LoopStartTime = 0.;
		/** A bitmask of flags of type enum ECookOnTheSideResult that were set during the tick. */
		uint32 ResultFlags = 0;
		/**
		 * The CookerTimer for the current tick. Used by slow reentrant operations that need to check whether they
		 * have timed out.
		 */
		FCookerTimer Timer;
		/** CookFlags describing details of the caller's desired behavior for the current tick. */
		ECookTickFlags TickFlags;

		bool bCookComplete = false;
		bool bCookCancelled = false;

		explicit FTickStackData(float TimeSlice, ECookTickFlags InTickFlags)
			:Timer(TimeSlice), TickFlags(InTickFlags)
		{
		}
	};

	/** Placeholder to handle executing BuildDefinitions for requested but not-yet-loaded packages. */
	class FBuildDefinitions
	{
	public:
		FBuildDefinitions();
		~FBuildDefinitions();

		void AddBuildDefinitionList(FName PackageName, const ITargetPlatform* TargetPlatform,
			TConstArrayView<UE::DerivedData::FBuildDefinition> BuildDefinitionList);
		bool TryRemovePendingBuilds(FName PackageName);
		void Wait();
		void Cancel();

	private:
		bool bTestPendingBuilds = false;
		struct FPendingBuildData
		{
			bool bTryRemoved = false;
		};
		TMap<FName, FPendingBuildData> PendingBuilds;
	};

	struct FInitializeConfigSettings
	{
	public:
		void LoadLocal(const FString& InOutputDirectoryOverride);
		void CopyFromLocal(const UCookOnTheFlyServer& COTFS);
		void MoveToLocal(UCookOnTheFlyServer& COTFS);
	private:
		template <typename SourceType, typename TargetType>
		void MoveOrCopy(SourceType&& Source, TargetType&& Target);

	public:
		FString OutputDirectoryOverride;
		int32 MaxConcurrentShaderJobs = 0;
		uint32 PackagesPerGC = 0;
		float MemoryExpectedFreedToSpreadRatio = 0.f;
		double IdleTimeToGC = 0.;
		uint64 MemoryMaxUsedVirtual = 0;
		uint64 MemoryMaxUsedPhysical = 0;
		uint64 MemoryMinFreeVirtual = 0;
		uint64 MemoryMinFreePhysical = 0;
		FGenericPlatformMemoryStats::EMemoryPressureStatus MemoryTriggerGCAtPressureLevel;
		int32 MinFreeUObjectIndicesBeforeGC = 0;
		int32 MaxNumPackagesBeforePartialGC = 0;
		int32 SoftGCStartNumerator = 0;
		int32 SoftGCDenominator = 1;
		float SoftGCTimeFractionBudget = 0.f;
		float SoftGCMinimumPeriodSeconds = 0.f;
		TArray<FString> ConfigSettingDenyList;
		/** max number of objects of a specific type which are allowed to async cache at once */
		TMap<FName, int32> MaxAsyncCacheForType;
		bool bUseSoftGC = false;
		bool bRandomizeCookOrder = false;

		friend FCbWriter& ::operator<<(FCbWriter& Writer, const UE::Cook::FInitializeConfigSettings& Value);
		friend bool ::LoadFromCompactBinary(FCbFieldView Field, UE::Cook::FInitializeConfigSettings& Value);
	};

	struct FBeginCookConfigSettings
	{
		/** Initialize NeverCookPackageList from packaging settings and platform-specific sources. */
		void LoadLocal(FBeginCookContext& BeginContext);
		/** Helper for LoadLocal: Loads the nevercook settings. */
		void LoadNeverCookLocal(FBeginCookContext& BeginContext);
		/** Helper for LoadLocal: Loads and validates the TargetReachability settings. */
		void LoadRequiredReachabilityLocal(FBeginCookContext& BeginContext);
		/** Helper for LoadLocal: Loads whether the CookImportsChecker is enabled. */
		void LoadCookImportsCheckerEnabledLocal(FBeginCookContext& BeginContext);
		/** Helper for FCookWorkerServer: populate *this by copying from COTFS's copy of the settings. */
		void CopyFromLocal(const UCookOnTheFlyServer& COTFS);

		ERequiredReachability RequiredReachability = ERequiredReachability::UsedInGame;
		bool bLegacyBuildDependencies = false;
		bool bLegacyBuildDependenciesDueToNoZenStore = false;
		bool bDependencyTrackingEnabled = true;
		bool bKeepRuntimeDependencyCache = false;
		bool bCookIncrementalAllowAllClasses = false;
		bool bRuntimeDependenciesDebug = false;
		bool bCookImportsCheckerEnabled = false;
		TArray<FName> NeverCookPackageList;
		TMap<const ITargetPlatform*, TSet<FName>> PlatformSpecificNeverCookPackages;

		friend FCbWriter& ::operator<<(FCbWriter& Writer, const UE::Cook::FBeginCookConfigSettings& Value);
		friend bool ::LoadFromCompactBinary(FCbFieldView Field, UE::Cook::FBeginCookConfigSettings& Value);
	};

	extern FGuid CookIncrementalVersion;
	extern FGuid ProjectCookIncrementalVersion;

	/**
	 * Sets the -Match switch (e.g. Match "TargetPlatform=") on the process command line to NewValue: removes every copy of the
	 * switch, as readers take the first match and would pick up a stale copy, then appends the switch with NewValue. An empty
	 * NewValue only removes the switch.
	 *
	 * @return false if the new command line would not fit in FCommandLine::MaxCommandLineSize, in which case the command line
	 *         is left unchanged, or if FCommandLine::Set fails.
	 */
	bool TrySetCommandLineValue(const TCHAR* Match, FStringView NewValue);
	
} // namespace UE::Cook

//////////////////////////////////////////////////////////////////////////
// Cook by the book options

namespace UE::Cook
{

struct FCookByTheBookOptions
{
public:
	// Process-lifetime variables
	TSet<FName>						StartupPackages;

	// Session-lifetime variables
	/**
	 * The list of UObjects that existed at the start of the cook. This is used to tell which UObjects
	 * were created during the cook.
	 */
	TArray<FWeakObjectPtr>			SessionStartupObjects;

	/** DlcName setup if we are cooking dlc will be used as the directory to save cooked files to */
	FString							DlcName;

	/** If cooking DLC or a patch, the release version of the basegame it is based on. */
	FString							BasedOnReleaseVersion;

	/** Create a release from this manifest and store it in the releases directory for this game. */
	FString							CreateReleaseVersion;

	/**
	 * Mapping from source packages to their localized variants (based on the culture list in
	 * FCookByTheBookStartupOptions)
	 */
	TMap<FName, TArray<FName>>		SourceToLocalizedPackageVariants;
	/** List of all the cultures (e.g. "en") that need to be cooked */
	TArray<FString>					AllCulturesToCook;

	/** Timing information about cook by the book */
	double							CookTime = 0.0;
	double							CookStartTime = 0.0;

	ECookByTheBookOptions			StartupOptions = ECookByTheBookOptions::None;

	/** Should we generate streaming install manifests (only valid option in cook by the book) */
	bool							bGenerateStreamingInstallManifests = false;

	/** Should we generate a separate manifest for map dependencies */
	bool							bGenerateDependenciesForMaps = false;

	/** error when detecting engine content being used in this cook */
	bool							bErrorOnEngineContentUse = false;
	/** this is a flag for dlc, will allow DLC to be cook when the fixed base might be missing references. */
	bool							bAllowUncookedAssetReferences = false;
	bool							bSkipHardReferences = false;
	bool							bSkipSoftReferences = false;
	bool							bCookSoftPackageReferences = false;
	bool							bCookAgainstFixedBase = false;
	bool							bDlcLoadMainAssetRegistry = false;
	/** True when performing a DLC plugin only cook, always ignores references outside the DLC path. */
	bool							bDlcPluginOnly = false;
	/** True if CookByTheBook is being run in cooklist mode and will not be loading/saving packages. */
	bool							bCookList = false;

	void ClearSessionData()
	{
		FCookByTheBookOptions EmptyOptions;
		// Preserve Process-lifetime variables
		EmptyOptions.StartupPackages = MoveTemp(StartupPackages);
		*this = MoveTemp(EmptyOptions);
	}

	friend FCbWriter& ::operator<<(FCbWriter& Writer, const UE::Cook::FCookByTheBookOptions& Value);
	friend bool ::LoadFromCompactBinary(FCbFieldView Field, UE::Cook::FCookByTheBookOptions& Value);
};

//////////////////////////////////////////////////////////////////////////
// Cook on the fly startup options
struct FCookOnTheFlyOptions
{
	/** What port the network file server or the I/O store connection server should bind to */
	int32 Port = -1;
	/**
	 * Whether the network file server should use a platform-specific communication protocol instead of TCP (used when
	 * bZenStore == false)
	 */
	bool bPlatformProtocol = false;

	friend FCbWriter& ::operator<<(FCbWriter& Writer, const UE::Cook::FCookOnTheFlyOptions& Value);
	friend bool ::LoadFromCompactBinary(FCbFieldView Field, UE::Cook::FCookOnTheFlyOptions& Value);
};

/** Enum used by FDiscoveredPlatformSet to specify what source it will use for the set of platforms. */
enum class EDiscoveredPlatformSet
{
	EmbeddedList,
	EmbeddedBitField,
	CopyFromInstigator,
	Count,
};

/**
 * A provider of a set of platforms to mark reachable for a discovered package. It might be an embedded list or
 * it might hold instructions for where to get the platforms from other context data.
 */
struct FDiscoveredPlatformSet
{
	FDiscoveredPlatformSet(EDiscoveredPlatformSet InSource = EDiscoveredPlatformSet::EmbeddedList);
	explicit FDiscoveredPlatformSet(TConstArrayView<const ITargetPlatform*> InPlatforms);
	explicit FDiscoveredPlatformSet(const TBitArray<>& InOrderedPlatformBits);
	~FDiscoveredPlatformSet();
	FDiscoveredPlatformSet(const FDiscoveredPlatformSet& Other);
	FDiscoveredPlatformSet(FDiscoveredPlatformSet&& Other);
	FDiscoveredPlatformSet& operator=(const FDiscoveredPlatformSet& Other);
	FDiscoveredPlatformSet& operator=(FDiscoveredPlatformSet&& Other);

	EDiscoveredPlatformSet GetSource() const { return Source; }

	void RemapTargetPlatforms(const TMap<ITargetPlatform*, ITargetPlatform*>& Remap);
	void OnRemoveSessionPlatform(const ITargetPlatform* Platform, int32 RemovedIndex);
	void OnPlatformAddedToSession(const ITargetPlatform* Platform);
	/** Returns the platforms specified by this set for ANY of the given Reachability bits. */
	TConstArrayView<const ITargetPlatform*> GetPlatformsAny(UCookOnTheFlyServer& COTFS,
		FInstigator* Instigator, TConstArrayView<const ITargetPlatform*> OrderedPlatforms, EReachability Reachability,
		TArray<const ITargetPlatform*, TInlineAllocator<ExpectedMaxNumPlatforms>>& OutBuffer) const;
	/** If the current type is EmbeddedBitField, change it to EmbeddedList. */
	void ConvertFromBitfield(TConstArrayView<const ITargetPlatform*> OrderedPlatforms);
	/**
	 * If the current type is EmbeddedList, change it to EmbeddedBitfield. Asserts if the type is already
	 * EmbeddedBitfield.
	 */
	void ConvertToBitfield(TConstArrayView<const ITargetPlatform*> OrderedPlatforms);

private:
	void DestructUnion();
	void ConstructUnion();
	friend void WriteToCompactBinary(FCbWriter& Writer, const FDiscoveredPlatformSet& Value,
		TConstArrayView<const ITargetPlatform*> OrderedSessionPlatforms);
	friend bool LoadFromCompactBinary(FCbFieldView Field, FDiscoveredPlatformSet& OutValue,
		TConstArrayView<const ITargetPlatform*> OrderedSessionPlatforms);

	union 
	{
		TArray<const ITargetPlatform*> Platforms;
		TBitArray<> OrderedPlatformBits;
	};
	EDiscoveredPlatformSet Source;
};

/** Platform-specific data about each ICookArtifact during cook start. */
struct FCookArtifactsCurrentSettings
{
	FConfigFile Settings;
	bool bRequestInvalidate = false;
};

FString InstigatorChainToString(TConstArrayView<FInstigator> Chain, FStringView FinalTargetToAppend = FStringView());

/** Data necessary to create an FPackageData without checking the disk, for e.g. AddExistingPackageDatasForPlatform */
struct FConstructPackageData
{
	friend FCbWriter& ::operator<<(FCbWriter& Writer, const FConstructPackageData& PackageData);
	friend bool ::LoadFromCompactBinary(FCbFieldView Field, FConstructPackageData& PackageData);

	FName PackageName;
	FName NormalizedFileName;
};

} // namespace UE::Cook


/** Helper struct for FBeginCookContext; holds the context data for each platform being cooked */
struct FBeginCookContextPlatform
{
	ITargetPlatform* TargetPlatform = nullptr;
	UE::Cook::FPlatformData* PlatformData = nullptr;
	TMap<UE::Cook::ICookArtifact*, UE::Cook::FCookArtifactsCurrentSettings> CookArtifactsCurrentSettings;

	/** If true, we are deleting all old results from the previous cook. If false, we are keeping the old results. */
	bool bFullBuild = false;
	/**
	 * If true, we will use results from the previous cook for the new cook, if present. If false, we will recook.
	 * -diffonly is the expected case where bFullBuild=false but bAllowIncrementalResults=false.
	 */
	bool bAllowIncrementalResults = true;
	/** If true, a cook has already been run in the current process and we still have results from it. */
	bool bHasMemoryResults = false;
	/** If true, we should delete the in-memory results from an earlier cook in the same process, if we have any. */
	bool bClearMemoryResults = false;
	/**
	 * If true, we should load results that previous cooks left on disk into the current cook's results; this is 
	 * required for incremental cooks and is one way to cook with LegacyIterative cooks.
	 */
	bool bPopulateMemoryResultsFromDiskResults = false;
	/**
	 * If true we are cooking with legacyiterative, from results in a shared build (e.g. from buildfarm) rather than
	 * from our previous cook.
	 */
	bool bLegacyIterativeSharedBuild = false;
	/**
	 * If true we are a CookWorker, and we are working on a Sandbox directory that has already been populated by a
	 * remote Director process.
	 */
	bool bWorkerOnSharedSandbox = false;
};
FCbWriter& operator<<(FCbWriter& Writer, const FBeginCookContextPlatform& Value);
bool LoadFromCompactBinary(FCbFieldView Field, FBeginCookContextPlatform& Value);

/**
 * Data held on the stack and shared with multiple subfunctions when running StartCookByTheBook or 
 * StartCookOnTheFly
 */
struct FBeginCookContext
{
	FBeginCookContext(UCookOnTheFlyServer& InCOTFS)
		: COTFS(InCOTFS)
	{
	}

	const UCookOnTheFlyServer::FCookByTheBookStartupOptions* StartupOptions = nullptr;
	/** List of the platforms we are building, with startup context data about each one */
	TArray<FBeginCookContextPlatform> PlatformContexts;
	/** The list of platforms by themselves, for passing to functions that need just a list of platforms */
	TArray<ITargetPlatform*> TargetPlatforms;
	UCookOnTheFlyServer& COTFS;
	/** Set from -ForceRecook=CommandLine; the packages requested on the commandline are added to ForceRecookPackages. */
	bool bForceRecookCommandLinePackages = false;
};

/** Helper struct for FBeginCookContextForWorker; holds the context data for each platform being cooked */
struct FBeginCookContextForWorkerPlatform
{
	void Set(const FBeginCookContextPlatform& InContext);

	const ITargetPlatform* TargetPlatform = nullptr;
	/**
	 * If true, we are deleting all old results from disk and rebuilding every package. If false, we are building
	 * incrementally.
	 */
	bool bFullBuild = false;
};
FCbWriter& operator<<(FCbWriter& Writer, const FBeginCookContextForWorkerPlatform& Value);
bool LoadFromCompactBinary(FCbFieldView Field, FBeginCookContextForWorkerPlatform& Value);

/** Data from the director's FBeginCookContext that needs to be copied to workers. */
struct FBeginCookContextForWorker
{
	void Set(const FBeginCookContext& InContext);

	/** True after Set: a cook always has at least one platform. */
	bool IsInitialized() const { return PlatformContexts.Num() > 0; }

	/** List of the platforms we are building, with startup context data about each one */
	TArray<FBeginCookContextForWorkerPlatform> PlatformContexts;
};
FCbWriter& operator<<(FCbWriter& Writer, const FBeginCookContextForWorker& Value);
bool LoadFromCompactBinary(FCbFieldView Field, FBeginCookContextForWorker& Value);

LLM_DECLARE_TAG(Cooker);

extern float GCookProgressWarnBusyTime;

inline constexpr float TickCookableObjectsFrameTime = .100f;

/**
 * The linker results for a single realm of a package save
 * (e.g. the main package or the optional package that extends the main package for optionally packaged data)
 */
struct FPackageReaderResults
{
	TMap<FSoftObjectPath, FPackageReader::FObjectData> Exports;
	TMap<FSoftObjectPath, FPackageReader::FObjectData> Imports;
	TMap<FName, bool> SoftPackageReferences;
	bool bValid = false;
};

/** The linker results of saving a package. A SavePackage can have multiple outputs (for e.g. optional realm). */
struct FMultiPackageReaderResults
{
	FPackageReaderResults Realms[2];
	ESavePackageResult Result;
};

/** Save the package and read the LinkerTables of its saved data. */
FMultiPackageReaderResults GetSaveExportsAndImports(UE::Cook::ICookHost& Host, UPackage* Package, UObject* Asset, FSavePackageArgs SaveArgs);

IPackageWriter::ECommitStatus PackageResultToCommitStatus(ESavePackageResult Result);

extern int32 GCookProgressDisplay;

/**
 * Uses the FMessageLog to log a message
 *
 * @param Message to log
 * @param Severity of the message
 */
UE_API void LogCookerMessage(const FString& MessageText, EMessageSeverity::Type Severity);

#undef UE_API
