// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModularTestRunner.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestLog.h"
#include "ModularTestDiscovery.h"
#include "ModularTestEnvFingerprint.h"
#include "ModularTestRegistry.h"
#include "ModularTestConfigRegistry.h"
#include "ModularTestScheduler.h"
#include "ModularSpec.h"
#include "ModularSuiteLifecycleTest.h"
#include "ModularTest.h"
#include "ModularTestSuite.h"
#include "ModularTestExecutor.h"
#include "ModularTestLiveEvents.h"
#include "E2E/ModularTestE2ESuite.h"
#include "E2E/MTFEnv.h"
#include "MTFPluginMount.h"
#include "MTFProgressNotification.h"
#include "MTFResolverWaterfall.h"
#include "Templates/SubclassOf.h"
#include "IModularTestResolver.h"
#include "IModularTestDiscoveryProvider.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "GameFeaturesSubsystem.h"
#include "Interfaces/IPluginManager.h"
#include "ModuleDescriptor.h"
#include "Modules/ModuleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/AutomationTest.h"
#include "ModularNativeTestHost.h"
#include "MTFNativeTestIndex.h"
#include "UObject/UObjectIterator.h"
#include "Misc/Optional.h"
#include "Misc/TextFilterExpressionEvaluator.h"
#include "HAL/IConsoleManager.h"
#include "IAutomationControllerModule.h"
#include "String/Find.h"

#define LOCTEXT_NAMESPACE "ModularTestRunner"

namespace UE::MTF::Private
{

// Holds all in-progress state for a RegisterWithAutomation call.
// Captured by every callback lambda in the discovery chain to keep data alive across frames.
struct FDiscoveryState
{
	FModularTestRunParams Params;
	TFunction<void(TArray<FString>, uint8)> OnComplete;
	TMap<FString, FModularTestConfig> Configs;
	FModularTestResolvedNameCache ResolvedNameCache;
	FMTFProgressScope ProgressScope;
	bool bCancelled = false;

	// Needed past discovery so a companion's failure is blamed on its elected owner rather than on every parent that claims it.
	FModularTestCompanionOwners OwnerByCompanion;

	// The caller's request order, resolved to parents: it decides which claimant gets first pick of a shared companion.
	TArray<FString> ParentsInCallerOrder;

	// Set by RunTests: a cancel before dispatch must then close the run it started.
	bool bDispatchesRun = false;

	// Set by UnmountPlugins: its unmount must still finish, with nothing re-registered, if this re-registration is canceled.
	bool bCompletesOnCancel = false;
};

static TSharedPtr<FDiscoveryState> GActiveDiscovery;

static TSharedPtr<FModularTestExecutor> GRegisteredExecutor;

static TArray<FModularTestRegisteredParentRecord> GRegisteredParentRecords;

// Staged by an operation that owns its own toast (RunTests, UnmountPlugins) immediately before its RegisterWithAutomation
// call, which consumes it on entry: that discovery joins the operation's toast and carries its cancel semantics. Consumed
// rather than scoped, so a registration started from a synchronous completion is an operation of its own.
struct FOuterOperation
{
	bool bDispatchesRun = false;
	bool bCompletesOnCancel = false;
};
static TOptional<FOuterOperation> GStagedOuterOperation;

// Run progress surfaces close on RunCompleted, which otherwise only an executor run emits.
static void EmitRunBoundaryWithoutExecutorRun(EModularTestPhaseOutcome Outcome)
{
	FModularTestPhaseEvent RunCompletedEvent;
	RunCompletedEvent.Type = EModularTestPhaseEventType::RunCompleted;
	RunCompletedEvent.Outcome = Outcome;
	FModularTestLiveEvents::Get().EmitPhaseEvent(RunCompletedEvent);
}

// A canceled discovery's callbacks keep its state alive until they next check bCancelled, so release what it owns
// now: its OnComplete can hold a run's toast, which would otherwise stay open and absorb the next operation's progress.
static void CancelActiveDiscovery()
{
	if (GActiveDiscovery.IsValid())
	{
		const bool bDispatchesRun = GActiveDiscovery->bDispatchesRun;
		TFunction<void(TArray<FString>, uint8)> OnCompleteStillOwed = GActiveDiscovery->bCompletesOnCancel ? MoveTemp(GActiveDiscovery->OnComplete) : nullptr;

		// Canceled, not failed: a superseded operation's toast must not linger as a failure awaiting acknowledgment.
		// An operation that still finishes is not canceled, so its toast carries on.
		if (!OnCompleteStillOwed)
		{
			GActiveDiscovery->ProgressScope.MarkCanceled();
		}

		GActiveDiscovery->bCancelled = true;
		GActiveDiscovery->OnComplete = nullptr;
		GActiveDiscovery->ProgressScope.Reset();
		GActiveDiscovery.Reset();

		if (bDispatchesRun)
		{
			EmitRunBoundaryWithoutExecutorRun(EModularTestPhaseOutcome::Cancelled);
		}

		// Deferred a tick: it is caller code that can register again, which must not run inside the teardown that canceled it.
		if (OnCompleteStillOwed)
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([OnCompleteStillOwed = MoveTemp(OnCompleteStillOwed)](float DeltaTime)
			{
				OnCompleteStillOwed({}, /*EmptyRunExitCode=*/0);
				return false;
			}));
		}
	}
}

static void ReleasePriorRegistration()
{
	if (GRegisteredExecutor.IsValid())
	{
		if (GRegisteredExecutor->IsRunActive() || GRegisteredExecutor->IsRunDispatchQueued())
		{
			UE_LOGF(LogModularTest, Warning,
				"[ModularTestRunner] RegisterWithAutomation called while a prior executor run is still active - abandoning prior run.");
		}

		// Settled now rather than at the executor's destruction, which the automation worker can defer: a run boundary
		// emitted after this point would read as the next run's.
		GRegisteredExecutor->AbandonRun();

		// Unbinds explicitly: mid-dispatch the automation worker still holds the executor, so dropping this reference alone
		// would leave it bound to OnTestsComplete. The parent records describe the registration being released.
		FModularTestRunner::UnregisterFromAutomation();
	}

	if (GActiveDiscovery.IsValid())
	{
		UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Cancelling in-flight discovery for new RegisterWithAutomation call.");
		CancelActiveDiscovery();
	}
}

static void BindCancelToRunner(FMTFProgressScope& ProgressScope)
{
	ProgressScope.SetCancelHandler([]()
	{
		UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Cancel requested from the progress notification.");
		FModularTestRunner::CancelTests();
	});
}

enum class ESortVisitState : uint8
{
	Unvisited,
	InStack,
	Done,
};

void VisitForSortPriority(const FString& PluginName, const TMap<FString, FModularTestConfig>& Configs, TMap<FString, ESortVisitState>& VisitStates, int32& NextPriority, const FModularTestResolvedNameCache& ResolvedNameCache, TMap<FString, int32>& OutNameToPriority)
{
	const ESortVisitState Existing = VisitStates.FindOrAdd(PluginName, ESortVisitState::Unvisited);
	if (Existing == ESortVisitState::Done)
	{
		return;
	}

	if (Existing == ESortVisitState::InStack)
	{
		UE_LOGF(LogModularTest, Error, "[ModularTestRunner] TestConfig cycle detected at '%ls'; treating as leaf to break cycle", *PluginName);
		return;
	}

	VisitStates[PluginName] = ESortVisitState::InStack;

	if (const FModularTestConfig* Config = Configs.Find(PluginName))
	{
		for (const FModularTestConfigEntry& Entry : Config->Entries)
		{
			const FString ResolvedTestPlugin = ResolvedNameCache.ResolvePluginName(Entry.TestPlugin);
			if (ResolvedTestPlugin.IsEmpty())
			{
				// A config naming a companion this host cannot reach is an ordinary state, and the walk runs inside
				// whichever test triggered it, so anything above Display fails an unrelated test.
				UE_LOGF(LogModularTest, Display, "[ModularTestRunner] TestConfig entry '%ls' for plugin '%ls' is not available in this setup, so it contributes no tests.", *Entry.TestPlugin.ToString(), *PluginName);
				continue;
			}

			// A config listing itself is the supported self-listing pattern, not a cycle; recursing would trip the InStack check below.
			if (ResolvedTestPlugin == PluginName)
			{
				continue;
			}

			VisitForSortPriority(ResolvedTestPlugin, Configs, VisitStates, NextPriority, ResolvedNameCache, OutNameToPriority);
		}
	}

	OutNameToPriority.Add(PluginName, NextPriority++);
	VisitStates[PluginName] = ESortVisitState::Done;
}

static bool IsUnconstrainedEntry(const FModularTestConfigEntry& Entry)
{
	return Entry.Suites.IsEmpty() && Entry.TagFilter.IsEmpty();
}

static const FModularTestConfigEntry* FindEntryForCompanion(const FModularTestConfig& Config, const FString& ResolvedCompanion, const TMap<FModularTestUnresolvedPluginRef, FString>& LoadedCompanionNames)
{
	return Config.Entries.FindByPredicate(
		[&ResolvedCompanion, &LoadedCompanionNames](const FModularTestConfigEntry& Entry)
		{
			const FString* EntryCompanion = LoadedCompanionNames.Find(Entry.TestPlugin);

			return EntryCompanion && *EntryCompanion == ResolvedCompanion;
		});
}

static bool HasUnconstrainedEntryForCompanion(const FModularTestConfig& Config, const FString& ResolvedCompanion, const TMap<FModularTestUnresolvedPluginRef, FString>& LoadedCompanionNames)
{
	for (const FModularTestConfigEntry& Entry : Config.Entries)
	{
		const FString* EntryCompanion = LoadedCompanionNames.Find(Entry.TestPlugin);

		if (EntryCompanion && *EntryCompanion == ResolvedCompanion && IsUnconstrainedEntry(Entry))
		{
			return true;
		}
	}

	return false;
}

// The widest claimant owns the companion so the one discovery pass is run by the parent least likely to be gated out of it.
static FString ElectCompanionOwner(const TMap<FString, FModularTestConfig>& Configs, const FString& ResolvedCompanion, const TArray<FString>& SortedClaimants, const TMap<FModularTestUnresolvedPluginRef, FString>& LoadedCompanionNames)
{
	for (const FString& Claimant : SortedClaimants)
	{
		const FModularTestConfig* Config = Configs.Find(Claimant);

		// A claimant can hold several entries for one companion; it is unconstrained if any of them is.
		if (Config && HasUnconstrainedEntryForCompanion(*Config, ResolvedCompanion, LoadedCompanionNames))
		{
			return Claimant;
		}
	}

	return SortedClaimants[0];
}

} // namespace UE::MTF::Private

void FModularTestRunner::MergeSharedCompanionClaims(TMap<FString, FModularTestConfig>& InOutConfigs, TConstArrayView<FString> ClaimingParents, const TMap<FModularTestUnresolvedPluginRef, FString>& LoadedCompanionNames, FModularTestCompanionOwners& InOutOwners)
{
	// Grouped by resolved name, so a companion named one way by one parent and another way by the next is a single claim.
	// Built in the caller's order: that order decides which claimant gets first pick of the companion's tests.
	TMap<FString, TArray<FString>> ClaimantsByCompanion;

	for (const FString& ParentName : ClaimingParents)
	{
		const FModularTestConfig* Config = InOutConfigs.Find(ParentName);

		if (!Config)
		{
			continue;
		}

		for (const FModularTestConfigEntry& Entry : Config->Entries)
		{
			// An unmounted companion must never be pinned: its owner could not discover it, and that would block a claimant that can.
			if (const FString* ResolvedCompanion = LoadedCompanionNames.Find(Entry.TestPlugin))
			{
				ClaimantsByCompanion.FindOrAdd(*ResolvedCompanion).AddUnique(ParentName);
			}
		}
	}

	for (const TPair<FString, TArray<FString>>& Claim : ClaimantsByCompanion)
	{
		const FString& ResolvedCompanion = Claim.Key;
		const TArray<FString>& Claimants = Claim.Value;

		FModularTestCompanionOwner& Ownership = InOutOwners.FindOrAdd(ResolvedCompanion);

		// Recorded before the election so the claim order is the caller's, not the order the election happens to visit.
		TArray<FString> NewClaimants;

		for (const FString& Claimant : Claimants)
		{
			const int32 CountBeforeAdd = Ownership.ClaimantsInClaimOrder.Num();
			Ownership.ClaimantsInClaimOrder.AddUnique(Claimant);

			if (Ownership.ClaimantsInClaimOrder.Num() != CountBeforeAdd)
			{
				NewClaimants.Add(Claimant);
			}
		}

		if (Ownership.OwnerName.IsEmpty())
		{
			TArray<FString> SortedClaimants = Claimants;
			SortedClaimants.Sort();

			const FString ElectedName = UE::MTF::Private::ElectCompanionOwner(InOutConfigs, ResolvedCompanion, SortedClaimants, LoadedCompanionNames);

			const FModularTestConfig* ElectedConfig = InOutConfigs.Find(ElectedName);
			const FModularTestConfigEntry* ElectedEntry = ElectedConfig ? UE::MTF::Private::FindEntryForCompanion(*ElectedConfig, ResolvedCompanion, LoadedCompanionNames) : nullptr;

			// A name whose entry cannot be found would own a companion it has no way to discover.
			if (!ElectedEntry)
			{
				continue;
			}

			Ownership.OwnerName = ElectedName;
		}

		const FString OwnerName = Ownership.OwnerName;

		for (const FString& Claimant : NewClaimants)
		{
			if (Claimant == OwnerName)
			{
				continue;
			}

			UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Companion '%ls' is also claimed by '%ls'; owner '%ls' discovers it once and the claimants split its tests.", *ResolvedCompanion, *Claimant, *OwnerName);
		}
	}
}

void FModularTestRunner::MergeSharedCompanionClaimsInCallerOrder(TMap<FString, FModularTestConfig>& InOutConfigs, TConstArrayView<FString> ParentsInCallerOrder, const TMap<FModularTestUnresolvedPluginRef, FString>& LoadedCompanionNames, FModularTestCompanionOwners& InOutOwners)
{
	MergeSharedCompanionClaims(InOutConfigs, OrderClaimingParents(InOutConfigs, ParentsInCallerOrder), LoadedCompanionNames, InOutOwners);
}

TArray<FString> FModularTestRunner::OrderClaimingParents(const TMap<FString, FModularTestConfig>& Configs, TConstArrayView<FString> ParentsInCallerOrder)
{
	// Every caller fills this, RunAll included, so an empty list beside a populated map means one dropped the order.
	ensureMsgf(!ParentsInCallerOrder.IsEmpty() || Configs.IsEmpty(), TEXT("No claim order supplied for %d configured parent(s); first pick of a shared companion falls back to map order."), Configs.Num());

	TArray<FString> Ordered;
	Ordered.Reserve(Configs.Num());

	for (const FString& ParentName : ParentsInCallerOrder)
	{
		if (Configs.Contains(ParentName))
		{
			Ordered.AddUnique(ParentName);
		}
	}

	// Dependency expansion adds parents the caller never named; they ask after everyone who did.
	TArray<FString> ConfiguredParents;
	Configs.GetKeys(ConfiguredParents);

	for (const FString& ParentName : ConfiguredParents)
	{
		Ordered.AddUnique(ParentName);
	}

	return Ordered;
}

void FModularTestRunner::MirrorOwnerRegistrationsToClaimants(const FModularTestCompanionOwners& Owners)
{
	FModularTestRegistry& Registry = FModularTestRegistry::Get();

	for (const TPair<FString, FModularTestCompanionOwner>& Ownership : Owners)
	{
		const FString& ResolvedCompanion = Ownership.Key;

		// Snapshot before registering: AddDiscoveredTest can rehash the registration map and invalidate the owner's row.
		TArray<TSubclassOf<UModularTest>> DiscoveredClasses;
		TArray<FRegisteredNativeTest> DiscoveredNativeTests;

		if (const FModularTestRegistration* OwnerRegistration = Registry.FindRegistration(Ownership.Value.OwnerName))
		{
			for (const FRegisteredTestClass& Registered : OwnerRegistration->TestClasses)
			{
				if (Registered.TestCompanion == ResolvedCompanion)
				{
					DiscoveredClasses.Add(TSubclassOf<UModularTest>(Registered.TestClass.Get()));
				}
			}

			for (const FRegisteredNativeTest& Registered : OwnerRegistration->NativeTests)
			{
				if (Registered.TestCompanion == ResolvedCompanion && Registered.Test != nullptr)
				{
					DiscoveredNativeTests.Add(Registered);
				}
			}
		}

		if (DiscoveredClasses.IsEmpty() && DiscoveredNativeTests.IsEmpty())
		{
			continue;
		}

		for (const FString& Claimant : Ownership.Value.ClaimantsInClaimOrder)
		{
			if (Claimant == Ownership.Value.OwnerName)
			{
				continue;
			}

			for (const TSubclassOf<UModularTest>& TestClass : DiscoveredClasses)
			{
				Registry.AddDiscoveredTest(Claimant, ResolvedCompanion, TestClass);
			}

			for (const FRegisteredNativeTest& NativeTest : DiscoveredNativeTests)
			{
				Registry.AddDiscoveredNativeTest(Claimant, ResolvedCompanion, *NativeTest.Test, NativeTest.OwningModule);
			}
		}
	}
}

TMap<FString, TSet<FString>> FModularTestRunner::BuildNonOwnerClaimantsByCompanion(const FModularTestCompanionOwners& Owners)
{
	TMap<FString, TSet<FString>> NonOwnerClaimantsByCompanion;

	for (const TPair<FString, FModularTestCompanionOwner>& Ownership : Owners)
	{
		TSet<FString> NonOwnerClaimants;

		for (const FString& Claimant : Ownership.Value.ClaimantsInClaimOrder)
		{
			if (Claimant != Ownership.Value.OwnerName)
			{
				NonOwnerClaimants.Add(Claimant);
			}
		}

		if (NonOwnerClaimants.IsEmpty())
		{
			continue;
		}

		NonOwnerClaimantsByCompanion.Add(Ownership.Key, MoveTemp(NonOwnerClaimants));
	}

	return NonOwnerClaimantsByCompanion;
}

TMultiMap<FString, FString> FModularTestRunner::BuildDiscoveryPairs(const TMap<FString, FModularTestConfig>& Configs, const TMap<FModularTestUnresolvedPluginRef, FString>& LoadedCompanionNames, const FModularTestCompanionOwners& Owners, TArray<FString>& OutDiscoveryParents)
{
	TMultiMap<FString, FString> DiscoveryPairs;
	TArray<FString> GatedOutParents;

	for (const TPair<FString, FModularTestConfig>& Pair : Configs)
	{
		for (const FModularTestConfigEntry& Entry : Pair.Value.Entries)
		{
			const FString* ResolvedCompanion = LoadedCompanionNames.Find(Entry.TestPlugin);

			if (!ResolvedCompanion)
			{
				continue;
			}

			const FModularTestCompanionOwner* Ownership = Owners.Find(*ResolvedCompanion);
			const FString OwnerName = Ownership ? Ownership->OwnerName : FString();

			// Every loaded companion is elected an owner before this runs, so a missing one would silently drop its tests.
			if (OwnerName.IsEmpty())
			{
				UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] No owner was elected for companion '%ls'; '%ls' is not discovering it and its tests will not run.", **ResolvedCompanion, *Pair.Key);

				continue;
			}

			if (OwnerName != Pair.Key)
			{
				UE_LOGF(LogModularTest, Display, "[ModularTestRunner] '%ls' does not discover companion '%ls'; owner '%ls' discovers it once for every claimant.", *Pair.Key, **ResolvedCompanion, *OwnerName);

				GatedOutParents.AddUnique(Pair.Key);
				continue;
			}

			// Two of the owner's entries can spell one companion differently, and a repeated pair would discover it twice.
			DiscoveryPairs.AddUnique(Pair.Key, *ResolvedCompanion);
		}
	}

	// GetKeys, not GenerateKeyArray: a multimap key repeats per pair, and a parent listed twice registers twice.
	DiscoveryPairs.GetKeys(OutDiscoveryParents);

	// A gated-out parent still claims the companion in config; dropping it here would let unmount free a companion it needs.
	for (const FString& GatedOutParent : GatedOutParents)
	{
		OutDiscoveryParents.AddUnique(GatedOutParent);
	}

	return DiscoveryPairs;
}

TSet<FString> FModularTestRunner::CollectParentsBlamedForFailedCompanions(const TMap<FString, FModularTestConfig>& Configs, const TSet<FString>& FailedCompanions, const FModularTestCompanionOwners& Owners, TFunctionRef<FString(const FModularTestUnresolvedPluginRef&)> ResolveCompanionName)
{
	TSet<FString> BlamedParents;

	for (const TPair<FString, FModularTestConfig>& Parent : Configs)
	{
		for (const FModularTestConfigEntry& Entry : Parent.Value.Entries)
		{
			const FString ResolvedCompanion = ResolveCompanionName(Entry.TestPlugin);

			if (!FailedCompanions.Contains(ResolvedCompanion))
			{
				continue;
			}

			// A claimant that lost the election was never asked to discover this companion, so its failure is not that claimant's.
			const FModularTestCompanionOwner* Ownership = Owners.Find(ResolvedCompanion);

			if (Ownership && Ownership->OwnerName == Parent.Key)
			{
				BlamedParents.Add(Parent.Key);
			}
		}
	}

	return BlamedParents;
}

TArray<FModularTestUnhostedPrerequisite> FModularTestRunner::FindUnhostedPrerequisiteEdges(const TMap<FString, FModularTestConfig>& Configs, const FModularTestResolvedNameCache& ResolvedNameCache)
{
	TArray<FModularTestUnhostedPrerequisite> UnhostedPrerequisites;

	for (const TPair<FString, FModularTestConfig>& Config : Configs)
	{
		for (const FModularTestConfigEntry& Entry : Config.Value.Entries)
		{
			if (Entry.DependsOnCompanion.IsEmpty() || !ResolvedNameCache.ResolvePluginName(Entry.DependsOnCompanion).IsEmpty())
			{
				continue;
			}

			const FString PrerequisiteRef = Entry.DependsOnCompanion.ToString();
			FString Reason;

			// A failure outranks a refusal.
			const bool bPrerequisiteFailed = UE::MTF::FindCompanionFailureReason(PrerequisiteRef, Reason);
			if (!bPrerequisiteFailed && !UE::MTF::FindCompanionSkipReason(PrerequisiteRef, Reason))
			{
				continue;
			}

			const FString Dependent = ResolvedNameCache.ResolvePluginName(Entry.TestPlugin);
			if (Dependent.IsEmpty())
			{
				continue;
			}

			UE_LOGF(LogModularTest, Display, "[ModularTestRunner] '%ls' declares prerequisite '%ls', which did not run in this setup (%ls); its tests will be skipped.", *Dependent, *PrerequisiteRef, *Reason);

			UnhostedPrerequisites.Add(FModularTestUnhostedPrerequisite{ Dependent, PrerequisiteRef, bPrerequisiteFailed });
		}
	}

	return UnhostedPrerequisites;
}

void FModularTestRunner::AssignSortPriorities(const TArray<FString>& SeedPlugins, const TMap<FString, FModularTestConfig>& Configs, const FModularTestResolvedNameCache& ResolvedNameCache, TMap<FString, int32>& OutNameToPriority)
{
	OutNameToPriority.Reset();

	TMap<FString, UE::MTF::Private::ESortVisitState> VisitStates;
	int32 NextPriority = 0;

	for (const FString& Seed : SeedPlugins)
	{
		UE::MTF::Private::VisitForSortPriority(Seed, Configs, VisitStates, NextPriority, ResolvedNameCache, OutNameToPriority);
	}
}

static FString ReadGlobalTagFilter()
{
	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Automation.TestTagGlobalFilter")))
	{
		return CVar->GetString();
	}
	return FString();
}

static FString ComposeTagFilter(const FString& GlobalTagFilter, const FString& ConfigTagFilter)
{
	if (GlobalTagFilter.IsEmpty())
	{
		return ConfigTagFilter;
	}

	if (ConfigTagFilter.IsEmpty())
	{
		return GlobalTagFilter;
	}

	return FString::Printf(TEXT("(%ls) AND (%ls)"), *GlobalTagFilter, *ConfigTagFilter);
}

// Probing with no tags detects exclusionary expressions (NOT [X]): untagged tests satisfy them, so their matches never force-run opt-outs.
static bool IsPositiveTagFilter(const FString& TagFilterExpression)
{
	if (TagFilterExpression.IsEmpty())
	{
		return false;
	}

	FTextFilterExpressionEvaluator UntaggedProbe(ETextFilterExpressionEvaluatorMode::BasicString);
	UntaggedProbe.SetFilterText(FText::FromString(TagFilterExpression));

	return !UntaggedProbe.TestTextFilter(FBasicStringFilterExpressionContext(FString()));
}

static bool IsNamedRunFilterMiss(const FModularTestRunParams& Params, bool bFilteredToEmpty)
{
	return bFilteredToEmpty && !Params.bRunAll && !Params.TestNameFilter.IsEmpty();
}

// Shared by the process exit code and the empty-run toast.
static uint8 ComputeEmptyRunExitCode(bool bRunAll, bool bNamedRunFilterMiss)
{
	const bool bRequestedCompanionsMissing = !bRunAll && (!UE::MTF::GetCompanionSkipReasons().IsEmpty() || !UE::MTF::GetCompanionFailureReasons().IsEmpty());
	const bool bFailed = bRequestedCompanionsMissing || bNamedRunFilterMiss || !FModularTestRegistry::Get().GetDiscoveryErrors().IsEmpty();

	return bFailed ? 1 : 0;
}

static void MaybeExitOnEmptyTests(const FModularTestRunParams& Params, const TCHAR* Reason, bool bFilteredToEmpty = false)
{
	if (!Params.bExitOnEmpty)
	{
		UE_LOGF(LogModularTest, Display, "[Executor] %ls; this run does not exit on an empty set.", Reason);
		return;
	}

	// A named run that ends empty because companions were skipped or genuinely failed to resolve is a
	// failed run, not an empty sweep: the caller asked for those tests and this binary could not provide
	// them. Bulk sweeps keep the quiet skip.
	const TMap<FString, FString> SkipReasons = UE::MTF::GetCompanionSkipReasons();
	const TMap<FString, FString> FailureReasons = UE::MTF::GetCompanionFailureReasons();
	const bool bRequestedCompanionsMissing = !Params.bRunAll && (!SkipReasons.IsEmpty() || !FailureReasons.IsEmpty());
	const bool bFilterMiss = IsNamedRunFilterMiss(Params, bFilteredToEmpty);

	if (bRequestedCompanionsMissing)
	{
		for (const TPair<FString, FString>& Skip : SkipReasons)
		{
			UE_LOGF(LogModularTest, Error, "[Executor] Requested TestCompanion '%ls' was skipped: %ls.", *Skip.Key, *Skip.Value);
		}

		for (const TPair<FString, FString>& Failure : FailureReasons)
		{
			UE_LOGF(LogModularTest, Error, "[Executor] Requested TestCompanion '%ls' failed to resolve: %ls.", *Failure.Key, *Failure.Value);
		}
	}
	else if (bFilterMiss)
	{
		UE_LOGF(LogModularTest, Error, "[Executor] %ls (name filter '%ls').", Reason, *Params.TestNameFilter);
	}
	else
	{
		UE_LOGF(LogModularTest, Warning, "[Executor] %ls", Reason);
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("Unattended")) || IsRunningCommandlet())
	{
		const uint8 ExitCode = ComputeEmptyRunExitCode(Params.bRunAll, bFilterMiss);
		UE_LOGF(LogModularTest, Display, "[Executor] Requesting engine exit with code %u.", ExitCode);
		FPlatformMisc::RequestExitWithStatus(true, ExitCode);
	}
}

TOptional<FModularTestConfigEntry> FModularTestRunner::NarrowEntryToScope(const FModularTestConfigEntry& ResolvedEntry, const FModularTestConfigEntry& ScopeEntry)
{
	FModularTestConfigEntry Narrowed = ResolvedEntry;
	Narrowed.TagFilter = ComposeTagFilter(ScopeEntry.TagFilter, ResolvedEntry.TagFilter);

	if (ScopeEntry.Suites.IsEmpty())
	{
		return Narrowed;
	}

	if (ResolvedEntry.Suites.IsEmpty())
	{
		Narrowed.Suites = ScopeEntry.Suites;
		return Narrowed;
	}

	Narrowed.Suites.Reset();

	for (const FString& Suite : ResolvedEntry.Suites)
	{
		if (DoesEntryAllowSuite(ScopeEntry, Suite))
		{
			Narrowed.Suites.AddUnique(Suite);
		}
	}

	if (Narrowed.Suites.IsEmpty())
	{
		UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] '%ls' asked for suites [%ls] but '%ls' only offers [%ls]; it contributes no tests.", *ScopeEntry.TestPlugin.ToString(), *FString::Join(ScopeEntry.Suites, TEXT(", ")), *ResolvedEntry.TestPlugin.ToString(), *FString::Join(ResolvedEntry.Suites, TEXT(", ")));

		return {};
	}

	return Narrowed;
}

void FModularTestRunner::AddScopedConfigForParent(TMap<FString, FModularTestConfig>& InOutConfigsByParent, const FString& ParentName, const FModularTestConfigEntry* ScopeEntry, const FModularTestConfig& ResolvedConfig, TArray<FString>* OutUnhonouredScopeReasons)
{
	FModularTestConfig Scoped = ResolvedConfig;

	if (ScopeEntry)
	{
		Scoped.Entries.Reset();

		for (const FModularTestConfigEntry& ResolvedEntry : ResolvedConfig.Entries)
		{
			TOptional<FModularTestConfigEntry> Narrowed = NarrowEntryToScope(ResolvedEntry, *ScopeEntry);

			if (Narrowed.IsSet())
			{
				Scoped.Entries.Add(MoveTemp(*Narrowed));
			}
		}

		// Dropping the parent without a reason lets a mistyped suite name reach MaybeExitOnEmptyTests as a clean empty sweep.
		if (Scoped.Entries.IsEmpty())
		{
			if (OutUnhonouredScopeReasons)
			{
				OutUnhonouredScopeReasons->Add(FString::Printf(TEXT("the requested scope selected none of the entries '%s' offers"), *ParentName));
			}

			return;
		}
	}

	FModularTestConfig* Existing = InOutConfigsByParent.Find(ParentName);

	if (!Existing)
	{
		InOutConfigsByParent.Add(ParentName, MoveTemp(Scoped));
		return;
	}

	// Two refs can ask for different slices of one companion, and one (Suites, TagFilter) pair cannot express the
	// union of two. Both entries are kept and the registration partition decides which tests each one takes.
	for (FModularTestConfigEntry& ScopedEntry : Scoped.Entries)
	{
		Existing->Entries.Add(MoveTemp(ScopedEntry));
	}
}

void FModularTestRunner::ApplyTestConfigFileToRunParams(FModularTestConfig FileConfig, FModularTestRunParams& InOutParams)
{
	for (const FModularTestConfigEntry& Entry : FileConfig.Entries)
	{
		InOutParams.PluginNames.AddUnique(Entry.TestPlugin);
	}

	InOutParams.RequestedScope = MoveTemp(FileConfig);
}

TUniquePtr<FModularTestFilter> FModularTestRunParams::CreateNameFilter(const FString& TestNameFilter, bool bIsRunAll)
{
	const FModularTestFilter::FPredicate FilterDelegate = FModularTestFilter::FPredicate::CreateLambda([Filter = TestNameFilter, bIsRunAll](const FModularTestFilterCandidate& Candidate)
	{
		const UModularTest* Test = Candidate.Test;

		if (!Filter.IsEmpty() && UE::String::FindFirst(Candidate.FullPath, Filter, ESearchCase::IgnoreCase) == INDEX_NONE)
		{
			return false;
		}

		// Empty filter = bare sweep, respect ShouldRunByDefault; a matching named filter or a positive tag match force-runs an opt-out.
		// RunAll stays quiet about declines since opt-outs are expected in a full sweep.
		if (Filter.IsEmpty() && Candidate.bTagFilterMatched)
		{
			TSubclassOf<UModularTestSuite> SuiteClass = Test->GetTestSuite();
			if ((SuiteClass && !SuiteClass->GetDefaultObject<UModularTestSuite>()->ShouldRunByDefault()) || !Test->ShouldRunByDefault())
			{
				UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Force-including '%ls' - opt-out positively matched the tag filter.", *FString(Candidate.FullPath));
			}

			return true;
		}

		if (Filter.IsEmpty())
		{
			TSubclassOf<UModularTestSuite> SuiteClass = Test->GetTestSuite();
			if (SuiteClass && !SuiteClass->GetDefaultObject<UModularTestSuite>()->ShouldRunByDefault())
			{
				if (!bIsRunAll)
				{
					UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Declined '%ls' - suite %ls opts out of default runs; pass -ModularTest.Filter or a matching -TagFilter to force.", *FString(Candidate.FullPath), *SuiteClass->GetName());
				}
				return false;
			}

			if (!Test->ShouldRunByDefault())
			{
				if (!bIsRunAll)
				{
					UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Declined '%ls' - test opts out of default runs; pass -ModularTest.Filter or a matching -TagFilter to force.", *FString(Candidate.FullPath));
				}
				return false;
			}
		}

		return true;
	});
	return MakeUnique<FModularTestFilter>(FilterDelegate);
}

bool FModularTestRunner::IsRunning()
{
	// The wait for the first dispatch counts: a registration started in it would tear down the queued run.
	return UE::MTF::Private::GRegisteredExecutor.IsValid() && (UE::MTF::Private::GRegisteredExecutor->IsRunActive() || UE::MTF::Private::GRegisteredExecutor->IsRunDispatchQueued());
}

FModularTestLiveStatus FModularTestRunner::GetLiveRunStatus()
{
	if (TSharedPtr<FModularTestExecutor> Executor = UE::MTF::Private::GRegisteredExecutor)
	{
		return Executor->GetLiveStatus();
	}

	return FModularTestLiveStatus();
}

bool FModularTestRunner::IsDiscovering()
{
	return UE::MTF::Private::GActiveDiscovery.IsValid();
}

FSimpleMulticastDelegate& FModularTestRunner::OnTestsCanceled()
{
	static FSimpleMulticastDelegate TestsCanceledDelegate;
	return TestsCanceledDelegate;
}

void FModularTestRunner::CancelTests()
{
	OnTestsCanceled().Broadcast();

	if (UE::MTF::Private::GActiveDiscovery.IsValid())
	{
		UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Cancelling in-flight discovery.");
		UE::MTF::Private::CancelActiveDiscovery();

		// The registration this discovery replaced was already torn down when it started, so its parent records are stale.
		UE::MTF::Private::GRegisteredParentRecords.Reset();
	}

	// Abort any in-flight FAutomation dispatch before tearing down the executor. Without this,
	// tests FAutomation has already queued in its own pipeline continue dispatching into a
	// torn-down executor bucket, producing spurious failures.
	if (IAutomationControllerModule* Module = FModuleManager::GetModulePtr<IAutomationControllerModule>("AutomationController"))
	{
		Module->GetAutomationController()->StopTests();
	}

	if (UE::MTF::Private::GRegisteredExecutor.IsValid())
	{
		UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Cancelling executor test run.");
		const bool bRunDispatchQueued = UE::MTF::Private::GRegisteredExecutor->IsRunDispatchQueued();
		UE::MTF::Private::GRegisteredExecutor->CancelCurrentRun();

		// StopTests cannot reach the automation command RunTests queued, so a cancel before its first dispatch must drop
		// the executor: left registered, it would still receive that dispatch, with OnTestsComplete unbound. The parent
		// records stay, as after a mid-run cancel: the companions are still mounted and UnmountPlugins plans from them.
		if (bRunDispatchQueued)
		{
			UE::MTF::Private::GRegisteredExecutor->UnbindOnTestsComplete();
			UE::MTF::Private::GRegisteredExecutor.Reset();
		}
	}
	else
	{
		// With no executor, no teardown will release the knobs the cancelled registration applied.
		UE::MTF::ReleaseAppliedRunOverrides();
	}
}

void FModularTestRunner::ListLoadedTests()
{
	if (!UE::MTF::Private::GRegisteredExecutor.IsValid())
	{
		UE_LOGF(LogModularTest, Warning, "[ListLoadedTests] No executor registered. Mount a test plugin first.");
		return;
	}

	UE::MTF::Private::GRegisteredExecutor->ListLoadedTests();
}

void FModularTestRunner::DiscoverTests(TMap<FString, FModularTestConfig>& InOutTestConfigs, FModularTestResolvedNameCache& InOutResolvedNameCache, bool bFindDependencies, FModularTestCompanionOwners& OutOwnerByCompanion, TConstArrayView<FString> ParentsInCallerOrder, TFunction<void(TArray<FString>)> OnComplete, TFunction<bool()> IsCancelled)
{
	FModularTestRegistry::Get().Clear();
	UE::MTF::ClearActiveTestCompanionPlugins();

	TArray<FModularTestUnresolvedPluginRef> TestCompanionNames;
	for (const TPair<FString, FModularTestConfig>& Pair : InOutTestConfigs)
	{
		for (const FModularTestConfigEntry& Entry : Pair.Value.Entries)
		{
			TestCompanionNames.AddUnique(Entry.TestPlugin);
		}
	}

	// Shared context for locals that must outlive the LoadTestCompanions callback in DiscoverTests.
	struct FDiscoverTestsCtx
	{
		TMultiMap<FString, FString> AllDiscoveryMap;
		TArray<FString> PluginNames;
	};
	TSharedRef<FDiscoverTestsCtx> Ctx = MakeShared<FDiscoverTestsCtx>();

	LoadTestCompanions(TestCompanionNames, InOutResolvedNameCache,
		[Ctx, &InOutTestConfigs, &InOutResolvedNameCache, bFindDependencies, &OutOwnerByCompanion, ParentsInCallerOrder = TArray<FString>(ParentsInCallerOrder), OnComplete = MoveTemp(OnComplete), IsCancelled = MoveTemp(IsCancelled)]
		(TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> LoadedTestCompanions) mutable
		{
			if (IsCancelled && IsCancelled())
			{
				return;
			}

			UE::MTF::SetActiveTestCompanionPlugins(LoadedTestCompanions);

			const TArray<FString> LoadedTestCompanionResolvedNames = UE::MTF::GetResolvedPluginNames(LoadedTestCompanions);

			if (LoadedTestCompanions.Num() > 0)
			{
				FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
				for (const FString& CompanionName : LoadedTestCompanionResolvedNames)
				{
					TSharedPtr<IPlugin> CompanionPlugin = IPluginManager::Get().FindPlugin(CompanionName);
					if (CompanionPlugin.IsValid())
					{
						Framework.LoadTestTagMappings(CompanionPlugin->GetBaseDir(), /*RestrictedPathsOnly=*/false);
					}
				}
			}

			auto ContinueAfterCompanionsMounted = [Ctx, &InOutTestConfigs, &InOutResolvedNameCache, bFindDependencies, &OutOwnerByCompanion, ParentsInCallerOrder = MoveTemp(ParentsInCallerOrder), OnComplete, IsCancelled, LoadedTestCompanions = MoveTemp(LoadedTestCompanions)]() mutable
			{
				if (IsCancelled && IsCancelled())
				{
					return;
				}

				TMap<FModularTestUnresolvedPluginRef, FString> LoadedCompanionNames;
				LoadedCompanionNames.Reserve(LoadedTestCompanions.Num());
				for (const TPair<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>>& LoadedCompanion : LoadedTestCompanions)
				{
					LoadedCompanionNames.Add(LoadedCompanion.Key, LoadedCompanion.Value->GetResolvedName());
				}

				// Electing after the load keeps a companion that never mounted from being pinned to an owner that cannot discover it.
				MergeSharedCompanionClaimsInCallerOrder(InOutTestConfigs, ParentsInCallerOrder, LoadedCompanionNames, OutOwnerByCompanion);

				Ctx->AllDiscoveryMap = BuildDiscoveryPairs(InOutTestConfigs, LoadedCompanionNames, OutOwnerByCompanion, Ctx->PluginNames);

				for (const TPair<FString, FModularTestConfig>& Pair : InOutTestConfigs)
				{
					for (const FModularTestConfigEntry& Entry : Pair.Value.Entries)
					{
						// Note: This is checking LoadedTestCompanions rather than InOutResolvedNameCache, as we expect this plugin to be in the set that was just loaded
						if (const TSharedRef<IModularTestResolvedPluginHandle>* ResolvedHandle = LoadedTestCompanions.Find(Entry.TestPlugin))
						{
							if (const FString ResolvedDependsOnCompanion = InOutResolvedNameCache.ResolvePluginName(Entry.DependsOnCompanion);
								!ResolvedDependsOnCompanion.IsEmpty())
							{
								// A companion can be claimed by multiple parents under RunAll; keep every "Then"
								// prerequisite and skip the companion if any of them failed.
								FModularTestRegistry::Get().GetMutableCompanionDependencies().FindOrAdd((*ResolvedHandle)->GetResolvedName()).Add(ResolvedDependsOnCompanion);
							}
						}
					}
				}

				RunDeferredDiscovery(Ctx->AllDiscoveryMap);

				TMap<FString, TSet<FString>>* DepMapOut = bFindDependencies ? &FModularTestRegistry::Get().GetMutablePluginDependencies() : nullptr;

				if (bFindDependencies && Ctx->PluginNames.Num() > 0)
				{
					ExpandWithDependencies(Ctx->PluginNames, Ctx->AllDiscoveryMap, InOutResolvedNameCache, InOutTestConfigs, OutOwnerByCompanion, DepMapOut,
						[Ctx, OnComplete]() mutable
						{
							OnComplete(MoveTemp(Ctx->PluginNames));
						},
						IsCancelled);
				}
				else
				{
					SortByDependencyOrder(Ctx->PluginNames, DepMapOut);
					OnComplete(MoveTemp(Ctx->PluginNames));
				}
			};

			if (LoadedTestCompanionResolvedNames.IsEmpty())
			{
				ContinueAfterCompanionsMounted();
				return;
			}

			NotifyDiscoveryProvidersOfMountedCompanions(LoadedTestCompanionResolvedNames, MoveTemp(ContinueAfterCompanionsMounted));
		});
}

namespace UE::MTF::Private
{

// Shared by the register path and AssembleRegisteredParents so both apply the same entry and suite gates.
struct FBucketRegistration
{
	TArray<FString> TestPaths;
	TArray<UModularTest*> TestObjects;
	TArray<FString> InnerSpecPaths;
	FString SuiteDisplayName;
	int32 TestFilterMatchCount = 0;
	int32 TestFilterRejectCount = 0;
};

// Companion-relative, so a test claimed under one parent's path is recognized under every other claimant's path.
static FString MakeCompanionClaimKey(const FString& TestCompanion, const FString& PathTail)
{
	return TestCompanion + TEXT("|") + PathTail;
}

// Claim key to the class holding it; null once two classes have met on the key, so no later claimant is offered either.
using FClaimedTests = TMap<FString, const UClass*>;

// A second class on a taken key is admitted so the duplicate path check sees both; the same class is another claimant's copy.
static bool TryClaimTest(FClaimedTests& InOutClaimedTests, const FString& ClaimKey, const UModularTest& Test)
{
	const UClass** Claimant = InOutClaimedTests.Find(ClaimKey);

	if (Claimant == nullptr)
	{
		InOutClaimedTests.Add(ClaimKey, Test.GetClass());
		return true;
	}

	if (*Claimant == nullptr || *Claimant == Test.GetClass())
	{
		return false;
	}

	*Claimant = nullptr;
	return true;
}

// The entry/suite/tag/name filtering RegisterWithAutomation uses; reads only, callers register from the result.
// InOutClaimedTests carries the partition across buckets: a test an earlier claimant took is not offered again.
static FBucketRegistration CollectRegisterableBucketTests(const FModularTestBucket& Bucket, const TMap<FString, FModularTestConfig>& Configs, const FModularTestResolvedNameCache& ResolvedNameCache, const FModularTestRunParams& Params, const FString& GlobalTagFilter, TMap<FString, TSet<FString>>& TagPatternCache, bool bApplyTagFilters, FClaimedTests& InOutClaimedTests)
{
	FBucketRegistration Result;

	const FModularTestConfig* OwnerConfig = Configs.Find(Bucket.PluginName);

	// Two refs can land on one parent and name one companion, each asking for a different slice, so every entry
	// naming this companion gets a say. Resolving forward matches the claimant's own entry; the unresolve cache
	// holds one ref per plugin and can hand back a different parent's spelling.
	TArray<const FModularTestConfigEntry*> MatchingEntries;

	if (OwnerConfig && !Bucket.TestCompanion.IsEmpty())
	{
		for (const FModularTestConfigEntry& Entry : OwnerConfig->Entries)
		{
			if (ResolvedNameCache.ResolvePluginName(Entry.TestPlugin) == Bucket.TestCompanion)
			{
				MatchingEntries.Add(&Entry);
			}
		}
	}

	if (OwnerConfig && MatchingEntries.IsEmpty())
	{
		MatchingEntries.Append(OwnerConfig->FindMatchingEntries(ResolvedNameCache.UnresolvePluginName(Bucket.TestCompanion)));
	}

	if (OwnerConfig)
	{
		if (MatchingEntries.IsEmpty())
		{
			UE_LOGF(LogModularTest, Warning, "[ModularTestRunner] Skipping bucket (%ls / %ls) - parent has TestConfig but no matching entry.", *Bucket.PluginName, *Bucket.TestCompanion);
			return Result;
		}

		const FString SuiteClassName = Bucket.Suite.IsValid() ? Bucket.Suite->GetClass()->GetName() : FString();

		MatchingEntries.RemoveAll([&SuiteClassName](const FModularTestConfigEntry* Entry) { return !FModularTestRunner::DoesEntryAllowSuite(*Entry, SuiteClassName); });

		if (MatchingEntries.IsEmpty())
		{
			UE_LOGF(LogModularTest, Verbose, "[ModularTestRunner] Skipping bucket (%ls / %ls / %ls) - no entry allows this suite.", *Bucket.PluginName, *Bucket.TestCompanion, *SuiteClassName);
			return Result;
		}
	}

	// One gate per surviving entry; null admits everything. A test runs if any one of them takes it.
	TArray<const TSet<FString>*> EntryTagGates;
	bool bPositiveTagFilter = false;

	// An entry-authored TagFilter is static config, not an invoker request; only the invoker's own filter may force-run opt-outs.
	const FString InvokerTagFilter = bApplyTagFilters ? ComposeTagFilter(GlobalTagFilter, MatchingEntries.IsEmpty() ? Params.TagFilter : FString()) : FString();

	{
		TArray<FString> EntryFilters;

		if (MatchingEntries.IsEmpty())
		{
			EntryFilters.Add(bApplyTagFilters ? ComposeTagFilter(GlobalTagFilter, Params.TagFilter) : FString());
		}
		else
		{
			for (const FModularTestConfigEntry* Entry : MatchingEntries)
			{
				EntryFilters.Add(bApplyTagFilters ? ComposeTagFilter(GlobalTagFilter, Entry->TagFilter) : FString());
			}
		}

		for (const FString& EffectiveFilter : EntryFilters)
		{
			if (EffectiveFilter.IsEmpty() || TagPatternCache.Contains(EffectiveFilter))
			{
				continue;
			}

			TArray<FString> Matched;
			FAutomationTestFramework::Get().GetTestFullNamesMatchingTagPattern(Matched, EffectiveFilter);

			TSet<FString>& NewCacheEntry = TagPatternCache.Add(EffectiveFilter);
			NewCacheEntry.Reserve(Matched.Num());
			for (FString& Path : Matched)
			{
				NewCacheEntry.Add(MoveTemp(Path));
			}

			UE_LOGF(LogModularTest, Display, "[ModularTestRunner] TagFilter '%ls' matched %d test paths.", *EffectiveFilter, NewCacheEntry.Num());
		}

		// Gates are taken only once the cache has stopped growing: TMap relocates its values on Add, so a pointer
		// captured while another entry's filter was still uncached would dangle.
		for (const FString& EffectiveFilter : EntryFilters)
		{
			if (EffectiveFilter.IsEmpty())
			{
				EntryTagGates.Add(nullptr);
				continue;
			}

			EntryTagGates.Add(TagPatternCache.Find(EffectiveFilter));
			bPositiveTagFilter = IsPositiveTagFilter(InvokerTagFilter);
		}
	}

	auto IsAdmittedByAnyEntry = [&EntryTagGates](const FString& FullPath)
	{
		for (const TSet<FString>* AllowedPaths : EntryTagGates)
		{
			if (!AllowedPaths || AllowedPaths->Contains(FullPath))
			{
				return true;
			}
		}

		return false;
	};

	auto IsTagFilterMatch = [&EntryTagGates](const FString& FullPath)
	{
		for (const TSet<FString>* AllowedPaths : EntryTagGates)
		{
			if (AllowedPaths && AllowedPaths->Contains(FullPath))
			{
				return true;
			}
		}

		return false;
	};

	Result.SuiteDisplayName = Bucket.Suite.Get() ? Bucket.Suite->GetDisplayName().ToString() : TEXT("Default");

	TMap<FString, const UModularTest*> OwnPathClaimants;

	for (const TStrongObjectPtr<UModularTest>& TestPtr : Bucket.Tests)
	{
		UModularTest* Test = TestPtr.Get();
		if (!Test)
		{
			continue;
		}

		TArray<FString> RowPaths;
		if (Test->EnumerateRowPaths(RowPaths))
		{
			if (RowPaths.IsEmpty())
			{
				UE_LOGF(LogModularTest, Warning, "Test '%ls' (%ls) enumerated zero rows (a spec with no It, or a native test with no rows); skipping.", *Test->GetDisplayName().ToString(), *Test->GetClass()->GetName());
				continue;
			}

			const bool bOwnPaths = Test->UsesOwnTestPaths();
			const FString TestDisplayName = Test->GetDisplayName().ToString();
			int32 AcceptedInThisSpec = 0;
			for (const FString& InnerPath : RowPaths)
			{
				const FString PathTail = bOwnPaths ? InnerPath : FString::Printf(TEXT("%ls.%ls.%ls"), *Result.SuiteDisplayName, *TestDisplayName, *InnerPath);
				FString FullPath = bOwnPaths ? InnerPath : FString::Printf(TEXT("ModularTest.%ls.%ls"), *Bucket.PluginName, *PathTail);
				const bool bTagFilterMatched = bPositiveTagFilter && IsTagFilterMatch(FullPath);

				if (Params.TestFilter && !Params.TestFilter->PassesFilter({ Test, FullPath, bTagFilterMatched }))
				{
					++Result.TestFilterRejectCount;
					continue;
				}

				++Result.TestFilterMatchCount;

				if (!IsAdmittedByAnyEntry(FullPath))
				{
					continue;
				}

				const FString ClaimKey = MakeCompanionClaimKey(Bucket.TestCompanion, PathTail);

				// A second test of this bucket on the same own path is a duplicate the path check must see, not a claim already taken.
				const UModularTest* const* OwnPathClaimant = bOwnPaths ? OwnPathClaimants.Find(ClaimKey) : nullptr;
				const bool bOtherTestOnOwnPath = OwnPathClaimant != nullptr && *OwnPathClaimant != Test;

				if (!TryClaimTest(InOutClaimedTests, ClaimKey, *Test) && !bOtherTestOnOwnPath)
				{
					continue;
				}

				if (bOwnPaths && OwnPathClaimant == nullptr)
				{
					OwnPathClaimants.Add(ClaimKey, Test);
				}

				Result.TestPaths.Add(MoveTemp(FullPath));
				Result.TestObjects.Add(Test);
				Result.InnerSpecPaths.Add(InnerPath);
				++AcceptedInThisSpec;
			}

			if (AcceptedInThisSpec == 0 && Params.TestFilter)
			{
				UE_LOGF(LogModularTest, Verbose, "[Executor] Test '%ls' has %d rows but all were excluded by filter.", *Test->GetDisplayName().ToString(), RowPaths.Num());
			}
		}
		else
		{
			FString TestDisplayName = Test->GetDisplayName().ToString();
			const FString PathTail = FString::Printf(TEXT("%ls.%ls"), *Result.SuiteDisplayName, *TestDisplayName);
			FString FullPath = FString::Printf(TEXT("ModularTest.%ls.%ls"), *Bucket.PluginName, *PathTail);
			const bool bTagFilterMatched = bPositiveTagFilter && IsTagFilterMatch(FullPath);

			if (Params.TestFilter && !Params.TestFilter->PassesFilter({ Test, FullPath, bTagFilterMatched }))
			{
				++Result.TestFilterRejectCount;
				continue;
			}

			++Result.TestFilterMatchCount;

			if (!IsAdmittedByAnyEntry(FullPath))
			{
				continue;
			}

			const FString ClaimKey = MakeCompanionClaimKey(Bucket.TestCompanion, PathTail);

			if (!TryClaimTest(InOutClaimedTests, ClaimKey, *Test))
			{
				continue;
			}

			Result.TestPaths.Add(MoveTemp(FullPath));
			Result.TestObjects.Add(Test);
			Result.InnerSpecPaths.Add(FString());
		}
	}

	return Result;
}

// Mirrors GetTags() into FAutomation for every candidate path before filtering: the tag partition queries that map.
static void RegisterBucketTestTags(TConstArrayView<FModularTestBucket> Buckets)
{
	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();

	for (const FModularTestBucket& Bucket : Buckets)
	{
		const FString SuiteDisplayName = Bucket.Suite.Get() ? Bucket.Suite->GetDisplayName().ToString() : TEXT("Default");

		for (const TStrongObjectPtr<UModularTest>& TestPtr : Bucket.Tests)
		{
			UModularTest* Test = TestPtr.Get();

			if (!Test)
			{
				continue;
			}

			// A test the engine judges keeps the tags its own registration gave it, so this only claims the paths the engine
			// left untagged: a tag filter answers from this map, and a path absent from it can never satisfy an exclusion.
			if (Test->IsJudgedByEngine())
			{
				TArray<FString> EngineRowPaths;
				Test->EnumerateRowPaths(EngineRowPaths);

				for (const FString& EngineRowPath : EngineRowPaths)
				{
					Framework.RegisterAutomationTestTags(EngineRowPath, FString(), /*bImmutable=*/true);
				}

				continue;
			}

			const FString TagString = Test->GetTags();

			TArray<FString> RowPaths;
			if (Test->EnumerateRowPaths(RowPaths))
			{
				const bool bOwnPaths = Test->UsesOwnTestPaths();

				const FString TestDisplayName = Test->GetDisplayName().ToString();
				for (const FString& RowPath : RowPaths)
				{
					const FString FullPath = bOwnPaths ? RowPath : FString::Printf(TEXT("ModularTest.%ls.%ls.%ls.%ls"), *Bucket.PluginName, *SuiteDisplayName, *TestDisplayName, *RowPath);
					Framework.UnregisterAutomationTestTags(FullPath);
					Framework.RegisterAutomationTestTags(FullPath, TagString, /*bImmutable=*/true);
				}
			}
			else
			{
				const FString FullPath = FString::Printf(TEXT("ModularTest.%ls.%ls.%ls"), *Bucket.PluginName, *SuiteDisplayName, *Test->GetDisplayName().ToString());
				Framework.UnregisterAutomationTestTags(FullPath);
				Framework.RegisterAutomationTestTags(FullPath, TagString, /*bImmutable=*/true);
			}
		}
	}
}

// Visits in claim order so the parent that asked first picks first, but returns in bucket order: registration order and sort priorities must not depend on who won a claim.
// The claim is settled here, at registration: a later run-time gate on the claiming plugin skips a test another claimant would have run.
static TArray<FBucketRegistration> CollectPartitionedBucketRegistrations(TConstArrayView<FModularTestBucket> Buckets, const TMap<FString, FModularTestConfig>& Configs, const FModularTestResolvedNameCache& ResolvedNameCache, const FModularTestRunParams& Params, const FModularTestCompanionOwners& Owners, const FString& GlobalTagFilter, TMap<FString, TSet<FString>>& TagPatternCache, bool bApplyTagFilters)
{
	TArray<int32> ClaimRanks;
	ClaimRanks.Reserve(Buckets.Num());

	for (const FModularTestBucket& Bucket : Buckets)
	{
		const FModularTestCompanionOwner* Ownership = Owners.Find(Bucket.TestCompanion);
		const int32 ClaimRank = Ownership ? Ownership->ClaimantsInClaimOrder.IndexOfByKey(Bucket.PluginName) : INDEX_NONE;

		// A bucket whose parent never claimed this companion picks last rather than silently outranking a real claimant.
		ClaimRanks.Add(ClaimRank == INDEX_NONE ? MAX_int32 : ClaimRank);
	}

	TArray<int32> VisitOrder;
	VisitOrder.Reserve(Buckets.Num());

	for (int32 BucketIndex = 0; BucketIndex < Buckets.Num(); ++BucketIndex)
	{
		VisitOrder.Add(BucketIndex);
	}

	VisitOrder.StableSort([&ClaimRanks](int32 LeftIndex, int32 RightIndex) { return ClaimRanks[LeftIndex] < ClaimRanks[RightIndex]; });

	TArray<FBucketRegistration> Registrations;
	Registrations.SetNum(Buckets.Num());

	FClaimedTests ClaimedTests;

	for (int32 BucketIndex : VisitOrder)
	{
		Registrations[BucketIndex] = CollectRegisterableBucketTests(Buckets[BucketIndex], Configs, ResolvedNameCache, Params, GlobalTagFilter, TagPatternCache, bApplyTagFilters, ClaimedTests);
	}

	return Registrations;
}

static FString DescribeTestClassesOnPath(const FString& Path, TConstArrayView<TPair<FString, const UObject*>> Rows)
{
	TArray<FString> ClassPaths;

	for (const TPair<FString, const UObject*>& Row : Rows)
	{
		if (Row.Key == Path)
		{
			ClassPaths.AddUnique(Row.Value->GetClass()->GetPathName());
		}
	}

	return FString::Join(ClassPaths, TEXT(", "));
}

// Two different tests on one path cannot both run as one row, so neither does and discovery fails naming the path.
static void DropDuplicateRowPaths(TConstArrayView<FModularTestBucket> Buckets, TArray<FBucketRegistration>& Registrations)
{
	TArray<TPair<FString, const UObject*>> Rows;
	for (const FBucketRegistration& Registration : Registrations)
	{
		for (int32 Index = 0; Index < Registration.TestPaths.Num(); ++Index)
		{
			const UModularTest* Test = Registration.TestObjects[Index];
			if (Test != nullptr)
			{
				Rows.Emplace(Registration.TestPaths[Index], Test);
			}
		}
	}

	const TArray<FString> Duplicates = FModularTestRunner::FindDuplicateRowPaths(Rows);
	if (Duplicates.IsEmpty())
	{
		return;
	}

	TMap<FString, FString> ReasonByPath;

	for (const FString& Path : Duplicates)
	{
		const FString Reason = FString::Printf(TEXT("Two tests register the path '%ls' (%ls); neither runs."), *Path, *DescribeTestClassesOnPath(Path, Rows));

		UE_LOGF(LogModularTest, Error, "[ModularTestRunner] %ls", *Reason);
		ReasonByPath.Add(Path, Reason);
	}

	for (int32 BucketIndex = 0; BucketIndex < Registrations.Num(); ++BucketIndex)
	{
		FBucketRegistration& Registration = Registrations[BucketIndex];

		for (int32 Index = Registration.TestPaths.Num() - 1; Index >= 0; --Index)
		{
			const FString Path = Registration.TestPaths[Index];
			const FString* Reason = ReasonByPath.Find(Path);

			if (Reason == nullptr)
			{
				continue;
			}

			FModularTestRegistry::Get().RecordDiscoveryError(Buckets[BucketIndex].TestCompanion, Path, *Reason);

			Registration.TestPaths.RemoveAt(Index);
			Registration.TestObjects.RemoveAt(Index);
			Registration.InnerSpecPaths.RemoveAt(Index);
		}
	}
}

// Suites inheriting the project environment run first, on the session the pool prewarmed for that map; suites declaring their own map travel the pool away, so they run after.
static int32 ComputeSuiteEnvRank(UModularTestSuite* Suite)
{
	UE2EModularTestSuite* E2ESuite = Cast<UE2EModularTestSuite>(Suite);
	if (E2ESuite == nullptr)
	{
		return 0;
	}

	// Effective topology, not DeclareTopology alone: a script-declared map must rank with the other map-pinning suites or its pool travel is never batched.
	FMTFEnvBuilder Builder;
	E2ESuite->BuildEffectiveTopology(Builder);

	for (const FMTFRoleSpec& Role : Builder.GetRoles())
	{
		if (!Role.GetInitialMap().IsEmpty())
		{
			return 1;
		}
	}

	return 0;
}

constexpr int32 PhaseStride = 3;
constexpr int32 NumEnvRanks = 2;
constexpr int32 SetupPhaseOffset = 0;
constexpr int32 BodyPhaseOffset = 1;
constexpr int32 TeardownPhaseOffset = 2;
static_assert(TeardownPhaseOffset < PhaseStride, "Phase offsets must stay below the stride or adjacent companion bands collide.");

// The band is the sort key the executor registers with, so listing it is the only way to see dispatch order without running.
static void LogTestOrder(TConstArrayView<FModularTestBucketPlan> BucketPlans)
{
	TArray<const FModularTestBucketPlan*> Ordered;
	Ordered.Reserve(BucketPlans.Num());

	for (const FModularTestBucketPlan& Plan : BucketPlans)
	{
		if (!Plan.TestPaths.IsEmpty())
		{
			Ordered.Add(&Plan);
		}
	}

	Ordered.StableSort([](const FModularTestBucketPlan& Left, const FModularTestBucketPlan& Right) { return Left.BandBase < Right.BandBase; });

	int32 TotalTests = 0;

	for (const FModularTestBucketPlan* Plan : Ordered)
	{
		TotalTests += Plan->TestPaths.Num();
	}

	UE_LOGF(LogModularTest, Display, "[ListTestOrder] %d test(s) across %d bucket(s), in dispatch order", TotalTests, Ordered.Num());

	for (const FModularTestBucketPlan* Plan : Ordered)
	{
		UE_LOGF(LogModularTest, Display, "[ListTestOrder] band %d  companion '%ls'  parent '%ls'  suite '%ls'  (%d test(s))", Plan->BandBase, *Plan->Bucket->TestCompanion, *Plan->Bucket->PluginName, *Plan->SuiteDisplayName, Plan->TestPaths.Num());

		for (const FString& TestPath : Plan->TestPaths)
		{
			UE_LOGF(LogModularTest, Display, "[ListTestOrder]     %ls", *TestPath);
		}
	}
}

// A tag filter, entry scope or duplicate path can also empty a run; only a filter that turned away everything it saw is a filter miss.
static bool DidTestFilterRejectEveryCandidate(TConstArrayView<FModularTestBucketPlan> BucketPlans)
{
	int32 MatchCount = 0;
	int32 RejectCount = 0;

	for (const FModularTestBucketPlan& Plan : BucketPlans)
	{
		MatchCount += Plan.TestFilterMatchCount;
		RejectCount += Plan.TestFilterRejectCount;
	}

	return RejectCount > 0 && MatchCount == 0;
}

static constexpr int32 MaxListedCandidatePaths = 50;

static void LogRejectedCandidates(TConstArrayView<FModularTestBucketPlan> BucketPlans, const FModularTestRunParams& Params)
{
	TArray<FString> CandidatePaths;

	for (const FModularTestBucketPlan& Plan : BucketPlans)
	{
		const FModularTestBucket& Bucket = Plan.Bucket.Get();
		const FString SuiteDisplayName = Bucket.Suite.Get() ? Bucket.Suite->GetDisplayName().ToString() : TEXT("Default");

		for (const TStrongObjectPtr<UModularTest>& TestPtr : Bucket.Tests)
		{
			UModularTest* Test = TestPtr.Get();

			if (!Test)
			{
				continue;
			}

			const FString TestDisplayName = Test->GetDisplayName().ToString();

			TArray<FString> RowPaths;
			if (!Test->EnumerateRowPaths(RowPaths))
			{
				CandidatePaths.Add(FString::Printf(TEXT("ModularTest.%ls.%ls.%ls"), *Bucket.PluginName, *SuiteDisplayName, *TestDisplayName));
				continue;
			}

			const bool bOwnPaths = Test->UsesOwnTestPaths();

			for (const FString& InnerPath : RowPaths)
			{
				CandidatePaths.Add(bOwnPaths ? InnerPath : FString::Printf(TEXT("ModularTest.%ls.%ls.%ls.%ls"), *Bucket.PluginName, *SuiteDisplayName, *TestDisplayName, *InnerPath));
			}
		}
	}

	const FString NameFilterClause = Params.TestNameFilter.IsEmpty() ? FString() : FString::Printf(TEXT(" (name filter: '%s')"), *Params.TestNameFilter);

	UE_LOGF(LogModularTest, Warning, "[Executor] Selection left none of the %d candidate test(s) across %d bucket(s)%ls.", CandidatePaths.Num(), BucketPlans.Num(), *NameFilterClause);

	const int32 ListedCount = FMath::Min(CandidatePaths.Num(), MaxListedCandidatePaths);

	for (int32 PathIndex = 0; PathIndex < ListedCount; ++PathIndex)
	{
		UE_LOGF(LogModularTest, Display, "[Executor]     %ls", *CandidatePaths[PathIndex]);
	}

	if (CandidatePaths.Num() > ListedCount)
	{
		UE_LOGF(LogModularTest, Display, "[Executor]     ... and %d more.", CandidatePaths.Num() - ListedCount);
	}
}

// Adds companions with discovery errors not yet in InOutCompanions and recomputes the blamed parents; false when none are new.
static bool CollectDiscoveryFailures(const TSharedRef<FDiscoveryState>& State, TSet<FString>& InOutCompanions, TSet<FString>& OutPlugins)
{
	TMap<FString, FString> ReasonsByCompanion;
	for (const TPair<FString, TMap<FString, FString>>& CompanionErrors : FModularTestRegistry::Get().GetDiscoveryErrors())
	{
		if (InOutCompanions.Contains(CompanionErrors.Key))
		{
			continue;
		}

		TArray<FString> Reasons;
		for (const TPair<FString, FString>& Error : CompanionErrors.Value)
		{
			UE_LOGF(LogModularTest, Error, "[Executor] Test discovery failed for '%ls' in companion '%ls': %ls", *Error.Key, *CompanionErrors.Key, *Error.Value);
			Reasons.Add(FString::Printf(TEXT("%s: %s"), *Error.Key, *Error.Value));
		}

		InOutCompanions.Add(CompanionErrors.Key);
		ReasonsByCompanion.Add(CompanionErrors.Key, FString::Join(Reasons, TEXT("\n")));
	}

	if (ReasonsByCompanion.IsEmpty())
	{
		return false;
	}

	for (const TPair<FString, FModularTestConfig>& Config : State->Configs)
	{
		for (const FModularTestConfigEntry& Entry : Config.Value.Entries)
		{
			const FString Companion = State->ResolvedNameCache.ResolvePluginName(Entry.TestPlugin);
			if (const FString* Reason = ReasonsByCompanion.Find(Companion))
			{
				UE::MTF::RecordCompanionFailureReason(Entry.TestPlugin.ToString(), *Reason);
			}
		}
	}

	OutPlugins = FModularTestRunner::CollectParentsBlamedForFailedCompanions(State->Configs, InOutCompanions, State->OwnerByCompanion,
		[&State](const FModularTestUnresolvedPluginRef& CompanionRef)
		{
			return State->ResolvedNameCache.ResolvePluginName(CompanionRef);
		});

	return true;
}

// Synchronous scheduling phase, extracted from RegisterWithAutomation.
// Runs after all async discovery work completes.
static void FinalizeDiscovery(TSharedRef<FDiscoveryState> State, TArray<FString> PluginNames)
{
	TSet<FString> DiscoveryFailedCompanions;
	TSet<FString> DiscoveryFailedPlugins;

	if (CollectDiscoveryFailures(State, DiscoveryFailedCompanions, DiscoveryFailedPlugins))
	{
		PluginNames.RemoveAll([&DiscoveryFailedPlugins](const FString& PluginName)
		{
			return DiscoveryFailedPlugins.Contains(PluginName) && !FModularTestRegistry::Get().FindRegistration(PluginName);
		});
	}

	if (PluginNames.IsEmpty())
	{
		UE::MTF::Private::GActiveDiscovery.Reset();
		UE::MTF::Private::GRegisteredParentRecords.Reset();
		MaybeExitOnEmptyTests(State->Params, TEXT("No tests discovered"));

		const uint8 EmptyRunExitCode = ComputeEmptyRunExitCode(State->Params.bRunAll, /*bNamedRunFilterMiss=*/false);
		State->ProgressScope.Complete(LOCTEXT("NoTestsFound", "No tests found"), EmptyRunExitCode == 0);

		if (State->OnComplete)
		{
			State->OnComplete({}, EmptyRunExitCode);
		}

		return;
	}

	TArray<FModularTestBucketPlan> BucketPlans = FModularTestRunner::BuildBucketRegistrationPlans(PluginNames, State->Configs, State->ResolvedNameCache, State->Params, State->OwnerByCompanion);

	// Building the plans fails a companion too, when two of its tests claim one row path.
	CollectDiscoveryFailures(State, DiscoveryFailedCompanions, DiscoveryFailedPlugins);

	if (BucketPlans.IsEmpty())
	{
		UE::MTF::Private::GActiveDiscovery.Reset();
		UE::MTF::Private::GRegisteredParentRecords.Reset();
		MaybeExitOnEmptyTests(State->Params, TEXT("No test buckets built"));

		const uint8 EmptyRunExitCode = ComputeEmptyRunExitCode(State->Params.bRunAll, /*bNamedRunFilterMiss=*/false);
		State->ProgressScope.Complete(LOCTEXT("NoTestsFound", "No tests found"), EmptyRunExitCode == 0);

		if (State->OnComplete)
		{
			State->OnComplete({}, EmptyRunExitCode);
		}

		return;
	}

	if (State->Params.bListTestOrder)
	{
		LogTestOrder(BucketPlans);

		UE::MTF::Private::GActiveDiscovery.Reset();
		MaybeExitOnEmptyTests(State->Params, TEXT("Listed the dispatch order"));

		// Listing is what was asked for, so the run's own name filter never makes it a miss.
		const uint8 EmptyRunExitCode = ComputeEmptyRunExitCode(State->Params.bRunAll, /*bNamedRunFilterMiss=*/false);
		State->ProgressScope.Complete(LOCTEXT("ListedTestOrder", "Listed test order"), EmptyRunExitCode == 0);

		if (State->OnComplete)
		{
			State->OnComplete({}, EmptyRunExitCode);
		}

		return;
	}

	UE::MTF::Private::GRegisteredExecutor = MakeShared<FModularTestExecutor>();
	UE::MTF::Private::GRegisteredExecutor->SetTestDependenciesEnabled(State->Params.bTestDependencies);
	UE::MTF::Private::GRegisteredExecutor->SetDiscoveryFailures(MoveTemp(DiscoveryFailedCompanions), MoveTemp(DiscoveryFailedPlugins), FModularTestRunner::BuildNonOwnerClaimantsByCompanion(State->OwnerByCompanion));

	TSet<FString> RefusedPrerequisites;
	TSet<FString> FailedPrerequisites;
	for (const FModularTestUnhostedPrerequisite& Unhosted : FModularTestRunner::FindUnhostedPrerequisiteEdges(State->Configs, State->ResolvedNameCache))
	{
		FModularTestRegistry::Get().GetMutableCompanionDependencies().FindOrAdd(Unhosted.Dependent).Add(Unhosted.PrerequisiteRef);

		if (Unhosted.bPrerequisiteFailed)
		{
			FailedPrerequisites.Add(Unhosted.PrerequisiteRef);
		}
		else
		{
			RefusedPrerequisites.Add(Unhosted.PrerequisiteRef);
		}
	}

	UE::MTF::Private::GRegisteredExecutor->SetUnhostedPrerequisites(MoveTemp(RefusedPrerequisites), MoveTemp(FailedPrerequisites));

	int32 TotalTests = 0;
	int32 TotalSuitePhases = 0;

	const FString GlobalTagFilter = ReadGlobalTagFilter();

	if (!GlobalTagFilter.IsEmpty())
	{
		const TCHAR* Classification = IsPositiveTagFilter(GlobalTagFilter) ? TEXT("positive: its matches force-run opt-out tests") : TEXT("exclusionary: opt-out tests stay excluded");
		UE_LOGF(LogModularTest, Display, "[ModularTestRunner] Global tag filter '%ls' is %ls.", *GlobalTagFilter, Classification);
	}

	for (FModularTestBucketPlan& Plan : BucketPlans)
	{
		if (Plan.TestPaths.IsEmpty())
		{
			continue;
		}

		const TSharedRef<FModularTestBucket>& SharedBucket = Plan.Bucket;
		const FString& SuiteDisplayName = Plan.SuiteDisplayName;
		const FString BucketKey = SharedBucket->MakeKey();
		const int32 BucketSortPriority = Plan.BandBase + BodyPhaseOffset;

		UE_LOGF(LogModularTest, Verbose, "[ModularTestRunner] Companion '%ls' suite '%ls' dispatch band %d, sort priority %d (%d test(s)).", *SharedBucket->TestCompanion, *SuiteDisplayName, Plan.BandBase, BucketSortPriority, Plan.TestPaths.Num());

		const FString FirstAcceptedTags = Plan.TestObjects[0]->GetTags();

		// Wildcard so a mixed-context bucket doesn't context-skip its lifecycle entries; the suite's gate still governs setup.
		const EMTFTestContext LifecycleContext = EMTFTestContext::None;

		UE::MTF::Private::GRegisteredExecutor->RegisterBucket(BucketKey, SharedBucket, Plan.TestPaths, Plan.TestObjects, Plan.InnerSpecPaths, BucketSortPriority);
		TotalTests += Plan.TestPaths.Num();

		const FString SetupPath = FString::Printf(TEXT("ModularTest.%ls.%ls.SuiteSetup"), *SharedBucket->PluginName, *SuiteDisplayName);
		const FString TeardownPath = FString::Printf(TEXT("ModularTest.%ls.%ls.SuiteTeardown"), *SharedBucket->PluginName, *SuiteDisplayName);

		UModularSuiteLifecycleTest* SetupTest = NewObject<UModularSuiteLifecycleTest>();
		SetupTest->InitializeLifecycle(EModularSuiteLifecyclePhase::SuiteSetup, BucketKey, FirstAcceptedTags, LifecycleContext);
		SetupTest->SetPluginName(SharedBucket->PluginName);

		UModularSuiteLifecycleTest* TeardownTest = NewObject<UModularSuiteLifecycleTest>();
		TeardownTest->InitializeLifecycle(EModularSuiteLifecyclePhase::SuiteTeardown, BucketKey, FirstAcceptedTags, LifecycleContext);
		TeardownTest->SetPluginName(SharedBucket->PluginName);

		if (UE::MTF::Private::GRegisteredExecutor->RegisterSuiteLifecycle(BucketKey, SetupTest, SetupPath, Plan.BandBase + SetupPhaseOffset, TeardownTest, TeardownPath, Plan.BandBase + TeardownPhaseOffset))
		{
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			Framework.UnregisterAutomationTestTags(SetupPath);
			Framework.RegisterAutomationTestTags(SetupPath, FirstAcceptedTags, /*bImmutable=*/true);
			Framework.UnregisterAutomationTestTags(TeardownPath);
			Framework.RegisterAutomationTestTags(TeardownPath, FirstAcceptedTags, /*bImmutable=*/true);
			TotalSuitePhases += 2;
		}
	}

	if (TotalTests == 0)
	{
		LogRejectedCandidates(BucketPlans, State->Params);

		UE::MTF::Private::GRegisteredExecutor.Reset();
		UE::MTF::Private::GActiveDiscovery.Reset();
		UE::MTF::Private::GRegisteredParentRecords.Reset();
		const bool bFilteredToEmpty = DidTestFilterRejectEveryCandidate(BucketPlans);
		MaybeExitOnEmptyTests(State->Params, TEXT("No tests to run after filtering"), bFilteredToEmpty);

		const uint8 EmptyRunExitCode = ComputeEmptyRunExitCode(State->Params.bRunAll, IsNamedRunFilterMiss(State->Params, bFilteredToEmpty));
		State->ProgressScope.Complete(LOCTEXT("NoTestsFound", "No tests found"), EmptyRunExitCode == 0);

		if (State->OnComplete)
		{
			State->OnComplete({}, EmptyRunExitCode);
		}

		return;
	}

	// Initial AR gathering can still be in progress during discovery. Do not add spare
	// worker boots to that I/O load while automation is waiting for the controller to be ready.
	// FMTFMultiProcessBackend already prewarms each suite's additional clients at Ready,
	// after its baseline workers initialize, using the correct client indices for that topology.

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	FlushAsyncLoading();

	// Adopted only once registration can no longer bail: an executor dropped on the empty-set path would release on destruction, and the caller releases there too.
	UE::MTF::Private::GRegisteredExecutor->AdoptRunOverrides();

	// After MTF's own selection and before the controller lists the tests, so the report carries the tag.
	// Intended limit: the controller re-applies the global tag filter as a substring match over all tags, so "NOT Slow" drops every test of a plugin named SlowTests.
	UE::MTF::Private::GRegisteredExecutor->ApplyPluginTags();

	FAutomationTestFramework::Get().RegisterExecutor(UE::MTF::Private::GRegisteredExecutor.ToSharedRef());
	UE::MTF::Private::GRegisteredExecutor->BindOnTestsComplete();

	// Defensive: if OnTestsComplete fires before any ExecuteTest dispatch (e.g., FAutomation's
	// own test filter matches zero MTF paths), RunStartTime would be 0.0 and tally would print
	// a nonsense duration. Seed it here so the elapsed time is bounded from registration.
	if (!UE::MTF::Private::GRegisteredExecutor->IsRunStarted())
	{
		UE::MTF::Private::GRegisteredExecutor->SeedRunStartTime(FPlatformTime::Seconds());
	}

	UE_LOGF(LogModularTest, Display, "[Executor] Registered %d entries with FAutomationTestFramework (%d tests, %d suite phases)", TotalTests + TotalSuitePhases, TotalTests, TotalSuitePhases);

	UE::MTF::Private::GRegisteredParentRecords = FModularTestRunner::BuildRegisteredParentRecords(PluginNames, State->Params.PluginNames,
		[](const FString& PluginName)
		{
			TSharedPtr<IPlugin> FoundPlugin = IPluginManager::Get().FindPlugin(PluginName);
			return FoundPlugin.IsValid() ? FoundPlugin->GetDescriptor().VersePath : FString();
		});

	State->ProgressScope.Complete(FText::Format(LOCTEXT("TestsRegistered", "{0} {0}|plural(one=test,other=tests) registered"), TotalTests + TotalSuitePhases), /*bSuccess*/true);

	TFunction<void(TArray<FString>, uint8)> OnComplete = MoveTemp(State->OnComplete);
	UE::MTF::Private::GActiveDiscovery.Reset();
	if (OnComplete)
	{
		OnComplete(MoveTemp(PluginNames), /*EmptyRunExitCode=*/0);
	}
}

} // namespace UE::MTF::Private

TArray<FString> FModularTestRunner::FindDuplicateRowPaths(TConstArrayView<TPair<FString, const UObject*>> Rows)
{
	TMap<FString, const UObject*> FirstClaimantByPath;
	TArray<FString> Duplicates;

	for (const TPair<FString, const UObject*>& Row : Rows)
	{
		const UObject* const* FirstClaimant = FirstClaimantByPath.Find(Row.Key);
		if (FirstClaimant == nullptr)
		{
			FirstClaimantByPath.Add(Row.Key, Row.Value);
			continue;
		}

		if (*FirstClaimant != Row.Value)
		{
			Duplicates.AddUnique(Row.Key);
		}
	}

	return Duplicates;
}

void FModularTestRunner::SyncWithNativeTestIndex()
{
	// Modules that unload during engine exit do so after UObjects are torn down; there is nothing left to sync then.
	if (IsEngineExitRequested() || !IsInGameThread())
	{
		return;
	}

	UE::MTF::FNativeTestIndex& Index = UE::MTF::FNativeTestIndex::Get();
	FModularTestRegistry& Registry = FModularTestRegistry::Get();

	TArray<const FAutomationTestBase*> DepartedTests;
	for (const TPair<FString, FModularTestRegistration>& Pair : Registry.GetAllRegistrations())
	{
		for (const FRegisteredNativeTest& Entry : Pair.Value.NativeTests)
		{
			if (Entry.Test != nullptr && !Index.Contains(*Entry.Test))
			{
				DepartedTests.AddUnique(Entry.Test);
			}
		}
	}

	for (const FAutomationTestBase* DepartedTest : DepartedTests)
	{
		Registry.RemoveNativeTest(*DepartedTest);
	}

	for (TObjectIterator<UModularNativeTestHost> HostIt; HostIt; ++HostIt)
	{
		const FAutomationTestBase* HostedTest = HostIt->GetNativeTest();
		if (HostedTest != nullptr && !Index.Contains(*HostedTest))
		{
			HostIt->Unbind();
		}
	}
}

int32 FModularTestRunner::ComputeBucketBandBase(int32 CompanionPriority, int32 EnvRank)
{
	return (CompanionPriority * UE::MTF::Private::NumEnvRanks + EnvRank) * UE::MTF::Private::PhaseStride;
}

TArray<FModularTestBucketPlan> FModularTestRunner::BuildBucketRegistrationPlans(const TArray<FString>& PluginNames, const TMap<FString, FModularTestConfig>& Configs, const FModularTestResolvedNameCache& ResolvedNameCache, const FModularTestRunParams& Params, const FModularTestCompanionOwners& Owners)
{
	// Only the elected owner discovered each companion, so the other claimants have no classes to build buckets from yet.
	MirrorOwnerRegistrationsToClaimants(Owners);

	TMap<FString, int32> NameToPriority;
	AssignSortPriorities(PluginNames, Configs, ResolvedNameCache, NameToPriority);

	TArray<FModularTestBucket> AllBuckets = FModularTestScheduler::BuildBuckets(PluginNames, Configs);

	UE::MTF::Private::RegisterBucketTestTags(AllBuckets);

	TMap<FString, TSet<FString>> TagPatternCache;
	TArray<UE::MTF::Private::FBucketRegistration> Registrations = UE::MTF::Private::CollectPartitionedBucketRegistrations(AllBuckets, Configs, ResolvedNameCache, Params, Owners, ReadGlobalTagFilter(), TagPatternCache, /*bApplyTagFilters=*/true);
	UE::MTF::Private::DropDuplicateRowPaths(AllBuckets, Registrations);

	TArray<FModularTestBucketPlan> Plans;
	Plans.Reserve(AllBuckets.Num());

	for (int32 BucketIndex = 0; BucketIndex < AllBuckets.Num(); ++BucketIndex)
	{
		FModularTestBucket& Bucket = AllBuckets[BucketIndex];
		UE::MTF::Private::FBucketRegistration& Registration = Registrations[BucketIndex];

		const int32* FoundPriority = NameToPriority.Find(Bucket.TestCompanion);
		const int32 CompanionPriority = FoundPriority ? *FoundPriority : 0;

		// Env rank subdivides the companion band so same-environment suites run adjacent; companion order stays authoritative across bands.
		const int32 EnvRank = UE::MTF::Private::ComputeSuiteEnvRank(Bucket.Suite.Get());
		checkf(EnvRank >= 0 && EnvRank < UE::MTF::Private::NumEnvRanks, TEXT("Env rank %d out of range [0, %d); companion bands would collide."), EnvRank, UE::MTF::Private::NumEnvRanks);

		FModularTestBucketPlan& Plan = Plans.Emplace_GetRef(FModularTestBucketPlan{ MakeShared<FModularTestBucket>(MoveTemp(Bucket)) });

		// Keyed on the companion, not the claiming parent: that is what keeps a partitioned prerequisite from being observed half-run.
		Plan.BandBase = ComputeBucketBandBase(CompanionPriority, EnvRank);
		Plan.TestPaths = MoveTemp(Registration.TestPaths);
		Plan.TestObjects = MoveTemp(Registration.TestObjects);
		Plan.InnerSpecPaths = MoveTemp(Registration.InnerSpecPaths);
		Plan.SuiteDisplayName = MoveTemp(Registration.SuiteDisplayName);
		Plan.TestFilterMatchCount = Registration.TestFilterMatchCount;
		Plan.TestFilterRejectCount = Registration.TestFilterRejectCount;
	}

	return Plans;
}

TArray<FString> FModularTestRunner::AssembleRegisteredParents(const TArray<FString>& PluginNames, const TArray<FModularTestBucket>& Buckets, const TMap<FString, FModularTestConfig>& Configs, const FModularTestResolvedNameCache& ResolvedNameCache, const FModularTestRunParams& Params)
{
	if (PluginNames.IsEmpty())
	{
		return TArray<FString>();
	}

	TMap<FString, TSet<FString>> TagPatternCache;
	UE::MTF::Private::FClaimedTests ClaimedTests;

	int32 TotalTests = 0;
	for (const FModularTestBucket& Bucket : Buckets)
	{
		const UE::MTF::Private::FBucketRegistration Registration = UE::MTF::Private::CollectRegisterableBucketTests(Bucket, Configs, ResolvedNameCache, Params, FString(), TagPatternCache, /*bApplyTagFilters=*/false, ClaimedTests);
		TotalTests += Registration.TestPaths.Num();
	}

	if (TotalTests == 0)
	{
		return TArray<FString>();
	}

	return PluginNames;
}

TArray<FModularTestRegisteredParentRecord> FModularTestRunner::BuildRegisteredParentRecords(const TArray<FString>& RegisteredParents, const TArray<FModularTestUnresolvedPluginRef>& CallerRefs, TFunctionRef<FString(const FString&)> GetVersePathForPlugin)
{
	TArray<FModularTestRegisteredParentRecord> Records;
	Records.Reserve(RegisteredParents.Num());

	for (const FString& ParentName : RegisteredParents)
	{
		const FString VersePath = GetVersePathForPlugin(ParentName);

		const FModularTestUnresolvedPluginRef* MatchedRef = CallerRefs.FindByPredicate(
			[&ParentName, &VersePath](const FModularTestUnresolvedPluginRef& CallerRef)
			{
				return CallerRef.ToString() == ParentName || (!VersePath.IsEmpty() && CallerRef.ToString() == VersePath);
			});

		FModularTestRegisteredParentRecord& Record = Records.AddDefaulted_GetRef();
		Record.Ref = MatchedRef ? *MatchedRef : FModularTestUnresolvedPluginRef(ParentName);
		Record.ParentName = ParentName;
	}

	return Records;
}

TArray<FModularTestRegisteredParentRecord> FModularTestRunner::GetRegisteredParentRecords()
{
	return UE::MTF::Private::GRegisteredParentRecords;
}

FModularTestUnmountPlan FModularTestRunner::ComputeUnmountPlan(const TArray<FModularTestUnresolvedPluginRef>& TargetParentRefs, const TArray<FModularTestRegisteredParentRecord>& RegisteredParents, const TMap<FString, FModularTestConfig>& ConfigsByParent, const TArray<FModularTestUnresolvedPluginRef>& ActiveCompanionRefs, TFunctionRef<FModularTestUnmountPluginFacts(const FModularTestUnresolvedPluginRef&)> GetCompanionFacts)
{
	FModularTestUnmountPlan Plan;

	auto FindRecord = [&RegisteredParents](const FModularTestUnresolvedPluginRef& TargetRef) -> const FModularTestRegisteredParentRecord*
	{
		const FModularTestRegisteredParentRecord* ByRef = RegisteredParents.FindByPredicate([&TargetRef](const FModularTestRegisteredParentRecord& Record) { return Record.Ref == TargetRef; });
		if (ByRef)
		{
			return ByRef;
		}

		return RegisteredParents.FindByPredicate([&TargetRef](const FModularTestRegisteredParentRecord& Record) { return Record.ParentName == TargetRef.ToString(); });
	};

	auto CompanionsOfParent = [&ConfigsByParent](const FString& ParentName)
	{
		TArray<FModularTestUnresolvedPluginRef> Companions;

		if (const FModularTestConfig* Config = ConfigsByParent.Find(ParentName))
		{
			for (const FModularTestConfigEntry& Entry : Config->Entries)
			{
				Companions.AddUnique(Entry.TestPlugin);
			}
		}

		return Companions;
	};

	// Resolve targets to records; unmatched targets report NotRegistered and take no further part.
	TArray<const FModularTestRegisteredParentRecord*> MatchedRecords;
	TArray<int32> MatchedResultIndices;

	for (const FModularTestUnresolvedPluginRef& TargetRef : TargetParentRefs)
	{
		FModularTestUnmountParentResult& Result = Plan.ParentResults.AddDefaulted_GetRef();
		Result.ParentRef = TargetRef;

		const FModularTestRegisteredParentRecord* Record = FindRecord(TargetRef);
		if (Record && !MatchedRecords.Contains(Record))
		{
			Result.Outcome = EModularTestUnmountOutcome::Unmounted;
			MatchedRecords.Add(Record);
			MatchedResultIndices.Add(Plan.ParentResults.Num() - 1);
		}
		else if (Record)
		{
			Result.Outcome = EModularTestUnmountOutcome::NotRegistered;
			Result.Reason = TEXT("Duplicate target");
		}
		else
		{
			Result.Outcome = EModularTestUnmountOutcome::NotRegistered;
			Result.Reason = TEXT("Not currently registered");
		}
	}

	// A companion is droppable only while no keeper parent (non-target, or refused target) still lists it.
	auto ComputeDroppable = [&RegisteredParents, &ActiveCompanionRefs, &CompanionsOfParent](const TArray<const FModularTestRegisteredParentRecord*>& AcceptedRecords)
	{
		TSet<FModularTestUnresolvedPluginRef> KeeperCompanions;
		for (const FModularTestRegisteredParentRecord& Record : RegisteredParents)
		{
			if (AcceptedRecords.Contains(&Record))
			{
				continue;
			}

			for (const FModularTestUnresolvedPluginRef& Companion : CompanionsOfParent(Record.ParentName))
			{
				KeeperCompanions.Add(Companion);
			}
		}

		TArray<FModularTestUnresolvedPluginRef> Droppable;
		for (const FModularTestRegisteredParentRecord* Accepted : AcceptedRecords)
		{
			for (const FModularTestUnresolvedPluginRef& Companion : CompanionsOfParent(Accepted->ParentName))
			{
				if (!KeeperCompanions.Contains(Companion) && ActiveCompanionRefs.Contains(Companion))
				{
					Droppable.AddUnique(Companion);
				}
			}
		}

		return Droppable;
	};

	// Tentative droppable set assuming every matched target proceeds.
	const TArray<FModularTestUnresolvedPluginRef> TentativeDroppable = ComputeDroppable(MatchedRecords);

	// Collect violating companions, then refuse every matched target that lists one.
	TMap<FModularTestUnresolvedPluginRef, FString> ViolationsByCompanion;
	TSet<FModularTestUnresolvedPluginRef> SelfListedCompanions;
	for (const FModularTestUnresolvedPluginRef& Companion : TentativeDroppable)
	{
		const FModularTestUnmountPluginFacts Facts = GetCompanionFacts(Companion);

		if (!Facts.bKnown)
		{
			continue;
		}

		// The runner never mounted a production plugin that lists itself, so it is neither droppable nor a reason to refuse.
		// An ExplicitlyLoaded plugin that names itself was mounted like any other companion and drops like one.
		if (Facts.bSelfListed && !Facts.bExplicitlyLoaded)
		{
			SelfListedCompanions.Add(Companion);
			continue;
		}

		if (Facts.bCanContainVerse && !Facts.bIsGameFeature)
		{
			ViolationsByCompanion.Add(Companion, FString::Printf(TEXT("Companion '%s' contains Verse (unmount refused)"), *Companion.ToString()));
		}
		else if (!Facts.NonReloadableModule.IsEmpty())
		{
			ViolationsByCompanion.Add(Companion, FString::Printf(TEXT("Companion '%s' module '%s' does not support unloading"), *Companion.ToString(), *Facts.NonReloadableModule));
		}
		else if (!Facts.bExplicitlyLoaded)
		{
			ViolationsByCompanion.Add(Companion, FString::Printf(TEXT("Companion '%s' is not ExplicitlyLoaded"), *Companion.ToString()));
		}
	}

	TArray<const FModularTestRegisteredParentRecord*> AcceptedRecords;
	for (int32 MatchIndex = 0; MatchIndex < MatchedRecords.Num(); ++MatchIndex)
	{
		const FModularTestRegisteredParentRecord* Record = MatchedRecords[MatchIndex];
		FModularTestUnmountParentResult& Result = Plan.ParentResults[MatchedResultIndices[MatchIndex]];

		FString RefusalReason;
		for (const FModularTestUnresolvedPluginRef& Companion : CompanionsOfParent(Record->ParentName))
		{
			if (const FString* Violation = ViolationsByCompanion.Find(Companion))
			{
				RefusalReason = *Violation;
				break;
			}
		}

		if (RefusalReason.IsEmpty())
		{
			AcceptedRecords.Add(Record);
		}
		else
		{
			Result.Outcome = EModularTestUnmountOutcome::Refused;
			Result.Reason = RefusalReason;
		}
	}

	// Recompute with accepted targets only; shrinking drops cannot introduce new violations.
	Plan.DroppableCompanions = ComputeDroppable(AcceptedRecords);

	// A self-listed plugin stays loaded, but no remaining parent needs its tests, so its registrations go the way an unload's would.
	for (const FModularTestUnresolvedPluginRef& Companion : Plan.DroppableCompanions)
	{
		if (SelfListedCompanions.Contains(Companion))
		{
			Plan.SelfListedCompanionsToForget.Add(Companion);
		}
	}

	Plan.DroppableCompanions.RemoveAll([&SelfListedCompanions](const FModularTestUnresolvedPluginRef& Companion) { return SelfListedCompanions.Contains(Companion); });

	for (const FModularTestRegisteredParentRecord& Record : RegisteredParents)
	{
		if (!AcceptedRecords.Contains(&Record))
		{
			Plan.RemainingUnion.Add(Record.Ref);
		}
	}

	for (int32 MatchIndex = 0; MatchIndex < MatchedRecords.Num(); ++MatchIndex)
	{
		const FModularTestRegisteredParentRecord* Record = MatchedRecords[MatchIndex];
		if (!AcceptedRecords.Contains(Record))
		{
			continue;
		}

		for (const FModularTestUnresolvedPluginRef& Companion : CompanionsOfParent(Record->ParentName))
		{
			if (Plan.DroppableCompanions.Contains(Companion))
			{
				Plan.ParentResultIndicesByCompanion.FindOrAdd(Companion).Add(MatchedResultIndices[MatchIndex]);
			}
		}
	}

	return Plan;
}

void FModularTestRunner::RunTests(FModularTestRunParams Params)
{
	check(IsInGameThread());
	check(GEngine);

	UE::MTF::LogEnvironmentFingerprint();

	// Capture only the primitives needed for dispatch; RegisterWithAutomation takes ownership of Params.
	const bool bRunAll = Params.bRunAll;
	const bool bHasPluginNames = !Params.PluginNames.IsEmpty();
	const int32 RunCount = Params.RunCount;

	// Retire the prior operation first so this run opens its own toast rather than joining the one being replaced.
	UE::MTF::Private::ReleasePriorRegistration();

	// Owns its own toast from discovery through the final tally, never joining another operation's; handed to the executor once dispatch is queued.
	TSharedRef<UE::MTF::FMTFProgressScope> ProgressScope = MakeShared<UE::MTF::FMTFProgressScope>(UE::MTF::FMTFProgressScope::AcquireNew(LOCTEXT("PreparingRun", "Preparing test run...")));
	UE::MTF::Private::BindCancelToRunner(*ProgressScope);

	UE::MTF::Private::FOuterOperation RunOperation;
	RunOperation.bDispatchesRun = true;
	UE::MTF::Private::GStagedOuterOperation = RunOperation;
	RegisterWithAutomation(MoveTemp(Params), [bRunAll, bHasPluginNames, RunCount, ProgressScope](TArray<FString> DispatchPluginNames, uint8 EmptyRunExitCode)
	{
		// If RegisterWithAutomation bailed (no tests discovered / filtered out), the executor
		// was reset and there's nothing to dispatch. RegisterWithAutomation already handled
		// the empty-set exit-on-Unattended path internally.
		if (!UE::MTF::Private::GRegisteredExecutor.IsValid())
		{
			// A refused run has no executor teardown to release the knobs its registration applied.
			UE::MTF::ReleaseAppliedRunOverrides();
			ProgressScope->Complete(LOCTEXT("NoTestsToRun", "No tests to run"), EmptyRunExitCode == 0);
			return;
		}

		FString AutoFilter;
		if (bRunAll || !bHasPluginNames)
		{
			AutoFilter = TEXT("ModularTest.");
		}
		else
		{
			for (const FString& Name : DispatchPluginNames)
			{
				if (!AutoFilter.IsEmpty())
				{
					AutoFilter += TEXT("+");
				}
				AutoFilter += FString::Printf(TEXT("ModularTest.%ls"), *Name);
			}
		}

		// Safe as substrings: an MTF run requests no flag class, so the controller lists only this executor's rows.
		for (const FString& Token : UE::MTF::Private::GRegisteredExecutor->GetOwnPathFilterTokens())
		{
			AutoFilter += TEXT("+") + Token;
		}

		// A standalone "Now" zeroes the exec's 5s worker-discovery delay; the "RunTests Now" form parses as a no-op and queues nothing.
		const FString Cmd = FString::Printf(TEXT("Automation Now;RunTests %ls"), *AutoFilter);
		const bool bExecOk = GEngine->Exec(nullptr, *Cmd);

		// Set passes AFTER Exec: AutomationCommandline::Init() runs inside Exec and resets
		// NumTestPasses to the -TestLoops= default. Setting it after Init means our value
		// wins before RequestTests calls Controller->RunTests().
		if (bExecOk)
		{
			if (IAutomationControllerModule* Module = FModuleManager::GetModulePtr<IAutomationControllerModule>("AutomationController"))
			{
				IAutomationControllerManagerRef Controller = Module->GetAutomationController();
				Controller->SetNumPasses(FMath::Max(1, RunCount));

				// Requesting no flag class stops every other registered test's GetTests() from running; MTF's executor tests enumerate unfiltered.
				Controller->SetRequestedTestFlags(EAutomationTestFlags::None);
			}

			// The controller still has to find a worker and fetch its test list before the first dispatch, which can take a while.
			ProgressScope->SetProgressText(LOCTEXT("WaitingForTestsToStart", "Waiting for the tests to start..."));
			UE::MTF::Private::GRegisteredExecutor->OnRunDispatchQueued(MoveTemp(*ProgressScope));
		}

		if (!bExecOk)
		{
			// Exec returned false means the "Automation RunTests" command handler is not registered
			// (e.g., AutomationController module not loaded). Executor would otherwise stay bound to
			// OnTestsComplete forever with no dispatch to trigger it. Tear down and exit non-zero
			// under Unattended/Commandlet so CI surfaces the failure instead of hanging.
			UE_LOGF(LogModularTest, Error,
				"[ModularTestRunner] GEngine->Exec('%ls') returned false; dispatch did not run. Tearing down executor and aborting run.",
				*Cmd);
			ProgressScope->Complete(LOCTEXT("DispatchFailed", "Failed to start the test run"), /*bSuccess*/false);
			FModularTestRunner::CancelTests();

			// No executor run ever started, so nothing else closes the run's progress surfaces.
			UE::MTF::Private::EmitRunBoundaryWithoutExecutorRun(EModularTestPhaseOutcome::Failed);

			// Fully unregister so interactive UI callers polling IsRunning() see a clean idle state,
			// not a stuck registered-but-never-dispatched executor. Next RunTests call re-registers fresh.
			FModularTestRunner::UnregisterFromAutomation();
			if (IsRunningCommandlet() || FParse::Param(FCommandLine::Get(), TEXT("Unattended")))
			{
				FPlatformMisc::RequestExitWithStatus(true, 1);
			}
		}
	});
}

void FModularTestRunner::RegisterWithAutomation(FModularTestRunParams Params, TFunction<void(TArray<FString>, uint8)> OnComplete)
{
	// Taken on entry, so no registration this call goes on to trigger can consume it.
	const TOptional<UE::MTF::Private::FOuterOperation> OuterOperation = MoveTemp(UE::MTF::Private::GStagedOuterOperation);
	UE::MTF::Private::GStagedOuterOperation.Reset();

	UE::MTF::Private::ReleasePriorRegistration();

	// A cancelled or replaced registration can leave knobs applied with no executor teardown to release them.
	UE::MTF::ReleaseAppliedRunOverrides();

	// Applied before discovery so the opt-out gates and the warm-pool claim identity see this run's knobs; browsing params carry none.
	UE::MTF::ApplyRunOverrides(Params.Overrides);

	// Once per run, not per mount batch: dependency expansion re-enters LoadTestCompanions, and a per-batch
	// reset would wipe the skips this run's empty-set classification depends on.
	UE::MTF::ResetCompanionSkipReasons();
	UE::MTF::ResetCompanionFailureReasons();

	TSharedRef<UE::MTF::Private::FDiscoveryState> State = MakeShared<UE::MTF::Private::FDiscoveryState>();
	State->Params = MoveTemp(Params);
	State->OnComplete = MoveTemp(OnComplete);
	State->bDispatchesRun = OuterOperation.IsSet() && OuterOperation->bDispatchesRun;
	State->bCompletesOnCancel = State->Params.bCompletesOnCancel || (OuterOperation.IsSet() && OuterOperation->bCompletesOnCancel);
	State->ProgressScope = OuterOperation.IsSet()
		? UE::MTF::FMTFProgressScope::Acquire(LOCTEXT("DiscoveringTests", "Discovering tests..."))
		: UE::MTF::FMTFProgressScope::AcquireNew(LOCTEXT("DiscoveringTests", "Discovering tests..."));

	// A joined scope (RunTests, UnmountPlugins) leaves cancellation to the operation that owns the toast.
	if (State->ProgressScope.IsOwner())
	{
		UE::MTF::Private::BindCancelToRunner(State->ProgressScope);
	}

	UE::MTF::Private::GActiveDiscovery = State;

	UE::MTF::Private::WaitForResolversReady(
		[State]()
		{
			DiscoverTestCompanions(State->Params,
				[State](TMap<FString, FModularTestConfig> Configs) mutable
				{
					if (State->bCancelled)
					{
						return;
					}

					if (Configs.IsEmpty())
					{
						UE::MTF::Private::GActiveDiscovery.Reset();
						UE::MTF::Private::GRegisteredParentRecords.Reset();
						MaybeExitOnEmptyTests(State->Params, TEXT("No test companions found"));

						const uint8 EmptyRunExitCode = ComputeEmptyRunExitCode(State->Params.bRunAll, /*bNamedRunFilterMiss=*/false);
						State->ProgressScope.Complete(LOCTEXT("NoTestsFound", "No tests found"), EmptyRunExitCode == 0);

						if (State->OnComplete)
						{
							State->OnComplete({}, EmptyRunExitCode);
						}

						return;
					}

					State->Configs = MoveTemp(Configs);

					DiscoverTests(State->Configs, State->ResolvedNameCache, State->Params.bTestDependencies, State->OwnerByCompanion, State->ParentsInCallerOrder,
						[State](TArray<FString> PluginNames) mutable
						{
							if (State->bCancelled)
							{
								return;
							}
							FinalizeDiscovery(State, MoveTemp(PluginNames));
						},
						[State]() { return State->bCancelled; });
				},
				[State]() { return State->bCancelled; },
				&State->ParentsInCallerOrder);
		},
		[State]() { return State->bCancelled; });
}

void FModularTestRunner::UnregisterFromAutomation()
{
	if (UE::MTF::Private::GRegisteredExecutor.IsValid())
	{
		UE::MTF::Private::GRegisteredExecutor->UnbindOnTestsComplete();
	}
	UE::MTF::Private::GRegisteredExecutor.Reset();
	UE::MTF::Private::GRegisteredParentRecords.Reset();
}

void FModularTestRunner::UnmountPlugins(TArray<FModularTestUnresolvedPluginRef> ParentRefs, TFunction<void(FModularTestUnmountResult)> OnComplete)
{
	auto CompleteAllRefused = [&ParentRefs, &OnComplete](const TCHAR* Reason)
	{
		FModularTestUnmountResult Result;
		for (const FModularTestUnresolvedPluginRef& ParentRef : ParentRefs)
		{
			FModularTestUnmountParentResult& ParentResult = Result.ParentResults.AddDefaulted_GetRef();
			ParentResult.ParentRef = ParentRef;
			ParentResult.Outcome = EModularTestUnmountOutcome::Refused;
			ParentResult.Reason = Reason;
		}

		for (const FModularTestRegisteredParentRecord& Record : UE::MTF::Private::GRegisteredParentRecords)
		{
			Result.RegisteredParents.Add(Record.ParentName);
		}

		if (OnComplete)
		{
			OnComplete(MoveTemp(Result));
		}
	};

	if (IsDiscovering())
	{
		CompleteAllRefused(TEXT("Discovery is in flight"));
		return;
	}

	if (IsRunning() || UE::MTF::Private::GetActiveMTFTest() != nullptr)
	{
		CompleteAllRefused(TEXT("A test run is active"));
		return;
	}

	const TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> ActiveHandles = UE::MTF::GetActiveTestCompanionPluginHandles();

	auto GatherCompanionFacts = [&ActiveHandles](const FModularTestUnresolvedPluginRef& CompanionRef)
	{
		FModularTestUnmountPluginFacts Facts;

		const TSharedRef<IModularTestResolvedPluginHandle>* Handle = ActiveHandles.Find(CompanionRef);
		if (!Handle)
		{
			return Facts;
		}

		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin((*Handle)->GetResolvedName());
		if (!Plugin.IsValid())
		{
			return Facts;
		}

		Facts.bKnown = true;
		Facts.bExplicitlyLoaded = Plugin->GetDescriptor().bExplicitlyLoaded;
		if (const FModularTestConfig* OwnConfig = FModularTestConfigRegistry::Get().FindByParentPlugin(Plugin->GetName()))
		{
			Facts.bSelfListed = UE::MTF::IsSelfListedTestPlugin(*Plugin, *OwnConfig);
		}
		Facts.bCanContainVerse = Plugin->CanContainVerse();
		{
			FString UnusedPluginUrl;
			Facts.bIsGameFeature = UGameFeaturesSubsystem::Get().GetPluginURLByName(Plugin->GetName(), UnusedPluginUrl);
		}

		FModuleManager& ModuleManager = FModuleManager::Get();
		for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
		{
			IModuleInterface* LoadedModule = ModuleManager.GetModule(Module.Name);
			if (LoadedModule && !LoadedModule->SupportsDynamicReloading())
			{
				Facts.NonReloadableModule = Module.Name.ToString();
				break;
			}
		}

		return Facts;
	};

	FModularTestUnmountPlan Plan;
	{
		TArray<FModularTestUnresolvedPluginRef> ActiveCompanionRefs;
		ActiveHandles.GetKeys(ActiveCompanionRefs);

		FModularTestConfigRegistry::Get().EnsureBuilt();
		Plan = ComputeUnmountPlan(ParentRefs, UE::MTF::Private::GRegisteredParentRecords, FModularTestConfigRegistry::Get().AllByParent(), ActiveCompanionRefs, GatherCompanionFacts);
	}

	// Retain the droppable companions' handles: both re-register and teardown destroy the active map's refs
	// before the unmount below runs, and an early release may unpin installed content under a mounted plugin.
	TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> RetainedHandles;
	for (const FModularTestUnresolvedPluginRef& Companion : Plan.DroppableCompanions)
	{
		if (const TSharedRef<IModularTestResolvedPluginHandle>* Handle = ActiveHandles.Find(Companion))
		{
			RetainedHandles.Add(Companion, *Handle);
		}
	}

	// Nothing to unload for these, and the rediscovery below early-outs on an empty config set without reaching the registry
	// Clear(), so their entries would outlive the parent unless dropped here.
	for (const FModularTestUnresolvedPluginRef& Companion : Plan.SelfListedCompanionsToForget)
	{
		if (const TSharedRef<IModularTestResolvedPluginHandle>* Handle = ActiveHandles.Find(Companion))
		{
			FModularTestRegistry::Get().RemoveCompanion((*Handle)->GetResolvedName());
		}
	}

	TSharedRef<FModularTestUnmountPlan> SharedPlan = MakeShared<FModularTestUnmountPlan>(MoveTemp(Plan));

	// No cancel handler: an unmount abandoned partway would leave companions half-unloaded and OnComplete never called.
	TSharedRef<UE::MTF::FMTFProgressScope> ProgressScope = MakeShared<UE::MTF::FMTFProgressScope>(UE::MTF::FMTFProgressScope::AcquireNew(LOCTEXT("UnmountingPlugins", "Unmounting test plugins...")));

	auto UnmountDroppedAndReport = [SharedPlan, RetainedHandles = MoveTemp(RetainedHandles), OnComplete = MoveTemp(OnComplete), ProgressScope](TArray<FString> RegisteredParents, uint8 EmptyRunExitCode) mutable
	{
		TArray<TSharedRef<IModularTestResolvedPluginHandle>> CompanionsToUnmount;
		TMap<FString, FModularTestUnresolvedPluginRef> ResolvedToUnresolvedNames;
		for (const FModularTestUnresolvedPluginRef& Companion : SharedPlan->DroppableCompanions)
		{
			if (const TSharedRef<IModularTestResolvedPluginHandle>* Handle = RetainedHandles.Find(Companion))
			{
				CompanionsToUnmount.Add(*Handle);
				ResolvedToUnresolvedNames.Emplace((*Handle)->GetResolvedName(), Companion);
			}
		}

		UE::MTF::UnmountTestCompanions(CompanionsToUnmount,
			[SharedPlan, RegisteredParents = MoveTemp(RegisteredParents), RetainedHandles = MoveTemp(RetainedHandles), ResolvedToUnresolvedNames = MoveTemp(ResolvedToUnresolvedNames), OnComplete = MoveTemp(OnComplete), ProgressScope](TArray<FString> HandledPlugins, TArray<FModularTestUnloadPluginResult> RawUnloadResults) mutable
			{
				// Store any error information in the result data
				// Note: Logging the error/success happened within UnmountTestCompanions
				for (const FModularTestUnloadPluginResult& UnloadResult : RawUnloadResults)
				{
					if (UnloadResult.UnloadedNameOrError.HasError())
					{
						if (const FModularTestUnresolvedPluginRef* Companion = ResolvedToUnresolvedNames.Find(UnloadResult.Handle->GetResolvedName()))
						{
							if (const TArray<int32>* OwnerIndices = SharedPlan->ParentResultIndicesByCompanion.Find(*Companion))
							{
								for (const int32 OwnerIndex : *OwnerIndices)
								{
									SharedPlan->ParentResults[OwnerIndex].Outcome = EModularTestUnmountOutcome::UnmountFailed;
									SharedPlan->ParentResults[OwnerIndex].Reason = UnloadResult.UnloadedNameOrError.GetError().ToString();
								}
							}
						}
					}
					else
					{
						// A companion-config discovery that early-outs on an empty config set never reaches the registry Clear(), so drop the unmounted companion's entries here.
						FModularTestRegistry::Get().RemoveCompanion(UnloadResult.UnloadedNameOrError.GetValue());
					}
				}

				RetainedHandles.Reset();

				const bool bAllUnloaded = !RawUnloadResults.ContainsByPredicate([](const FModularTestUnloadPluginResult& UnloadResult) { return UnloadResult.UnloadedNameOrError.HasError(); });
				ProgressScope->Complete(bAllUnloaded ? LOCTEXT("UnmountComplete", "Test plugins unmounted") : LOCTEXT("UnmountFailed", "Some test plugins failed to unmount"), bAllUnloaded);

				FModularTestUnmountResult Result;
				Result.ParentResults = MoveTemp(SharedPlan->ParentResults);
				Result.RegisteredParents = MoveTemp(RegisteredParents);

				if (OnComplete)
				{
					OnComplete(MoveTemp(Result));
				}
			},
			{},
			TEXT("[ModularTestRunner]"));
	};

	if (SharedPlan->RemainingUnion.IsEmpty())
	{
		FModularTestRegistry::Get().Clear();
		UE::MTF::ClearActiveTestCompanionPlugins();
		UnregisterFromAutomation();

		UnmountDroppedAndReport({}, /*EmptyRunExitCode=*/0);
		return;
	}

	FModularTestRunParams Params;
	Params.PluginNames = SharedPlan->RemainingUnion;

	UE::MTF::Private::FOuterOperation UnmountOperation;
	UnmountOperation.bCompletesOnCancel = true;
	UE::MTF::Private::GStagedOuterOperation = UnmountOperation;
	RegisterWithAutomation(MoveTemp(Params), MoveTemp(UnmountDroppedAndReport));
}

FString FModularTestRunner::ComposeTagFilterForTest(const FString& GlobalTagFilter, const FString& EntryTagFilter)
{
	return ComposeTagFilter(GlobalTagFilter, EntryTagFilter);
}

bool FModularTestRunner::IsPositiveTagFilterForTest(const FString& TagFilterExpression)
{
	return IsPositiveTagFilter(TagFilterExpression);
}

TArray<FModularTestUnresolvedPluginRef> FModularTestRunner::ParseRunValuePluginNames(const FString& RunValue)
{
	TArray<FString> PluginNames;
	RunValue.ParseIntoArray(PluginNames, TEXT("+"));

	TArray<FModularTestUnresolvedPluginRef> Refs;
	Refs.Reserve(PluginNames.Num());

	for (const FString& PluginName : PluginNames)
	{
		Refs.Add(FModularTestUnresolvedPluginRef(PluginName));
	}

	return Refs;
}

uint8 FModularTestRunner::ComputeEmptyRunExitCodeForTest(const FModularTestRunParams& Params, bool bFilteredToEmpty)
{
	return ComputeEmptyRunExitCode(Params.bRunAll, IsNamedRunFilterMiss(Params, bFilteredToEmpty));
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_MODULAR_TEST_RUNNER
