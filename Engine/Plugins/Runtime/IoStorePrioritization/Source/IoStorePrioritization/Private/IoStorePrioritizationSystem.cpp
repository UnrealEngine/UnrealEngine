// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStorePrioritizationSystem.h"
#include "Async/UniqueLock.h"
#include "HAL/PlatformTime.h"
#include "IO/HttpIoDispatcher.h"
#include "IO/IoChunkMetadataSink.h"
#include "IO/IoDispatcherPrioritizer.h"
#include "IoStorePrioritizationLLM.h"
#include "IoStorePrioritizationLog.h"
#include "Misc/ScopeLock.h"
#include "Logging/LogMacros.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "IO/IoDispatcher.h"
#include "IoStoreCompositeMetadataProvider.h"
#include "IoStoreSystemMetadataProvider.h"
#include "IoStoreAssetMetadataProvider.h"
#include "IoStoreAssetMetadataRegistry.h"
#include "Misc/CoreDelegates.h"
#include "Internationalization/Text.h"
#include "ProfilingDebugging/CountersTrace.h"

DEFINE_LOG_CATEGORY(LogIoStorePrioritization);

static int32 GIoStorePrioritizationEnabled = 0;

// CVar — controls whether the prioritization plugin is wired up to the I/O
// pipeline. The startup-time gate decision is made by
// FIoStorePrioritizationModule::StartupModule via direct GConfig lookup
// (because LoadConsoleVariablesFromINI runs AFTER the PostConfigInit plugin
// load that contains StartupModule, so the CVar's runtime value still
// reflects its C++ default at that point — GConfig already has the platform
// layer composed).
//
// The CVar is ALSO live at runtime as a one-way activation switch: the
// module installs an OnChangedDelegate listener so a console-side
// `IoStore.PrioritizationEnabled 1` can lazily Activate() the plugin from a
// dormant state (useful for dev / regression-testing on platforms that
// didn't opt in via config). Runtime 1→0 is logged and ignored — the safe
// tear-down path requires changes to the sink lifetime model (a separate
// follow-up); restart with platform config to disable.
//
// Default is OFF. Platforms that want the system on at startup opt in via
// platform-specific config — see Config/Windows/WindowsEngine.ini in this
// plugin for the Win64 opt-in.
static FAutoConsoleVariableRef CVar_IoStorePrioritizationEnabled(
	TEXT("IoStore.PrioritizationEnabled"),
	GIoStorePrioritizationEnabled,
	TEXT("Zero (default) leaves the IoStore prioritization plugin dormant. Non-zero registers the plugin. ")
	TEXT("Set in platform-specific config to opt-in per platform (e.g. Config/Windows/WindowsEngine.ini ")
	TEXT("enables it on Win64). Can also be set at runtime to lazily activate (0→1) — useful for dev ")
	TEXT("testing. Runtime 1→0 disable is ignored; restart with config to dormant the plugin."),
	ECVF_Default);

#if !UE_BUILD_SHIPPING
static bool GDisplayRules = false;
static FAutoConsoleVariableRef CVar_DisplayRules(
	TEXT("IoStore.DisplayRules"),
	GDisplayRules,
	TEXT("Enables on-screen display of prioritization rules with analytics"));

static int32 GDisplayRulesMaxEntries = 10;
static FAutoConsoleVariableRef CVar_DisplayRulesMaxEntries(
	TEXT("IoStore.DisplayRulesMaxEntries"),
	GDisplayRulesMaxEntries,
	TEXT("Maximum number of rules to display on screen (0 = all)"));
#endif

namespace UE::IoStore
{

//------------------------------------------------------------------------------
// FIoStorePrioritizationSystem::FCachedMetadata Implementation
//------------------------------------------------------------------------------

void FIoStorePrioritizationSystem::FCachedMetadata::SetProvider(TSharedPtr<IIoStoreMetadataProvider> InProvider)
{
	// Holds the previous provider until this function returns, so that if this was the last
	// reference, its destructor runs after Mutex is released and not while readers wait on it.
	TSharedPtr<IIoStoreMetadataProvider> OldProvider;

	{
		TUniqueLock Lock(Mutex);

		OldProvider		= MoveTemp(Provider);
		Provider		= MoveTemp(InProvider);
		LastUpdateTime	= 0.0;
	}
}

void FIoStorePrioritizationSystem::FCachedMetadata::AppendTo(TMap<FName, FIoStorePriorityValue>& OutMetadata)
{
	// The lock covers the reads as well as the refresh, because a refresh frees the maps that Append reads.
	TUniqueLock Lock(Mutex);

	if (!Provider.IsValid())
	{
		return;
	}

	const double CurrentTime = FPlatformTime::Seconds();
	if (CurrentTime - LastUpdateTime > 1.0)
	{
		PlayerContext = Provider->GetPlayerContext();
		SystemContext = Provider->GetSystemContext();
		LastUpdateTime = CurrentTime;
	}

	OutMetadata.Append(PlayerContext);
	OutMetadata.Append(SystemContext);
}

//------------------------------------------------------------------------------
// FIoStorePrioritizationSystem Implementation
//------------------------------------------------------------------------------

FIoStorePrioritizationSystem::FIoStorePrioritizationSystem()
	: FTSTickerObjectBase(0.0f) // Register with FTSTicker, tick every frame (we'll throttle internally)
	, bEnabled(true)
	, bInitialized(false)
	, PriorityUpdatesThisSecond(0)
	, RuleEvaluationsThisSecond(0)
	, LastAnalyticsReset(0.0)
	, TotalEvaluationTime(0.0)
	, TotalEvaluations(0)
{
}

FIoStorePrioritizationSystem::~FIoStorePrioritizationSystem()
{
	Shutdown();
}

void FIoStorePrioritizationSystem::Initialize(const TArray<FIoStorePriorityRule>& RuleRows, const FIoStorePrioritizationConfig& InConfig)
{
	if (bInitialized)
	{
		UE_LOGF(LogIoStorePrioritization, Warning, "IoStorePrioritizationSystem already initialized. Call Shutdown() first.");
		return;
	}

	Config = InConfig;
	bEnabled = InConfig.bEnabled;

	LoadRules(RuleRows);

	// Create composite metadata provider with default providers (Phase 1)
	// External code can add additional providers via AddMetadataProvider()
	TSharedPtr<FCompositeMetadataProvider> CompositeProvider = MakeShared<FCompositeMetadataProvider>();

	// Add system-level provider (Memory.AvailableMB, Network.ConnectionType)
	CompositeProvider->AddProvider(MakeShared<FIoStoreSystemMetadataProvider>());

	// Add asset-level provider (Asset.Type, Asset.LODLevel, Asset.SizeKB)
	// Uses global registry populated by streaming hooks
	CompositeProvider->AddProvider(MakeShared<FIoStoreAssetMetadataProvider>());

	SetMetadataProvider(CompositeProvider);

	LastAnalyticsReset = FPlatformTime::Seconds();

	// Mark initialized BEFORE publishing the interface pointers. If we set the
	// pointers first, a dispatcher-thread caller of GetPriority could race ahead
	// and observe a not-yet-initialized state.
	bInitialized = true;

	// Note: registration with FHttpIoDispatcher and IIoChunkMetadataSink lives
	// in the module's StartupModule / ShutdownModule so that the system can be
	// owned by a TSharedPtr (which the per-backend prioritizer ownership
	// requires) without the system itself needing to know about the SharedPtr.

#if !UE_BUILD_SHIPPING
	// Register delegate for on-screen display of rules
	OnScreenRulesDisplayHandle = FCoreDelegates::OnGetOnScreenMessages.AddRaw(this, &FIoStorePrioritizationSystem::DisplayRules);
#endif

	UE_LOGF(LogIoStorePrioritization, Log, "IoStorePrioritizationSystem initialized with %d rules, 2 default providers (auto-ticking every %.2fs) - %s",
		Rules.Num(), Config.UpdateInterval, bEnabled ? "ENABLED" : "DISABLED");

	if (!bEnabled)
	{
		UE_LOGF(LogIoStorePrioritization, Warning,
			UTF8TEXT("Prioritization system was constructed with FIoStorePrioritizationConfig::bEnabled=false — "
			"rule evaluation in GetPriority is short-circuited. Construct with bEnabled=true (the default) "
			"to evaluate rules."));
	}
}

void FIoStorePrioritizationSystem::Initialize(const FIoStorePrioritizationConfig& InConfig)
{
	LLM_SCOPE_IOSTORE_PRIORITIZATION();

	// Load rules from default config section
	TArray<FIoStorePriorityRule> LoadedRules = LoadPrioritizationRulesFromConfig(TEXT("DefaultPrioritizationRules"));

	if (LoadedRules.Num() == 0)
	{
		UE_LOGF(LogIoStorePrioritization, Log, "No rules loaded from [DefaultPrioritizationRules] config section");
	}

	// Call the main initialize function with loaded rules
	Initialize(LoadedRules, InConfig);
}

TArray<FIoStorePriorityRule> FIoStorePrioritizationSystem::LoadPrioritizationRulesFromConfig(const FString& ConfigSection)
{
	TArray<FIoStorePriorityRule> LoadedRules;

	if (!GConfig)
	{
		UE_LOGF(LogIoStorePrioritization, Error, "GConfig is not available");
		return LoadedRules;
	}

	FConfigBranch* ConfigBranch = GConfig->FindBranch(TEXT("IoStorePrioritization"), FString());
	if (!ConfigBranch)
	{
		UE_LOGF(LogIoStorePrioritization, Log, "Unable to find config for IoStorePrioritization");
		return LoadedRules;
	}

	// Load rule entries from config
	TArray<FString> RuleStrings;
	GConfig->GetArray(*ConfigSection, TEXT("Rules"), RuleStrings, ConfigBranch->IniPath);

	UE_LOGF(LogIoStorePrioritization, Log, "Loading rules from config section [%ls]: found %d entries", *ConfigSection, RuleStrings.Num());

	// Parse each rule entry using hand-rolled ImportTextItem.
	// (USTRUCT-based parsing crashed at PostConfigInit loading phase because the
	// UScriptStruct reflection isn't fully initialized that early.)
	for (int32 i = 0; i < RuleStrings.Num(); ++i)
	{
		const TCHAR* Buffer = *RuleStrings[i];
		FIoStorePriorityRule Rule;

		UE_LOGF(LogIoStorePrioritization, VeryVerbose, "Parsing rule %d: %ls", i, *RuleStrings[i]);

		if (!Rule.ImportTextItem(Buffer, 0, nullptr, nullptr))
		{
			UE_LOGF(LogIoStorePrioritization, Warning, "Failed to parse rule entry %d: %ls", i, *RuleStrings[i]);
			continue;
		}

		// Validate required fields
		if (Rule.RuleName.IsEmpty() || Rule.Expression.IsEmpty())
		{
			UE_LOGF(LogIoStorePrioritization, Warning, "Skipping invalid rule entry %d: RuleName and Expression are required (RuleName='%ls', Expression='%ls'). Raw config string: %ls",
				i, *Rule.RuleName, *Rule.Expression, *RuleStrings[i]);
			continue;
		}

		LoadedRules.Add(Rule);

		UE_LOGF(LogIoStorePrioritization, Verbose, "  Loaded rule [%d]: '%ls' | Expression: '%ls' | Priority: %d+%d | Order: %d | Enabled: %s",
			i, *Rule.RuleName, *Rule.Expression, Rule.BasePriority, Rule.PriorityBoost, Rule.Order, Rule.bEnabled ? "Yes" : "No");
	}

	UE_LOGF(LogIoStorePrioritization, Log, "Successfully loaded %d rules from [%ls]", LoadedRules.Num(), *ConfigSection);

	return LoadedRules;
}

void FIoStorePrioritizationSystem::Shutdown()
{
	if (!bInitialized)
	{
		return;
	}

	// FHttpIoDispatcher::SetPrioritizer(nullptr) and IIoChunkMetadataSink::Set(nullptr)
	// are owned by the module — the module holds the TSharedPtr and is responsible
	// for the lifecycle. By the time we get here, the module has already cleared
	// those, so no new dispatcher-thread calls will land on this instance.

	{
		FScopeLock Lock(&RulesMutex);
		Rules.Empty();
	}

	MetadataCache.SetProvider(nullptr);
	MetadataProvider.Reset();

#if !UE_BUILD_SHIPPING
	// Unregister on-screen display delegate
	if (OnScreenRulesDisplayHandle.IsValid())
	{
		FCoreDelegates::OnGetOnScreenMessages.Remove(OnScreenRulesDisplayHandle);
		OnScreenRulesDisplayHandle.Reset();
	}
#endif

	bInitialized = false;

	UE_LOGF(LogIoStorePrioritization, Log, "IoStorePrioritizationSystem shut down");
}

void FIoStorePrioritizationSystem::AddChunkMetadata(const FIoChunkId& ChunkId, TConstArrayView<FChunkMetadataEntry> Metadata)
{
	LLM_SCOPE_IOSTORE_PRIORITIZATION_METADATA();

	// Convert from the Core-level FChunkMetadataValue (TVariant<double, FName>) to the
	// plugin's internal FIoStorePriorityValue (which has an FEmptyVariantState slot for
	// the expression evaluator) and forward to the registry in one lock acquisition.
	TArray<TPair<FName, FIoStorePriorityValue>, TInlineAllocator<8>> Converted;
	Converted.Reserve(Metadata.Num());
	for (const FChunkMetadataEntry& Entry : Metadata)
	{
		if (Entry.Key.IsNone())
		{
			continue;
		}
		if (const double* AsDouble = Entry.Value.TryGet<double>())
		{
			Converted.Emplace(Entry.Key, MakePriorityValueNumber(*AsDouble));
		}
		else if (const FName* AsName = Entry.Value.TryGet<FName>())
		{
			Converted.Emplace(Entry.Key, MakePriorityValueFName(*AsName));
		}
	}
	FIoStoreAssetMetadataRegistry::Get().SetMetadataBatch(ChunkId, Converted);
}

void FIoStorePrioritizationSystem::RemoveChunkMetadata(const FIoChunkId& ChunkId)
{
	FIoStoreAssetMetadataRegistry::Get().RemoveChunk(ChunkId);
}

void FIoStorePrioritizationSystem::OnChunkCompleted(const FIoChunkId& ChunkId)
{
	// The generic chunk-completion hook in Core fans out to any subscriber that
	// wants to react. Our reaction: free the metadata we cached for this chunk,
	// because nothing will ever re-prioritize it now and otherwise the registry
	// grows unbounded for the lifetime of the session.
	FIoStoreAssetMetadataRegistry::Get().RemoveChunk(ChunkId);
}

bool FIoStorePrioritizationSystem::GetChunkMetadata(const FIoChunkId& ChunkId, TMap<FName, FChunkMetadataValue>& OutValues) const
{
	// Read from registry, convert FIoStorePriorityValue -> FChunkMetadataValue
	TMap<FName, FIoStorePriorityValue> Internal;
	if (!FIoStoreAssetMetadataRegistry::Get().GetMetadata(ChunkId, Internal))
	{
		return false;
	}
	OutValues.Reserve(Internal.Num());
	for (const TPair<FName, FIoStorePriorityValue>& KV : Internal)
	{
		if (const double* AsDouble = KV.Value.TryGet<double>())
		{
			OutValues.Add(KV.Key, FChunkMetadataValue(TInPlaceType<double>(), *AsDouble));
		}
		else if (const FName* AsName = KV.Value.TryGet<FName>())
		{
			OutValues.Add(KV.Key, FChunkMetadataValue(TInPlaceType<FName>(), *AsName));
		}
	}
	return true;
}

void FIoStorePrioritizationSystem::ReloadRules(const TArray<FIoStorePriorityRule>& RuleRows)
{
	LoadRules(RuleRows);

	UE_LOGF(LogIoStorePrioritization, Log, "Reloaded %d rules", Rules.Num());

	// Ask the dispatcher to re-evaluate priorities now that rules have changed.
	if (bInitialized)
	{
		IIoDispatcherPrioritizer::RequestPriorityUpdate();
	}
}

void FIoStorePrioritizationSystem::UpdateConfig(const FIoStorePrioritizationConfig& NewConfig)
{
	Config = NewConfig;
	UE_LOGF(LogIoStorePrioritization, Log, "Configuration updated");
}

void FIoStorePrioritizationSystem::SetMetadataProvider(TSharedPtr<IIoStoreMetadataProvider> Provider)
{
	MetadataProvider = Provider;
	MetadataCache.SetProvider(Provider);

	UE_LOGF(LogIoStorePrioritization, Log, "Metadata provider %s", Provider.IsValid() ? "set" : "cleared");
}

void FIoStorePrioritizationSystem::AddMetadataProvider(TSharedPtr<IIoStoreMetadataProvider> Provider)
{
	LLM_SCOPE_IOSTORE_PRIORITIZATION_METADATA();

	if (!Provider.IsValid())
	{
		UE_LOGF(LogIoStorePrioritization, Warning, "Attempted to add null metadata provider");
		return;
	}

	// Check if current provider is already a composite (it always is after Initialize())
	TSharedPtr<FCompositeMetadataProvider> Composite;
	if (MetadataProvider.IsValid())
	{
		// MetadataProvider is always a FCompositeMetadataProvider when set by Initialize()
		Composite = StaticCastSharedPtr<FCompositeMetadataProvider>(MetadataProvider);
	}

	if (!Composite.IsValid())
	{
		// Current provider is not a composite - create one and migrate existing provider
		Composite = MakeShared<FCompositeMetadataProvider>();

		if (MetadataProvider.IsValid())
		{
			Composite->AddProvider(MetadataProvider);
			UE_LOGF(LogIoStorePrioritization, Log, "Created composite provider and migrated existing provider");
		}

		MetadataProvider = Composite;
	}

	// Add new provider to composite
	Composite->AddProvider(Provider);

	// Pass the provider even if it is unchanged, so the cache refreshes on next update
	MetadataCache.SetProvider(MetadataProvider);

	UE_LOGF(LogIoStorePrioritization, Log, "Added metadata provider to composite");
}

bool FIoStorePrioritizationSystem::Tick(float DeltaTime)
{
	if (!bInitialized || !bEnabled)
	{
		// Return true to keep ticker registered, but do nothing if not initialized/enabled
		return true;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(PrioritizationSystem::Tick);

	double CurrentTime = FPlatformTime::Seconds();

	// Ask the dispatcher to re-scan in-flight requests at the configured cadence.
	// The dispatcher owns the in-flight list now; we just signal it to call
	// GetPriority() for each request on its next Run-loop iteration.
	if (Config.UpdateInterval > 0.0f && (CurrentTime - LastPriorityUpdateRequestTime) >= Config.UpdateInterval)
	{
		IIoDispatcherPrioritizer::RequestPriorityUpdate();
		LastPriorityUpdateRequestTime = CurrentTime;
	}

	// Update analytics
	if (Config.bEnableAnalytics)
	{
		UpdateAnalytics();
	}

	// Safety net: purge any stale chunk metadata that wasn't cleaned up on completion
	// (e.g. backends that don't signal completion). Run once every minute at most.
	static constexpr double PurgeInterval = 60.0;
	static constexpr double PurgeMaxAge = 120.0;
	if ((CurrentTime - LastPurgeTime) >= PurgeInterval)
	{
		FIoStoreAssetMetadataRegistry::Get().PurgeStaleEntries(PurgeMaxAge);
		LastPurgeTime = CurrentTime;
	}

	// Return true to keep the ticker active
	return true;
}

FIoStorePriorityStats FIoStorePrioritizationSystem::GetStats() const
{
	FIoStorePriorityStats Stats;

	Stats.PriorityUpdatesPerSecond = PriorityUpdatesThisSecond;
	Stats.RuleEvaluationsPerSecond = RuleEvaluationsThisSecond;

	if (TotalEvaluations > 0)
	{
		Stats.AverageEvaluationTimeMs = static_cast<float>((TotalEvaluationTime / TotalEvaluations) * 1000.0);
	}

	return Stats;
}

void FIoStorePrioritizationSystem::DumpDebugInfo() const
{
	UE_LOGF(LogIoStorePrioritization, Display, "=== IoStore Prioritization System Debug Info ===");
	UE_LOGF(LogIoStorePrioritization, Display, "Enabled: %s", bEnabled ? "Yes" : "No");
	UE_LOGF(LogIoStorePrioritization, Display, "Initialized: %s", bInitialized ? "Yes" : "No");
	UE_LOGF(LogIoStorePrioritization, Display, "Total Rules: %d", Rules.Num());

	UE_LOGF(LogIoStorePrioritization, Display, "");
	UE_LOGF(LogIoStorePrioritization, Display, "Configuration:");
	UE_LOGF(LogIoStorePrioritization, Display, "  Update Interval: %.3f sec", Config.UpdateInterval);
	UE_LOGF(LogIoStorePrioritization, Display, "  Debug Logging: %s", Config.bEnableDebugLogging ? "On" : "Off");

	UE_LOGF(LogIoStorePrioritization, Display, "");
	UE_LOGF(LogIoStorePrioritization, Display, "Rules (in evaluation order):");

	FScopeLock Lock(&RulesMutex);
	for (int32 i = 0; i < Rules.Num(); ++i)
	{
		const FIoStoreCompiledPriorityRule& Rule = Rules[i];
		UE_LOGF(LogIoStorePrioritization, Display, "  [%d] %ls (Priority: %d)", i + 1, *Rule.Name, Rule.BasePriority);
		UE_LOGF(LogIoStorePrioritization, Display, "      Expression: %ls", *Rule.Expression);
		UE_LOGF(LogIoStorePrioritization, Display, "      Enabled: %s | Order: %d | Boost: %d",
			Rule.bEnabled ? "Yes" : "No", Rule.Order, Rule.PriorityBoost);
		if (!Rule.Category.IsEmpty())
		{
			UE_LOGF(LogIoStorePrioritization, Display, "      Category: %ls", *Rule.Category);
		}
		if (!Rule.Description.IsEmpty())
		{
			UE_LOGF(LogIoStorePrioritization, Display, "      Description: %ls", *Rule.Description);
		}
		if (Rule.RequiredMetadataKeys.Num() > 0)
		{
			FString RequiredKeys;
			for (int32 k = 0; k < Rule.RequiredMetadataKeys.Num(); ++k)
			{
				if (k > 0) RequiredKeys += TEXT(", ");
				RequiredKeys += Rule.RequiredMetadataKeys[k].ToString();
			}
			UE_LOGF(LogIoStorePrioritization, Display, "      Required Metadata: %ls", *RequiredKeys);
		}
		UE_LOGF(LogIoStorePrioritization, Display, "      Match Count: %d | Skipped (Missing Metadata): %d",
			Rule.MatchCount, Rule.SkippedDueToMissingMetadata);
		if (Rule.MatchCount > 0)
		{
			UE_LOGF(LogIoStorePrioritization, Display, "      Avg Eval Time: %.4f ms",
				(Rule.TotalEvaluationTime / Rule.MatchCount) * 1000.0);
		}
	}

	FIoStorePriorityStats Stats = GetStats();
	UE_LOGF(LogIoStorePrioritization, Display, "");
	UE_LOGF(LogIoStorePrioritization, Display, "Statistics:");
	UE_LOGF(LogIoStorePrioritization, Display, "  Priority Updates/sec: %d", Stats.PriorityUpdatesPerSecond);
	UE_LOGF(LogIoStorePrioritization, Display, "  Rule Evaluations/sec: %d", Stats.RuleEvaluationsPerSecond);
	UE_LOGF(LogIoStorePrioritization, Display, "  Average Eval Time: %.4f ms", Stats.AverageEvaluationTimeMs);

	UE_LOGF(LogIoStorePrioritization, Display, "");
	UE_LOGF(LogIoStorePrioritization, Display, "Asset Metadata Registry:");
	int32 RegistryEntryCount = FIoStoreAssetMetadataRegistry::Get().GetEntryCount();
	UE_LOGF(LogIoStorePrioritization, Display, "  Total Registered Chunks: %d", RegistryEntryCount);

	if (RegistryEntryCount == 0)
	{
		UE_LOGF(LogIoStorePrioritization, Warning, "  WARNING: Asset metadata registry is EMPTY!");
		UE_LOGF(LogIoStorePrioritization, Warning, "  Asset.Type and Asset.SizeKB will be unavailable for prioritization rules.");
		UE_LOGF(LogIoStorePrioritization, Warning, "  Enable 'Log LogContentStreaming VeryVerbose' to see if chunks are being registered.");
	}

	UE_LOGF(LogIoStorePrioritization, Display, "");
	UE_LOGF(LogIoStorePrioritization, Display, "================================================");
}

#if !UE_BUILD_SHIPPING
void FIoStorePrioritizationSystem::DisplayRules(FCoreDelegates::FSeverityMessageMap& OutMessages) const
{
	if (!GDisplayRules)
	{
		return;
	}

	FScopeLock Lock(&RulesMutex);

	if (Rules.Num() == 0)
	{
		return;
	}

	OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Info,
		FText::FromString(FString::Printf(TEXT("=== Prioritization Rules: %d (System %s) ==="),
			Rules.Num(), bEnabled ? TEXT("ENABLED") : TEXT("DISABLED"))));

	// The Rules vector is already sorted by Order ascending in LoadRules so a
	// straight iteration shows them in the order GetPriority evaluates them.
	// "Base"/"Boost" are shown separately because the rule semantics differ:
	// BasePriority replaces the request's priority when non-zero, PriorityBoost
	// adds to whatever priority the request already has.
	const int32 MaxDisplay = (GDisplayRulesMaxEntries > 0) ? GDisplayRulesMaxEntries : Rules.Num();
	for (int32 i = 0; i < FMath::Min(MaxDisplay, Rules.Num()); ++i)
	{
		const FIoStoreCompiledPriorityRule& Rule = Rules[i];

		float AvgEvalTimeMs = 0.0f;
		if (Rule.MatchCount > 0)
		{
			AvgEvalTimeMs = (float)(Rule.TotalEvaluationTime / Rule.MatchCount * 1000.0);
		}

		FString StatusStr = Rule.bEnabled ? TEXT("ON") : TEXT("OFF");

		FString Line = FString::Printf(
			TEXT("[%d] %s (Order=%d, %s) Base:%d Boost:%+d Matches:%d Skipped:%d AvgMs:%.3f"),
			i + 1,
			*Rule.Name,
			Rule.Order,
			*StatusStr,
			Rule.BasePriority,
			Rule.PriorityBoost,
			Rule.MatchCount,
			Rule.SkippedDueToMissingMetadata,
			AvgEvalTimeMs
		);

		OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Info, FText::FromString(Line));

		FString ExpressionLine = FString::Printf(TEXT("    Expr: %s"), *Rule.Expression);
		OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Info, FText::FromString(ExpressionLine));
	}

	if (Rules.Num() > MaxDisplay)
	{
		OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Info,
			FText::FromString(FString::Printf(TEXT("... and %d more rules"), Rules.Num() - MaxDisplay)));
	}
}
#endif

int32 FIoStorePrioritizationSystem::GetPriority(const FIoChunkId& ChunkId, int32 CurrentPriority)
{
	if (!bInitialized || !bEnabled)
	{
		return CurrentPriority;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(PrioritizationSystem::Tick);

	double EvalStartTime = FPlatformTime::Seconds();

	TMap<FName, FIoStorePriorityValue> Metadata = BuildRequestMetadata(CurrentPriority, ChunkId);
	FIoStorePriorityExpressionContext Context(Metadata);

	int32 FinalPriority = CurrentPriority;
	bool bAnyRuleMatched = false;

	FScopeLock Lock(&RulesMutex);

	for (FIoStoreCompiledPriorityRule& Rule : Rules)
	{
		if (!Rule.bEnabled)
		{
			continue;
		}

		bool bHasAllRequiredMetadata = true;
		for (const FName& RequiredKey : Rule.RequiredMetadataKeys)
		{
			if (!Metadata.Contains(RequiredKey))
			{
				bHasAllRequiredMetadata = false;
				Rule.SkippedDueToMissingMetadata++;

				if (Config.bEnableDebugLogging)
				{
					UE_LOGF(LogIoStorePrioritization, VeryVerbose, "Rule '%ls' skipped - missing required metadata: %ls",
						*Rule.Name, *RequiredKey.ToString());
				}
				break;
			}
		}

		if (!bHasAllRequiredMetadata)
		{
			continue;
		}

		double RuleStartTime = FPlatformTime::Seconds();

		FText ErrorText;
		bool bMatches = Evaluator.Evaluate(Rule.Condition, Context, &ErrorText);

		if (!ErrorText.IsEmpty())
		{
			UE_LOGF(LogIoStorePrioritization, Warning, "Rule '%ls' evaluation error: %ls",
				*Rule.Name, *ErrorText.ToString());
			continue;
		}

		if (bMatches)
		{
			if (Rule.BasePriority != 0)
			{
				FinalPriority = Rule.BasePriority;
			}

			if (Rule.PriorityBoost != 0)
			{
				int64 NewPriority = static_cast<int64>(FinalPriority) + static_cast<int64>(Rule.PriorityBoost);
				FinalPriority = static_cast<int32>(FMath::Clamp(NewPriority, static_cast<int64>(INT32_MIN), static_cast<int64>(INT32_MAX)));
			}

			bAnyRuleMatched = true;

			Rule.MatchCount++;
			Rule.TotalEvaluationTime += FPlatformTime::Seconds() - RuleStartTime;

			if (Config.bEnableDebugLogging)
			{
				UE_LOGF(LogIoStorePrioritization, Verbose, "Rule '%ls' matched - Priority: %d, Continue: %s",
					*Rule.Name, FinalPriority, Rule.bContinueRules ? "Yes" : "No");
			}

			if (!Rule.bContinueRules)
			{
				break;
			}
		}

		RuleEvaluationsThisSecond++;
	}

	double EvalTime = FPlatformTime::Seconds() - EvalStartTime;
	TotalEvaluationTime += EvalTime;
	TotalEvaluations++;

	if (bAnyRuleMatched)
	{
		PriorityUpdatesThisSecond++;
	}

	return FinalPriority;
}

TMap<FName, FIoStorePriorityValue> FIoStorePrioritizationSystem::BuildRequestMetadata(int32 CurrentPriority, const FIoChunkId& ChunkId) const
{
	TMap<FName, FIoStorePriorityValue> Metadata;

	TMap<FName, FIoStorePriorityValue> RequestMetadata = GetRequestMetadata(CurrentPriority);
	Metadata.Append(RequestMetadata);

	TMap<FName, FIoStorePriorityValue> ChunkMetadataMap = GetChunkSyntheticMetadata(ChunkId);
	Metadata.Append(ChunkMetadataMap);

	if (MetadataProvider.IsValid())
	{
		MetadataCache.AppendTo(Metadata);

		TMap<FName, FIoStorePriorityValue> AssetContext = MetadataProvider->GetAssetContext(ChunkId);
		Metadata.Append(AssetContext);
	}

	return Metadata;
}

TMap<FName, FIoStorePriorityValue> FIoStorePrioritizationSystem::GetRequestMetadata(int32 CurrentPriority) const
{
	TMap<FName, FIoStorePriorityValue> Metadata;
	Metadata.Add(TEXT("Request.Priority"), MakePriorityValueNumber(static_cast<double>(CurrentPriority)));
	return Metadata;
}

TMap<FName, FIoStorePriorityValue> FIoStorePrioritizationSystem::GetChunkSyntheticMetadata(const FIoChunkId& ChunkId) const
{
	TMap<FName, FIoStorePriorityValue> Metadata;

	EIoChunkType ChunkType = ChunkId.GetChunkType();
	Metadata.Add(TEXT("Chunk.Type"), MakePriorityValueFName(FName(LexToString(ChunkType))));
	Metadata.Add(TEXT("Chunk.TypeInt"), MakePriorityValueNumber(static_cast<uint8>(ChunkType)));

	return Metadata;
}

void FIoStorePrioritizationSystem::LoadRules(const TArray<FIoStorePriorityRule>& RuleRows)
{
	LLM_SCOPE_IOSTORE_PRIORITIZATION_RULES();

	FScopeLock Lock(&RulesMutex);

	Rules.Empty();

	for (const FIoStorePriorityRule& Row : RuleRows)
	{
		FIoStoreCompiledExpression CompiledCondition = Evaluator.Compile(Row.Expression);

		if (!CompiledCondition.GetErrorText().IsEmpty())
		{
			UE_LOGF(LogIoStorePrioritization, Error, "Failed to compile rule '%ls': %ls",
				*Row.RuleName, *CompiledCondition.GetErrorText().ToString());
			continue;
		}

		FIoStoreCompiledPriorityRule CompiledRule;
		CompiledRule.Name = Row.RuleName;
		CompiledRule.Expression = Row.Expression;
		CompiledRule.Condition = MoveTemp(CompiledCondition);
		CompiledRule.BasePriority = Row.BasePriority;
		CompiledRule.PriorityBoost = Row.PriorityBoost;
		CompiledRule.Order = Row.Order;
		CompiledRule.bEnabled = Row.bEnabled;
		CompiledRule.bContinueRules = Row.bContinueRules;
		CompiledRule.Category = Row.Category;
		CompiledRule.Description = Row.Description;
		CompiledRule.MatchCount = 0;
		CompiledRule.TotalEvaluationTime = 0.0;
		CompiledRule.SkippedDueToMissingMetadata = 0;

		if (!Row.RequiredMetadata.IsEmpty())
		{
			TArray<FString> Keys;
			Row.RequiredMetadata.ParseIntoArray(Keys, TEXT(","), true);
			for (const FString& Key : Keys)
			{
				FString TrimmedKey = Key.TrimStartAndEnd();
				if (!TrimmedKey.IsEmpty())
				{
					CompiledRule.RequiredMetadataKeys.Add(FName(*TrimmedKey));
				}
			}
		}

		Rules.Add(MoveTemp(CompiledRule));

		UE_LOGF(LogIoStorePrioritization, Verbose, "Loaded rule '%ls': %ls",
			*Row.RuleName, *Row.Expression);
	}

	Rules.Sort([](const FIoStoreCompiledPriorityRule& A, const FIoStoreCompiledPriorityRule& B) {
		return A.Order < B.Order;
	});

	UE_LOGF(LogIoStorePrioritization, Log, "Loaded %d rules", Rules.Num());
}

void FIoStorePrioritizationSystem::UpdateAnalytics()
{
	double CurrentTime = FPlatformTime::Seconds();

	if (CurrentTime - LastAnalyticsReset >= 1.0)
	{
		PriorityUpdatesThisSecond = 0;
		RuleEvaluationsThisSecond = 0;
		LastAnalyticsReset = CurrentTime;
	}
}

} // namespace UE::IoStore

#if !UE_BUILD_SHIPPING
/**
 * Reload prioritization rules from a named config section at runtime.
 * Usage:
 *   IoStore.ReloadRules                       — reload from [DefaultPrioritizationRules]
 *   IoStore.ReloadRules <SectionName>         — reload from [<SectionName>]
 * Refuses to swap when the section yields zero rules — that would silently drop
 * the live rule set; restart with an empty section in config if you genuinely
 * want zero rules. To dormant the entire plugin, restart with
 * IoStore.PrioritizationEnabled=0 in platform config (runtime 1→0 disable is
 * logged-and-ignored — the safe tear-down path is still TODO; see
 * FIoStorePrioritizationModule::OnEnabledCVarChanged).
 */
static FAutoConsoleCommand GIoStoreReloadRulesCmd(
	TEXT("IoStore.ReloadRules"),
	TEXT("Reload prioritization rules from a named config section. Usage: IoStore.ReloadRules [SectionName] (defaults to DefaultPrioritizationRules)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		using namespace UE::IoStore;

		TSharedPtr<IIoDispatcherPrioritizer> Interface = UE::FHttpIoDispatcher::GetPrioritizer();
		if (!Interface)
		{
			UE_LOGF(LogIoStorePrioritization, Warning, "IoStore.ReloadRules: no prioritization system is registered");
			return;
		}

		FIoStorePrioritizationSystem* System = static_cast<FIoStorePrioritizationSystem*>(Interface.Get());
		const FString SectionName = Args.Num() > 0 ? Args[0] : FString(TEXT("DefaultPrioritizationRules"));

		TArray<FIoStorePriorityRule> NewRules = System->LoadPrioritizationRulesFromConfig(SectionName);
		if (NewRules.Num() == 0)
		{
			UE_LOGF(LogIoStorePrioritization, Warning,
				UTF8TEXT("IoStore.ReloadRules: section [%ls] yielded 0 rules — keeping existing rule set. "
				"To run with no rules, restart with an empty section in config (runtime 1→0 disable "
				"of IoStore.PrioritizationEnabled is not supported)."),
				*SectionName);
			return;
		}

		System->ReloadRules(NewRules);
		UE_LOGF(LogIoStorePrioritization, Display,
			"IoStore.ReloadRules: loaded %d rules from [%ls]",
			NewRules.Num(), *SectionName);
	}));
#endif // !UE_BUILD_SHIPPING
