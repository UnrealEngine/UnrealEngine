// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Algo/Compare.h"
#include "Algo/Heapify.h"
#include "Algo/HeapPop.h"
#include "Algo/HeapPush.h"
#include "Algo/HeapRemoveAt.h"
#include "Algo/IsHeap.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Templates/Dereference.h"
#include "Templates/Greater.h"
#include "Templates/IdentityFunctor.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::Core::Private::HeapTest
{
	struct FKeyValue
	{
		int32 Key;
		int32 Value;

		bool operator==(const FKeyValue& Other) const = default;
	};

	struct FKeyLess
	{
		bool operator()(const FKeyValue& A, const FKeyValue& B) const
		{
			return A.Key < B.Key;
		}
	};

	struct FKeyGreater
	{
		bool operator()(const FKeyValue& A, const FKeyValue& B) const
		{
			return A.Key > B.Key;
		}
	};

	// Deterministic pseudo-random keys with plenty of duplicates, so that ties are exercised
	static TArray<int32> MakeKeys(int32 Num)
	{
		TArray<int32> Result;
		Result.Reserve(Num);

		uint32 Seed = 12345;
		for (int32 Index = 0; Index != Num; ++Index)
		{
			Seed = Seed * 1664525u + 1013904223u;
			Result.Add((int32)((Seed >> 16) % 20));
		}

		return Result;
	}

	// The heap algorithms reject non-contiguous ranges and non-integral indices at overload resolution
	template <typename RangeType>
	constexpr bool bCanHeapPush = requires(RangeType& Range) { Algo::HeapPush(Range); };

	template <typename RangeType>
	constexpr bool bCanHeapPop = requires(RangeType& Range) { Algo::HeapPop(Range); };

	template <typename IndexType>
	constexpr bool bCanHeapRemoveAt = requires(TArray<int32>& Range, IndexType Index) { Algo::HeapRemoveAt(Range, Index); };

	template <typename IndexType>
	constexpr bool bCanHeapRemoveAtBy = requires(TArray<int32>& Range, IndexType Index) { Algo::HeapRemoveAtBy(Range, Index, FIdentityFunctor(), TGreater<>()); };

	static_assert(bCanHeapPush<TArray<int32>>);
	static_assert(bCanHeapPush<int32[4]>);
	static_assert(!bCanHeapPush<int32>);
	static_assert(!bCanHeapPush<int32*>);
	static_assert(!bCanHeapPush<TSet<int32>>);
	static_assert(bCanHeapPop<TArray<int32>>);
	static_assert(bCanHeapPop<int32[4]>);
	static_assert(!bCanHeapPop<int32>);
	static_assert(!bCanHeapPop<int32*>);
	static_assert(!bCanHeapPop<TSet<int32>>);
	static_assert(bCanHeapRemoveAt<int32>);
	static_assert(bCanHeapRemoveAt<uint8>);
	static_assert(bCanHeapRemoveAt<int64>);
	static_assert(!bCanHeapRemoveAt<float>);
	static_assert(!bCanHeapRemoveAt<int32*>);
	static_assert(bCanHeapRemoveAtBy<int32>);
	static_assert(!bCanHeapRemoveAtBy<double>);

	// Each ops type pairs the TArray heap members with their equivalent Algo calls, for one element type and ordering

	struct FIntDefaultOps
	{
		using ElementType = int32;

		static void MemberHeapify(TArray<ElementType>& Heap)
		{
			Heap.Heapify();
		}

		static int32 MemberPush(TArray<ElementType>& Heap, const ElementType& Item)
		{
			return Heap.HeapPush(Item);
		}

		static void MemberPop(TArray<ElementType>& Heap, ElementType& OutItem)
		{
			Heap.HeapPop(OutItem);
		}

		static void MemberPopDiscard(TArray<ElementType>& Heap)
		{
			Heap.HeapPopDiscard();
		}

		static void MemberRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Heap.HeapRemoveAt(Index);
		}

		static void AlgoHeapify(TArray<ElementType>& Heap)
		{
			Algo::Heapify(Heap);
		}

		static int32 AlgoPush(TArray<ElementType>& Heap)
		{
			return Algo::HeapPush(Heap);
		}

		static void AlgoPop(TArray<ElementType>& Heap)
		{
			Algo::HeapPop(Heap);
		}

		static void AlgoRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Algo::HeapRemoveAt(Heap, Index);
		}

		static bool IsHeap(const TArray<ElementType>& Heap)
		{
			return Algo::IsHeap(Heap);
		}
	};

	struct FIntPredicateOps
	{
		using ElementType = int32;

		static void MemberHeapify(TArray<ElementType>& Heap)
		{
			Heap.Heapify(TGreater<>());
		}

		static int32 MemberPush(TArray<ElementType>& Heap, const ElementType& Item)
		{
			return Heap.HeapPush(Item, TGreater<>());
		}

		static void MemberPop(TArray<ElementType>& Heap, ElementType& OutItem)
		{
			Heap.HeapPop(OutItem, TGreater<>());
		}

		static void MemberPopDiscard(TArray<ElementType>& Heap)
		{
			Heap.HeapPopDiscard(TGreater<>());
		}

		static void MemberRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Heap.HeapRemoveAt(Index, TGreater<>());
		}

		static void AlgoHeapify(TArray<ElementType>& Heap)
		{
			Algo::Heapify(Heap, TGreater<>());
		}

		static int32 AlgoPush(TArray<ElementType>& Heap)
		{
			return Algo::HeapPush(Heap, TGreater<>());
		}

		static void AlgoPop(TArray<ElementType>& Heap)
		{
			Algo::HeapPop(Heap, TGreater<>());
		}

		static void AlgoRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Algo::HeapRemoveAt(Heap, Index, TGreater<>());
		}

		static bool IsHeap(const TArray<ElementType>& Heap)
		{
			return Algo::IsHeap(Heap, TGreater<>());
		}
	};

	struct FProjectionOps
	{
		using ElementType = FKeyValue;

		static void MemberHeapify(TArray<ElementType>& Heap)
		{
			Heap.Heapify(FKeyLess());
		}

		static int32 MemberPush(TArray<ElementType>& Heap, const ElementType& Item)
		{
			return Heap.HeapPush(Item, FKeyLess());
		}

		static void MemberPop(TArray<ElementType>& Heap, ElementType& OutItem)
		{
			Heap.HeapPop(OutItem, FKeyLess());
		}

		static void MemberPopDiscard(TArray<ElementType>& Heap)
		{
			Heap.HeapPopDiscard(FKeyLess());
		}

		static void MemberRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Heap.HeapRemoveAt(Index, FKeyLess());
		}

		static void AlgoHeapify(TArray<ElementType>& Heap)
		{
			Algo::HeapifyBy(Heap, &FKeyValue::Key);
		}

		static int32 AlgoPush(TArray<ElementType>& Heap)
		{
			return Algo::HeapPushBy(Heap, &FKeyValue::Key);
		}

		static void AlgoPop(TArray<ElementType>& Heap)
		{
			Algo::HeapPopBy(Heap, &FKeyValue::Key);
		}

		static void AlgoRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Algo::HeapRemoveAtBy(Heap, Index, &FKeyValue::Key);
		}

		static bool IsHeap(const TArray<ElementType>& Heap)
		{
			return Algo::IsHeapBy(Heap, &FKeyValue::Key);
		}
	};

	struct FProjectionPredicateOps
	{
		using ElementType = FKeyValue;

		static void MemberHeapify(TArray<ElementType>& Heap)
		{
			Heap.Heapify(FKeyGreater());
		}

		static int32 MemberPush(TArray<ElementType>& Heap, const ElementType& Item)
		{
			return Heap.HeapPush(Item, FKeyGreater());
		}

		static void MemberPop(TArray<ElementType>& Heap, ElementType& OutItem)
		{
			Heap.HeapPop(OutItem, FKeyGreater());
		}

		static void MemberPopDiscard(TArray<ElementType>& Heap)
		{
			Heap.HeapPopDiscard(FKeyGreater());
		}

		static void MemberRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Heap.HeapRemoveAt(Index, FKeyGreater());
		}

		static void AlgoHeapify(TArray<ElementType>& Heap)
		{
			Algo::HeapifyBy(Heap, &FKeyValue::Key, TGreater<>());
		}

		static int32 AlgoPush(TArray<ElementType>& Heap)
		{
			return Algo::HeapPushBy(Heap, &FKeyValue::Key, TGreater<>());
		}

		static void AlgoPop(TArray<ElementType>& Heap)
		{
			Algo::HeapPopBy(Heap, &FKeyValue::Key, TGreater<>());
		}

		static void AlgoRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Algo::HeapRemoveAtBy(Heap, Index, &FKeyValue::Key, TGreater<>());
		}

		static bool IsHeap(const TArray<ElementType>& Heap)
		{
			return Algo::IsHeapBy(Heap, &FKeyValue::Key, TGreater<>());
		}
	};

	// The TArray members implicitly dereference raw pointers, which the Algo calls do explicitly with UE::Dereference
	struct FPointerDefaultOps
	{
		using ElementType = const int32*;

		static void MemberHeapify(TArray<ElementType>& Heap)
		{
			Heap.Heapify();
		}

		static int32 MemberPush(TArray<ElementType>& Heap, const ElementType& Item)
		{
			return Heap.HeapPush(Item);
		}

		static void MemberPop(TArray<ElementType>& Heap, ElementType& OutItem)
		{
			Heap.HeapPop(OutItem);
		}

		static void MemberPopDiscard(TArray<ElementType>& Heap)
		{
			Heap.HeapPopDiscard();
		}

		static void MemberRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Heap.HeapRemoveAt(Index);
		}

		static void AlgoHeapify(TArray<ElementType>& Heap)
		{
			Algo::HeapifyBy(Heap, UE::Dereference);
		}

		static int32 AlgoPush(TArray<ElementType>& Heap)
		{
			return Algo::HeapPushBy(Heap, UE::Dereference);
		}

		static void AlgoPop(TArray<ElementType>& Heap)
		{
			Algo::HeapPopBy(Heap, UE::Dereference);
		}

		static void AlgoRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Algo::HeapRemoveAtBy(Heap, Index, UE::Dereference);
		}

		static bool IsHeap(const TArray<ElementType>& Heap)
		{
			return Algo::IsHeapBy(Heap, UE::Dereference);
		}
	};

	struct FPointerPredicateOps
	{
		using ElementType = const int32*;

		static void MemberHeapify(TArray<ElementType>& Heap)
		{
			Heap.Heapify(TGreater<>());
		}

		static int32 MemberPush(TArray<ElementType>& Heap, const ElementType& Item)
		{
			return Heap.HeapPush(Item, TGreater<>());
		}

		static void MemberPop(TArray<ElementType>& Heap, ElementType& OutItem)
		{
			Heap.HeapPop(OutItem, TGreater<>());
		}

		static void MemberPopDiscard(TArray<ElementType>& Heap)
		{
			Heap.HeapPopDiscard(TGreater<>());
		}

		static void MemberRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Heap.HeapRemoveAt(Index, TGreater<>());
		}

		static void AlgoHeapify(TArray<ElementType>& Heap)
		{
			Algo::HeapifyBy(Heap, UE::Dereference, TGreater<>());
		}

		static int32 AlgoPush(TArray<ElementType>& Heap)
		{
			return Algo::HeapPushBy(Heap, UE::Dereference, TGreater<>());
		}

		static void AlgoPop(TArray<ElementType>& Heap)
		{
			Algo::HeapPopBy(Heap, UE::Dereference, TGreater<>());
		}

		static void AlgoRemoveAt(TArray<ElementType>& Heap, int32 Index)
		{
			Algo::HeapRemoveAtBy(Heap, Index, UE::Dereference, TGreater<>());
		}

		static bool IsHeap(const TArray<ElementType>& Heap)
		{
			return Algo::IsHeapBy(Heap, UE::Dereference, TGreater<>());
		}
	};

	template <typename OpsType>
	static void TestHeapOpsMatchMembers(const TArray<typename OpsType::ElementType>& Elements)
	{
		using ElementType = typename OpsType::ElementType;

		// Heapify
		{
			TArray<ElementType> MemberHeap = Elements;
			TArray<ElementType> AlgoHeap = Elements;
			OpsType::MemberHeapify(MemberHeap);
			OpsType::AlgoHeapify(AlgoHeap);
			CHECK(OpsType::IsHeap(AlgoHeap));
			CHECK(AlgoHeap == MemberHeap);
		}

		TArray<ElementType> MemberHeap;
		TArray<ElementType> AlgoHeap;

		// Push
		for (const ElementType& Element : Elements)
		{
			int32 MemberIndex = OpsType::MemberPush(MemberHeap, Element);

			AlgoHeap.Add(Element);
			int32 AlgoIndex = OpsType::AlgoPush(AlgoHeap);

			CHECK(AlgoIndex == MemberIndex);
			CHECK(AlgoHeap[AlgoIndex] == Element);
			CHECK(OpsType::IsHeap(AlgoHeap));
			CHECK(AlgoHeap == MemberHeap);
		}

		// Remove at the last, first and a spread of indices in between
		for (int32 Step = 0; Step != 10; ++Step)
		{
			int32 Index = Step == 0 ? AlgoHeap.Num() - 1 : Step == 1 ? 0 : (Step * 7) % AlgoHeap.Num();

			OpsType::MemberRemoveAt(MemberHeap, Index);

			ElementType Removed = AlgoHeap[Index];
			OpsType::AlgoRemoveAt(AlgoHeap, Index);
			CHECK(AlgoHeap.Last() == Removed);
			AlgoHeap.Pop();

			CHECK(OpsType::IsHeap(AlgoHeap));
			CHECK(AlgoHeap == MemberHeap);
		}

		// Pop until empty, alternating between the two member forms
		for (bool bDiscard = false; !AlgoHeap.IsEmpty(); bDiscard = !bDiscard)
		{
			ElementType Top = AlgoHeap[0];
			OpsType::AlgoPop(AlgoHeap);
			ElementType AlgoPopped = AlgoHeap.Pop();
			CHECK(AlgoPopped == Top);

			if (bDiscard)
			{
				OpsType::MemberPopDiscard(MemberHeap);
			}
			else
			{
				ElementType MemberPopped{};
				OpsType::MemberPop(MemberHeap, MemberPopped);
				CHECK(AlgoPopped == MemberPopped);
			}

			CHECK(OpsType::IsHeap(AlgoHeap));
			CHECK(AlgoHeap == MemberHeap);
		}
		CHECK(MemberHeap.IsEmpty());
	}
}

TEST_CASE_NAMED(FAlgoHeapTest, "System::Core::Algo::Heap", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Core::Private::HeapTest;

	const TArray<int32> Keys = MakeKeys(50);

	TArray<FKeyValue> KeyValues;
	TArray<const int32*> Pointers;
	for (int32 Index = 0; Index != Keys.Num(); ++Index)
	{
		KeyValues.Add({ Keys[Index], Index });
		Pointers.Add(&Keys[Index]);
	}

	SECTION("Default")
	{
		TestHeapOpsMatchMembers<FIntDefaultOps>(Keys);
	}

	SECTION("Predicate")
	{
		TestHeapOpsMatchMembers<FIntPredicateOps>(Keys);
	}

	SECTION("Projection")
	{
		TestHeapOpsMatchMembers<FProjectionOps>(KeyValues);
	}

	SECTION("Projection and predicate")
	{
		TestHeapOpsMatchMembers<FProjectionPredicateOps>(KeyValues);
	}

	SECTION("Dereferenced pointers")
	{
		TestHeapOpsMatchMembers<FPointerDefaultOps>(Pointers);
	}

	SECTION("Dereferenced pointers and predicate")
	{
		TestHeapOpsMatchMembers<FPointerPredicateOps>(Pointers);
	}

	SECTION("Removal which needs a sift up")
	{
		// The last element is smaller than the removed element's parent, so has to move up rather than down
		const TArray<int32> Expected = { 0, 3, 1, 11, 10, 2 };

		TArray<int32> MemberHeap = { 0, 10, 1, 11, 12, 2, 3 };
		MemberHeap.HeapRemoveAt(4);
		CHECK(MemberHeap == Expected);

		TArray<int32> AlgoHeap = { 0, 10, 1, 11, 12, 2, 3 };
		Algo::HeapRemoveAt(AlgoHeap, 4);
		CHECK(AlgoHeap.Last() == 12);
		AlgoHeap.Pop();
		CHECK(AlgoHeap == Expected);
	}

	SECTION("Single element")
	{
		TArray<int32> Heap = { 3 };
		CHECK(Algo::HeapPush(Heap) == 0);

		Algo::HeapRemoveAt(Heap, 0);
		CHECK(Heap == TArray<int32>{ 3 });

		Algo::HeapPop(Heap);
		CHECK(Heap == TArray<int32>{ 3 });
	}

	SECTION("Other ranges")
	{
		int32 Heap[] = { 1, 4, 2, 5, 0 };
		CHECK(Algo::HeapPush(Heap) == 0);
		CHECK((Algo::Compare(Heap, TArray<int32>{ 0, 1, 2, 5, 4 })));

		Algo::HeapPop(Heap);
		CHECK((Algo::Compare(Heap, TArray<int32>{ 1, 4, 2, 5, 0 })));

		Algo::HeapRemoveAt(MakeArrayView(Heap, 4), 1);
		CHECK((Algo::Compare(Heap, TArray<int32>{ 1, 5, 2, 4, 0 })));

		// A C array's size type differs from the index type passed
		int32 SiftUpHeap[] = { 0, 10, 1, 11, 12, 2, 3 };
		int32 Index = 4;
		Algo::HeapRemoveAt(SiftUpHeap, Index);
		CHECK((Algo::Compare(SiftUpHeap, TArray<int32>{ 0, 3, 1, 11, 10, 2, 12 })));
	}
}

#endif // WITH_TESTS
