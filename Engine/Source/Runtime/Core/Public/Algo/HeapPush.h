// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Algo/Impl/BinaryHeap.h"
#include "Concepts/ContiguousRange.h"
#include "Concepts/Integral.h"
#include "Misc/AssertionMacros.h"
#include "Templates/IdentityFunctor.h"
#include "Templates/Less.h"
#include "Templates/UnrealTemplate.h" // For GetData, GetNum

#if DO_CHECK
namespace UE::Core::Private
{
	[[noreturn]] CORE_API UE_COLD UE_MINSIZE UE_DEBUG_SECTION void OnHeapPushEmptyRange();
}
#endif

namespace AlgoImpl
{
	/**
	 * Adds the last element of a range to the implicit min-heap formed by the rest of the range.
	 * This is the internal function used by HeapPush overloads.
	 *
	 * @param	First		Random access iterator to the first element of the range.
	 * @param	Num			The number of elements in the range, including the new element.
	 * @param	Proj		The projection to apply to the elements.
	 * @param	Predicate	A binary predicate object used to specify if one element should precede another.
	 *
	 * @return	The new index of the element which was last in the range.
	 */
	template <typename IteratorType, UE::CIntegral IndexType, typename ProjectionType, typename PredicateType>
	IndexType HeapPushInternal(IteratorType First, IndexType Num, ProjectionType Proj, PredicateType Predicate)
	{
		UE_CHECK_EX_NORETURN(Num > 0, UE::Core::Private::OnHeapPushEmptyRange());

		return HeapSiftUp(First, (IndexType)0, (IndexType)(Num - 1), Proj, Predicate);
	}
}

namespace Algo
{
	/**
	 * Adds the last element of a range to the implicit min-heap formed by the rest of the range, so that the
	 * whole range becomes a heap. Assumes < operator is defined for the element type.
	 *
	 * The size of the range is not changed - to push a new element, add it to the end of the container first:
	 *     Array.Add(Element);
	 *     Algo::HeapPush(Array);
	 *
	 * @param Range	The range, which must be a heap except for its last element.
	 *
	 * @return The new index of the element which was last in the range.
	 */
	template <UE::CContiguousRangeOrRef RangeType>
	UE_REWRITE auto HeapPush(RangeType&& Range)
	{
		return AlgoImpl::HeapPushInternal(GetData(Range), GetNum(Range), FIdentityFunctor(), TLess<>());
	}

	/**
	 * Adds the last element of a range to the implicit min-heap formed by the rest of the range, so that the
	 * whole range becomes a heap.
	 *
	 * The size of the range is not changed - to push a new element, add it to the end of the container first.
	 *
	 * @param Range		The range, which must be a heap except for its last element.
	 * @param Predicate	A binary predicate object used to specify if one element should precede another.
	 *
	 * @return The new index of the element which was last in the range.
	 */
	template <UE::CContiguousRangeOrRef RangeType, typename PredicateType>
	UE_REWRITE auto HeapPush(RangeType&& Range, PredicateType Predicate)
	{
		return AlgoImpl::HeapPushInternal(GetData(Range), GetNum(Range), FIdentityFunctor(), MoveTemp(Predicate));
	}

	/**
	 * Adds the last element of a range to the implicit min-heap formed by the rest of the range, so that the
	 * whole range becomes a heap. Assumes < operator is defined for the projected element type.
	 *
	 * The size of the range is not changed - to push a new element, add it to the end of the container first.
	 *
	 * @param Range			The range, which must be a heap except for its last element.
	 * @param Projection	The projection to apply to the elements.
	 *
	 * @return The new index of the element which was last in the range.
	 */
	template <UE::CContiguousRangeOrRef RangeType, typename ProjectionType>
	UE_REWRITE auto HeapPushBy(RangeType&& Range, ProjectionType Projection)
	{
		return AlgoImpl::HeapPushInternal(GetData(Range), GetNum(Range), MoveTemp(Projection), TLess<>());
	}

	/**
	 * Adds the last element of a range to the implicit min-heap formed by the rest of the range, so that the
	 * whole range becomes a heap.
	 *
	 * The size of the range is not changed - to push a new element, add it to the end of the container first.
	 *
	 * @param Range			The range, which must be a heap except for its last element.
	 * @param Projection	The projection to apply to the elements.
	 * @param Predicate		A binary predicate object, applied to the projection, used to specify if one element should precede another.
	 *
	 * @return The new index of the element which was last in the range.
	 */
	template <UE::CContiguousRangeOrRef RangeType, typename ProjectionType, typename PredicateType>
	UE_REWRITE auto HeapPushBy(RangeType&& Range, ProjectionType Projection, PredicateType Predicate)
	{
		return AlgoImpl::HeapPushInternal(GetData(Range), GetNum(Range), MoveTemp(Projection), MoveTemp(Predicate));
	}
}
