// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestRunner.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestLog.h"
#include "ModularTestConfigRegistry.h"
#include "ModularTestDiscovery.h"
#include "ModularTestRegistry.h"
#include "ModularTest.h"
#include "MTFPluginMount.h"
#include "MTFResolverWaterfall.h"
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

void FModularTestRunner::NotifyDiscoveryProvidersOfMountedCompanions(const TArray<FString>& MountedTestCompanionNames, TFunction<void()> OnAllProvidersComplete)
{
	TArray<IModularTestDiscoveryProvider*> Providers = GetDiscoveryProviders();

	if (Providers.IsEmpty())
	{
		OnAllProvidersComplete();
		return;
	}

	TSharedRef<int32> PendingProviderCount = MakeShared<int32>(Providers.Num());

	for (IModularTestDiscoveryProvider* Provider : Providers)
	{
		Provider->OnTestCompanionsMounted(MountedTestCompanionNames, [PendingProviderCount, OnAllProvidersComplete]() mutable
		{
			checkf(*PendingProviderCount > 0, TEXT("IModularTestDiscoveryProvider called OnComplete more than once for the same OnTestCompanionsMounted invocation"));

			if (--(*PendingProviderCount) == 0)
			{
				OnAllProvidersComplete();
			}
		});
	}
}

void FModularTestRunner::DiscoverTestCompanions(const FModularTestRunParams& Params, TFunction<void(TMap<FString, FModularTestConfig>)> OnComplete, TFunction<bool()> IsCancelled)
{
	if (Params.PluginNames.IsEmpty() && Params.bRunAll)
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
	const TFunction<bool()> IsCancelledForCompletion = IsCancelled;

	UE::MTF::Private::RunResolverWaterfall<IModularTestResolvedConfigHandle>(
		NSLOCTEXT("ModularTestFramework", "DiscoverTestConfigs.Title", "Resolving Test Configs"),
		Params.PluginNames,
		[](IModularTestResolver* R, TConstArrayView<FModularTestUnresolvedPluginRef> Inputs, TFunction<void(TArray<FModularTestResolvedConfigResult>)> Callback)
		{
			R->ResolvePluginTestConfigs(Inputs, MoveTemp(Callback));
		},
		[RequestedPluginNames = MoveTemp(RequestedPluginNames), OnComplete = MoveTemp(OnComplete), IsCancelledForCompletion](TArray<FModularTestResolvedConfigResult> ConfigResults) mutable
		{
			// A superseded run's own deferred resolver completion must not record into the run that replaced it.
			const bool bStaleRun = IsCancelledForCompletion && IsCancelledForCompletion();

			TMap<FString, FModularTestConfig> Result;

			for (FModularTestResolvedConfigResult& ConfigResult : ConfigResults)
			{
				if (!ConfigResult.HandleOrError.HasValue())
				{
					const FString Reason = ConfigResult.HandleOrError.GetError().ToString();
					UE_LOGF(LogModularTest, Error, "[ModularTestRunner] Resolver returned error for '%ls': %ls",
						*ConfigResult.UnresolvedName.ToString(), *Reason);
					if (!bStaleRun)
					{
						UE::MTF::RecordCompanionFailureReason(ConfigResult.UnresolvedName.ToString(), Reason);
					}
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
				if (bResolved)
				{
					continue;
				}

				// A resolver that drops a candidate without returning a result leaves no error to print; the recorded reason is the only account of why.
				FString SkipReason;
				if (UE::MTF::FindCompanionSkipReason(Unresolved.ToString(), SkipReason))
				{
					UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No TestConfig found for '%ls': %ls", *Unresolved.ToString(), *SkipReason);
				}
				else
				{
					const FString Reason = TEXT("no resolver returned a result for it");
					UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No TestConfig found for '%ls': %ls.", *Unresolved.ToString(), *Reason);

					// This is a generic catch-all, not resolver-authored text - never let it clobber an earlier, more specific reason for the same ref.
					FString ExistingReason;
					if (!bStaleRun && !UE::MTF::FindCompanionFailureReason(Unresolved.ToString(), ExistingReason))
					{
						UE::MTF::RecordCompanionFailureReason(Unresolved.ToString(), Reason);
					}
				}
			}

			if (Result.IsEmpty())
			{
				UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No plugins with TestConfig matched the request.");
			}

			OnComplete(MoveTemp(Result));
		},
		MoveTemp(IsCancelled));
}

void FModularTestRunner::LoadTestCompanions(const TArray<FModularTestUnresolvedPluginRef>& TestCompanionNames, FModularTestResolvedNameCache& InOutResolvedNameCache, TFunction<void(TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>>)> OnComplete, TFunction<bool()> IsCancelled)
{
	UE::MTF::MountTestCompanions(
		TestCompanionNames,
		[&InOutResolvedNameCache, OnComplete = MoveTemp(OnComplete)](TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> LoadedCompanions) mutable
		{
			for (const TPair<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>>& Pair : LoadedCompanions)
			{
				InOutResolvedNameCache.AddResolvedName(Pair.Key, Pair.Value->GetResolvedName());
			}
			if (LoadedCompanions.Num() > 0)
			{
				// We may have installed new plugins, so need to invalidate the config registry here (as IPluginManager doesn't have a hook for this)
				FModularTestConfigRegistry::Get().Invalidate();
			}
			OnComplete(MoveTemp(LoadedCompanions));
		},
		MoveTemp(IsCancelled),
		TEXT("[ModularTestRunner]"));
}

void FModularTestRunner::RunDeferredDiscovery(const TMultiMap<FString, FString>& PluginToTestCompanion)
{
	TArray<UClass*> AllTestClasses;
	GetDerivedClasses(UModularTest::StaticClass(), AllTestClasses, true);

	TArray<FString> UniqueCompanionNames;
	for (const TPair<FString, FString>& Pair : PluginToTestCompanion)
	{
		UniqueCompanionNames.AddUnique(Pair.Value);
	}

	FModularTestContentDiscoveryBatch ContentBatch;
	FModularTestDiscovery::BuildContentDiscoveryBatch(UniqueCompanionNames, ContentBatch);

	TArray<IModularTestDiscoveryProvider*> Providers = GetDiscoveryProviders();

	for (const TPair<FString, FString>& Pair : PluginToTestCompanion)
	{
		const FString& PluginUnderTest = Pair.Key;
		const FString& TestCompanionName = Pair.Value;

		FModularTestDiscovery::DiscoverCppTests(TestCompanionName, PluginUnderTest, AllTestClasses);
		FModularTestDiscovery::DiscoverBlueprintTests(TestCompanionName, PluginUnderTest, ContentBatch);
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

				auto ContinueAfterCompanionsMounted = [Ctx, DepName, Config = MoveTemp(Config), LoadedCompanionResolvedNames]() mutable
				{
					if (Ctx->IsCancelled && Ctx->IsCancelled())
					{
						return;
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
				};

				FModularTestRunner::NotifyDiscoveryProvidersOfMountedCompanions(LoadedCompanionResolvedNames, MoveTemp(ContinueAfterCompanionsMounted));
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

bool FModularTestRunner::IsTestCompanionPlugin(const IPlugin& Plugin)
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
