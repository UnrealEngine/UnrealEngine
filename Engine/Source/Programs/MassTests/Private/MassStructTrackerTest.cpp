// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityElementTypes.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StructUtils/StructTypeBitSet.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT::StructTrackerAvailability
{

/**
 * A standalone tracker instance, used so that the tests don't perturb the global, static trackers hosted by the
 * engine's bitset types. The permissive type validation lets the tests register dynamically created UScriptStruct
 * instances regardless of their inheritance chain.
 */
struct FTestStructTracker : FStructTracker
{
	FTestStructTracker()
		: FStructTracker(FMassFragment::StaticStruct(), [](const UStruct* /*StructType*/) { return true; })
	{
		// keep this throwaway tracker out of the global bitset serialization dictionary
		bIsSerializable = false;
	}

	/**
	 * Plants a quarantined, ownerless primary-map entry keyed by InRecyclingStruct's address and bound to a purged
	 * type (a null weak pointer) quarantined under an unrelated path: the tracker state after a registered type of
	 * that path got garbage-collected and InRecyclingStruct got allocated at its recycled address.
	 * @return the planted stale entry's index.
	 */
	int32 PlantStaleEntryAt(TNotNull<const UStruct*> InRecyclingStruct)
	{
		return PlantQuarantinedEntryAt(InRecyclingStruct, FTopLevelAssetPath(TEXT("/PlantedStale"), TEXT("PlantedStaleType")));
	}

	/**
	 * Like PlantStaleEntryAt, but quarantined under InReincarnation's own path: the state left behind when a type
	 * got destroyed and its reincarnation was allocated at the very same address.
	 */
	int32 PlantDeadIncarnationAt(TNotNull<const UStruct*> InReincarnation)
	{
		return PlantQuarantinedEntryAt(InReincarnation, FTopLevelAssetPath(InReincarnation));
	}

	/**
	 * Like PlantStaleEntryAt, but modelling the aftermath of the destruction happening with the death watch unarmed:
	 * the entry still owns the recycled address, and hit validation is on, as the unwatched quarantine left it.
	 */
	int32 PlantUnwatchedStaleEntryAt(TNotNull<const UStruct*> InRecyclingStruct)
	{
		const int32 Index = PlantStaleEntryAt(InRecyclingStruct);
		IndexOwnerAddresses[Index] = reinterpret_cast<UPTRINT>(static_cast<const UStruct*>(InRecyclingStruct));
		bValidateHits = true;
		return Index;
	}

	/** Like PlantDeadIncarnationAt, with the unwatched aftermath of PlantUnwatchedStaleEntryAt. */
	int32 PlantUnwatchedDeadIncarnationAt(TNotNull<const UStruct*> InReincarnation)
	{
		const int32 Index = PlantDeadIncarnationAt(InReincarnation);
		IndexOwnerAddresses[Index] = reinterpret_cast<UPTRINT>(static_cast<const UStruct*>(InReincarnation));
		bValidateHits = true;
		return Index;
	}

	/**
	 * Plants an AVAILABLE entry whose type is gone (null weak pointer, ownership still held under a fabricated
	 * key): the state a type destroyed with the watch unarmed and never dead-marked leaves behind, which only
	 * MarkStructTypesDeadIf's retirement can make unavailable.
	 * @return the planted lost entry's index.
	 */
	int32 PlantLostEntry()
	{
		static UPTRINT FabricatedKey = 0x7001;
		FabricatedKey += 2;
		const FSetElementId ElementId = StructTypeToIndexSet.Add(FabricatedKey);
		checkf(StructTypesList.Num() == ElementId.AsInteger()
			, TEXT("The planted state is only representative while set element ids double as type indices, the invariant RegisterImplementation asserts."));
		const int32 Index = ElementId.AsInteger();
		StructTypesList.Add(TWeakObjectPtr<const UStruct>());
		IndexOwnerAddresses.Add(FabricatedKey);
#if WITH_STRUCTUTILS_DEBUG
		DebugStructTypeNamesList.Add(FName(TEXT("PlantedLostType")));
#endif // WITH_STRUCTUTILS_DEBUG
		return Index;
	}

	int32 PlantQuarantinedEntryAt(TNotNull<const UStruct*> InStruct, const FTopLevelAssetPath& QuarantinePath)
	{
		const FSetElementId ElementId = StructTypeToIndexSet.Add(reinterpret_cast<UPTRINT>(static_cast<const UStruct*>(InStruct)));
		checkf(StructTypesList.Num() == ElementId.AsInteger()
			, TEXT("The planted state is only representative while set element ids double as type indices, the invariant RegisterImplementation asserts."));
		const int32 Index = ElementId.AsInteger();
		StructTypesList.Add(TWeakObjectPtr<const UStruct>());
		IndexOwnerAddresses.Add(0);
		QuarantinedTypes.Add(QuarantinePath, Index);
		UnavailableTypesMask.AddAtIndex(Index);
		bHasUnavailableTypes = true;
		BumpAvailabilityVersion();
#if WITH_STRUCTUTILS_DEBUG
		DebugStructTypeNamesList.Add(FName(TEXT("PlantedStaleType")));
		DebugPathToIndexMap.Add(QuarantinePath, Index);
#endif // WITH_STRUCTUTILS_DEBUG
		return Index;
	}
};

/**
 * A standalone serializable tracker for bitset serialization round-trip tests. Serializable trackers register
 * with the global bitset serialization dictionary as types get added; the destructor unregisters, so a test-local
 * instance leaves no trace behind. The tests register uniquely named struct types with it, keeping its
 * serialization hashes unique per instance and avoiding dictionary hash collisions.
 */
struct FSerializableTestTracker : FStructTracker
{
	FSerializableTestTracker()
		: FStructTracker(FMassFragment::StaticStruct())
	{
	}
};

/**
 * A tracker for the file-local bitset type below. Uses the base-struct-getter constructor since the instance is
 * created during static initialization, and stays out of the global bitset serialization dictionary.
 */
struct FBitSetTestTracker : FStructTracker
{
	FBitSetTestTracker()
		: FStructTracker([]() { return FMassFragment::StaticStruct(); })
	{
		bIsSerializable = false;
	}
};

/**
 * A file-local bitset type bound to its own, dedicated tracker, so TStructTypeBitSet-level availability utilities
 * can be exercised without perturbing the engine's global trackers. Tests dead-marking types on this tracker are
 * expected to revive them before finishing, leaving the shared tracker with all its types available.
 */
struct FTestAvailabilityBitSetStructTrackerWrapper
{
	using FBaseStructType = FMassFragment;
	static FBitSetTestTracker StructTracker;
};
FBitSetTestTracker FTestAvailabilityBitSetStructTrackerWrapper::StructTracker;
using FTestAvailabilityBitSet = TStructTypeBitSet<FMassFragment, FTestAvailabilityBitSetStructTrackerWrapper>;

/**
 * Fixture hosting a throwaway tracker plus the transient-struct factories the availability tests drive it with.
 *
 * Note on expected log output: the degraded-load test intentionally drives two
 * UE_LOGF(LogStructUtils, Warning, ...) lines from the bitset serialization path. Those are plain warnings, not
 * ensures, so nothing needs absorbing; and this program starts with `-LogCmds="global Fatal, ..."` (see
 * MassTests.cpp), which leaves LogStructUtils at Fatal, so they are suppressed. A scoped verbosity clamp is not
 * an option anyway - LogStructUtils is a DEFINE_LOG_CATEGORY_STATIC local to CoreUObject's StructTypeBitSet.cpp
 * and is not referenceable from here.
 */
struct FStructTrackerAvailabilityFixture
{
	FTestStructTracker Tracker;

	/** These cases exercise destruction-driven quarantine, so they need the opt-in watch armed; arming is one-way and idempotent, and the unarmed paths are covered through the PlantUnwatched* seams. */
	FStructTrackerAvailabilityFixture()
	{
		FStructTracker::EnableTypeDeathWatch();
	}

	~FStructTrackerAvailabilityFixture()
	{
		for (TObjectPtr<UScriptStruct>& RootedStruct : RootedStructs)
		{
			RootedStruct->RemoveFromRoot();
		}
		RootedStructs.Reset();
	}

	/**
	 * Creates a transient UScriptStruct deriving from FMassFragment. By default the struct is rooted until the
	 * fixture goes away; pass bRootedUntilTearDown = false for structs whose genuine, GC-driven destruction is
	 * the point of the test.
	 */
	UScriptStruct* CreateTestStruct(const FName StructName = FName(), const bool bRootedUntilTearDown = true)
	{
		const FName NewStructName = StructName.IsNone()
			? MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("StructTrackerTestType"))
			: StructName;
		UScriptStruct* NewStruct = NewObject<UScriptStruct>(GetTransientPackage(), NewStructName);
		REQUIRE(NewStruct);
		NewStruct->SetSuperStruct(FMassFragment::StaticStruct());
		NewStruct->Bind();
		NewStruct->PrepareCppStructOps();
		NewStruct->StaticLink(/*bRelinkExistingProperties=*/true);
		if (bRootedUntilTearDown)
		{
			NewStruct->AddToRoot();
			RootedStructs.Add(NewStruct);
		}
		return NewStruct;
	}

	/**
	 * Creates a struct rooted for the rest of the process. For types registered with a tracker that outlives the
	 * test: a type in a process-wide tracker that gets destroyed later gets quarantined there for good, since nothing
	 * ever re-registers a test type's path.
	 */
	UScriptStruct* CreatePermanentTestStruct(const FName StructName = FName())
	{
		UScriptStruct* NewStruct = CreateTestStruct(StructName, /*bRootedUntilTearDown=*/false);
		NewStruct->AddToRoot();
		return NewStruct;
	}

	/**
	 * Mimics what module reloading does to a compiled-in type: a brand new UScriptStruct instance gets created
	 * under the struct path of the old, discarded one. Note that the old instance stays alive (the fixture keeps
	 * it rooted) and resolvable - it just gets renamed out of the way to free the path. What this provides is
	 * a different UScriptStruct instance under the original struct path, not the old instance's destruction.
	 */
	UScriptStruct* CreateReincarnatedStruct(UScriptStruct& OldStruct)
	{
		const FName OriginalName = OldStruct.GetFName();
		const FName RetiredName = MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("StructTrackerTestType_Retired"));
		REQUIRE(OldStruct.Rename(*RetiredName.ToString(), /*NewOuter=*/nullptr, REN_NonTransactional | REN_DontCreateRedirectors));
		return CreateTestStruct(OriginalName);
	}

private:
	/** Structs kept alive for the fixture's lifetime; unrooted in the destructor. */
	TArray<TObjectPtr<UScriptStruct>> RootedStructs;
};

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::InitialState", "[Mass][StructTracker]")
{
	// version 0 is reserved as the "never stamped" marker for bitset instances, so a live tracker starts at 1
	INFO("A fresh tracker's availability version");
	CHECK((int32)Tracker.GetAvailabilityVersion() == 1);
	INFO("Types are available by default");
	CHECK(Tracker.IsStructTypeAvailable(0));
	INFO("A fresh tracker reports no unavailable types");
	CHECK_FALSE(Tracker.HasUnavailableTypes());
	INFO("The unavailable-types mask is empty by default");
	CHECK(Tracker.GetUnavailableTypesMask().IsEmpty());

	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	INFO("First registered type's index");
	CHECK(IndexA == 0);
	INFO("Registration alone doesn't bump the availability version");
	CHECK((int32)Tracker.GetAvailabilityVersion() == 1);
	INFO("A registered type is available");
	CHECK(Tracker.IsStructTypeAvailable(IndexA));
	INFO("Registration alone doesn't introduce unavailable types");
	CHECK_FALSE(Tracker.HasUnavailableTypes());
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::DeadMark", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	const int32 IndexB = Tracker.FindOrAddStructTypeIndex(StructB);

	// grabbed before any dead-marking to verify the accessor provides a live view rather than a snapshot
	const FStructTypeBitSet::FConstBitSetContainer& UnavailableMask = Tracker.GetUnavailableTypesMask();

	INFO("Dead-marking a registered type reports its index");
	CHECK(Tracker.MarkStructTypeDead(StructA) == IndexA);
	INFO("The dead-marked type is no longer available");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(IndexA));
	INFO("Other types remain available");
	CHECK(Tracker.IsStructTypeAvailable(IndexB));
	INFO("The unavailable-types mask has the dead type's bit set");
	CHECK(UnavailableMask.Contains(IndexA));
	INFO("The unavailable-types mask doesn't have the other type's bit set");
	CHECK_FALSE(UnavailableMask.Contains(IndexB));
	INFO("Dead-marking bumps the availability version");
	CHECK((int32)Tracker.GetAvailabilityVersion() == 2);
	INFO("Dead-marking doesn't unregister the type");
	CHECK(Tracker.Num() == 2);
	INFO("The dead type's index can still be looked up");
	CHECK(Tracker.FindStructTypeIndex(StructA) == IndexA);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::DeadMarkUnknownType", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();

	INFO("Dead-marking a type that has never been registered is a no-op");
	CHECK(Tracker.MarkStructTypeDead(StructA) == (int32)INDEX_NONE);
	INFO("The availability version remains untouched");
	CHECK((int32)Tracker.GetAvailabilityVersion() == 1);
	INFO("The unavailable-types mask remains empty");
	CHECK(Tracker.GetUnavailableTypesMask().IsEmpty());
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::DoubleDeadMark", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);

	INFO("The first dead-mark quarantines the type's index");
	CHECK(Tracker.MarkStructTypeDead(StructA) == IndexA);
	const uint32 VersionAfterFirstMark = Tracker.GetAvailabilityVersion();

	INFO("The second dead-mark still reports the quarantined index");
	CHECK(Tracker.MarkStructTypeDead(StructA) == IndexA);
	INFO("The second dead-mark doesn't bump the availability version");
	CHECK((int32)Tracker.GetAvailabilityVersion() == (int32)VersionAfterFirstMark);
	INFO("The type remains unavailable");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(IndexA));
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::RevivalAtSameIndex", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	const int32 IndexB = Tracker.FindOrAddStructTypeIndex(StructB);

	Tracker.MarkStructTypeDead(StructA);
	const uint32 VersionWhileDead = Tracker.GetAvailabilityVersion();

	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	INFO("The reincarnated struct is a different object");
	CHECK(ReincarnatedStructA != StructA);

	const int32 RevivedIndex = Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA);
	INFO("Registering a different pointer with the same struct path revives the original index");
	CHECK(RevivedIndex == IndexA);
	INFO("The revived index is available again");
	CHECK(Tracker.IsStructTypeAvailable(IndexA));
	INFO("The unavailable-types mask no longer has the revived bit set");
	CHECK_FALSE(Tracker.GetUnavailableTypesMask().Contains(IndexA));
	INFO("Revival bumps the availability version");
	CHECK((int32)Tracker.GetAvailabilityVersion() == (int32)(VersionWhileDead + 1));
	INFO("Revival doesn't create a new registration");
	CHECK(Tracker.Num() == 2);
	INFO("The revived index resolves to the new struct instance");
	CHECK(Tracker.GetStructType(RevivedIndex) == (const UStruct*)ReincarnatedStructA);
	INFO("Other types are unaffected");
	CHECK(Tracker.IsStructTypeAvailable(IndexB));

	// repeated lookups need to keep resolving to the revived index, both via the mutating and the const path
	INFO("Repeated FindOrAddStructTypeIndex resolves to the revived index");
	CHECK(Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA) == IndexA);
	INFO("FindStructTypeIndex resolves to the revived index");
	CHECK(Tracker.FindStructTypeIndex(ReincarnatedStructA) == IndexA);
	INFO("Lookups didn't create additional registrations");
	CHECK(Tracker.Num() == 2);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::StaleDeadMarkAfterRevival", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	Tracker.MarkStructTypeDead(StructA);

	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	INFO("The reincarnated type revives at the original index");
	CHECK(Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA) == IndexA);
	const uint32 VersionAfterRevival = Tracker.GetAvailabilityVersion();

	// The old instance is still alive under its retired name, but the index is owned by the revived instance now.
	// The retired address fails the ownership compare and has no alias, so dead-marking with it must be a no-op
	// rather than re-quarantining the index.
	INFO("Dead-marking with the stale pointer is a no-op");
	CHECK(Tracker.MarkStructTypeDead(StructA) == (int32)INDEX_NONE);
	INFO("The revived index stays available");
	CHECK(Tracker.IsStructTypeAvailable(IndexA));
	INFO("No unavailable types got introduced");
	CHECK_FALSE(Tracker.HasUnavailableTypes());
	INFO("The availability version doesn't bump");
	CHECK((int32)Tracker.GetAvailabilityVersion() == (int32)VersionAfterRevival);
	INFO("The revived type still resolves to the index");
	CHECK(Tracker.FindStructTypeIndex(ReincarnatedStructA) == IndexA);
	INFO("The stale pointer no longer resolves at all");
	CHECK(Tracker.FindStructTypeIndex(StructA) == (int32)INDEX_NONE);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::DifferentPathGetsNewIndex", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	Tracker.MarkStructTypeDead(StructA);

	// a genuinely new type must not be assigned the quarantined index
	UScriptStruct* StructC = CreateTestStruct();
	const int32 IndexC = Tracker.FindOrAddStructTypeIndex(StructC);
	INFO("A new type doesn't get assigned the quarantined index");
	CHECK(IndexC != IndexA);
	INFO("The new type is available");
	CHECK(Tracker.IsStructTypeAvailable(IndexC));
	INFO("The quarantined index remains unavailable");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(IndexA));

	// the quarantine entry survived the unrelated registration and still revives the original index
	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	INFO("The quarantined index still revives after an unrelated registration");
	CHECK(Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA) == IndexA);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::ReviveThenDeadMarkCycles", "[Mass][StructTracker]")
{
	UScriptStruct* CurrentStruct = CreateTestStruct();
	const int32 OriginalIndex = Tracker.FindOrAddStructTypeIndex(CurrentStruct);
	uint32 PreviousVersion = Tracker.GetAvailabilityVersion();

	constexpr int32 NumCycles = 3;
	for (int32 CycleIndex = 0; CycleIndex < NumCycles; ++CycleIndex)
	{
		INFO("Cycle index " << CycleIndex);

		{
			INFO("Dead-marking reports the original index");
			CHECK(Tracker.MarkStructTypeDead(CurrentStruct) == OriginalIndex);
		}
		{
			INFO("The type is unavailable while dead");
			CHECK_FALSE(Tracker.IsStructTypeAvailable(OriginalIndex));
		}
		{
			INFO("Dead-marking bumps the availability version");
			CHECK((int32)Tracker.GetAvailabilityVersion() == (int32)(PreviousVersion + 1));
		}
		PreviousVersion = Tracker.GetAvailabilityVersion();

		CurrentStruct = CreateReincarnatedStruct(*CurrentStruct);
		{
			INFO("Reviving resolves to the original index");
			CHECK(Tracker.FindOrAddStructTypeIndex(CurrentStruct) == OriginalIndex);
		}
		{
			INFO("The type is available again after revival");
			CHECK(Tracker.IsStructTypeAvailable(OriginalIndex));
		}
		{
			INFO("Revival bumps the availability version");
			CHECK((int32)Tracker.GetAvailabilityVersion() == (int32)(PreviousVersion + 1));
		}
		{
			INFO("The index resolves to the latest struct instance");
			CHECK(Tracker.GetStructType(OriginalIndex) == (const UStruct*)CurrentStruct);
		}
		{
			INFO("The availability version never equals the reserved 0 value");
			CHECK(Tracker.GetAvailabilityVersion() != 0);
		}
		PreviousVersion = Tracker.GetAvailabilityVersion();
	}

	INFO("Cycling doesn't create additional registrations");
	CHECK(Tracker.Num() == 1);

	// a type registered after all the cycles gets a fresh index
	UScriptStruct* StructB = CreateTestStruct();
	INFO("A type registered after the cycles gets a fresh index");
	CHECK(Tracker.FindOrAddStructTypeIndex(StructB) == 1);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::UnavailableFlagRecomputation", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	Tracker.FindOrAddStructTypeIndex(StructA);
	Tracker.FindOrAddStructTypeIndex(StructB);
	INFO("No unavailable types before any dead-marking");
	CHECK_FALSE(Tracker.HasUnavailableTypes());

	Tracker.MarkStructTypeDead(StructA);
	Tracker.MarkStructTypeDead(StructB);
	INFO("The flag is set while two types are dead");
	CHECK(Tracker.HasUnavailableTypes());

	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA);
	INFO("Reviving one of two dead types leaves the flag set");
	CHECK(Tracker.HasUnavailableTypes());

	UScriptStruct* ReincarnatedStructB = CreateReincarnatedStruct(*StructB);
	Tracker.FindOrAddStructTypeIndex(ReincarnatedStructB);
	INFO("Reviving the last dead type drops the flag");
	CHECK_FALSE(Tracker.HasUnavailableTypes());
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::BitSetUnavailableTypesMasking", "[Mass][StructTracker]")
{
	FBitSetTestTracker& BitSetTracker = FTestAvailabilityBitSetStructTrackerWrapper::StructTracker;

	// the file-local tracker outlives the test, so its types have to as well
	UScriptStruct* StructA = CreatePermanentTestStruct();
	UScriptStruct* StructB = CreatePermanentTestStruct();

	FTestAvailabilityBitSet BitSet;
	BitSet.Add(StructA);
	BitSet.Add(StructB);
	INFO("The bitset has no unavailable bits while all its types are live");
	CHECK_FALSE(BitSet.HasAnyUnavailableTypes());

	BitSetTracker.MarkStructTypeDead(StructA);
	INFO("The bitset reports unavailable bits once one of its types gets dead-marked");
	CHECK(BitSet.HasAnyUnavailableTypes());

	BitSet.RemoveUnavailableTypes();
	INFO("Masking removes the unavailable bits");
	CHECK_FALSE(BitSet.HasAnyUnavailableTypes());
	INFO("The dead type's bit is gone after the masking");
	CHECK_FALSE(BitSet.Contains(StructA));
	INFO("The live type's bit survives the masking");
	CHECK(BitSet.Contains(StructB));

	// leave the file-local shared tracker with all its types available for any subsequent test using it
	const FName OriginalName = StructA->GetFName();
	const FName RetiredName = MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("StructTrackerTestType_Retired"));
	REQUIRE(StructA->Rename(*RetiredName.ToString(), /*NewOuter=*/nullptr, REN_NonTransactional | REN_DontCreateRedirectors));
	UScriptStruct* ReincarnatedStructA = CreatePermanentTestStruct(OriginalName);
	BitSetTracker.FindOrAddStructTypeIndex(ReincarnatedStructA);
	INFO("The file-local tracker leaves the test with all types available");
	CHECK_FALSE(BitSetTracker.HasUnavailableTypes());
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::GenuineDestructionAndRevival"
	, "[Mass][StructTracker]")
{
	const FName StructPathName = MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("StructTrackerTestType"));
	UScriptStruct* DoomedStruct = CreateTestStruct(StructPathName, /*bRootedUntilTearDown=*/false);
	const int32 Index = Tracker.FindOrAddStructTypeIndex(DoomedStruct);
	INFO("Dead-marking quarantines the doomed type's index");
	CHECK(Tracker.MarkStructTypeDead(DoomedStruct) == Index);

	// Drop the only strong reference and let a synchronous GC destroy the struct for real: that is the state a
	// module unload leaves behind, and the state the availability quarantine describes.
	DoomedStruct = nullptr;
	CollectGarbage(RF_NoFlags);

	INFO("The tracker's weak entry goes null once the struct is destroyed");
	CHECK(Tracker.GetStructType(Index) == nullptr);
	INFO("The index remains quarantined after the destruction");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(Index));

	UScriptStruct* ReplacementStruct = CreateTestStruct(StructPathName);
	INFO("A fresh struct under the destroyed type's path revives the original index");
	CHECK(Tracker.FindOrAddStructTypeIndex(ReplacementStruct) == Index);
	INFO("The revived index is available again");
	CHECK(Tracker.IsStructTypeAvailable(Index));
	INFO("The revived index resolves to the replacement instance");
	CHECK(Tracker.GetStructType(Index) == (const UStruct*)ReplacementStruct);
	INFO("No unavailable types remain after the revival");
	CHECK_FALSE(Tracker.HasUnavailableTypes());
}

#if WITH_STRUCTUTILS_DEBUG
TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::VersionWraparoundSkipsReservedZero"
	, "[Mass][StructTracker][Debug]")
{
	UScriptStruct* StructA = CreateTestStruct();
	Tracker.FindOrAddStructTypeIndex(StructA);

	Tracker.DebugSetAvailabilityVersion(MAX_uint32);
	INFO("The debug seam takes effect");
	CHECK((int32)Tracker.GetAvailabilityVersion() == (int32)MAX_uint32);

	// the next availability change wraps the counter; the reserved 0 value has to be skipped, keeping the
	// "never stamped" marker unambiguous by construction
	Tracker.MarkStructTypeDead(StructA);
	INFO("Bumping past MAX_uint32 skips the reserved 0 value");
	CHECK((int32)Tracker.GetAvailabilityVersion() == 1);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::DebugResetClearsAllState", "[Mass][StructTracker][Debug]")
{
	// build up full tracker state: registrations, a dead-mark and a revival (so both the quarantine and the alias
	// bookkeeping saw traffic), plus a type left dead-marked, with the availability version bumped along the way
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	const int32 IndexB = Tracker.FindOrAddStructTypeIndex(StructB);
	Tracker.MarkStructTypeDead(StructA);
	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	{
		INFO("The reincarnated type revives at the original index");
		CHECK(Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA) == IndexA);
	}
	Tracker.MarkStructTypeDead(StructB);
	{
		INFO("The tracker has unavailable types before the reset");
		CHECK(Tracker.HasUnavailableTypes());
	}
	const uint32 VersionBeforeReset = Tracker.GetAvailabilityVersion();

	Tracker.DebugResetStructTypeMappingInfo();

	INFO("The reset drops all registrations");
	CHECK(Tracker.Num() == 0);
	INFO("The unavailable-types mask is empty after the reset");
	CHECK(Tracker.GetUnavailableTypesMask().IsEmpty());
	INFO("No unavailable types remain after the reset");
	CHECK_FALSE(Tracker.HasUnavailableTypes());
	INFO("Old indices no longer resolve to types");
	CHECK(Tracker.GetStructType(IndexA) == nullptr);
	INFO("Previously registered pointers no longer resolve");
	CHECK(Tracker.FindStructTypeIndex(ReincarnatedStructA) == (int32)INDEX_NONE);
	// the reset bumps the availability version rather than rewinding it, so bitset instances stamped before the
	// reset read as stale (and get re-reconciled) rather than passing for fresh
	INFO("The reset bumps the availability version");
	CHECK((int32)Tracker.GetAvailabilityVersion() == (int32)(VersionBeforeReset + 1));

	// QuarantinedTypes got cleared too: a fresh instance under StructB's previously quarantined path registers
	// with a fresh index rather than reviving the pre-reset one, showing the tracker works from scratch
	UScriptStruct* ReincarnatedStructB = CreateReincarnatedStruct(*StructB);
	const int32 NewIndexB = Tracker.FindOrAddStructTypeIndex(ReincarnatedStructB);
	INFO("A type under a previously quarantined path gets the first fresh index after the reset");
	CHECK(NewIndexB == 0);
	INFO("The previously quarantined index doesn't revive across the reset");
	CHECK(NewIndexB != IndexB);
	INFO("The type registered after the reset is available");
	CHECK(Tracker.IsStructTypeAvailable(NewIndexB));
	INFO("The type registered after the reset resolves");
	CHECK(Tracker.FindStructTypeIndex(ReincarnatedStructB) == NewIndexB);
	INFO("Registration after the reset doesn't bump the availability version");
	CHECK((int32)Tracker.GetAvailabilityVersion() == (int32)(VersionBeforeReset + 1));
	INFO("The registration count restarts");
	CHECK(Tracker.Num() == 1);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::SerializationAcrossDebugReset"
	, "[Mass][StructTracker][Debug]")
{
	FSerializableTestTracker SerializableTracker;

	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	const int32 SavedIndexA = SerializableTracker.FindOrAddStructTypeIndex(StructA);
	SerializableTracker.FindOrAddStructTypeIndex(StructB);

	FStructTypeBitSet::FBitSetContainer SavedBits;
	SavedBits.AddAtIndex(SavedIndexA);

	TArray<uint8> Buffer;
	FMemoryWriter Writer(Buffer);
	SerializableTracker.Serialize(Writer, SavedBits);

	// the reset drops the tracker's pre-reset keys from the bitset serialization dictionary along with the rest
	// of the mapping state
	SerializableTracker.DebugResetStructTypeMappingInfo();

	// Re-register in permuted order. This is load-bearing twice over: it gives StructA a different index than the
	// saved one, AND it makes the rebuilt hash chain differ from the pre-reset chain - re-registering in the same
	// order would recreate the identical dictionary keys, letting the load below take the same-tracker fast path
	// even with a correctly cleaned dictionary, making the test blind to the very regression it exists to catch.
	SerializableTracker.FindOrAddStructTypeIndex(StructB);
	const int32 NewIndexA = SerializableTracker.FindOrAddStructTypeIndex(StructA);
	INFO("The rebuilt index layout differs from the saved one");
	CHECK(NewIndexA != SavedIndexA);

	// Loading pre-reset data misses the dictionary (the reset dropped the keys), so the mapping path resolves the
	// types by struct path and StructA's bit lands on its rebuilt index. Were the reset to leave the pre-reset key
	// behind, the load would take the same-tracker fast path instead (a raw bit copy), leaving the bit at its
	// saved position and failing the two asserts below.
	FStructTypeBitSet::FBitSetContainer LoadedBits;
	FMemoryReader Reader(Buffer);
	SerializableTracker.Serialize(Reader, LoadedBits);

	INFO("The serialized bit lands on the type's rebuilt index");
	CHECK(LoadedBits.Contains(NewIndexA));
	INFO("The serialized bit doesn't stay at its saved position");
	CHECK_FALSE(LoadedBits.Contains(SavedIndexA));
	INFO("Exactly the saved bit survives the round trip");
	CHECK(LoadedBits.CountStoredTypes() == 1);
	INFO("The load didn't create additional registrations");
	CHECK(SerializableTracker.Num() == 2);
	INFO("The rebuilt index resolves to the original type instance");
	CHECK(SerializableTracker.GetStructType(NewIndexA) == (const UStruct*)StructA);
}
#endif // WITH_STRUCTUTILS_DEBUG

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::SerializationRoundTripRevival", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();

	int32 SavedIndexA = INDEX_NONE;
	TArray<uint8> Buffer;
	{
		// a scoped tracker: destroying it unregisters it from the global bitset serialization dictionary, forcing
		// the load below through the path-based bit-mapping path rather than the same-tracker fast path
		FSerializableTestTracker SavingTracker;
		SavedIndexA = SavingTracker.FindOrAddStructTypeIndex(StructA);
		SavingTracker.FindOrAddStructTypeIndex(StructB);

		FStructTypeBitSet::FBitSetContainer SavedBits;
		SavedBits.AddAtIndex(SavedIndexA);

		FMemoryWriter Writer(Buffer);
		SavingTracker.Serialize(Writer, SavedBits);
	}

	// The loading tracker registers the types in reverse order, giving it both a different index layout and a
	// different serialization hash chain than the saved data (a matching chain would let the load take the
	// dictionary fast path with a raw bit copy, bypassing the mapping being tested here).
	FSerializableTestTracker LoadingTracker;
	const int32 LoadingIndexB = LoadingTracker.FindOrAddStructTypeIndex(StructB);
	const int32 LoadingIndexA = LoadingTracker.FindOrAddStructTypeIndex(StructA);
	INFO("The loading tracker's index layout differs from the saved one");
	CHECK(LoadingIndexA != SavedIndexA);

	// dead-mark and reincarnate StructA in the loading tracker, so the loaded bit has to resolve through the
	// path-based lookup AND the revival/alias machinery to land on the index now owned by the revived instance
	INFO("Dead-marking quarantines the type in the loading tracker");
	CHECK(LoadingTracker.MarkStructTypeDead(StructA) == LoadingIndexA);
	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	INFO("The reincarnated type revives at its original index in the loading tracker");
	CHECK(LoadingTracker.FindOrAddStructTypeIndex(ReincarnatedStructA) == LoadingIndexA);

	FStructTypeBitSet::FBitSetContainer LoadedBits;
	FMemoryReader Reader(Buffer);
	LoadingTracker.Serialize(Reader, LoadedBits);

	// the mapping resolves each saved struct path via FindObject: StructA's path now names the reincarnated
	// instance, whose index lookup routes through the alias map to the revived index
	INFO("The serialized bit lands on the revived type's index");
	CHECK(LoadedBits.Contains(LoadingIndexA));
	INFO("The serialized bit got translated out of its saved position");
	CHECK_FALSE(LoadedBits.Contains(SavedIndexA));
	INFO("The type whose bit was never saved stays clear");
	CHECK_FALSE(LoadedBits.Contains(LoadingIndexB));
	INFO("Exactly the saved bit survives the round trip");
	CHECK(LoadedBits.CountStoredTypes() == 1);
	INFO("The revived index resolves to the reincarnated instance");
	CHECK(LoadingTracker.GetStructType(LoadingIndexA) == (const UStruct*)ReincarnatedStructA);
	INFO("The load didn't create additional registrations");
	CHECK(LoadingTracker.Num() == 2);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::SerializationDegradedLoad", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();

	TArray<uint8> Buffer;
	{
		// a scoped tracker: destroying it unregisters it from the global bitset serialization dictionary, forcing
		// the load below through the path-based bit-mapping path rather than the same-tracker fast path
		FSerializableTestTracker SavingTracker;
		FStructTypeBitSet::FBitSetContainer SavedBits;
		SavedBits.AddAtIndex(SavingTracker.FindOrAddStructTypeIndex(StructA));
		SavedBits.AddAtIndex(SavingTracker.FindOrAddStructTypeIndex(StructB));

		FMemoryWriter Writer(Buffer);
		SavingTracker.Serialize(Writer, SavedBits);
	}

	// rename StructA out of the way so its serialized struct path no longer resolves - the stand-in for a type
	// that ceased to exist between saving and loading
	const FName RetiredName = MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("StructTrackerTestType_Retired"));
	REQUIRE(StructA->Rename(*RetiredName.ToString(), /*NewOuter=*/nullptr, REN_NonTransactional | REN_DontCreateRedirectors));

	// The degraded load reports the lost type with two LogStructUtils warnings (while building the mapping and
	// again when dropping its bit). Those are plain log lines, not ensures, and LogStructUtils sits at the
	// program-wide `global Fatal` clamp, so nothing needs expecting or absorbing here.
	FSerializableTestTracker LoadingTracker;
	FStructTypeBitSet::FBitSetContainer LoadedBits;
	FMemoryReader Reader(Buffer);
	LoadingTracker.Serialize(Reader, LoadedBits);

	// the resolvable type's bit survives, translated into the loading tracker's index space; the lost type's bit
	// gets dropped instead of tripping the bit-translation code
	const int32 LoadedIndexB = LoadingTracker.FindStructTypeIndex(StructB);
	INFO("The resolvable type got registered with the loading tracker");
	CHECK(LoadedIndexB != (int32)INDEX_NONE);
	INFO("The resolvable type's bit is set");
	CHECK(LoadedBits.Contains(LoadedIndexB));
	INFO("The lost type's bit got dropped");
	CHECK(LoadedBits.CountStoredTypes() == 1);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::UnannouncedDestructionQuarantines", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);

	const FName StructPathName = MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("StructTrackerTestType"));
	UScriptStruct* DoomedStruct = CreateTestStruct(StructPathName, /*bRootedUntilTearDown=*/false);
	const int32 Index = Tracker.FindOrAddStructTypeIndex(DoomedStruct);
	INFO("The registered type is available");
	CHECK(Tracker.IsStructTypeAvailable(Index));

	// nobody dead-marks: the destruction itself has to quarantine the index
	DoomedStruct = nullptr;
	CollectGarbage(RF_NoFlags);

	INFO("The tracker's weak entry goes null once the struct is destroyed");
	CHECK(Tracker.GetStructType(Index) == nullptr);
	INFO("The destruction quarantined the index");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(Index));
	INFO("The tracker reports unavailable types");
	CHECK(Tracker.HasUnavailableTypes());
	INFO("The unrelated type stays available");
	CHECK(Tracker.IsStructTypeAvailable(IndexA));
	INFO("The unrelated type still resolves to its index");
	CHECK(Tracker.FindStructTypeIndex(StructA) == IndexA);

	UScriptStruct* ReplacementStruct = CreateTestStruct(StructPathName);
	INFO("A fresh struct under the destroyed type's path revives the original index");
	CHECK(Tracker.FindOrAddStructTypeIndex(ReplacementStruct) == Index);
	INFO("The revived index is available again");
	CHECK(Tracker.IsStructTypeAvailable(Index));
	INFO("The revived index resolves to the replacement instance");
	CHECK(Tracker.GetStructType(Index) == (const UStruct*)ReplacementStruct);
	INFO("The replacement resolves to the revived index");
	CHECK(Tracker.FindStructTypeIndex(ReplacementStruct) == Index);
	INFO("No unavailable types remain after the revival");
	CHECK_FALSE(Tracker.HasUnavailableTypes());
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::RecycledAddressOfDestroyedType", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);

	// the planted entry gives RecyclingStruct's address a primary hit on a quarantined, purged type, so every lookup
	// below takes the recycled-address path
	UScriptStruct* RecyclingStruct = CreateTestStruct();
	const int32 StaleIndex = Tracker.PlantStaleEntryAt(RecyclingStruct);

	INFO("A lookup hitting the stale entry reports a miss rather than the stale index");
	CHECK(Tracker.FindStructTypeIndex(RecyclingStruct) == (int32)INDEX_NONE);

	const int32 NumBeforeRegistration = Tracker.Num();
	const int32 NewIndex = Tracker.FindOrAddStructTypeIndex(RecyclingStruct);
	INFO("Registration hitting the stale entry doesn't inherit the stale index");
	CHECK(NewIndex != StaleIndex);
	INFO("The salted registration appends a new entry");
	CHECK(Tracker.Num() == NumBeforeRegistration + 1);
	INFO("The new index is the appended entry's");
	CHECK(NewIndex == NumBeforeRegistration);
	INFO("The new index resolves to the recycled-address type");
	CHECK(Tracker.GetStructType(NewIndex) == (const UStruct*)RecyclingStruct);
	INFO("The new index is available");
	CHECK(Tracker.IsStructTypeAvailable(NewIndex));
	INFO("The stale index keeps resolving to nothing");
	CHECK(Tracker.GetStructType(StaleIndex) == nullptr);
	INFO("The stale index stays quarantined");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(StaleIndex));

	// steady-state lookups route through the alias map (the salted registration left the address aliased)
	INFO("Repeated FindOrAddStructTypeIndex resolves to the new index");
	CHECK(Tracker.FindOrAddStructTypeIndex(RecyclingStruct) == NewIndex);
	INFO("FindStructTypeIndex resolves to the new index");
	CHECK(Tracker.FindStructTypeIndex(RecyclingStruct) == NewIndex);
	INFO("Register resolves to the new index");
	CHECK(Tracker.Register(RecyclingStruct) == NewIndex);

	INFO("The unrelated type still resolves to its index");
	CHECK(Tracker.FindStructTypeIndex(StructA) == IndexA);

	// dead-marking the recycled-address type must quarantine its own index, not the stale one it collides with, and
	// the type has to stay resolvable while alive, without the lookups reviving it
	const uint32 VersionBeforeDeadMark = Tracker.GetAvailabilityVersion();
	INFO("Dead-marking the recycled-address type targets its own index");
	CHECK(Tracker.MarkStructTypeDead(RecyclingStruct) == NewIndex);
	INFO("Its index is quarantined");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(NewIndex));
	INFO("The stale index is unaffected");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(StaleIndex));
	INFO("The dead-marked type keeps resolving via FindStructTypeIndex");
	CHECK(Tracker.FindStructTypeIndex(RecyclingStruct) == NewIndex);
	INFO("The dead-marked type keeps resolving via FindOrAddStructTypeIndex");
	CHECK(Tracker.FindOrAddStructTypeIndex(RecyclingStruct) == NewIndex);
	INFO("The dead-marked type keeps resolving via Register");
	CHECK(Tracker.Register(RecyclingStruct) == NewIndex);
	INFO("The lookups didn't revive the index");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(NewIndex));
	INFO("The lookups didn't register anything");
	CHECK(Tracker.Num() == NumBeforeRegistration + 1);
	INFO("The dead-mark bumped the version once");
	CHECK(Tracker.GetAvailabilityVersion() == VersionBeforeDeadMark + 1);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::RevivalAtRecycledAddress", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);

	// the planted entry is the reincarnation's own dead predecessor, allocated at the very address the reincarnation
	// now occupies, so the revival has to rebind the primary entry rather than alias it
	UScriptStruct* Reincarnation = CreateTestStruct();
	const int32 DeadIndex = Tracker.PlantDeadIncarnationAt(Reincarnation);
	INFO("Before the revival the address doesn't resolve");
	CHECK(Tracker.FindStructTypeIndex(Reincarnation) == (int32)INDEX_NONE);

	const int32 NumBeforeRevival = Tracker.Num();
	INFO("Register revives the predecessor's index");
	CHECK(Tracker.Register(Reincarnation) == DeadIndex);
	INFO("The revival didn't register a new entry");
	CHECK(Tracker.Num() == NumBeforeRevival);
	INFO("The revived index is available");
	CHECK(Tracker.IsStructTypeAvailable(DeadIndex));
	INFO("No unavailable types remain");
	CHECK_FALSE(Tracker.HasUnavailableTypes());
	INFO("The revived index resolves to the reincarnation");
	CHECK(Tracker.GetStructType(DeadIndex) == (const UStruct*)Reincarnation);
	INFO("FindStructTypeIndex resolves to the revived index");
	CHECK(Tracker.FindStructTypeIndex(Reincarnation) == DeadIndex);
	INFO("FindOrAddStructTypeIndex resolves to the revived index");
	CHECK(Tracker.FindOrAddStructTypeIndex(Reincarnation) == DeadIndex);
	INFO("The unrelated type still resolves to its index");
	CHECK(Tracker.FindStructTypeIndex(StructA) == IndexA);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::SweepDeadMarksByPredicateAndRetiresLostEntries", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	const int32 IndexB = Tracker.FindOrAddStructTypeIndex(StructB);
	const int32 LostIndex = Tracker.PlantLostEntry();

	const FStructTracker::FDeadMarkSweepCounts Counts = Tracker.MarkStructTypesDeadIf(
		[StructA](const UStruct& Type) { return &Type == StructA; });
	INFO("One type is expected to be quarantined");
	CHECK(Counts.NumQuarantined == 1);
	INFO("The lost entry is expected to be retired");
	CHECK(Counts.NumLostEntriesRetired == 1);
	INFO("The matched type's index is expected to be quarantined");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(IndexA));
	INFO("The unmatched type's index is expected to stay available");
	CHECK(Tracker.IsStructTypeAvailable(IndexB));
	INFO("The lost entry's index is expected to be unavailable");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(LostIndex));

	// quarantined entries are skipped, and the retired entry does not resurface: a repeat sweep is a no-op
	const FStructTracker::FDeadMarkSweepCounts RepeatCounts = Tracker.MarkStructTypesDeadIf(
		[](const UStruct&) { return true; });
	INFO("The repeat sweep quarantines only the remaining available type");
	CHECK(RepeatCounts.NumQuarantined == 1);
	INFO("The repeat sweep retires nothing");
	CHECK(RepeatCounts.NumLostEntriesRetired == 0);
	INFO("The remaining type's index is expected to be quarantined now");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(IndexB));

	// a quarantined type still revives by path; the retired entry never does - its path was never recorded
	UScriptStruct* ReincarnationA = CreateReincarnatedStruct(*StructA);
	INFO("The quarantined type's reincarnation revives its index");
	CHECK(Tracker.FindOrAddStructTypeIndex(ReincarnationA) == IndexA);
	INFO("The revived index is available");
	CHECK(Tracker.IsStructTypeAvailable(IndexA));
	INFO("The retired index stays unavailable");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(LostIndex));
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::RevivalValidationRefusesAndRetires", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	INFO("The type is expected to be dead-marked");
	CHECK(Tracker.MarkStructTypeDead(StructA) == IndexA);

	const UStruct* SeenByGate = nullptr;
	Tracker.SetRevivalValidation([&SeenByGate](const UStruct& Type, int32 /*Index*/)
		{
			SeenByGate = &Type;
			return false;
		});

	UScriptStruct* Reincarnation = CreateReincarnatedStruct(*StructA);
	const int32 FreshIndex = Tracker.FindOrAddStructTypeIndex(Reincarnation);
	INFO("The gate is expected to see the reincarnation");
	CHECK(SeenByGate == (const UStruct*)Reincarnation);
	INFO("The refused reincarnation registers a fresh index");
	CHECK(FreshIndex != IndexA);
	INFO("The fresh index is available");
	CHECK(Tracker.IsStructTypeAvailable(FreshIndex));
	INFO("The refused index stays retired");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(IndexA));

	// with the gate cleared, normal revival resumes on the fresh index while the retired one stays out of reach
	Tracker.SetRevivalValidation({});
	INFO("The fresh type is expected to be dead-marked");
	CHECK(Tracker.MarkStructTypeDead(Reincarnation) == FreshIndex);
	UScriptStruct* SecondReincarnation = CreateReincarnatedStruct(*Reincarnation);
	INFO("A later same-path reincarnation revives the fresh index, not the retired one");
	CHECK(Tracker.FindOrAddStructTypeIndex(SecondReincarnation) == FreshIndex);
	INFO("The retired index stays unavailable");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(IndexA));
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::UnwatchedStaleOwnerHitRejected", "[Mass][StructTracker]")
{
	// the planted entry still owns the recycled address (its type died with the watch unarmed, so nothing cleared
	// the ownership); hit validation is what has to keep the address from inheriting the dead index
	UScriptStruct* RecyclingStruct = CreateTestStruct();
	const int32 StaleIndex = Tracker.PlantUnwatchedStaleEntryAt(RecyclingStruct);
	INFO("The stale entry does not resolve for the recycled address");
	CHECK(Tracker.FindStructTypeIndex(RecyclingStruct) == (int32)INDEX_NONE);

	const int32 NewIndex = Tracker.FindOrAddStructTypeIndex(RecyclingStruct);
	INFO("Registration at the recycled address forks a fresh index instead of inheriting the stale one");
	CHECK(NewIndex != StaleIndex);
	INFO("The fresh index is available");
	CHECK(Tracker.IsStructTypeAvailable(NewIndex));
	INFO("The stale index stays quarantined");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(StaleIndex));
	INFO("Steady-state lookups resolve to the fresh index");
	CHECK(Tracker.FindStructTypeIndex(RecyclingStruct) == NewIndex);
	INFO("Dead-marking the recycled-address type quarantines its own index");
	CHECK(Tracker.MarkStructTypeDead(RecyclingStruct) == NewIndex);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::UnwatchedRevivalAtRecycledAddress", "[Mass][StructTracker]")
{
	// same unwatched aftermath, but the reincarnation carries the dead predecessor's own path, so instead of forking
	// the rejected hit has to fall through to a revival that rebinds the primary entry in place
	UScriptStruct* Reincarnation = CreateTestStruct();
	const int32 DeadIndex = Tracker.PlantUnwatchedDeadIncarnationAt(Reincarnation);
	INFO("The dead predecessor's entry does not resolve for the reincarnation");
	CHECK(Tracker.FindStructTypeIndex(Reincarnation) == (int32)INDEX_NONE);

	const int32 NumBeforeRevival = Tracker.Num();
	INFO("Re-registration under the same path revives the original index");
	CHECK(Tracker.FindOrAddStructTypeIndex(Reincarnation) == DeadIndex);
	INFO("The revival didn't register a new entry");
	CHECK(Tracker.Num() == NumBeforeRevival);
	INFO("The revived index is available");
	CHECK(Tracker.IsStructTypeAvailable(DeadIndex));
	INFO("Lookups resolve to the revived index");
	CHECK(Tracker.FindStructTypeIndex(Reincarnation) == DeadIndex);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::DestructionOfSaltedType", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);

	// a salted registration resolves through the alias map; its destruction has to find it there and quarantine it
	UScriptStruct* RecyclingStruct = CreateTestStruct(FName(), /*bRootedUntilTearDown=*/false);
	const int32 StaleIndex = Tracker.PlantStaleEntryAt(RecyclingStruct);
	const int32 SaltedIndex = Tracker.FindOrAddStructTypeIndex(RecyclingStruct);
	INFO("The type registered under a salted key");
	CHECK(SaltedIndex != StaleIndex);
	INFO("The salted index is available");
	CHECK(Tracker.IsStructTypeAvailable(SaltedIndex));

	RecyclingStruct = nullptr;
	CollectGarbage(RF_NoFlags);

	INFO("The destruction quarantined the salted index");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(SaltedIndex));
	INFO("The salted index resolves to nothing");
	CHECK(Tracker.GetStructType(SaltedIndex) == nullptr);
	INFO("The unrelated type stays available");
	CHECK(Tracker.IsStructTypeAvailable(IndexA));
	INFO("The unrelated type still resolves");
	CHECK(Tracker.FindStructTypeIndex(StructA) == IndexA);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::InPlaceReplacementRevivesAtSameAddress", "[Mass][StructTracker]")
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);

	// creating a struct under a name already taken in the outer makes StaticAllocateObject destroy the incumbent
	// (FinishDestroy included, which is where the watch fires) and construct the new object in the same memory: a
	// genuine recycled address, reached deterministically
	const FName StructPathName = MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("StructTrackerTestType"));
	UScriptStruct* Incumbent = CreateTestStruct(StructPathName, /*bRootedUntilTearDown=*/false);
	const int32 Index = Tracker.FindOrAddStructTypeIndex(Incumbent);
	const UPTRINT IncumbentAddress = reinterpret_cast<UPTRINT>(Incumbent);

	UScriptStruct* Replacement = CreateTestStruct(StructPathName);
	INFO("The replacement occupies the incumbent's memory");
	CHECK(reinterpret_cast<UPTRINT>(Replacement) == IncumbentAddress);

	INFO("The incumbent's destruction quarantined the index");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(Index));
	INFO("The replacement revives the index through the primary entry");
	CHECK(Tracker.FindOrAddStructTypeIndex(Replacement) == Index);
	INFO("The revived index is available");
	CHECK(Tracker.IsStructTypeAvailable(Index));
	INFO("The revived index resolves to the replacement");
	CHECK(Tracker.GetStructType(Index) == (const UStruct*)Replacement);
	INFO("FindStructTypeIndex resolves the replacement");
	CHECK(Tracker.FindStructTypeIndex(Replacement) == Index);
	INFO("The unrelated type still resolves to its index");
	CHECK(Tracker.FindStructTypeIndex(StructA) == IndexA);
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::ListenersObserveCompleteState", "[Mass][StructTracker]")
{
	// contract-conforming listeners: lookups only. Both delegates have to hand the listener a state that already
	// answers for the index, on every path that broadcasts
	int32 RegisteredCount = 0;
	int32 DeadMarkedCount = 0;
	bool bRegisteredStateComplete = true;
	bool bDeadMarkedStateComplete = true;
	Tracker.OnTypeRegistered.AddLambda([this, &RegisteredCount, &bRegisteredStateComplete](TNotNull<const UStruct*> Type, int32 Index)
		{
			++RegisteredCount;
			bRegisteredStateComplete &= (Tracker.FindStructTypeIndex(Type) == Index)
				&& (Tracker.GetStructType(Index) == Type)
				&& Tracker.IsStructTypeAvailable(Index);
#if WITH_STRUCTUTILS_DEBUG
			// the identity state is complete before either broadcast site regardless; the debug name is what tells a
			// broadcast issued mid-registration from one issued after every update, on the first-registration path
			bRegisteredStateComplete &= (Tracker.DebugGetStructTypeName(Index) == Type->GetFName());
#endif // WITH_STRUCTUTILS_DEBUG
		});
	Tracker.OnTypeDeadMarked.AddLambda([this, &DeadMarkedCount, &bDeadMarkedStateComplete](TNotNull<const UStruct*> Type, int32 Index)
		{
			++DeadMarkedCount;
			// this tracker has no unwatched-quarantine history, so the validating lookup still resolves the dying type mid-callback
			bDeadMarkedStateComplete &= (Tracker.FindStructTypeIndex(Type) == Index)
				&& !Tracker.IsStructTypeAvailable(Index)
				&& Tracker.HasUnavailableTypes();
		});

	// first registration
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	INFO("Registration broadcast once");
	CHECK(RegisteredCount == 1);
	INFO("The registration listener saw complete state");
	CHECK(bRegisteredStateComplete);

	// dead-mark of a live type
	INFO("Dead-marking targets the index");
	CHECK(Tracker.MarkStructTypeDead(StructA) == IndexA);
	INFO("Dead-mark broadcast once");
	CHECK(DeadMarkedCount == 1);
	INFO("The dead-mark listener saw complete state");
	CHECK(bDeadMarkedStateComplete);

	// revival
	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	INFO("Revival returns the original index");
	CHECK(Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA) == IndexA);
	INFO("Revival broadcast registration again");
	CHECK(RegisteredCount == 2);
	INFO("The revival listener saw complete state");
	CHECK(bRegisteredStateComplete);

	// destruction without a dead-mark
	UScriptStruct* DoomedStruct = CreateTestStruct(FName(), /*bRootedUntilTearDown=*/false);
	Tracker.FindOrAddStructTypeIndex(DoomedStruct);
	INFO("The doomed type's registration broadcast");
	CHECK(RegisteredCount == 3);
	INFO("The doomed type's registration listener saw complete state");
	CHECK(bRegisteredStateComplete);
	DoomedStruct = nullptr;
	CollectGarbage(RF_NoFlags);
	INFO("The destruction broadcast a dead-mark");
	CHECK(DeadMarkedCount == 2);
	INFO("The destruction listener saw complete state, the dying type resolving");
	CHECK(bDeadMarkedStateComplete);

	Tracker.OnTypeRegistered.Clear();
	Tracker.OnTypeDeadMarked.Clear();
}

TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::DestructionReachesEveryTracker", "[Mass][StructTracker]")
{
	FTestStructTracker SecondTracker;

	UScriptStruct* DoomedStruct = CreateTestStruct(FName(), /*bRootedUntilTearDown=*/false);
	const int32 Index = Tracker.FindOrAddStructTypeIndex(DoomedStruct);
	const int32 SecondIndex = SecondTracker.FindOrAddStructTypeIndex(DoomedStruct);

	DoomedStruct = nullptr;
	CollectGarbage(RF_NoFlags);

	INFO("The first tracker quarantined the type");
	CHECK_FALSE(Tracker.IsStructTypeAvailable(Index));
	INFO("The second tracker quarantined the type");
	CHECK_FALSE(SecondTracker.IsStructTypeAvailable(SecondIndex));
}

} // namespace UE::Mass::LLT::StructTrackerAvailability

UE_ENABLE_OPTIMIZATION_SHIP
