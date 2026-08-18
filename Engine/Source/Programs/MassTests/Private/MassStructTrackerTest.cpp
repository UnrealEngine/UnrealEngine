// Copyright Epic Games, Inc. All Rights Reserved.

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
	// The stale identity fails the primary hash hit's weak-pointer validation and misses the alias map (keyed by
	// the revived pointer's hash), so dead-marking with it must be a no-op rather than re-quarantining the index.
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

	UScriptStruct* StructA = CreateTestStruct();
	UScriptStruct* StructB = CreateTestStruct();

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
	UScriptStruct* ReincarnatedStructA = CreateReincarnatedStruct(*StructA);
	BitSetTracker.FindOrAddStructTypeIndex(ReincarnatedStructA);
	INFO("The file-local tracker leaves the test with all types available");
	CHECK_FALSE(BitSetTracker.HasUnavailableTypes());
}

// Disabled in the standalone runner only. Destroying a registered struct type leaves a stale entry in the
// process-global element tracker: FStructTracker only revalidates a primary hash hit once some type has been
// dead-marked (StructTypeBitSet.cpp), and nothing dead-marks the global element tracker. A later fabricated type
// allocated at the recycled address silently inherits the dead index, after which an element bit resolves to
// nullptr and archetype setup dereferences it. The automation suite runs types in a fixed order and never lands a
// live type after this collection, so the coverage is retained there.
DISABLED_TEST_CASE_METHOD(FStructTrackerAvailabilityFixture, "Mass::StructTracker::Availability::GenuineDestructionAndRevival"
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

} // namespace UE::Mass::LLT::StructTrackerAvailability

UE_ENABLE_OPTIMIZATION_SHIP
