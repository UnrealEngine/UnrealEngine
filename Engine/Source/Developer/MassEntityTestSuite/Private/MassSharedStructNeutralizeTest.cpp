// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MassEntityTestTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Misc/AssertionMacros.h"
#include "StructUtils/SharedStruct.h"
#include "StructUtils/StructUtilsMacros.h"
#include "Templates/AlignmentTemplates.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "MassTest"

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

namespace FMassSharedStructNeutralizeTest
{

struct FNeutralize_RoundTrip : FAITestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 TestIntValue = 31;

		// an empty instance is not neutralized and neutralizing it is a safe no-op
		FSharedStruct EmptyStruct;
		AITEST_FALSE("An empty FSharedStruct should not report as neutralized", EmptyStruct.IsNeutralized());
		UE::StructUtils::Private::NeutralizeSharedStructMemory(EmptyStruct);
		AITEST_FALSE("Neutralizing an empty FSharedStruct should be a no-op", EmptyStruct.IsNeutralized());

		FSharedStruct SharedStruct = FSharedStruct::Make<FTestSharedFragment_Int>(TestIntValue);
		FSharedStruct SharedStructCopy = SharedStruct;
		FConstSharedStruct ConstView = SharedStruct;

		AITEST_FALSE("A freshly created shared struct should not report as neutralized", SharedStruct.IsNeutralized());
		AITEST_FALSE("A const view of a live block should not report as neutralized", ConstView.IsNeutralized());

		UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedStruct);

		AITEST_TRUE("The neutralized handle should report as neutralized", SharedStruct.IsNeutralized());
		AITEST_TRUE("A copied handle to the same block should report as neutralized", SharedStructCopy.IsNeutralized());
		AITEST_TRUE("A const view of the same block should report as neutralized", ConstView.IsNeutralized());

		AITEST_EQUAL("A neutralized block should report the sentinel as its type"
			, SharedStruct.GetScriptStruct(), FNeutralizedStructSentinel::StaticStruct());
		AITEST_TRUE("A neutralized block should still be valid (non-null type and memory)", SharedStruct.IsValid());
		AITEST_NOT_NULL("GetMemory should keep returning a valid pointer after neutralization", SharedStruct.GetMemory());
		AITEST_NULL("Typed access via the original type should fail after neutralization"
			, SharedStruct.GetPtr<FTestSharedFragment_Int>());

		// handle-level equality stays consistent: all handles observe the same block
		AITEST_TRUE("Handles to the same neutralized block should compare equal", SharedStruct == SharedStructCopy);
		AITEST_TRUE("Value comparison of handles to the same neutralized block should succeed"
			, SharedStruct.CompareStructValues(SharedStructCopy));

		// two independently neutralized blocks share the sentinel type but remain distinct instances
		FSharedStruct OtherSharedStruct = FSharedStruct::Make<FTestSharedFragment_Int>(TestIntValue);
		UE::StructUtils::Private::NeutralizeSharedStructMemory(OtherSharedStruct);
		AITEST_TRUE("Two distinct neutralized blocks should not compare equal", SharedStruct != OtherSharedStruct);
		AITEST_TRUE("Value comparison of two neutralized blocks should be well-defined and succeed via the sentinel"
			, SharedStruct.CompareStructValues(OtherSharedStruct));

		// neutralizing an already neutralized block is a safe no-op
		UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedStruct);
		AITEST_TRUE("Repeated neutralization should leave the block neutralized", SharedStruct.IsNeutralized());
		AITEST_TRUE("Repeated neutralization should leave the block valid", SharedStruct.IsValid());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FNeutralize_RoundTrip, "System.Mass.SharedStruct.Neutralize.RoundTrip");

struct FNeutralize_PayloadDestroyedExactlyOnce : FAITestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 ProbeValue = 42;
		TSharedPtr<int32> Probe = MakeShared<int32>(ProbeValue);
		AITEST_EQUAL("Initially only the test should reference the probe", Probe.GetSharedReferenceCount(), 1);

		FSharedStruct SharedStruct = FSharedStruct::Make<FFragmentWithSharedPtr>();
		SharedStruct.Get<FFragmentWithSharedPtr>().Data = Probe;
		AITEST_EQUAL("The payload should hold a reference to the probe", Probe.GetSharedReferenceCount(), 2);

		FSharedStruct SecondHandle = SharedStruct;

		UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedStruct);
		AITEST_EQUAL("The payload destructor should run at neutralization time, releasing the probe reference"
			, Probe.GetSharedReferenceCount(), 1);
		AITEST_TRUE("The second handle should observe the neutralized state", SecondHandle.IsNeutralized());

		// releasing the remaining handles destroys the block through the sentinel - the payload destructor
		// must not run a second time
		SharedStruct.Reset();
		SecondHandle.Reset();
		AITEST_EQUAL("Late handle destruction should not affect the probe's reference count"
			, Probe.GetSharedReferenceCount(), 1);
		AITEST_EQUAL("The probe should remain intact after the block is destroyed", *Probe, ProbeValue);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FNeutralize_PayloadDestroyedExactlyOnce, "System.Mass.SharedStruct.Neutralize.PayloadDestroyedExactlyOnce");

struct FNeutralize_ConstHandleLateDestruction : FAITestBase
{
	virtual bool InstantTest() override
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
		AITEST_EQUAL("The payload should hold a reference to the probe", Probe.GetSharedReferenceCount(), 2);
		AITEST_FALSE("The const handle should not report as neutralized yet", ConstSharedStruct.IsNeutralized());

		UE::StructUtils::Private::NeutralizeSharedStructMemory(ConstSharedStruct);
		AITEST_TRUE("The const handle should report as neutralized", ConstSharedStruct.IsNeutralized());
		AITEST_EQUAL("The payload destructor should run at neutralization time", Probe.GetSharedReferenceCount(), 1);
		AITEST_NOT_NULL("GetMemory should keep returning a valid pointer after neutralization", ConstSharedStruct.GetMemory());

		ConstSharedStruct.Reset();
		AITEST_EQUAL("Destroying the block via the last const handle should be a no-op for the payload"
			, Probe.GetSharedReferenceCount(), 1);
		AITEST_EQUAL("The probe should remain intact after the block is destroyed", *Probe, ProbeValue);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FNeutralize_ConstHandleLateDestruction, "System.Mass.SharedStruct.Neutralize.ConstHandleLateDestruction");

struct FNeutralize_OverAlignedPayload : FAITestBase
{
	virtual bool InstantTest() override
	{
		// FVector4 is 16-byte aligned, so the block's payload pointer moves once the block is retargeted to the
		// (empty, minimally aligned) sentinel; the new pointer must stay within the original allocation and point
		// at zeroed bytes. The payload trails an 8-byte type pointer and a 4-byte atomic pass counter, placing it
		// at offset 12, so the pointer moves for any payload alignment above 4.
		static_assert(alignof(FVector4) > 4, "This test requires a payload type aligned above 4, so that the payload pointer moves on retarget");

		FSharedStruct SharedStruct = FSharedStruct::Make(FVector4(1., 2., 3., 4.));
		AITEST_TRUE("The created shared struct should be valid", SharedStruct.IsValid());

		const int32 PayloadAlignment = SharedStruct.GetScriptStruct()->GetMinAlignment();
		AITEST_EQUAL("The reflected payload alignment should match the C++ alignment", PayloadAlignment, static_cast<int32>(alignof(FVector4)));
		const int32 PayloadSize = SharedStruct.GetScriptStruct()->GetStructureSize();

		const uint8* PreNeutralizeMemory = SharedStruct.GetMemory();
		AITEST_TRUE("Pre-neutralization payload pointer should honor the payload alignment"
			, IsAligned(PreNeutralizeMemory, PayloadAlignment));
		AITEST_EQUAL("The stored value should match expectations", SharedStruct.Get<FVector4>().X, 1.);

		UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedStruct);
		AITEST_TRUE("The block should report as neutralized", SharedStruct.IsNeutralized());

		const uint8* PostNeutralizeMemory = SharedStruct.GetMemory();
		AITEST_NOT_NULL("GetMemory should keep returning a valid pointer after neutralization", PostNeutralizeMemory);
		AITEST_TRUE("The post-neutralization pointer should not point past the original payload"
			, PostNeutralizeMemory <= PreNeutralizeMemory);
		AITEST_TRUE("The post-neutralization pointer should stay within one payload alignment of the original payload"
			, (PreNeutralizeMemory - PostNeutralizeMemory) < PayloadAlignment);

		// everything from the new payload pointer through the end of the original payload has been zeroed,
		// including the original alignment padding; the scan is bounded by the reflected payload size captured
		// before neutralization
		bool bAllZeroed = true;
		for (const uint8* It = PostNeutralizeMemory, *End = PreNeutralizeMemory + PayloadSize; It < End; ++It)
		{
			bAllZeroed = bAllZeroed && (*It == 0);
		}
		AITEST_TRUE("The payload memory, including original alignment padding, should be zeroed", bAllZeroed);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FNeutralize_OverAlignedPayload, "System.Mass.SharedStruct.Neutralize.OverAlignedPayload");

struct FNeutralize_SharedFragmentValuesHashCompare : FAITestBase
{
	virtual bool InstantTest() override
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
		AITEST_NOT_EQUAL("Hashing the sorted collection should produce a non-zero hash", HashBefore, 0u);

		UE::StructUtils::Private::NeutralizeSharedStructMemory(SharedFragment);
		UE::StructUtils::Private::NeutralizeSharedStructMemory(ConstSharedFragment);

		// hashable: the hash is identity-based - each entry contributes PointerHash of its payload pointer. Both
		// payload types here are aligned to at most 4 bytes, so the payload pointer (at offset 12 within the block,
		// already suitably aligned) doesn't move when the block gets retargeted to the alignment-1 sentinel, and
		// the hash is guaranteed to survive neutralization.
		static_assert(alignof(FTestSharedFragment_Int) <= 4 && alignof(FTestConstSharedFragment_Int) <= 4
			, "The hash-stability assertion below relies on payload pointers not moving on neutralization");
		const uint32 HashAfter = Values.CalculateHash();
		AITEST_EQUAL("Neutralization should not change the identity-based hash", HashAfter, HashBefore);
		AITEST_EQUAL("Collections sharing the same neutralized blocks should hash identically"
			, ValuesCopy.CalculateHash(), HashAfter);

		// comparable: value comparison against a collection sharing the same blocks succeeds via the sentinel
		AITEST_TRUE("Collections sharing the same neutralized blocks should have the same values"
			, Values.HasSameValues(ValuesCopy));

#if WITH_STRUCTUTILS_DEBUG
		// bitset-level sentinel handling: probing composition bitsets with a neutralized entry's reported type
		// gets the neutral answer silently - no inheritance ensure, no state change. Gated the same way as the
		// runtime inheritance checks the sentinel handling short-circuits.
		const UScriptStruct* SentinelType = SharedFragment.GetScriptStruct();
		AITEST_EQUAL("A neutralized entry should report the sentinel as its type"
			, SentinelType, FNeutralizedStructSentinel::StaticStruct());

		FMassElementBitSet BitSet;
		BitSet.Add(FTestSharedFragment_Int::StaticStruct());
		const int32 StoredTypesCount = BitSet.CountStoredTypes();

		AITEST_FALSE("Contains should silently report the sentinel as not contained", BitSet.Contains(SentinelType));
		AITEST_EQUAL("GetTypeIndex should silently yield INDEX_NONE for the sentinel"
			, FMassElementBitSet::GetTypeIndex(SentinelType), (int32)INDEX_NONE);

		BitSet.Add(SentinelType);
		AITEST_EQUAL("Add should be a silent no-op for the sentinel", BitSet.CountStoredTypes(), StoredTypesCount);
		BitSet.Remove(SentinelType);
		AITEST_EQUAL("Remove should be a silent no-op for the sentinel", BitSet.CountStoredTypes(), StoredTypesCount);
		AITEST_TRUE("The original type's bit should survive the sentinel no-ops"
			, BitSet.Contains(FTestSharedFragment_Int::StaticStruct()));
#endif // WITH_STRUCTUTILS_DEBUG

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FNeutralize_SharedFragmentValuesHashCompare, "System.Mass.SharedStruct.Neutralize.SharedFragmentValuesHashCompare");

struct FNeutralize_GCReferenceRelease : FAITestBase
{
	virtual bool InstantTest() override
	{
		// an unrooted transient object, kept alive solely through the shared struct payload's reflected reference,
		// observed via a weak pointer (the raw stack pointer is invisible to the garbage collector)
		// any concrete, unrooted UObject works as the GC target; UObject itself is abstract for construction
		UObject* Target = NewObject<UMassTestSharedStructHolder>(GetTransientPackage());
		AITEST_NOT_NULL("The reference target got created", Target);
		TWeakObjectPtr<UObject> TargetWeak = Target;

		// the holder makes the shared struct memory reachable by the garbage collector; the fixture keeps the
		// holder rooted until TearDown
		UMassTestSharedStructHolder* Holder = NewObject<UMassTestSharedStructHolder>(GetTransientPackage());
		AITEST_NOT_NULL("The holder got created", Holder);
		AddAutoDestroyObject(*Holder);

		Holder->SharedStruct = FSharedStruct::Make<FTestSharedFragment_ObjectRef>();
		Holder->SharedStruct.Get<FTestSharedFragment_ObjectRef>().Value = Target;
		Holder->ConstSharedStruct = Holder->SharedStruct;
		Target = nullptr;

		// while the block is live, reachability analysis walks the payload type's properties and reports the reference
		CollectGarbage(RF_NoFlags);
		AITEST_TRUE("The payload-referenced object survives GC while the block is live", TargetWeak.IsValid());

		UE::StructUtils::Private::NeutralizeSharedStructMemory(Holder->SharedStruct);
		AITEST_TRUE("The mutable handle reports as neutralized", Holder->SharedStruct.IsNeutralized());
		AITEST_TRUE("The const handle sharing the block reports as neutralized", Holder->ConstSharedStruct.IsNeutralized());

		// the block now reports the property-less sentinel as its type, so the payload's reference is gone from
		// the garbage collector's view and the target has no referencers left
		CollectGarbage(RF_NoFlags);
		AITEST_FALSE("The previously referenced object gets collected once the block is neutralized", TargetWeak.IsValid());
		AITEST_TRUE("The mutable handle stays valid through the post-neutralization GC", Holder->SharedStruct.IsValid());
		AITEST_TRUE("The const handle stays valid through the post-neutralization GC", Holder->ConstSharedStruct.IsValid());
		AITEST_TRUE("The block stays neutralized through the post-neutralization GC", Holder->SharedStruct.IsNeutralized());

		Holder->SharedStruct.Reset();
		Holder->ConstSharedStruct.Reset();

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FNeutralize_GCReferenceRelease, "System.Mass.SharedStruct.Neutralize.GCReferenceRelease");

} // namespace FMassSharedStructNeutralizeTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
