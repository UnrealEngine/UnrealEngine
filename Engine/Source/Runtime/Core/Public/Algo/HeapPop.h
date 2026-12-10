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

#if DO_CHECK
namespace UE::Core::Private
{
	[[noreturn]] CORE_API UE_COLD UE_MINSIZE UE_DEBUG_SECTION void OnHeapPopEmptyRange();
}
#endif

namespace AlgoImpl
{
	/**
	 * Moves the top element of an implicit min-heap to the end of the range and restores the heap property
	 * over the remaining elements.
	 * This is the internal function used by HeapPop overloads.
	 *
	 * @param	First		Random access iterator to the first element of a binary heap.
	 * @param	Num			The number of elements in the heap.
	 * @param	Proj		The projection to apply to the elements.
	 * @param	Predicate	A binary predicate object used to specify if one element should precede another.
	 */
	template <typename IteratorType, UE::CIntegral IndexType, typename ProjectionType, typename PredicateType>
	void HeapPopInternal(IteratorType First, IndexType Num, ProjectionType Proj, PredicateType Predicate)
	{
		UE_CHECK_EX_NORETURN(Num > 0, UE::Core::Private::OnHeapPopEmptyRange());

		const IndexType Last = (IndexType)(Num - 1);
		if (Last > 0)
		{
			Swap(First[0], First[Last]);
			HeapSiftDown(First, (IndexType)0, Last, Proj, Predicate);
		}
	}
}

namespace Algo
{
	/**
	 * Moves the top element of an implicit min-heap to the end of the range, and makes the rest of the range
	 * a heap again. Assumes < operator is defined for the element type.
	 *
	 * The size of the range is not changed - to pop the element, remove it from the end of the container afterwards:
	 *     Algo::HeapPop(Array);
	 *     ElementType Top = Array.Pop();
	 *
	 * @param Range	The heap, which must not be empty.
	 */
	template <UE::CContiguousRangeOrRef RangeType>
	UE_REWRITE void HeapPop(RangeType&& Range)
	{
		AlgoImpl::HeapPopInternal(GetData(Range), GetNum(Range), FIdentityFunctor(), TLess<>());
	}

	/**
	 * Moves the top element of an implicit min-heap to the end of the range, and makes the rest of the range
	 * a heap again.
	 *
	 * The size of the range is not changed - to pop the element, remove it from the end of the container afterwards.
	 *
	 * @param Range		The heap, which must not be empty.
	 * @param Predicate	A binary predicate object used to specify if one element should precede another.
	 */
	template <UE::CContiguousRangeOrRef RangeType, typename PredicateType>
	UE_REWRITE void HeapPop(RangeType&& Range, PredicateType Predicate)
	{
		AlgoImpl::HeapPopInternal(GetData(Range), GetNum(Range), FIdentityFunctor(), MoveTemp(Predicate));
	}

	/**
	 * Moves the top element of an implicit min-heap to the end of the range, and makes the rest of the range
	 * a heap again. Assumes < operator is defined for the projected element type.
	 *
	 * The size of the range is not changed - to pop the element, remove it from the end of the container afterwards.
	 *
	 * @param Range			The heap, which must not be empty.
	 * @param Projection	The projection to apply to the elements.
	 */
	template <UE::CContiguousRangeOrRef RangeType, typename ProjectionType>
	UE_REWRITE void HeapPopBy(RangeType&& Range, ProjectionType Projection)
	{
		AlgoImpl::HeapPopInternal(GetData(Range), GetNum(Range), MoveTemp(Projection), TLess<>());
	}

	/**
	 * Moves the top element of an implicit min-heap to the end of the range, and makes the rest of the range
	 * a heap again.
	 *
	 * The size of the range is not changed - to pop the element, remove it from the end of the container afterwards.
	 *
	 * @param Range			The heap, which must not be empty.
	 * @param Projection	The projection to apply to the elements.
	 * @param Predicate		A binary predicate object, applied to the projection, used to specify if one element should precede another.
	 */
	template <UE::CContiguousRangeOrRef RangeType, typename ProjectionType, typename PredicateType>
	UE_REWRITE void HeapPopBy(RangeType&& Range, ProjectionType Projection, PredicateType Predicate)
	{
		AlgoImpl::HeapPopInternal(GetData(Range), GetNum(Range), MoveTemp(Projection), MoveTemp(Predicate));
	}
}
