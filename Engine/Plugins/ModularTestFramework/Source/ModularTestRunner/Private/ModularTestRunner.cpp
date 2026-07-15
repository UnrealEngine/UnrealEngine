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
struct TResolverWaterfallState
{
	TArray<IModularTestResolver*> Resolvers;
	int32 CurrentIndex = 0;
	TArray<FModularTestUnresolvedPluginRef> PendingInputs;
	TArray<TModularTestResolutionResult<HandleType>> AllResults;
	TFunction<void(IModularTestResolver*, TConstArrayView<FModularTestUnresolvedPluginRef>, TFunction<void(TArray<TModularTestResolutionResult<HandleType>>)>)> InvokeResolver;
	TFunction<void(TArray<TModularTestResolutionResult<HandleType>>)> OnComplete;
	TFunction<bool()> IsCancelled;
};

template <typename HandleType>
static void AdvanceResolverWaterfall(TSharedRef<TResolverWaterfallState<HandleType>> State)
{
	if (State->IsCancelled && State->IsCancelled())
	{
		return;
	}

	if (State->CurrentIndex >= State->Resolvers.Num() || State->PendingInputs.IsEmpty())
	{
		State->OnComplete(MoveTemp(State->AllResults));
		return;
	}

	IModularTestResolver* Resolver = State->Resolvers[State->CurrentIndex];
	State->InvokeResolver(Resolver, State->PendingInputs,
		[State](TArray<TModularTestResolutionResult<HandleType>> Results) mutable
		{
			for (TModularTestResolutionResult<HandleType>& Result : Results)
			{
				State->PendingInputs.RemoveSwap(Result.UnresolvedName);
				State->AllResults.Add(MoveTemp(Result));
			}
			State->CurrentIndex++;
			AdvanceResolverWaterfall<HandleType>(State);
		});
}

template <typename HandleType>
static void RunResolverWaterfall(
	TArray<FModularTestUnresolvedPluginRef> PendingInputs,
	TFunction<void(IModularTestResolver*, TConstArrayView<FModularTestUnresolvedPluginRef>, TFunction<void(TArray<TModularTestResolutionResult<HandleType>>)>)> InvokeResolver,
	TFunction<void(TArray<TModularTestResolutionResult<HandleType>>)> OnComplete,
	TFunction<bool()> IsCancelled = {})
{
	TArray<IModularTestResolver*> Resolvers = IModularFeatures::Get().GetModularFeatureImplementations<IModularTestResolver>(IModularTestResolver::FeatureName);
	Resolvers.Sort([](const IModularTestResolver& A, const IModularTestResolver& B) { return A.GetPriority() > B.GetPriority(); });

	TSharedRef<TResolverWaterfallState<HandleType>> State = MakeShared<TResolverWaterfallState<HandleType>>();
	State->Resolvers = MoveTemp(Resolvers);
	State->PendingInputs = MoveTemp(PendingInputs);
	State->InvokeResolver = MoveTemp(InvokeResolver);
	State->OnComplete = MoveTemp(OnComplete);
	State->IsCancelled = MoveTemp(IsCancelled);

	AdvanceResolverWaterfall<HandleType>(State);
}

} // namespace UE::MTF::Private

void FModularTestRunner::DiscoverTestCompanions(const FModularTestRunParams& Params, TFunction<void(TMap<FString, FModularTestConfig>)> OnComplete)
{
	if (Params.bRunAll)
	{
		TMap<FString, FModularTestConfig> Result = FModularTestConfigRegistry::Get().AllByParent();
		UE_LOGF(LogModularTest, Display, "[ModularTestRunner] RunAll - %d plugin(s) with TestConfig.", Result.Num());
		if (Result.IsEmpty())
		{
			UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No plugins with TestConfig matched the request.");
		}
		OnComplete(MoveTemp(Result));
		return;
	}

	if (Params.PluginNames.IsEmpty())
	{
		UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No plugins with TestConfig matched the request.");
		OnComplete({});
		return;
	}

	// Capture inputs needed in the waterfall callback
	TArray<FModularTestUnresolvedPluginRef> RequestedPluginNames = Params.PluginNames;

	UE::MTF::Private::RunResolverWaterfall<IModularTestResolvedConfigHandle>(
		Params.PluginNames,
		[](IModularTestResolver* R, TConstArrayView<FModularTestUnresolvedPluginRef> Inputs, TFunction<void(TArray<FModularTestResolvedConfigResult>)> Callback)
		{
			R->ResolvePluginTestConfigs(Inputs, MoveTemp(Callback));
		},
		[RequestedPluginNames = MoveTemp(RequestedPluginNames), OnComplete = MoveTemp(OnComplete)](TArray<FModularTestResolvedConfigResult> ConfigResults) mutable
		{
			TMap<FString, FModularTestConfig> Result;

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

			for (const FModularTestUnresolvedPluginRef& Unresolved : RequestedPluginNames)
			{
				const bool bResolved = ConfigResults.ContainsByPredicate([&Unresolved](const FModularTestResolvedConfigResult& R) { return R.UnresolvedName == Unresolved; });
				if (!bResolved)
				{
					UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No TestConfig found for '%ls'. Check .uplugin.", *Unresolved.ToString());
				}
			}

			if (Result.IsEmpty())
			{
				UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No plugins with TestConfig matched the request.");
			}

			OnComplete(MoveTemp(Result));
		});
}

void FModularTestRunner::LoadTestCompanions(const TArray<FModularTestUnresolvedPluginRef>& TestCompanionNames, FModularTestResolvedNameCache& InOutResolvedNameCache, TFunction<void(TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>>)> OnComplete, TFunction<bool()> IsCancelled)
{
	if (TestCompanionNames.IsEmpty())
	{
		OnComplete({});
		return;
	}

	// Run all companions through the resolver waterfall in one batch.
	// Each resolver is responsible for the full loading sequence (dep mounting + plugin mount).
	// Lower-priority resolvers handle inputs not claimed by higher-priority ones.
	UE::MTF::Private::RunResolverWaterfall<IModularTestResolvedPluginHandle>(
		TestCompanionNames,
		[](IModularTestResolver* R, TConstArrayView<FModularTestUnresolvedPluginRef> Inputs, TFunction<void(TArray<FModularTestResolvedPluginResult>)> Callback)
		{
			R->ResolvePlugins(Inputs, MoveTemp(Callback));
		},
		[RequestedNames = TestCompanionNames, &InOutResolvedNameCache, OnComplete = MoveTemp(OnComplete)](TArray<FModularTestResolvedPluginResult> PluginResults) mutable
		{
			IPluginManager& PM = IPluginManager::Get();
			TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> LoadedTestCompanions;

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
			for (const FModularTestUnresolvedPluginRef& Unresolved : RequestedNames)
			{
				const bool bWasResolved = PluginResults.ContainsByPredicate([&Unresolved](const FModularTestResolvedPluginResult& R) { return R.UnresolvedName == Unresolved; });
				if (bWasResolved)
				{
					continue;
				}

				// A companion the resolver intentionally skipped (a required plugin is not enabled here) is expected, not an error.
				FString MissingDependency;
				if (!UE::MTF::AreRequiredPluginsEnabled(Unresolved.ToString(), &MissingDependency) && !MissingDependency.IsEmpty())
				{
					UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Skipping TestCompanion '%ls': required plugin '%ls' is not enabled in this process.", *Unresolved.ToString(), *MissingDependency);
					continue;
				}

				UE_LOGF(LogModularTest, Error, "[ModularTestRunner] Failed to resolve TestCompanion '%ls'. Ensure the .uplugin exists and ExplicitlyLoaded is true.", *Unresolved.ToString());
			}

			if (LoadedTestCompanions.IsEmpty())
			{
				UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No test companion plugins could be loaded.");
			}

			OnComplete(MoveTemp(LoadedTestCompanions));
		},
		MoveTemp(IsCancelled));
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

namespace UE::MTF::Private
{

using FLoadTestCompanionsFn = TFunction<void(const TArray<FModularTestUnresolvedPluginRef>&, FModularTestResolvedNameCache&, TFunction<void(TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>>)>)>;
using FRunDeferredDiscoveryFn = TFunction<void(const TMultiMap<FString, FString>&)>;
using FGetDiscoveryProvidersFn = TFunction<TArray<IModularTestDiscoveryProvider*>()>;

// Context for the sequential per-dep loading loop in ExpandWithDependencies.
// The TFunction operation members are set by ExpandWithDependencies (a member of FModularTestRunner)
// to bridge access to private methods from the free-function ProcessNextDep below.
struct FExpandWithDepsContext
{
	// Pointers into caller-owned data. Caller must keep alive (via shared state capture) until OnComplete fires.
	TArray<FString>* InOutPluginNames;
	TMultiMap<FString, FString>* InOutPluginToTestCompanion;
	FModularTestResolvedNameCache* InOutResolvedNameCache;
	TMap<FString, FModularTestConfig>* InOutDepConfigs;
	TMap<FString, TSet<FString>>* OutPluginDeps;
	TFunction<void()> OnComplete;
	TFunction<bool()> IsCancelled;

	TArray<FString> DepQueue;
	TSet<FString> AllDeps;

	// Bound to private FModularTestRunner methods by ExpandWithDependencies.
	FLoadTestCompanionsFn LoadTestCompanions;
	FRunDeferredDiscoveryFn RunDeferredDiscovery;
	FGetDiscoveryProvidersFn GetDiscoveryProviders;
};

static void ProcessNextDep(TSharedRef<FExpandWithDepsContext> Ctx)
{
	// Find next dep in the queue that has a TestConfig.
	while (!Ctx->DepQueue.IsEmpty())
	{
		const FString DepName = Ctx->DepQueue.Pop(EAllowShrinking::No);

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

		Ctx->LoadTestCompanions(AllTestCompanionsForDep, *Ctx->InOutResolvedNameCache,
			[Ctx, DepName, Config = MoveTemp(Config)](TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> LoadedCompanions) mutable
			{
				if (Ctx->IsCancelled && Ctx->IsCancelled())
				{
					return;
				}

				if (LoadedCompanions.IsEmpty())
				{
					UE_LOGF(LogModularTest, Warning, "[TestDependencies] Failed to load any TestCompanion for dependency '%ls' - skipping.", *DepName);
					ProcessNextDep(Ctx);
					return;
				}

				UE::MTF::AddActiveTestCompanionPlugins(LoadedCompanions);

				const TArray<FString> LoadedCompanionResolvedNames = UE::MTF::GetResolvedPluginNames(LoadedCompanions);

				for (IModularTestDiscoveryProvider* Provider : Ctx->GetDiscoveryProviders())
				{
					Provider->OnTestCompanionsMounted(LoadedCompanionResolvedNames);
				}

				TMultiMap<FString, FString> DepMap;
				for (const FString& LoadedCompanion : LoadedCompanionResolvedNames)
				{
					DepMap.Add(DepName, LoadedCompanion);
					Ctx->InOutPluginToTestCompanion->Add(DepName, LoadedCompanion);
				}

				Ctx->RunDeferredDiscovery(DepMap);

				Ctx->InOutDepConfigs->Add(DepName, MoveTemp(Config.GetValue()));

				ProcessNextDep(Ctx);
			});

		// LoadTestCompanions will call back (sync or async) — return here and let it drive.
		return;
	}

	// Queue exhausted — topo sort and complete.
	TArray<FString> SortedDeps = Ctx->AllDeps.Array();
	UE::MTF::TopoSortPlugins(SortedDeps, Ctx->AllDeps, Ctx->OutPluginDeps);
	Ctx->InOutPluginNames->Reset();
	for (const FString& Dep : SortedDeps)
	{
		if (Ctx->InOutPluginToTestCompanion->Contains(Dep))
		{
			Ctx->InOutPluginNames->Add(Dep);
		}
	}

	UE_LOGF(LogModularTest, Display, "[TestDependencies] Expanded to %d plugins (leaf-first)", Ctx->InOutPluginNames->Num());
	for (int32 Index = 0; Index < Ctx->InOutPluginNames->Num(); ++Index)
	{
		UE_LOGF(LogModularTest, Verbose, "[TestDependencies]   [%d] %ls", Index, *(*Ctx->InOutPluginNames)[Index]);
	}

	Ctx->OnComplete();
}

} // namespace UE::MTF::Private

void FModularTestRunner::ExpandWithDependencies(TArray<FString>& InOutPluginNames, TMultiMap<FString, FString>& InOutPluginToTestCompanion, FModularTestResolvedNameCache& InOutResolvedNameCache, TMap<FString, FModularTestConfig>& InOutDepConfigs, TMap<FString, TSet<FString>>* OutPluginDeps, TFunction<void()> OnComplete, TFunction<bool()> IsCancelled)
{
	IPluginManager& PluginManager = IPluginManager::Get();
	const TArray<FString> OriginalNames = InOutPluginNames;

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

	// Build queue of non-original deps to load (order follows TSet iteration).
	TArray<FString> DepQueue;
	for (const FString& DepName : AllDeps)
	{
		if (!OriginalNames.Contains(DepName))
		{
			DepQueue.Add(DepName);
		}
	}

	if (DepQueue.IsEmpty())
	{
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
		OnComplete();
		return;
	}

	TSharedRef<UE::MTF::Private::FExpandWithDepsContext> Ctx = MakeShared<UE::MTF::Private::FExpandWithDepsContext>();
	Ctx->InOutPluginNames = &InOutPluginNames;
	Ctx->InOutPluginToTestCompanion = &InOutPluginToTestCompanion;
	Ctx->InOutResolvedNameCache = &InOutResolvedNameCache;
	Ctx->InOutDepConfigs = &InOutDepConfigs;
	Ctx->OutPluginDeps = OutPluginDeps;
	Ctx->OnComplete = MoveTemp(OnComplete);
	Ctx->IsCancelled = MoveTemp(IsCancelled);
	Ctx->DepQueue = MoveTemp(DepQueue);
	Ctx->AllDeps = MoveTemp(AllDeps);

	// Lambdas defined inside this member function have access to FModularTestRunner private methods.
	Ctx->LoadTestCompanions = [IsCancelled = Ctx->IsCancelled](const TArray<FModularTestUnresolvedPluginRef>& Names, FModularTestResolvedNameCache& Cache, TFunction<void(TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>>)> Cb)
	{
		FModularTestRunner::LoadTestCompanions(Names, Cache, MoveTemp(Cb), IsCancelled);
	};
	Ctx->RunDeferredDiscovery = [](const TMultiMap<FString, FString>& Map)
	{
		FModularTestRunner::RunDeferredDiscovery(Map);
	};
	Ctx->GetDiscoveryProviders = []()
	{
		return FModularTestRunner::GetDiscoveryProviders();
	};

	ProcessNextDep(Ctx);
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
