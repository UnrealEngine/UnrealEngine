// Copyright Epic Games, Inc. All Rights Reserved.

#include "LocalModularTestResolver.h"

#include "MTFPluginMount.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Containers/VersePath.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "ModularTestConfigRegistry.h"
#include "ModularTestLog.h"
#include "ModularTestResolverHandles.h"

#if WITH_MODULAR_TEST_RUNNER

namespace LocalModularTestResolver
{

static TAutoConsoleVariable<bool> CVarDeferCompletion(
	TEXT("ModularTest.LocalResolver.DeferCompletion"),
	false,
	TEXT("When true, the local test resolver defers its OnComplete callback by one frame. Use to exercise the async resolver code paths without a real remote resolver."),
	ECVF_Default);

template <typename ResultType>
static void DeliverOrDefer(TArray<ResultType> Results, TFunction<void(TArray<ResultType>)> OnComplete)
{
	if (CVarDeferCompletion.GetValueOnGameThread())
	{
		FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda(
				[OnComplete = MoveTemp(OnComplete), Results = MoveTemp(Results)](float) mutable -> bool
				{
					OnComplete(MoveTemp(Results));
					return false;
				}));
	}
	else
	{
		OnComplete(MoveTemp(Results));
	}
}

static TMap<UE::Core::FVersePath, FString> BuildPluginVersePathToNameMap()
{
	TMap<UE::Core::FVersePath, FString> PluginVersePathToNameMap;

	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		if (const FString& VersePath = Plugin->GetDescriptor().VersePath;
			!VersePath.IsEmpty())
		{
			if (UE::Core::FVersePath ParsedPath;
				UE::Core::FVersePath::TryMake(ParsedPath, VersePath) && !PluginVersePathToNameMap.Contains(ParsedPath))
			{
				PluginVersePathToNameMap.Add(MoveTemp(ParsedPath), Plugin->GetName());
			}
		}
	}

	return PluginVersePathToNameMap;
}

static FString ResolvePluginName(const FModularTestUnresolvedPluginRef& VersePathOrPluginName, const TMap<UE::Core::FVersePath, FString>& PluginVersePathToNameMap)
{
	if (UE::Core::FVersePath ParsedPath;
		UE::Core::FVersePath::TryMake(ParsedPath, FStringView(VersePathOrPluginName.ToString())))
	{
		if (const FString* FoundName = PluginVersePathToNameMap.Find(ParsedPath))
		{
			return *FoundName;
		}
		else
		{
			return {};
		}
	}
	return VersePathOrPluginName.ToString();
}

static bool LooksLikeTestCompanionPlugin(const IPlugin& Plugin)
{
	if (!Plugin.GetDescriptor().bExplicitlyLoaded)
	{
		return false;
	}

	for (const FPluginReferenceDescriptor& DepRef : Plugin.GetDescriptor().Plugins)
	{
		if (DepRef.bEnabled && DepRef.Name == TEXT("ModularTestFramework"))
		{
			return true;
		}
	}

	return false;
}


static TOptional<FModularTestResolvedConfigResult> TryDirectParentHit(
	const FModularTestUnresolvedPluginRef& Input,
	const FString& ResolvedName,
	FModularTestConfigRegistry& Registry,
	TSet<FModularTestUnresolvedPluginRef>& MatchedCompanions,
	const TWeakPtr<IModularTestResolver>& Resolver)
{
	const FModularTestConfig* Config = Registry.FindByParentPlugin(ResolvedName);
	if (!Config)
	{
		return {};
	}

	UE_LOGF(LogModularTest, Display, "[LocalModularTestResolver] Found TestConfig for parent '%ls' (as '%ls') (%d entries).", *Input.ToString(), *ResolvedName, Config->Entries.Num());
	for (const FModularTestConfigEntry& Entry : Config->Entries)
	{
		MatchedCompanions.Add(Entry.TestPlugin);
	}
	return FModularTestResolvedConfigResult{ Input, MakeValue(MakeShared<FBasicModularTestResolvedConfigHandle>(ResolvedName, ResolvedName, *Config, Resolver)) };
}

static TOptional<FModularTestResolvedConfigResult> TryCompanionFallback(
	const FModularTestUnresolvedPluginRef& Input,
	const FString& ResolvedName,
	FModularTestConfigRegistry& Registry,
	TSet<FModularTestUnresolvedPluginRef>& MatchedCompanions,
	const TWeakPtr<IModularTestResolver>& Resolver)
{
	TArray<TPair<FString, const FModularTestConfig*>> Candidates;
	for (const TPair<FString, FModularTestConfig>& Pair : Registry.AllByParent())
	{
		for (const FModularTestConfigEntry& Entry : Pair.Value.Entries)
		{
			if (Entry.TestPlugin == Input)
			{
				Candidates.Emplace(Pair.Key, &Pair.Value);
				break;
			}
		}
	}

	if (Candidates.IsEmpty())
	{
		return {};
	}

	Candidates.Sort([](const TPair<FString, const FModularTestConfig*>& A, const TPair<FString, const FModularTestConfig*>& B)
	{
		return A.Key < B.Key;
	});

	if (Candidates.Num() > 1)
	{
		FString OtherParents;
		for (int32 Index = 1; Index < Candidates.Num(); ++Index)
		{
			if (!OtherParents.IsEmpty())
			{
				OtherParents += TEXT(", ");
			}
			OtherParents += Candidates[Index].Key;
		}
		UE_LOGF(LogModularTest, Warning, "[LocalModularTestResolver] '%ls' (as '%ls') claimed by multiple parents (also: %ls). Using '%ls'.", *Input.ToString(), *ResolvedName, *OtherParents, *Candidates[0].Key);
	}

	const FString& ParentName = Candidates[0].Key;
	const FModularTestConfig* ParentConfig = Candidates[0].Value;

	if (MatchedCompanions.Contains(Input))
	{
		UE_LOGF(LogModularTest, Display, "[LocalModularTestResolver] '%ls' (as '%ls') already covered via parent '%ls'.", *Input.ToString(), *ResolvedName, *ParentName);
	}
	else
	{
		UE_LOGF(LogModularTest, Display, "[LocalModularTestResolver] Resolved '%ls' (as '%ls') as TestPlugin of '%ls'.", *Input.ToString(), *ResolvedName, *ParentName);
		MatchedCompanions.Add(Input);
	}

	FModularTestConfig Filtered;
	Filtered.SourceLabel = ParentConfig->SourceLabel;
	for (const FModularTestConfigEntry& Entry : ParentConfig->Entries)
	{
		if (Entry.TestPlugin == Input)
		{
			Filtered.Entries.Add(Entry);
		}
	}
	return FModularTestResolvedConfigResult{ Input, MakeValue(MakeShared<FBasicModularTestResolvedConfigHandle>(ResolvedName, ParentName, MoveTemp(Filtered), Resolver)) };
}

static TOptional<FModularTestResolvedConfigResult> TrySelfReferentialFallback(
	const FModularTestUnresolvedPluginRef& Input,
	const FString& ResolvedName,
	TSet<FModularTestUnresolvedPluginRef>& MatchedCompanions,
	const TWeakPtr<IModularTestResolver>& Resolver)
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(ResolvedName);
	if (!Plugin.IsValid() || !LooksLikeTestCompanionPlugin(*Plugin))
	{
		return {};
	}

	UE_LOGF(LogModularTest, Warning, "[LocalModularTestResolver] '%ls' (as '%ls') has no TestConfig - treating as self-referential test companion.", *Input.ToString(), *ResolvedName);
	const FString SyntheticParentKey = FString::Printf(TEXT("<self:%ls>"), *Input.ToString());
	FModularTestConfig Synthesized;
	Synthesized.SourceLabel = SyntheticParentKey;
	FModularTestConfigEntry SyntheticEntry;
	SyntheticEntry.TestPlugin = Input;
	Synthesized.Entries.Add(MoveTemp(SyntheticEntry));
	MatchedCompanions.Add(Input);
	return FModularTestResolvedConfigResult{ Input, MakeValue(MakeShared<FBasicModularTestResolvedConfigHandle>(ResolvedName, SyntheticParentKey, MoveTemp(Synthesized), Resolver)) };
}

} // namespace LocalModularTestResolver

void FLocalModularTestResolver::ResolvePluginTestConfigs(TConstArrayView<FModularTestUnresolvedPluginRef> PluginsToResolve, TFunction<void(TArray<FModularTestResolvedConfigResult>)> OnComplete)
{
	if (PluginsToResolve.IsEmpty())
	{
		LocalModularTestResolver::DeliverOrDefer<FModularTestResolvedConfigResult>({}, MoveTemp(OnComplete));
		return;
	}

	FModularTestConfigRegistry& Registry = FModularTestConfigRegistry::Get();
	Registry.EnsureBuilt();

	TMap<UE::Core::FVersePath, FString> VersePathToNameMap = LocalModularTestResolver::BuildPluginVersePathToNameMap();
	const TWeakPtr<IModularTestResolver> WeakSelf = AsShared();

	TArray<FModularTestResolvedConfigResult> Results;
	Results.Reserve(PluginsToResolve.Num());

	// Tracks companion names already covered by a result from an earlier input in this batch
	// (mirrors the IsCompanionAlreadyClaimed check from the previous framework-side waterfall).
	TSet<FModularTestUnresolvedPluginRef> MatchedCompanions;

	for (const FModularTestUnresolvedPluginRef& Input : PluginsToResolve)
	{
		const FString ResolvedName = LocalModularTestResolver::ResolvePluginName(Input, VersePathToNameMap);
		if (ResolvedName.IsEmpty())
		{
			UE::MTF::RecordCompanionSkipReason(Input.ToString(), TEXT("does not resolve to a plugin name in this process"));
			continue;
		}

		if (TOptional<FModularTestResolvedConfigResult> Result = LocalModularTestResolver::TryDirectParentHit(Input, ResolvedName, Registry, MatchedCompanions, WeakSelf))
		{
			Results.Add(MoveTemp(Result.GetValue()));
			continue;
		}

		if (TOptional<FModularTestResolvedConfigResult> Result = LocalModularTestResolver::TryCompanionFallback(Input, ResolvedName, Registry, MatchedCompanions, WeakSelf))
		{
			Results.Add(MoveTemp(Result.GetValue()));
			continue;
		}

		if (TOptional<FModularTestResolvedConfigResult> Result = LocalModularTestResolver::TrySelfReferentialFallback(Input, ResolvedName, MatchedCompanions, WeakSelf))
		{
			Results.Add(MoveTemp(Result.GetValue()));
			continue;
		}

		// This is the lowest-priority resolver in the waterfall, so a candidate reaching here has no TestConfig anywhere.
		UE::MTF::RecordCompanionSkipReason(Input.ToString(), TEXT("has no TestConfig and is not a self-referential test companion"));
	}

	LocalModularTestResolver::DeliverOrDefer(MoveTemp(Results), MoveTemp(OnComplete));
}

void FLocalModularTestResolver::ResolvePlugins(TConstArrayView<FModularTestUnresolvedPluginRef> PluginsToResolve, TFunction<void(TArray<FModularTestResolvedPluginResult>)> OnComplete)
{
	if (PluginsToResolve.IsEmpty())
	{
		LocalModularTestResolver::DeliverOrDefer<FModularTestResolvedPluginResult>({}, MoveTemp(OnComplete));
		return;
	}

	IPluginManager& PM = IPluginManager::Get();
	TMap<UE::Core::FVersePath, FString> PluginVersePathToNameMap = LocalModularTestResolver::BuildPluginVersePathToNameMap();
	const TWeakPtr<IModularTestResolver> WeakSelf = AsShared();

	TArray<FModularTestResolvedPluginResult> Results;
	Results.Reserve(PluginsToResolve.Num());

	for (const FModularTestUnresolvedPluginRef& PluginToResolve : PluginsToResolve)
	{
		FString ResolvedPluginName = LocalModularTestResolver::ResolvePluginName(PluginToResolve, PluginVersePathToNameMap);
		if (ResolvedPluginName.IsEmpty())
		{
			UE::MTF::RecordCompanionSkipReason(PluginToResolve.ToString(), TEXT("does not resolve to a plugin name in this process"));
			continue;
		}

		TSharedPtr<IPlugin> Plugin = PM.FindPlugin(ResolvedPluginName);
		if (!Plugin.IsValid())
		{
			UE::MTF::RecordCompanionSkipReason(PluginToResolve.ToString(), TEXT("does not match any plugin discovered by this host"));
			continue;
		}

		ensureMsgf(Plugin->GetDescriptor().bExplicitlyLoaded,
			TEXT("TestCompanion '%s' is missing ExplicitlyLoaded=true in its .uplugin. ")
			TEXT("Test companions MUST be ExplicitlyLoaded so they are only loaded when the test runner mounts them."),
			*ResolvedPluginName);

		if (Plugin->IsEnabled() && Plugin->IsMounted())
		{
			UE_LOGF(LogModularTest, Verbose, "[ModularTestRunner] TestCompanion '%ls' (as '%ls') already enabled.", *PluginToResolve.ToString(), *ResolvedPluginName);
		}
		else
		{
			FString MissingModule;
			if (!UE::MTF::AreRequiredModulesAvailable(ResolvedPluginName, &MissingModule))
			{
				UE_LOGF(LogModularTest, Display, "[LocalModularTestResolver] Skipping TestCompanion '%ls' (as '%ls'): module '%ls' is not built into this binary.", *PluginToResolve.ToString(), *ResolvedPluginName, *MissingModule);
				UE::MTF::RecordCompanionSkipReason(PluginToResolve.ToString(), FString::Printf(TEXT("module '%s' is not built into this binary"), *MissingModule));
				continue;
			}

			FString BlockingReason;
			if (!UE::MTF::MountRequiredPlugins(ResolvedPluginName, &BlockingReason, TEXT("[LocalModularTestResolver]")))
			{
				UE_LOGF(LogModularTest, Display, "[LocalModularTestResolver] Skipping TestCompanion '%ls' (as '%ls'): %ls.", *PluginToResolve.ToString(), *ResolvedPluginName, *BlockingReason);
				UE::MTF::RecordCompanionSkipReason(PluginToResolve.ToString(), BlockingReason);
				continue;
			}

			if (!PM.MountExplicitlyLoadedPlugin(ResolvedPluginName))
			{
				UE_LOGF(LogModularTest, Display, "[LocalModularTestResolver] Skipping TestCompanion '%ls' (as '%ls'): the plugin manager refused the mount.", *PluginToResolve.ToString(), *ResolvedPluginName);
				UE::MTF::RecordCompanionSkipReason(PluginToResolve.ToString(), TEXT("the plugin manager refused the mount"));
				continue;
			}

			Plugin = PM.FindPlugin(ResolvedPluginName);
			if (!Plugin.IsValid() || !Plugin->IsEnabled())
			{
				UE_LOGF(LogModularTest, Display, "[LocalModularTestResolver] Skipping TestCompanion '%ls' (as '%ls'): not enabled after mount.", *PluginToResolve.ToString(), *ResolvedPluginName);
				UE::MTF::RecordCompanionSkipReason(PluginToResolve.ToString(), TEXT("not enabled after mount"));
				continue;
			}
		}

		// The mount reports success even when a module fails to load; an earlier mount can be in the same state.
		FString UnloadedModule;
		if (!UE::MTF::AreMountedModulesLoaded(ResolvedPluginName, &UnloadedModule))
		{
			UE_LOGF(LogModularTest, Display, "[LocalModularTestResolver] Skipping TestCompanion '%ls' (as '%ls'): module '%ls' never loaded.", *PluginToResolve.ToString(), *ResolvedPluginName, *UnloadedModule);
			UE::MTF::RecordCompanionSkipReason(PluginToResolve.ToString(), FString::Printf(TEXT("module '%s' never loaded"), *UnloadedModule));
			continue;
		}

		Results.Add({ PluginToResolve, MakeValue(MakeShared<FBasicModularTestResolvedPluginHandle>(MoveTemp(ResolvedPluginName), WeakSelf)) });
	}

	LocalModularTestResolver::DeliverOrDefer(MoveTemp(Results), MoveTemp(OnComplete));
}

void FLocalModularTestResolver::UnloadPlugins(TConstArrayView<TSharedRef<IModularTestResolvedPluginHandle>> PluginsToUnload, TFunction<void(TArray<FModularTestUnloadPluginResult>)> OnComplete)
{
	if (PluginsToUnload.IsEmpty())
	{
		LocalModularTestResolver::DeliverOrDefer<FModularTestUnloadPluginResult>({}, MoveTemp(OnComplete));
		return;
	}

	IPluginManager& PM = IPluginManager::Get();

	TArray<FModularTestUnloadPluginResult> Results;
	Results.Reserve(PluginsToUnload.Num());

	for (const TSharedRef<IModularTestResolvedPluginHandle>& PluginToUnload : PluginsToUnload)
	{
		if (PluginToUnload->GetResolver().Get() != this)
		{
			continue;
		}

		const FString& ResolvedName = PluginToUnload->GetResolvedName();

		if (TSharedPtr<IPlugin> Plugin = PM.FindPlugin(ResolvedName);
			!Plugin || !Plugin->IsMounted())
		{
			// If we get here then the plugin was already unloaded or removed, so just mark the unload as a success
			Results.Add({ PluginToUnload, MakeValue(PluginToUnload->GetResolvedName()) });
			continue;
		}

		FText FailReason;
		if (PM.UnmountExplicitlyLoadedPlugin(ResolvedName, &FailReason, /*bAllowUnloadCode=*/false))
		{
			Results.Add({ PluginToUnload, MakeValue(ResolvedName) });
		}
		else
		{
			Results.Add({ PluginToUnload, MakeError(MoveTemp(FailReason)) });
		}
	}

	LocalModularTestResolver::DeliverOrDefer(MoveTemp(Results), MoveTemp(OnComplete));
}

#endif // WITH_MODULAR_TEST_RUNNER
