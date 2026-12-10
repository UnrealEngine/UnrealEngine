// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Algo/Impl/BinaryHeap.h"
#include "Concepts/ContiguousRange.h"
#include "Concepts/Integral.h"
#include "Misc/AssertionMacros.h"
#include "Templates/IdentityFunctor.h"
#include "Templates/Less.h"
#include "Templates/UnrealTemplate.h" // For GetData, GetNum, Swap

#include <type_traits>

#if DO_CHECK
namespace UE::Core::Private
{
	[[noreturn]] CORE_API UE_COLD UE_MINSIZE UE_DEBUG_SECTION void OnHeapRemoveAtInvalidIndex(int32 Index, int32 Num, const ANSICHAR* File, int32 Line);
	[[noreturn]] CORE_API UE_COLD UE_MINSIZE UE_DEBUG_SECTION void OnHeapRemoveAtInvalidIndex(int64 Index, int64 Num, const ANSICHAR* File, int32 Line);
}
#endif

namespace AlgoImpl
{
	template <UE::CIntegral IntegerType>
	[[nodiscard]] UE_REWRITE constexpr bool IsNonNegative(IntegerType Value)
	{
		if constexpr (std::is_signed_v<IntegerType>)
		{
			return Value >= 0;
		}
		else
		{
			return true;
		}
	}

	/**
	 * Moves the element at Index of an implicit min-heap to the end of the range and restores the heap property
	 * over the remaining elements.
	 * This is the internal function used by HeapRemoveAt overloads.
	 *
	 * @param	First		Random access iterator to the first element of a binary heap.
	 * @param	Num			The number of elements in the heap.
	 * @param	InIndex		The index of the element to remove.
	 * @param	Proj		The projection to apply to the elements.
	 * @param	Predicate	A binary predicate object used to specify if one element should precede another.
	 */
	template <typename IteratorType, UE::CIntegral IndexType, UE::CIntegral ArgIndexType, typename ProjectionType, typename PredicateType>
	void HeapRemoveAtInternal(IteratorType First, IndexType Num, ArgIndexType InIndex, ProjectionType Proj, PredicateType Predicate)
	{
		// Once both values are known to be non-negative, compare them in the unsigned version of the wider of the two
		// types, so that InIndex is known to be representable as an IndexType before it is cast.
		using CompareType = std::make_unsigned_t<std::conditional_t<(sizeof(ArgIndexType) > sizeof(IndexType)), ArgIndexType, IndexType>>;
		using ReportType [[maybe_unused]] = std::conditional_t<std::is_same_v<ArgIndexType, int32> && std::is_same_v<IndexType, int32>, int32, int64>; // Unused when DO_CHECK=0
		UE_CHECK_EX_NORETURN(IsNonNegative(InIndex) & IsNonNegative(Num) & ((CompareType)InIndex < (CompareType)Num), UE::Core::Private::OnHeapRemoveAtInvalidIndex((ReportType)InIndex, (ReportType)Num, __FILE__, __LINE__)); //-V792
		const IndexType Index = (IndexType)InIndex;

		const IndexType Last = (IndexType)(Num - 1);
		if (Index != Last)
		{
			Swap(First[Index], First[Last]);
			HeapSiftDown(First, Index, Last, Proj, Predicate);
			HeapSiftUp(First, (IndexType)0, Index, Proj, Predicate);
		}
	}
}

namespace Algo
{
	/**
	 * Moves the element at Index of an implicit min-heap to the end of the range, and makes the rest of the range
	 * a heap again. Assumes < operator is defined for the element type.
	 *
	 * The size of the range is not changed - to remove the element, remove it from the end of the container afterwards:
	 *     Algo::HeapRemoveAt(Array, Index);
	 *     Array.Pop();
	 *
	 * @param Range	The heap.
	 * @param Index	The index of the element to remove, which must be a valid index of the range.
	 */
	template <UE::CContiguousRangeOrRef RangeType, UE::CIntegral IndexType>
	UE_REWRITE void HeapRemoveAt(RangeType&& Range, IndexType Index)
	{
		AlgoImpl::HeapRemoveAtInternal(GetData(Range), GetNum(Range), Index, FIdentityFunctor(), TLess<>());
	}

	/**
	 * Moves the element at Index of an implicit min-heap to the end of the range, and makes the rest of the range
	 * a heap again.
	 *
	 * The size of the range is not changed - to remove the element, remove it from the end of the container afterwards.
	 *
	 * @param Range		The heap.
	 * @param Index		The index of the element to remove, which must be a valid index of the range.
	 * @param Predicate	A binary predicate object used to specify if one element should precede another.
	 */
	template <UE::CContiguousRangeOrRef RangeType, UE::CIntegral IndexType, typename PredicateType>
	UE_REWRITE void HeapRemoveAt(RangeType&& Range, IndexType Index, PredicateType Predicate)
	{
		AlgoImpl::HeapRemoveAtInternal(GetData(Range), GetNum(Range), Index, FIdentityFunctor(), MoveTemp(Predicate));
	}

	/**
	 * Moves the element at Index of an implicit min-heap to the end of the range, and makes the rest of the range
	 * a heap again. Assumes < operator is defined for the projected element type.
	 *
	 * The size of the range is not changed - to remove the element, remove it from the end of the container afterwards.
	 *
	 * @param Range			The heap.
	 * @param Index			The index of the element to remove, which must be a valid index of the range.
	 * @param Projection	The projection to apply to the elements.
	 */
	template <UE::CContiguousRangeOrRef RangeType, UE::CIntegral IndexType, typename ProjectionType>
	UE_REWRITE void HeapRemoveAtBy(RangeType&& Range, IndexType Index, ProjectionType Projection)
	{
		AlgoImpl::HeapRemoveAtInternal(GetData(Range), GetNum(Range), Index, MoveTemp(Projection), TLess<>());
	}

	/**
	 * Moves the element at Index of an implicit min-heap to the end of the range, and makes the rest of the range
	 * a heap again.
	 *
	 * The size of the range is not changed - to remove the element, remove it from the end of the container afterwards.
	 *
	 * @param Range			The heap.
	 * @param Index			The index of the element to remove, which must be a valid index of the range.
	 * @param Projection	The projection to apply to the elements.
	 * @param Predicate		A binary predicate object, applied to the projection, used to specify if one element should precede another.
	 */
	template <UE::CContiguousRangeOrRef RangeType, UE::CIntegral IndexType, typename ProjectionType, typename PredicateType>
	UE_REWRITE void HeapRemoveAtBy(RangeType&& Range, IndexType Index, ProjectionType Projection, PredicateType Predicate)
	{
		AlgoImpl::HeapRemoveAtInternal(GetData(Range), GetNum(Range), Index, MoveTemp(Projection), MoveTemp(Predicate));
	}
}
