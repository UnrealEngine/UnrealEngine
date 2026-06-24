// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestRunner.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestLog.h"
#include "ModularTestConfigRegistry.h"
#include "ModularTestDiscovery.h"
#include "ModularTestRegistry.h"
#include "ModularTest.h"
#include "MTFPluginMount.h"
#include "IModularTestDiscoveryProvider.h"
#include "IModularTestResolver.h"
#include "Interfaces/IPluginManager.h"
#include "Features/IModularFeatures.h"

const FName IModularTestDiscoveryProvider::FeatureName(TEXT("ModularTestDiscoveryProvider"));

TArray<IModularTestDiscoveryProvider*> FModularTestRunner::GetDiscoveryProviders()
{
	return IModularFeatures::Get().GetModularFeatureImplementations<IModularTestDiscoveryProvider>(
		IModularTestDiscoveryProvider::FeatureName);
}

namespace UE::MTF::Private
{
template <typename HandleType>
static TArray<TModularTestResolutionResult<HandleType>> RunResolverWaterfall(
	TArray<FModularTestUnresolvedPluginRef> PendingInputs,
	TFunctionRef<TArray<TModularTestResolutionResult<HandleType>>(IModularTestResolver*, TConstArrayView<FModularTestUnresolvedPluginRef>)> InvokeResolver)
{
	TArray<IModularTestResolver*> Resolvers = IModularFeatures::Get().GetModularFeatureImplementations<IModularTestResolver>(IModularTestResolver::FeatureName);
	Resolvers.Sort([](const IModularTestResolver& A, const IModularTestResolver& B) { return A.GetPriority() > B.GetPriority(); });

	TArray<TModularTestResolutionResult<HandleType>> AllResults;

	for (IModularTestResolver* Resolver : Resolvers)
	{
		if (PendingInputs.IsEmpty())
		{
			break;
		}

		TArray<TModularTestResolutionResult<HandleType>> ResolverResults = InvokeResolver(Resolver, PendingInputs);
		for (TModularTestResolutionResult<HandleType>& Result : ResolverResults)
		{
			PendingInputs.RemoveSwap(Result.UnresolvedName);
			AllResults.Add(MoveTemp(Result));
		}
	}

	return AllResults;
}
} // namespace UE::MTF::Private

TMap<FString, FModularTestConfig> FModularTestRunner::DiscoverTestCompanions(const FModularTestRunParams& Params)
{
	TMap<FString, FModularTestConfig> Result;

	if (Params.PluginNames.Num() > 0)
	{
		TArray<FModularTestResolvedConfigResult> ConfigResults =
			UE::MTF::Private::RunResolverWaterfall<IModularTestResolvedConfigHandle>(
				Params.PluginNames,
				[](IModularTestResolver* R, TConstArrayView<FModularTestUnresolvedPluginRef> Inputs)
				{
					return R->ResolvePluginTestConfigs(Inputs);
				});

		for (FModularTestResolvedConfigResult& ConfigResult : ConfigResults)
		{
			if (!ConfigResult.HandleOrError.HasValue())
			{
				UE_LOGF(LogModularTest, Error, "[ModularTestRunner] Resolver returned error for '%ls': %ls",
					*ConfigResult.UnresolvedName.ToString(), *ConfigResult.HandleOrError.GetError().ToString());
				continue;
			}

			const IModularTestResolvedConfigHandle& Handle = *ConfigResult.HandleOrError.GetValue();
			const FModularTestConfig& Config = Handle.GetTestConfig();

			// Merge if this parent key is already present (handles multiple companion inputs mapping to the same parent).
			if (FModularTestConfig* Existing = Result.Find(Handle.GetParentName()))
			{
				for (const FModularTestConfigEntry& Entry : Config.Entries)
				{
					const bool bAlreadyPresent = Existing->Entries.ContainsByPredicate([&Entry](const FModularTestConfigEntry& E) { return E.TestPlugin == Entry.TestPlugin; });
					if (!bAlreadyPresent)
					{
						Existing->Entries.Add(Entry);
					}
				}
			}
			else
			{
				Result.Add(Handle.GetParentName(), Config);
			}
		}

		for (const FModularTestUnresolvedPluginRef& Unresolved : Params.PluginNames)
		{
			const bool bResolved = ConfigResults.ContainsByPredicate([&Unresolved](const FModularTestResolvedConfigResult& R) { return R.UnresolvedName == Unresolved; });
			if (!bResolved)
			{
				UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No TestConfig found for '%ls'. Check .uplugin.", *Unresolved.ToString());
			}
		}
	}
	else if (Params.bRunAll)
	{
		Result = FModularTestConfigRegistry::Get().AllByParent();
		UE_LOGF(LogModularTest, Display, "[ModularTestRunner] RunAll - %d plugin(s) with TestConfig.", Result.Num());
	}

	if (Result.IsEmpty())
	{
		UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No plugins with TestConfig matched the request.");
	}

	return Result;
}

TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> FModularTestRunner::LoadTestCompanions(const TArray<FModularTestUnresolvedPluginRef>& TestCompanionNames, FModularTestResolvedNameCache& InOutResolvedNameCache)
{
	IPluginManager& PM = IPluginManager::Get();
	TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> LoadedTestCompanions;

	if (!TestCompanionNames.IsEmpty())
	{
		// Run all companions through the resolver waterfall in one batch.
		// Each resolver is responsible for the full loading sequence (dep mounting + plugin mount).
		// Lower-priority resolvers handle inputs not claimed by higher-priority ones.
		TArray<FModularTestResolvedPluginResult> PluginResults = UE::MTF::Private::RunResolverWaterfall<IModularTestResolvedPluginHandle>(
			TestCompanionNames,
			[](IModularTestResolver* R, TConstArrayView<FModularTestUnresolvedPluginRef> Inputs) { return R->ResolvePlugins(Inputs); });

		for (FModularTestResolvedPluginResult& Result : PluginResults)
		{
			if (!Result.HandleOrError.HasValue())
			{
				UE_LOGF(LogModularTest, Error, "[ModularTestRunner] Resolver returned error for '%ls': %ls", *Result.UnresolvedName.ToString(), *Result.HandleOrError.GetError().ToString());
				continue;
			}

			TSharedRef<IModularTestResolvedPluginHandle> Handle = Result.HandleOrError.GetValue();
			const FString& ResolvedName = Handle->GetResolvedName();

			TSharedPtr<IPlugin> Plugin = PM.FindPlugin(ResolvedName);
			if (!Plugin.IsValid() || !Plugin->IsEnabled() || !Plugin->IsMounted())
			{
				UE_LOGF(LogModularTest, Error, "[ModularTestRunner] Resolver claimed success for '%ls' (as '%ls') but plugin is not mounted.", *Result.UnresolvedName.ToString(), *ResolvedName);
				continue;
			}

			UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Successfully loaded TestCompanion '%ls' (as '%ls').", *Result.UnresolvedName.ToString(), *ResolvedName);
			InOutResolvedNameCache.AddResolvedName(Result.UnresolvedName, ResolvedName);
			LoadedTestCompanions.Add(Result.UnresolvedName, Handle);
		}

		// Log companions that no resolver could handle.
		for (const FModularTestUnresolvedPluginRef& Unresolved : TestCompanionNames)
		{
			const bool bWasResolved = PluginResults.ContainsByPredicate([&Unresolved](const FModularTestResolvedPluginResult& R) { return R.UnresolvedName == Unresolved; });
			if (!bWasResolved)
			{
				UE_LOGF(LogModularTest, Error, "[ModularTestRunner] Failed to resolve TestCompanion '%ls'. Ensure the .uplugin exists and ExplicitlyLoaded is true.", *Unresolved.ToString());
			}
		}
	}

	if (!TestCompanionNames.IsEmpty() && LoadedTestCompanions.IsEmpty())
	{
		UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No test companion plugins could be loaded.");
	}

	return LoadedTestCompanions;
}

void FModularTestRunner::RunDeferredDiscovery(const TMultiMap<FString, FString>& PluginToTestCompanion)
{
	TArray<UClass*> AllTestClasses;
	GetDerivedClasses(UModularTest::StaticClass(), AllTestClasses, true);

	TArray<IModularTestDiscoveryProvider*> Providers = GetDiscoveryProviders();

	for (const TPair<FString, FString>& Pair : PluginToTestCompanion)
	{
		const FString& PluginUnderTest = Pair.Key;
		const FString& TestCompanionName = Pair.Value;

		FModularTestDiscovery::DiscoverCppTests(TestCompanionName, PluginUnderTest, AllTestClasses);
		FModularTestDiscovery::DiscoverBlueprintTests(TestCompanionName, PluginUnderTest);
		FModularTestDiscovery::DiscoverPythonTests(TestCompanionName, PluginUnderTest);

		for (IModularTestDiscoveryProvider* Provider : Providers)
		{
			Provider->DiscoverTests(TestCompanionName, PluginUnderTest);
		}
	}
}

void FModularTestRunner::ExpandWithDependencies(TArray<FString>& InOutPluginNames, TMultiMap<FString, FString>& InOutPluginToTestCompanion, FModularTestResolvedNameCache& InOutResolvedNameCache, TMap<FString, FModularTestConfig>& InOutDepConfigs, TMap<FString, TSet<FString>>* OutPluginDeps)
{
	IPluginManager& PluginManager = IPluginManager::Get();
	TArray<FString> OriginalNames = InOutPluginNames;

	TSet<FString> AllDeps;
	TArray<FString> Stack = OriginalNames;

	while (Stack.Num() > 0)
	{
		FString Current = Stack.Pop();
		bool bAlreadyIn = false;
		AllDeps.Add(Current, &bAlreadyIn);
		if (bAlreadyIn)
		{
			continue;
		}

		TSharedPtr<IPlugin> Plugin = PluginManager.FindPlugin(Current);
		if (!Plugin.IsValid())
		{
			continue;
		}

		for (const FPluginReferenceDescriptor& DepRef : Plugin->GetDescriptor().Plugins)
		{
			if (DepRef.bEnabled)
			{
				Stack.Add(DepRef.Name);
			}
		}
	}

	for (const FString& DepName : AllDeps)
	{
		if (OriginalNames.Contains(DepName))
		{
			continue;
		}

		// TODO: This is processing raw plugin names, but we need to verify it works correctly for remotely resolved plugin dependencies too
		//       (it should, as they will be installed alongside the main plugin, and should be known to IPluginManager by this point).
		TOptional<FModularTestConfig> Config = FModularTestDiscovery::FindTestConfigFor(DepName);
		if (!Config.IsSet())
		{
			continue;
		}

		TArray<FModularTestUnresolvedPluginRef> AllTestCompanionsForDep;
		AllTestCompanionsForDep.Reserve(Config->Entries.Num());
		for (const FModularTestConfigEntry& Entry : Config->Entries)
		{
			AllTestCompanionsForDep.Add(Entry.TestPlugin);
		}

		UE_LOGF(LogModularTest, Display, "[TestDependencies] Found TestConfig for dependency '%ls' (%d entries).", *DepName, Config->Entries.Num());

		const TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> LoadedCompanions = LoadTestCompanions(AllTestCompanionsForDep, InOutResolvedNameCache);
		if (LoadedCompanions.IsEmpty())
		{
			UE_LOGF(LogModularTest, Warning, "[TestDependencies] Failed to load any TestCompanion for dependency '%ls' - skipping.", *DepName);
			continue;
		}

		UE::MTF::AddActiveTestCompanionPlugins(LoadedCompanions);

		const TArray<FString> LoadedCompanionResolvedNames = UE::MTF::GetResolvedPluginNames(LoadedCompanions);

		for (IModularTestDiscoveryProvider* Provider : GetDiscoveryProviders())
		{
			Provider->OnTestCompanionsMounted(LoadedCompanionResolvedNames);
		}

		TMultiMap<FString, FString> DepMap;
		for (const FString& LoadedCompanion : LoadedCompanionResolvedNames)
		{
			DepMap.Add(DepName, LoadedCompanion);
			InOutPluginToTestCompanion.Add(DepName, LoadedCompanion);
		}

		RunDeferredDiscovery(DepMap);

		InOutDepConfigs.Add(DepName, MoveTemp(Config.GetValue()));
	}

	TArray<FString> SortedDeps = AllDeps.Array();
	UE::MTF::TopoSortPlugins(SortedDeps, AllDeps, OutPluginDeps);
	InOutPluginNames.Reset();
	for (const FString& Dep : SortedDeps)
	{
		if (InOutPluginToTestCompanion.Contains(Dep))
		{
			InOutPluginNames.Add(Dep);
		}
	}

	UE_LOGF(LogModularTest, Display, "[TestDependencies] Expanded to %d plugins (leaf-first)", InOutPluginNames.Num());
	for (int32 Index = 0; Index < InOutPluginNames.Num(); ++Index)
	{
		UE_LOGF(LogModularTest, Verbose, "[TestDependencies]   [%d] %ls", Index, *InOutPluginNames[Index]);
	}
}

bool FModularTestRunner::DoesEntryAllowSuite(const FModularTestConfigEntry& Entry, FStringView SuiteClassName)
{
	if (Entry.Suites.IsEmpty())
	{
		return true;
	}

	for (const FString& Allowed : Entry.Suites)
	{
		if (Allowed.Equals(FString(SuiteClassName), ESearchCase::CaseSensitive))
		{
			return true;
		}

		FString Trimmed = Allowed;
		if (Trimmed.StartsWith(TEXT("U")))
		{
			Trimmed.RemoveAt(0, 1);
		}

		FString SuiteTrimmed(SuiteClassName);
		if (SuiteTrimmed.StartsWith(TEXT("U")))
		{
			SuiteTrimmed.RemoveAt(0, 1);
		}

		if (Trimmed.Equals(SuiteTrimmed, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}

	return false;
}

void FModularTestRunner::SortByDependencyOrder(TArray<FString>& InOutPluginNames, TMap<FString, TSet<FString>>* OutPluginDeps)
{
	if (InOutPluginNames.Num() <= 1)
	{
		return;
	}

	TSet<FString> NameSet(InOutPluginNames);
	UE::MTF::TopoSortPlugins(InOutPluginNames, NameSet, OutPluginDeps);
}

#endif // WITH_MODULAR_TEST_RUNNER
