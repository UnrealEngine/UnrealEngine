// Copyright Epic Games, Inc. All Rights Reserved.

#include "AITestsCommon.h"
#include "MassEntityTestTypes.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StructUtils/StructTypeBitSet.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::StructTrackerAvailability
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

struct FStructTrackerAvailabilityTestBase : FAITestBase
{
	FTestStructTracker Tracker;

	/**
	 * Creates a transient UScriptStruct deriving from FMassFragment. By default the struct is rooted until
	 * TearDown; pass bRootedUntilTearDown = false for structs whose genuine, GC-driven destruction is the point
	 * of the test.
	 */
	UScriptStruct* CreateTestStruct(const FName StructName = FName(), const bool bRootedUntilTearDown = true)
	{
		const FName NewStructName = StructName.IsNone()
			? MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("StructTrackerTestType"))
			: StructName;
		UScriptStruct* NewStruct = NewObject<UScriptStruct>(GetTransientPackage(), NewStructName);
		check(NewStruct);
		NewStruct->SetSuperStruct(FMassFragment::StaticStruct());
		NewStruct->Bind();
		NewStruct->PrepareCppStructOps();
		NewStruct->StaticLink(/*bRelinkExistingProperties=*/true);
		if (bRootedUntilTearDown)
		{
			AddAutoDestroyObject(*NewStruct);
		}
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
		verify(OldStruct.Rename(*RetiredName.ToString(), /*NewOuter=*/nullptr, REN_NonTransactional | REN_DontCreateRedirectors));
		return CreateTestStruct(OriginalName);
	}
};

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", InitialState)
{
	// version 0 is reserved as the "never stamped" marker for bitset instances, so a live tracker starts at 1
	AITEST_EQUAL("A fresh tracker's availability version", (int32)Tracker.GetAvailabilityVersion(), 1);
	AITEST_TRUE("Types are available by default", Tracker.IsStructTypeAvailable(0));
	AITEST_FALSE("A fresh tracker reports no unavailable types", Tracker.HasUnavailableTypes());
	AITEST_TRUE("The unavailable-types mask is empty by default", Tracker.GetUnavailableTypesMask().IsEmpty());

	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	AITEST_EQUAL("First registered type's index", IndexA, 0);
	AITEST_EQUAL("Registration alone doesn't bump the availability version", (int32)Tracker.GetAvailabilityVersion(), 1);
	AITEST_TRUE("A registered type is available", Tracker.IsStructTypeAvailable(IndexA));
	AITEST_FALSE("Registration alone doesn't introduce unavailable types", Tracker.HasUnavailableTypes());

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", DeadMark)
{
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	const int32 IndexB = Tracker.FindOrAddStructTypeIndex(StructB);

	// grabbed before any dead-marking to verify the accessor provides a live view rather than a snapshot
	const FStructTypeBitSet::FConstBitSetContainer& UnavailableMask = Tracker.GetUnavailableTypesMask();

	AITEST_EQUAL("Dead-marking a registered type reports its index", Tracker.MarkStructTypeDead(StructA), IndexA);
	AITEST_FALSE("The dead-marked type is no longer available", Tracker.IsStructTypeAvailable(IndexA));
	AITEST_TRUE("Other types remain available", Tracker.IsStructTypeAvailable(IndexB));
	AITEST_TRUE("The unavailable-types mask has the dead type's bit set", UnavailableMask.Contains(IndexA));
	AITEST_FALSE("The unavailable-types mask doesn't have the other type's bit set", UnavailableMask.Contains(IndexB));
	AITEST_EQUAL("Dead-marking bumps the availability version", (int32)Tracker.GetAvailabilityVersion(), 2);
	AITEST_EQUAL("Dead-marking doesn't unregister the type", Tracker.Num(), 2);
	AITEST_EQUAL("The dead type's index can still be looked up", Tracker.FindStructTypeIndex(StructA), IndexA);

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", DeadMarkUnknownType)
{
	UScriptStruct* StructA = CreateTestStruct();

	AITEST_EQUAL("Dead-marking a type that has never been registered is a no-op", Tracker.MarkStructTypeDead(StructA), (int32)INDEX_NONE);
	AITEST_EQUAL("The availability version remains untouched", (int32)Tracker.GetAvailabilityVersion(), 1);
	AITEST_TRUE("The unavailable-types mask remains empty", Tracker.GetUnavailableTypesMask().IsEmpty());

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", DoubleDeadMark)
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);

	AITEST_EQUAL("The first dead-mark quarantines the type's index", Tracker.MarkStructTypeDead(StructA), IndexA);
	const uint32 VersionAfterFirstMark = Tracker.GetAvailabilityVersion();

	AITEST_EQUAL("The second dead-mark still reports the quarantined index", Tracker.MarkStructTypeDead(StructA), IndexA);
	AITEST_EQUAL("The second dead-mark doesn't bump the availability version", (int32)Tracker.GetAvailabilityVersion(), (int32)VersionAfterFirstMark);
	AITEST_FALSE("The type remains unavailable", Tracker.IsStructTypeAvailable(IndexA));

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", RevivalAtSameIndex)
{
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	const int32 IndexB = Tracker.FindOrAddStructTypeIndex(StructB);

	Tracker.MarkStructTypeDead(StructA);
	const uint32 VersionWhileDead = Tracker.GetAvailabilityVersion();

	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	AITEST_NOT_EQUAL("The reincarnated struct is a different object", ReincarnatedStructA, StructA);

	const int32 RevivedIndex = Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA);
	AITEST_EQUAL("Registering a different pointer with the same struct path revives the original index", RevivedIndex, IndexA);
	AITEST_TRUE("The revived index is available again", Tracker.IsStructTypeAvailable(IndexA));
	AITEST_FALSE("The unavailable-types mask no longer has the revived bit set", Tracker.GetUnavailableTypesMask().Contains(IndexA));
	AITEST_EQUAL("Revival bumps the availability version", (int32)Tracker.GetAvailabilityVersion(), (int32)(VersionWhileDead + 1));
	AITEST_EQUAL("Revival doesn't create a new registration", Tracker.Num(), 2);
	AITEST_EQUAL("The revived index resolves to the new struct instance", Tracker.GetStructType(RevivedIndex), (const UStruct*)ReincarnatedStructA);
	AITEST_TRUE("Other types are unaffected", Tracker.IsStructTypeAvailable(IndexB));

	// repeated lookups need to keep resolving to the revived index, both via the mutating and the const path
	AITEST_EQUAL("Repeated FindOrAddStructTypeIndex resolves to the revived index", Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA), IndexA);
	AITEST_EQUAL("FindStructTypeIndex resolves to the revived index", Tracker.FindStructTypeIndex(ReincarnatedStructA), IndexA);
	AITEST_EQUAL("Lookups didn't create additional registrations", Tracker.Num(), 2);

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", StaleDeadMarkAfterRevival)
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	Tracker.MarkStructTypeDead(StructA);

	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	AITEST_EQUAL("The reincarnated type revives at the original index", Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA), IndexA);
	const uint32 VersionAfterRevival = Tracker.GetAvailabilityVersion();

	// The old instance is still alive under its retired name, but the index is owned by the revived instance now.
	// The stale identity fails the primary hash hit's weak-pointer validation and misses the alias map (keyed by
	// the revived pointer's hash), so dead-marking with it must be a no-op rather than re-quarantining the index.
	AITEST_EQUAL("Dead-marking with the stale pointer is a no-op", Tracker.MarkStructTypeDead(StructA), (int32)INDEX_NONE);
	AITEST_TRUE("The revived index stays available", Tracker.IsStructTypeAvailable(IndexA));
	AITEST_FALSE("No unavailable types got introduced", Tracker.HasUnavailableTypes());
	AITEST_EQUAL("The availability version doesn't bump", (int32)Tracker.GetAvailabilityVersion(), (int32)VersionAfterRevival);
	AITEST_EQUAL("The revived type still resolves to the index", Tracker.FindStructTypeIndex(ReincarnatedStructA), IndexA);
	AITEST_EQUAL("The stale pointer no longer resolves at all", Tracker.FindStructTypeIndex(StructA), (int32)INDEX_NONE);

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", DifferentPathGetsNewIndex)
{
	UScriptStruct* StructA = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	Tracker.MarkStructTypeDead(StructA);

	// a genuinely new type must not be assigned the quarantined index
	UScriptStruct* StructC = CreateTestStruct();
	const int32 IndexC = Tracker.FindOrAddStructTypeIndex(StructC);
	AITEST_NOT_EQUAL("A new type doesn't get assigned the quarantined index", IndexC, IndexA);
	AITEST_TRUE("The new type is available", Tracker.IsStructTypeAvailable(IndexC));
	AITEST_FALSE("The quarantined index remains unavailable", Tracker.IsStructTypeAvailable(IndexA));

	// the quarantine entry survived the unrelated registration and still revives the original index
	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	AITEST_EQUAL("The quarantined index still revives after an unrelated registration", Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA), IndexA);

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", ReviveThenDeadMarkCycles)
{
	UScriptStruct* CurrentStruct = CreateTestStruct();
	const int32 OriginalIndex = Tracker.FindOrAddStructTypeIndex(CurrentStruct);
	uint32 PreviousVersion = Tracker.GetAvailabilityVersion();

	constexpr int32 NumCycles = 3;
	for (int32 CycleIndex = 0; CycleIndex < NumCycles; ++CycleIndex)
	{
		AITEST_EQUAL("Dead-marking reports the original index", Tracker.MarkStructTypeDead(CurrentStruct), OriginalIndex);
		AITEST_FALSE("The type is unavailable while dead", Tracker.IsStructTypeAvailable(OriginalIndex));
		AITEST_EQUAL("Dead-marking bumps the availability version", (int32)Tracker.GetAvailabilityVersion(), (int32)(PreviousVersion + 1));
		PreviousVersion = Tracker.GetAvailabilityVersion();

		CurrentStruct = CreateReincarnatedStruct(*CurrentStruct);
		AITEST_EQUAL("Reviving resolves to the original index", Tracker.FindOrAddStructTypeIndex(CurrentStruct), OriginalIndex);
		AITEST_TRUE("The type is available again after revival", Tracker.IsStructTypeAvailable(OriginalIndex));
		AITEST_EQUAL("Revival bumps the availability version", (int32)Tracker.GetAvailabilityVersion(), (int32)(PreviousVersion + 1));
		AITEST_EQUAL("The index resolves to the latest struct instance", Tracker.GetStructType(OriginalIndex), (const UStruct*)CurrentStruct);
		AITEST_TRUE("The availability version never equals the reserved 0 value", Tracker.GetAvailabilityVersion() != 0);
		PreviousVersion = Tracker.GetAvailabilityVersion();
	}

	AITEST_EQUAL("Cycling doesn't create additional registrations", Tracker.Num(), 1);

	// a type registered after all the cycles gets a fresh index
	UScriptStruct* StructB = CreateTestStruct();
	AITEST_EQUAL("A type registered after the cycles gets a fresh index", Tracker.FindOrAddStructTypeIndex(StructB), 1);

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", UnavailableFlagRecomputation)
{
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	Tracker.FindOrAddStructTypeIndex(StructA);
	Tracker.FindOrAddStructTypeIndex(StructB);
	AITEST_FALSE("No unavailable types before any dead-marking", Tracker.HasUnavailableTypes());

	Tracker.MarkStructTypeDead(StructA);
	Tracker.MarkStructTypeDead(StructB);
	AITEST_TRUE("The flag is set while two types are dead", Tracker.HasUnavailableTypes());

	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA);
	AITEST_TRUE("Reviving one of two dead types leaves the flag set", Tracker.HasUnavailableTypes());

	UScriptStruct* ReincarnatedStructB = CreateReincarnatedStruct(*StructB);
	Tracker.FindOrAddStructTypeIndex(ReincarnatedStructB);
	AITEST_FALSE("Reviving the last dead type drops the flag", Tracker.HasUnavailableTypes());

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", BitSetUnavailableTypesMasking)
{
	FBitSetTestTracker& BitSetTracker = FTestAvailabilityBitSetStructTrackerWrapper::StructTracker;

	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();

	FTestAvailabilityBitSet BitSet;
	BitSet.Add(StructA);
	BitSet.Add(StructB);
	AITEST_FALSE("The bitset has no unavailable bits while all its types are live", BitSet.HasAnyUnavailableTypes());

	BitSetTracker.MarkStructTypeDead(StructA);
	AITEST_TRUE("The bitset reports unavailable bits once one of its types gets dead-marked", BitSet.HasAnyUnavailableTypes());

	BitSet.RemoveUnavailableTypes();
	AITEST_FALSE("Masking removes the unavailable bits", BitSet.HasAnyUnavailableTypes());
	AITEST_FALSE("The dead type's bit is gone after the masking", BitSet.Contains(StructA));
	AITEST_TRUE("The live type's bit survives the masking", BitSet.Contains(StructB));

	// leave the file-local shared tracker with all its types available for any subsequent test using it
	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	BitSetTracker.FindOrAddStructTypeIndex(ReincarnatedStructA);
	AITEST_FALSE("The file-local tracker leaves the test with all types available", BitSetTracker.HasUnavailableTypes());

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", GenuineDestructionAndRevival)
{
	const FName StructPathName = MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("StructTrackerTestType"));
	UScriptStruct* DoomedStruct = CreateTestStruct(StructPathName, /*bRootedUntilTearDown=*/false);
	const int32 Index = Tracker.FindOrAddStructTypeIndex(DoomedStruct);
	AITEST_EQUAL("Dead-marking quarantines the doomed type's index", Tracker.MarkStructTypeDead(DoomedStruct), Index);

	// drop the only strong reference and let a synchronous GC destroy the struct for real - the state module
	// unloading produces, and the state quarantining exists for
	DoomedStruct = nullptr;
	CollectGarbage(RF_NoFlags);

	AITEST_NULL("The tracker's weak entry goes null once the struct is destroyed", Tracker.GetStructType(Index));
	AITEST_FALSE("The index remains quarantined after the destruction", Tracker.IsStructTypeAvailable(Index));

	UScriptStruct* ReplacementStruct = CreateTestStruct(StructPathName);
	AITEST_EQUAL("A fresh struct under the destroyed type's path revives the original index", Tracker.FindOrAddStructTypeIndex(ReplacementStruct), Index);
	AITEST_TRUE("The revived index is available again", Tracker.IsStructTypeAvailable(Index));
	AITEST_EQUAL("The revived index resolves to the replacement instance", Tracker.GetStructType(Index), (const UStruct*)ReplacementStruct);
	AITEST_FALSE("No unavailable types remain after the revival", Tracker.HasUnavailableTypes());

	return true;
}

#if WITH_STRUCTUTILS_DEBUG
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", VersionWraparoundSkipsReservedZero)
{
	UScriptStruct* StructA = CreateTestStruct();
	Tracker.FindOrAddStructTypeIndex(StructA);

	Tracker.DebugSetAvailabilityVersion(MAX_uint32);
	AITEST_EQUAL("The debug seam takes effect", (int32)Tracker.GetAvailabilityVersion(), (int32)MAX_uint32);

	// the next availability change wraps the counter; the reserved 0 value has to be skipped, keeping the
	// "never stamped" marker unambiguous by construction
	Tracker.MarkStructTypeDead(StructA);
	AITEST_EQUAL("Bumping past MAX_uint32 skips the reserved 0 value", (int32)Tracker.GetAvailabilityVersion(), 1);

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", DebugResetClearsAllState)
{
	// build up full tracker state: registrations, a dead-mark and a revival (so both the quarantine and the alias
	// bookkeeping saw traffic), plus a type left dead-marked, with the availability version bumped along the way
	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();
	const int32 IndexA = Tracker.FindOrAddStructTypeIndex(StructA);
	const int32 IndexB = Tracker.FindOrAddStructTypeIndex(StructB);
	Tracker.MarkStructTypeDead(StructA);
	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	AITEST_EQUAL("The reincarnated type revives at the original index", Tracker.FindOrAddStructTypeIndex(ReincarnatedStructA), IndexA);
	Tracker.MarkStructTypeDead(StructB);
	AITEST_TRUE("The tracker has unavailable types before the reset", Tracker.HasUnavailableTypes());
	const uint32 VersionBeforeReset = Tracker.GetAvailabilityVersion();

	Tracker.DebugResetStructTypeMappingInfo();

	AITEST_EQUAL("The reset drops all registrations", Tracker.Num(), 0);
	AITEST_TRUE("The unavailable-types mask is empty after the reset", Tracker.GetUnavailableTypesMask().IsEmpty());
	AITEST_FALSE("No unavailable types remain after the reset", Tracker.HasUnavailableTypes());
	AITEST_NULL("Old indices no longer resolve to types", Tracker.GetStructType(IndexA));
	AITEST_EQUAL("Previously registered pointers no longer resolve", Tracker.FindStructTypeIndex(ReincarnatedStructA), (int32)INDEX_NONE);
	// the reset bumps the availability version rather than rewinding it, so bitset instances stamped before the
	// reset read as stale (and get re-reconciled) rather than passing for fresh
	AITEST_EQUAL("The reset bumps the availability version", (int32)Tracker.GetAvailabilityVersion(), (int32)(VersionBeforeReset + 1));

	// QuarantinedTypes got cleared too: a fresh instance under StructB's previously quarantined path registers
	// with a fresh index rather than reviving the pre-reset one, showing the tracker works from scratch
	UScriptStruct* ReincarnatedStructB = CreateReincarnatedStruct(*StructB);
	const int32 NewIndexB = Tracker.FindOrAddStructTypeIndex(ReincarnatedStructB);
	AITEST_EQUAL("A type under a previously quarantined path gets the first fresh index after the reset", NewIndexB, 0);
	AITEST_NOT_EQUAL("The previously quarantined index doesn't revive across the reset", NewIndexB, IndexB);
	AITEST_TRUE("The type registered after the reset is available", Tracker.IsStructTypeAvailable(NewIndexB));
	AITEST_EQUAL("The type registered after the reset resolves", Tracker.FindStructTypeIndex(ReincarnatedStructB), NewIndexB);
	AITEST_EQUAL("Registration after the reset doesn't bump the availability version", (int32)Tracker.GetAvailabilityVersion(), (int32)(VersionBeforeReset + 1));
	AITEST_EQUAL("The registration count restarts", Tracker.Num(), 1);

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", SerializationAcrossDebugReset)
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
	AITEST_NOT_EQUAL("The rebuilt index layout differs from the saved one", NewIndexA, SavedIndexA);

	// Loading pre-reset data misses the dictionary (the reset dropped the keys), so the mapping path resolves the
	// types by struct path and StructA's bit lands on its rebuilt index. Were the reset to leave the pre-reset key
	// behind, the load would take the same-tracker fast path instead (a raw bit copy), leaving the bit at its
	// saved position and failing the two asserts below.
	FStructTypeBitSet::FBitSetContainer LoadedBits;
	FMemoryReader Reader(Buffer);
	SerializableTracker.Serialize(Reader, LoadedBits);

	AITEST_TRUE("The serialized bit lands on the type's rebuilt index", LoadedBits.Contains(NewIndexA));
	AITEST_FALSE("The serialized bit doesn't stay at its saved position", LoadedBits.Contains(SavedIndexA));
	AITEST_EQUAL("Exactly the saved bit survives the round trip", LoadedBits.CountStoredTypes(), 1);
	AITEST_EQUAL("The load didn't create additional registrations", SerializableTracker.Num(), 2);
	AITEST_EQUAL("The rebuilt index resolves to the original type instance", SerializableTracker.GetStructType(NewIndexA), (const UStruct*)StructA);

	return true;
}
#endif // WITH_STRUCTUTILS_DEBUG

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", SerializationRoundTripRevival)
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
	AITEST_NOT_EQUAL("The loading tracker's index layout differs from the saved one", LoadingIndexA, SavedIndexA);

	// dead-mark and reincarnate StructA in the loading tracker, so the loaded bit has to resolve through the
	// path-based lookup AND the revival/alias machinery to land on the index now owned by the revived instance
	AITEST_EQUAL("Dead-marking quarantines the type in the loading tracker", LoadingTracker.MarkStructTypeDead(StructA), LoadingIndexA);
	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	AITEST_EQUAL("The reincarnated type revives at its original index in the loading tracker", LoadingTracker.FindOrAddStructTypeIndex(ReincarnatedStructA), LoadingIndexA);

	FStructTypeBitSet::FBitSetContainer LoadedBits;
	FMemoryReader Reader(Buffer);
	LoadingTracker.Serialize(Reader, LoadedBits);

	// the mapping resolves each saved struct path via FindObject: StructA's path now names the reincarnated
	// instance, whose index lookup routes through the alias map to the revived index
	AITEST_TRUE("The serialized bit lands on the revived type's index", LoadedBits.Contains(LoadingIndexA));
	AITEST_FALSE("The serialized bit got translated out of its saved position", LoadedBits.Contains(SavedIndexA));
	AITEST_FALSE("The type whose bit was never saved stays clear", LoadedBits.Contains(LoadingIndexB));
	AITEST_EQUAL("Exactly the saved bit survives the round trip", LoadedBits.CountStoredTypes(), 1);
	AITEST_EQUAL("The revived index resolves to the reincarnated instance", LoadingTracker.GetStructType(LoadingIndexA), (const UStruct*)ReincarnatedStructA);
	AITEST_EQUAL("The load didn't create additional registrations", LoadingTracker.Num(), 2);

	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FStructTrackerAvailabilityTestBase, "System.Mass.StructTracker.Availability", SerializationDegradedLoad)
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
	verify(StructA->Rename(*RetiredName.ToString(), /*NewOuter=*/nullptr, REN_NonTransactional | REN_DontCreateRedirectors));

	// the degraded load reports the lost type while building the mapping and again when dropping its bit
	GetTestRunner().AddExpectedErrorPlain(TEXT("no longer resolves to a live struct"), EAutomationExpectedErrorFlags::Contains, 2);

	FSerializableTestTracker LoadingTracker;
	FStructTypeBitSet::FBitSetContainer LoadedBits;
	FMemoryReader Reader(Buffer);
	LoadingTracker.Serialize(Reader, LoadedBits);

	// the resolvable type's bit survives, translated into the loading tracker's index space; the lost type's bit
	// gets dropped instead of tripping the bit-translation code
	const int32 LoadedIndexB = LoadingTracker.FindStructTypeIndex(StructB);
	AITEST_NOT_EQUAL("The resolvable type got registered with the loading tracker", LoadedIndexB, (int32)INDEX_NONE);
	AITEST_TRUE("The resolvable type's bit is set", LoadedBits.Contains(LoadedIndexB));
	AITEST_EQUAL("The lost type's bit got dropped", LoadedBits.CountStoredTypes(), 1);

	return true;
}

} // namespace UE::Mass::Test::StructTrackerAvailability

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
