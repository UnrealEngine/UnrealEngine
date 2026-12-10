// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "StructUtils/SharedStruct.h"
#include "StructUtils/StructUtilsMacros.h"
#include "Templates/AlignmentTemplates.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

//----------------------------------------------------------------------//
// FStructSharedMemory neutralization tests
//
// Neutralizing a shared struct block destroys its payload while the payload's
// struct type is still valid, zeroes the payload memory and retargets the
// block to the permanent FNeutralizedStructSentinel type. From that point on
// the block is inert: accessors keep returning valid (zeroed) memory, hashing
// and equality remain well-defined, and destruction of the block once the
// last handle goes away is a no-op. These tests lock that contract in.
//----------------------------------------------------------------------//

namespace UE::Mass::LLT
{

TEST_CASE("Mass::SharedStruct::Neutralize::RoundTrip", "[Mass][SharedStruct]")
{
	constexpr int32 TestIntValue = 31;

	// an empty instance is not neutralized and neutralizing it is a safe no-op
	FSharedStruct EmptyStruct;
	INFO("An empty FSharedStruct should not report as neutralized");
	CHECK_FALSE(EmptyStruct.IsNeutralized());
	UE::StructUtils::Private::NeutralizeSharedStructMemory(EmptyStruct);
	INFO("Neutralizing an empty FSharedStruct should be a no-op");
	CHECK_FALSE(EmptyStruct.IsNeutralized());

	FSharedStruct SharedStruct = FSharedStruct::Make<FTestSharedFragment_Int>(TestIntValue);
	FSharedStruct SharedStructCopy = SharedStruct;
	FConstSharedStruct ConstView = SharedStruct;

	INFO("A freshly created shared struct should not report as neutralized");
	CHECK_FALSE(SharedStruct.IsNeutralized());
	INFO("A const view of a live block should not report as neutralized");
	CHECK_FALSE(ConstView.IsNeutralized());

	UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedStruct);

	INFO("The neutralized handle should report as neutralized");
	CHECK(SharedStruct.IsNeutralized());
	INFO("A copied handle to the same block should report as neutralized");
	CHECK(SharedStructCopy.IsNeutralized());
	INFO("A const view of the same block should report as neutralized");
	CHECK(ConstView.IsNeutralized());

	INFO("A neutralized block should report the sentinel as its type");
	CHECK(SharedStruct.GetScriptStruct() == FNeutralizedStructSentinel::StaticStruct());
	INFO("A neutralized block should still be valid (non-null type and memory)");
	CHECK(SharedStruct.IsValid());
	INFO("GetMemory should keep returning a valid pointer after neutralization");
	CHECK(SharedStruct.GetMemory() != nullptr);
	INFO("Typed access via the original type should fail after neutralization");
	CHECK(SharedStruct.GetPtr<FTestSharedFragment_Int>() == nullptr);

	// handle-level equality stays consistent: all handles observe the same block
	INFO("Handles to the same neutralized block should compare equal");
	CHECK(SharedStruct == SharedStructCopy);
	INFO("Value comparison of handles to the same neutralized block should succeed");
	CHECK(SharedStruct.CompareStructValues(SharedStructCopy));

	// two independently neutralized blocks share the sentinel type but remain distinct instances
	FSharedStruct OtherSharedStruct = FSharedStruct::Make<FTestSharedFragment_Int>(TestIntValue);
	UE::StructUtils::Private::NeutralizeSharedStructMemory(OtherSharedStruct);
	INFO("Two distinct neutralized blocks should not compare equal");
	CHECK(SharedStruct != OtherSharedStruct);
	INFO("Value comparison of two neutralized blocks should be well-defined and succeed via the sentinel");
	CHECK(SharedStruct.CompareStructValues(OtherSharedStruct));

	// neutralizing an already neutralized block is a safe no-op
	UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedStruct);
	INFO("Repeated neutralization should leave the block neutralized");
	CHECK(SharedStruct.IsNeutralized());
	INFO("Repeated neutralization should leave the block valid");
	CHECK(SharedStruct.IsValid());
}

TEST_CASE("Mass::SharedStruct::Neutralize::PayloadDestroyedExactlyOnce", "[Mass][SharedStruct]")
{
	constexpr int32 ProbeValue = 42;
	TSharedPtr<int32> Probe = MakeShared<int32>(ProbeValue);
	INFO("Initially only the test should reference the probe");
	CHECK(Probe.GetSharedReferenceCount() == 1);

	FSharedStruct SharedStruct = FSharedStruct::Make<FFragmentWithSharedPtr>();
	SharedStruct.Get<FFragmentWithSharedPtr>().Data = Probe;
	INFO("The payload should hold a reference to the probe");
	CHECK(Probe.GetSharedReferenceCount() == 2);

	FSharedStruct SecondHandle = SharedStruct;

	UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedStruct);
	INFO("The payload destructor should run at neutralization time, releasing the probe reference");
	CHECK(Probe.GetSharedReferenceCount() == 1);
	INFO("The second handle should observe the neutralized state");
	CHECK(SecondHandle.IsNeutralized());

	// releasing the remaining handles destroys the block through the sentinel - the payload destructor
	// must not run a second time
	SharedStruct.Reset();
	SecondHandle.Reset();
	INFO("Late handle destruction should not affect the probe's reference count");
	CHECK(Probe.GetSharedReferenceCount() == 1);
	INFO("The probe should remain intact after the block is destroyed");
	CHECK(*Probe == ProbeValue);
}

TEST_CASE("Mass::SharedStruct::Neutralize::ConstHandleLateDestruction", "[Mass][SharedStruct]")
{
	constexpr int32 ProbeValue = 7;
	TSharedPtr<int32> Probe = MakeShared<int32>(ProbeValue);

	FConstSharedStruct ConstSharedStruct;
	{
		FSharedStruct SetupStruct = FSharedStruct::Make<FFragmentWithSharedPtr>();
		SetupStruct.Get<FFragmentWithSharedPtr>().Data = Probe;
		ConstSharedStruct = SetupStruct;
	}
	// only the const handle keeps the block alive now
	INFO("The payload should hold a reference to the probe");
	CHECK(Probe.GetSharedReferenceCount() == 2);
	INFO("The const handle should not report as neutralized yet");
	CHECK_FALSE(ConstSharedStruct.IsNeutralized());

	UE::StructUtils::Private::NeutralizeSharedStructMemory(ConstSharedStruct);
	INFO("The const handle should report as neutralized");
	CHECK(ConstSharedStruct.IsNeutralized());
	INFO("The payload destructor should run at neutralization time");
	CHECK(Probe.GetSharedReferenceCount() == 1);
	INFO("GetMemory should keep returning a valid pointer after neutralization");
	CHECK(ConstSharedStruct.GetMemory() != nullptr);

	ConstSharedStruct.Reset();
	INFO("Destroying the block via the last const handle should be a no-op for the payload");
	CHECK(Probe.GetSharedReferenceCount() == 1);
	INFO("The probe should remain intact after the block is destroyed");
	CHECK(*Probe == ProbeValue);
}

TEST_CASE("Mass::SharedStruct::Neutralize::OverAlignedPayload", "[Mass][SharedStruct]")
{
	// FVector4 is 16-byte aligned, so the block's payload pointer moves once the block is retargeted to the
	// (empty, minimally aligned) sentinel; the new pointer must stay within the original allocation and point
	// at zeroed bytes. GetMemory aligns the block's payload member up to the payload's own alignment, and that
	// member does not start on an 8-byte boundary, so the pointer moves for any payload alignment above 4 -
	// which the static_assert below pins for this test's payload type. The block's field offsets are not
	// asserted: the engine treats the layout as platform-dependent and verifies the fit per block inside
	// NeutralizeStructMemory.
	static_assert(alignof(FVector4) > 4, "This test requires a payload type aligned above 4, so that the payload pointer moves on retarget");

	FSharedStruct SharedStruct = FSharedStruct::Make(FVector4(1., 2., 3., 4.));
	INFO("The created shared struct should be valid");
	REQUIRE(SharedStruct.IsValid());

	const int32 PayloadAlignment = SharedStruct.GetScriptStruct()->GetMinAlignment();
	INFO("The reflected payload alignment should match the C++ alignment");
	CHECK(PayloadAlignment == static_cast<int32>(alignof(FVector4)));
	const int32 PayloadSize = SharedStruct.GetScriptStruct()->GetStructureSize();

	const uint8* PreNeutralizeMemory = SharedStruct.GetMemory();
	INFO("Pre-neutralization payload pointer should honor the payload alignment");
	CHECK(IsAligned(PreNeutralizeMemory, PayloadAlignment));
	INFO("The stored value should match expectations");
	CHECK(SharedStruct.Get<FVector4>().X == 1.);

	UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedStruct);
	INFO("The block should report as neutralized");
	CHECK(SharedStruct.IsNeutralized());

	const uint8* PostNeutralizeMemory = SharedStruct.GetMemory();
	INFO("GetMemory should keep returning a valid pointer after neutralization");
	REQUIRE(PostNeutralizeMemory != nullptr);
	INFO("The post-neutralization pointer should not point past the original payload");
	CHECK(PostNeutralizeMemory <= PreNeutralizeMemory);
	INFO("The post-neutralization pointer should stay within one payload alignment of the original payload");
	CHECK((PreNeutralizeMemory - PostNeutralizeMemory) < PayloadAlignment);

	// everything from the new payload pointer through the end of the original payload has been zeroed,
	// including the original alignment padding; the scan is bounded by the reflected payload size captured
	// before neutralization
	bool bAllZeroed = true;
	for (const uint8* It = PostNeutralizeMemory, *End = PreNeutralizeMemory + PayloadSize; It < End; ++It)
	{
		bAllZeroed = bAllZeroed && (*It == 0);
	}
	INFO("The payload memory, including original alignment padding, should be zeroed");
	CHECK(bAllZeroed);
}

TEST_CASE("Mass::SharedStruct::Neutralize::SharedFragmentValuesHashCompare", "[Mass][SharedStruct]")
{
	constexpr int32 TestIntValue = 31;
	constexpr int32 TestConstIntValue = 63;

	FSharedStruct SharedFragment = FSharedStruct::Make<FTestSharedFragment_Int>(TestIntValue);
	FConstSharedStruct ConstSharedFragment = FConstSharedStruct::Make<FTestConstSharedFragment_Int>(TestConstIntValue);

	FMassArchetypeSharedFragmentValues Values;
	Values.Add(SharedFragment);
	Values.Add(ConstSharedFragment);
	Values.Sort();

	FMassArchetypeSharedFragmentValues ValuesCopy = Values;

	const uint32 HashBefore = Values.CalculateHash();
	INFO("Hashing the sorted collection should produce a non-zero hash");
	CHECK(HashBefore != 0u);

	UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedFragment);
	UE::StructUtils::Private::NeutralizeSharedStructMemory(ConstSharedFragment);

	// hashable: the hash is identity-based - each entry contributes PointerHash of its payload pointer. Both
	// payload types here are aligned to at most 4 bytes, which the block's payload member already satisfies, so
	// the pointer doesn't move when the block gets retargeted to the alignment-1 sentinel and the hash is
	// guaranteed to survive neutralization.
	static_assert(alignof(FTestSharedFragment_Int) <= 4 && alignof(FTestConstSharedFragment_Int) <= 4
		, "The hash-stability assertion below relies on payload pointers not moving on neutralization");
	const uint32 HashAfter = Values.CalculateHash();
	INFO("Neutralization should not change the identity-based hash");
	CHECK(HashAfter == HashBefore);
	INFO("Collections sharing the same neutralized blocks should hash identically");
	CHECK(ValuesCopy.CalculateHash() == HashAfter);

	// comparable: value comparison against a collection sharing the same blocks succeeds via the sentinel
	INFO("Collections sharing the same neutralized blocks should have the same values");
	CHECK(Values.HasSameValues(ValuesCopy));

#if WITH_STRUCTUTILS_DEBUG
	// bitset-level sentinel handling: probing composition bitsets with a neutralized entry's reported type
	// gets the neutral answer silently - no inheritance ensure, no state change. Gated the same way as the
	// runtime inheritance checks the sentinel handling short-circuits.
	const UScriptStruct* SentinelType = SharedFragment.GetScriptStruct();
	INFO("A neutralized entry should report the sentinel as its type");
	CHECK(SentinelType == FNeutralizedStructSentinel::StaticStruct());

	FMassElementBitSet BitSet;
	BitSet.Add(FTestSharedFragment_Int::StaticStruct());
	const int32 StoredTypesCount = BitSet.CountStoredTypes();

	INFO("Contains should silently report the sentinel as not contained");
	CHECK_FALSE(BitSet.Contains(SentinelType));
	INFO("GetTypeIndex should silently yield INDEX_NONE for the sentinel");
	CHECK(FMassElementBitSet::GetTypeIndex(SentinelType) == (int32)INDEX_NONE);

	BitSet.Add(SentinelType);
	INFO("Add should be a silent no-op for the sentinel");
	CHECK(BitSet.CountStoredTypes() == StoredTypesCount);
	BitSet.Remove(SentinelType);
	INFO("Remove should be a silent no-op for the sentinel");
	CHECK(BitSet.CountStoredTypes() == StoredTypesCount);
	INFO("The original type's bit should survive the sentinel no-ops");
	CHECK(BitSet.Contains(FTestSharedFragment_Int::StaticStruct()));
#endif // WITH_STRUCTUTILS_DEBUG
}

TEST_CASE("Mass::SharedStruct::Neutralize::GCReferenceRelease", "[Mass][SharedStruct]")
{
	// an unrooted transient object, kept alive solely through the shared struct payload's reflected reference,
	// observed via a weak pointer (the raw stack pointer is invisible to the garbage collector)
	// any concrete, unrooted UObject works as the GC target; UObject itself is abstract for construction
	UObject* Target = NewObject<UMassLLTSharedStructHolder>(GetTransientPackage());
	INFO("The reference target got created");
	REQUIRE(Target != nullptr);
	TWeakObjectPtr<UObject> TargetWeak = Target;

	// the holder makes the shared struct memory reachable by the garbage collector; the strong pointer keeps
	// the holder alive for the duration of the test
	TStrongObjectPtr<UMassLLTSharedStructHolder> Holder(NewObject<UMassLLTSharedStructHolder>(GetTransientPackage()));
	INFO("The holder got created");
	REQUIRE(Holder.IsValid());

	Holder->SharedStruct = FSharedStruct::Make<FTestSharedFragment_ObjectRef>();
	Holder->SharedStruct.Get<FTestSharedFragment_ObjectRef>().Value = Target;
	Holder->ConstSharedStruct = Holder->SharedStruct;
	Target = nullptr;

	// while the block is live, reachability analysis walks the payload type's properties and reports the reference
	CollectGarbage(RF_NoFlags);
	INFO("The payload-referenced object survives GC while the block is live");
	CHECK(TargetWeak.IsValid());

	UE::StructUtils::Private::NeutralizeSharedStructMemory(Holder->SharedStruct);
	INFO("The mutable handle reports as neutralized");
	CHECK(Holder->SharedStruct.IsNeutralized());
	INFO("The const handle sharing the block reports as neutralized");
	CHECK(Holder->ConstSharedStruct.IsNeutralized());

	// the block now reports the property-less sentinel as its type, so the payload's reference is gone from
	// the garbage collector's view and the target has no referencers left
	CollectGarbage(RF_NoFlags);
	INFO("The previously referenced object gets collected once the block is neutralized");
	CHECK_FALSE(TargetWeak.IsValid());
	INFO("The mutable handle stays valid through the post-neutralization GC");
	CHECK(Holder->SharedStruct.IsValid());
	INFO("The const handle stays valid through the post-neutralization GC");
	CHECK(Holder->ConstSharedStruct.IsValid());
	INFO("The block stays neutralized through the post-neutralization GC");
	CHECK(Holder->SharedStruct.IsNeutralized());

	Holder->SharedStruct.Reset();
	Holder->ConstSharedStruct.Reset();
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
