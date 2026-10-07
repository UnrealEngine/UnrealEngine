// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestSharedCompanionSelfTests.h"

#include "ModularTestConfig.h"
#include "ModularTestExecutor.h"
#include "ModularTestRegistry.h"
#include "ModularTestRunner.h"

#if WITH_MODULAR_TEST_RUNNER

namespace UE::MTF::SharedCompanionSelfTests
{

static FModularTestConfigEntry MakeEntry(const TCHAR* Companion, const TArray<FString>& Suites, const TCHAR* TagFilter)
{
	FModularTestConfigEntry Entry;
	Entry.TestPlugin = FModularTestUnresolvedPluginRef(Companion);
	Entry.Suites = Suites;
	Entry.TagFilter = TagFilter;

	return Entry;
}

static void AddParent(TMap<FString, FModularTestConfig>& InOutConfigs, const TCHAR* ParentName, FModularTestConfigEntry Entry)
{
	FModularTestConfig& Config = InOutConfigs.FindOrAdd(ParentName);
	Config.Entries.Add(MoveTemp(Entry));
}

static const FModularTestConfigEntry* FindEntry(const TMap<FString, FModularTestConfig>& Configs, const TCHAR* ParentName, const TCHAR* Companion)
{
	const FModularTestConfig* Config = Configs.Find(ParentName);

	return Config ? Config->FindMatchingEntry(FModularTestUnresolvedPluginRef(Companion)) : nullptr;
}

// These specs mount every companion under its own name, so the resolved map is an identity over the refs the configs name.
static TMap<FModularTestUnresolvedPluginRef, FString> MakeLoadedNames(const TMap<FString, FModularTestConfig>& Configs)
{
	TMap<FModularTestUnresolvedPluginRef, FString> LoadedNames;

	for (const TPair<FString, FModularTestConfig>& Parent : Configs)
	{
		for (const FModularTestConfigEntry& Entry : Parent.Value.Entries)
		{
			LoadedNames.Add(Entry.TestPlugin, Entry.TestPlugin.ToString());
		}
	}

	return LoadedNames;
}

static FString OwnerOf(const FModularTestCompanionOwners& Owners, const TCHAR* ResolvedCompanion)
{
	const FModularTestCompanionOwner* Ownership = Owners.Find(ResolvedCompanion);

	return Ownership ? Ownership->OwnerName : FString();
}

static FString ResolveRefAsName(const FModularTestUnresolvedPluginRef& CompanionRef)
{
	return CompanionRef.ToString();
}

// A spec asserting a claimant is NOT marked proves nothing unless the pipeline really folded that claimant first.
static bool IsClaimantFolded(const TMap<FString, TSet<FString>>& FoldedClaimantsByCompanion, const TCHAR* Companion, const TCHAR* Claimant)
{
	const TSet<FString>* FoldedClaimants = FoldedClaimantsByCompanion.Find(Companion);

	return FoldedClaimants && FoldedClaimants->Contains(Claimant);
}

} // namespace UE::MTF::SharedCompanionSelfTests

#endif // WITH_MODULAR_TEST_RUNNER

void USelfTest_SharedCompanionClaims_Spec::Define()
{
#if WITH_MODULAR_TEST_RUNNER
	using namespace UE::MTF::SharedCompanionSelfTests;

	const FString SharedCompanion(TEXT("SharedTests"));

	Describe(TEXT("Shared companion ownership"), [this, SharedCompanion]()
	{
		// AlphaParent sorts first but is scoped; electing by name instead of by width would hand it the companion.
		It(TEXT("gives a companion claimed by two parents to the widest claimant, not the first by name"), [this, SharedCompanion]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UNarrowSuite") }, TEXT("[Smoke]")));
			AddParent(Configs, TEXT("ZuluParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("AlphaParent"), TEXT("ZuluParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_REQUIRE_EQUAL_INT(TEXT("Exactly one companion owned"), OwnerByCompanion.Num(), 1);
			TEST_ASSERT_EQUAL_STRING(TEXT("Widest claimant owns it"), OwnerOf(OwnerByCompanion, *SharedCompanion), TEXT("ZuluParent"));
		});

		It(TEXT("never narrows the owner when folding in a scoped claimant"), [this, SharedCompanion]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UNarrowSuite") }, TEXT("[Smoke]")));
			AddParent(Configs, TEXT("ZuluParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("AlphaParent"), TEXT("ZuluParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			const FString OwnerName = OwnerOf(OwnerByCompanion, *SharedCompanion);
			const FModularTestConfigEntry* OwnerEntry = FindEntry(Configs, *OwnerName, TEXT("SharedTests"));

			TEST_ASSERT_EQUAL_STRING(TEXT("Unconstrained claimant owns it"), OwnerName, TEXT("ZuluParent"));
			TEST_REQUIRE_TRUE(TEXT("Owner entry survives"), OwnerEntry != nullptr);
			TEST_ASSERT_TRUE(TEXT("Suites stay unconstrained"), OwnerEntry->Suites.IsEmpty());
			TEST_ASSERT_TRUE(TEXT("TagFilter stays unconstrained"), OwnerEntry->TagFilter.IsEmpty());
		});

		// The case that makes a union necessary: no single claimant's scope covers the other, so picking one would drop tests.
		It(TEXT("unions disjoint suite allow-lists so neither parent's suite is dropped"), [this, SharedCompanion]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("ParentX"), MakeEntry(TEXT("SharedTests"), { TEXT("USuiteX") }, TEXT("")));
			AddParent(Configs, TEXT("ParentY"), MakeEntry(TEXT("SharedTests"), { TEXT("USuiteY") }, TEXT("")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("ParentX"), TEXT("ParentY") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_ASSERT_EQUAL_STRING(TEXT("Sorted-first claimant breaks the tie"), OwnerOf(OwnerByCompanion, *SharedCompanion), TEXT("ParentX"));

			const FModularTestConfigEntry* OwnerEntry = FindEntry(Configs, TEXT("ParentX"), TEXT("SharedTests"));

			TEST_REQUIRE_TRUE(TEXT("Owner entry survives"), OwnerEntry != nullptr);
			TEST_ASSERT_EQUAL_INT(TEXT("Both suites survive the merge"), OwnerEntry->Suites.Num(), 2);
			TEST_ASSERT_TRUE(TEXT("Owner's own suite kept"), OwnerEntry->Suites.Contains(TEXT("USuiteX")));
			TEST_ASSERT_TRUE(TEXT("Other claimant's suite folded in"), OwnerEntry->Suites.Contains(TEXT("USuiteY")));
		});

		It(TEXT("ors two distinct tag filters rather than discarding one"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("ParentX"), MakeEntry(TEXT("SharedTests"), { TEXT("USuiteX") }, TEXT("[Smoke]")));
			AddParent(Configs, TEXT("ParentY"), MakeEntry(TEXT("SharedTests"), { TEXT("USuiteY") }, TEXT("[Nightly]")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("ParentX"), TEXT("ParentY") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			const FModularTestConfigEntry* OwnerEntry = FindEntry(Configs, TEXT("ParentX"), TEXT("SharedTests"));

			TEST_REQUIRE_TRUE(TEXT("Owner entry survives"), OwnerEntry != nullptr);
			TEST_ASSERT_TRUE(TEXT("Owner's tag kept"), OwnerEntry->TagFilter.Contains(TEXT("[Smoke]")));
			TEST_ASSERT_TRUE(TEXT("Other claimant's tag folded in"), OwnerEntry->TagFilter.Contains(TEXT("[Nightly]")));
		});

		It(TEXT("leaves a companion claimed by a single parent exactly as authored"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("SoloParent"), MakeEntry(TEXT("SoloTests"), { TEXT("USoloSuite") }, TEXT("[Smoke]")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("SoloParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_ASSERT_EQUAL_STRING(TEXT("Sole claimant owns it"), OwnerOf(OwnerByCompanion, TEXT("SoloTests")), TEXT("SoloParent"));

			const FModularTestConfigEntry* SoloEntry = FindEntry(Configs, TEXT("SoloParent"), TEXT("SoloTests"));

			TEST_REQUIRE_TRUE(TEXT("Entry survives"), SoloEntry != nullptr);
			TEST_ASSERT_EQUAL_INT(TEXT("Suite allow-list untouched"), SoloEntry->Suites.Num(), 1);
			TEST_ASSERT_EQUAL_STRING(TEXT("Suite untouched"), SoloEntry->Suites[0], TEXT("USoloSuite"));
			TEST_ASSERT_EQUAL_STRING(TEXT("TagFilter untouched"), SoloEntry->TagFilter, TEXT("[Smoke]"));
		});

		// A scoped parent run on its own must not inherit the wider scope it would get alongside the companion's other claimant.
		It(TEXT("keeps a scoped parent's narrow scope when it is the only parent in the run"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("ScopedParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UMTFSmoke_Suite") }, TEXT("[Smoke]")));
			AddParent(Configs, TEXT("WideParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("ScopedParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_ASSERT_EQUAL_STRING(TEXT("Only the requested parent claims"), OwnerOf(OwnerByCompanion, TEXT("SharedTests")), TEXT("ScopedParent"));

			const FModularTestConfigEntry* ScopedEntry = FindEntry(Configs, TEXT("ScopedParent"), TEXT("SharedTests"));

			TEST_REQUIRE_TRUE(TEXT("Entry survives"), ScopedEntry != nullptr);
			TEST_ASSERT_EQUAL_INT(TEXT("Suite allow-list still scoped"), ScopedEntry->Suites.Num(), 1);
			TEST_ASSERT_EQUAL_STRING(TEXT("Suite still scoped"), ScopedEntry->Suites[0], TEXT("UMTFSmoke_Suite"));
			TEST_ASSERT_EQUAL_STRING(TEXT("TagFilter still scoped"), ScopedEntry->TagFilter, TEXT("[Smoke]"));
		});

		// Keying ownership on the ref instead of the resolved plugin would make each spelling its own claim, and both would register.
		It(TEXT("treats two spellings of one companion as a single claim"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("AliasParentA"), MakeEntry(TEXT("SharedTests"), { TEXT("UNarrowSuite") }, TEXT("")));
			AddParent(Configs, TEXT("AliasParentB"), MakeEntry(TEXT("/Alt/SharedTests"), {}, TEXT("")));

			TMap<FModularTestUnresolvedPluginRef, FString> LoadedNames;
			LoadedNames.Add(FModularTestUnresolvedPluginRef(TEXT("SharedTests")), TEXT("SharedTests"));
			LoadedNames.Add(FModularTestUnresolvedPluginRef(TEXT("/Alt/SharedTests")), TEXT("SharedTests"));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("AliasParentA"), TEXT("AliasParentB") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, LoadedNames, OwnerByCompanion);

			TEST_REQUIRE_EQUAL_INT(TEXT("Both spellings collapse to one owned companion"), OwnerByCompanion.Num(), 1);
			TEST_ASSERT_EQUAL_STRING(TEXT("Unconstrained claimant owns it"), OwnerOf(OwnerByCompanion, TEXT("SharedTests")), TEXT("AliasParentB"));

			TArray<FString> DiscoveryParents;
			const TMultiMap<FString, FString> DiscoveryPairs = FModularTestRunner::BuildDiscoveryPairs(Configs, LoadedNames, OwnerByCompanion, DiscoveryParents);

			TEST_ASSERT_EQUAL_INT(TEXT("One spelling discovers it, the other is gated out"), DiscoveryPairs.Num(), 1);
		});

		// The dependency pass runs after the main pass has already registered; re-electing there would register the companion twice.
		It(TEXT("widens the pinned owner instead of electing a later, wider claimant"), [this, SharedCompanion]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("MainParent"), MakeEntry(TEXT("SharedTests"), { TEXT("USuiteX") }, TEXT("[Smoke]")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> MainPassParents = { TEXT("MainParent") };
			const TArray<FString> DepPassParents = { TEXT("DepParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, MainPassParents, MakeLoadedNames(Configs), OwnerByCompanion);

			AddParent(Configs, TEXT("DepParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));

			FModularTestRunner::MergeSharedCompanionClaims(Configs, DepPassParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_ASSERT_EQUAL_STRING(TEXT("Owner stays pinned to the first pass"), OwnerOf(OwnerByCompanion, *SharedCompanion), TEXT("MainParent"));

			const FModularTestConfigEntry* OwnerEntry = FindEntry(Configs, TEXT("MainParent"), TEXT("SharedTests"));

			TEST_REQUIRE_TRUE(TEXT("Owner entry survives"), OwnerEntry != nullptr);
			TEST_ASSERT_TRUE(TEXT("Dep's wider suite scope folded into the pinned owner"), OwnerEntry->Suites.IsEmpty());
			TEST_ASSERT_TRUE(TEXT("Dep's wider tag scope folded into the pinned owner"), OwnerEntry->TagFilter.IsEmpty());
		});
	});

	Describe(TEXT("Shared companion claim retention"), [this]()
	{
		auto MakeOrderingConfigs = []()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("ClaimerPlugin"), MakeEntry(TEXT("ClaimedPlugin"), {}, TEXT("")));
			AddParent(Configs, TEXT("ClaimedPlugin"), MakeEntry(TEXT("ClaimedPlugin"), {}, TEXT("")));
			AddParent(Configs, TEXT("ThirdPlugin"), MakeEntry(TEXT("ThirdTests"), {}, TEXT("")));

			return Configs;
		};

		auto MakeOrderingNameCache = []()
		{
			FModularTestResolvedNameCache NameCache;
			NameCache.AddResolvedName(FModularTestUnresolvedPluginRef(TEXT("ClaimedPlugin")), TEXT("ClaimedPlugin"));
			NameCache.AddResolvedName(FModularTestUnresolvedPluginRef(TEXT("ThirdTests")), TEXT("ThirdTests"));

			return NameCache;
		};

		const TArray<FString> RequestedOrder = { TEXT("ClaimerPlugin"), TEXT("ClaimedPlugin"), TEXT("ThirdPlugin") };

		It(TEXT("elects the self-claiming plugin as owner and leaves the losing claimant's entry in place"), [this, MakeOrderingConfigs, RequestedOrder]()
		{
			TMap<FString, FModularTestConfig> Configs = MakeOrderingConfigs();
			FModularTestCompanionOwners OwnerByCompanion;

			FModularTestRunner::MergeSharedCompanionClaims(Configs, RequestedOrder, MakeLoadedNames(Configs), OwnerByCompanion);

			const FString ClaimedRef(TEXT("ClaimedPlugin"));

			TEST_ASSERT_EQUAL_STRING(TEXT("Exactly one parent discovers the claimed plugin"), OwnerOf(OwnerByCompanion, *ClaimedRef), TEXT("ClaimedPlugin"));
			TEST_ASSERT_TRUE(TEXT("The gated-out claimant keeps its entry so the sort edge survives"), FindEntry(Configs, TEXT("ClaimerPlugin"), TEXT("ClaimedPlugin")) != nullptr);
		});

		// Stripping the losing claimant's entry would delete the claimer -> claimed edge the post-order sort walks.
		It(TEXT("retains the losing claimant's entry so the claimed plugin keeps its lower sort priority"), [this, MakeOrderingConfigs, MakeOrderingNameCache, RequestedOrder]()
		{
			TMap<FString, FModularTestConfig> Configs = MakeOrderingConfigs();
			FModularTestCompanionOwners OwnerByCompanion;

			FModularTestRunner::MergeSharedCompanionClaims(Configs, RequestedOrder, MakeLoadedNames(Configs), OwnerByCompanion);

			const FModularTestResolvedNameCache NameCache = MakeOrderingNameCache();
			TMap<FString, int32> NameToPriority;
			FModularTestRunner::AssignSortPriorities(RequestedOrder, Configs, NameCache, NameToPriority);

			const int32* ClaimedPriority = NameToPriority.Find(TEXT("ClaimedPlugin"));
			const int32* ClaimerPriority = NameToPriority.Find(TEXT("ClaimerPlugin"));
			const int32* ThirdPriority = NameToPriority.Find(TEXT("ThirdPlugin"));

			TEST_REQUIRE_TRUE(TEXT("Claimed plugin got a priority"), ClaimedPriority != nullptr);
			TEST_REQUIRE_TRUE(TEXT("Claimer plugin got a priority"), ClaimerPriority != nullptr);
			TEST_REQUIRE_TRUE(TEXT("Third plugin got a priority"), ThirdPriority != nullptr);

			TEST_ASSERT_LT_INT(TEXT("Claimed plugin runs before the parent that claims it"), *ClaimedPriority, *ClaimerPriority);
			TEST_ASSERT_LT_INT(TEXT("Third plugin runs last"), *ClaimerPriority, *ThirdPriority);
		});
	});

	Describe(TEXT("Shared companion discovery gate"), [this]()
	{
		// Both parents claim only SharedTests, so the losing claimant contributes no discovery pair at all.
		auto MakePureDuplicateConfigs = []()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UNarrowSuite") }, TEXT("")));
			AddParent(Configs, TEXT("ZuluParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));

			return Configs;
		};

		auto MakeLoadedCompanionNames = []()
		{
			TMap<FModularTestUnresolvedPluginRef, FString> LoadedCompanionNames;
			LoadedCompanionNames.Add(FModularTestUnresolvedPluginRef(TEXT("SharedTests")), TEXT("SharedTests"));

			return LoadedCompanionNames;
		};

		const TArray<FString> ClaimingParents = { TEXT("AlphaParent"), TEXT("ZuluParent") };

		It(TEXT("yields one discovery pair for a companion two parents claim"), [this, MakePureDuplicateConfigs, MakeLoadedCompanionNames, ClaimingParents]()
		{
			TMap<FString, FModularTestConfig> Configs = MakePureDuplicateConfigs();
			FModularTestCompanionOwners OwnerByCompanion;

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TArray<FString> DiscoveryParents;
			const TMultiMap<FString, FString> DiscoveryPairs = FModularTestRunner::BuildDiscoveryPairs(Configs, MakeLoadedCompanionNames(), OwnerByCompanion, DiscoveryParents);

			TArray<FString> PairedParents;
			DiscoveryPairs.GenerateKeyArray(PairedParents);

			TEST_ASSERT_EQUAL_INT(TEXT("Companion is discovered exactly once"), DiscoveryPairs.Num(), 1);
			TEST_REQUIRE_EQUAL_INT(TEXT("Exactly one parent discovers it"), PairedParents.Num(), 1);
			TEST_ASSERT_EQUAL_STRING(TEXT("The owner is the discovering parent"), PairedParents[0], TEXT("ZuluParent"));
		});

		// A parent listed once per owned companion instead of once per parent is registered that many times over.
		It(TEXT("lists a parent owning two companions exactly once"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("TwoCompanionParent"), MakeEntry(TEXT("FirstTests"), {}, TEXT("")));
			AddParent(Configs, TEXT("TwoCompanionParent"), MakeEntry(TEXT("SecondTests"), {}, TEXT("")));

			TMap<FModularTestUnresolvedPluginRef, FString> LoadedCompanionNames;
			LoadedCompanionNames.Add(FModularTestUnresolvedPluginRef(TEXT("FirstTests")), TEXT("FirstTests"));
			LoadedCompanionNames.Add(FModularTestUnresolvedPluginRef(TEXT("SecondTests")), TEXT("SecondTests"));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("TwoCompanionParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TArray<FString> DiscoveryParents;
			const TMultiMap<FString, FString> DiscoveryPairs = FModularTestRunner::BuildDiscoveryPairs(Configs, LoadedCompanionNames, OwnerByCompanion, DiscoveryParents);

			TEST_ASSERT_EQUAL_INT(TEXT("Both companions are discovered"), DiscoveryPairs.Num(), 2);
			TEST_ASSERT_EQUAL_INT(TEXT("The parent is listed once, not once per companion"), DiscoveryParents.Num(), 1);
		});

		// A claimant that loses its only companion must still reach the registered-parent records, or unmount frees a companion it needs.
		It(TEXT("shields a shared companion from unmount when a claimant lost every discovery pair"), [this, MakePureDuplicateConfigs, MakeLoadedCompanionNames, ClaimingParents]()
		{
			TMap<FString, FModularTestConfig> Configs = MakePureDuplicateConfigs();
			FModularTestCompanionOwners OwnerByCompanion;

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TArray<FString> PluginNames;
			FModularTestRunner::BuildDiscoveryPairs(Configs, MakeLoadedCompanionNames(), OwnerByCompanion, PluginNames);

			const TArray<FModularTestUnresolvedPluginRef> CallerRefs = { FModularTestUnresolvedPluginRef(TEXT("AlphaParent")), FModularTestUnresolvedPluginRef(TEXT("ZuluParent")) };
			const TArray<FModularTestRegisteredParentRecord> Records = FModularTestRunner::BuildRegisteredParentRecords(PluginNames, CallerRefs, [](const FString&) { return FString(); });

			const TArray<FModularTestUnresolvedPluginRef> ActiveCompanions = { FModularTestUnresolvedPluginRef(TEXT("SharedTests")) };
			const TArray<FModularTestUnresolvedPluginRef> Targets = { FModularTestUnresolvedPluginRef(TEXT("ZuluParent")) };

			const FModularTestUnmountPlan Plan = FModularTestRunner::ComputeUnmountPlan(Targets, Records, Configs, ActiveCompanions,
				[](const FModularTestUnresolvedPluginRef&)
				{
					FModularTestUnmountPluginFacts Facts;
					Facts.bKnown = true;
					Facts.bExplicitlyLoaded = true;

					return Facts;
				});

			TEST_ASSERT_TRUE(TEXT("The gated-out claimant still has a registered-parent record"), Records.ContainsByPredicate([](const FModularTestRegisteredParentRecord& Record) { return Record.ParentName == TEXT("AlphaParent"); }));
			TEST_ASSERT_TRUE(TEXT("Shared companion is not dropped while the other claimant remains"), Plan.DroppableCompanions.IsEmpty());
			TEST_REQUIRE_EQUAL_INT(TEXT("One parent result"), Plan.ParentResults.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("Owner still unmounts"), Plan.ParentResults[0].Outcome == EModularTestUnmountOutcome::Unmounted);
		});

		// A claimant that lost the election never discovered the companion, so blaming it drops it and frees the companion it still holds.
		It(TEXT("blames only the elected owner when a shared companion fails discovery"), [this, MakePureDuplicateConfigs, ClaimingParents]()
		{
			TMap<FString, FModularTestConfig> Configs = MakePureDuplicateConfigs();
			FModularTestCompanionOwners OwnerByCompanion;

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_REQUIRE_EQUAL_STRING(TEXT("ZuluParent won the owner election"), OwnerOf(OwnerByCompanion, TEXT("SharedTests")), TEXT("ZuluParent"));

			const TSet<FString> FailedCompanions = { TEXT("SharedTests") };
			const TSet<FString> Blamed = FModularTestRunner::CollectParentsBlamedForFailedCompanions(Configs, FailedCompanions, OwnerByCompanion, ResolveRefAsName);

			TEST_ASSERT_TRUE(TEXT("The owner is blamed for the companion it discovered"), Blamed.Contains(TEXT("ZuluParent")));
			TEST_ASSERT_FALSE(TEXT("The gated-out claimant is not blamed"), Blamed.Contains(TEXT("AlphaParent")));
		});

		// Blame follows the companion a parent owns, not every companion it names, or one clean companion costs it the others it claims.
		It(TEXT("does not blame a parent for a failed companion another parent owns"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("OwnTests"), {}, TEXT("")));
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UNarrowSuite") }, TEXT("")));
			AddParent(Configs, TEXT("ZuluParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> BothParents = { TEXT("AlphaParent"), TEXT("ZuluParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, BothParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_REQUIRE_EQUAL_STRING(TEXT("AlphaParent owns its own companion"), OwnerOf(OwnerByCompanion, TEXT("OwnTests")), TEXT("AlphaParent"));
			TEST_REQUIRE_EQUAL_STRING(TEXT("ZuluParent owns the shared companion"), OwnerOf(OwnerByCompanion, TEXT("SharedTests")), TEXT("ZuluParent"));

			const TSet<FString> FailedCompanions = { TEXT("SharedTests") };
			const TSet<FString> Blamed = FModularTestRunner::CollectParentsBlamedForFailedCompanions(Configs, FailedCompanions, OwnerByCompanion, ResolveRefAsName);

			TEST_ASSERT_FALSE(TEXT("A parent owning a healthy companion escapes blame for one it only claims"), Blamed.Contains(TEXT("AlphaParent")));
			TEST_ASSERT_TRUE(TEXT("The failed companion's owner is still blamed"), Blamed.Contains(TEXT("ZuluParent")));
		});

		It(TEXT("blames nobody when no companion failed discovery"), [this, MakePureDuplicateConfigs, ClaimingParents]()
		{
			TMap<FString, FModularTestConfig> Configs = MakePureDuplicateConfigs();
			FModularTestCompanionOwners OwnerByCompanion;

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			const TSet<FString> Blamed = FModularTestRunner::CollectParentsBlamedForFailedCompanions(Configs, TSet<FString>(), OwnerByCompanion, ResolveRefAsName);

			TEST_ASSERT_EQUAL_INT(TEXT("No parent is blamed"), Blamed.Num(), 0);
		});
	});

	Describe(TEXT("Shared companion failure fan-out"), [this]()
	{
		auto MakeSharedClaimConfigs = []()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UNarrowSuite") }, TEXT("")));
			AddParent(Configs, TEXT("ZuluParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));

			return Configs;
		};

		const TArray<FString> SharedClaimants = { TEXT("AlphaParent"), TEXT("ZuluParent") };

		auto FoldSharedClaim = [MakeSharedClaimConfigs, SharedClaimants]()
		{
			TMap<FString, FModularTestConfig> Configs = MakeSharedClaimConfigs();
			FModularTestCompanionOwners OwnerByCompanion;

			FModularTestRunner::MergeSharedCompanionClaims(Configs, SharedClaimants, MakeLoadedNames(Configs), OwnerByCompanion);

			return FModularTestRunner::BuildFoldedClaimantsByCompanion(OwnerByCompanion);
		};

		// A claimant that lost the election stamps none of its own tests, so the fan-out is the only thing that can mark it failed.
		It(TEXT("marks the folded claimant failed when its companion fails"), [this, FoldSharedClaim]()
		{
			const TMap<FString, TSet<FString>> FoldedClaimantsByCompanion = FoldSharedClaim();

			TEST_REQUIRE_TRUE(TEXT("AlphaParent is folded under SharedTests"), IsClaimantFolded(FoldedClaimantsByCompanion, TEXT("SharedTests"), TEXT("AlphaParent")));

			TSet<FString> FailedPlugins;
			FModularTestExecutor::RecordFailedPlugin(TEXT("ZuluParent"), TEXT("SharedTests"), FoldedClaimantsByCompanion, FailedPlugins);

			TEST_ASSERT_TRUE(TEXT("The owner is recorded"), FailedPlugins.Contains(TEXT("ZuluParent")));
			TEST_ASSERT_TRUE(TEXT("The folded claimant is recorded"), FailedPlugins.Contains(TEXT("AlphaParent")));
		});

		// Keying on the owner would union its companions' claimants, so a private companion's failure would skip an unrelated claimant.
		It(TEXT("does not mark a claimant when a different companion of the same owner fails"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UNarrowSuite") }, TEXT("")));
			AddParent(Configs, TEXT("ZuluParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));
			AddParent(Configs, TEXT("ZuluParent"), MakeEntry(TEXT("PrivateTests"), {}, TEXT("")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("AlphaParent"), TEXT("ZuluParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_REQUIRE_EQUAL_STRING(TEXT("ZuluParent owns the shared companion"), OwnerOf(OwnerByCompanion, TEXT("SharedTests")), TEXT("ZuluParent"));
			TEST_REQUIRE_EQUAL_STRING(TEXT("ZuluParent also owns the private companion"), OwnerOf(OwnerByCompanion, TEXT("PrivateTests")), TEXT("ZuluParent"));

			const TMap<FString, TSet<FString>> FoldedClaimantsByCompanion = FModularTestRunner::BuildFoldedClaimantsByCompanion(OwnerByCompanion);

			TEST_REQUIRE_TRUE(TEXT("AlphaParent is folded under SharedTests"), IsClaimantFolded(FoldedClaimantsByCompanion, TEXT("SharedTests"), TEXT("AlphaParent")));

			TSet<FString> FailedPlugins;
			FModularTestExecutor::RecordFailedPlugin(TEXT("ZuluParent"), TEXT("PrivateTests"), FoldedClaimantsByCompanion, FailedPlugins);

			TEST_ASSERT_TRUE(TEXT("The owner is recorded"), FailedPlugins.Contains(TEXT("ZuluParent")));
			TEST_ASSERT_FALSE(TEXT("The other companion's claimant escapes"), FailedPlugins.Contains(TEXT("AlphaParent")));
		});

		// One level is correct, not a gap: a claimant's own companions did not fail, so its claimants keep running.
		It(TEXT("does not cascade through a claimant to the companions that claimant owns"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UNarrowSuite") }, TEXT("")));
			AddParent(Configs, TEXT("ZuluParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("OtherTests"), {}, TEXT("")));
			AddParent(Configs, TEXT("BravoParent"), MakeEntry(TEXT("OtherTests"), { TEXT("UOtherSuite") }, TEXT("")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("AlphaParent"), TEXT("BravoParent"), TEXT("ZuluParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			const TMap<FString, TSet<FString>> FoldedClaimantsByCompanion = FModularTestRunner::BuildFoldedClaimantsByCompanion(OwnerByCompanion);

			TEST_REQUIRE_TRUE(TEXT("AlphaParent is folded under SharedTests"), IsClaimantFolded(FoldedClaimantsByCompanion, TEXT("SharedTests"), TEXT("AlphaParent")));
			TEST_REQUIRE_TRUE(TEXT("BravoParent is folded under OtherTests"), IsClaimantFolded(FoldedClaimantsByCompanion, TEXT("OtherTests"), TEXT("BravoParent")));

			TSet<FString> FailedPlugins;
			FModularTestExecutor::RecordFailedPlugin(TEXT("ZuluParent"), TEXT("SharedTests"), FoldedClaimantsByCompanion, FailedPlugins);

			TEST_ASSERT_TRUE(TEXT("The failed companion's claimant is recorded"), FailedPlugins.Contains(TEXT("AlphaParent")));
			TEST_ASSERT_FALSE(TEXT("A claimant of the untouched companion escapes"), FailedPlugins.Contains(TEXT("BravoParent")));
		});

		It(TEXT("marks every claimant folded into one companion, not just the first"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("AlphaParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UNarrowSuite") }, TEXT("")));
			AddParent(Configs, TEXT("BravoParent"), MakeEntry(TEXT("SharedTests"), { TEXT("UOtherSuite") }, TEXT("")));
			AddParent(Configs, TEXT("ZuluParent"), MakeEntry(TEXT("SharedTests"), {}, TEXT("")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("AlphaParent"), TEXT("BravoParent"), TEXT("ZuluParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_REQUIRE_EQUAL_STRING(TEXT("The unconstrained claimant owns it"), OwnerOf(OwnerByCompanion, TEXT("SharedTests")), TEXT("ZuluParent"));

			TSet<FString> FailedPlugins;
			FModularTestExecutor::RecordFailedPlugin(TEXT("ZuluParent"), TEXT("SharedTests"), FModularTestRunner::BuildFoldedClaimantsByCompanion(OwnerByCompanion), FailedPlugins);

			TEST_ASSERT_EQUAL_INT(TEXT("The owner and both claimants are recorded"), FailedPlugins.Num(), 3);
			TEST_ASSERT_TRUE(TEXT("First claimant recorded"), FailedPlugins.Contains(TEXT("AlphaParent")));
			TEST_ASSERT_TRUE(TEXT("Second claimant recorded"), FailedPlugins.Contains(TEXT("BravoParent")));
		});

		It(TEXT("records only itself for a companion with nothing folded under it"), [this]()
		{
			TMap<FString, FModularTestConfig> Configs;
			AddParent(Configs, TEXT("SoloParent"), MakeEntry(TEXT("SoloTests"), {}, TEXT("")));

			FModularTestCompanionOwners OwnerByCompanion;
			const TArray<FString> ClaimingParents = { TEXT("SoloParent") };

			FModularTestRunner::MergeSharedCompanionClaims(Configs, ClaimingParents, MakeLoadedNames(Configs), OwnerByCompanion);

			TEST_REQUIRE_EQUAL_STRING(TEXT("The sole claimant owns it"), OwnerOf(OwnerByCompanion, TEXT("SoloTests")), TEXT("SoloParent"));

			TSet<FString> FailedPlugins;
			FModularTestExecutor::RecordFailedPlugin(TEXT("SoloParent"), TEXT("SoloTests"), FModularTestRunner::BuildFoldedClaimantsByCompanion(OwnerByCompanion), FailedPlugins);

			TEST_ASSERT_EQUAL_INT(TEXT("Nothing fans out"), FailedPlugins.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("The failing plugin is recorded"), FailedPlugins.Contains(TEXT("SoloParent")));
		});

		// This funnels the suite-teardown and setup-failure paths, so it has to fan out as well as the per-test path.
		It(TEXT("fans a prerequisite suite failure out to the folded claimant"), [this, FoldSharedClaim]()
		{
			const TMap<FString, TSet<FString>> FoldedClaimantsByCompanion = FoldSharedClaim();

			TEST_REQUIRE_TRUE(TEXT("AlphaParent is folded under SharedTests"), IsClaimantFolded(FoldedClaimantsByCompanion, TEXT("SharedTests"), TEXT("AlphaParent")));

			TSet<FString> FailedCompanions;
			TSet<FString> FailedPlugins;
			FModularTestExecutor::RecordPrereqSuiteFailure(TEXT("SharedTests"), TEXT("ZuluParent"), true, FoldedClaimantsByCompanion, FailedCompanions, FailedPlugins);

			TEST_ASSERT_TRUE(TEXT("The companion is recorded"), FailedCompanions.Contains(TEXT("SharedTests")));
			TEST_ASSERT_TRUE(TEXT("The owner is recorded"), FailedPlugins.Contains(TEXT("ZuluParent")));
			TEST_ASSERT_TRUE(TEXT("The folded claimant is recorded"), FailedPlugins.Contains(TEXT("AlphaParent")));
		});

		It(TEXT("records neither the owner nor its claimant when -TestDependencies is off"), [this, FoldSharedClaim]()
		{
			const TMap<FString, TSet<FString>> FoldedClaimantsByCompanion = FoldSharedClaim();

			TEST_REQUIRE_TRUE(TEXT("AlphaParent is folded under SharedTests"), IsClaimantFolded(FoldedClaimantsByCompanion, TEXT("SharedTests"), TEXT("AlphaParent")));

			TSet<FString> FailedCompanions;
			TSet<FString> FailedPlugins;
			FModularTestExecutor::RecordPrereqSuiteFailure(TEXT("SharedTests"), TEXT("ZuluParent"), false, FoldedClaimantsByCompanion, FailedCompanions, FailedPlugins);

			TEST_ASSERT_TRUE(TEXT("The companion gate stays live"), FailedCompanions.Contains(TEXT("SharedTests")));
			TEST_ASSERT_EQUAL_INT(TEXT("No plugin is recorded"), FailedPlugins.Num(), 0);
		});

		// The blamed set is assigned wholesale here, so without its own fan-out a discovery failure gates nothing the owner folded.
		It(TEXT("fans a discovery failure out to the failed companion's claimants"), [this, FoldSharedClaim]()
		{
			const TMap<FString, TSet<FString>> FoldedClaimantsByCompanion = FoldSharedClaim();

			TEST_REQUIRE_TRUE(TEXT("AlphaParent is folded under SharedTests"), IsClaimantFolded(FoldedClaimantsByCompanion, TEXT("SharedTests"), TEXT("AlphaParent")));

			FModularTestExecutor Executor;
			Executor.SetTestDependenciesEnabled(true);
			Executor.SetDiscoveryFailures({ TEXT("SharedTests") }, { TEXT("ZuluParent") }, FoldedClaimantsByCompanion);

			TEST_ASSERT_TRUE(TEXT("The blamed owner is recorded"), Executor.GetFailedPlugins().Contains(TEXT("ZuluParent")));
			TEST_ASSERT_TRUE(TEXT("The folded claimant is recorded from a discovery failure"), Executor.GetFailedPlugins().Contains(TEXT("AlphaParent")));
		});

		It(TEXT("leaves a discovery failure unfanned when test dependencies are off"), [this, FoldSharedClaim]()
		{
			const TMap<FString, TSet<FString>> FoldedClaimantsByCompanion = FoldSharedClaim();

			TEST_REQUIRE_TRUE(TEXT("AlphaParent is folded under SharedTests"), IsClaimantFolded(FoldedClaimantsByCompanion, TEXT("SharedTests"), TEXT("AlphaParent")));

			FModularTestExecutor Executor;
			Executor.SetDiscoveryFailures({ TEXT("SharedTests") }, { TEXT("ZuluParent") }, FoldedClaimantsByCompanion);

			TEST_ASSERT_TRUE(TEXT("The blamed owner is still recorded"), Executor.GetFailedPlugins().Contains(TEXT("ZuluParent")));
			TEST_ASSERT_FALSE(TEXT("The claimant is untouched with the flag off"), Executor.GetFailedPlugins().Contains(TEXT("AlphaParent")));
		});

		// The downward contract -TestDependencies promises: a dependent of a losing claimant must still be gated by its failure.
		It(TEXT("gates a dependent of the folded claimant when the companion fails"), [this, FoldSharedClaim]()
		{
			const TMap<FString, TSet<FString>> FoldedClaimantsByCompanion = FoldSharedClaim();

			TEST_REQUIRE_TRUE(TEXT("AlphaParent is folded under SharedTests"), IsClaimantFolded(FoldedClaimantsByCompanion, TEXT("SharedTests"), TEXT("AlphaParent")));

			TSet<FString> FailedPlugins;
			FModularTestExecutor::RecordFailedPlugin(TEXT("ZuluParent"), TEXT("SharedTests"), FoldedClaimantsByCompanion, FailedPlugins);

			TMap<FString, TSet<FString>> PluginDependencies;
			PluginDependencies.FindOrAdd(TEXT("DependentParent")).Add(TEXT("AlphaParent"));

			FString FailedDep;
			const bool bSkip = FModularTestExecutor::ShouldSkipForFailedPluginDependency(PluginDependencies.Find(TEXT("DependentParent")), FailedPlugins, FailedDep);

			TEST_ASSERT_TRUE(TEXT("The dependent is gated"), bSkip);
			TEST_ASSERT_EQUAL_STRING(TEXT("Gated on the claimant it depends on"), FailedDep, TEXT("AlphaParent"));
		});

		It(TEXT("does not gate a dependent of neither the owner nor the claimant"), [this, FoldSharedClaim]()
		{
			const TMap<FString, TSet<FString>> FoldedClaimantsByCompanion = FoldSharedClaim();

			TSet<FString> FailedPlugins;
			FModularTestExecutor::RecordFailedPlugin(TEXT("ZuluParent"), TEXT("SharedTests"), FoldedClaimantsByCompanion, FailedPlugins);

			TEST_REQUIRE_TRUE(TEXT("The fan-out really marked the claimant"), FailedPlugins.Contains(TEXT("AlphaParent")));

			TMap<FString, TSet<FString>> PluginDependencies;
			PluginDependencies.FindOrAdd(TEXT("DependentParent")).Add(TEXT("UnrelatedParent"));

			FString FailedDep;
			const bool bSkip = FModularTestExecutor::ShouldSkipForFailedPluginDependency(PluginDependencies.Find(TEXT("DependentParent")), FailedPlugins, FailedDep);

			TEST_ASSERT_FALSE(TEXT("The dependent runs"), bSkip);
			TEST_ASSERT_TRUE(TEXT("No dependency is named"), FailedDep.IsEmpty());
		});

		It(TEXT("never gates a plugin with no dependency entry"), [this]()
		{
			const TSet<FString> FailedPlugins = { TEXT("ZuluParent") };

			FString FailedDep;
			const bool bSkip = FModularTestExecutor::ShouldSkipForFailedPluginDependency(nullptr, FailedPlugins, FailedDep);

			TEST_ASSERT_FALSE(TEXT("A plugin with no dependencies runs"), bSkip);
			TEST_ASSERT_TRUE(TEXT("No dependency is named"), FailedDep.IsEmpty());
		});

		It(TEXT("gates on the one declared dependency that failed"), [this]()
		{
			const TSet<FString> Deps = { TEXT("AlphaParent"), TEXT("BravoParent") };
			const TSet<FString> FailedPlugins = { TEXT("BravoParent"), TEXT("UnrelatedParent") };

			FString FailedDep;
			const bool bSkip = FModularTestExecutor::ShouldSkipForFailedPluginDependency(&Deps, FailedPlugins, FailedDep);

			TEST_ASSERT_TRUE(TEXT("The dependent is gated"), bSkip);
			TEST_ASSERT_EQUAL_STRING(TEXT("Names the dependency that failed"), FailedDep, TEXT("BravoParent"));
		});
	});
#endif // WITH_MODULAR_TEST_RUNNER
}
