// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/ReverseIterable.h"
#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/StdBeginEnd.h"

template <typename T>
using TReversePointerIterator UE_DEPRECATED(6.0, "TReversePointerIterator has been moved into the UE namespace, please use UE::TReversePointerIterator instead.") = UE::TReversePointerIterator<T>;

namespace UE::Core::Private
{
	template <typename RangeType>
	struct TReverseIterationAdapter
	{
		constexpr explicit TReverseIterationAdapter(RangeType& InRange UE_LIFETIMEBOUND)
			: Range(InRange)
		{
		}

		TReverseIterationAdapter(TReverseIterationAdapter&&) = delete;
		TReverseIterationAdapter& operator=(TReverseIterationAdapter&&) = delete;
		TReverseIterationAdapter& operator=(const TReverseIterationAdapter&) = delete;
		TReverseIterationAdapter(const TReverseIterationAdapter&) = delete;
		~TReverseIterationAdapter() = default;

		UE_FORCEINLINE_HINT constexpr auto begin() const UE_LIFETIMEBOUND
		{
			return UE::RBegin(Range);
		}

		UE_FORCEINLINE_HINT constexpr auto end() const UE_LIFETIMEBOUND
		{
			return UE::REnd(Range);
		}

	private:
		RangeType& Range;
	};
}

/**
 * Allows a range to be iterated backwards.  The container must not be modified during iteration,
 * but elements may be.  The container must outlive the adapter.
 *
 * @param  Range  The range to iterate over backwards.
 *
 * @return  An adapter which allows reverse iteration over the range.  The adapter is not intended
 *          to be handled directly, but rather as a parameter to an algorithm or ranged-for loop.
 *
 * Example:
 *
 * TArray<int> Array = { 1, 2, 3, 4, 5 };
 *
 * for (int& Element : ReverseIterate(Array))
 * {
 *     UE_LOGF(LogTemp, Log, "%d", Element);
 * }
 * // Logs: 5 4 3 2 1
 *
 * TArray<FString> Output;
 * Algo::Transform(ReverseIterate(Array), Output, UE_PROJECTION(LexToString));
 * // Output: [ "5", "4", "3", "2", "1" ]
 */
template <UE::CReverseIterable RangeType>
inline constexpr UE::Core::Private::TReverseIterationAdapter<RangeType> ReverseIterate(RangeType&& Range UE_LIFETIMEBOUND)
{
	return UE::Core::Private::TReverseIterationAdapter<RangeType>(Range);
}

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include <iterator>
#endif
