// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StructUtils/StructTypeBitSet.h"
#include "StructUtilsTestTypes.h"

#if WITH_STRUCTUTILS_DEBUG

#define LOCTEXT_NAMESPACE "StructUtilsTests"

DECLARE_STRUCTTYPEBITSET(FTestStructBaseBitSet, FTestStructSimpleBase);
DEFINE_TYPEBITSET(FTestStructBaseBitSet);

namespace FStructTypeBitSetTests
{
/**
 * A hand-rolled tracker provider backing the raw-bit-manipulation test bitsets (TTestStructBitSet below). Distinct
 * from FTestStructBaseBitSetStructTrackerWrapper, the provider DECLARE_STRUCTTYPEBITSET generates for
 * FTestStructBaseBitSet at the top of the file - the two register types into separate registries.
 */
struct FTestRawBitSetStructTracker
{
	static FStructTracker StructTracker;
};
FStructTracker FTestRawBitSetStructTracker::StructTracker([](){return FTestStructSimpleBase::StaticStruct();});

/** Inline allocation size used by the custom-sized test bitsets, twice the default. */
constexpr int32 TestSizedBitSetNumInlineWords = UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE * 2;

/**
 * A test-utility extension of TStructTypeBitSet exposing raw bit manipulation, parameterized on the inline
 * allocation size so the same helpers serve the default-sized and custom-sized bitsets. All instantiations
 * share the same tracker, and thus type indices.
 */
template<int32 NumInlineWords>
struct TTestStructBitSet : public TStructTypeBitSet<FTestStructSimple, FTestRawBitSetStructTracker, UScriptStruct, NumInlineWords>
{
	using Super = TStructTypeBitSet<FTestStructSimple, FTestRawBitSetStructTracker, UScriptStruct, NumInlineWords>;
	TTestStructBitSet() = default;
	TTestStructBitSet(const Super& Other)
		: Super(Other)
	{
	}

	void AddBit(const int32 Index)
	{
		this->DebugGetMutableStructTypesBitArray().PadToNum(Index + 1, false);
		this->DebugGetMutableStructTypesBitArray()[Index] = true;
	}

	void RemoveBit(const int32 Index)
	{
		this->DebugGetMutableStructTypesBitArray()[Index] = false;
	}

	bool TestBit(const int32 Index) const
	{
		return Index >= 0 && Index < this->DebugGetStructTypesBitArray().Num() && this->DebugGetStructTypesBitArray()[Index];
	}

	using Super::DebugGetStructTypesBitArray;
};

using FTestStructBitSet = TTestStructBitSet<UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE>;
using FTestSizedStructBitSet = TTestStructBitSet<TestSizedBitSetNumInlineWords>;

// The bitsets differ from each other only by their containers' inline capacity: neither the bitset types nor the
// test extension add any members. Expressed against the containers rather than by word-count arithmetic, since
// the container size is not linear in the word count (the inline data gets padded to the allocator's alignment).
static_assert(sizeof(FTestStructBitSet) == sizeof(FStructTypeBitSet::FBitSetContainer)
	, "The test bitset is expected to add no members over its container");
static_assert(sizeof(FTestSizedStructBitSet) == sizeof(FStructTypeBitSet::TBitSetContainer<TestSizedBitSetNumInlineWords>)
	, "The sized test bitset is expected to add no members over its container");

struct FStructUtilsTest_BitSetEquivalence : FAITestBase
{
	virtual bool InstantTest() override
	{
		FTestStructBitSet CollectionA;
		FTestStructBitSet CollectionB;

		AITEST_TRUE("Empty collections are equivalent", CollectionA.IsEquivalent(CollectionB));
		AITEST_TRUE("Equivalence check is commutative", CollectionA.IsEquivalent(CollectionB) == CollectionB.IsEquivalent(CollectionA));

		CollectionA.AddBit(1);
		AITEST_FALSE("Given collections are not equivalent", CollectionA.IsEquivalent(CollectionB));
		AITEST_TRUE("Equivalence check is commutative", CollectionA.IsEquivalent(CollectionB) == CollectionB.IsEquivalent(CollectionA));

		CollectionB.AddBit(1);
		AITEST_TRUE("Given collections are equivalent", CollectionA.IsEquivalent(CollectionB));
		AITEST_TRUE("Equivalence check is commutative", CollectionA.IsEquivalent(CollectionB) == CollectionB.IsEquivalent(CollectionA));

		CollectionA.AddBit(124);
		AITEST_FALSE("Given collections are not equivalent", CollectionA.IsEquivalent(CollectionB));
		AITEST_TRUE("Equivalence check is commutative", CollectionA.IsEquivalent(CollectionB) == CollectionB.IsEquivalent(CollectionA));

		CollectionA.RemoveBit(124);
		AITEST_TRUE("Given collections are equivalent", CollectionA.IsEquivalent(CollectionB));
		AITEST_TRUE("Equivalence check is commutative", CollectionA.IsEquivalent(CollectionB) == CollectionB.IsEquivalent(CollectionA));

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetEquivalence, "System.StructUtils.BitSet.Equivalence");

struct FStructUtilsTest_BitSetEmptiness : FAITestBase
{
	virtual bool InstantTest() override
	{
		FTestStructBitSet Collection;

		AITEST_TRUE("New collection is empty", Collection.IsEmpty());
				
		Collection.AddBit(125);
		AITEST_FALSE("Extended collection is not empty", Collection.IsEmpty());
		
		Collection.RemoveBit(125);
		AITEST_TRUE("Removing the remote bit should make the collection empty again", Collection.IsEmpty());

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetEmptiness, "System.StructUtils.BitSet.Emptiness");

struct FStructUtilsTest_BitSetComparison : FAITestBase
{
	virtual bool InstantTest() override
	{
		FTestStructBitSet CollectionA;
		FTestStructBitSet CollectionNone;
		FTestStructBitSet CollectionAll;
		FTestStructBitSet CollectionSome;

		CollectionA.AddBit(1);
		CollectionA.AddBit(32);
		CollectionSome = CollectionA;
		CollectionSome.AddBit(111);

		CollectionA.AddBit(65);
		CollectionAll = CollectionA;

		CollectionA.AddBit(76);

		CollectionNone.AddBit(2);
		CollectionNone.AddBit(77);

		AITEST_TRUE("Given collection should confirm it has all its element", CollectionA.HasAll(CollectionA));
		AITEST_TRUE("CollectionA has all the elements indicated by CollectionAll set", CollectionA.HasAll(CollectionAll));
		AITEST_FALSE("HasAll is not commutative", CollectionAll.HasAll(CollectionA));

		AITEST_TRUE("CollectionA has none of the elements stored in CollectionNone", CollectionA.HasNone(CollectionNone));
		AITEST_TRUE("HasNone is commutative", CollectionNone.HasNone(CollectionA));

		AITEST_TRUE("", CollectionA.HasAny(CollectionSome));
		AITEST_TRUE("HasAny is commutative", CollectionSome.HasAny(CollectionA));

		FTestStructBitSet CollectionEmpty;
		AITEST_NOT_EQUAL("Empty bitset is not equal to non-empty", CollectionEmpty, CollectionNone);

		FTestStructBitSet CollectionEmptied = CollectionNone;
		CollectionEmptied.RemoveBit(2);
		CollectionEmptied.RemoveBit(77);
		AITEST_EQUAL("Empty bitset is equal to an emptied one", CollectionEmpty, CollectionEmptied);

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetComparison, "System.StructUtils.BitSet.Comparison");

struct FStructUtilsTest_BitSetSubtraction : FAITestBase
{
	virtual bool InstantTest() override
	{
		constexpr int TotalBits = 60;
		constexpr int BitsToClear = 40;

		FTestStructBitSet CollectionA;
		FTestStructBitSet CollectionB;
		
		for (int i = 0; i < TotalBits; ++i)
		{
			CollectionA.AddBit(i);
		}
		for (int i = 0; i < BitsToClear; ++i)
		{
			CollectionB.AddBit(i);
		}
		
		FTestStructBitSet CollectionC = CollectionA - CollectionB;

		for (int i = 0; i < BitsToClear; ++i)
		{
			AITEST_FALSE("Testing expected bit cleared", CollectionC.TestBit(i));
		}
		for (int i = BitsToClear; i < TotalBits; ++i)
		{
			AITEST_TRUE("Testing expected bit remaining", CollectionC.TestBit(i));
		}

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetSubtraction, "System.StructUtils.BitSet.Subtraction");

struct FStructUtilsTest_BitSetOverlap : FAITestBase
{
	virtual bool InstantTest() override
	{
		constexpr int BitsACount = 40;
		constexpr int OverlapBitsCount = 10;
		constexpr int BitsBCount = 30;

		FTestStructBitSet CollectionA;
		FTestStructBitSet CollectionB;

		for (int i = 0; i < BitsACount; ++i)
		{
			CollectionA.AddBit(i);
		}
		for (int i = 0; i < BitsBCount; ++i)
		{
			CollectionB.AddBit(BitsACount - OverlapBitsCount + i);
		}

		FTestStructBitSet CollectionC = CollectionA & CollectionB;
		FTestStructBitSet CollectionD = CollectionB & CollectionA;

		AITEST_TRUE("Overlap operator is commutative", CollectionC.IsEquivalent(CollectionD));

		int j = 0;
		for (int i = 0; i < BitsACount - OverlapBitsCount; ++i, ++j)
		{
			AITEST_FALSE("Testing not-overlapping bits", CollectionC.TestBit(j));
		}
		for (int i = 0; i < OverlapBitsCount; ++i, ++j)
		{
			AITEST_TRUE("Testing overlapping bits", CollectionC.TestBit(j));
		}
		for (int i = 0; i < BitsBCount - OverlapBitsCount; ++i, ++j)
		{
			AITEST_FALSE("Testing remaining non-overlapping bits", CollectionC.TestBit(j));
		}

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetOverlap, "System.StructUtils.BitSet.Overlap");

struct FStructUtilsTest_BitSetHash : FAITestBase
{
	virtual bool InstantTest() override
	{
		FTestStructBitSet EmptyCollection;
		FTestStructBitSet CollectionA;
		FTestStructBitSet CollectionB;

		CollectionA.AddBit(9);
		CollectionB.AddBit(9);
		CollectionB.AddBit(1024);

		const uint32 HashA = GetTypeHash(CollectionA);
		const uint32 HashB = GetTypeHash(CollectionB);

		AITEST_NOT_EQUAL("Two distinct bit sets should have distinct hashes", HashA, HashB);

		CollectionB.RemoveBit(1024);
		const uint32 HashB2 = GetTypeHash(CollectionB);
		AITEST_EQUAL("Two bit sets of the same composition should have have identical hashes", HashA, HashB2);
				
		CollectionB.RemoveBit(9);
		const uint32 HashEmpty = GetTypeHash(EmptyCollection);
		const uint32 HashEmptyB = GetTypeHash(CollectionB);
		AITEST_EQUAL("An emptied bit set needs to have the same hash as an empty bit set", HashEmpty, HashEmptyB);

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetHash, "System.StructUtils.BitSet.Hash");

struct FStructUtilsTest_CompileTimeBitSet : FAITestBase
{
	virtual bool InstantTest() override
	{
		FTestStructBaseBitSet::DebugResetStructTypeMappingInfo();

		FTestStructBaseBitSet BitSet1 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple1>();
		FTestStructBaseBitSet BitSet3 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple3>();
		FTestStructBaseBitSet BitSet5 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple5>();
		FTestStructBaseBitSet BitSet4 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple4>();
		FTestStructBaseBitSet BitSet2 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple2>();
		FTestStructBaseBitSet BitSet6 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple6>();
		FTestStructBaseBitSet BitSet7 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple7>();

		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet1.IsEquivalent(BitSet2));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet1.IsEquivalent(BitSet5));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet2.IsEquivalent(BitSet1));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet2.IsEquivalent(BitSet5));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet5.IsEquivalent(BitSet1));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet5.IsEquivalent(BitSet2));
		
		FTestStructBaseBitSet BitSet15;
		BitSet15.Add<FTestStructSimple1>();
		BitSet15.Add<FTestStructSimple5>();
		AITEST_TRUE("BitSets created for a list of types should be equivalent to the combination of BitSets to individual types", BitSet15.IsEquivalent(BitSet1 | BitSet5));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet2));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet3));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet4));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet6));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet7));

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_CompileTimeBitSet, "System.StructUtils.BitSet.CompileTime");

struct FStructUtilsTest_CompileTimeBitSetReversed : FAITestBase
{
	virtual bool InstantTest() override
	{
		FTestStructBaseBitSet::DebugResetStructTypeMappingInfo();

		FTestStructBaseBitSet BitSet15;
		BitSet15.Add<FTestStructSimple1>();
		BitSet15.Add<FTestStructSimple5>();

		FTestStructBaseBitSet BitSet1 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple1>();
		FTestStructBaseBitSet BitSet3 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple3>();
		FTestStructBaseBitSet BitSet5 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple5>();
		FTestStructBaseBitSet BitSet4 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple4>();
		FTestStructBaseBitSet BitSet2 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple2>();
		FTestStructBaseBitSet BitSet6 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple6>();
		FTestStructBaseBitSet BitSet7 = FTestStructBaseBitSet::GetTypeBitSet<FTestStructSimple7>();

		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet1.IsEquivalent(BitSet2));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet1.IsEquivalent(BitSet5));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet2.IsEquivalent(BitSet1));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet2.IsEquivalent(BitSet5));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet5.IsEquivalent(BitSet1));
		AITEST_FALSE("BitSets created for different types should not be equivalent", BitSet5.IsEquivalent(BitSet2));
		
		AITEST_TRUE("BitSets created for a list of types should be equivalent to the combination of BitSets to individual types", BitSet15.IsEquivalent(BitSet1 | BitSet5));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet2));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet3));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet4));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet6));
		AITEST_FALSE("BitSets created for a list of types should not contain bit for other types", BitSet15.HasAny(BitSet7));

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_CompileTimeBitSetReversed, "System.StructUtils.BitSet.CompileTime_Reversed");

struct FStructUtilsTest_BitSetIndexIteratorBase : FAITestBase
{
	TArray<int32> Indices;
	FTestStructBitSet BitSet;
	bool bValue = true;

	FStructUtilsTest_BitSetIndexIteratorBase()
		: Indices({ 0, 3, 9, 230 })
	{}

	virtual bool SetUp() override
	{
		for (int32 Index : Indices)
		{
			BitSet.AddBit(Index);
		}
		return FAITestBase::SetUp();
	}

	virtual bool InstantTest() override
	{
		int32 i = 0;
		for (auto It = BitSet.GetIndexIterator(/*bValue=*/bValue); It; ++It, ++i)
		{
			AITEST_EQUAL("Indices fetched by FIndexIterator need to reflect Bitset\'s contents", Indices[i], *It);
		}
		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetIndexIteratorBase, "System.StructUtils.BitSet.IndexIterator.Base");

struct FStructUtilsTest_BitSetIndexIteratorEmpty : FStructUtilsTest_BitSetIndexIteratorBase
{
	FStructUtilsTest_BitSetIndexIteratorEmpty()
	{
		Indices = {};
	}
};
IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetIndexIteratorEmpty, "System.StructUtils.BitSet.IndexIterator.Empty");

struct FStructUtilsTest_BitSetIndexIteratorTrailingFalse : FStructUtilsTest_BitSetIndexIteratorBase
{
	virtual bool SetUp() override
	{
		Indices.Sort();
		for (int32 Index : Indices)
		{
			BitSet.AddBit(Index);
		}
		const int32 TrailingFalseBitIndex = Indices.Last() + 1;
		BitSet.AddBit(TrailingFalseBitIndex);
		BitSet.RemoveBit(TrailingFalseBitIndex);

		return FAITestBase::SetUp();
	}
};
IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetIndexIteratorTrailingFalse, "System.StructUtils.BitSet.IndexIterator.TrailingFalse");

struct FStructUtilsTest_BitSetIndexIteratorBeginningFalse : FStructUtilsTest_BitSetIndexIteratorBase
{
	virtual bool SetUp() override
	{
		Indices.Sort();
		for (int32 Index : Indices)
		{
			BitSet.AddBit(Index);
		}
		BitSet.RemoveBit(Indices[0]);
		Indices.RemoveAt(0);

		return FAITestBase::SetUp();
	}
};
IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_BitSetIndexIteratorBeginningFalse, "System.StructUtils.BitSet.IndexIterator.BeginningFalse");

struct FStructUtilsTest_SizedBitSetOperations : FAITestBase
{
	virtual bool InstantTest() override
	{
		FTestSizedStructBitSet CollectionA;
		FTestSizedStructBitSet CollectionB;

		AITEST_TRUE("New collection is empty", CollectionA.IsEmpty());
		AITEST_TRUE("Empty collections are equivalent", CollectionA.IsEquivalent(CollectionB));

		// exercise bits beyond the sized inline capacity as well as within it
		const int32 BeyondInlineCapacityIndex = TestSizedBitSetNumInlineWords * NumBitsPerDWORD + 5;
		CollectionA.AddBit(1);
		CollectionA.AddBit(BeyondInlineCapacityIndex);
		AITEST_FALSE("Collections differing in high bits are not equivalent", CollectionA.IsEquivalent(CollectionB));

		CollectionB.AddBit(1);
		AITEST_TRUE("Collections sharing only low bits overlap", CollectionA.HasAny(CollectionB));
		AITEST_TRUE("A superset contains its subset", CollectionA.HasAll(CollectionB));
		AITEST_FALSE("A subset does not contain its superset", CollectionB.HasAll(CollectionA));

		FTestSizedStructBitSet CollectionC = CollectionA - CollectionB;
		AITEST_FALSE("Subtraction cleared the shared bit", CollectionC.TestBit(1));
		AITEST_TRUE("Subtraction kept the unshared high bit", CollectionC.TestBit(BeyondInlineCapacityIndex));

		FTestSizedStructBitSet CollectionD = CollectionA & CollectionB;
		AITEST_TRUE("Intersection kept the shared bit", CollectionD.TestBit(1));
		AITEST_FALSE("Intersection cleared the unshared high bit", CollectionD.TestBit(BeyondInlineCapacityIndex));

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_SizedBitSetOperations, "System.StructUtils.BitSet.Sized.Operations");

struct FStructUtilsTest_SizedBitSetParity : FAITestBase
{
	virtual bool InstantTest() override
	{
		// identical bit patterns, including bits beyond the default inline capacity, must look the same
		// regardless of the bitsets' inline allocation sizes
		FTestStructBitSet DefaultSized;
		FTestSizedStructBitSet Sized;

		const int32 BitIndices[] = { 1, 35, UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE * NumBitsPerDWORD + 10 };
		for (const int32 BitIndex : BitIndices)
		{
			DefaultSized.AddBit(BitIndex);
			Sized.AddBit(BitIndex);
		}

		AITEST_TRUE("Differently-sized bitsets built from the same indices hold identical bits"
			, DefaultSized.DebugGetStructTypesBitArray().CompareSetBits(Sized.DebugGetStructTypesBitArray(), /*bMissingBitValue=*/false));
		AITEST_EQUAL("Differently-sized bitsets built from the same indices hash identically"
			, GetTypeHash(DefaultSized), GetTypeHash(Sized));

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_SizedBitSetParity, "System.StructUtils.BitSet.Sized.Parity");

/**
 * A non-serializable tracker for the dead-marking test: serializable trackers register their running hash with
 * the global bitset serialization dictionary as types get added, and a second tracker over the same base struct
 * registering the same types would collide with FTestStructBaseBitSet's tracker there.
 */
struct FTestSizedUnavailableTracker : FStructTracker
{
	FTestSizedUnavailableTracker()
		: FStructTracker([](){ return FTestStructSimpleBase::StaticStruct(); })
	{
		bIsSerializable = false;
	}
};

struct FTestSizedUnavailableTrackerWrapper
{
	static FTestSizedUnavailableTracker StructTracker;
};
FTestSizedUnavailableTracker FTestSizedUnavailableTrackerWrapper::StructTracker;

struct FStructUtilsTest_SizedBitSetUnavailableTypes : FAITestBase
{
	virtual bool InstantTest() override
	{
		// the tracker's unavailable-types mask uses the canonical inline size while the bitset uses a larger one,
		// exercising the cross-size container operations
		using FSizedBitSet = TStructTypeBitSet<FTestStructSimpleBase, FTestSizedUnavailableTrackerWrapper, UScriptStruct, TestSizedBitSetNumInlineWords>;

		// two identical passes: dead-marking mutates the process-lifetime tracker, and the reset at the top of
		// each pass is what keeps a rerun in the same process (e.g. the Automation window's repeat-run path)
		// working - the second pass proves it. The pointer-based Add/Contains overloads are used throughout
		// since the template ones cache type indices in function-local statics, which would go stale across
		// the reset.
		for (int32 PassIndex = 0; PassIndex < 2; ++PassIndex)
		{
			FTestSizedUnavailableTrackerWrapper::StructTracker.DebugResetStructTypeMappingInfo();

			FSizedBitSet BitSet;
			BitSet.Add(FTestStructSimple1::StaticStruct());
			BitSet.Add(FTestStructSimple2::StaticStruct());

			AITEST_FALSE("No types are unavailable initially", BitSet.HasAnyUnavailableTypes());

			FTestSizedUnavailableTrackerWrapper::StructTracker.MarkStructTypeDead(FTestStructSimple1::StaticStruct());
			AITEST_TRUE("The bitset sees the dead-marked type as unavailable", BitSet.HasAnyUnavailableTypes());

			BitSet.RemoveUnavailableTypes();
			AITEST_FALSE("The dead-marked type got masked out", BitSet.Contains(FTestStructSimple1::StaticStruct()));
			AITEST_TRUE("Available types remain set", BitSet.Contains(FTestStructSimple2::StaticStruct()));
			AITEST_FALSE("Nothing unavailable remains set", BitSet.HasAnyUnavailableTypes());
		}

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_SizedBitSetUnavailableTypes, "System.StructUtils.BitSet.Sized.UnavailableTypes");

/**
 * A serializable tracker dedicated to the serialization test. It tracks the FTestStructAltBase hierarchy, so its
 * serialization identity (which seeds from the base type's name) can never collide with the
 * FTestStructSimpleBase-based trackers, and no other test resets it, which keeps the templated Add/Contains
 * overloads' per-bitset-type index caches valid across reruns.
 */
struct FTestSerializationTrackerWrapper
{
	static FStructTracker StructTracker;
};
FStructTracker FTestSerializationTrackerWrapper::StructTracker([](){ return FTestStructAltBase::StaticStruct(); });

/** Serialization-test bitsets: templated on the inline size, sharing the dedicated tracker, exposing raw bit access. */
template<int32 NumInlineWords>
struct TTestSerializationBitSet : public TStructTypeBitSet<FTestStructAltBase, FTestSerializationTrackerWrapper, UScriptStruct, NumInlineWords>
{
	using Super = TStructTypeBitSet<FTestStructAltBase, FTestSerializationTrackerWrapper, UScriptStruct, NumInlineWords>;

	void AddBit(const int32 Index)
	{
		this->DebugGetMutableStructTypesBitArray().PadToNum(Index + 1, false);
		this->DebugGetMutableStructTypesBitArray()[Index] = true;
	}

	bool TestBit(const int32 Index) const
	{
		return Index >= 0 && Index < this->DebugGetStructTypesBitArray().Num() && this->DebugGetStructTypesBitArray()[Index];
	}
};

struct FStructUtilsTest_SizedBitSetSerialization : FAITestBase
{
	virtual bool InstantTest() override
	{
		// serialization of non-canonical sizes round-trips through the canonical container. The two bitset types
		// share the dedicated tracker and use the templated Add/Contains overloads deliberately: differently
		// sized bitsets sharing one tracker while each caching its own type indices is exactly the configuration
		// Mass's element bitsets run in.
		using FDefaultSizedBitSet = TTestSerializationBitSet<UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE>;
		using FSizedBitSet = TTestSerializationBitSet<TestSizedBitSetNumInlineWords>;

		// register all types up front so the tracker's serialization identity stays stable across the test's
		// save/load legs: every load then takes the raw same-identity path, which is what preserves the raw
		// high bits set below (the index-translation path only carries bits of registered types)
		FSizedBitSet::GetTypeIndex<FTestStructAlt1>();
		FSizedBitSet::GetTypeIndex<FTestStructAlt2>();
		FSizedBitSet::GetTypeIndex<FTestStructAlt3>();

		// bits beyond the canonical inline capacity: growing containers past their inline storage during the
		// round trips is the regime the sizing feature exists for
		const int32 BeyondCanonicalCapacityIndex = UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE * NumBitsPerDWORD + 44;

		FSizedBitSet SavedSizedBitSet;
		SavedSizedBitSet.Add<FTestStructAlt1>();
		SavedSizedBitSet.Add<FTestStructAlt3>();
		SavedSizedBitSet.AddBit(BeyondCanonicalCapacityIndex);

		TArray<uint8> Data;
		FMemoryWriter Writer(Data);
		SavedSizedBitSet.Serialize(Writer);

		{
			// same-size round trip
			FMemoryReader Reader(Data);
			FSizedBitSet LoadedBitSet;
			// pre-pollute the target to verify loading fully replaces the contents
			LoadedBitSet.Add<FTestStructAlt2>();
			LoadedBitSet.Serialize(Reader);

			AITEST_TRUE("A same-size round trip preserves the bitset", SavedSizedBitSet.IsEquivalent(LoadedBitSet));
			AITEST_FALSE("Loading replaces pre-existing contents", LoadedBitSet.Contains<FTestStructAlt2>());
			AITEST_TRUE("A same-size round trip preserves bits beyond the canonical inline capacity", LoadedBitSet.TestBit(BeyondCanonicalCapacityIndex));
		}

		{
			// data saved by a sized bitset loading into a default-sized one: the serialized format is expected
			// to be independent of the inline allocation size, and the high bit forces the default-sized target
			// past its inline capacity
			FMemoryReader Reader(Data);
			FDefaultSizedBitSet LoadedDefaultSized;
			LoadedDefaultSized.Serialize(Reader);

			AITEST_TRUE("Sized-saved data loads into a default-sized bitset", LoadedDefaultSized.Contains<FTestStructAlt1>());
			AITEST_TRUE("Sized-saved data loads all types into a default-sized bitset", LoadedDefaultSized.Contains<FTestStructAlt3>());
			AITEST_FALSE("No unexpected types after loading sized-saved data", LoadedDefaultSized.Contains<FTestStructAlt2>());
			AITEST_TRUE("Bits beyond the canonical inline capacity survive loading into a default-sized bitset"
				, LoadedDefaultSized.TestBit(BeyondCanonicalCapacityIndex));
		}

		{
			// and the opposite direction: default-sized-saved data loading into a sized bitset, again with a bit
			// past the saving container's inline capacity
			FDefaultSizedBitSet SavedDefaultSized;
			SavedDefaultSized.Add<FTestStructAlt2>();
			SavedDefaultSized.AddBit(BeyondCanonicalCapacityIndex + 3);

			TArray<uint8> DefaultSizedData;
			FMemoryWriter DefaultSizedWriter(DefaultSizedData);
			SavedDefaultSized.Serialize(DefaultSizedWriter);

			FMemoryReader Reader(DefaultSizedData);
			FSizedBitSet LoadedSized;
			LoadedSized.Serialize(Reader);

			AITEST_TRUE("Default-sized-saved data loads into a sized bitset", LoadedSized.Contains<FTestStructAlt2>());
			AITEST_FALSE("No unexpected types after loading default-sized-saved data", LoadedSized.Contains<FTestStructAlt1>());
			AITEST_TRUE("Bits beyond the canonical inline capacity survive loading into a sized bitset"
				, LoadedSized.TestBit(BeyondCanonicalCapacityIndex + 3));
		}

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_SizedBitSetSerialization, "System.StructUtils.BitSet.Sized.Serialization");

struct FStructUtilsTest_SizedBitSetCrossSizeContainerOps : FAITestBase
{
	virtual bool InstantTest() override
	{
		// direct container-level coverage of the operations templated on the other operand's allocator, in both
		// mixed-size call directions
		FStructTypeBitSet::FBitSetContainer DefaultSized;
		FStructTypeBitSet::TBitSetContainer<TestSizedBitSetNumInlineWords> Sized;

		const int32 SharedBitIndex = 3;
		const int32 DefaultOnlyBitIndex = 40;
		const int32 SizedOnlyBitIndex = UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE * NumBitsPerDWORD + 10;

		DefaultSized.AddAtIndex(SharedBitIndex);
		DefaultSized.AddAtIndex(DefaultOnlyBitIndex);
		Sized.AddAtIndex(SharedBitIndex);
		Sized.AddAtIndex(SizedOnlyBitIndex);

		AITEST_TRUE("Cross-size HasAny, sized side", Sized.HasAny(DefaultSized));
		AITEST_TRUE("Cross-size HasAny, default side", DefaultSized.HasAny(Sized));
		AITEST_FALSE("Cross-size HasAll rejects a non-superset, sized side", Sized.HasAll(DefaultSized));
		AITEST_FALSE("Cross-size HasAll rejects a non-superset, default side", DefaultSized.HasAll(Sized));

		AITEST_TRUE("Cross-size AndNot keeps the unshared bit", Sized.AndNot(DefaultSized).Contains(SizedOnlyBitIndex));
		AITEST_FALSE("Cross-size AndNot removes the shared bit", Sized.AndNot(DefaultSized).Contains(SharedBitIndex));
		AITEST_TRUE("Cross-size AndNot keeps the unshared bit, default side", DefaultSized.AndNot(Sized).Contains(DefaultOnlyBitIndex));

		AITEST_FALSE("Different contents are not equal cross-size, sized side", Sized == DefaultSized);
		AITEST_FALSE("Different contents are not equal cross-size, default side", DefaultSized == Sized);

		// the += resizing path in both directions: growing the sized container by default-sized contents, and
		// growing the default-sized container past its inline capacity by sized contents
		FStructTypeBitSet::TBitSetContainer<TestSizedBitSetNumInlineWords> SizedUnion(Sized);
		SizedUnion += DefaultSized;
		FStructTypeBitSet::FBitSetContainer DefaultSizedUnion(DefaultSized);
		DefaultSizedUnion += Sized;

		AITEST_TRUE("The union holds all source bits"
			, SizedUnion.Contains(SharedBitIndex) && SizedUnion.Contains(DefaultOnlyBitIndex) && SizedUnion.Contains(SizedOnlyBitIndex));
		AITEST_TRUE("Cross-size HasAll accepts a superset", SizedUnion.HasAll(DefaultSized) && SizedUnion.HasAll(Sized));
		AITEST_TRUE("Cross-size unions match regardless of direction, sized side", SizedUnion == DefaultSizedUnion);
		AITEST_TRUE("Cross-size unions match regardless of direction, default side", DefaultSizedUnion == SizedUnion);

		// equal-length operands are the only case where the cross-size equality reaches the word comparison
		// (differing lengths short-circuit on the length check), so cover it with identical and then differing
		// contents at matching Num()
		FStructTypeBitSet::TBitSetContainer<TestSizedBitSetNumInlineWords> SizedTwin;
		SizedTwin += DefaultSized;
		AITEST_TRUE("Sized twin matches the default-sized container's length", SizedTwin.Num() == DefaultSized.Num());
		AITEST_TRUE("Equal-length cross-size bitsets with identical contents are equal, sized side", SizedTwin == DefaultSized);
		AITEST_TRUE("Equal-length cross-size bitsets with identical contents are equal, default side", DefaultSized == SizedTwin);

		SizedTwin.RemoveAtIndex(SharedBitIndex);
		AITEST_FALSE("Equal-length cross-size bitsets with differing contents are not equal, sized side", SizedTwin == DefaultSized);
		AITEST_FALSE("Equal-length cross-size bitsets with differing contents are not equal, default side", DefaultSized == SizedTwin);

		return true;
	}
};

IMPLEMENT_AI_INSTANT_TEST(FStructUtilsTest_SizedBitSetCrossSizeContainerOps, "System.StructUtils.BitSet.Sized.CrossSizeContainerOps");

} // namespace FStructTypeBitSetTests

#undef LOCTEXT_NAMESPACE

#endif // WITH_STRUCTUTILS_DEBUG
